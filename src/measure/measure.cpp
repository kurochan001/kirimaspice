// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/measure/measure.cpp
#include "kirimaspice/measure/measure.hpp"
#include "kirimaspice/util/ascii.hpp"
#include "kirimaspice/util/expression_names.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <spdlog/spdlog.h>

namespace kirimaspice::measure {

// =============================================================================
// Main entry point
// =============================================================================

MeasureResult MeasureEngine::evaluate(const MeasureConfig& config, const WaveformData& data) {
    // Validate input data
    if (!data.is_valid()) {
        return MeasureResult::failure_result(config.name,
            "Invalid waveform data: empty or mismatched x/y sizes");
    }

    // Dispatch to appropriate measurement function based on type
    try {
        switch (config.type) {
            case MeasureType::MAX:
                return measure_max(config, data);
            case MeasureType::MIN:
                return measure_min(config, data);
            case MeasureType::MAX_AT:
            case MeasureType::MIN_AT: {
                auto result = config.type == MeasureType::MAX_AT ? measure_max(config, data) : measure_min(config, data);
                if (result.success) {
                    result.with_value = result.value;
                    result.value = *result.at_x;
                    result.at_x.reset();
                    result.unit = config.analysis_type == SimMode::TRANSIENT ? "s"
                                  : config.analysis_type == SimMode::AC      ? "Hz"
                                                                             : "";
                }
                return result;
            }
            case MeasureType::AVG:
                return measure_avg(config, data);
            case MeasureType::RMS:
                return measure_rms(config, data);
            case MeasureType::PP:
                return measure_pp(config, data);
            case MeasureType::INTEG:
                return measure_integ(config, data);
            case MeasureType::FIND:
                return measure_find(config, data);
            case MeasureType::WHEN:
                return measure_when(config, data);
            case MeasureType::DERIV:
                return measure_deriv(config, data);
            case MeasureType::TRIG_TARG:
                // TRIG_TARG requires two waveforms, handle separately
                return MeasureResult::failure_result(config.name,
                    "TRIG_TARG measurement requires separate trigger and target data");
            default:
                return MeasureResult::failure_result(config.name,
                    "Unknown measurement type");
        }
    } catch (const std::exception& e) {
        return MeasureResult::failure_result(config.name,
            std::string("Measurement error: ") + e.what());
    }
}

// =============================================================================
// Statistical measurements (simple)
// =============================================================================

MeasureResult MeasureEngine::measure_max(const MeasureConfig& config,
                                         const WaveformData& data) {
    const auto extreme = extreme_in_range(data, config.from, config.to, true);
    if (!extreme) {
        return MeasureResult::failure_result(config.name, "Invalid measurement range");
    }
    auto result =
        MeasureResult::success_result(config.name, extreme->second, determine_unit(config));
    result.at_x = extreme->first;
    // Record time/frequency where maximum occurred
    if (config.analysis_type == SimMode::TRANSIENT) {
        result.at_time = extreme->first;
    } else if (config.analysis_type == SimMode::AC) {
        result.at_frequency = extreme->first;
    }
    return result;
}

MeasureResult MeasureEngine::measure_min(const MeasureConfig& config,
                                         const WaveformData& data) {
    const auto extreme = extreme_in_range(data, config.from, config.to, false);
    if (!extreme) {
        return MeasureResult::failure_result(config.name, "Invalid measurement range");
    }
    auto result =
        MeasureResult::success_result(config.name, extreme->second, determine_unit(config));
    result.at_x = extreme->first;
    // Record time/frequency where minimum occurred
    if (config.analysis_type == SimMode::TRANSIENT) {
        result.at_time = extreme->first;
    } else if (config.analysis_type == SimMode::AC) {
        result.at_frequency = extreme->first;
    }
    return result;
}

MeasureResult MeasureEngine::measure_avg(const MeasureConfig& config,
                                         const WaveformData& data) {
    // The mean over time (or frequency): the integral over the interval
    // divided by its width, as ngspice-47 measures AVG
    const auto range = integrate_range(data, config.from, config.to, false);
    if (!range) {
        return MeasureResult::failure_result(config.name, "Invalid measurement range");
    }
    const auto [integral, width] = *range;

    return MeasureResult::success_result(config.name, integral / width,
                                         determine_unit(config));
}

MeasureResult MeasureEngine::measure_rms(const MeasureConfig& config,
                                         const WaveformData& data) {
    // sqrt of the mean of y^2 over time (or frequency), as ngspice-47
    // measures RMS
    const auto range = integrate_range(data, config.from, config.to, true);
    if (!range) {
        return MeasureResult::failure_result(config.name, "Invalid measurement range");
    }
    const auto [integral, width] = *range;

    return MeasureResult::success_result(config.name, std::sqrt(integral / width),
                                         determine_unit(config));
}

MeasureResult MeasureEngine::measure_pp(const MeasureConfig& config,
                                        const WaveformData& data) {
    const auto largest = extreme_in_range(data, config.from, config.to, true);
    const auto smallest = extreme_in_range(data, config.from, config.to, false);
    if (!largest || !smallest) {
        return MeasureResult::failure_result(config.name, "Invalid measurement range");
    }
    return MeasureResult::success_result(config.name, largest->second - smallest->second,
                                         determine_unit(config));
}

MeasureResult MeasureEngine::measure_integ(const MeasureConfig& config,
                                           const WaveformData& data) {
    const auto range = integrate_range(data, config.from, config.to, false);
    if (!range) {
        return MeasureResult::failure_result(config.name, "Invalid measurement range");
    }
    const Real integral = range->first;

    // Unit is signal_unit * x_unit (e.g., V*s, A*s)
    std::string unit = determine_unit(config);
    if (config.analysis_type == SimMode::TRANSIENT) {
        unit += "*s";  // Volt-seconds or Ampere-seconds
    } else if (config.analysis_type == SimMode::AC) {
        unit += "*Hz";
    }

    return MeasureResult::success_result(config.name, integral, unit);
}

MeasureResult MeasureEngine::measure_deriv(const MeasureConfig& config,
                                           const WaveformData& data) {
    if (!config.at.has_value()) {
        return MeasureResult::failure_result(config.name,
            "DERIV measurement requires AT specification");
    }

    Real at_x = config.at.value();

    // Find indices around the target x value
    auto it = std::lower_bound(data.x_values.begin(), data.x_values.end(), at_x);
    if (it == data.x_values.begin() || it == data.x_values.end()) {
        return MeasureResult::failure_result(config.name,
            "AT value is outside data range");
    }

    std::size_t idx = std::distance(data.x_values.begin(), it);

    // Calculate derivative using central difference
    Real dx = data.x_values[idx] - data.x_values[idx - 1];
    Real dy = data.y_values[idx] - data.y_values[idx - 1];
    Real derivative = dy / dx;

    // Unit is signal_unit / x_unit (e.g., V/s, A/s)
    std::string unit = determine_unit(config);
    if (config.analysis_type == SimMode::TRANSIENT) {
        unit += "/s";  // V/s or A/s
    } else if (config.analysis_type == SimMode::AC) {
        unit += "/Hz";
    }

    return MeasureResult::success_result(config.name, derivative, unit);
}

// =============================================================================
// Complex measurements (FIND, WHEN, TRIG_TARG)
// =============================================================================

MeasureResult MeasureEngine::measure_find(const MeasureConfig& config,
                                          const WaveformData& data) {
    if (!config.at.has_value()) {
        return MeasureResult::failure_result(config.name,
            "FIND measurement requires AT specification");
    }

    Real at_x = config.at.value();

    // Interpolate signal value at specified x
    auto y_opt = interpolate(data.x_values, data.y_values, at_x);

    if (!y_opt.has_value()) {
        if (config.default_val.has_value()) {
            // Use default value if provided
            return MeasureResult::success_result(config.name, config.default_val.value(),
                                                 determine_unit(config));
        } else {
            return MeasureResult::failure_result(config.name,
                "AT value is outside data range and no default value specified");
        }
    }

    auto result = MeasureResult::success_result(config.name, y_opt.value(),
                                                 determine_unit(config));

    // Record where the measurement was taken
    result.at_x = at_x;
    if (config.analysis_type == SimMode::TRANSIENT) {
        result.at_time = at_x;
    } else if (config.analysis_type == SimMode::AC) {
        result.at_frequency = at_x;
    }

    return result;
}

MeasureResult MeasureEngine::measure_when(const MeasureConfig& config,
                                          const WaveformData& data) {
    const auto crossing = when_crossing(config, data.x_values, data.y_values);
    if (!crossing) {
        if (config.default_val.has_value()) {
            return MeasureResult::success_result(config.name, config.default_val.value(),
                                                 determine_unit(config));
        }
        return MeasureResult::failure_result(config.name, "No crossing found matching criteria");
    }
    auto result = MeasureResult::success_result(
        config.name, *crossing, config.analysis_type == SimMode::TRANSIENT ? "s" : "Hz");
    result.at_x = *crossing;
    if (config.analysis_type == SimMode::TRANSIENT) {
        result.at_time = *crossing;
    } else if (config.analysis_type == SimMode::AC) {
        result.at_frequency = *crossing;
    }
    return result;
}

std::optional<Real> MeasureEngine::when_crossing(const MeasureConfig& config,
                                                 const std::vector<Real>& x_values,
                                                 const std::vector<Real>& y_values) {
    if (x_values.empty()) {
        return std::nullopt;
    }
    const Real from =
        std::max(config.when_td.value_or(x_values.front()), config.from.value_or(x_values.front()));
    const Real to = config.to.value_or(x_values.back());
    return crossing_within(x_values, y_values, config.when_value, config.when_edge,
                           config.when_occurrence, from, to);
}

MeasureResult MeasureEngine::evaluate(const MeasureConfig& config, const Waveforms& waveforms) {
    if (config.type == MeasureType::PARAM) {
        // No waveform is read: it is evaluated from the other measures of
        // its analysis (measure::transient_measures and the others)
        return MeasureResult::failure_result(
            config.name, "a PARAM measure is evaluated with those of its analysis");
    }
    if (waveforms.x.empty()) {
        return MeasureResult::failure_result(config.name, "the analysis has no points");
    }
    const std::string x_unit = config.analysis_type == SimMode::TRANSIENT ? "s" : "Hz";
    std::string missing;
    std::string expression_error;
    // par('<text>'); `left` is the signal that it is compared with, whose
    // letters name the part of the response in AC
    auto expression_wave = [&](const std::string& text, const std::string& left) -> std::optional<std::vector<Real>> {
        try {
            if (!waveforms.par) throw std::runtime_error("no waveform expression evaluator");
            auto y = waveforms.par(text, left);
            if (y.size() != waveforms.x.size()) throw std::runtime_error("waveform length differs from the analysis");
            return y;
        } catch (const std::exception& e) {
            expression_error = "par(" + text + "): " + e.what();
            return std::nullopt;
        }
    };
    auto wave = [&](const std::string& signal) -> std::optional<std::vector<Real>> {
        if (const auto text = util::par_expression(signal)) return expression_wave(*text, "v(");
        auto y = waveforms.y ? waveforms.y(signal) : std::nullopt;
        if (!y || y->size() != waveforms.x.size()) {
            missing = signal;
            return std::nullopt;
        }
        return y;
    };
    auto no_signal = [&]() {
        return MeasureResult::failure_result(config.name, expression_error.empty()
            ? "the analysis has no signal " + missing : expression_error);
    };
    // The waveform whose crossing WHEN takes: its signal, less the signal on
    // its right when it has one (MeasureConfig::when_against)
    auto when_wave = [&]() -> std::optional<std::vector<Real>> {
        const auto& left = config.when_signal.empty() ? config.signal : config.when_signal;
        auto y = wave(left);
        if (!y || (config.when_against.empty() && config.expression.empty())) return y;

        std::optional<std::vector<Real>> against;
        if (config.expression.empty()) {
            against = wave(config.when_against);
        } else {
            against = expression_wave(config.expression, util::par_expression(left) ? "v(" : left);
        }
        if (!against) {
            return std::nullopt;
        }
        for (std::size_t i = 0; i < y->size(); ++i) {
            (*y)[i] -= (*against)[i];
            if (!config.expression.empty() && !std::isfinite((*y)[i])) {
                expression_error = "non-finite waveform difference in WHEN";
                return std::nullopt;
            }
        }
        return y;
    };
    // The x of TRIG or TARG: AT=<x>, or a crossing of its signal from TD on
    auto point = [&](const std::optional<Real>& at, const std::string& signal, Real value,
                     MeasureEdge edge, int occurrence,
                     const std::optional<Real>& td) -> std::optional<Real> {
        if (at) {
            return at;
        }
        const auto y = wave(signal);
        if (!y) {
            return std::nullopt;
        }
        return crossing_within(waveforms.x, *y, value, edge, occurrence,
                               td.value_or(waveforms.x.front()), waveforms.x.back());
    };

    switch (config.type) {
        case MeasureType::TRIG_TARG: {
            const auto trig = point(config.trig_at, config.trig_signal, config.trig_value,
                                    config.trig_edge, config.trig_occurrence, config.trig_td);
            if (!trig) {
                return missing.empty() && expression_error.empty()
                           ? MeasureResult::failure_result(config.name, "Trigger crossing not found")
                           : no_signal();
            }
            const auto targ = point(config.targ_at, config.targ_signal, config.targ_value,
                                    config.targ_edge, config.targ_occurrence, config.targ_td);
            if (!targ) {
                return missing.empty() && expression_error.empty()
                           ? MeasureResult::failure_result(config.name, "Target crossing not found")
                           : no_signal();
            }
            auto result = MeasureResult::success_result(config.name, *targ - *trig, x_unit);
            result.trig_time = *trig;
            result.targ_time = *targ;
            return result;
        }
        case MeasureType::FIND: {
            if (config.at) {
                break;  // FIND <signal> AT=<x> reads one signal, below
            }
            // FIND <signal> WHEN <signal>=<value>: the signal at the crossing
            const auto y = when_wave();
            if (!y) {
                return no_signal();
            }
            const auto x = when_crossing(config, waveforms.x, *y);
            if (!x) {
                return MeasureResult::failure_result(config.name,
                                                     "No crossing found matching criteria");
            }
            const auto found = wave(config.signal);
            if (!found) {
                return no_signal();
            }
            const auto value = interpolate(waveforms.x, *found, *x);
            if (!value) {
                return MeasureResult::failure_result(config.name,
                                                     "No crossing found matching criteria");
            }
            auto result =
                MeasureResult::success_result(config.name, *value, determine_unit(config));
            result.at_x = *x;
            result.at_time = *x;
            return result;
        }
        default:
            break;
    }

    // The measures of one waveform; that of WHEN is the one it names
    const auto y = config.type == MeasureType::WHEN ? when_wave() : wave(config.signal);
    if (!y) {
        return no_signal();
    }
    WaveformData data;
    data.x_values = waveforms.x;
    data.y_values = *y;
    MeasureResult result = evaluate(config, data);
    if (result.success && config.type != MeasureType::FIND && config.type != MeasureType::WHEN) {
        result.range_from =
            std::max(config.from.value_or(data.x_values.front()), data.x_values.front());
        result.range_to = std::min(config.to.value_or(data.x_values.back()), data.x_values.back());
    }
    return result;
}

// Roundoff at one bound must not grow with the distance to the other.
static bool outside_bounds(Real x, Real low, Real high, Real span) {
    const Real low_slack = 1e-9 * std::min(std::abs(low), span);
    const Real high_slack = 1e-9 * std::min(std::abs(high), span);
    return x < low - low_slack || x > high + high_slack;
}

std::optional<Real> MeasureEngine::crossing_within(const std::vector<Real>& x_values,
                                                   const std::vector<Real>& y_values,
                                                   Real threshold, MeasureEdge edge, int occurrence,
                                                   Real from, Real to) {
    if (x_values.size() < 2 || y_values.size() != x_values.size()) {
        return std::nullopt;
    }
    std::optional<Real> last;
    int count = 0;
    for (std::size_t i = 0; i + 1 < y_values.size(); ++i) {
        if (!is_valid_edge(y_values[i], y_values[i + 1], threshold, edge)) {
            continue;
        }
        // On the straight line between the two points, and not outside
        // them by rounding: a point on the threshold is the crossing
        const Real fraction = (threshold - y_values[i]) / (y_values[i + 1] - y_values[i]);
        const Real x = fraction >= 1.0
                           ? x_values[i + 1]
                           : std::clamp(x_values[i] + (x_values[i + 1] - x_values[i]) * fraction,
                                        x_values[i], x_values[i + 1]);
        // A crossing at either end counts within the roundoff of that bound.
        if (outside_bounds(x, from, to, x_values.back() - x_values.front())) {
            continue;
        }
        last = x;
        if (++count == occurrence) {
            return x;
        }
    }
    return occurrence == MeasureConfig::kLastOccurrence ? last : std::nullopt;
}

std::optional<std::pair<Real, Real>> MeasureEngine::extreme_in_range(const WaveformData& data,
                                                                     std::optional<Real> from,
                                                                     std::optional<Real> to,
                                                                     bool largest) {
    const auto& x = data.x_values;
    const auto& y = data.y_values;
    if (x.empty()) {
        return std::nullopt;
    }
    const Real a = std::max(from.value_or(x.front()), x.front());
    const Real b = std::min(to.value_or(x.back()), x.back());
    if (b < a) {
        return std::nullopt;
    }
    std::optional<std::pair<Real, Real>> best;
    auto take = [&](Real at, Real value) {
        // Of equal values the last counts, as in ngspice-45.2: a wave that
        // stays at its maximum is reported at the end of it
        if (!best || (largest ? value >= best->second : value <= best->second)) {
            best = std::pair<Real, Real>{at, value};
        }
    };
    // The ends of the interval, on the straight lines between the points,
    // and every point inside it: between points the waveform is monotonic
    take(a, *interpolate(x, y, a));
    for (std::size_t i = 0; i < x.size(); ++i) {
        if (x[i] > a && x[i] < b) {
            take(x[i], y[i]);
        }
    }
    take(b, *interpolate(x, y, b));
    return best;
}

std::optional<std::pair<Real, Real>> MeasureEngine::integrate_range(
    const WaveformData& data,
    std::optional<Real> from,
    std::optional<Real> to,
    bool squared) {

    // The interval is [FROM, TO] within the data, the whole data by default
    const auto& x = data.x_values;
    const auto& y = data.y_values;
    const Real a = std::max(from.value_or(x.front()), x.front());
    const Real b = std::min(to.value_or(x.back()), x.back());
    if (!(b > a)) {
        return std::nullopt;
    }

    // The trapezoidal rule on the samples inside the interval, with y
    // interpolated linearly at its ends when they fall between samples (at
    // a time held twice, a step, the interval takes the side inside it)
    const auto f = [squared](Real v) { return squared ? v * v : v; };
    const auto inside = std::upper_bound(x.begin(), x.end(), a);
    Real x_prev = a;
    Real f_prev = (inside != x.begin() && *(inside - 1) == a)
                      ? f(y[static_cast<std::size_t>(std::distance(x.begin(), inside)) - 1])
                      : f(*interpolate(x, y, a));
    Real integral = 0.0;
    Real correction = 0.0;
    // Neumaier summation preserves small areas between charging and
    // discharging pulses even when the larger areas cancel later.
    auto add_area = [&](Real area) {
        const Real next = integral + area;
        if (std::isfinite(next)) {
            correction += std::abs(integral) >= std::abs(area)
                ? (integral - next) + area : (area - next) + integral;
        }
        integral = next;
    };
    for (auto it = inside; it != x.end() && *it < b; ++it) {
        const auto i = static_cast<std::size_t>(std::distance(x.begin(), it));
        const Real f_i = f(y[i]);
        add_area((f_prev + f_i) / 2.0 * (x[i] - x_prev));
        x_prev = x[i];
        f_prev = f_i;
    }
    add_area((f_prev + f(*interpolate(x, y, b))) / 2.0 * (b - x_prev));

    return std::pair<Real, Real>{integral + correction, b - a};
}

std::string MeasureEngine::determine_unit(const MeasureConfig& config) {
    // Extract unit from signal name (e.g., "v(out)" -> "V", "i(V1)" -> "A")
    if (config.signal.empty()) {
        return "";
    }

    char first_char = util::to_lower(config.signal[0]);
    if (first_char == 'v') {
        if (config.is_db) {
            return "dB";
        } else if (config.is_phase) {
            return "deg";
        } else {
            return "V";
        }
    } else if (first_char == 'i') {
        if (config.is_db) {
            return "dB";
        } else {
            return "A";
        }
    }

    return "";
}

std::optional<Real> MeasureEngine::interpolate(const std::vector<Real>& x_values,
                                               const std::vector<Real>& y_values,
                                               Real x) {
    if (x_values.empty() || y_values.empty() || x_values.size() != y_values.size()) {
        return std::nullopt;
    }

    // An x that rounding puts just outside the first or the last point is
    // that point: AT=100k on a sweep whose last frequency is 99999.99999
    if (outside_bounds(x, x_values.front(), x_values.back(), x_values.back() - x_values.front())) {
        return std::nullopt;
    }
    x = std::clamp(x, x_values.front(), x_values.back());

    // Find the interval containing x
    auto it = std::lower_bound(x_values.begin(), x_values.end(), x);

    if (it == x_values.end()) {
        // x is exactly at the last point
        return y_values.back();
    }

    if (it == x_values.begin()) {
        // x is exactly at the first point
        return y_values.front();
    }

    std::size_t i1 = std::distance(x_values.begin(), it);
    std::size_t i0 = i1 - 1;

    // On a point its value is the answer, also when the last digits of x were
    // rounded in another way: 0.3 for a sweep's 3 * 0.1. A difference to the
    // neighbour would drown a value far below it, as a leakage current
    const Real rounding = 4.0 * std::numeric_limits<Real>::epsilon() * std::abs(x);
    if (x_values[i1] - x <= rounding) return y_values[i1];
    if (x - x_values[i0] <= rounding) return y_values[i0];

    // Perform linear interpolation
    Real x0 = x_values[i0];
    Real x1 = x_values[i1];
    Real y0 = y_values[i0];
    Real y1 = y_values[i1];

    Real y_interp = linear_interpolate(x0, y0, x1, y1, x);

    return y_interp;
}

Real MeasureEngine::linear_interpolate(Real x0, Real y0, Real x1, Real y1, Real x) {
    // From the nearer point
    return x - x0 < x1 - x ? y0 + (y1 - y0) * (x - x0) / (x1 - x0) : y1 - (y1 - y0) * (x1 - x) / (x1 - x0);
}

bool MeasureEngine::is_valid_edge(Real y_before, Real y_after, Real threshold, MeasureEdge edge) {
    bool crosses = (y_before < threshold && y_after >= threshold) ||
                   (y_before > threshold && y_after <= threshold);

    if (!crosses) return false;

    switch (edge) {
        case MeasureEdge::CROSS:
            return true;
        case MeasureEdge::RISE:
            return y_before < threshold && y_after >= threshold;
        case MeasureEdge::FALL:
            return y_before > threshold && y_after <= threshold;
    }

    return false;
}

} // namespace kirimaspice::measure
