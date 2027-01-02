// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/devices/resistor.hpp
#pragma once
#include "kirimaspice/devices/device.hpp"
#include "kirimaspice/devices/value_scaling.hpp"
#include <optional>

namespace kirimaspice::devices {

/// Resistor: Linear 2-terminal device
/// V = I * R, also of 0 ohms and of a negative resistance
/// MNA: G * V = I (G = 1/R = conductance), and V - R * I = 0 with its current
/// as an unknown where R is so small that G would take the digits of the other
/// conductances at its nodes: 1e12 S has no digit left for 1e-4 S
class Resistor : public Device {
public:
    Resistor(DeviceId id, const std::string& name,
             NodeId np, NodeId nn, Real resistance);

    ~Resistor() override = default;

    const std::vector<NodeId>& nodes() const override { return nodes_; }

    // DC analysis: stamp conductance matrix
    void stamp_dc_linear(MNASystem& mna,
                        const DenseVector& node_voltages) const override;

    void stamp_dc_nonlinear(MNASystem& /*mna*/,
                           const DenseVector& /*node_voltages*/) const override {
        // Resistor is linear, no nonlinear contribution
    }

    // Transient analysis: same as DC (no dynamics)
    void stamp_transient(MNASystem& mna,
                        const DenseVector& node_voltages,
                        Real timestep,
                        IntegrationMethod method,
                        const BDFCoefficients* bdf_coef = nullptr,
                        const TR_BDF2_Coefficients* tr_bdf2_coef = nullptr) const override;

    // AC analysis: the conductance, of AC= where the line gives it
    void stamp_ac(ComplexMNASystem& sys,
                 Real omega,
                 const DenseVector& dc_solution) const override;

    // Noise analysis: thermal noise 4kT/R and flicker noise
    // KF |I|^AF / f^EF, both of the DC resistance
    std::vector<NoiseSource> get_noise_sources(const DenseVector& dc_solution,
                                                Real frequency) const override;

    bool rhs_rows_covered_by_matrix() const override { return true; }
    bool is_linear() const override { return true; }
    bool is_static() const override { return true; }
    bool needs_own_branch() const override;
    bool is_dynamic() const override { return false; }

    // Accessors
    Real resistance() const { return resistance_; }
    Real conductance() const { return conductance_; }
    NodeId np() const { return nodes_[0]; }
    NodeId nn() const { return nodes_[1]; }

    /// SCALE and the temperature coefficients (ValueScaling)
    void set_scaling(const ValueScaling& scaling);
    void set_temperature_coefficients(Real tc1, Real tc2);
    void set_temperature_coefficients(Real tc1, Real tc2, Real tnom_kelvin);
    /// The resistance at temp_K (kelvin), from the value at TNOM
    void set_temperature(Real temp_K) override;
    void set_parallel_copies(Real copies) override;

    /// AC= of the element line: the resistance at frequencies above 0, with
    /// the same scaling as the other
    void set_ac_resistance(Real resistance);
    /// KF, over the powers of the width and the length that divide it, AF and
    /// EF of the card
    void set_flicker_noise(Real kf, Real af, Real ef) { kf_ = kf, af_ = af, ef_ = ef; }
    /// NOISY=0 of the element line: no noise at all
    void set_noisy(bool noisy) { noisy_ = noisy; }

    // Sensitivity analysis: Parameter access. "R" is the value of one copy at
    // TNOM; a value set through it is kept so and scaled to the temperature
    // and to M
    std::optional<Real> get_parameter(const std::string& param_name) const override;
    bool set_parameter(const std::string& param_name, Real value) override;
    std::vector<std::string> get_perturbable_parameters() const override;

private:
    void apply_temperature();
    template<class System, class Matrix>
    void stamp(System& system, Matrix& matrix, Real resistance, Real conductance) const;

    std::vector<NodeId> nodes_;  // [np, nn]
    Real resistance_;   // Resistance (Ω) of all copies at the device's temperature
    Real conductance_;  // Conductance (S) = 1/R
    Real nominal_resistance_;    // Resistance (Ω) of one copy at TNOM
    std::optional<Real> nominal_ac_resistance_;  // AC= (Ω), as nominal_resistance_
    Real ac_resistance_;                         // Resistance (Ω) at frequencies above 0
    ValueScaling scaling_;
    Real kf_ = 0.0, af_ = 1.0, ef_ = 1.0;
    bool noisy_ = true;
    Real temperature_ = 300.15;  // [K]
};

} // namespace kirimaspice::devices
