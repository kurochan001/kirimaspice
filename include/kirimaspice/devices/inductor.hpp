// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/devices/inductor.hpp
#pragma once
#include <algorithm>
#include <cmath>
#include "kirimaspice/core/device_utils.hpp"
#include "kirimaspice/devices/device.hpp"
#include "kirimaspice/devices/value_scaling.hpp"
#include <optional>

namespace kirimaspice::devices {

/// Inductor: Linear 2-terminal dynamic device
/// V = L * dI/dt
/// In a transient its companion over a time step is the Norton form
/// I = G_eq * V + I_eq, by the transient's method
/// (device_utils::inductor_companion)
class Inductor : public Device {
public:
    Inductor(DeviceId id, const std::string& name,
             NodeId np, NodeId nn, Real inductance);

    ~Inductor() override = default;

    const std::vector<NodeId>& nodes() const override { return nodes_; }

    // DC analysis: inductor is short circuit
    void stamp_dc_linear(MNASystem& mna,
                        const DenseVector& /*node_voltages*/) const override {
        // Short circuit in DC analysis
        // Treat as very small resistor (R = 1μΩ → G = 1e6 S)
        // Note: Too large values (>1e9) cause numerical conditioning issues
        // and prevent Newton-Raphson convergence (max_change=0 symptom)
        // 1e6 provides good balance: small voltage drop (<0.1μV) + stable convergence
        if (stamp_without_inductance(mna, mna.G)) return;
        const Real g_large = kDcConductance;

        NodeId np = nodes_[0];
        NodeId nn = nodes_[1];

        // Convert node IDs to MNA indices (GND=0 → no entry, node_id → index = id-1)
        auto np_idx = (np == NODE_GND) ? -1 : static_cast<int>(np - 1);
        auto nn_idx = (nn == NODE_GND) ? -1 : static_cast<int>(nn - 1);

        // Stamp conductance matrix
        if (np_idx >= 0) {
            mna.G.add_entry(np_idx, np_idx, g_large);
            if (nn_idx >= 0) {
                mna.G.add_entry(np_idx, nn_idx, -g_large);
            }
        }

        if (nn_idx >= 0) {
            mna.G.add_entry(nn_idx, nn_idx, g_large);
            if (np_idx >= 0) {
                mna.G.add_entry(nn_idx, np_idx, -g_large);
            }
        }
    }

    void stamp_dc_nonlinear(MNASystem& /*mna*/,
                           const DenseVector& /*node_voltages*/) const override {
        // Inductor is linear
    }

    /// The conductance of the inductor's DC model, a short of 1 µΩ: larger
    /// values (> 1e9) spoil the conditioning, and 1e6 S keeps the voltage
    /// drop below 0.1 µV for currents up to 0.1 A
    static constexpr Real kDcConductance = 1e6;

    /// The transient starts with the current of the DC short (Device::
    /// accept_operating_point)
    void accept_operating_point(const DenseVector& node_voltages) override;

    // Transient analysis: the companion of the step, by the method
    void stamp_transient(MNASystem& mna,
                        const DenseVector& node_voltages,
                        Real timestep,
                        IntegrationMethod method,
                        const BDFCoefficients* bdf_coef = nullptr,
                        const TR_BDF2_Coefficients* tr_bdf2_coef = nullptr) const override;

    // AC analysis: stamp admittance Y_L = 1/(jωL)
    void stamp_ac(ComplexMNASystem& sys,
                 Real omega,
                 const DenseVector& dc_solution) const override;

    bool rhs_rows_covered_by_matrix() const override { return true; }
    bool is_linear() const override { return true; }
    bool is_dynamic() const override { return true; }
    /// 0 H is a short in every analysis, which has no admittance
    bool needs_own_branch() const override { return inductance_ == 0.0; }

    // State management
    Checkpoint checkpoint() override {
        return checkpoint_fields(current_prev_, voltage_prev_, current_prev2_, current_prev3_,
                                 flux_, last_timestep_,
                                 current_gamma_, voltage_gamma_, step_, first_stage_);
    }

    void save_state() override;
    void restore_state() override;
    void reset_state() override;
    void accept_solution(const DenseVector& node_voltages) override;

    Real get_flux() const override { return flux_; }

    // Physical quantity-based error estimation
    void append_charges(const DenseVector& node_voltages, std::vector<Real>& charges) const override;

    /// Normalized local truncation error of a flux: the difference between
    /// the flux predicted from the previous point and the flux of the new
    /// solution, relative to the larger of the two plus chgtol (per second).
    /// Inductor and MutualInductance both use it.
    // Accessors
    Real inductance() const { return inductance_; }

    /// IC= of the element line: the current from np through the inductor to
    /// nn at the start of a transient under UIC (apply_initial_condition),
    /// of one copy
    void set_initial_condition(Real current) { initial_current_ = current; }
    std::optional<Real> initial_condition() const { return initial_current_; }
    void apply_initial_condition() override;
    NodeId np() const { return nodes_[0]; }
    NodeId nn() const { return nodes_[1]; }

    /// SCALE and the temperature coefficients (ValueScaling)
    void set_scaling(const ValueScaling& scaling);
    void set_temperature(Real kelvin) override;
    void set_parallel_copies(Real copies) override;

    // Sensitivity analysis: Parameter access. "L" is the value of one copy at
    // TNOM, without SCALE
    std::optional<Real> get_parameter(const std::string& param_name) const override;
    bool set_parameter(const std::string& param_name, Real value) override;
    std::vector<std::string> get_perturbable_parameters() const override;

    // Accessor for coupled elements
    Real current_prev() const { return current_prev_; }
    Real current_prev2() const { return current_prev2_; }
    Real current_prev3() const { return current_prev3_; }
    Real current_gamma() const { return current_gamma_; }
    Real voltage_prev() const { return voltage_prev_; }
    Real voltage_gamma() const { return voltage_gamma_; }
    Real last_timestep() const { return last_timestep_; }
    /// The currents of the history as the companion of a step takes them
    /// (device_utils::inductor_companion): those accepted at the last three
    /// time points, or, in TR-BDF2's second stage, the point of its first
    /// stage before them. MutualInductance stamps a coupling from the same
    /// currents.
    struct CurrentHistory {
        Real i1, i2, i3;
    };
    CurrentHistory current_history(IntegrationMethod method,
                                   const TR_BDF2_Coefficients* tr_bdf2) const;
    /// Add a coupling's current (MutualInductance::accept_solution) to the
    /// point the last accept_solution recorded: the gamma point after the
    /// first stage of TR-BDF2, the new time point otherwise
    void add_current_delta(Real delta);
    void set_current_prev(Real i) { current_prev_ = i; }
    void set_current_prev2(Real i) { current_prev2_ = i; }
    void set_current_prev3(Real i) { current_prev3_ = i; }
    void set_voltage_prev(Real v) { voltage_prev_ = v; }
    void set_coupled(bool c) { is_coupled_ = c; }

private:
    void apply_scaling();
    /// Stamps the short of an inductor of 0 H, and true. One that has become
    /// another than 0 H leaves its branch without a current.
    template<class System, class Matrix>
    bool stamp_without_inductance(System& system, Matrix& matrix) const {
        if (!own_branch()) return false;
        const int row = own_row(system);
        if (inductance_ != 0.0) {
            matrix.add_entry(row, row, 1.0);
            return false;
        }
        device_utils::stamp_resistance_with_branch(matrix, nodes_[0] == NODE_GND ? -1 : static_cast<int>(nodes_[0] - 1),
                                                   nodes_[1] == NODE_GND ? -1 : static_cast<int>(nodes_[1] - 1), row,
                                                   device_utils::kLeastResistance);
        return true;
    }

    std::optional<Real> initial_current_;  // IC= (A)
    std::vector<NodeId> nodes_;  // [np, nn]
    Real inductance_;    // Inductance (H) of all copies at the element's temperature
    Real nominal_inductance_;  // of one copy at TNOM, without SCALE
    ValueScaling scaling_;
    Real temperature_ = 300.15;  // [K]

    // State variables
    mutable Real current_prev_;  // I(t) - current at previous timestep
    mutable Real voltage_prev_;  // V(t) - voltage at previous timestep (for Trapezoidal)
    mutable Real current_prev2_; // I(t-Δt) - current at t-Δt (for BDF2)
    mutable Real current_prev3_; // I(t-2Δt) - current at t-2Δt (for BDF3)
    mutable Real current_saved_; // Saved current for restore
    mutable Real voltage_saved_; // Saved voltage for restore
    mutable Real current_saved2_; // Saved I(t-Δt) for restore
    mutable Real current_saved3_; // Saved I(t-2Δt) for restore
    mutable Real flux_;          // Φ = L * I (current)
    mutable Real flux_saved_;
    mutable Real last_timestep_; // Last timestep used (for accept_solution)
    mutable Real timestep_saved_;  // Saved timestep for restore

    // TR-BDF2 intermediate state (Stage 1 gamma-point solution)
    mutable Real current_gamma_;  // I(t + γΔt) - current at gamma point (Stage 1 solution)
    mutable Real voltage_gamma_;  // V(t + γΔt) - voltage at gamma point (Stage 1 solution)
    mutable Real current_gamma_saved_;  // Saved gamma current for restore
    mutable Real voltage_gamma_saved_;  // Saved gamma voltage for restore
    mutable bool is_coupled_;     // Flag: true if part of a mutual inductance pair

    /// The step last stamped: the current g v + i_eq from np to nn
    /// (device_utils::inductor_companion), which accept_solution and
    /// append_charges take the new point's current from, and whether it was
    /// TR-BDF2's first stage
    mutable device_utils::InductorCompanion step_;
    mutable bool first_stage_ = false;
};

} // namespace kirimaspice::devices
