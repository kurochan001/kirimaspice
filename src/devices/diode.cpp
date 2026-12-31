// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/devices/diode.cpp
#include "kirimaspice/devices/diode.hpp"
#include "kirimaspice/core/constants.hpp"
#include "kirimaspice/core/device_utils.hpp"
#include "kirimaspice/devices/device_evaluation_error.hpp"
#include "temperature_text.hpp"
#include <spdlog/spdlog.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include <map>
#include <stdexcept>

namespace kirimaspice::devices {

namespace {

using Value = Diode::Value;

/// scale (exp(v / vt) - 1), linear where the exponential would overflow
Value exponential(const Value& v, Real vt, Real scale) {
    constexpr Real kNoCutoff = -std::numeric_limits<Real>::infinity();
    const Real slope = core::safe_exp_conductance(v.value, vt, scale / vt, 0.0, kNoCutoff);
    return slope * (v - v.value) + core::safe_exp_junction(v.value, vt, scale, kNoCutoff);
}

}  // namespace

// ========== The card ==========

const char* DiodeParams::error() const {
    if (!(is > 0.0)) return "IS must be positive";
    if (!(n > 0.0)) return "N must be positive";
    if (!(nr > 0.0)) return "NR must be positive";
    if (!(ntun > 0.0)) return "NTUN must be positive";
    if (!(nbvl > 0.0)) return "NBVL must be positive";
    if (ns <= 0.0) return "NS must be positive";
    if (nbv <= 0.0) return "NBV must be positive";
    if (jsw < 0.0 || isr < 0.0 || jtun < 0.0 || jtunsw < 0.0) {
        return "JSW, ISR, JTUN and JTUNSW must not be negative";
    }
    if (ikf < 0.0 || ikr < 0.0 || ikp < 0.0) return "IKF, IKR and IKP must not be negative";
    if (bv < 0.0) return "BV must not be negative";
    if (!(ibv > 0.0)) return "IBV must be positive";
    if (ibvl < 0.0) return "IBVL must not be negative";
    if (cjo < 0.0 || cjp < 0.0) return "CJO and CJP must not be negative";
    if ((cjo > 0.0 || isr > 0.0) && !(vj > 0.0)) return "VJ must be positive";
    if (cjo > 0.0 && !(m > 0.0)) return "M must be positive";
    if (cjp > 0.0 && !(php > 0.0)) return "PHP must be positive";
    if (cjp > 0.0 && !(mjsw > 0.0)) return "MJSW must be positive";
    // At FC = 1 the line would leave the curve at VJ, where it has no value
    if (!(fc < 1.0)) return "FC must be below 1";
    if (!(fcs < 1.0)) return "FCS must be below 1";
    if (tt < 0.0) return "TT must not be negative";
    if (!(vp >= 0.0 && vp <= 1.0)) return "VP must be between 0 and 1";
    if (kf < 0.0) return "KF must not be negative";
    if (!(tnom > 0.0)) return "TNOM must be above absolute zero";
    if (tlev != 0.0 && tlev != 1.0 && tlev != 2.0) return "TLEV must be 0, 1 or 2";
    if (tlevc != 0.0 && tlevc != 1.0) return "TLEVC must be 0 or 1";
    if (!(area > 0.0)) return "AREA must be positive";
    if (pj < 0.0) return "PJ must not be negative";
    return nullptr;
}

Real DiodeParams::*DiodeParams::named(const std::string& name) {
    using P = DiodeParams;
    static const std::map<std::string, Real P::*> parameters = {
        {"is", &P::is}, {"js", &P::is}, {"n", &P::n}, {"isr", &P::isr}, {"nr", &P::nr},
        {"ikf", &P::ikf}, {"ik", &P::ikf}, {"ikr", &P::ikr}, {"ikp", &P::ikp},
        {"jsw", &P::jsw}, {"isw", &P::jsw}, {"ns", &P::ns},
        {"jtun", &P::jtun}, {"jtunsw", &P::jtunsw}, {"ntun", &P::ntun}, {"xtitun", &P::xtitun}, {"keg", &P::keg},
        {"bv", &P::bv}, {"vb", &P::bv}, {"vrb", &P::bv}, {"var", &P::bv}, {"ibv", &P::ibv}, {"ib", &P::ibv},
        {"nbv", &P::nbv}, {"nz", &P::nbv}, {"ibvl", &P::ibvl}, {"nbvl", &P::nbvl},
        {"rs", &P::rs}, {"rsw", &P::rsw}, {"trs1", &P::trs1}, {"trs", &P::trs1}, {"trs2", &P::trs2},
        {"cjo", &P::cjo}, {"cj0", &P::cjo}, {"cj", &P::cjo}, {"vj", &P::vj}, {"pb", &P::vj},
        {"m", &P::m}, {"mj", &P::m}, {"fc", &P::fc}, {"tm1", &P::tm1}, {"tm2", &P::tm2},
        {"cjp", &P::cjp}, {"cjsw", &P::cjp}, {"php", &P::php}, {"vjsw", &P::php}, {"mjsw", &P::mjsw}, {"fcs", &P::fcs},
        {"tt", &P::tt}, {"ttt1", &P::ttt1}, {"ttt2", &P::ttt2}, {"vp", &P::vp},
        {"tnom", &P::tnom}, {"tref", &P::tnom}, {"eg", &P::eg}, {"gap1", &P::gap1}, {"gap2", &P::gap2},
        {"xti", &P::xti}, {"tlev", &P::tlev}, {"tlevc", &P::tlevc},
        {"cta", &P::cta}, {"ctc", &P::cta}, {"ctp", &P::ctp}, {"tpb", &P::tpb}, {"tvj", &P::tpb}, {"tphp", &P::tphp},
        {"tcv", &P::tcv}, {"tbv1", &P::tbv1}, {"tbv2", &P::tbv2}, {"tikf", &P::tikf},
        {"kf", &P::kf}, {"af", &P::af}, {"area", &P::area}, {"pj", &P::pj},
    };
    const auto found = parameters.find(name);
    return found == parameters.end() ? nullptr : found->second;
}

DiodeParams DiodeParams::sidewall() const {
    DiodeParams p = *this;
    p.is = std::max(jsw, 1e-28);  // the smallest current of SPICE's junctions, where only the charge is there
    p.n = std::isnan(ns) ? n : ns;
    p.ikf = ikp;
    p.jtun = jtunsw;
    p.isr = p.ikr = p.tikf = p.jsw = p.jtunsw = p.ikp = 0.0;
    p.ns = kFromOthers;
    p.bv = 0.0;
    p.rs = rsw;
    p.cjo = cjp;
    p.vj = php;
    p.m = mjsw;
    p.fc = fcs;
    p.tm1 = p.tm2 = p.tt = p.vp = p.cjp = p.rsw = 0.0;
    p.cta = ctp;
    p.tpb = tphp;
    p.area = pj;
    p.pj = 0.0;
    return p;
}

// ========== The junction ==========

Diode::Diode(DeviceId id, const std::string& name, NodeId anode, NodeId cathode, const DiodeParams& card,
             NodeId charge_node)
    : Device(id, name, DeviceType::DIODE), nodes_{anode, cathode}, card_(card),
      area_(card.area), perimeter_(card.pj), temp_(card.tnom) {
    if (const char* error = card_.error()) {
        throw std::runtime_error(std::string("Diode ") + error + ": " + name);
    }
    if (charge_node != NODE_GND) nodes_.push_back(charge_node);
    if (has_recovery() != card_.soft_recovery()) {
        throw std::runtime_error("Diode with VP and TT needs a node for its charge, and no other does: " + name);
    }
    set_temperature(temp_);
}

Diode::Diode(DeviceId id, const std::string& name, NodeId anode, NodeId cathode,
             Real is, Real n, Real cj0, Real vj, Real m, Real xti, Real eg, Real tnom)
    : Diode(id, name, anode, cathode, [&] {
          DiodeParams card;
          card.is = is;
          card.n = n;
          card.cjo = cj0;
          card.vj = vj;
          card.m = m;
          card.xti = xti;
          card.eg = eg;
          card.tnom = tnom;
          return card;
      }()) {}

void Diode::set_temperature(Real temp_kelvin) {
    if (temp_kelvin <= 0.0) {
        throw std::runtime_error("Temperature must be positive: " + name_);
    }
    temp_ = temp_kelvin;
    const auto& p = card_;
    const Real rise = temp_ - p.tnom;
    const Real vt = core::compute_thermal_voltage(temp_);
    const auto quadratic = [&](Real first, Real second) { return 1.0 + rise * (first + rise * second); };

    // Every saturation current follows SPICE's law with its own emission
    // coefficient: with the constant gap EG, or with TLEV = 2 with that of
    // each temperature
    const bool gap_of_card = p.tlev == 2.0;
    const Real eg = get_eg();
    const core::BandGap gap = gap_of_card ? core::BandGap{eg, p.gap1, p.gap2} : core::BandGap{};
    const auto saturation = [&](Real current, Real n, Real xti, Real gap_factor) {
        if (!gap_of_card) return core::scale_saturation_current(current, xti, gap_factor * eg, n, temp_, p.tnom);
        return current * std::pow(temp_ / p.tnom, xti / n) *
               std::exp(gap_factor / n * (gap.at(p.tnom) / core::compute_thermal_voltage(p.tnom) - gap.at(temp_) / vt));
    };
    const auto depletion_layer = [&](Junction& j, Real size, Real cj, Real vj, Real m, Real fc, Real cj_slope,
                                     Real vj_slope) {
        if (p.tlevc == 1.0) {
            j.vj = vj - vj_slope * rise;
            j.cj = size * (cj * (1.0 + cj_slope * rise));
        } else {
            j.vj = core::junction_potential_at(vj, temp_, p.tnom, gap);
            j.cj = size * core::depletion_capacitance_at(cj, vj, j.vj, m, temp_, p.tnom, gap);
        }
        j.m = m;
        j.fc = fc;
        if ((cj > 0.0 || j.isr > 0.0) && !(j.vj > 0.0 && j.cj >= 0.0)) {
            throw DeviceEvaluationError("Diode " + name_ + ": no junction potential or capacitance above 0 at " +
                                        temperature_text(temp_));
        }
    };

    const Real area = area_ * parallel_copies(), perimeter = perimeter_ * parallel_copies();
    const Real ns = std::isnan(p.ns) ? p.n : p.ns;
    bottom_ = {};
    bottom_.is = area * saturation(p.is, p.n, p.xti, 1.0);
    bottom_.n_vt = p.n * vt;
    bottom_.isr = area * saturation(p.isr, p.nr, p.xti, 1.0);
    bottom_.nr_vt = p.nr * vt;
    bottom_.tunnel = area * saturation(p.jtun, p.ntun, p.xtitun, p.keg);
    bottom_.tunnel_vt = p.ntun * vt;
    bottom_.knee = area * p.ikf * std::max(quadratic(p.tikf, 0.0), 0.0);
    bottom_.reverse_knee = area * p.ikr;
    depletion_layer(bottom_, area, p.cjo, p.vj, p.m * quadratic(p.tm1, p.tm2), p.fc, p.cta, p.tpb);

    sidewall_ = {};
    sidewall_.is = perimeter * saturation(p.jsw, ns, p.xti, 1.0);
    sidewall_.n_vt = ns * vt;
    sidewall_.tunnel = perimeter * saturation(p.jtunsw, p.ntun, p.xtitun, p.keg);
    sidewall_.tunnel_vt = p.ntun * vt;
    sidewall_.knee = perimeter * p.ikp;
    depletion_layer(sidewall_, perimeter, p.cjp, p.php, p.mjsw, p.fcs, p.ctp, p.tphp);

    // Breakdown. TCV lowers BV, by volts with TLEV = 0; TBV1 and TBV2 raise it
    bv_ = std::max(p.bv * quadratic(p.tbv1, p.tbv2) - p.tcv * rise * (p.tlev == 0.0 ? 1.0 : p.bv), 0.0);
    ibv_ = area * p.ibv;
    nbv_vt_ = (std::isnan(p.nbv) ? p.n : p.nbv) * vt;
    ibvl_ = area * p.ibvl;
    nbvl_vt_ = p.nbvl * vt;
    tt_ = p.tt * std::max(quadratic(p.ttt1, p.ttt2), 0.0);

    spdlog::debug("{} set temperature to {:.2f}K (Vt={:.6f}V, IS={:.6e}A, VJ={:.4f}V, CJO={:.4e}F)",
                  name_, temp_, vt, bottom_.is, bottom_.vj, bottom_.cj);
}

Real Diode::get_eg() const {
    return !std::isnan(card_.eg) ? card_.eg : card_.tlev == 2.0 ? 1.16 : 1.11;
}

void Diode::set_area(Real area) {
    area_ = area;
    set_temperature(temp_);
}

void Diode::set_perimeter(Real perimeter) {
    perimeter_ = perimeter;
    set_temperature(temp_);
}

void Diode::set_parallel_copies(Real copies) {
    Device::set_parallel_copies(copies);
    set_temperature(temp_);
}

Diode::Value Diode::Junction::current(const Value& v, const Value& breakdown) const {
    Value i = exponential(v, n_vt, is) + breakdown;
    if (isr > 0.0) {
        // Recombination in the depletion layer, whose width follows the
        // voltage; in reverse bias it is the generation current
        const Value depth = 1.0 - v / vj;
        i += exponential(v, nr_vt, isr) * exp(0.5 * m * log(depth * depth + 0.005));
    }
    if (tunnel > 0.0) i -= exponential(-v, tunnel_vt, tunnel);
    // High injection: I / (1 + sqrt(|I| / IK))
    const Real limit = i > 0.0 ? knee : reverse_knee;
    return limit > 0.0 ? i / (1.0 + sqrt(abs(i) / limit)) : i;
}

Diode::Value Diode::Junction::depletion_charge(const Value& v) const {
    // SPICE's depletion capacitance (core::depletion): CJ (1 - V/VJ)^-M
    // below FC VJ, and above it the straight line that leaves the curve
    // there with its slope
    const auto [q, c] = core::depletion(v.value, cj, vj, m, fc);
    return c * (v - v.value) + q;
}

Diode::Value Diode::breakdown_current(const Value& v) const {
    // -IBV exp(-(BV + V)/(NBV Vt)): IBV at V = -BV, rising by e every NBV Vt
    // below it and falling as fast above it, as ngspice-47 gives, and the
    // same with IBVL and NBVL as PSpice has it; extended linearly where the
    // exponential would overflow, and never cut off
    if (bv_ <= 0.0) return 0.0;
    const Value beyond = -(bv_ + v);
    const auto part = [&](Real current, Real vt) { return -(exponential(beyond, vt, current) + current); };
    Value i = part(ibv_, nbv_vt_);
    if (ibvl_ > 0.0) i += part(ibvl_, nbvl_vt_);
    return i;
}

Diode::Value Diode::current(const Value& v) const {
    Value i = bottom_.current(v, breakdown_current(v));
    if (perimeter_ > 0.0) i += sidewall_.current(v, 0.0);
    return i;
}

Diode::Value Diode::depletion_charge(const Value& v) const {
    return bottom_.depletion_charge(v) + sidewall_.depletion_charge(v);
}

Diode::Value Diode::charge(const Value& v) const {
    return has_recovery() ? depletion_charge(v) : depletion_charge(v) + tt_ * current(v);
}

// ========== Stamps ==========

void Diode::stamp_dc_nonlinear(MNASystem& mna,
                               const DenseVector& node_voltages) const {
    // With voltage limiting, the junction is evaluated at V_lim, the voltage
    // of this iterate with its step from the last evaluation limited
    // (core::limit_junction_step), and linearized there:
    // I_eq = I(V_lim) - g(V_lim) * V_lim
    // At convergence V_lim = V, so the solution follows I(V).
    const Real voltage = core::safe_get_node_voltage(node_voltages, anode()) -
                         core::safe_get_node_voltage(node_voltages, cathode());
    Real voltage_limited = voltage;
    if (enable_voltage_limiting_) {
        if (bv_ > 0.0 && voltage < -bv_ + 10.0 * nbv_vt_) {
            // In breakdown the junction is limited as SPICE limits it, on
            // the voltage beyond -BV
            const Real beyond = -(voltage + bv_);
            const Real beyond_last = -(v_last_eval_ + bv_);
            voltage_limited = -(core::limit_junction_step(beyond, beyond_last, nbv_vt_,
                                                          core::compute_vcrit(nbv_vt_, ibv_)) + bv_);
        } else {
            voltage_limited = core::limit_junction_step(voltage, v_last_eval_, bottom_.n_vt,
                                                        core::compute_vcrit(bottom_.n_vt, bottom_.is + sidewall_.is));
        }
    }
    v_last_eval_ = voltage_limited;
    limited_in_last_stamp_ = (voltage_limited != voltage);

    // Linearize the junction, with its GMIN in parallel, at the voltage
    // where it is evaluated
    const Value junction = current(Value::variable(voltage_limited, 0));
    const Value i = junction + junction_gmin_ * Value::variable(voltage_limited, 0);
    const Real g_eq = i.slope[0];
    const Real i_eq = i.value - g_eq * voltage_limited;

    const int a = anode() == NODE_GND ? -1 : static_cast<int>(anode() - 1);
    const int c = cathode() == NODE_GND ? -1 : static_cast<int>(cathode() - 1);
    device_utils::stamp_conductance_ds(mna.G, a, c, g_eq);
    if (a >= 0) mna.b[a] -= i_eq;  // Current flows OUT of anode
    if (c >= 0) mna.b[c] += i_eq;  // Current flows INTO cathode
    if (has_recovery()) stamp_recovery(mna, junction, voltage_limited);
}

void Diode::stamp_recovery(MNASystem& mna, const Value& i, Real v) const {
    // With x = Q / TT the law is x + VP TT dx/dt = I(V), of which the
    // capacitance VP TT is in stamp_transient. So (1 - VP) dQ/dt is
    // (1 - VP) / VP (I(V) - x), and nothing at the operating point
    const NodeId x = nodes_[2];
    const Real gain = (1.0 - card_.vp) / card_.vp, constant = i.value - i.slope[0] * v;
    for (const auto& [node, factor] : {std::pair{anode(), gain}, std::pair{cathode(), -gain}, std::pair{x, -1.0}}) {
        if (node == NODE_GND) continue;
        if (anode() != NODE_GND) mna.G.add_entry(node - 1, anode() - 1, factor * i.slope[0]);
        if (cathode() != NODE_GND) mna.G.add_entry(node - 1, cathode() - 1, -factor * i.slope[0]);
        mna.G.add_entry(node - 1, x - 1, -factor);
        mna.b[node - 1] -= factor * constant;
    }
}

void Diode::stamp_transient(MNASystem& mna,
                            const DenseVector& node_voltages,
                            Real timestep,
                            IntegrationMethod method,
                            const BDFCoefficients* bdf_coef,
                               const TR_BDF2_Coefficients* tr_bdf2_coef) const {
    // I = I_DC(V) + dQ(V)/dt with the charge of the depletion layer and of
    // the transit time (stored_charge)
    stamp_dc_nonlinear(mna, node_voltages);
    if (!has_capacitance()) {
        return;
    }

    const int anode_idx = (anode() == NODE_GND) ? -1 : static_cast<int>(anode() - 1);
    const int cathode_idx = (cathode() == NODE_GND) ? -1 : static_cast<int>(cathode() - 1);
    // The current dQ/dt of the stored charge, linearised where stamp_dc_nonlinear
    // has just evaluated the junction
    const Real v = v_last_eval_;
    const Value q = charge(Value::variable(v, 0));
    charge_history_.stamp_charge(mna, anode_idx, cathode_idx, v, {q.value, q.slope[0]},
                                 method, timestep, bdf_coef, tr_bdf2_coef);
    if (has_recovery()) {
        const Real x = core::safe_get_node_voltage(node_voltages, nodes_[2]), c = card_.vp * tt_;
        recovery_history_.stamp_charge(mna, static_cast<int>(nodes_[2] - 1), -1, x, {c * x, c}, method, timestep,
                                       bdf_coef, tr_bdf2_coef);
    }
}

void Diode::stamp_ac(ComplexMNASystem& sys, Real omega,
                     const DenseVector& dc_solution) const {
    // Small-signal admittance gd + jωCj at the DC operating point
    const Real voltage = core::safe_get_node_voltage(dc_solution, anode()) -
                         core::safe_get_node_voltage(dc_solution, cathode());
    const Complex admittance(get_conductance(voltage), omega * get_capacitance(voltage));
    const int a = anode() == NODE_GND ? -1 : static_cast<int>(anode() - 1);
    const int c = cathode() == NODE_GND ? -1 : static_cast<int>(cathode() - 1);
    if (a >= 0) {
        sys.Y.add_entry(a, a, admittance);
        if (c >= 0) sys.Y.add_entry(a, c, -admittance);
    }
    if (c >= 0) {
        sys.Y.add_entry(c, c, admittance);
        if (a >= 0) sys.Y.add_entry(c, a, -admittance);
    }
    if (!has_recovery()) return;
    // stamp_recovery, with the capacitance of the node
    const int x = static_cast<int>(nodes_[2] - 1);
    const Real gain = (1.0 - card_.vp) / card_.vp, slope = get_small_signal_conductance(voltage);
    for (const auto& [row, factor] : {std::pair{a, gain}, std::pair{c, -gain}, std::pair{x, -1.0}}) {
        if (row < 0) continue;
        if (a >= 0) sys.Y.add_entry(row, a, Complex(factor * slope));
        if (c >= 0) sys.Y.add_entry(row, c, Complex(-factor * slope));
        sys.Y.add_entry(row, x, Complex(-factor));
    }
    sys.Y.add_entry(x, x, Complex(0.0, omega * card_.vp * tt_));
}

OperatingValues Diode::operating_values(const DenseVector& x) const {
    const auto voltage = [&](NodeId node) { return node == NODE_GND ? 0.0 : x[node - 1]; };
    const Value v = Value::variable(voltage(anode()) - voltage(cathode()), 0);
    const Value i = current(v), q = charge(v);
    return {{"id", i.value}, {"vd", v.value}, {"gd", i.slope[0]}, {"cd", q.slope[0]}};
}

std::vector<NoiseSource> Diode::get_noise_sources(const DenseVector& dc_solution,
                                                    Real frequency) const {
    // SPICE's diode: shot noise 2 q |Id| and flicker noise KF |Id|^AF / f
    // [A^2/Hz], current sources across the junction, at every current,
    // reverse ones too. Id is the current the stamps take: the junction's,
    // with its breakdown, and that of the GMIN in parallel with it.
    constexpr Real q_electron = 1.602176634e-19;  // Elementary charge [C]
    const Real voltage = core::safe_get_node_voltage(dc_solution, anode()) -
                         core::safe_get_node_voltage(dc_solution, cathode());
    const Real current = std::abs(get_current(voltage) + junction_gmin_ * voltage);

    std::vector<NoiseSource> sources;
    sources.push_back(
        {name_ + "_shot", anode(), cathode(), 2.0 * q_electron * current, true});
    if (card_.kf > 0.0 && frequency > 0.0) {
        // Each of M devices carries current / M, and their noise powers add
        const Real copies = parallel_copies();
        sources.push_back({name_ + "_flicker", anode(), cathode(),
                           copies * core::flicker_noise_simple_sq(current / copies, card_.kf, card_.af, 1.0, frequency),
                           true});
    }
    return sources;
}

void Diode::save_state() {
    saved_charge_history_ = charge_history_;
    saved_recovery_history_ = recovery_history_;
}

void Diode::restore_state() {
    charge_history_ = saved_charge_history_;
    charge_history_.discard_trial();
    recovery_history_ = saved_recovery_history_;
    recovery_history_.discard_trial();
}

void Diode::reset_state() {
    for (auto* history : {&charge_history_, &saved_charge_history_, &recovery_history_, &saved_recovery_history_}) {
        history->reset();
    }
    v_last_eval_ = 0.0;
    limited_in_last_stamp_ = false;
}

void Diode::accept_solution(const DenseVector& node_voltages) {
    const Real v = core::accepted_node_voltage(node_voltages, anode()) -
                   core::accepted_node_voltage(node_voltages, cathode());
    charge_history_.accept(stored_charge(v));
    if (has_recovery()) {
        recovery_history_.accept(card_.vp * tt_ * core::accepted_node_voltage(node_voltages, nodes_[2]));
    }
}

void Diode::append_charges(const DenseVector& node_voltages, std::vector<Real>& charges) const {
    if (!has_capacitance()) return;
    charges.push_back(stored_charge(core::accepted_node_voltage(node_voltages, anode()) -
                                    core::accepted_node_voltage(node_voltages, cathode())));
    if (has_recovery()) charges.push_back(tt_ * core::accepted_node_voltage(node_voltages, nodes_[2]));
}

// ========== Sensitivity Analysis: Parameter Access ==========

namespace {

/// A parameter of the junction itself. The series resistances are elements of
/// their own, and the size is that of the element's line.
Real DiodeParams::*junction_parameter(std::string name) {
    std::ranges::transform(name, name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    const auto parameter = DiodeParams::named(name);
    for (const auto other : {&DiodeParams::rs, &DiodeParams::rsw, &DiodeParams::trs1, &DiodeParams::trs2,
                             &DiodeParams::area, &DiodeParams::pj, &DiodeParams::tnom}) {
        if (parameter == other) return nullptr;
    }
    return parameter;
}

}  // namespace

std::optional<Real> Diode::get_parameter(const std::string& param_name) const {
    const auto parameter = junction_parameter(param_name);
    if (!parameter) return std::nullopt;
    const Real value = card_.*parameter;
    // One that the card leaves to another has the value of that one
    return !std::isnan(value) ? value : parameter == &DiodeParams::eg ? get_eg() : card_.n;
}

bool Diode::set_parameter(const std::string& param_name, Real value) {
    const auto parameter = junction_parameter(param_name);
    if (!parameter) return false;
    DiodeParams changed = card_;
    changed.*parameter = value;
    const char* error = changed.error();
    if (!error && !std::isfinite(value)) error = "a parameter must be a finite number";
    if (!error && changed.soft_recovery() != has_recovery()) error = "VP and TT cannot become 0 or leave 0 in a circuit that is built";
    if (error) {
        spdlog::warn("Diode {}: {} (got {}), not updated", name_, error, value);
        return false;
    }
    std::swap(card_, changed);
    try {
        set_temperature(temp_);
    } catch (const DeviceEvaluationError& reason) {
        spdlog::warn("{} ({} = {}), not updated", reason.what(), param_name, value);
        card_ = changed;
        set_temperature(temp_);
        return false;
    }
    return true;
}

std::vector<std::string> Diode::get_perturbable_parameters() const {
    return {"IS", "N", "CJ0"};  // Main parameters for sensitivity analysis
}

} // namespace kirimaspice::devices
