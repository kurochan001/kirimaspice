// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/devices/frequency_response.hpp
#pragma once
#include "kirimaspice/devices/device.hpp"

#include <atomic>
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

    /// @throws std::invalid_argument if there is no entry or one is not as above
    explicit FrequencyTable(std::vector<Entry> entries);

    /// The entries of a table of real and imaginary parts: between two of
    /// them the phase takes the shorter way
    static std::vector<Entry> from_complex(const std::vector<std::pair<Real, Complex>>& values);

    /// The value at a frequency [Hz]. Between two entries the magnitude in
    /// decibels and the phase are linear in the frequency, so that a delay
    /// stays one. A magnitude of 0 has neither: beside it the magnitude itself
    /// is linear, with the phase of the other entry. Outside the table it is
    /// the value of the nearest end.
    Complex at(Real frequency) const;

    Real first() const { return entries_.front().frequency; }
    Real last() const { return entries_.back().frequency; }

private:
    std::vector<Entry> entries_;
};

/// The table of an E or G line with FREQ: V(out) = H(f) V(in), both to ground,
/// where the parser puts the expression into `in` as a current and the source
/// of the line reads `out`. Each node has 1 S to ground.
///
/// An operating point has the real part of H(0). A transient is an error, as
/// the table gives no response in time.
class FrequencyResponse : public Device {
public:
    FrequencyResponse(DeviceId id, const std::string& name, NodeId out, NodeId in, FrequencyTable table);

    const std::vector<NodeId>& nodes() const override { return nodes_; }

    void stamp_dc_linear(MNASystem& mna, const DenseVector& node_voltages) const override;
    void stamp_dc_nonlinear(MNASystem&, const DenseVector&) const override {}
    [[noreturn]] void stamp_transient(MNASystem& mna, const DenseVector& node_voltages, Real timestep,
                                      IntegrationMethod method, const BDFCoefficients* bdf_coef = nullptr,
                                      const TR_BDF2_Coefficients* tr_bdf2_coef = nullptr) const override;
    void stamp_ac(ComplexMNASystem& sys, Real omega, const DenseVector& dc_solution) const override;

    bool rhs_rows_covered_by_matrix() const override { return true; }
    bool is_linear() const override { return true; }
    bool is_dynamic() const override { return false; }

private:
    /// H at a frequency, with a warning the first time that it is outside the table
    Complex response(Real frequency) const;
    /// The element of the netlist that this device belongs to
    std::string element() const { return name().substr(0, name().find('#')); }

    std::vector<NodeId> nodes_;  // [out, in]
    FrequencyTable table_;
    /// The AC analysis stamps a device for several frequencies at once
    mutable std::atomic<bool> warned_below_ = false, warned_above_ = false;
};

} // namespace kirimaspice::devices
