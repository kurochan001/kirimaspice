// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/devices/voltage_source.hpp
#pragma once
#include "kirimaspice/util/source_syntax.hpp"
#include "kirimaspice/devices/device.hpp"
#include "kirimaspice/devices/waveform.hpp"

#include <memory>
#include <optional>

namespace kirimaspice::devices {

/// Independent Voltage Source: 2-terminal device
/// V = V_dc (independent)
/// MNA: Adds extra current variable
/// Equations:
///   V_np - V_nn - Z0 I_source = V_dc
///   I_source = ?  (determined by circuit)
/// Z0 is 0 but for a port of the S-parameter analysis (PORTNUM), whose
/// resistance without noise lies in series with the source in every
/// analysis, as in ngspice-47 (run 2026-12-24).
class VoltageSource : public Device {
public:
    VoltageSource(DeviceId id, const std::string& name,
                  NodeId np, NodeId nn, Real dc_value,
                  Real ac_magnitude = 1.0, Real ac_phase = 0.0);

    ~VoltageSource() override = default;

    const std::vector<NodeId>& nodes() const override { return nodes_; }

    // DC analysis: stamp voltage source
    void stamp_dc_linear(MNASystem& mna,
                        const DenseVector& node_voltages) const override;

    void stamp_dc_nonlinear(MNASystem& /*mna*/,
                           const DenseVector& /*node_voltages*/) const override {
        // Voltage source is linear
    }

    // Transient analysis: same as DC for independent source
    void stamp_transient(MNASystem& mna,
                        const DenseVector& node_voltages,
                        Real timestep,
                        IntegrationMethod method,
                        const BDFCoefficients* bdf_coef = nullptr,
                        const TR_BDF2_Coefficients* tr_bdf2_coef = nullptr) const override;

    // AC analysis: stamp voltage source constraint
    void stamp_ac(ComplexMNASystem& sys,
                  Real omega,
                  const DenseVector& dc_solution) const override;

    /// The resistance Z0 of a port [ohm], in series with the source
    void set_port_resistance(Real z0) { port_resistance_ = z0; }

    /// Apply this source's orientation to a phasor on the AC right-hand side.
    void stamp_ac_excitation(ComplexMNASystem& sys, Complex phasor) const;

    bool rhs_rows_covered_by_matrix() const override { return np() != NODE_GND || nn() != NODE_GND; }
    bool is_linear() const override { return true; }
    bool is_dynamic() const override { return false; }

    /// A transient waveform (PULSE, SIN, EXP, PWL, SFFM). As in SPICE, the
    /// transient and its operating point take the waveform at the time of
    /// the transient (Device::set_time); outside a transient the source has
    /// its DC value, or, when the netlist gives none (dc_given false), the
    /// waveform's value at time 0.
    void set_waveform(std::shared_ptr<const Waveform> waveform, bool dc_given) {
        waveform_.set(std::move(waveform));
        dc_given_ = dc_given;
    }
    const Waveform* waveform() const { return waveform_.get(); }
    void set_transient_times(Real step, Real stop) override { waveform_.begin(step, stop); }
    void set_time(std::optional<Real> time) override {
        time_ = time;
        if (!time) waveform_.end();
    }

    /// The value the next stamp takes, before source stepping
    Real present_value() const {
        if (time_ || !dc_given_) {
            if (const auto* shape = waveform()) return shape->evaluate(time_.value_or(0.0));
        }
        return dc_value_;
    }

    // Accessors
    Real dc_value() const { return dc_value_; }
    Checkpoint parameter_checkpoint(const std::string&) override {
        // With implicit DC the operating point uses the waveform at t=0.
        return checkpoint_fields(dc_value_, dc_given_, ac_);
    }

    /// The names of set_parameter: dc, ac (or acmag) and acphase
    std::optional<Real> get_parameter(const std::string& name) const override {
        if (name.empty() || util::equals_icase(name, "dc")) return present_value();
        return ac_.value(name);
    }

    bool set_parameter(const std::string& name, Real value) override {
        if (name.empty() || util::equals_icase(name, "dc")) {
            set_dc_value(value);
            return true;
        }
        if (auto* target = ac_.parameter(name)) {
            *target = value;
            return true;
        }
        return false;
    }
    Real ac_magnitude() const { return ac_.magnitude; }
    Real ac_phase() const { return ac_.phase; }

    /// The tones of DISTOF1 and DISTOF2, which only .DISTO applies
    void set_distortion_inputs(const util::DistortionInputs& inputs) { distortion_inputs_ = inputs; }
    const util::DistortionInputs& distortion_inputs() const { return distortion_inputs_; }
    NodeId np() const { return nodes_[0]; }
    NodeId nn() const { return nodes_[1]; }
    BranchId branch_id() const { return branch_id_; }

    void set_branch_id(BranchId id) { branch_id_ = id; }

    // Source Stepping support
    void set_scale_factor(Real scale) { scale_factor_ = scale; }
    Real get_scale_factor() const { return scale_factor_; }

    // DC Sweep support
    void set_dc_value(Real value) {
        dc_value_ = value;
        dc_given_ = true;
    }

    /// The DC value and whether the netlist gave one, to put back exactly
    /// after a sweep has set the value (DCSolver::solve_sweep)
    struct DcSetting {
        Real value = 0.0;
        bool given = true;
    };
    DcSetting dc_setting() const { return {dc_value_, dc_given_}; }
    void restore_dc_setting(const DcSetting& setting) {
        dc_value_ = setting.value;
        dc_given_ = setting.given;
    }

private:
    std::vector<NodeId> nodes_;  // [np, nn]
    Real dc_value_;       // DC voltage value (V)
    util::AcInput ac_;
    util::DistortionInputs distortion_inputs_;
    BranchId branch_id_;  // Branch current variable index in MNA
    Real port_resistance_ = 0.0;
    Real scale_factor_ = 1.0;  // Source stepping scale factor
    SourceWaveform waveform_;  // none for a DC source
    bool dc_given_ = true;
    std::optional<Real> time_;  // the transient's time, none outside one
};

} // namespace kirimaspice::devices
