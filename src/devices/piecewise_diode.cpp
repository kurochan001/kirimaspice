// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/devices/piecewise_diode.cpp
#include "kirimaspice/devices/piecewise_diode.hpp"

#include "kirimaspice/core/device_utils.hpp"
#include "kirimaspice/util/string_utils.hpp"

#include <spdlog/spdlog.h>

#include <cmath>

namespace kirimaspice::devices {

namespace {

// Ground has no row
int row_of(NodeId node) { return node == NODE_GND ? -1 : static_cast<int>(node - 1); }

// What a region adds to the current of the diode that is off, `beyond` the
// voltage where the region begins: a parabola over `transition`, then a
// straight line of the slope `conductance`, bent towards `limit`
PiecewiseDiode::Point added_by_region(Real beyond, Real conductance, Real transition, const std::optional<Real>& limit) {
    if (!(beyond > 0.0)) return {0.0, 0.0};
    PiecewiseDiode::Point point{conductance * (beyond - transition / 2.0), conductance};
    if (beyond < transition) {
        point = {conductance * beyond * beyond / (2.0 * transition), conductance * beyond / transition};
    }
    if (limit) {
        const Real bent = std::tanh(point.current / *limit);
        point = {*limit * bent, point.conductance * (1.0 - bent * bent)};
    }
    return point;
}

} // namespace

PiecewiseDiode::PiecewiseDiode(DeviceId id, const std::string& name, NodeId anode, NodeId cathode,
                               const PiecewiseDiodeParams& params)
    : Device(id, name, DeviceType::DIODE), nodes_{anode, cathode}, params_(params) {}

Real PiecewiseDiode::voltage(const DenseVector& x) const {
    const auto at = [&](NodeId node) { return node == NODE_GND ? 0.0 : x[node - 1]; };
    return at(nodes_[0]) - at(nodes_[1]);
}

PiecewiseDiode::Point PiecewiseDiode::at(Real voltage) const {
    const Real off = params_.off_resistance ? 1.0 / *params_.off_resistance : gmin_ / parallel_copies();
    const auto on = added_by_region(voltage - params_.forward_voltage, 1.0 / params_.on_resistance - off,
                                    params_.forward_transition, params_.forward_limit);
    Point point{off * voltage + on.current, off + on.conductance};
    if (params_.breakdown_voltage) {
        const auto breakdown = added_by_region(
            -voltage - *params_.breakdown_voltage,
            1.0 / params_.reverse_resistance.value_or(params_.on_resistance) - off, params_.reverse_transition,
            params_.reverse_limit);
        point.current -= breakdown.current;
        point.conductance += breakdown.conductance;
    }
    return {parallel_copies() * point.current, parallel_copies() * point.conductance};
}

void PiecewiseDiode::stamp_dc_nonlinear(MNASystem& mna, const DenseVector& x) const {
    const Real v = voltage(x);
    const auto [current, conductance] = at(v);
    const int anode = row_of(nodes_[0]), cathode = row_of(nodes_[1]);
    device_utils::stamp_conductance_ds(mna.G, anode, cathode, conductance);
    const Real source = current - conductance * v;
    if (anode >= 0) mna.b[static_cast<std::size_t>(anode)] -= source;
    if (cathode >= 0) mna.b[static_cast<std::size_t>(cathode)] += source;
}

void PiecewiseDiode::stamp_transient(MNASystem& mna, const DenseVector& x, Real, IntegrationMethod,
                                     const BDFCoefficients*, const TR_BDF2_Coefficients*) const {
    stamp_dc_nonlinear(mna, x);
}

void PiecewiseDiode::stamp_ac(ComplexMNASystem& sys, Real, const DenseVector& dc_solution) const {
    device_utils::stamp_complex_conductance_ds(sys.Y, row_of(nodes_[0]), row_of(nodes_[1]),
                                               Complex(at(voltage(dc_solution)).conductance, 0.0));
}

OperatingValues PiecewiseDiode::operating_values(const DenseVector& x) const {
    const Real v = voltage(x);
    const auto [current, conductance] = at(v);
    return {{"id", current}, {"vd", v}, {"gd", conductance}};
}

std::optional<Real> PiecewiseDiode::get_parameter(const std::string& name) const {
    const std::string key = util::to_lower_copy(name);
    if (key == "ron") return params_.on_resistance;
    if (key == "roff") return params_.off_resistance.value_or(parallel_copies() / gmin_);
    if (key == "vfwd") return params_.forward_voltage;
    return std::nullopt;
}

bool PiecewiseDiode::set_parameter(const std::string& name, Real value) {
    const std::string key = util::to_lower_copy(name);
    if (key == "vfwd") {
        params_.forward_voltage = value;
        return true;
    }
    if (key != "ron" && key != "roff") return false;
    if (!(value > 0.0)) {
        spdlog::warn("Diode {}: {} must be positive (got {}), not updated", name_, key, value);
        return false;
    }
    if (key == "ron") {
        params_.on_resistance = value;
    } else {
        params_.off_resistance = value;
    }
    return true;
}

Device::Checkpoint PiecewiseDiode::parameter_checkpoint(const std::string& parameter) {
    if (!get_parameter(parameter)) return {};
    return [this, previous = params_] { params_ = previous; };
}

} // namespace kirimaspice::devices
