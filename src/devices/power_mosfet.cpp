// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "kirimaspice/devices/power_mosfet.hpp"

#include "kirimaspice/core/constants.hpp"
#include "kirimaspice/devices/device_evaluation_error.hpp"
#include "temperature_text.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <numbers>
#include <stdexcept>
#include <unordered_map>

namespace kirimaspice::devices {

namespace {

constexpr Real kBoltzmann = 1.380649e-23;  // [J/K]

int index_of(NodeId node) { return node == NODE_GND ? -1 : static_cast<int>(node - 1); }

std::string small_letters(std::string name) {
    std::ranges::transform(name, name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return name;
}

/// ln(1 + exp(x)) without the overflow of exp(x)
core::Dual<2> softplus(const core::Dual<2>& x) {
    return x.value > 0.0 ? x + log1p(exp(-x)) : log1p(exp(x));
}

/// Adds sign * g (V(p) - V(n)) to the rows of a, leaving the node to n of b
template <class Matrix, class Value>
void stamp_controlled(Matrix& matrix, NodeId a, NodeId b, NodeId p, NodeId n, Value g) {
    for (const auto& [node, sign] : {std::pair{a, 1.0}, std::pair{b, -1.0}}) {
        if (node == NODE_GND) continue;
        if (p != NODE_GND) matrix.add_entry(node - 1, p - 1, sign * g);
        if (n != NODE_GND) matrix.add_entry(node - 1, n - 1, -sign * g);
    }
}

}  // namespace

Real PowerMosfetParams::*PowerMosfetParams::named(const std::string& name) {
    using P = PowerMosfetParams;
    static const std::unordered_map<std::string, Real P::*> names = {
        {"vto", &P::vto}, {"vth0", &P::vto}, {"kp", &P::kp}, {"lambda", &P::lambda}, {"theta", &P::theta},
        {"mtriode", &P::mtriode}, {"ksubthres", &P::ksubthres}, {"subshift", &P::subshift},
        {"rd", &P::rd}, {"rs", &P::rs}, {"rg", &P::rg}, {"rb", &P::rb}, {"rds", &P::rds},
        {"rq", &P::rq}, {"vq", &P::vq},
        {"cgs", &P::cgs}, {"cgdmax", &P::cgdmax}, {"cgdmin", &P::cgdmin}, {"a", &P::a},
        {"is", &P::is}, {"n", &P::n}, {"cjo", &P::cjo}, {"vj", &P::vj}, {"m", &P::m}, {"fc", &P::fc},
        {"tt", &P::tt}, {"vp", &P::vp}, {"eg", &P::eg}, {"xti", &P::xti}, {"bv", &P::bv}, {"ibv", &P::ibv}, {"nbv", &P::nbv},
        {"kf", &P::kf}, {"af", &P::af}, {"tnom", &P::tnom}, {"tcvth", &P::tcvth}, {"vtotc", &P::tcvth},
        {"mu", &P::mu}, {"bex", &P::mu}, {"texp0", &P::texp0}, {"texp1", &P::texp1},
        {"trd1", &P::trd1}, {"trd2", &P::trd2}, {"trg1", &P::trg1}, {"trg2", &P::trg2},
        {"trs1", &P::trs1}, {"trs2", &P::trs2}, {"trb1", &P::trb1}, {"trb2", &P::trb2},
        {"tksubthres1", &P::tksubthres1}, {"tksubthres2", &P::tksubthres2}};
    const auto found = names.find(name);
    return found == names.end() ? nullptr : found->second;
}

const char* PowerMosfetParams::error() const {
    if (kp <= 0.0) return "KP must be positive";
    if (theta < 0.0) return "THETA must not be negative";
    if (!(mtriode > 0.0)) return "MTRIODE must be positive";
    if (ksubthres < 0.0) return "KSUBTHRES must not be negative";
    if (cgs < 0.0 || cgdmax < 0.0 || cgdmin < 0.0) return "CGS, CGDMAX and CGDMIN must not be negative";
    if (a < 0.0) return "A must not be negative";
    if (kf < 0.0) return "KF must not be negative";
    if (!(tnom > 0.0)) return "TNOM must be above absolute zero";
    if (!(copies > 0.0)) return "M must be positive";
    return body_diode().error();
}

DiodeParams PowerMosfetParams::body_diode() const {
    DiodeParams d;
    d.is = is;
    d.n = n;
    d.cjo = cjo;
    d.vj = vj;
    d.m = m;
    d.fc = fc;
    d.tt = tt;
    d.vp = vp;
    d.eg = eg;
    d.xti = xti;
    d.bv = std::abs(bv);
    d.ibv = ibv;
    d.nbv = nbv;
    d.tnom = tnom;
    return d;
}

PowerMosfetParams PowerMosfetParams::at(Real temp) const {
    PowerMosfetParams p = *this;
    const Real rise = temp - tnom, sign = p_channel ? -1.0 : 1.0;
    p.vto = sign * ((vto == vto ? vto : 3.0 * sign) + tcvth * rise);
    p.kp = copies * (kp == kp ? kp : p_channel ? 10.0 : 20.0) * std::pow(temp / tnom, mu);
    p.ksubthres = ksubthres * (1.0 + rise * (tksubthres1 + rise * tksubthres2));
    p.cgs = copies * cgs;
    p.cgdmax = copies * cgdmax;
    p.cgdmin = copies * cgdmin;
    if (p.ksubthres < 0.0) {
        throw DeviceEvaluationError("KSUBTHRES is below 0 at " + temperature_text(temp));
    }
    return p;
}

// ---------------------------------------------------------------------- the channel

PowerMosfet::PowerMosfet(DeviceId id, const std::string& name, NodeId drain, NodeId gate, NodeId source,
                         const PowerMosfetParams& card)
    : Device(id, name, card.p_channel ? DeviceType::POWER_MOSFET_P : DeviceType::POWER_MOSFET_N),
      nodes_{drain, gate, source},
      polarity_(card.p_channel ? -1.0 : 1.0),
      card_(card),
      temp_(card.tnom) {
    if (const char* error = card_.error()) throw std::runtime_error(name + ": " + error);
    set_parallel_copies(card_.copies);
    set_temperature(temp_);
}

void PowerMosfet::set_temperature(Real temp_kelvin) {
    if (!(temp_kelvin > 0.0)) throw std::runtime_error("Temperature must be positive: " + name_);
    try {
        p_ = card_.at(temp_kelvin);
    } catch (const DeviceEvaluationError& e) {
        throw DeviceEvaluationError(name_ + ": " + e.what());
    }
    temp_ = temp_kelvin;
}

PowerMosfet::Value PowerMosfet::drain_current(Real vgs, Real vds) const {
    const Value g = Value::variable(vgs, 0), d = Value::variable(vds, 1);
    // Above the threshold for the forward and the reversed channel alike
    const auto forward = [&](const Value& gate, const Value& drain) {
        const Value above = gate - p_.vto;
        const Value beta = p_.kp * (1.0 + p_.lambda * drain) / (1.0 + p_.theta * max(above, Value(0.0)));
        const Value shifted = above - p_.subshift;
        const Value v = p_.ksubthres > 0.0 ? p_.ksubthres * softplus(shifted / p_.ksubthres) : max(shifted, Value(0.0));
        const Value u = p_.mtriode * drain;
        return v <= u ? 0.5 * beta * v * v : beta * u * (v - 0.5 * u);
    };
    return vds < 0.0 ? -forward(g - d, -d) : forward(g, d);
}

core::Depletion PowerMosfet::gate_drain_charge(Real vgd) const {
    const Real s = (p_.cgdmax - p_.cgdmin) / (1.0 + std::numbers::pi / 2.0), middle = p_.cgdmax - s;
    if (!(p_.a > 0.0)) return {middle * vgd, middle};
    const Real x = p_.a * vgd;
    if (x > 0.0) {
        const Real ln_cosh = x + std::log1p(std::exp(-2.0 * x)) - std::numbers::ln2;
        return {middle * vgd + s / p_.a * ln_cosh, middle + s * std::tanh(x)};
    }
    const Real angle = std::atan(x);
    return {middle * vgd + s / p_.a * (x * angle - 0.5 * std::log1p(x * x)), middle + s * angle};
}

std::array<core::Depletion, 2> PowerMosfet::gate_charges(const core::FetVoltages& v) const {
    return {core::Depletion{p_.cgs * v.vgs, p_.cgs}, gate_drain_charge(v.vgs - v.vds)};
}

void PowerMosfet::stamp_dc_nonlinear(MNASystem& mna, const DenseVector& node_voltages) const {
    const auto iterate = channel_voltages([&](NodeId n) { return core::safe_get_node_voltage(node_voltages, n); });
    const auto v = enable_voltage_limiting_ ? core::limit_fet_steps(iterate, last_, p_.vto) : iterate;
    limited_ = v != iterate;
    last_ = v;
    const Value i = drain_current(v.vgs, v.vds);
    const NodeId d = nodes_[0], g = nodes_[1], s = nodes_[2];
    stamp_controlled(mna.G, d, s, g, s, i.slope[0]);
    stamp_controlled(mna.G, d, s, d, s, i.slope[1]);
    const Real source = polarity_ * (i.value - i.slope[0] * v.vgs - i.slope[1] * v.vds);
    if (d != NODE_GND) mna.b[d - 1] -= source;
    if (s != NODE_GND) mna.b[s - 1] += source;
}

void PowerMosfet::stamp_transient(MNASystem& mna, const DenseVector& node_voltages, Real timestep,
                                  IntegrationMethod method, const BDFCoefficients* bdf_coef,
                                  const TR_BDF2_Coefficients* tr_bdf2_coef) const {
    stamp_dc_nonlinear(mna, node_voltages);
    if (!is_dynamic()) return;
    // The charges are those of an N channel times the polarity, so that their
    // capacitances are the same for both
    const auto charges = gate_charges(last_);
    const Real voltages[] = {last_.vgs, last_.vgs - last_.vds};
    const NodeId ends[] = {nodes_[2], nodes_[0]};
    for (std::size_t k = 0; k < 2; ++k) {
        history_[k].stamp_charge(mna, index_of(nodes_[1]), index_of(ends[k]), polarity_ * voltages[k],
                                 {polarity_ * charges[k].q, charges[k].c}, method, timestep, bdf_coef, tr_bdf2_coef);
    }
}

void PowerMosfet::stamp_ac(ComplexMNASystem& sys, Real omega, const DenseVector& dc_solution) const {
    const auto v = channel_voltages([&](NodeId n) { return core::safe_get_node_voltage(dc_solution, n); });
    const Value i = drain_current(v.vgs, v.vds);
    const NodeId d = nodes_[0], g = nodes_[1], s = nodes_[2];
    stamp_controlled(sys.Y, d, s, g, s, Complex(i.slope[0]));
    stamp_controlled(sys.Y, d, s, d, s, Complex(i.slope[1]));
    if (!is_dynamic()) return;
    const auto charges = gate_charges(v);
    stamp_controlled(sys.Y, g, s, g, s, Complex(0.0, omega * charges[0].c));
    stamp_controlled(sys.Y, g, d, g, d, Complex(0.0, omega * charges[1].c));
}

OperatingValues PowerMosfet::operating_values(const DenseVector& x) const {
    const auto v = channel_voltages([&](NodeId node) { return node == NODE_GND ? 0.0 : x[node - 1]; });
    const Value id = drain_current(v.vgs, v.vds);
    const auto [cgs, cgd] = gate_charges(v);
    return FetOperatingPoint{.id = id.value, .vgs = v.vgs, .vds = v.vds, .vth = p_.vto,
                             .gm = id.slope[0], .gds = id.slope[1], .cgs = cgs.c, .cgd = cgd.c}
        .values(polarity_);
}

std::vector<NoiseSource> PowerMosfet::get_noise_sources(const DenseVector& dc_solution, Real frequency) const {
    const auto v = channel_voltages([&](NodeId n) { return core::safe_get_node_voltage(dc_solution, n); });
    const Value i = drain_current(v.vgs, v.vds);
    std::vector<NoiseSource> sources;
    const Real thermal = 4.0 * kBoltzmann * temp_ * 2.0 / 3.0 * std::abs(i.slope[0]);
    if (thermal > 0.0) sources.push_back({name_ + "_thermal", nodes_[0], nodes_[2], thermal, true});
    const Real current = std::abs(i.value) / p_.copies;
    if (p_.kf > 0.0 && current > 0.0 && frequency > 0.0) {
        // The oxide of 100 nm that ngspice-47 takes for every card [F/m^2]
        constexpr Real oxide = core::OXIDE_PERMITTIVITY / 1e-7;
        const Real flicker = p_.copies * p_.kf * std::pow(current, p_.af) / (frequency * oxide * oxide);
        sources.push_back({name_ + "_flicker", nodes_[0], nodes_[2], flicker, true});
    }
    return sources;
}

void PowerMosfet::accept_solution(const DenseVector& node_voltages) {
    if (!is_dynamic()) return;
    const auto charges =
        gate_charges(channel_voltages([&](NodeId n) { return core::accepted_node_voltage(node_voltages, n); }));
    for (std::size_t k = 0; k < 2; ++k) history_[k].accept(polarity_ * charges[k].q);
}

void PowerMosfet::append_charges(const DenseVector& node_voltages, std::vector<Real>& charges) const {
    if (!is_dynamic()) return;
    for (const auto& charge :
         gate_charges(channel_voltages([&](NodeId n) { return core::accepted_node_voltage(node_voltages, n); }))) {
        charges.push_back(charge.q);
    }
}

void PowerMosfet::restore_state() {
    history_ = saved_history_;
    for (const auto& h : history_) h.discard_trial();
}

void PowerMosfet::reset_state() {
    history_ = {};
    saved_history_ = {};
    last_ = {};
    limited_ = false;
}

namespace {

using P = PowerMosfetParams;
constexpr std::array kChannel = {&P::vto, &P::kp, &P::lambda, &P::theta, &P::mtriode, &P::ksubthres, &P::subshift,
                                 &P::cgs, &P::cgdmax, &P::cgdmin, &P::a, &P::kf, &P::af, &P::tcvth, &P::mu,
                                 &P::tksubthres1, &P::tksubthres2};
constexpr std::array kDrift = {&P::rd, &P::rq, &P::vq, &P::texp0, &P::texp1, &P::trd1, &P::trd2};

/// A parameter of the card that an element holds, or null
Real P::* parameter_of(const auto& own, const std::string& name) {
    const auto parameter = P::named(small_letters(name));
    return std::ranges::find(own, parameter) != own.end() ? parameter : nullptr;
}

/// Gives a card a value and the element the card, or leaves both as they were
bool change(P& card, Real P::* parameter, Real value, const auto& apply) {
    if (!parameter || !std::isfinite(value)) return false;
    const Real before = card.*parameter;
    card.*parameter = value;
    if (!card.error()) {
        try {
            apply();
            return true;
        } catch (const DeviceEvaluationError&) {
        }
    }
    card.*parameter = before;
    apply();
    return false;
}

}  // namespace

std::optional<Real> PowerMosfet::get_parameter(const std::string& param_name) const {
    const auto parameter = parameter_of(kChannel, param_name);
    if (!parameter) return std::nullopt;
    if (parameter == &P::vto && std::isnan(card_.vto)) return 3.0 * polarity_;
    if (parameter == &P::kp && std::isnan(card_.kp)) return card_.p_channel ? 10.0 : 20.0;
    return card_.*parameter;
}

bool PowerMosfet::set_parameter(const std::string& param_name, Real value) {
    return change(card_, parameter_of(kChannel, param_name), value, [&] { set_temperature(temp_); });
}

// ---------------------------------------------------------------------- the drain

DriftResistance::DriftResistance(DeviceId id, const std::string& name, NodeId drain, NodeId inner_drain,
                                 NodeId source, const PowerMosfetParams& card)
    : Device(id, name, DeviceType::DRIFT_RESISTANCE),
      nodes_{drain, inner_drain, source},
      polarity_(card.p_channel ? -1.0 : 1.0),
      card_(card),
      temp_(card.tnom) {
    set_parallel_copies(card_.copies);
    set_temperature(temp_);
}

void DriftResistance::set_temperature(Real temp_kelvin) {
    if (!(temp_kelvin > 0.0)) throw std::runtime_error("Temperature must be positive: " + name_);
    const Real rise = temp_kelvin - card_.tnom, ratio = temp_kelvin / card_.tnom;
    const Real factor = card_.texp0 == card_.texp0 ? std::pow(ratio, card_.texp0)
                                                   : 1.0 + rise * (card_.trd1 + rise * card_.trd2);
    if (!(card_.rd * factor > 0.0)) {
        throw DeviceEvaluationError(name_ + ": RD is not above 0 at " + temperature_text(temp_kelvin));
    }
    rd_ = card_.rd * factor / card_.copies;
    rq_ = card_.quasi_saturates() ? card_.rq * std::pow(ratio, card_.texp1) / card_.copies : 0.0;
    temp_ = temp_kelvin;
}

core::Dual<1> DriftResistance::resistance(Real vds) const {
    using Value = core::Dual<1>;
    if (!(rq_ > 0.0) || !(vds > 0.0)) return rd_;
    const Value u = Value::variable(vds, 0);
    return rd_ + rq_ * u / (u + std::abs(card_.vq));
}

void DriftResistance::stamp_dc_nonlinear(MNASystem& mna, const DenseVector& node_voltages) const {
    const auto voltage = [&](NodeId n) { return core::safe_get_node_voltage(node_voltages, n); };
    const Real d = voltage(nodes_[0]), across = d - voltage(nodes_[1]), vds = d - voltage(nodes_[2]);
    const auto conductance = 1.0 / resistance(polarity_ * vds);
    // I = across g(polarity vds)
    const Real slope = across * polarity_ * conductance.slope[0];
    stamp_controlled(mna.G, nodes_[0], nodes_[1], nodes_[0], nodes_[1], conductance.value);
    stamp_controlled(mna.G, nodes_[0], nodes_[1], nodes_[0], nodes_[2], slope);
    if (nodes_[0] != NODE_GND) mna.b[nodes_[0] - 1] += slope * vds;
    if (nodes_[1] != NODE_GND) mna.b[nodes_[1] - 1] -= slope * vds;
}

void DriftResistance::stamp_ac(ComplexMNASystem& sys, Real, const DenseVector& dc_solution) const {
    const auto voltage = [&](NodeId n) { return core::safe_get_node_voltage(dc_solution, n); };
    const Real d = voltage(nodes_[0]), across = d - voltage(nodes_[1]);
    const auto conductance = 1.0 / resistance(polarity_ * (d - voltage(nodes_[2])));
    stamp_controlled(sys.Y, nodes_[0], nodes_[1], nodes_[0], nodes_[1], Complex(conductance.value));
    stamp_controlled(sys.Y, nodes_[0], nodes_[1], nodes_[0], nodes_[2],
                     Complex(across * polarity_ * conductance.slope[0]));
}

std::vector<NoiseSource> DriftResistance::get_noise_sources(const DenseVector& dc_solution, Real) const {
    const auto voltage = [&](NodeId n) { return core::safe_get_node_voltage(dc_solution, n); };
    const Real r = resistance(polarity_ * (voltage(nodes_[0]) - voltage(nodes_[2]))).value;
    return {{name_ + "_thermal", nodes_[0], nodes_[1], 4.0 * kBoltzmann * temp_ / r, true}};
}

std::optional<Real> DriftResistance::get_parameter(const std::string& param_name) const {
    const auto parameter = parameter_of(kDrift, param_name);
    if (!parameter || std::isnan(card_.*parameter)) return std::nullopt;
    return card_.*parameter;
}

bool DriftResistance::set_parameter(const std::string& param_name, Real value) {
    const auto parameter = parameter_of(kDrift, param_name);
    if ((parameter == &P::rq && value < 0.0) || (parameter == &P::rd && !(value > 0.0))) return false;
    return change(card_, parameter, value, [&] { set_temperature(temp_); });
}

}  // namespace kirimaspice::devices
