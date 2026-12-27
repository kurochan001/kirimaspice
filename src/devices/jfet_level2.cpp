// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/devices/jfet_level2.cpp
#include "kirimaspice/devices/jfet_level2.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace kirimaspice::devices {

namespace {

// The conductance in the equation of an average, G (<v> - v) + G T d<v>/dt = 0
// [S]. The tolerances of currents then hold <v> to 1e-9 V, and a GMIN of
// 1e-12 S at its node does not move it.
constexpr Real kAverageConductance = 1e-3;

// The width of the change to the depleted channel in the gate charge [V]
constexpr Real kGateChargeWidth = 0.2;

// Below this VGT [V] there is no current: its powers would not be numbers
constexpr Real kSmallestDrive = 1e-40;

template <class T>
T power(const T& base, Real exponent) {
    return exp(exponent * log(base));
}

}  // namespace

const char* JfetLevel2Card::error() const {
    if (!(beta > 0.0)) return "BETA must be positive";
    if (!(vbi > 0.0)) return "VBI must be positive";
    if (!(vto < vbi)) return "VTO must be below VBI";
    if (!(p > 0.0) || !(q > 0.0)) return "P and Q must be positive";
    if (!(xi > 0.0)) return "XI must be positive";
    if (!(mxi >= 0.0)) return "MXI must not be negative";
    if (!(z >= 0.0)) return "Z must not be negative";
    if (!(vst >= 0.0)) return "VST must not be negative";
    if (!(taug >= 0.0) || !(taud >= 0.0)) return "TAUG and TAUD must not be negative";
    if (!(delta >= 0.0)) return "DELTA must not be negative";
    if (!(is > 0.0)) return "IS must be positive";
    if (!(n > 0.0)) return "N must be positive";
    if (!(ibd >= 0.0)) return "IBD must not be negative";
    if (!(vbd > 0.0)) return "VBD must be positive";
    if (!(cgs >= 0.0) || !(cgd >= 0.0) || !(cds >= 0.0)) return "CGS, CGD and CDS must not be negative";
    if (!(fc >= 0.0 && fc < 1.0)) return "FC must be from 0 to below 1";
    if (!(tnom > 0.0)) return "TNOM must be above absolute zero";
    return nullptr;
}

bool JfetLevel2Card::has_slow_voltages() const {
    if (!(taug > 0.0)) return false;
    const std::array coefficients{lfgam, lfg1, lfg2, hfgam.value_or(lfgam), hfg1, hfg2, hfeta, hfe1, hfe2};
    return std::ranges::any_of(coefficients, [](Real c) { return c != 0.0; });
}

JfetLevel2::JfetLevel2(DeviceId id, const std::string& name, bool p_channel, NodeId drain, NodeId gate,
                       NodeId source, const SlowNodes& slow, const JfetLevel2Card& card, Real area)
    : Device(id, name, p_channel ? DeviceType::JFET_LEVEL2_P : DeviceType::JFET_LEVEL2_N),
      sign_(p_channel ? -1.0 : 1.0),
      nodes_{drain, gate, source},
      card_(card),
      area_(area) {
    if (const char* error = card.error()) throw std::runtime_error(name + ": " + error);
    if (!(area > 0.0)) throw std::runtime_error(name + ": the area must be positive");
    if (slow.voltages.has_value() != card.has_slow_voltages() || slow.power.has_value() != card.has_slow_power()) {
        throw std::logic_error(name + ": the nodes of the averages do not go with the card");
    }
    if (slow.voltages) {
        slow_gs_ = nodes_.size();
        nodes_.push_back(slow.voltages->first);
        slow_gd_ = nodes_.size();
        nodes_.push_back(slow.voltages->second);
    }
    if (slow.power) {
        slow_power_ = nodes_.size();
        nodes_.push_back(*slow.power);
    }
    set_temperature(card.tnom);
}

void JfetLevel2::set_temperature(Real kelvin) {
    if (!(kelvin > 0.0)) throw std::runtime_error("Temperature must be positive: " + name_);
    temperature_ = kelvin;
    const Real vt = core::compute_thermal_voltage(kelvin);
    nvt_ = card_.n * vt;
    is_ = card_.is * std::exp((kelvin / card_.tnom - 1.0) * 1.11 / vt);
    vbi_ = core::junction_potential_at(card_.vbi, kelvin, card_.tnom);
    cgs_ = core::depletion_capacitance_at(card_.cgs, card_.vbi, vbi_, 0.5, kelvin, card_.tnom);
    cgd_ = core::depletion_capacitance_at(card_.cgd, card_.vbi, vbi_, 0.5, kelvin, card_.tnom);
}

JfetLevel2::Variable JfetLevel2::forward_current(const Variable& vgs, const Variable& vgd, const Variable& slow_gs,
                                                 const Variable& slow_gd) const {
    const Variable vds = vgs - vgd;
    const Variable low = card_.lfgam - card_.lfg1 * slow_gs + card_.lfg2 * slow_gd;
    const Variable high = card_.hfgam.value_or(card_.lfgam) - card_.hfg1 * slow_gs + card_.hfg2 * slow_gd;
    const Variable eta = card_.hfeta - card_.hfe1 * slow_gd + card_.hfe2 * slow_gs;
    const Variable vgst = vgs - card_.vto - low * slow_gd - high * (vgd - slow_gd) - eta * (vgs - slow_gs);

    const Variable vst = card_.vst * (1.0 + card_.mvst * vds);
    Variable vgt;
    if (vst > 0.0) {
        const Variable x = vgst / vst;
        vgt = vst * (x > 0.0 ? x + log1p(exp(-x)) : log1p(exp(x)));
    } else {
        vgt = max(vgst, Variable(0.0));
    }
    if (!(vgt > kSmallestDrive)) return 0.0;

    const Real width = vbi_ - card_.vto;
    const Variable vdp = card_.p / card_.q * vds * power(vgt / width, card_.p - card_.q);
    const Variable velocity = card_.xi * width + card_.mxi * vgt;
    const Variable saturation = velocity / (velocity + vgt);  // VSAT/VGT
    const Variable a = vdp * std::sqrt(1.0 + card_.z) / (saturation * vgt);
    // VDT/VSAT = 2 a/(sqrt((a + 1)^2 + Z) + sqrt((a - 1)^2 + Z)), which loses
    // no digits at a small VDS, and divided by a at a large one
    const auto root = [&](const Variable& sum, const Variable& z) { return sqrt(sum * sum + z); };
    Variable knee;
    if (a > 1.0) {
        const Variable b = 1.0 / a;
        knee = 2.0 / (root(1.0 + b, card_.z * b * b) + root(1.0 - b, card_.z * b * b));
    } else {
        knee = 2.0 * a / (root(a + 1.0, card_.z) + root(a - 1.0, card_.z));
    }
    const Variable drop = saturation * knee;  // VDT/VGT
    const Variable share = drop < 1.0 ? -expm1(card_.q * log1p(-drop)) : Variable(1.0);
    return card_.beta * (1.0 + card_.lambda * vds) * power(vgt, card_.q) * share;
}

JfetLevel2::Channel JfetLevel2::channel(const Inputs& at) const {
    std::array<Variable, kInputs> v;
    for (std::size_t k = 0; k < kInputs; ++k) v[k] = Variable::variable(at[k], k);
    if (!slow_gs_) {
        v[2] = v[0];
        v[3] = v[1];
    }
    // Below VDS = 0 the source acts as the drain
    const bool forward = at[0] >= at[1];
    const Variable current =
        area_ * (forward ? forward_current(v[0], v[1], v[2], v[3]) : -forward_current(v[1], v[0], v[3], v[2]));
    const Variable power = card_.delta / area_ * current * (v[0] - v[1]);
    return {current / (1.0 + (slow_power_ ? v[4] : power)), power};
}

JfetLevel2::SlowChannel JfetLevel2::slow_channel(Real vgs, Real vgd) const {
    // At rest the averages are the voltages, and h is the power's
    Inputs at{vgs, vgd, vgs, vgd, 0.0};
    const Channel start = channel(at);
    if (!slow_power_) {
        const auto& s = start.current.slope;
        return {start.current.value, s[0] + s[1] + s[2] + s[3], -s[1] - s[3]};
    }
    at[4] = start.power.value;
    const Channel end = channel(at);
    const auto& s = end.current.slope;
    const auto& h = end.power.slope;
    const auto total = [&](std::size_t k) { return s[k] + s[k + 2] + s[4] * (h[k] + h[k + 2]); };
    return {end.current.value, total(0) + total(1), -total(1)};
}

JfetLevel2::Junction JfetLevel2::junction(Real v) const {
    // An exponential goes on in a straight line where it would overflow
    const auto exponential = [](Real voltage, Real scale, Real current) -> Junction {
        const Real x = voltage / scale;
        const Real top = std::min(x, core::EXP_OVERFLOW_LIMIT);
        const Real e = std::exp(top);
        return {current * (std::expm1(top) + e * (x - top)), current / scale * e};
    };
    const Junction forward = exponential(v, nvt_, area_ * is_);
    if (!(card_.ibd > 0.0)) return forward;
    const Junction breakdown = exponential(-v, card_.vbd, area_ * card_.ibd);
    return {forward.current - breakdown.current, forward.conductance + breakdown.conductance};
}

// The steps of a junction, and then those of a gate, as SPICE limits a JFET's
Real JfetLevel2::limited_junction_voltage(Real v, std::optional<Real>& last) const {
    Real limited = v;
    if (limiting_ && last) {
        limited = core::limit_junction_step(v, *last, nvt_, core::compute_vcrit(nvt_, area_ * is_));
        if (card_.ibd > 0.0) {
            const Real vcrit = core::compute_vcrit(card_.vbd, area_ * card_.ibd);
            limited = -core::limit_junction_step(-limited, -*last, card_.vbd, vcrit);
        }
        limited = core::limit_fet_gate_step(limited, *last, card_.vto);
    }
    limited_ = limited_ || limited != v;
    last = limited;
    return limited;
}

device_utils::GateCharge JfetLevel2::gate_charge(Real vgs, Real vgd) const {
    using Pair = core::Dual<2>;
    const Pair gs = Pair::variable(vgs, 0), gd = Pair::variable(vgd, 1);
    const Pair vds = gs - gd;
    // Half of |VDS|, rounded off around 0, less half of VDS: from VGS up to
    // the higher and from VGD down to the lower of the two voltages
    const Real round = 0.5 * card_.xi * (vbi_ - card_.vto) / (card_.xi + 1.0);
    const Pair step = 0.5 * (sqrt(vds * vds + round * round) - vds);
    const Pair coupling = card_.acgam * vds;
    // Below VTO only the part XC of the capacitance is left
    const Pair higher = gs + step + coupling;
    const Pair over = (1.0 - card_.xc) * (higher - card_.vto);
    const Pair v = higher + 0.5 * (sqrt(over * over + kGateChargeWidth * kGateChargeWidth) - over);
    const core::Depletion depletion = core::depletion(v.value, cgs_, vbi_, 0.5, card_.fc);
    const Pair charge = area_ * (depletion.q + depletion.c * (v - v.value) + cgd_ * (gd - step + coupling));
    return {charge.value, charge.slope[0], charge.slope[1]};
}

std::array<core::Depletion, 2> JfetLevel2::gate_branches(const device_utils::GateVoltages& v) const {
    return device_utils::split_gate_charge([this](Real gs, Real gd) { return gate_charge(gs, gd); }, v, state_.last,
                                           state_.gate_source, state_.gate_drain);
}

template <class Voltage>
JfetLevel2::Inputs JfetLevel2::inputs(const Voltage& voltage) const {
    const Real vg = voltage(nodes_[1]);
    Inputs at{sign_ * (vg - voltage(nodes_[2])), sign_ * (vg - voltage(nodes_[0]))};
    at[2] = slow_gs_ ? sign_ * voltage(nodes_[*slow_gs_]) : at[0];
    at[3] = slow_gd_ ? sign_ * voltage(nodes_[*slow_gd_]) : at[1];
    if (slow_power_) at[4] = voltage(nodes_[*slow_power_]);
    return at;
}

JfetLevel2::Inputs JfetLevel2::inputs_at(const DenseVector& x) const {
    return inputs([&](NodeId node) { return core::safe_get_node_voltage(x, node); });
}

JfetLevel2::Inputs JfetLevel2::accepted_inputs(const DenseVector& node_voltages) const {
    return inputs([&](NodeId node) { return core::accepted_node_voltage(node_voltages, node); });
}

template <class Matrix>
void JfetLevel2::stamp_currents(Matrix& matrix, const DenseVector& x, DenseVector* rhs) const {
    Inputs at = inputs_at(x);
    if (rhs) {
        limited_ = false;
        const bool instant_voltages = !slow_gs_;
        for (std::size_t k = 0; k < 2; ++k) {
            at[k] = limited_junction_voltage(at[k], last_junction_[k]);
            if (instant_voltages) at[k + 2] = at[k];
        }
    }
    const int d = row(0), g = row(1), s = row(2);
    const auto add = [&](int r, int c, Real value) {
        if (r >= 0 && c >= 0) matrix.add_entry(static_cast<std::uint32_t>(r), static_cast<std::uint32_t>(c), value);
    };
    // A current of the frame of the N channel from the row `from` to the row
    // `to`. The voltages change their sign with it, the power does not
    const auto stamp = [&](int from, int to, const Variable& current, Real sign) {
        const auto& slope = current.slope;
        const std::array<std::pair<int, Real>, 6> columns{{{g, sign * sign_ * (slope[0] + slope[1])},
                                                           {s, -sign * sign_ * slope[0]},
                                                           {d, -sign * sign_ * slope[1]},
                                                           {slow_gs_ ? row(*slow_gs_) : -1, sign * sign_ * slope[2]},
                                                           {slow_gd_ ? row(*slow_gd_) : -1, sign * sign_ * slope[3]},
                                                           {slow_power_ ? row(*slow_power_) : -1, sign * slope[4]}}};
        for (const auto& [column, conductance] : columns) {
            add(from, column, conductance);
            add(to, column, -conductance);
        }
        if (!rhs) return;
        Real rest = current.value;
        for (std::size_t k = 0; k < kInputs; ++k) rest -= slope[k] * at[k];
        if (from >= 0) (*rhs)[static_cast<std::size_t>(from)] -= sign * rest;
        if (to >= 0) (*rhs)[static_cast<std::size_t>(to)] += sign * rest;
    };

    const Channel ch = channel(at);
    stamp(d, s, ch.current, sign_);
    for (const auto& [other, k] : {std::pair{s, 0}, std::pair{d, 1}}) {
        const Real v = at[static_cast<std::size_t>(k)];
        const Junction own = junction(v);
        Variable current(own.current + gmin_ * v);
        current.slope[static_cast<std::size_t>(k)] = own.conductance + gmin_;
        stamp(g, other, current, sign_);
    }
    if (slow_gs_) {
        for (const auto& [node, other] : {std::pair{*slow_gs_, s}, std::pair{*slow_gd_, d}}) {
            add(row(node), row(node), kAverageConductance);
            add(row(node), g, -kAverageConductance);
            add(row(node), other, kAverageConductance);
        }
    }
    if (slow_power_) {
        const int h = row(*slow_power_);
        add(h, h, kAverageConductance);
        stamp(h, -1, -kAverageConductance * ch.power, 1.0);
    }
}

void JfetLevel2::stamp_dc_nonlinear(MNASystem& mna, const DenseVector& x) const { stamp_currents(mna.G, x, &mna.b); }

void JfetLevel2::stamp_transient(MNASystem& mna, const DenseVector& x, Real timestep, IntegrationMethod method,
                                 const BDFCoefficients* bdf_coef, const TR_BDF2_Coefficients* tr_bdf2_coef) const {
    stamp_currents(mna.G, x, &mna.b);
    const Inputs at = inputs_at(x);
    if (has_gate_charge()) {
        const auto stamp = [&](int other, Real v, const core::Depletion& charge,
                               const device_utils::CapacitorHistory& history) {
            // In the frame of the N channel, so that a P channel has its nodes
            // the other way round
            int from = row(1), to = other;
            if (sign_ < 0.0) std::swap(from, to);
            history.stamp_charge(mna, from, to, v, charge, method, timestep, bdf_coef, tr_bdf2_coef);
        };
        const auto [source, drain] = gate_branches({at[0], at[1]});
        stamp(row(2), at[0], source, state_.gate_source);
        stamp(row(0), at[1], drain, state_.gate_drain);
    }
    const auto capacitor = [&](int from, int to, Real c, const device_utils::CapacitorHistory& history) {
        history.stamp(mna, from, to, c, method, timestep, bdf_coef, tr_bdf2_coef);
    };
    if (card_.cds > 0.0) capacitor(row(0), row(2), area_ * card_.cds, state_.drain_source);
    if (slow_gs_) {
        capacitor(row(*slow_gs_), -1, kAverageConductance * card_.taug, state_.slow_gs);
        capacitor(row(*slow_gd_), -1, kAverageConductance * card_.taug, state_.slow_gd);
    }
    if (slow_power_) capacitor(row(*slow_power_), -1, kAverageConductance * card_.taud, state_.slow_power);
}

void JfetLevel2::stamp_ac(ComplexMNASystem& sys, Real omega, const DenseVector& bias) const {
    stamp_currents(sys.Y, bias, nullptr);
    const auto capacitor = [&](int from, int to, Real c) {
        device_utils::stamp_complex_capacitor(sys.Y, from, to, Complex(0.0, omega * c), 1.0);
    };
    if (has_gate_charge()) {
        const Inputs at = inputs_at(bias);
        const auto gate = gate_charge(at[0], at[1]);
        capacitor(row(1), row(2), gate.gs);
        capacitor(row(1), row(0), gate.gd);
    }
    if (card_.cds > 0.0) capacitor(row(0), row(2), area_ * card_.cds);
    if (slow_gs_) {
        capacitor(row(*slow_gs_), -1, kAverageConductance * card_.taug);
        capacitor(row(*slow_gd_), -1, kAverageConductance * card_.taug);
    }
    if (slow_power_) capacitor(row(*slow_power_), -1, kAverageConductance * card_.taud);
}

std::vector<NoiseSource> JfetLevel2::get_noise_sources(const DenseVector& bias, Real frequency) const {
    const Inputs at = inputs_at(bias);
    const SlowChannel ch = slow_channel(at[0], at[1]);
    std::vector<NoiseSource> sources;
    if (ch.gm != 0.0) {
        const Real thermal = core::thermal_noise_current_sq(std::abs(ch.gm), 2.0 / 3.0, temperature_);
        sources.push_back({name_ + "_thermal", nodes_[0], nodes_[2], thermal, true});
    }
    if (card_.kf > 0.0 && frequency > 0.0) {
        // The current of the drain, of one of the M transistors, and at least
        // ngspice's 1e-38 A
        const Real current = std::max(std::abs(ch.id - junction(at[1]).current - gmin_ * at[1]), 1e-38);
        const Real flicker = parallel_copies() * core::flicker_noise_simple_sq(current / parallel_copies(), card_.kf,
                                                                               card_.af, 1.0, frequency);
        sources.push_back({name_ + "_flicker", nodes_[0], nodes_[2], flicker, true});
    }
    return sources;
}

OperatingValues JfetLevel2::operating_values(const DenseVector& x) const {
    const Inputs at = inputs_at(x);
    const SlowChannel ch = slow_channel(at[0], at[1]);
    const auto gate = gate_charge(at[0], at[1]);
    return FetOperatingPoint{.id = ch.id, .vgs = at[0], .vds = at[0] - at[1], .vth = card_.vto, .gm = ch.gm,
                             .gds = ch.gds, .cgs = gate.gs, .cgd = gate.gd}
        .values(sign_);
}

void JfetLevel2::reset_state() {
    state_ = {};
    saved_ = {};
    last_junction_ = {};
    limited_ = false;
}

void JfetLevel2::accept_solution(const DenseVector& node_voltages) {
    const Inputs at = accepted_inputs(node_voltages);
    const auto voltage = [&](std::size_t k) { return core::accepted_node_voltage(node_voltages, nodes_[k]); };
    if (has_gate_charge()) {
        const auto [source, drain] = gate_branches({at[0], at[1]});
        state_.gate_source.accept(source.q);
        state_.gate_drain.accept(drain.q);
    }
    state_.last = {at[0], at[1]};
    if (card_.cds > 0.0) state_.drain_source.accept(voltage(0) - voltage(2));
    if (slow_gs_) {
        state_.slow_gs.accept(voltage(*slow_gs_));
        state_.slow_gd.accept(voltage(*slow_gd_));
    }
    if (slow_power_) state_.slow_power.accept(voltage(*slow_power_));
}

void JfetLevel2::append_charges(const DenseVector& node_voltages, std::vector<Real>& charges) const {
    const Inputs at = accepted_inputs(node_voltages);
    if (has_gate_charge()) {
        const auto [source, drain] = gate_branches({at[0], at[1]});
        charges.insert(charges.end(), {source.q, drain.q});
    }
    if (card_.cds > 0.0) charges.push_back(area_ * card_.cds * (at[0] - at[1]));
}

}  // namespace kirimaspice::devices
