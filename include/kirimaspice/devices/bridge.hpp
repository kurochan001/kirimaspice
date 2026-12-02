// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#pragma once

#include "kirimaspice/devices/voltage_source.hpp"

namespace kirimaspice::devices {

enum class Logic { zero, one, x, z };

/// One channel of an XSPICE voltage-output dac_bridge.
class DacBridge final : public VoltageSource {
public:
    DacBridge(DeviceId id, const std::string& name, NodeId node, std::string signal,
              const ModelDefinition& model);
    const std::string signal;
    const Real input_load;
    struct Ramp {
        Logic value;
        Real from, to, start, end;
    };
    Ramp next_ramp(Logic value, Real time, Real node_voltage, bool operating_point) const;
    void apply_ramp(const Ramp& ramp);
    Real ramp_end() const { return ramp_.end; }
    Logic value() const { return ramp_.value; }
    void set_time(std::optional<Real> time) override;
    void stamp_dc_linear(MNASystem& mna, const DenseVector& voltages) const override;
    Checkpoint checkpoint() override {
        return checkpoint_fields(ramp_);
    }

private:
    Real level(Real time) const;
    Real low_, high_, undef_, rise_, fall_, r_z_;
    Ramp ramp_;
};

/// One channel of a voltage-input adc_bridge. Observing a voltage draws no current.
class AdcBridge final : public Device {
public:
    AdcBridge(DeviceId id, const std::string& name, NodeId node, std::string signal,
              const ModelDefinition& model);
    const std::string signal;
    const Real rise_delay, fall_delay, crossing_tolerance;
    Logic read(Real voltage, Logic previous) const;

    const std::vector<NodeId>& nodes() const override { return nodes_; }
    bool is_linear() const override { return true; }
    bool is_dynamic() const override { return false; }
    void stamp_dc_linear(MNASystem&, const DenseVector&) const override {}
    void stamp_dc_nonlinear(MNASystem&, const DenseVector&) const override {}
    void stamp_transient(MNASystem&, const DenseVector&, Real, IntegrationMethod,
                         const BDFCoefficients*, const TR_BDF2_Coefficients*) const override {}

private:
    std::vector<NodeId> nodes_;
    Real low_, high_;
};

} // namespace kirimaspice::devices
