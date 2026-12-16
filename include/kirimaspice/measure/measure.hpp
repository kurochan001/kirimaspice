// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/measure/measure.hpp
#pragma once

#include "kirimaspice/core/matrix_types.hpp"
#include "kirimaspice/core/types.hpp"

#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace kirimaspice::measure {

/// Waveform data for measurement (time or frequency domain)
struct WaveformData {
    std::vector<Real> x_values;  ///< Independent variable (time [s] or frequency [Hz])
    std::vector<Real> y_values;  ///< Dependent variable (signal value)
    std::string x_label;         ///< Label for x-axis (e.g., "time", "frequency")
    std::string y_label;         ///< Label for y-axis (e.g., "v(out)", "i(V1)")

    /// Check if data is valid
    bool is_valid() const {
        return !x_values.empty() && x_values.size() == y_values.size();
    }

    /// Get data size
    std::size_t size() const { return x_values.size(); }
};

/// The waveforms of one analysis, by the name of a signal: the x axis they
/// share (time or frequency), and y for a signal as the netlist writes it
/// (v(out), i(V1)), nothing for a signal the analysis does not have. A
/// measure that reads two signals (TRIG and TARG, FIND ... WHEN) takes them
/// from here.
struct Waveforms {
    std::vector<Real> x;
    std::function<std::optional<std::vector<Real>>(const std::string& signal)> y;
    /// Evaluate a par expression on these points. In AC, the left signal
    /// selects the part of the linearized response to compare.
    std::function<std::vector<Real>(const std::string& expression, const std::string& left)> par;
};

/// MeasureEngine: Evaluates .measure statements on waveform data
/// Supports all SPICE-compatible measurement types:
/// - TRIG-TARG: Delay between trigger and target crossings
/// - FIND: Value at specific time/frequency
/// - WHEN: Time/frequency when condition is met
/// - MAX, MIN, AVG, RMS, PP, INTEG: Statistical measurements
class MeasureEngine {
public:
    /// Evaluate a measurement on waveform data
    /// @param config Measurement configuration
    /// @param data Waveform data (time/frequency vs signal)
    /// @return Measurement result
    static MeasureResult evaluate(const MeasureConfig& config, const WaveformData& data);

    /// Evaluates a measure on the waveforms of its analysis, as ngspice-45.2
    /// evaluates .MEAS:
    /// - TRIG ... TARG ...: the x of the target less the x of the trigger,
    ///   each a crossing of its signal (VAL, RISE/FALL/CROSS, TD) or AT=<x>;
    ///   negative when the target comes first.
    /// - WHEN <signal>=<value>: the x of the crossing, among those from TD
    ///   and FROM on and up to TO.
    /// - FIND <signal> WHEN ...: the signal at that x. FIND <signal> AT=<x>
    ///   and the measures over a range read one signal, as evaluate() above.
    /// Between two points a waveform is the straight line through them. A
    /// signal the analysis does not have, and a crossing that does not
    /// occur, fail the measure with a message.
    static MeasureResult evaluate(const MeasureConfig& config, const Waveforms& waveforms);

private:
    // =========================================================================
    // Core measurement implementations
    // =========================================================================

    /// FIND measurement: value at specific time/frequency
    static MeasureResult measure_find(const MeasureConfig& config,
                                      const WaveformData& data);

    /// WHEN measurement: time/frequency when condition is met
    static MeasureResult measure_when(const MeasureConfig& config,
                                      const WaveformData& data);

    /// MAX measurement: maximum value in range
    static MeasureResult measure_max(const MeasureConfig& config,
                                     const WaveformData& data);

    /// MIN measurement: minimum value in range
    static MeasureResult measure_min(const MeasureConfig& config,
                                     const WaveformData& data);

    /// AVG measurement: mean over time (or frequency) in range
    static MeasureResult measure_avg(const MeasureConfig& config,
                                     const WaveformData& data);

    /// RMS measurement: root of the mean of y^2 over time (or frequency) in range
    static MeasureResult measure_rms(const MeasureConfig& config,
                                     const WaveformData& data);

    /// PP measurement: peak-to-peak value (MAX - MIN)
    static MeasureResult measure_pp(const MeasureConfig& config,
                                    const WaveformData& data);

    /// INTEG measurement: integral (area under curve)
    static MeasureResult measure_integ(const MeasureConfig& config,
                                       const WaveformData& data);

    /// DERIV measurement: derivative at specific point
    static MeasureResult measure_deriv(const MeasureConfig& config,
                                       const WaveformData& data);

    // =========================================================================
    // Helper functions
    // =========================================================================

    /// The x of the crossing that a WHEN asks for in a waveform: among the
    /// crossings from TD and FROM on and up to TO (crossing_within). WHEN and
    /// FIND ... WHEN both take it from here.
    static std::optional<Real> when_crossing(const MeasureConfig& config, const std::vector<Real>& x_values,
                                             const std::vector<Real>& y_values);

    /// The x at which a signal crosses a threshold: the crossing number
    /// `occurrence` (MeasureConfig::kLastOccurrence: the last) of the given
    /// edge among those with from <= x <= to, on the straight lines between
    /// the points. A crossing on an end of the interval counts.
    static std::optional<Real> crossing_within(const std::vector<Real>& x_values,
                                               const std::vector<Real>& y_values, Real threshold,
                                               MeasureEdge edge, int occurrence, Real from, Real to);

    /// The largest (or smallest) value of the waveform over [from, to],
    /// the ends of the interval included by interpolation, and its x, the
    /// last one where the waveform has that value more than once;
    /// nothing when the interval does not meet the data
    static std::optional<std::pair<Real, Real>> extreme_in_range(const WaveformData& data,
                                                                 std::optional<Real> from,
                                                                 std::optional<Real> to, bool largest);

    /// Interpolate signal value at specific x on the straight line between
    /// the two points around it
    /// @param x_values Independent variable
    /// @param y_values Dependent variable
    /// @param x Target x value
    /// @return Interpolated y value, or empty if x is out of range
    static std::optional<Real> interpolate(const std::vector<Real>& x_values,
                                           const std::vector<Real>& y_values,
                                           Real x);

    /// Linear interpolation between two points (fallback for edge cases)
    static Real linear_interpolate(Real x0, Real y0, Real x1, Real y1, Real x);

    /// Integral of y, or of y^2, over [from, to] by the trapezoidal rule,
    /// with y interpolated linearly at from and to when they fall between
    /// samples; from and to default to the ends of the data and are kept
    /// within them. AVG, RMS and INTEG all integrate through it.
    /// @return (integral, to - from), or empty when the interval has no width
    static std::optional<std::pair<Real, Real>> integrate_range(const WaveformData& data,
                                                                std::optional<Real> from,
                                                                std::optional<Real> to,
                                                                bool squared);

    /// Check if crossing is valid for specified edge type
    static bool is_valid_edge(Real y_before, Real y_after, Real threshold, MeasureEdge edge);

    /// Determine unit based on measurement type and signal
    static std::string determine_unit(const MeasureConfig& config);
};

} // namespace kirimaspice::measure
