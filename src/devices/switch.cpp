// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/devices/switch.cpp
#include "kirimaspice/devices/switch.hpp"
#include "kirimaspice/core/device_utils.hpp"
#include "kirimaspice/util/string_utils.hpp"
#include <spdlog/spdlog.h>
#include <algorithm>
#include <cmath>
#include <utility>

namespace kirimaspice::devices {

namespace {

// Ground has no row
int row_of(NodeId node) { return node == NODE_GND ? -1 : static_cast<int>(node - 1); }

} // namespace

Switch::Switch(DeviceId id, const std::string& name, NodeId np, NodeId nn, NodeId ncp, NodeId ncn,
               const SwitchParams& params)
    : Device(id, name, DeviceType::VSWITCH), nodes_{np, nn, ncp, ncn}, params_(params) {
    reset_state();
}

Switch::Switch(DeviceId id, const std::string& name, NodeId np, NodeId nn,
               const std::string& control_vsource_name, const SwitchParams& params)
    : Device(id, name, DeviceType::ISWITCH),
      nodes_{np, nn},
      control_vsource_name_(control_vsource_name),
      params_(params) {
    reset_state();
}

Switch::State Switch::state_at(const DenseVector& x, std::size_t num_nodes) const {
    const auto voltage = [&](NodeId node) { return node == NODE_GND ? 0.0 : x[node - 1]; };
    if (current_controlled() && control_branch_id_ == INVALID_BRANCH) {
        throw std::runtime_error(fmt::format("Switch {}: the source {} has no branch", name(),
                                             control_vsource_name_));
    }
    const Real control = current_controlled() ? x[num_nodes + control_branch_id_]
                                              : voltage(nodes_[2]) - voltage(nodes_[3]);
    const Real width = std::abs(params_.hysteresis);
    if (control > params_.threshold + width) return {true, Side::ABOVE, control};
    if (control < params_.threshold - width) return {false, Side::BELOW, control};
    if (params_.hysteresis > 0.0) return {present_.on, Side::BAND, control};
    return {accepted_.side == Side::BAND ? accepted_.on : accepted_.side == Side::BELOW, Side::BAND, control};
}

Real Switch::crossing_to(const State& state) const {
    // Without a point before, or without a way, the switch turns at the start
    if (!saved_.control || *saved_.control == *state.control) return 0.0;
    // The far edge of the band, or the near one where entering it is enough
    const bool far = params_.hysteresis > 0.0 || saved_.side == Side::BAND;
    const Real width = std::abs(params_.hysteresis);
    const Real edge = params_.threshold + (state.on == far ? width : -width);
    return std::clamp((edge - *saved_.control) / (*state.control - *saved_.control), 0.0, 1.0);
}

Real Switch::conductance() const {
    if (present_.on) return 1.0 / params_.on_resistance;
    return params_.off_resistance ? 1.0 / *params_.off_resistance : gmin_;
}

void Switch::stamp_dc_nonlinear(MNASystem& mna, const DenseVector& x) const {
    const State state = std::exchange(guess_, false) ? accepted_ : state_at(x, mna.num_nodes);
    changed_ = state.on != present_.on;
    // The first solution past the threshold, before the switch acts on it
    if (changed_ && state.on != saved_.on) crossing_ = crossing_to(state);
    present_ = state;
    device_utils::stamp_conductance_ds(mna.G, row_of(nodes_[0]), row_of(nodes_[1]), conductance());
}

void Switch::stamp_transient(MNASystem& mna, const DenseVector& x, Real, IntegrationMethod,
                             const BDFCoefficients*, const TR_BDF2_Coefficients*) const {
    stamp_dc_nonlinear(mna, x);
}

void Switch::stamp_ac(ComplexMNASystem& sys, Real, const DenseVector&) const {
    device_utils::stamp_complex_conductance_ds(sys.Y, row_of(nodes_[0]), row_of(nodes_[1]),
                                               Complex(conductance(), 0.0));
}

std::vector<NoiseSource> Switch::get_noise_sources(const DenseVector&, Real) const {
    constexpr Real k_boltzmann = 1.380649e-23;  // J/K
    return {{name() + "_thermal", nodes_[0], nodes_[1],
             4.0 * k_boltzmann * temperature_ * conductance(), true}};
}

std::optional<Real> Switch::get_parameter(const std::string& name) const {
    const std::string key = util::to_lower_copy(name);
    if (key == "ron") return params_.on_resistance;
    if (key == "roff") return params_.off_resistance.value_or(1.0 / gmin_);
    if (key == (current_controlled() ? "it" : "vt")) return params_.threshold;
    if (key == (current_controlled() ? "ih" : "vh")) return params_.hysteresis;
    return std::nullopt;
}

bool Switch::set_parameter(const std::string& name, Real value) {
    const std::string key = util::to_lower_copy(name);
    if (key == "ron" || key == "roff") {
        if (!(value > 0.0)) {
            spdlog::warn("Switch {}: {} must be positive (got {}), not updated", name_, key, value);
            return false;
        }
        if (key == "ron") {
            params_.on_resistance = value;
        } else {
            params_.off_resistance = value;
        }
        return true;
    }
    if (key == (current_controlled() ? "it" : "vt")) {
        params_.threshold = value;
        return true;
    }
    if (key == (current_controlled() ? "ih" : "vh")) {
        params_.hysteresis = value;
        return true;
    }
    return false;
}

Device::Checkpoint Switch::parameter_checkpoint(const std::string& parameter) {
    if (!get_parameter(parameter)) return {};
    return [this, previous = params_] { params_ = previous; };
}

} // namespace kirimaspice::devices
