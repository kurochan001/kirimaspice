// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/devices/frequency_response.hpp
#pragma once
#include "kirimaspice/devices/device.hpp"
#include "kirimaspice/devices/rational_response.hpp"
#include "kirimaspice/devices/wave_history.hpp"

#include <atomic>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace kirimaspice::devices {

/// A transfer function given at some frequencies.
class FrequencyTable {
public:
    struct Entry {
        Real frequency;  ///< [Hz], rising from entry to entry, the first at least 0
        Real magnitude;  ///< at least 0
        Real phase;      ///< [rad], not reduced to one turn
    };

    /// The table of a filter with a delay [s] behind it, which takes
    /// 2 pi f delay off each phase
    /// @throws std::invalid_argument if there is no entry or one is not as above
    explicit FrequencyTable(std::vector<Entry> entries, Real delay = 0.0);

    /// The entries of a table of real and imaginary parts: between two of
    /// them the phase takes the shorter way
    static std::vector<Entry> from_complex(const std::vector<std::pair<Real, Complex>>& values);

    /// The value at a frequency [Hz]. Between two entries the magnitude in
    /// decibels and the phase are linear in the frequency, so that a delay
    /// stays one. A magnitude of 0 has neither: beside it the magnitude itself
    /// is linear, with the phase of the other entry. Outside the table it is
    /// the value of the nearest end.
    Complex at(Real frequency) const;

    /// With the delay in the phases
    const std::vector<Entry>& entries() const { return entries_; }
    Real delay() const { return delay_; }
    Real first() const { return entries_.front().frequency; }
    Real last() const { return entries_.back().frequency; }

private:
    std::vector<Entry> entries_;
    Real delay_;
};

/// The table of an E or G line with FREQ: V(out) = H(f) V(in), both to ground,
/// where the parser puts the expression into `in` as a current and the source
/// of the line reads `out`. Each node has 1 S to ground.
///
/// AC takes the table itself, and an operating point the real part of H(0). A
/// transient takes the response in time that belongs to the table (fit_response),
/// with every filter of its sum going on exactly for an input that is linear
/// between the time points, as in the lossy line.
class FrequencyResponse : public Device {
public:
    FrequencyResponse(DeviceId id, const std::string& name, NodeId out, NodeId in, FrequencyTable table);

    const std::vector<NodeId>& nodes() const override { return nodes_; }
    std::vector<CurrentPath> current_paths(Flow) const override { return {{nodes_[0], NODE_GND}, {nodes_[1], NODE_GND}}; }

    void stamp_dc_linear(MNASystem& mna, const DenseVector& node_voltages) const override;
    void stamp_dc_nonlinear(MNASystem&, const DenseVector&) const override {}
    void stamp_transient(MNASystem& mna, const DenseVector& node_voltages, Real timestep, IntegrationMethod method,
                         const BDFCoefficients* bdf_coef = nullptr,
                         const TR_BDF2_Coefficients* tr_bdf2_coef = nullptr) const override;
    void stamp_ac(ComplexMNASystem& sys, Real omega, const DenseVector& dc_solution) const override;

    bool rhs_rows_covered_by_matrix() const override { return true; }
    bool is_linear() const override { return true; }
    bool is_dynamic() const override { return true; }

    /// Finds the response in time, for the first transient
    /// @throws DeviceEvaluationError if none is near to the table
    void set_transient_times(Real step, Real stop, std::uint64_t seed) override;
    /// A delay reads the input from the accepted points, as a transmission line
    Real max_time_step() const override;
    std::vector<WaveCorner> sent_corners() const override;

    Checkpoint checkpoint() override;
    void save_state() override;
    void restore_state() override;
    void reset_state() override;
    void accept_solution(const DenseVector& node_voltages) override;
    void accept_operating_point(const DenseVector& node_voltages) override;
    void accept_initial_point(const DenseVector& node_voltages) override;

private:
    /// H at a frequency, with a warning the first time that it is outside the table
    Complex response(Real frequency) const;
    /// The element of the netlist that this device belongs to
    std::string element() const { return name().substr(0, name().find('#')); }

    /// What an accepted point leaves to the next step
    struct State {
        Real time = 0.0;
        Real input = 0.0;
        std::vector<Complex> filtered;  // of each term of the response
    };
    /// Over a step, output = slope * input at its end + past
    struct Step {
        Real length = -1.0;  // -1: none
        Real slope = 0.0;
        Real past = 0.0;
    };
    /// The filters after a duration in which their input went from one value to
    /// another in a straight line
    void pass(std::vector<Complex>& filtered, Real duration, Real from, Real to) const;
    const Step& prepare(Real length) const;

    std::vector<NodeId> nodes_;  // [out, in]
    FrequencyTable table_;
    std::optional<RationalResponse> in_time_;
    State state_, saved_;
    WaveHistory<1> inputs_;  // with a delay
    mutable Step step_;
    mutable Real last_timestep_ = 0.0;
    // The last stamp was TR-BDF2's first stage, whose point lies between two
    // time points; the second stage steps the whole length (accept_solution)
    mutable bool last_stamp_was_first_stage_ = false;
    /// The AC analysis stamps a device for several frequencies at once
    mutable std::atomic<bool> warned_below_ = false, warned_above_ = false;
};

} // namespace kirimaspice::devices
