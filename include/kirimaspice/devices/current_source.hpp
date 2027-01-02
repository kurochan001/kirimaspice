// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/devices/current_source.hpp
#pragma once
#include "kirimaspice/util/source_syntax.hpp"
#include "kirimaspice/devices/device.hpp"
#include "kirimaspice/devices/waveform.hpp"

#include <memory>
#include <optional>

namespace kirimaspice::devices {

/// Independent Current Source: 2-terminal device
/// I = I_dc (independent)
/// MNA: Direct RHS contribution, no extra variables needed
class CurrentSource : public Device {
public:
    CurrentSource(DeviceId id, const std::string& name,
                  NodeId np, NodeId nn, Real dc_value,
                  Real ac_magnitude = 0.0, Real ac_phase = 0.0);

    ~CurrentSource() override = default;

    const std::vector<NodeId>& nodes() const override { return nodes_; }
    std::vector<CurrentPath> current_paths(Flow) const override { return {}; }

    // DC analysis: stamp current source
    void stamp_dc_linear(MNASystem& mna,
                        const DenseVector& node_voltages) const override;

    void stamp_dc_nonlinear(MNASystem& /*mna*/,
                           const DenseVector& /*node_voltages*/) const override {
        // Current source is linear
    }

    // Transient analysis: same as DC for independent source
    void stamp_transient(MNASystem& mna,
                        const DenseVector& node_voltages,
                        Real timestep,
                        IntegrationMethod method,
                        const BDFCoefficients* bdf_coef = nullptr,
                        const TR_BDF2_Coefficients* tr_bdf2_coef = nullptr) const override;

    // AC analysis: inject complex current source
    void stamp_ac(ComplexMNASystem& sys,
                 Real omega,
                 const DenseVector& dc_solution) const override;

    /// Apply this source's orientation to a phasor on the AC right-hand side.
    void stamp_ac_excitation(ComplexMNASystem& sys, Complex phasor) const;

    std::span<const NodeId> rhs_only_nodes() const override { return nodes_; }
    bool is_linear() const override { return true; }
    bool is_dynamic() const override { return false; }

    // Accessors
    /// A transient waveform, as for VoltageSource::set_waveform
    void set_waveform(std::shared_ptr<const Waveform> waveform, bool dc_given) {
        waveform_.set(std::move(waveform));
        dc_given_ = dc_given;
    }
    const Waveform* waveform() const { return waveform_.get(); }
    void set_transient_times(Real step, Real stop, std::uint64_t seed) override {
        waveform_.begin(step, stop, source_seed(seed, name()));
    }
    void set_time(std::optional<Real> time) override {
        time_ = time;
        if (!time) waveform_.end();
    }

    /// The value the next stamp takes, before source stepping
    Real present_value() const {
        return time_ || !dc_given_ ? waveform_.value(time_.value_or(0.0), dc_value_) : dc_value_;
    }

    Real dc_value() const { return dc_value_; }
    NodeId np() const { return nodes_[0]; }
    NodeId nn() const { return nodes_[1]; }

    // Source Stepping support
    void set_scale_factor(Real scale) { scale_factor_ = scale; }
    Real get_scale_factor() const { return scale_factor_; }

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
    Real dc_value_;   // DC current value (A)
    Real scale_factor_ = 1.0;  // Source stepping scale factor
    util::AcInput ac_;
    util::DistortionInputs distortion_inputs_;
    SourceWaveform waveform_;  // none for a DC source
    bool dc_given_ = true;
    std::optional<Real> time_;  // the transient's time, none outside one
};

} // namespace kirimaspice::devices
