// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/devices/resistor.cpp
#include "kirimaspice/devices/resistor.hpp"
#include "kirimaspice/core/device_utils.hpp"
#include <spdlog/spdlog.h>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace kirimaspice::devices {

// Below this resistance its current is an unknown
constexpr Real kSmallResistance = 1e-3;

// The resistance that is computed for one written so
static Real computed_resistance(Real resistance) {
    return std::abs(resistance) < device_utils::kLeastResistance ? device_utils::kLeastResistance : resistance;
}

Resistor::Resistor(DeviceId id, const std::string& name,
                   NodeId np, NodeId nn, Real resistance)
    : Device(id, name, DeviceType::RESISTOR)
    , nodes_{np, nn}
    , resistance_(computed_resistance(resistance))
    , conductance_(1.0 / resistance_)
    , nominal_resistance_(resistance)
    , ac_resistance_(resistance_) {

    spdlog::debug("Created resistor {} (np={}, nn={}, R={}Ω, G={}S)",
                  name, np, nn, resistance_, conductance_);
}

bool Resistor::needs_own_branch() const {
    return std::min(std::abs(resistance_), std::abs(ac_resistance_)) < kSmallResistance;
}

template<class System, class Matrix>
void Resistor::stamp(System& system, Matrix& matrix, Real resistance, Real conductance) const {
    // Convert node IDs to MNA indices (GND=0 → no entry, node_id → index = id-1)
    const int np = nodes_[0] == NODE_GND ? -1 : static_cast<int>(nodes_[0] - 1);
    const int nn = nodes_[1] == NODE_GND ? -1 : static_cast<int>(nodes_[1] - 1);
    if (own_branch()) {
        device_utils::stamp_resistance_with_branch(matrix, np, nn, own_row(system), resistance);
        return;
    }
    if (np >= 0) {
        matrix.add_entry(np, np, conductance);
        if (nn >= 0) matrix.add_entry(np, nn, -conductance);
    }
    if (nn >= 0) {
        matrix.add_entry(nn, nn, conductance);
        if (np >= 0) matrix.add_entry(nn, np, -conductance);
    }
}

void Resistor::stamp_dc_linear(MNASystem& mna,
                               const DenseVector& /*node_voltages*/) const {
    stamp(mna, mna.G, resistance_, conductance_);
}

void Resistor::stamp_transient(MNASystem& mna,
                               const DenseVector& node_voltages,
                               Real /*timestep*/,
                               IntegrationMethod /*method*/,
                               const BDFCoefficients* /*bdf_coef*/,
                               const TR_BDF2_Coefficients* /*tr_bdf2_coef*/) const {
    // Resistor is static - transient stamp same as DC (bdf_coef ignored)
    stamp_dc_linear(mna, node_voltages);
}

void Resistor::stamp_ac(ComplexMNASystem& sys,
                       Real omega,
                       const DenseVector& /*dc_solution*/) const {
    const Real resistance = omega > 0.0 ? ac_resistance_ : resistance_;
    stamp(sys, sys.Y, resistance, 1.0 / resistance);
}

std::vector<NoiseSource> Resistor::get_noise_sources(const DenseVector& dc_solution,
                                                       Real frequency) const {
    // Thermal noise for adjoint noise analysis
    //
    // The adjoint method computes transfer functions from current sources to output.
    // For consistency, all noise sources are converted to equivalent Norton current sources.
    //
    // Physical model:
    // - Voltage noise: V_n² = 4kTR (V²/Hz) - Johnson-Nyquist thermal noise
    // - Equivalent current noise: I_n² = V_n²/R² = 4kT/R = 4kTG (A²/Hz)
    //   where G = 1/R is the conductance
    //
    // Physical constants:
    // - k_B = 1.380649e-23 J/K (Boltzmann constant)
    // - T = the resistor's temperature (set_temperature; 27 °C by default),
    //   as SPICE takes the circuit's temperature, with R at that temperature
    //
    // The noise current source is placed in parallel with the resistor (Norton equivalent).
    // A power is not negative: a negative resistance has the noise of |R|.

    if (!noisy_) return {};

    constexpr Real k_B = 1.380649e-23;  // Boltzmann constant (J/K)
    const Real T = temperature_;

    // Calculate equivalent current spectral density: I_n² = 4kT/R = 4kTG (A²/Hz)
    Real G = 1.0 / std::abs(resistance_);  // Conductance
    Real I_n_squared = 4.0 * k_B * T * G;

    NoiseSource thermal;
    thermal.name = name_ + "_thermal";
    thermal.node_p = nodes_[0];  // Positive terminal
    thermal.node_n = nodes_[1];  // Negative terminal
    thermal.spectral_density = I_n_squared;
    thermal.is_current = true;  // Current noise source (Norton equivalent)

    spdlog::trace("Resistor {} thermal noise: I_n² = {:.3e} A²/Hz (R = {:.3e} Ω, G = {:.3e} S)",
                  name_, I_n_squared, resistance_, G);

    std::vector<NoiseSource> sources{thermal};
    if (kf_ > 0.0 && frequency > 0.0) {
        const auto voltage = [&](NodeId node) { return node == NODE_GND ? 0.0 : dc_solution[node - 1]; };
        // Each of M resistors carries current / M, and their noise powers add
        const Real copies = parallel_copies();
        const Real total = own_branch() ? dc_solution[dc_solution.size() - 1 - *own_branch()]
                                        : (voltage(nodes_[0]) - voltage(nodes_[1])) * conductance_;
        const Real current = total / copies;
        sources.push_back({name_ + "_flicker", nodes_[0], nodes_[1],
                           copies * core::flicker_noise_simple_sq(current, kf_, af_, ef_, frequency), true});
    }
    return sources;
}

// ========== Sensitivity Analysis: Parameter Access ==========

void Resistor::set_temperature_coefficients(Real tc1, Real tc2, Real tnom_kelvin) {
    scaling_.tnom = tnom_kelvin;
    set_temperature_coefficients(tc1, tc2);
}

void Resistor::set_temperature_coefficients(Real tc1, Real tc2) {
    scaling_.tc1 = tc1;
    scaling_.tc2 = tc2;
    apply_temperature();
}

void Resistor::set_scaling(const ValueScaling& scaling) {
    scaling_ = scaling;
    apply_temperature();
}

void Resistor::set_ac_resistance(Real resistance) {
    if (!(resistance > 0.0)) throw std::runtime_error("the AC resistance must be positive: " + name_);
    nominal_ac_resistance_ = resistance;
    apply_temperature();
}

void Resistor::set_temperature(Real temp_K) {
    temperature_ = temp_K;
    apply_temperature();
}

void Resistor::apply_temperature() {
    const Real factor = scaling_.at(temperature_, name_) / parallel_copies();
    resistance_ = computed_resistance(nominal_resistance_ * factor);
    conductance_ = 1.0 / resistance_;
    ac_resistance_ = nominal_ac_resistance_ ? computed_resistance(*nominal_ac_resistance_ * factor) : resistance_;
}

void Resistor::set_parallel_copies(Real copies) {
    Device::set_parallel_copies(copies);
    apply_temperature();
}

std::optional<Real> Resistor::get_parameter(const std::string& param_name) const {
    if (primary_parameter(param_name, "resistance", "R")) {
        return nominal_resistance_;
    }
    if (param_name == "tc1") return scaling_.tc1;
    if (param_name == "tc2") return scaling_.tc2;
    return std::nullopt;  // Parameter not found
}

bool Resistor::set_parameter(const std::string& param_name, Real value) {
    if (primary_parameter(param_name, "resistance", "R")) {
        if (std::isnan(value)) return false;
        nominal_resistance_ = value;
        apply_temperature();
        spdlog::trace("Resistor {}: set resistance = {} Ω, conductance = {} S",
                     name_, resistance_, conductance_);
        return true;
    }
    if (Real* coefficient = scaling_.coefficient(param_name)) {
        *coefficient = value;
        apply_temperature();
        return true;
    }
    return false;  // Parameter not found
}

std::vector<std::string> Resistor::get_perturbable_parameters() const {
    return {"resistance"};
}

} // namespace kirimaspice::devices
