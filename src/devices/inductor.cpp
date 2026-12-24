// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/devices/inductor.cpp
#include "kirimaspice/devices/inductor.hpp"
#include "kirimaspice/core/constants.hpp"
#include <spdlog/spdlog.h>
#include <iostream>
#include <stdexcept>

namespace kirimaspice::devices {

Inductor::Inductor(DeviceId id, const std::string& name,
                   NodeId np, NodeId nn, Real inductance)
    : Device(id, name, DeviceType::INDUCTOR)
    , nodes_{np, nn}
    , inductance_(inductance)
    , nominal_inductance_(inductance)
    , branch_id_(INVALID_BRANCH)  // Reserved for future branch variable support
    , current_prev_(0.0)
    , voltage_prev_(0.0)
    , current_prev2_(0.0)  // For BDF2
    , current_prev3_(0.0)  // For BDF3
    , current_saved_(0.0)
    , voltage_saved_(0.0)
    , current_saved2_(0.0)  // For BDF2
    , current_saved3_(0.0)  // For BDF3
    , flux_(0.0)
    , flux_saved_(0.0)
    , last_timestep_(0.0)  // No step stamped yet (see reset_state)
    , last_method_(IntegrationMethod::BACKWARD_EULER)  // Default method
    , timestep_saved_(0.0)
    , method_saved_(IntegrationMethod::BACKWARD_EULER)  // Default method for saved state
    , current_gamma_(0.0)  // TR-BDF2 intermediate state
    , voltage_gamma_(0.0)
    , current_gamma_saved_(0.0)
    , voltage_gamma_saved_(0.0)
    , is_coupled_(false) {

    if (inductance <= 0.0) {
        throw std::runtime_error("Inductor inductance must be positive: " + name);
    }

    spdlog::debug("Created inductor {} (np={}, nn={}, L={}H)",
                  name, np, nn, inductance_);
}

Inductor::CurrentHistory Inductor::current_history(IntegrationMethod method,
                                                   const TR_BDF2_Coefficients* tr_bdf2) const {
    // The point of TR-BDF2's first stage is kept beside the history
    // (accept_solution), so its second stage takes that point and the last
    // time point as the two newest currents
    if (method == IntegrationMethod::TR_BDF2 && tr_bdf2 && tr_bdf2->stage == 2) {
        return {current_gamma_, current_prev_, current_prev2_};
    }
    return {current_prev_, current_prev2_, current_prev3_};
}

device_utils::InductorCompanion Inductor::companion() const {
    // No step, no change of the current: the inductor holds its last one
    if (!(last_timestep_ > 0.0)) {
        return {0.0, current_prev_};
    }
    const TR_BDF2_Coefficients* tr_bdf2 = tr_bdf2_ ? &*tr_bdf2_ : nullptr;
    const CurrentHistory h = current_history(last_method_, tr_bdf2);
    return device_utils::inductor_companion(last_method_, inductance_, last_timestep_, h.i1, h.i2,
                                            h.i3, voltage_prev_, bdf_ ? &*bdf_ : nullptr, tr_bdf2);
}

void Inductor::stamp_transient(MNASystem& mna,
                               const DenseVector& node_voltages,
                               Real timestep,
                               IntegrationMethod method,
                               const BDFCoefficients* bdf_coef,
                               const TR_BDF2_Coefficients* tr_bdf2_coef) const {
    (void)node_voltages;
    // The step, which accept_solution takes the current from
    last_timestep_ = timestep;
    last_method_ = method;
    bdf_ = bdf_coef ? std::optional<BDFCoefficients>(*bdf_coef) : std::nullopt;
    tr_bdf2_ = tr_bdf2_coef ? std::optional<TR_BDF2_Coefficients>(*tr_bdf2_coef) : std::nullopt;

    // The current g v + i_eq from np to nn over this step, by the method
    // (device_utils::inductor_companion); it is stamped as a capacitor's
    // companion is, a conductance beside a current source
    const device_utils::InductorCompanion ic = companion();
    const NodeId np = nodes_[0];
    const NodeId nn = nodes_[1];
    device_utils::stamp_capacitor_companion(mna, (np == NODE_GND) ? -1 : static_cast<int>(np - 1),
                                            (nn == NODE_GND) ? -1 : static_cast<int>(nn - 1), ic.g,
                                            ic.i_eq, 1.0);
}

void Inductor::save_state() {
    flux_saved_ = flux_;
    current_saved_ = current_prev_;
    voltage_saved_ = voltage_prev_;
    current_saved2_ = current_prev2_;
    current_saved3_ = current_prev3_;
    timestep_saved_ = last_timestep_;
    method_saved_ = last_method_;
    // TR-BDF2 gamma-point state
    current_gamma_saved_ = current_gamma_;
    voltage_gamma_saved_ = voltage_gamma_;
}

void Inductor::restore_state() {
    flux_ = flux_saved_;
    current_prev_ = current_saved_;
    voltage_prev_ = voltage_saved_;
    current_prev2_ = current_saved2_;
    current_prev3_ = current_saved3_;
    last_timestep_ = timestep_saved_;
    last_method_ = method_saved_;
    // TR-BDF2 gamma-point state
    current_gamma_ = current_gamma_saved_;
    voltage_gamma_ = voltage_gamma_saved_;
}

void Inductor::add_current_delta(Real delta) {
    // accept_solution of TR-BDF2's first stage records I(t + gamma h) and
    // keeps I(t) for the second stage
    if (last_method_ == IntegrationMethod::TR_BDF2 && tr_bdf2_ && tr_bdf2_->stage == 1) {
        current_gamma_ += delta;
        return;
    }
    current_prev_ += delta;
    flux_ += inductance_ * delta;  // keep flux consistent
}

void Inductor::reset_state() {
    // Reset all state variables to initial values
    current_prev_ = 0.0;
    voltage_prev_ = 0.0;
    current_prev2_ = 0.0;
    current_prev3_ = 0.0;
    current_saved_ = 0.0;
    voltage_saved_ = 0.0;
    current_saved2_ = 0.0;
    current_saved3_ = 0.0;
    flux_ = 0.0;
    flux_saved_ = 0.0;
    current_gamma_ = 0.0;  // TR-BDF2 gamma point current
    voltage_gamma_ = 0.0;  // TR-BDF2 gamma point voltage
    current_gamma_saved_ = 0.0;
    voltage_gamma_saved_ = 0.0;
    // No step has been stamped: a point accepted before the first step (the
    // start under UIC) integrates nothing, so the inductor carries no
    // current until its own IC= gives it one (apply_initial_condition)
    last_timestep_ = 0.0;
    last_method_ = IntegrationMethod::BACKWARD_EULER;
    bdf_.reset();
    tr_bdf2_.reset();
    timestep_saved_ = 0.0;
    method_saved_ = IntegrationMethod::BACKWARD_EULER;  // Default method for saved state

    spdlog::trace("[{}] reset_state: all state variables reset to initial values", name_);
}

void Inductor::apply_initial_condition() {
    if (!initial_current_) {
        return;
    }
    // The inductor carrying its IC through all of its history
    current_prev_ = current_prev2_ = current_prev3_ = current_gamma_ = *initial_current_ * parallel_copies();
    flux_ = inductance_ * current_prev_;
}

void Inductor::accept_operating_point(const DenseVector& node_voltages) {
    const Real v_np = (nodes_[0] == NODE_GND) ? 0.0 : node_voltages[nodes_[0]];
    const Real v_nn = (nodes_[1] == NODE_GND) ? 0.0 : node_voltages[nodes_[1]];
    const Real voltage = v_np - v_nn;

    // The current of the DC model, I = G_dc V, with no history before it
    current_prev_ = kDcConductance * voltage;
    current_prev2_ = current_prev_;
    current_prev3_ = current_prev_;
    voltage_prev_ = voltage;
    flux_ = inductance_ * current_prev_;
    spdlog::trace("{} accept_operating_point: I = {:.6e} A", name_, current_prev_);
}

void Inductor::accept_solution(const DenseVector& node_voltages) {
    const NodeId np = nodes_[0];
    const NodeId nn = nodes_[1];
    const Real v_np = (np == NODE_GND) ? 0.0 : node_voltages[np];
    const Real v_nn = (nn == NODE_GND) ? 0.0 : node_voltages[nn];
    const Real voltage_new = v_np - v_nn;
    const Real current_old = current_prev_;

    if (last_timestep_ > 0.0) {
        // The current of the companion that ended at this point
        const device_utils::InductorCompanion ic = companion();
        const Real current_new = ic.g * voltage_new + ic.i_eq;
        if (last_method_ == IntegrationMethod::TR_BDF2 && tr_bdf2_ && tr_bdf2_->stage == 1) {
            // The point of TR-BDF2's first stage, at t + gamma dt: kept
            // beside the history, which moves on after the second stage
            current_gamma_ = current_new;
            voltage_gamma_ = voltage_new;
            return;
        }
        current_prev_ = current_new;
    } else {
        // No step was stamped: no current
        current_prev_ = 0.0;
    }

    current_prev3_ = current_prev2_;
    current_prev2_ = current_old;
    voltage_prev_ = voltage_new;

    flux_ = inductance_ * current_prev_;

    spdlog::trace("{} accept: V={:.6e}, I_old={:.6e}, I={:.6e}, I_prev2={:.6e}, I_prev3={:.6e}",
                  name_, voltage_new, current_old, current_prev_, current_prev2_, current_prev3_);
}

void Inductor::append_charges(const DenseVector& node_voltages, std::vector<Real>& charges) const {
    // A coupled inductor's flux is L*I + M*I_other, not L*I; MutualInductance
    // reports both coupled fluxes.
    if (is_coupled_ || last_timestep_ <= 0.0) return;

    // node_voltages holds a solution that accept_solution has not taken yet,
    // so its current is that of the stamped companion.
    const device_utils::InductorCompanion ic = companion();
    charges.push_back(inductance_ * (ic.g * (core::accepted_node_voltage(node_voltages, nodes_[0]) -
                                             core::accepted_node_voltage(node_voltages, nodes_[1])) + ic.i_eq));
}

void Inductor::stamp_ac(ComplexMNASystem& sys,
                       Real omega,
                       const DenseVector& /*dc_solution*/) const {
    // AC analysis: Inductor admittance Y_L = 1/(jωL)
    // Z_L = jωL => Y_L = 1/Z_L = 1/(jωL) = -j/(ωL)

    NodeId np = nodes_[0];
    NodeId nn = nodes_[1];

    // Complex admittance: Y_L = 1/(jωL) = -j/(ωL)
    // = 0 - j/(ωL)
    // At omega = 0 the inductor is its DC model, the short of
    // kDcConductance, as the operating point has it, not 1/0: the small-
    // signal circuit at DC (.TF, an AC point at 0 Hz) is that of the DC
    // analysis
    const Complex Y_L = (omega == 0.0) ? Complex(kDcConductance, 0.0)
                                       : Complex(1.0, 0.0) / Complex(0.0, omega * inductance_);

    // Convert node IDs to MNA indices
    auto np_idx = (np == NODE_GND) ? -1 : static_cast<int>(np - 1);
    auto nn_idx = (nn == NODE_GND) ? -1 : static_cast<int>(nn - 1);

    // Stamp admittance matrix (same pattern as resistor/capacitor)
    if (np_idx >= 0) {
        sys.Y.add_entry(np_idx, np_idx, Y_L);
        if (nn_idx >= 0) {
            sys.Y.add_entry(np_idx, nn_idx, -Y_L);
        }
    }

    if (nn_idx >= 0) {
        sys.Y.add_entry(nn_idx, nn_idx, Y_L);
        if (np_idx >= 0) {
            sys.Y.add_entry(nn_idx, np_idx, -Y_L);
        }
    }

    spdlog::trace("Inductor {} AC stamp: Y_L = -j/{:.3e} (ω={:.3e} rad/s, L={:.3e} H)",
                  name_, omega * inductance_, omega, inductance_);
}

// ========== Sensitivity Analysis: Parameter Access ==========

void Inductor::apply_scaling() {
    inductance_ = nominal_inductance_ * scaling_.at(temperature_, name_) / parallel_copies();
}

void Inductor::set_scaling(const ValueScaling& scaling) {
    scaling_ = scaling;
    apply_scaling();
}

void Inductor::set_temperature(Real kelvin) {
    temperature_ = kelvin;
    apply_scaling();
}

void Inductor::set_parallel_copies(Real copies) {
    Device::set_parallel_copies(copies);
    apply_scaling();
}

std::optional<Real> Inductor::get_parameter(const std::string& param_name) const {
    if (primary_parameter(param_name, "inductance", "L")) {
        return nominal_inductance_;
    }
    if (param_name == "tc1") return scaling_.tc1;
    if (param_name == "tc2") return scaling_.tc2;
    return std::nullopt;  // Parameter not found
}

bool Inductor::set_parameter(const std::string& param_name, Real value) {
    if (primary_parameter(param_name, "inductance", "L")) {
        if (value <= 0.0) {
            spdlog::warn("Inductor {}: inductance must be positive (got {}), not updated",
                        name_, value);
            return false;
        }
        nominal_inductance_ = value;
        apply_scaling();
        spdlog::trace("Inductor {}: set inductance = {} H", name_, inductance_);
        return true;
    }
    if (Real* coefficient = scaling_.coefficient(param_name)) {
        *coefficient = value;
        apply_scaling();
        return true;
    }
    return false;  // Parameter not found
}

std::vector<std::string> Inductor::get_perturbable_parameters() const {
    return {"inductance"};
}

} // namespace kirimaspice::devices
