// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/devices/tline_lossless.hpp
#pragma once
#include "kirimaspice/devices/device.hpp"
#include "kirimaspice/devices/wave_history.hpp"
#include <array>

namespace kirimaspice::devices {

/// Lossless Transmission Line: 4-terminal distributed element
/// Implements Branin's method (method of characteristics) for lossless propagation
///
/// SPICE syntax: TXXXXXXX A+ A- B+ B- Z0=value TD=value
///
/// Physical model:
/// - Characteristic impedance: Z0 [Ω]
/// - Propagation delay: TD [s]
/// - Port A: nodes (A+, A-)
/// - Port B: nodes (B+, B-)
///
/// Governing equations (method of characteristics):
///   I_A(t) = G0 * V_A(t) - G0 * V_B(t-TD) + I_B(t-TD)
///   I_B(t) = G0 * V_B(t) - G0 * V_A(t-TD) + I_A(t-TD)
/// where G0 = 1/Z0
///
/// MNA stamp (companion model):
///   Port A: Conductance G0 to ground + history current source
///   Port B: Conductance G0 to ground + history current source
///
/// History: the waves G0*V + I that went into the two ports (WaveHistory)
class TLineLossless : public Device {
public:
    /// The delay TD: the step is no longer than it (Device::max_time_step)
    Real max_time_step() const override { return td_; }
    std::vector<WaveCorner> sent_corners() const override {
        return {waves_.corner(td_, z0_)};
    }

    TLineLossless(DeviceId id, const std::string& name,
                  NodeId ap, NodeId an, NodeId bp, NodeId bn,
                  Real z0, Real td);

    ~TLineLossless() override = default;

    const std::vector<NodeId>& nodes() const override { return nodes_; }
    /// At DC the current goes along one conductor and back on the other; waves
    /// leave each port by themselves
    std::vector<CurrentPath> current_paths(Flow flow) const override {
        const auto [ap, an, bp, bn] = std::tie(nodes_[0], nodes_[1], nodes_[2], nodes_[3]);
        if (flow == Flow::STEADY) return {{ap, bp, {{bn, an}}}};
        return {{ap, an}, {bp, bn}};
    }

    // DC analysis: open circuit (infinite delay → no DC coupling)
    void stamp_dc_linear(MNASystem& mna,
                        const DenseVector& node_voltages) const override;

    void stamp_dc_nonlinear(MNASystem& /*mna*/,
                           const DenseVector& /*node_voltages*/) const override {
        // Transmission line is linear, no nonlinear contribution
    }

    // Transient analysis: Branin method with history buffer
    void stamp_transient(MNASystem& mna,
                        const DenseVector& node_voltages,
                        Real timestep,
                        IntegrationMethod method,
                        const BDFCoefficients* bdf_coef = nullptr,
                        const TR_BDF2_Coefficients* tr_bdf2_coef = nullptr) const override;

    // AC analysis: Complex admittance (frequency-dependent phase shift)
    void stamp_ac(ComplexMNASystem& sys,
                 Real omega,
                 const DenseVector& dc_solution) const override;

    // State management
    Checkpoint checkpoint() override {
        // The next trial saves its own rejection history before stamping.
        return checkpoint_fields(waves_, current_time_, last_timestep_,
                                 last_stamp_was_first_stage_, last_stamp_was_dc_);
    }

    void save_state() override;
    void restore_state() override;
    void reset_state() override;
    void accept_solution(const DenseVector& node_voltages) override;
    /// The line has been at rest: what enters at time 0 comes with the first step
    void accept_initial_point(const DenseVector& /*node_voltages*/) override { reset_state(); }

    bool is_linear() const override { return true; }
    bool is_dynamic() const override { return true; }

    // Accessors
    Real z0() const { return z0_; }
    Real td() const { return td_; }
    Real g0() const { return g0_; }
    NodeId ap() const { return nodes_[0]; }
    NodeId an() const { return nodes_[1]; }
    NodeId bp() const { return nodes_[2]; }
    NodeId bn() const { return nodes_[3]; }
    BranchId branch_id_port_a() const { return branch_id_port_a_; }
    BranchId branch_id_port_b() const { return branch_id_port_b_; }

    void set_branch_id_port_a(BranchId id) { branch_id_port_a_ = id; }
    void set_branch_id_port_b(BranchId id) { branch_id_port_b_ = id; }

    /// [S] DC coupling of the ports, as an inductor in DC; also the DC wire
    /// of a lossy line without R (TLineLossy::stamp_dc_linear)
    static constexpr Real kDcCoupling = 1e6;

private:
    /// The line has carried these waves for all time up to now
    void start(const std::array<Real, 2>& waves);

    /// The history currents of the ports A and B at a time: the wave that left
    /// the other port TD earlier, G0*V(t-TD) + I(t-TD) of that port
    std::array<Real, 2> incident_currents(Real time) const;

    std::vector<NodeId> nodes_;  // [ap, an, bp, bn]
    Real z0_;   // Characteristic impedance [Ω]
    Real td_;   // Propagation delay [s]
    Real g0_;   // Conductance = 1/Z0 [S]

    // Branch current variables
    BranchId branch_id_port_a_;  // Branch ID for port A current
    BranchId branch_id_port_b_;  // Branch ID for port B current

    WaveHistory<2> waves_;  // G0*V + I [A] into the ports A and B

    // Current time (updated in accept_solution)
    mutable Real current_time_ = 0.0;
    mutable Real last_timestep_ = 0.0;  // Cached from stamp_transient
    mutable bool last_stamp_was_dc_ = false;  // The last stamp was the DC one
    // The last stamp was TR-BDF2's first stage, whose point t_n + gamma h is
    // not a time point of the line (accept_solution)
    mutable bool last_stamp_was_first_stage_ = false;

    // Saved state (for timestep rejection)
    Real current_time_saved_ = 0.0;
};

} // namespace kirimaspice::devices
