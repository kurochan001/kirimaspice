// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "kirimaspice/devices/epitaxial_layer.hpp"

#include "kirimaspice/core/constants.hpp"
#include "kirimaspice/devices/device_evaluation_error.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <stdexcept>

namespace kirimaspice::devices {

namespace {

int index_of(NodeId node) { return node == NODE_GND ? -1 : static_cast<int>(node - 1); }

}  // namespace

EpitaxialLayer::EpitaxialLayer(DeviceId id, const std::string& name, NodeId contact_side, NodeId collector,
                               NodeId base, bool pnp, const BJTParams& card)
    : Device(id, name, DeviceType::EPITAXIAL_LAYER),
      nodes_{contact_side, collector, base},
      polarity_(pnp ? -1.0 : 1.0),
      card_(card),
      temp_(card.tnom) {
    if (const char* error = card_.error()) throw std::runtime_error(name + ": " + error);
    if (!(card_.rco > 0.0)) throw std::runtime_error(name + ": RCO must be above 0");
    set_parallel_copies(card_.copies);
    set_temperature(temp_);
}

void EpitaxialLayer::set_temperature(Real temp_kelvin) {
    if (!(temp_kelvin > 0.0)) throw std::runtime_error("Temperature must be positive: " + name_);
    p_ = card_.at(temp_kelvin, polarity_ < 0.0);
    temp_ = temp_kelvin;
    vt_ = core::compute_thermal_voltage(temp_kelvin);
}

EpitaxialLayer::State EpitaxialLayer::evaluate(Real vbc, Real vbw) const {
    const Value c = Value::variable(vbc, 0), w = Value::variable(vbw, 1), across = c - w;
    // K - 1, which keeps its digits where GAMMA exp(v / Vt) is small
    const auto excess = [&](const Value& v) {
        const Value injected = p_.gamma * exp(v / vt_);
        return injected / (1.0 + sqrt(1.0 + injected));
    };
    const Value kc = excess(c), kw = excess(w);
    const Value injection = vt_ * (kc - kw - (log1p(0.5 * kc) - log1p(0.5 * kw)));
    return {(across + injection) / (p_.rco * (1.0 + abs(across) / p_.vo)), p_.qco * kc, p_.qco * kw};
}

void EpitaxialLayer::stamp_dc_nonlinear(MNASystem& mna, const DenseVector& node_voltages) const {
    const auto requested = control_voltages([&](NodeId n) { return core::safe_get_node_voltage(node_voltages, n); });
    auto v = requested;
    if (enable_voltage_limiting_ && p_.gamma > 0.0) {
        // K grows as exp(v / (2 Vt)) from GAMMA exp(v / Vt) = 1 on
        const Real knee = -vt_ * std::log(p_.gamma);
        for (std::size_t k = 0; k < v.size(); ++k) v[k] = core::limit_junction_step(requested[k], last_[k], 2.0 * vt_, knee);
    }
    limited_ = v != requested;
    last_ = v;
    const Value i = evaluate(v[0], v[1]).current;
    if (!std::isfinite(i.value) || !std::isfinite(i.slope[0]) || !std::isfinite(i.slope[1])) {
        throw DeviceEvaluationError(name_ + ": the current of the epitaxial layer is out of range");
    }
    const int w = index_of(nodes_[0]), c = index_of(nodes_[1]), b = index_of(nodes_[2]);
    const auto row = [&](int node, Real sign) {
        if (node < 0) return;
        const auto add = [&](int column, Real g) {
            if (column >= 0) mna.G.add_entry(node, column, sign * g);
        };
        add(b, i.slope[0] + i.slope[1]);
        add(c, -i.slope[0]);
        add(w, -i.slope[1]);
        mna.b[node] -= sign * polarity_ * (i.value - i.slope[0] * v[0] - i.slope[1] * v[1]);
    };
    row(w, 1.0);
    row(c, -1.0);
}

void EpitaxialLayer::stamp_transient(MNASystem& mna, const DenseVector& node_voltages, Real timestep,
                                     IntegrationMethod method, const BDFCoefficients* bdf_coef,
                                     const TR_BDF2_Coefficients* tr_bdf2_coef) const {
    stamp_dc_nonlinear(mna, node_voltages);
    if (!is_dynamic()) return;
    // The charges are those of an NPN transistor times the polarity, so that
    // their capacitances are the same for both
    const auto charge = evaluate(last_[0], last_[1]);
    const int b = index_of(nodes_[2]);
    history_[0].stamp_charge(mna, b, index_of(nodes_[1]), polarity_ * last_[0],
                             {polarity_ * charge.qbc.value, charge.qbc.slope[0]}, method, timestep, bdf_coef, tr_bdf2_coef);
    history_[1].stamp_charge(mna, b, index_of(nodes_[0]), polarity_ * last_[1],
                             {polarity_ * charge.qbw.value, charge.qbw.slope[1]}, method, timestep, bdf_coef, tr_bdf2_coef);
}

void EpitaxialLayer::stamp_ac(ComplexMNASystem& sys, Real omega, const DenseVector& dc_solution) const {
    const auto v = control_voltages([&](NodeId n) { return core::safe_get_node_voltage(dc_solution, n); });
    const State s = evaluate(v[0], v[1]);
    const NodeId w = nodes_[0], c = nodes_[1], b = nodes_[2];
    // y (V(cp) - V(cn)) from p to n
    const auto stamp = [&](NodeId p, NodeId n, NodeId cp, NodeId cn, Complex y) {
        for (const auto& [node, sign] : {std::pair{p, 1.0}, std::pair{n, -1.0}}) {
            if (node == NODE_GND) continue;
            if (cp != NODE_GND) sys.Y.add_entry(node - 1, cp - 1, sign * y);
            if (cn != NODE_GND) sys.Y.add_entry(node - 1, cn - 1, -sign * y);
        }
    };
    stamp(w, c, b, c, s.current.slope[0]);
    stamp(w, c, b, w, s.current.slope[1]);
    if (!is_dynamic()) return;
    stamp(b, c, b, c, Complex(0.0, omega * s.qbc.slope[0]));
    stamp(b, w, b, w, Complex(0.0, omega * s.qbw.slope[1]));
}

void EpitaxialLayer::accept_solution(const DenseVector& node_voltages) {
    if (!is_dynamic()) return;
    const auto v = control_voltages([&](NodeId n) { return core::accepted_node_voltage(node_voltages, n); });
    const State s = evaluate(v[0], v[1]);
    history_[0].accept(polarity_ * s.qbc.value);
    history_[1].accept(polarity_ * s.qbw.value);
}

void EpitaxialLayer::append_charges(const DenseVector& node_voltages, std::vector<Real>& charges) const {
    if (!is_dynamic()) return;
    const auto v = control_voltages([&](NodeId n) { return core::accepted_node_voltage(node_voltages, n); });
    const State s = evaluate(v[0], v[1]);
    charges.insert(charges.end(), {s.qbc.value, s.qbw.value});
}

void EpitaxialLayer::restore_state() {
    history_ = saved_history_;
    for (const auto& h : history_) h.discard_trial();
}

void EpitaxialLayer::reset_state() {
    history_ = {};
    saved_history_ = {};
    last_ = {};
    limited_ = false;
}

namespace {

/// A parameter of the layer
Real BJTParams::* layer_parameter(std::string name) {
    std::ranges::transform(name, name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    const auto parameter = bjt_parameter(name);
    return std::ranges::find(kQuasiSaturation, parameter) != kQuasiSaturation.end() ? parameter : nullptr;
}

}  // namespace

std::optional<Real> EpitaxialLayer::get_parameter(const std::string& param_name) const {
    const auto parameter = layer_parameter(param_name);
    if (!parameter) return std::nullopt;
    const Real value = card_.*parameter;
    if (std::isnan(value)) return parameter == &BJTParams::cn ? card_.mobility_exponent(polarity_ < 0.0) : card_.velocity_exponent(polarity_ < 0.0);
    return value;
}

bool EpitaxialLayer::set_parameter(const std::string& param_name, Real value) {
    const auto parameter = layer_parameter(param_name);
    if (!parameter || !std::isfinite(value) || (parameter == &BJTParams::rco && !(value > 0.0))) return false;
    const Real before = card_.*parameter;
    card_.*parameter = value;
    if (card_.error()) {
        card_.*parameter = before;
        return false;
    }
    set_temperature(temp_);
    return true;
}

}  // namespace kirimaspice::devices
