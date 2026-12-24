// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/devices/rational_response.cpp
#include "kirimaspice/devices/rational_response.hpp"

#include "kirimaspice/core/eigenvalues.hpp"
#include "kirimaspice/devices/frequency_response.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numbers>
#include <optional>
#include <stdexcept>
#include <utility>

namespace kirimaspice::devices {

Complex RationalResponse::at(Real frequency) const {
    const Complex s(0.0, 2.0 * std::numbers::pi * frequency);
    Complex sum = steady;
    // rate / (s + rate) - 1 without the difference
    for (const Term& term : terms) {
        sum -= term.weight * s / (s + term.rate);
        if (term.rate.imag() != 0.0) sum -= std::conj(term.weight) * s / (s + std::conj(term.rate));
    }
    return delay > 0.0 ? sum * std::exp(-s * delay) : sum;
}

namespace {

constexpr Real kInfinity = std::numeric_limits<Real>::infinity();
constexpr Real kGoal = 1e-3;           // the deviation aimed at
constexpr Real kSmallest = 1e-9;       // of the largest magnitude, also allowed at each value
constexpr Real kMeasured = 30.0;       // times the goal: a table with the noise of a measurement
constexpr int kIterations = 10;
constexpr std::array kOrders{1, 2, 3, 4, 5, 6, 8, 10, 12, 16, 20, 24, 32, 48, 64};

/// What a fit is asked for
enum class Goal {
    EACH_VALUE,     // the entries, each to a fraction of itself
    LARGEST_VALUE,  // the entries, to a fraction of the largest
    STRAIGHT_LINES  // that, and the table's straight lines between the entries
};

struct Sample {
    Real x;            // the frequency over the table's last
    Complex value;
    Real tolerance;
    bool of_table;     // an entry, or between two
};

/// The poles in the unit of the table's last angular frequency; complex ones
/// in pairs, the one with the positive imaginary part first
using Poles = std::vector<Complex>;

/// The sum of a[i] b[i] from `first` on, in four sums that go side by side
Real product(const DenseVector& a, const DenseVector& b, std::size_t first) {
    std::array<Real, 4> sum{};
    std::size_t i = first;
    for (; i + 4 <= a.size(); i += 4) {
        for (std::size_t k = 0; k < 4; ++k) sum[k] += a[i + k] * b[i + k];
    }
    for (; i < a.size(); ++i) sum[0] += a[i] * b[i];
    return (sum[0] + sum[1]) + (sum[2] + sum[3]);
}

/// The least squares solution of the columns a times x = b, by Householder's
/// reflections. A column that depends on those before it gets 0.
DenseVector least_squares(std::vector<DenseVector> a, DenseVector b) {
    const std::size_t n = a.size(), m = b.size();
    DenseVector size(n), diagonal(n, 0.0), x(n, 0.0);
    for (std::size_t j = 0; j < n; ++j) {
        size[j] = std::sqrt(product(a[j], a[j], 0));
        if (size[j] > 0.0) {
            for (Real& value : a[j]) value /= size[j];
        }
    }
    const std::size_t steps = std::min(n, m);
    for (std::size_t j = 0; j < steps; ++j) {
        DenseVector& v = a[j];
        const Real square = product(v, v, j);
        const Real length = std::sqrt(square);
        if (!(length > 1e-14)) continue;
        diagonal[j] = v[j] > 0.0 ? -length : length;
        const Real half = square - v[j] * diagonal[j];  // of v^T v below
        v[j] -= diagonal[j];
        const auto reflect = [&](DenseVector& c) {
            const Real sum = product(v, c, j) / half;
            for (std::size_t i = j; i < m; ++i) c[i] -= sum * v[i];
        };
        for (std::size_t k = j + 1; k < n; ++k) reflect(a[k]);
        reflect(b);
    }
    for (std::size_t j = steps; j-- > 0;) {
        if (diagonal[j] == 0.0) continue;
        Real sum = b[j];
        for (std::size_t k = j + 1; k < n; ++k) sum -= a[k][j] * x[k];
        x[j] = sum / diagonal[j];
    }
    for (std::size_t j = 0; j < n; ++j) {
        if (size[j] > 0.0) x[j] /= size[j];
    }
    return x;
}

/// Call use(k, first, second) for each pole: the functions of s = j x whose
/// real multiples make a response real, 1/(s - p) of a real pole, and of a
/// pair the sum and j times the difference of both. `of(p)` is the function
/// of one pole.
template <typename Function, typename Use>
void for_each_basis(const Poles& poles, Function of, Use use) {
    for (std::size_t k = 0; k < poles.size(); ++k) {
        if (poles[k].imag() == 0.0) {
            use(k, of(poles[k]));
        } else {
            const Complex upper = of(poles[k]), lower = of(std::conj(poles[k]));
            use(k, upper + lower);
            use(k + 1, Complex(0.0, 1.0) * (upper - lower));
            ++k;
        }
    }
}

/// One step of the iteration: with the present poles p, sigma = d + sum of
/// c / (s - p) and sigma H = d' + sum of c' / (s - p) in the least squares;
/// the zeros of sigma are the poles of H. The mean of sigma's real part is
/// held at 1, so that it does not vanish. Nothing if the numbers fail.
/// No pole is slower than `slowest`.
std::optional<Poles> relocated(const std::vector<Sample>& samples, const Poles& poles, Real slowest, bool& settled) {
    const std::size_t n = poles.size(), m = samples.size();
    std::vector<DenseVector> a(2 * n + 2, DenseVector(2 * m + 1, 0.0));
    DenseVector b(2 * m + 1, 0.0);
    Real norm = 0.0;
    for (std::size_t i = 0; i < m; ++i) {
        const Complex s(0.0, samples[i].x);
        const Real weight = 1.0 / samples[i].tolerance;
        const Complex h = samples[i].value * weight;
        norm += std::norm(h);
        const auto put = [&](std::size_t column, Complex value) {
            a[column][2 * i] = value.real();
            a[column][2 * i + 1] = value.imag();
        };
        for_each_basis(poles, [&](Complex p) { return 1.0 / (s - p); }, [&](std::size_t k, Complex f) {
            put(k, f * weight);
            put(n + 1 + k, -f * h);
            a[n + 1 + k][2 * m] += f.real();
        });
        put(n, weight);
        put(2 * n + 1, -h);
    }
    const Real mean = std::sqrt(norm) / static_cast<Real>(m);
    for (std::size_t k = 0; k < n; ++k) a[n + 1 + k][2 * m] *= mean;
    a[2 * n + 1][2 * m] = b[2 * m] = mean * static_cast<Real>(m);
    const DenseVector c = least_squares(std::move(a), std::move(b));

    Real constant = c[2 * n + 1];
    if (!std::isfinite(constant)) return std::nullopt;
    if (std::abs(constant) < 1e-8) constant = std::copysign(1e-8, constant);
    // The zeros of sigma are the eigenvalues of A - b c^T / d of its
    // realization in real numbers
    std::vector<DenseVector> matrix(n, DenseVector(n, 0.0));
    Real change = 0.0;
    for (std::size_t k = 0; k < n; ++k) {
        const auto row = [&](std::size_t i, Real input) {
            for (std::size_t j = 0; j < n; ++j) matrix[i][j] -= input * c[n + 1 + j] / constant;
        };
        change = std::max(change, std::abs(c[n + 1 + k] / constant) / std::abs(poles[k]));
        matrix[k][k] += poles[k].real();
        if (poles[k].imag() == 0.0) {
            row(k, 1.0);
        } else {
            matrix[k + 1][k + 1] += poles[k].real();
            matrix[k][k + 1] += poles[k].imag();
            matrix[k + 1][k] -= poles[k].imag();
            row(k, 2.0);
            change = std::max(change, std::abs(c[n + 2 + k] / constant) / std::abs(poles[k]));
            ++k;
        }
    }
    settled = change < 1e-7;
    if (!std::isfinite(change)) return std::nullopt;
    Poles next;
    try {
        for (Complex p : core::eigenvalues(matrix)) {
            if (p.imag() < 0.0) continue;
            // Stable, and not so slow or so little damped that it is none
            p.real(-std::max({std::abs(p.real()), 1e-9 * std::abs(p), slowest}));
            next.push_back(p);
            if (p.imag() > 0.0) next.push_back(std::conj(p));
        }
    } catch (const std::runtime_error&) {  // they did not converge
        return std::nullopt;
    }
    if (next.size() != n) return std::nullopt;
    return next;
}

/// Poles to start from, spread as the samples are: weakly damped pairs
Poles first_poles(const std::vector<Sample>& samples, std::size_t n) {
    const auto inside = static_cast<std::size_t>(std::ranges::count(samples, true, &Sample::of_table));
    const auto place = [&](Real share) { return samples[static_cast<std::size_t>(share * static_cast<Real>(inside - 1))].x; };
    Poles poles;
    if (n < 3) {
        for (std::size_t k = 0; k < n; ++k) {
            poles.emplace_back(-1e-3 - place(static_cast<Real>(k + 1) / static_cast<Real>(n + 1)), 0.0);
        }
        return poles;
    }
    const std::size_t pairs = n / 2;
    for (std::size_t k = 0; k < pairs; ++k) {
        const Real x = std::max(place((static_cast<Real>(k) + 0.5) / static_cast<Real>(pairs)), 1e-6) *
                       (1.0 + 1e-3 * static_cast<Real>(k));
        poles.emplace_back(-x / 30.0, x);
        poles.push_back(std::conj(poles.back()));
    }
    if (n % 2 == 1) poles.emplace_back(-1e-3 - place(0.5), 0.0);
    return poles;
}

/// The response with these poles that is nearest to the samples, with a rate
/// in the unit of the poles. H(0) is `steady` if given, or free.
RationalResponse with_poles(const std::vector<Sample>& samples, const Poles& poles, std::optional<Real> steady) {
    const std::size_t n = poles.size(), m = samples.size();
    std::vector<DenseVector> a(steady ? n : n + 1, DenseVector(2 * m, 0.0));
    DenseVector b(2 * m);
    for (std::size_t i = 0; i < m; ++i) {
        const Complex s(0.0, samples[i].x);
        const Real weight = 1.0 / samples[i].tolerance;
        for_each_basis(poles, [&](Complex p) { return -s / (s - p); }, [&](std::size_t k, Complex f) {
            a[k][2 * i] = f.real() * weight;
            a[k][2 * i + 1] = f.imag() * weight;
        });
        if (!steady) a[n][2 * i] = weight;
        const Complex h = (samples[i].value - steady.value_or(0.0)) * weight;
        b[2 * i] = h.real();
        b[2 * i + 1] = h.imag();
    }
    const DenseVector c = least_squares(std::move(a), std::move(b));
    RationalResponse out;
    out.steady = steady ? *steady : c[n];
    for (std::size_t k = 0; k < n; ++k) {
        const bool pair = poles[k].imag() != 0.0;
        out.terms.push_back({-poles[k], pair ? Complex(c[k], c[k + 1]) : Complex(c[k], 0.0)});
        if (pair) ++k;
    }
    return out;
}

/// The fits of one table
class Fitter {
public:
    explicit Fitter(const FrequencyTable& given)
        : given_(given), table_(without_leaps(given)), entries_(table_.entries()),
          last_(given.last() > 0.0 ? given.last() : 1.0) {
        for (const auto& entry : entries_) largest_ = std::max(largest_, entry.magnitude);
    }

    FittedResponse best() const {
        if (largest_ == 0.0) return {};
        std::vector<Candidate> found;
        for (const Goal goal : {Goal::EACH_VALUE, Goal::LARGEST_VALUE, Goal::STRAIGHT_LINES}) {
            std::optional<Candidate> met;
            for (const Real delay : delays()) {
                Candidate candidate = simplest(goal, delay, met ? met->order : kAnyOrder);
                if (!(candidate.ratio <= 1.0)) {
                    found.push_back(std::move(candidate));
                    continue;
                }
                met = std::move(candidate);
                // The delay that the table was given with stands, unless the
                // table has more of it, which shows as fewer poles
                if (met->order == 0 || !tries_given_delay()) break;
            }
            if (met) return result(*met);
        }
        // The values of a measurement have a noise that no response follows.
        // One near to each of them is better than one near to the large ones.
        const auto measured = std::ranges::min_element(found, {}, [](const Candidate& c) {
            return c.goal == Goal::EACH_VALUE ? c.ratio : kInfinity;
        });
        if (measured->goal == Goal::EACH_VALUE && measured->ratio <= kMeasured) return result(*measured);
        return result(*std::ranges::min_element(found, {}, &Candidate::error));
    }

private:
    static constexpr std::size_t kAnyOrder = std::numeric_limits<std::size_t>::max();

    struct Candidate {
        Goal goal;
        std::size_t order = 0;  // the number of poles
        RationalResponse response;
        Real ratio = kInfinity;  // the largest deviation over its tolerance
        Real error = kInfinity;  // over the largest magnitude, within the table
        Real error_frequency = 0.0;
    };

    /// A phase that rises by more than half a turn from one entry to the next,
    /// before the delay that the table was given with, has been brought back
    /// into one turn, as instruments write it. At the entries it is the same.
    static FrequencyTable without_leaps(const FrequencyTable& table) {
        constexpr Real kTurn = 2.0 * std::numbers::pi;
        auto entries = table.entries();
        Real back = 0.0;
        for (std::size_t i = 1; i < entries.size(); ++i) {
            const auto& before = table.entries()[i - 1];
            const Real rise = entries[i].phase - before.phase +
                              kTurn * (entries[i].frequency - before.frequency) * table.delay();
            if (rise > 0.5 * kTurn) back += kTurn * std::round(rise / kTurn);
            entries[i].phase -= back;
        }
        return FrequencyTable(std::move(entries));
    }

    /// The phase of a value near 0 says nothing
    bool has_phase(std::size_t i) const {
        return entries_[i].magnitude > kSmallest * largest_ && entries_[i + 1].magnitude > kSmallest * largest_;
    }
    Real group_delay(std::size_t i) const {
        const auto &a = entries_[i], &b = entries_[i + 1];
        return (a.phase - b.phase) / (2.0 * std::numbers::pi * (b.frequency - a.frequency));
    }

    /// If the phase, less a delay, turns by more than a half from one entry to
    /// the next, the entries alone do not show it
    bool turns_between(Real delay) const {
        for (std::size_t i = 0; i + 1 < entries_.size(); ++i) {
            const Real turns = (group_delay(i) - delay) * (entries_[i + 1].frequency - entries_[i].frequency);
            if (has_phase(i) && std::abs(turns) > 0.5005) return true;
        }
        return false;
    }

    /// One that changes no value by more than the goal would only limit the step
    bool tries_given_delay() const { return 2.0 * std::numbers::pi * given_.delay() * last_ > kGoal; }

    /// The delays to take out of the table before the fit: that which the table
    /// was given with; none; that of the phase far above the poles; the least
    /// anywhere. A response with a delay needs many poles without it, and has a
    /// limit of its step with it.
    std::vector<Real> delays() const {
        std::vector<Real> out;
        const Real given = given_.delay();
        if (tries_given_delay()) out.push_back(given);
        out.push_back(0.0);
        std::vector<std::size_t> parts;
        for (std::size_t i = 0; i + 1 < entries_.size(); ++i) {
            if (has_phase(i)) parts.push_back(i);
        }
        if (parts.empty()) return out;
        const auto matters = [&](Real delay) {
            return 2.0 * std::numbers::pi * delay * last_ > 0.5 && !(std::abs(delay - given) <= 1e-6 * given);
        };
        // There a response has the group delay T + a / f^2
        const auto middle = [&](std::size_t i) { return 0.5 * (entries_[i].frequency + entries_[i + 1].frequency); };
        const std::size_t high = parts.back();
        const auto low = std::ranges::find_if(parts.rbegin(), parts.rend(),
                                              [&](std::size_t i) { return middle(i) <= 0.6 * middle(high); });
        if (low != parts.rend()) {
            const Real f2 = middle(high) * middle(high), g2 = middle(*low) * middle(*low);
            const Real far = (f2 * group_delay(high) - g2 * group_delay(*low)) / (f2 - g2);
            if (matters(far)) out.push_back(far);
        }
        Real least = kInfinity;
        for (const std::size_t i : parts) least = std::min(least, group_delay(i));
        if (matters(least)) out.push_back(least);
        return out;
    }

    /// The table, less a delay, as samples with the tolerance of each
    std::vector<Sample> samples(Goal goal, Real delay) const {
        std::vector<Sample> out;
        const std::size_t n = entries_.size();
        const auto add = [&](Real f, Complex value, Real tolerance, bool of_table) {
            out.push_back({f / last_, value * std::polar(1.0, 2.0 * std::numbers::pi * f * delay), tolerance, of_table});
        };
        const auto tolerance = [&](Real magnitude) {
            return goal == Goal::EACH_VALUE ? kGoal * magnitude + kSmallest * largest_ : kGoal * largest_;
        };
        for (std::size_t i = 0; i < n; ++i) {
            const auto& entry = entries_[i];
            add(entry.frequency, std::polar(entry.magnitude, entry.phase), tolerance(entry.magnitude), true);
            if (goal != Goal::STRAIGHT_LINES || i + 1 == n) continue;
            // Between two entries as many as the curve needs
            const auto& next = entries_[i + 1];
            const Complex rise = log_value(i + 1) - log_value(i);
            Real parts = std::max(std::abs(rise.real()), std::abs(rise.imag())) / 0.4;
            if (entry.frequency > 0.0) parts = std::max(parts, std::log(next.frequency / entry.frequency) / 0.5);
            const int count = std::clamp(static_cast<int>(std::ceil(parts)), 2, 1000);
            for (int k = 1; k < count; ++k) {
                const Real share = static_cast<Real>(k) / count;
                const Real f = std::lerp(entry.frequency, next.frequency, share);
                const Complex value = table_.at(f);
                add(f, value, kGoal * largest_ + doubt(i, share) * std::abs(value), true);
            }
        }
        // Above the table the last value holds, the less surely the farther
        const auto& end = entries_.back();
        if (end.frequency > 0.0) {
            for (const Real factor : {1.02, 1.05, 1.1, 1.2, 1.4, 1.7, 2.0, 3.0, 5.0, 10.0, 30.0, 100.0}) {
                // The phase of the end after the delay has been taken out
                const Complex value = std::polar(end.magnitude, end.phase - 2.0 * std::numbers::pi * end.frequency *
                                                                                (factor - 1.0) * delay);
                add(factor * end.frequency, value,
                    tolerance(end.magnitude) + end.magnitude * std::min(1.0, 10.0 * (factor - 1.0)), false);
            }
        }
        return out;
    }

    Complex log_value(std::size_t i) const {
        return {std::log(std::max(entries_[i].magnitude, 1e-6 * largest_)), entries_[i].phase};
    }

    /// How far a smooth curve through the entries may be from the straight
    /// line between i and i + 1, as a fraction of the value there: its bend
    /// there is the smaller one of those at both ends, 0 without two
    Real doubt(std::size_t i, Real share) const {
        if (i == 0 || i + 2 >= entries_.size()) return 0.0;
        const auto slope = [&](std::size_t k) {
            return (log_value(k + 1) - log_value(k)) / (entries_[k + 1].frequency - entries_[k].frequency);
        };
        const auto bend = [&](std::size_t k) {
            return std::abs(slope(k) - slope(k - 1)) * 2.0 / (entries_[k + 1].frequency - entries_[k - 1].frequency);
        };
        const Real width = entries_[i + 1].frequency - entries_[i].frequency;
        return std::min(bend(i), bend(i + 1)) * width * width * share * (1.0 - share);
    }

    /// The response of the lowest order that meets the goal, or of that from
    /// which on more poles bring little; one below `limit`
    Candidate simplest(Goal goal, Real delay, std::size_t limit) const {
        if (goal != Goal::STRAIGHT_LINES && turns_between(delay)) return {goal, 0, {}};
        const auto wanted = samples(goal, delay);
        const bool from_zero = entries_.front().frequency == 0.0;
        const Real steady = given_.at(0.0).real();
        // Below a table that starts above 0 Hz an integrator may be a slow pole
        const Real first = entries_.front().frequency;
        const Real slowest = from_zero ? 1e-12 : 1e-4 * first / last_;
        std::vector<Candidate> tried;
        const auto judge = [&](std::size_t order, RationalResponse response) {
            Candidate candidate{goal, order, {}, 0.0, 0.0, 0.0};
            for (const Sample& sample : wanted) {
                const Real f = sample.x / (2.0 * std::numbers::pi);
                const Real ratio = std::abs(response.at(f) - sample.value) / sample.tolerance;
                candidate.ratio = ratio <= candidate.ratio ? candidate.ratio : ratio;
            }
            // From the unit of the table's last angular frequency
            for (auto& term : response.terms) term.rate *= 2.0 * std::numbers::pi * last_;
            response.delay = delay;
            if (!from_zero && response.steady != steady) {
                // The operating point has the first value of the table for that
                // at 0 Hz: a pole far below the table leads from one to the other
                const Real step = response.steady - steady;
                const Real slow = std::min(1e-3, 1e-4 * entries_.front().magnitude / std::abs(step));
                response.terms.push_back({std::max(slow, 1e-9) * 2.0 * std::numbers::pi * first, -step});
                response.steady = steady;
            }
            candidate.response = std::move(response);
            if (!std::isfinite(candidate.ratio)) candidate.ratio = kInfinity;
            tried.push_back(std::move(candidate));
        };
        judge(0, with_poles(wanted, {}, from_zero ? std::optional(steady) : std::nullopt));
        Real least = tried.back().ratio;
        int in_vain = 0;
        for (const int order : kOrders) {
            const auto n = static_cast<std::size_t>(order);
            if (least <= 1.0 || in_vain >= 4 || n >= limit) break;
            if (goal != Goal::STRAIGHT_LINES && 2 * n > entries_.size()) break;
            if (n > wanted.size()) break;
            Poles poles = first_poles(wanted, n);
            bool settled = false, failed = false;
            for (int k = 0; k < kIterations && !settled && !failed; ++k) {
                auto next = relocated(wanted, poles, slowest, settled);
                failed = !next;
                if (next) poles = std::move(*next);
            }
            if (failed) continue;
            judge(n, with_poles(wanted, poles, from_zero ? std::optional(steady) : std::nullopt));
            const Real ratio = tried.back().ratio;
            in_vain = ratio < 0.5 * least || least > 100.0 ? 0 : in_vain + 1;
            least = std::min(least, ratio);
        }
        Candidate& chosen = *std::ranges::find_if(tried, [&](const Candidate& c) {
            return c.ratio <= (least <= 1.0 ? 1.0 : goal == Goal::STRAIGHT_LINES ? least : 1.5 * least);
        });
        look_between(chosen);
        return std::move(chosen);
    }

    /// Call look(f, i, share) at frequencies in each part of the table, more
    /// closely than the samples of a fit
    template <typename Look>
    void for_each_frequency(Look look) const {
        const std::size_t n = entries_.size();
        look(entries_.front().frequency, std::size_t{0}, 0.0);
        const std::size_t parts = std::clamp<std::size_t>(20000 / n, 8, 64);
        for (std::size_t i = 0; i + 1 < n; ++i) {
            for (std::size_t k = 1; k <= parts; ++k) {
                const Real share = static_cast<Real>(k) / static_cast<Real>(parts);
                look(std::lerp(entries_[i].frequency, entries_[i + 1].frequency, share), i, share);
            }
        }
    }

    /// The deviation of a candidate from the table. A pole that serves one
    /// sample may stand out between two.
    void look_between(Candidate& candidate) const {
        if (!std::isfinite(candidate.ratio)) return;
        const bool lines = candidate.goal == Goal::STRAIGHT_LINES;
        bool stands_out = false;
        for_each_frequency([&](Real f, std::size_t i, Real share) {
            const bool entry = share == 0.0 || share == 1.0;
            const Complex value = candidate.response.at(f);
            if (!(std::abs(value) <= 10.0 * largest_)) stands_out = true;
            if (!entry && !lines) return;
            const Complex wanted = table_.at(f);
            Real error = std::abs(value - wanted) / largest_;
            if (!entry) error -= doubt(i, share) * std::abs(wanted) / largest_;
            if (error > candidate.error) {
                candidate.error = error;
                candidate.error_frequency = f;
            }
        });
        if (lines && candidate.error > 10.0 * kGoal) candidate.ratio = std::max(candidate.ratio, 2.0);
        if (stands_out) candidate.ratio = candidate.error = kInfinity;
    }

    FittedResponse result(const Candidate& candidate) const {
        FittedResponse out{candidate.response, candidate.error, candidate.error_frequency, 0.0, 0.0};
        for_each_frequency([&](Real f, std::size_t, Real) {
            const Real error = std::abs(candidate.response.at(f) - given_.at(f)) / largest_;
            if (error > out.between) {
                out.between = error;
                out.between_frequency = f;
            }
        });
        return out;
    }

    const FrequencyTable& given_;
    FrequencyTable table_;
    const std::vector<FrequencyTable::Entry>& entries_;  // of table_
    Real last_;
    Real largest_ = 0.0;
};

}  // namespace

FittedResponse fit_response(const FrequencyTable& table) { return Fitter(table).best(); }

}  // namespace kirimaspice::devices
