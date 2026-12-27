// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/solvers/spectrum.cpp
#include "kirimaspice/solvers/spectrum.hpp"

#include "kirimaspice/util/string_utils.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <numbers>
#include <numeric>
#include <stdexcept>
#include <utility>

namespace kirimaspice::solvers {

EvenTimes::EvenTimes(const std::vector<Real>& from, Real first, Real last, Real step) {
    constexpr Real kMostPoints = 1e8;
    // What is left out by the rounding of a time belongs to it
    constexpr Real kRounding = 1e-6;
    if (!(step > 0.0) || !std::isfinite(step)) throw std::runtime_error(fmt::format("the step {:g} is not above 0", step));
    const Real steps = std::floor((last - first) / step + kRounding);
    if (from.size() < 2 || !(steps >= 1.0)) {
        throw std::runtime_error(fmt::format("there are no two points from {:g} to {:g} with the step {:g}", first, last, step));
    }
    if (steps >= kMostPoints) throw std::runtime_error(fmt::format("{:g} points are more than {:g}", steps + 1.0, kMostPoints));
    if (first < from.front() - kRounding * step || last > from.back() + kRounding * step) {
        throw std::runtime_error(fmt::format("the transient has the times from {:g} to {:g}, and not those from {:g} to {:g}",
                                             from.front(), from.back(), first, last));
    }
    const auto count = static_cast<std::size_t>(steps) + 1;
    times_.reserve(count);
    places_.reserve(count);
    for (std::size_t k = 0, point = 0; k < count; ++k) {
        const Real time = first + static_cast<Real>(k) * step;
        while (point + 2 < from.size() && from[point + 1] <= time) ++point;
        times_.push_back(time);
        places_.push_back({point, std::clamp((time - from[point]) / (from[point + 1] - from[point]), 0.0, 1.0)});
    }
}

TransientResult EvenTimes::values(const TransientResult& of) const {
    TransientResult out;
    out.stats = of.stats;
    out.status = of.status;
    out.timepoints.reserve(times_.size());
    for (std::size_t k = 0; k < times_.size(); ++k) {
        const auto& [point, part] = places_[k];
        const auto &before = of.timepoints[point], &after = of.timepoints[point + 1];
        const auto mixed = [&](const DenseVector& a, const DenseVector& b) {
            DenseVector x(a.size());
            for (std::size_t i = 0; i < a.size(); ++i) x[i] = between(a[i], b[i], part);
            return x;
        };
        out.timepoints.push_back({times_[k], mixed(before.node_voltages, after.node_voltages),
                                  mixed(before.branch_currents, after.branch_currents),
                                  mixed(before.device_values, after.device_values)});
    }
    return out;
}

bool evenly_spaced(std::span<const Real> times) {
    constexpr Real kDeviation = 1e-6;
    if (times.size() < 2) return false;
    const Real step = (times.back() - times.front()) / static_cast<Real>(times.size() - 1);
    for (std::size_t k = 0; k < times.size(); ++k) {
        if (std::abs(times[k] - (times.front() + static_cast<Real>(k) * step)) > kDeviation * step) return false;
    }
    return step > 0.0;
}

namespace {

/// 1 - a[0] cos x + a[1] cos 2x - a[2] cos 3x + a[3] cos 4x
struct CosineWindow {
    const char* name;
    std::array<Real, 4> a;
};
constexpr CosineWindow kCosineWindows[] = {
    {"none", {}},
    {"rectangular", {}},
    {"hanning", {1.0}},
    {"hann", {1.0}},
    {"cosine", {1.0}},
    {"hamming", {0.46 / 0.54}},
    {"blackman", {0.5 / 0.42, 0.08 / 0.42}},
    {"blackmanharris", {0.48829 / 0.35875, 0.14128 / 0.35875, 0.01168 / 0.35875}},
    {"flattop", {1.93, 1.29, 0.388, 0.032}},
};
constexpr const char* kTriangles[] = {"bartlet", "bartlett", "triangle"};
constexpr const char* kGaussian = "gaussian";

auto same_as(const std::string& name) {
    return [&name](const char* known) { return util::equals_icase(known, name); };
}

/// exp(-pi i k^2 / n)
Complex chirp(std::size_t k, std::size_t n) {
    // The angle repeats each 2 n: without the turns it keeps its digits
    const auto square = static_cast<std::uint64_t>(k) * k % (2 * static_cast<std::uint64_t>(n));
    return std::polar(1.0, -std::numbers::pi * static_cast<Real>(square) / static_cast<Real>(n));
}

/// The transform in place, for a power of 2
void transform(std::vector<Complex>& x) {
    const std::size_t n = x.size();
    for (std::size_t i = 1, j = 0; i < n; ++i) {
        std::size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(x[i], x[j]);
    }
    std::vector<Complex> roots(n / 2);
    for (std::size_t k = 0; k < roots.size(); ++k) {
        roots[k] = std::polar(1.0, -2.0 * std::numbers::pi * static_cast<Real>(k) / static_cast<Real>(n));
    }
    for (std::size_t half = 1; half < n; half *= 2) {
        const std::size_t stride = n / (2 * half);
        for (std::size_t block = 0; block < n; block += 2 * half) {
            for (std::size_t k = 0; k < half; ++k) {
                const Complex odd = x[block + half + k] * roots[k * stride];
                x[block + half + k] = x[block + k] - odd;
                x[block + k] += odd;
            }
        }
    }
}

}  // namespace

bool SpectrumWindow::known(const std::string& name) {
    return std::ranges::any_of(kCosineWindows, same_as(name), &CosineWindow::name) ||
           std::ranges::any_of(kTriangles, same_as(name)) || util::equals_icase(name, kGaussian);
}

std::string SpectrumWindow::names() {
    std::string all;
    for (const auto& window : kCosineWindows) all += fmt::format("{}, ", window.name);
    for (const char* name : kTriangles) all += fmt::format("{}, ", name);
    return all + kGaussian;
}

std::vector<Real> SpectrumWindow::factors(std::size_t points) const {
    std::vector<Real> factors(points);
    const Real n = static_cast<Real>(points);
    const auto fill = [&](const auto& factor) {
        for (std::size_t k = 0; k < points; ++k) factors[k] = factor(static_cast<Real>(k) - n + 1.0);  // from the last point
    };
    if (const auto cosine = std::ranges::find_if(kCosineWindows, same_as(name), &CosineWindow::name); cosine != std::end(kCosineWindows)) {
        const auto& a = cosine->a;
        fill([&](Real k) {
            const Real x = 2.0 * std::numbers::pi * k / n;
            return 1.0 - a[0] * std::cos(x) + a[1] * std::cos(2.0 * x) - a[2] * std::cos(3.0 * x) + a[3] * std::cos(4.0 * x);
        });
    } else if (std::ranges::any_of(kTriangles, same_as(name))) {
        fill([&](Real k) { return 2.0 - std::abs(2.0 + 4.0 * k / n); });
    } else if (util::equals_icase(name, kGaussian)) {
        const Real narrow = std::max(order, 2);
        fill([&](Real k) {
            const Real x = points > 1 ? 1.0 + 2.0 * k / (n - 1.0) : 0.0;  // -1 at the first point, 1 at the last
            return 0.83 * narrow * std::exp(-0.5 * narrow * narrow * x * x);
        });
    } else {
        throw std::invalid_argument(fmt::format("no window {}: there are {}", name, names()));
    }
    return factors;
}

std::vector<Complex> discrete_fourier_transform(std::vector<Complex> x) {
    const std::size_t n = x.size();
    if (n < 2) return x;
    if (std::has_single_bit(n)) {
        transform(x);
        return x;
    }
    // Bluestein: k m = (k^2 + m^2 - (m - k)^2) / 2 makes a convolution of the
    // sum, which powers of 2 compute
    const std::size_t size = std::bit_ceil(2 * n - 1);
    std::vector<Complex> a(size), b(size);
    for (std::size_t k = 0; k < n; ++k) {
        const Complex c = chirp(k, n);
        a[k] = x[k] * c;
        b[k] = b[(size - k) % size] = std::conj(c);
    }
    transform(a);
    transform(b);
    // The inverse of the product is the conjugate of the transform of its conjugate
    for (std::size_t k = 0; k < size; ++k) a[k] = std::conj(a[k] * b[k]);
    transform(a);
    for (std::size_t m = 0; m < n; ++m) x[m] = std::conj(a[m]) / static_cast<Real>(size) * chirp(m, n);
    return x;
}

std::vector<Real> spectrum_frequencies(std::size_t points, Real step) {
    std::vector<Real> frequencies(points / 2 + 1);
    for (std::size_t m = 0; m < frequencies.size(); ++m) {
        frequencies[m] = static_cast<Real>(m) / (static_cast<Real>(points) * step);
    }
    return frequencies;
}

std::vector<Complex> amplitude_spectrum(std::span<const Complex> values, std::span<const Real> window) {
    const std::size_t n = values.size();
    std::vector<Complex> x(n);
    for (std::size_t k = 0; k < n; ++k) x[k] = values[k] * window[k];
    x = discrete_fourier_transform(std::move(x));
    x.resize(n / 2 + 1);
    for (std::size_t m = 0; m < x.size(); ++m) {
        // 0 Hz and half the rate stand for themselves, any other also for its negative
        x[m] *= (m == 0 || 2 * m == n ? 1.0 : 2.0) / static_cast<Real>(n);
    }
    return x;
}

std::vector<Complex> amplitudes_at(std::span<const Real> frequencies, std::span<const Complex> values, Real step,
                                   const SpectrumWindow& window) {
    const std::size_t intervals = values.size() - 1;
    const Complex mean = (std::accumulate(values.begin(), values.end(), Complex{}) - 0.5 * (values.front() + values.back())) /
                         static_cast<Real>(intervals);
    std::vector<Complex> x(values.begin(), values.end());
    for (auto& value : x) value -= mean;
    // The window is the same at both ends of the time
    const auto factors = window.factors(intervals);
    x.front() *= 0.5 * factors.back();
    for (std::size_t k = 1; k <= intervals; ++k) x[k] *= factors[k - 1];
    x.back() *= 0.5;

    std::vector<Complex> out;
    out.reserve(frequencies.size());
    for (const Real frequency : frequencies) {
        if (frequency == 0.0) {
            out.push_back(mean);
            continue;
        }
        const Real turn = -2.0 * std::numbers::pi * frequency * step;
        const Complex one = std::polar(1.0, turn);
        Complex sum, factor;
        for (std::size_t k = 0; k <= intervals; ++k) {
            constexpr std::size_t kExact = 64;  // the products between them keep 14 digits
            factor = k % kExact == 0 ? std::polar(1.0, turn * static_cast<Real>(k)) : factor * one;
            sum += x[k] * factor;
        }
        out.push_back(sum * (2.0 / static_cast<Real>(intervals)));
    }
    return out;
}

std::vector<Real> power_density(std::span<const Complex> amplitudes, std::size_t points, Real step) {
    std::vector<Real> density;
    density.reserve(amplitudes.size());
    for (std::size_t m = 0; m < amplitudes.size(); ++m) {
        const Real mean_square = std::norm(amplitudes[m]) * (m == 0 || 2 * m == points ? 1.0 : 0.5);
        density.push_back(mean_square * static_cast<Real>(points) * step);
    }
    return density;
}

std::vector<Real> smoothed(std::span<const Real> values, std::size_t count) {
    const std::size_t before = count / 2, after = count - before;  // [k - before, k + after)
    std::vector<Real> means;
    means.reserve(values.size());
    for (std::size_t k = 0; k < values.size(); ++k) {
        const auto some = values.subspan(k - std::min(before, k), std::min(k + after, values.size()) - (k - std::min(before, k)));
        means.push_back(std::accumulate(some.begin(), some.end(), 0.0) / static_cast<Real>(some.size()));
    }
    return means;
}

}  // namespace kirimaspice::solvers
