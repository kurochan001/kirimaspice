// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once
#include "kirimaspice/devices/device.hpp"

namespace kirimaspice::devices {

// The SCR and TRIAC share a piecewise-linear main path. Only the TRIAC
// can use the reverse direction. See docs/spec/THYRISTOR.md.
class Thyristor : public Device {
public:
    const std::vector<NodeId>& nodes() const override { return nodes_; }
    std::span<const NodeId> rhs_only_nodes() const override { return nodes_; }
    bool is_linear() const override { return false; }
    bool is_dynamic() const override { return false; }
    void set_temperature(Real temperature) override { temperature_ = temperature; }

    void stamp_dc_linear(MNASystem&, const DenseVector&) const override {}
    void stamp_dc_nonlinear(MNASystem& mna, const DenseVector& x) const override;
    void stamp_transient(MNASystem& mna, const DenseVector& x, Real, IntegrationMethod,
                         const BDFCoefficients* = nullptr, const TR_BDF2_Coefficients* = nullptr) const override {
        stamp_dc_nonlinear(mna, x);
    }
    void stamp_ac(ComplexMNASystem& sys, Real omega, const DenseVector& dc_solution) const override;
    std::vector<NoiseSource> get_noise_sources(const DenseVector&, Real) const override;

    void save_state() override { saved_ = accepted_; }
    void restore_state() override { trial_ = accepted_ = saved_; }
    void reset_state() override { trial_ = accepted_ = saved_ = {}; }
    void continue_from(const Device& other) override;
    void accept_solution(const DenseVector&) override { accepted_ = trial_; }
    bool is_latched() const { return accepted_.held; }

    // Keep the same equation throughout a Newton iteration. Only a
    // converged candidate can request a different region and another solve.
    void begin_point();
    bool reconsider(const DenseVector& x);
    void end_point(bool success);
    void accept_dc() { accepted_ = trial_; }

protected:
    Thyristor(DeviceId id, const std::string& name, DeviceType type, NodeId first, NodeId second,
              NodeId gate, Real breakover, Real igt, Real ih, Real vgt, Real ron, Real vtm, Real tnom);

    std::vector<NodeId> nodes_;
    Real breakover_, igt_, ih_, vgt_, ron_, vtm_, temperature_;

private:
    struct State {
        int direction = 0;  // 0 blocks, +1 or -1 selects an active branch
        bool transition = false;
        bool held = false;
    };
    State accepted_, saved_;
    mutable State trial_;
    bool solving_ = false;
    bool broke_over_ = false;

    struct Line {
        Real slope, offset;  // i = slope * v + offset
    };
    Real resistance() const;
    Real holding_voltage() const;
    Line main_path(const State& state) const;
    struct Gate {
        Line tangent;
        Real current;
    };
    Gate gate_path(Real voltage) const;
    State select(Real voltage, Real ig, bool after_breakover) const;
};

}  // namespace kirimaspice::devices
