// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/devices/capacitor.cpp
#include "kirimaspice/devices/capacitor.hpp"
#include "kirimaspice/core/constants.hpp"
#include <spdlog/spdlog.h>
#include <stdexcept>

namespace kirimaspice::devices {

Capacitor::Capacitor(DeviceId id, const std::string& name,
                     NodeId np, NodeId nn, Real capacitance)
    : Device(id, name, DeviceType::CAPACITOR)
    , nodes_{np, nn}
    , capacitance_(capacitance)
    , nominal_capacitance_(capacitance)
    , voltage_prev_(0.0)
    , current_prev_(0.0)
    , voltage_prev2_(0.0)  // For BDF2
    , voltage_prev3_(0.0)  // For BDF3
    , voltage_saved_(0.0)
    , current_saved_(0.0)
    , voltage_saved2_(0.0)  // For BDF2
    , voltage_saved3_(0.0)  // For BDF3
    , charge_(0.0)
    , charge_saved_(0.0)
    , timestep_(1e-9)  // Default timestep
    , last_method_(IntegrationMethod::BACKWARD_EULER)  // Default method
    , timestep_saved_(1e-9)  // Initialize saved timestep
    , method_saved_(IntegrationMethod::BACKWARD_EULER)  // Initialize saved method
    , first_accept_(true)  // initialize to true
    , voltage_gamma_(0.0)  // TR-BDF2 intermediate state
    , current_gamma_(0.0)
    , voltage_gamma_saved_(0.0)
    , current_gamma_saved_(0.0) {

    if (capacitance <= 0.0) {
        throw std::runtime_error("Capacitor capacitance must be positive: " + name);
    }

    spdlog::debug("Created capacitor {} (np={}, nn={}, C={}F)",
                  name, np, nn, capacitance_);
}

device_utils::CapacitorCompanion Capacitor::companion() const {
    // The point of TR-BDF2's first stage is kept beside the history
    // (accept_solution), so its second stage takes that point and the last
    // time point as the two newest voltages
    const bool second_stage =
        last_method_ == IntegrationMethod::TR_BDF2 && tr_bdf2_ && tr_bdf2_->stage == 2;
    return device_utils::capacitor_companion(
        last_method_, capacitance_, timestep_, second_stage ? voltage_gamma_ : voltage_prev_,
        second_stage ? voltage_prev_ : voltage_prev2_, voltage_prev3_, current_prev_,
        bdf_ ? &*bdf_ : nullptr, tr_bdf2_ ? &*tr_bdf2_ : nullptr);
}

void Capacitor::stamp_transient(MNASystem& mna, const DenseVector& node_voltages, Real timestep,
                                IntegrationMethod method, const BDFCoefficients* bdf_coef,
                                const TR_BDF2_Coefficients* tr_bdf2_coef) const {
    (void)node_voltages;
    // The step, which accept_solution takes the current from
    timestep_ = timestep;
    last_method_ = method;
    bdf_ = bdf_coef ? std::optional<BDFCoefficients>(*bdf_coef) : std::nullopt;
    tr_bdf2_ = tr_bdf2_coef ? std::optional<TR_BDF2_Coefficients>(*tr_bdf2_coef) : std::nullopt;

    // The current g v + i_eq from np to nn over this step, by the method
    // (device_utils::capacitor_companion)
    const device_utils::CapacitorCompanion cc = companion();
    const NodeId np = nodes_[0];
    const NodeId nn = nodes_[1];
    device_utils::stamp_capacitor_companion(mna, (np == NODE_GND) ? -1 : static_cast<int>(np - 1),
                                            (nn == NODE_GND) ? -1 : static_cast<int>(nn - 1), cc.g,
                                            cc.i_eq, 1.0);
}

void Capacitor::save_state() {
    charge_saved_ = charge_;
    first_accept_saved_ = first_accept_;
    voltage_saved_ = voltage_prev_;
    current_saved_ = current_prev_;
    voltage_saved2_ = voltage_prev2_;
    voltage_saved3_ = voltage_prev3_;
    timestep_saved_ = timestep_;
    method_saved_ = last_method_;
    // TR-BDF2 gamma-point state
    voltage_gamma_saved_ = voltage_gamma_;
    current_gamma_saved_ = current_gamma_;
}

void Capacitor::restore_state() {
    charge_ = charge_saved_;
    first_accept_ = first_accept_saved_;
    voltage_prev_ = voltage_saved_;
    current_prev_ = current_saved_;
    voltage_prev2_ = voltage_saved2_;
    voltage_prev3_ = voltage_saved3_;
    timestep_ = timestep_saved_;
    last_method_ = method_saved_;
    // TR-BDF2 gamma-point state
    voltage_gamma_ = voltage_gamma_saved_;
    current_gamma_ = current_gamma_saved_;
}

void Capacitor::reset_state() {
    // Reset all state variables to initial values
    first_accept_ = true;
    voltage_prev_ = 0.0;
    current_prev_ = 0.0;
    voltage_prev2_ = 0.0;
    voltage_prev3_ = 0.0;
    voltage_saved_ = 0.0;
    current_saved_ = 0.0;
    voltage_saved2_ = 0.0;
    voltage_saved3_ = 0.0;
    charge_ = 0.0;
    charge_saved_ = 0.0;
    first_accept_saved_ = true;
    voltage_gamma_ = 0.0;  // TR-BDF2 gamma point voltage
    current_gamma_ = 0.0;  // TR-BDF2 gamma point current
    voltage_gamma_saved_ = 0.0;
    current_gamma_saved_ = 0.0;
    timestep_ = 1e-9;  // Default timestep
    last_method_ = IntegrationMethod::BACKWARD_EULER;
    bdf_.reset();
    tr_bdf2_.reset();

    spdlog::trace("[{}] reset_state: all state variables reset to initial values", name_);
}

void Capacitor::apply_initial_condition() {
    if (!initial_voltage_) {
        return;
    }
    // The capacitor at rest at its IC: that voltage at every point of its
    // history, no current
    voltage_prev_ = voltage_prev2_ = voltage_prev3_ = voltage_gamma_ = *initial_voltage_;
    current_prev_ = current_gamma_ = 0.0;
    charge_ = capacitance_ * *initial_voltage_;
}

void Capacitor::accept_solution(const DenseVector& node_voltages) {
    const NodeId np = nodes_[0];
    const NodeId nn = nodes_[1];
    const Real v_np = (np == NODE_GND) ? 0.0 : node_voltages[np];
    const Real v_nn = (nn == NODE_GND) ? 0.0 : node_voltages[nn];
    const Real voltage_new = v_np - v_nn;

    // The current of the companion that ended at this point
    const device_utils::CapacitorCompanion cc = companion();
    const Real current_new = cc.g * voltage_new + cc.i_eq;

    if (last_method_ == IntegrationMethod::TR_BDF2 && tr_bdf2_ && tr_bdf2_->stage == 1) {
        // The point of TR-BDF2's first stage, at t + gamma dt: kept beside
        // the history, which moves on after the second stage
        voltage_gamma_ = voltage_new;
        current_gamma_ = current_new;
        return;
    }
    current_prev_ = current_new;

    voltage_prev3_ = voltage_prev2_;
    voltage_prev2_ = voltage_prev_;
    voltage_prev_ = voltage_new;

    if (first_accept_) {
        // The operating point has no preceding interval from which to infer current.
        current_prev_ = 0.0;
        first_accept_ = false;
    }
    charge_ = capacitance_ * voltage_prev_;

    spdlog::trace("{} accept: V_prev={:.6e}, V_prev2={:.6e}, V_prev3={:.6e}, I_prev={:.6e}", name_,
                  voltage_prev_, voltage_prev2_, voltage_prev3_, current_prev_);
}

void Capacitor::append_charges(const DenseVector& node_voltages, std::vector<Real>& charges) const {
    charges.push_back(capacitance_ * (core::accepted_node_voltage(node_voltages, nodes_[0]) -
                                      core::accepted_node_voltage(node_voltages, nodes_[1])));
}

void Capacitor::stamp_ac(ComplexMNASystem& sys,
                        Real omega,
                        const DenseVector& /*dc_solution*/) const {
    // AC analysis: Capacitor admittance Y_C = jωC
    // In frequency domain: I = jωC * V

    NodeId np = nodes_[0];
    NodeId nn = nodes_[1];

    // Complex admittance: Y_C = 0 + j(ωC)
    Complex Y_C(0.0, omega * capacitance_);

    // Convert node IDs to MNA indices
    auto np_idx = (np == NODE_GND) ? -1 : static_cast<int>(np - 1);
    auto nn_idx = (nn == NODE_GND) ? -1 : static_cast<int>(nn - 1);

    // Stamp admittance matrix (same pattern as resistor)
    if (np_idx >= 0) {
        sys.Y.add_entry(np_idx, np_idx, Y_C);
        if (nn_idx >= 0) {
            sys.Y.add_entry(np_idx, nn_idx, -Y_C);
        }
    }

    if (nn_idx >= 0) {
        sys.Y.add_entry(nn_idx, nn_idx, Y_C);
        if (np_idx >= 0) {
            sys.Y.add_entry(nn_idx, np_idx, -Y_C);
        }
    }

    spdlog::trace("Capacitor {} AC stamp: Y_C = j*{:.3e} (ω={:.3e} rad/s, C={:.3e} F)",
                  name_, omega * capacitance_, omega, capacitance_);
}

// ========== Sensitivity Analysis: Parameter Access ==========

void Capacitor::apply_scaling() {
    capacitance_ = nominal_capacitance_ * scaling_.at(temperature_, name_) * parallel_copies();
}

void Capacitor::set_scaling(const ValueScaling& scaling) {
    scaling_ = scaling;
    apply_scaling();
}

void Capacitor::set_temperature(Real kelvin) {
    temperature_ = kelvin;
    apply_scaling();
}

void Capacitor::set_parallel_copies(Real copies) {
    Device::set_parallel_copies(copies);
    apply_scaling();
}

std::optional<Real> Capacitor::get_parameter(const std::string& param_name) const {
    if (primary_parameter(param_name, "capacitance", "C")) {
        return nominal_capacitance_;
    }
    if (param_name == "tc1") return scaling_.tc1;
    if (param_name == "tc2") return scaling_.tc2;
    return std::nullopt;  // Parameter not found
}

bool Capacitor::set_parameter(const std::string& param_name, Real value) {
    if (primary_parameter(param_name, "capacitance", "C")) {
        if (value <= 0.0) {
            spdlog::warn("Capacitor {}: capacitance must be positive (got {}), not updated",
                        name_, value);
            return false;
        }
        nominal_capacitance_ = value;
        apply_scaling();
        spdlog::trace("Capacitor {}: set capacitance = {} F", name_, capacitance_);
        return true;
    }
    if (Real* coefficient = scaling_.coefficient(param_name)) {
        *coefficient = value;
        apply_scaling();
        return true;
    }
    return false;  // Parameter not found
}

std::vector<std::string> Capacitor::get_perturbable_parameters() const {
    return {"capacitance"};
}

} // namespace kirimaspice::devices
