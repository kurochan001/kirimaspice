// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/devices/capacitor.hpp
#pragma once
#include "kirimaspice/core/device_utils.hpp"
#include "kirimaspice/devices/device.hpp"
#include "kirimaspice/devices/value_scaling.hpp"
#include <optional>

namespace kirimaspice::devices {

/// Capacitor: Linear 2-terminal dynamic device
/// I = C * dV/dt
/// In a transient its companion over a time step is I = G_eq * V + I_eq,
/// by the transient's method (device_utils::capacitor_companion)
class Capacitor : public Device {
public:
    Capacitor(DeviceId id, const std::string& name,
              NodeId np, NodeId nn, Real capacitance);

    ~Capacitor() override = default;

    const std::vector<NodeId>& nodes() const override { return nodes_; }
    std::vector<CurrentPath> current_paths(Flow flow) const override {
        if (flow == Flow::STEADY || capacitance_ == 0.0) return {};
        return {{nodes_[0], nodes_[1]}};
    }

    // DC analysis: capacitor is open circuit
    void stamp_dc_linear(MNASystem& /*mna*/,
                        const DenseVector& /*node_voltages*/) const override {
        // Open circuit in DC analysis
    }

    void stamp_dc_nonlinear(MNASystem& /*mna*/,
                           const DenseVector& /*node_voltages*/) const override {
        // Capacitor is linear
    }

    // Transient analysis: the companion of the step, by the method
    void stamp_transient(MNASystem& mna,
                        const DenseVector& node_voltages,
                        Real timestep,
                        IntegrationMethod method,
                        const BDFCoefficients* bdf_coef = nullptr,
                        const TR_BDF2_Coefficients* tr_bdf2_coef = nullptr) const override;

    // AC analysis: stamp admittance Y_C = jωC
    void stamp_ac(ComplexMNASystem& sys,
                 Real omega,
                 const DenseVector& dc_solution) const override;

    bool rhs_rows_covered_by_matrix() const override { return true; }
    bool is_linear() const override { return true; }
    bool is_dynamic() const override { return true; }

    // State management
    Checkpoint checkpoint() override {
        return checkpoint_fields(history_, step_, first_stage_);
    }

    void save_state() override { saved_ = history_; }
    void restore_state() override { history_ = saved_; }
    void reset_state() override;
    void accept_solution(const DenseVector& node_voltages) override;

    Real get_charge() const override { return capacitance_ * history_.v1; }

    // Physical quantity-based error estimation
    void append_charges(const DenseVector& node_voltages, std::vector<Real>& charges) const override;

    // Accessors
    Real capacitance() const { return capacitance_; }

    /// IC= of the element line: the voltage from np to nn at the start of a
    /// transient under UIC (apply_initial_condition)
    void set_initial_condition(Real voltage) { initial_voltage_ = voltage; }
    std::optional<Real> initial_condition() const { return initial_voltage_; }
    void apply_initial_condition() override;
    NodeId np() const { return nodes_[0]; }
    NodeId nn() const { return nodes_[1]; }

    /// SCALE and the temperature coefficients (ValueScaling)
    void set_scaling(const ValueScaling& scaling);
    void set_temperature(Real kelvin) override;
    void set_parallel_copies(Real copies) override;

    // Sensitivity analysis: Parameter access. "C" is the value of one copy at
    // TNOM, without SCALE
    std::optional<Real> get_parameter(const std::string& param_name) const override;
    bool set_parameter(const std::string& param_name, Real value) override;
    std::vector<std::string> get_perturbable_parameters() const override;

private:
    void apply_scaling();

    std::vector<NodeId> nodes_;  // [np, nn]
    Real capacitance_;    // Capacitance (F) of all copies at the element's temperature
    Real nominal_capacitance_;  // of one copy at TNOM, without SCALE
    ValueScaling scaling_;
    Real temperature_ = 300.15;  // [K]
    std::optional<Real> initial_voltage_;  // IC= (V)

    /// The accepted time points before the present step
    struct History {
        Real v1 = 0.0, v2 = 0.0, v3 = 0.0;  ///< The voltages at the last three, the newest first
        Real i1 = 0.0;                      ///< The current at the last one
        Real v_gamma = 0.0;                 ///< The voltage after the first stage of TR-BDF2
        bool started = false;               ///< One has been accepted
    };
    History history_, saved_;

    /// The step last stamped: the current g v + i_eq from np to nn
    /// (device_utils::capacitor_companion), which accept_solution takes the
    /// accepted point's current from, and whether it was TR-BDF2's first stage
    mutable device_utils::CapacitorCompanion step_;
    mutable bool first_stage_ = false;
};

} // namespace kirimaspice::devices
