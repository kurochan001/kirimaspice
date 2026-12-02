// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#include "kirimaspice/devices/bridge.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>
#include <utility>

namespace kirimaspice::devices {
namespace {
Real parameter(const ModelDefinition& model, const char* name, Real fallback) {
    auto it = model.params.find(name);
    if (it == model.params.end()) return fallback;
    if (!std::isfinite(it->second)) throw std::invalid_argument(model.name + ": non-finite " + name);
    return it->second;
}
}

DacBridge::DacBridge(DeviceId id, const std::string& name, NodeId node, std::string pin,
                     const ModelDefinition& model)
    : VoltageSource(id, name, node, NODE_GND, 0.0, 0.0), signal(std::move(pin)),
      input_load(parameter(model, "input_load", 1e-12)),
      low_(parameter(model, "out_low", 0.0)), high_(parameter(model, "out_high", 1.0)),
      undef_(parameter(model, "out_undef", std::midpoint(low_, high_))),
      rise_(parameter(model, "t_rise", 1e-9)), fall_(parameter(model, "t_fall", 1e-9)),
      r_z_(parameter(model, "r_z", 1e12)), ramp_{Logic::x, undef_, undef_, 0.0, 0.0} {
    if (rise_ < 0 || fall_ < 0 || input_load < 0 || r_z_ <= 0)
        throw std::invalid_argument(name + ": invalid DAC delay, input load or Z resistance");
    set_dc_value(undef_);
}

Real DacBridge::level(Real time) const {
    if (time >= ramp_.end) return ramp_.to;
    if (time <= ramp_.start) return ramp_.from;
    return std::lerp(ramp_.from, ramp_.to, (time - ramp_.start) / (ramp_.end - ramp_.start));
}

DacBridge::Ramp DacBridge::next_ramp(Logic value, Real time, Real node_voltage, bool operating_point) const {
    const Real present = ramp_.value == Logic::z ? node_voltage : level(time);
    Real target = undef_;
    switch (value) {
        case Logic::zero: target = low_; break;
        case Logic::one: target = high_; break;
        case Logic::x: break;
        case Logic::z: target = 0.0; break;
        default: throw std::invalid_argument("invalid DAC logic value");
    }
    const Real span = std::abs(high_ - low_);
    const Real duration = (target > present ? rise_ : fall_) *
                          (span > 0 ? std::abs(target - present) / span : 1.0);
    const Real end = operating_point || value == Logic::z ? time : time + duration;
    if (!std::isfinite(end)) throw std::invalid_argument("DAC ramp end is outside the time range");
    return {value, present, target, time, end};
}

void DacBridge::apply_ramp(const Ramp& ramp) {
    ramp_ = ramp;
    set_time(ramp.start);
}

void DacBridge::set_time(std::optional<Real> time) {
    set_dc_value(level(time.value_or(0.0)));
}

void DacBridge::stamp_dc_linear(MNASystem& mna, const DenseVector& voltages) const {
    VoltageSource::stamp_dc_linear(mna, voltages);
    if (ramp_.value == Logic::z) {
        // Positive branch current enters the output: Vout - Rz * I = 0.
        const auto branch = mna.num_nodes + branch_id();
        mna.G.add_entry(branch, branch, -r_z_);
    }
}

AdcBridge::AdcBridge(DeviceId id, const std::string& name, NodeId node, std::string pin,
                     const ModelDefinition& model)
    : Device(id, name, DeviceType::ADC_BRIDGE), signal(std::move(pin)),
      rise_delay(parameter(model, "rise_delay", 1e-9)), fall_delay(parameter(model, "fall_delay", 1e-9)),
      crossing_tolerance(parameter(model, "cross_tol", 1e-12)), nodes_{node},
      low_(parameter(model, "in_low", 0.1)), high_(parameter(model, "in_high", 0.9)) {
    if (rise_delay < 0 || fall_delay < 0 || crossing_tolerance <= 0)
        throw std::invalid_argument(name + ": invalid ADC delay or crossing tolerance");
}

Logic AdcBridge::read(Real voltage, Logic previous) const {
    if (low_ > high_) {
        if (voltage >= low_) return Logic::one;
        if (voltage <= high_) return Logic::zero;
        return previous == Logic::one ? Logic::one : Logic::zero;
    }
    if (voltage >= high_) return Logic::one;
    if (voltage <= low_) return Logic::zero;
    return Logic::x;
}

} // namespace kirimaspice::devices
