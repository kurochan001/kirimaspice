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
    , nominal_capacitance_(capacitance) {

    if (capacitance <= 0.0) {
        throw std::runtime_error("Capacitor capacitance must be positive: " + name);
    }

    spdlog::debug("Created capacitor {} (np={}, nn={}, C={}F)",
                  name, np, nn, capacitance_);
}

void Capacitor::stamp_transient(MNASystem& mna, const DenseVector& /*node_voltages*/, Real timestep,
                                IntegrationMethod method, const BDFCoefficients* bdf_coef,
                                const TR_BDF2_Coefficients* tr_bdf2_coef) const {
    // The point of TR-BDF2's first stage is kept beside the history
    // (accept_solution), so its second stage takes that point and the last
    // time point as the two newest voltages
    const int stage = method == IntegrationMethod::TR_BDF2 && tr_bdf2_coef ? tr_bdf2_coef->stage : 0;
    const History& h = history_;
    step_ = device_utils::capacitor_companion(method, capacitance_, timestep, stage == 2 ? h.v_gamma : h.v1,
                                              stage == 2 ? h.v1 : h.v2, h.v3, h.i1, bdf_coef, tr_bdf2_coef);
    first_stage_ = stage == 1;

    const NodeId np = nodes_[0];
    const NodeId nn = nodes_[1];
    device_utils::stamp_capacitor_companion(mna, (np == NODE_GND) ? -1 : static_cast<int>(np - 1),
                                            (nn == NODE_GND) ? -1 : static_cast<int>(nn - 1), step_.g,
                                            step_.i_eq, 1.0);
}

void Capacitor::reset_state() {
    history_ = saved_ = History{};
    step_ = {};
    first_stage_ = false;
}

void Capacitor::apply_initial_condition() {
    if (!initial_voltage_) {
        return;
    }
    // The capacitor at rest at its IC: that voltage at every point of its
    // history, no current
    history_.v1 = history_.v2 = history_.v3 = history_.v_gamma = *initial_voltage_;
    history_.i1 = 0.0;
}

void Capacitor::accept_solution(const DenseVector& node_voltages) {
    const Real voltage = core::accepted_node_voltage(node_voltages, nodes_[0]) -
                         core::accepted_node_voltage(node_voltages, nodes_[1]);
    if (first_stage_) {
        // The point of TR-BDF2's first stage, at t + gamma dt: kept beside
        // the history, which moves on after the second stage
        history_.v_gamma = voltage;
        return;
    }
    // The current of the companion that ended at this point. The operating
    // point has no preceding interval from which to infer one.
    history_.i1 = history_.started ? step_.g * voltage + step_.i_eq : 0.0;
    history_.started = true;
    history_.v3 = history_.v2;
    history_.v2 = history_.v1;
    history_.v1 = voltage;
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
