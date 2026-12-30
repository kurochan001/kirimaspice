// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "kirimaspice/devices/thyristor.hpp"
#include "kirimaspice/core/constants.hpp"
#include "kirimaspice/core/device_utils.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace kirimaspice::devices {

Thyristor::Thyristor(DeviceId id, const std::string& name, DeviceType type, NodeId first,
                     NodeId second, NodeId gate, Real breakover, Real igt, Real ih,
                     Real vgt, Real ron, Real vtm, Real tnom)
    : Device(id, name, type), nodes_{first, second, gate}, breakover_(breakover),
      igt_(igt), ih_(ih), vgt_(vgt), ron_(ron), vtm_(vtm), temperature_(tnom) {}

Real Thyristor::resistance() const {
    return type() == DeviceType::TRIAC ? ron_ : std::max(ron_, 1e-6);
}

Real Thyristor::holding_voltage() const {
    return vtm_ + resistance() * ih_;
}

Thyristor::Line Thyristor::main_path(const State& state) const {
    if (!state.direction) return {0.0, 0.0};
    if (state.transition) {
        // The line between (breakover, 0) and (holding voltage, IH).
        const Real g = -ih_ / (breakover_ - holding_voltage());
        return {g, -state.direction * g * breakover_};
    }
    return {1.0 / resistance(), -state.direction * vtm_ / resistance()};
}

Thyristor::Gate Thyristor::gate_path(Real voltage) const {
    if (type() != DeviceType::TRIAC) {
        const Real r = std::max(vgt_ / std::max(igt_, 1e-9), 1.0);
        return {{1.0 / r, 0.0}, voltage / r};
    }
    // Bidirectional 100 ohm gate above VGT. Retain the small tangent
    // below VGT with zero net current at the evaluation point.
    if (std::abs(voltage) < vgt_) return {{1e-12, -1e-12 * voltage}, 0.0};
    // Evaluate the drop first so the comparison with IGT does not
    // depend on whether the compiler contracts a multiply and an add.
    const Real drop = std::copysign(vgt_, voltage);
    return {{0.01, -drop / 100.0}, (voltage - drop) / 100.0};
}

Thyristor::State Thyristor::select(Real v, Real ig, bool after_breakover) const {
    const bool bidirectional = type() == DeviceType::TRIAC;
    const bool driven = (bidirectional ? std::abs(ig) : ig) >= igt_;
    const int direction = trial_.direction ? trial_.direction : (bidirectional && v < 0 ? -1 : 1);
    const Real u = direction * v;
    const Real h = holding_voltage();
    // At IH, subtracting VTM first would discard significant digits.
    const Real roundoff = 4 * std::numeric_limits<Real>::epsilon() * std::max(std::abs(u), std::abs(h));
    const bool holds = u >= h - roundoff;

    if (!trial_.direction) {
        if (u >= breakover_ || (driven && u > vtm_)) return {direction, false, holds};
        return {};
    }
    if (trial_.transition) {
        if (u <= h + roundoff || driven) return {direction, false, holds};
        if (u <= breakover_ + roundoff) return trial_;
        return {};
    }
    if (holds || (driven && u > vtm_)) return {direction, false, holds};
    // A previously held path first tries blocking. Use the transition
    // only if blocking actually reached breakover at this point.
    if (after_breakover && !driven && breakover_ > h) return {direction, true, false};
    return {};
}

void Thyristor::begin_point() {
    solving_ = true;
    broke_over_ = false;
    trial_ = accepted_.held ? accepted_ : State{};
}

bool Thyristor::reconsider(const DenseVector& x) {
    const Real ref = core::safe_get_node_voltage(x, nodes_[1]);
    const Real v = core::safe_get_node_voltage(x, nodes_[0]) - ref;
    const Real vg = core::safe_get_node_voltage(x, nodes_[2]) - ref;
    const auto gate = gate_path(vg);
    const auto old = trial_;
    trial_ = select(v, gate.current, broke_over_);
    broke_over_ = !old.direction && trial_.direction && trial_.direction * v >= breakover_;
    return old.direction != trial_.direction || old.transition != trial_.transition;
}

void Thyristor::end_point(bool success) {
    solving_ = false;
    if (!success) trial_ = accepted_;
}

void Thyristor::continue_from(const Device& other) {
    if (const auto* same = dynamic_cast<const Thyristor*>(&other); same && same->type() == type()) {
        trial_ = accepted_ = same->accepted_;
    }
}

void Thyristor::stamp_dc_nonlinear(MNASystem& mna, const DenseVector& x) const {
    const Real ref = core::safe_get_node_voltage(x, nodes_[1]);
    const Real vg = core::safe_get_node_voltage(x, nodes_[2]) - ref;
    const auto gate = gate_path(vg);
    // Standalone stamps can follow a sequence of biases. They update
    // only the trial state, never the accepted latch.
    if (!solving_) {
        const Real v = core::safe_get_node_voltage(x, nodes_[0]) - ref;
        trial_ = select(v, gate.current, false);
    }
    const auto stamp = [&](NodeId node, Line path) {
        const int a = static_cast<int>(node) - 1;
        const int b = static_cast<int>(nodes_[1]) - 1;
        device_utils::stamp_conductance_ds(mna.G, a, b, path.slope);
        if (a >= 0) mna.b[a] -= path.offset;
        if (b >= 0) mna.b[b] += path.offset;
    };
    stamp(nodes_[0], main_path(trial_));
    stamp(nodes_[2], gate.tangent);
}

void Thyristor::stamp_ac(ComplexMNASystem& sys, Real, const DenseVector& x) const {
    const Real vg = core::safe_get_node_voltage(x, nodes_[2]) - core::safe_get_node_voltage(x, nodes_[1]);
    const int ref = static_cast<int>(nodes_[1]) - 1;
    device_utils::stamp_conductance_ds(sys.Y, static_cast<int>(nodes_[0]) - 1, ref, main_path(accepted_).slope);
    device_utils::stamp_conductance_ds(sys.Y, static_cast<int>(nodes_[2]) - 1, ref, gate_path(vg).tangent.slope);
}

std::vector<NoiseSource> Thyristor::get_noise_sources(const DenseVector&, Real) const {
    if (!accepted_.direction || accepted_.transition) return {};
    constexpr Real boltzmann = 1.380649e-23;
    return {{name() + "_thermal", nodes_[0], nodes_[1], 4 * boltzmann * temperature_ / resistance(), true}};
}

}  // namespace kirimaspice::devices
