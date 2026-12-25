// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/devices/random_waveform.cpp
#include "kirimaspice/devices/random_waveform.hpp"

#include <algorithm>
#include <bit>
#include <cctype>
#include <cmath>
#include <complex>
#include <limits>
#include <optional>
#include <random>
#include <stdexcept>
#include <utility>

namespace kirimaspice::devices {

namespace {

// The numbers of a transient are held in memory. More of them than this means
// an error in the interval: the transient sets a time point on each.
constexpr Real kMostSamples = 1e7;

/// The generator std::mt19937_64 is the same everywhere, but the distributions
/// of the standard library are not, so the numbers are formed here
class Numbers {
public:
    explicit Numbers(std::uint64_t seed) : generator_(seed) {}

    /// In (0, 1)
    Real uniform() { return (static_cast<Real>(generator_() >> 12) + 0.5) * 0x1p-52; }

    /// Normal with the mean 0 and the standard deviation 1 (Box and Muller)
    Real normal() {
        if (spare_) return *std::exchange(spare_, std::nullopt);
        const Real radius = std::sqrt(-2.0 * std::log(uniform())), angle = 2.0 * M_PI * uniform();
        spare_ = radius * std::sin(angle);
        return radius * std::cos(angle);
    }

    Real exponential(Real mean) { return -mean * std::log(uniform()); }

    /// By the times between events, which are exponential; a large mean in
    /// parts, as the sum of two Poisson numbers is one
    Real poisson(Real mean) {
        Real count = 0.0;
        for (; mean > 0.0; mean -= 500.0) {
            const Real limit = std::exp(-std::min(mean, 500.0));
            for (Real product = uniform(); product > limit; product *= uniform()) count += 1.0;
        }
        return count;
    }

private:
    std::mt19937_64 generator_;
    std::optional<Real> spare_;
};

/// How many intervals reach over `length`
std::size_t intervals(Real length, Real interval, const char* source) {
    const Real count = std::ceil(length / interval);
    if (!(count < kMostSamples)) {
        throw std::runtime_error(std::string(source) + ": the transient has more than 1e7 of its intervals");
    }
    return static_cast<std::size_t>(std::max(count, 0.0));
}

/// The discrete Fourier transform of a power of two of numbers in place, or
/// its inverse times their count (Cooley and Tukey)
void transform(std::vector<std::complex<Real>>& x, bool inverse) {
    const std::size_t n = x.size();
    for (std::size_t i = 1, j = 0; i < n; ++i) {
        std::size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(x[i], x[j]);
    }
    std::vector<std::complex<Real>> turns(n / 2);
    for (std::size_t k = 0; k < turns.size(); ++k) {
        turns[k] = std::polar(1.0, (inverse ? 2.0 : -2.0) * M_PI * static_cast<Real>(k) / static_cast<Real>(n));
    }
    for (std::size_t half = 1; half < n; half *= 2) {
        for (std::size_t start = 0; start < n; start += 2 * half) {
            for (std::size_t k = 0; k < half; ++k) {
                const auto odd = x[start + half + k] * turns[k * (n / (2 * half))];
                x[start + half + k] = x[start + k] - odd;
                x[start + k] += odd;
            }
        }
    }
}

/// x_n = sum over k of h_k w_(n-k) for n < w.size(), in w
void filter(const std::vector<Real>& h, std::vector<Real>& w) {
    const std::size_t n = std::bit_ceil(2 * w.size());
    // Both are real, so one transform takes them as the two parts of z: with
    // Z = H + jW the product H W is the imaginary part of Z^2 / 2 in time
    std::vector<std::complex<Real>> z(n);
    for (std::size_t k = 0; k < w.size(); ++k) z[k] = {h[k], w[k]};
    transform(z, false);
    for (auto& value : z) value *= value;
    transform(z, true);
    for (std::size_t k = 0; k < w.size(); ++k) w[k] = z[k].imag() / (2.0 * static_cast<Real>(n));
}

/// The place of a time in intervals from 0 on; a time within some roundings
/// of the end of one is on it, as the sum of the steps of the transient is
Real place(Real time, Real interval) {
    const Real x = time / interval, whole = std::round(x);
    return std::abs(x - whole) <= 64.0 * std::numeric_limits<Real>::epsilon() * std::max(x, 1.0) ? whole : x;
}

void multiples(Real first, Real interval, Real t_stop, std::size_t periods, std::vector<Real>& out) {
    for (std::size_t k = 0; k < periods; ++k) {
        const Real t = first + static_cast<Real>(k) * interval;
        if (t >= t_stop) break;
        if (t > 0.0) out.push_back(t);
    }
}

}  // namespace

std::shared_ptr<const Waveform> NoiseWaveform::for_transient(Real, Real stop, std::uint64_t seed) const {
    auto drawn = std::make_shared<NoiseWaveform>(*this);
    drawn->samples_.clear();
    drawn->switches_.clear();
    Numbers numbers(seed);
    if (p_.step > 0.0 && (p_.white > 0.0 || p_.flicker > 0.0)) {
        const std::size_t count = intervals(stop, p_.step, "TRNOISE") + 2;
        auto& samples = drawn->samples_;
        samples.assign(count, 0.0);
        if (p_.flicker > 0.0) {
            std::vector<Real> response(count);
            response[0] = 1.0;
            for (std::size_t k = 1; k < count; ++k) {
                response[k] = response[k - 1] * (static_cast<Real>(k - 1) + 0.5 * p_.exponent) / static_cast<Real>(k);
            }
            for (Real& sample : samples) sample = p_.flicker * numbers.normal();
            filter(response, samples);
        }
        if (p_.white > 0.0) {
            for (Real& sample : samples) sample += p_.white * numbers.normal();
        }
        samples[0] = 0.0;
    }
    if (p_.telegraph != 0.0) {
        auto& switches = drawn->switches_;
        for (Real t = numbers.exponential(p_.capture); t < stop;
             t += numbers.exponential(switches.size() % 2 ? p_.emission : p_.capture)) {
            if (static_cast<Real>(switches.size()) >= kMostSamples) {
                throw std::runtime_error("TRNOISE: the transient has more than 1e7 changes of the telegraph signal");
            }
            switches.push_back(t);
        }
    }
    return drawn;
}

Real NoiseWaveform::evaluate(Real time) const {
    Real value = 0.0;
    if (!samples_.empty() && time > 0.0) {
        const Real x = place(time, p_.step);
        const auto k = std::min(static_cast<std::size_t>(x), samples_.size() - 2);
        const Real part = std::min(x - static_cast<Real>(k), 1.0);
        value = samples_[k] + (samples_[k + 1] - samples_[k]) * part;
    }
    // On a change the value is the one from before it (PulseWaveform::evaluate)
    const Real before = time * (1.0 - 16.0 * std::numeric_limits<Real>::epsilon());
    const auto changes = std::ranges::lower_bound(switches_, before) - switches_.begin();
    return changes % 2 ? value + p_.telegraph : value;
}

void NoiseWaveform::breakpoints(Real t_stop, std::size_t periods, std::vector<Real>& out) const {
    if (!samples_.empty()) multiples(p_.step, p_.step, t_stop, periods, out);
    for (std::size_t k = 0; k < std::min(periods, switches_.size()); ++k) {
        if (switches_[k] < t_stop) out.push_back(switches_[k]);
    }
}

std::shared_ptr<const Waveform> RandomLevelsWaveform::for_transient(Real, Real stop, std::uint64_t seed) const {
    auto drawn = std::make_shared<RandomLevelsWaveform>(*this);
    Numbers numbers(seed);
    drawn->levels_.assign(intervals(stop - delay_, duration_, "TRRANDOM") + 1, second_);
    for (Real& level : drawn->levels_) {
        switch (type_) {
            case Type::UNIFORM: level += first_ * (2.0 * numbers.uniform() - 1.0); break;
            case Type::NORMAL: level += first_ * numbers.normal(); break;
            case Type::EXPONENTIAL: level += numbers.exponential(first_); break;
            case Type::POISSON: level += numbers.poisson(first_); break;
        }
    }
    return drawn;
}

Real RandomLevelsWaveform::evaluate(Real time) const {
    if (levels_.empty() || time <= delay_) return second_;
    // On a change the value is the one from before it: the interval k holds
    // the times in (TD + k TS, TD + (k + 1) TS]
    const Real x = std::ceil(place(time - delay_, duration_));
    if (x < 1.0) return second_;
    return levels_[std::min(static_cast<std::size_t>(x) - 1, levels_.size() - 1)];
}

void RandomLevelsWaveform::breakpoints(Real t_stop, std::size_t periods, std::vector<Real>& out) const {
    multiples(delay_, duration_, t_stop, periods, out);
}

std::uint64_t source_seed(std::uint64_t netlist_seed, const std::string& source) {
    // FNV-1a over the name, then the finalizer of SplitMix64 mixes the seed in
    std::uint64_t hash = 0xcbf29ce484222325u;
    for (const char c : source) {
        hash = (hash ^ static_cast<std::uint64_t>(std::toupper(static_cast<unsigned char>(c)))) * 0x100000001b3u;
    }
    std::uint64_t z = hash + 0x9e3779b97f4a7c15u * (netlist_seed + 1);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9u;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebu;
    return z ^ (z >> 31);
}

}  // namespace kirimaspice::devices
