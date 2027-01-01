// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "kirimaspice/devices/bjt.hpp"

#include "kirimaspice/core/constants.hpp"
#include "kirimaspice/core/device_utils.hpp"
#include "kirimaspice/core/dual.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <numbers>
#include <stdexcept>
#include "kirimaspice/devices/device_evaluation_error.hpp"

namespace kirimaspice::devices {

namespace {

constexpr Real kMaxExpArg = 80;  // exp() beyond this is continued linearly

// isat (exp(v / n_vt) - 1), continued with its slope beyond kMaxExpArg
struct Junction {
    Real i = 0.0, g = 0.0;
};
Junction junction(Real v, Real n_vt, Real isat) {
    if (isat <= 0.0) {
        return {};
    }
    const Real arg = v / n_vt;
    if (arg > kMaxExpArg) {
        const Real e = std::exp(kMaxExpArg);
        return {isat * (e * (1.0 + arg - kMaxExpArg) - 1.0), isat * e / n_vt};
    }
    return {isat * std::expm1(arg), isat * std::exp(arg) / n_vt};
}

// Current y * (Vcp - Vcn) injected from p to n, for either real or AC MNA.
template<class Matrix, class Admittance>
void stamp_admittance(Matrix& matrix, NodeId p, NodeId n, NodeId cp, NodeId cn, Admittance y) {
    if (p != NODE_GND && cp != NODE_GND) matrix.add_entry(p - 1, cp - 1, y);
    if (p != NODE_GND && cn != NODE_GND) matrix.add_entry(p - 1, cn - 1, -y);
    if (n != NODE_GND && cp != NODE_GND) matrix.add_entry(n - 1, cp - 1, -y);
    if (n != NODE_GND && cn != NODE_GND) matrix.add_entry(n - 1, cn - 1, y);
}

// SPICE's base resistance from the normalized base charge and the base
// current; with T = core::Dual, its slopes too
template <class T>
T modulated_base_resistance(const BJTParams& p, const T& qb, const T& ib) {
    using std::max, std::sqrt, std::tan;
    if (p.irb <= 0.0) {
        return p.rbm + (p.rb - p.rbm) / qb;
    }
    // Crowding follows forward base current. At reverse bias ngspice-47
    // gives the zero-current resistance even when |Ib| is comparable to IRB.
    const T ratio = max(ib, T(0.0)) / p.irb;
    // Rationalize sqrt(1 + a) - 1: it loses all digits as Ib approaches 0.
    const T divisor = 1.0 + sqrt(1.0 + 144.0 / (M_PI * M_PI) * ratio);
    const T z = 6.0 * sqrt(ratio) / divisor;
    if (z < T(1e-4)) {
        // 3 (tan z - z) / (z tan^2 z) = 1 - 4 z^2 / 15 + O(z^4), where z^2
        // has a slope at Ib = 0 and z has none.
        return p.rbm + (p.rb - p.rbm) * (1.0 - 4.0 / 15.0 * 36.0 * ratio / (divisor * divisor));
    }
    const T tz = tan(z);
    return p.rbm + 3.0 * (p.rb - p.rbm) * (tz - z) / (z * tz * tz);
}

int index_of(NodeId n) { return (n == NODE_GND) ? -1 : static_cast<int>(n - 1); }

}  // namespace

template <BJTPolarity Pol>
BJT<Pol>::BJT(DeviceId id, const std::string& name, NodeId collector, NodeId base, NodeId emitter,
              Real is, Real beta_f, Real nf, Real isc, Real beta_r, Real nr, Real vaf, Real var,
              Real ikf, Real ikr, Real rb, Real rbm, Real irb, Real ise, Real ne, Real isc_leak,
              Real nc, Real cje, Real vje, Real mje, Real cjc, Real vjc, Real mjc, Real tf, Real tr,
              Real kf, Real af, Real ff, Real xti, Real xtb, Real eg, Real tnom, Real fc)
    : BJT(id, name, collector, base, emitter, [&] {
          BJTParams p;
          p.is = is, p.beta_f = beta_f, p.nf = nf, p.beta_r = beta_r, p.nr = nr;
          if (isc > 0.0) p.ibc = isc;
          p.vaf = vaf, p.var = var, p.ikf = ikf, p.ikr = ikr;
          p.rb = rb, p.irb = irb;
          if (rbm > 0.0) p.rbm = rbm;
          p.ise = ise, p.ne = ne, p.isc = isc_leak, p.nc = nc;
          p.cje = cje, p.vje = vje, p.mje = mje, p.cjc = cjc, p.vjc = vjc, p.mjc = mjc, p.fc = fc;
          p.tf = tf, p.tr = tr, p.kf = kf, p.af = af, p.ff = ff;
          p.xti = xti, p.xtb = xtb, p.eg = eg, p.tnom = tnom;
          return p;
      }()) {}

// The substrate junction of a vertical transistor lies between the
// substrate and the collector, that of a lateral one between the base and
// the substrate. SUBS chooses (1 vertical, -1 lateral); without it an NPN is
// vertical and a PNP lateral. A substrate that is not given is ground, and
// its junction carries GMIN there as well (ngspice-47, run 2026-12-22).
template <BJTPolarity Pol>
void BJT<Pol>::connect_substrate(NodeId substrate) {
    const bool vertical = card_.subs == 0.0 ? Pol == BJTPolarity::NPN : card_.subs == 1.0;
    substrate_nodes_ = vertical ? std::pair{substrate, nodes_[0]} : std::pair{nodes_[1], substrate};
}

template <BJTPolarity Pol>
BJT<Pol>::BJT(DeviceId id, const std::string& name, NodeId collector, NodeId intrinsic_base,
              NodeId emitter, const BJTParams& card, std::optional<NodeId> base_contact,
              std::optional<NodeId> substrate)
    : Device(id, name, Pol == BJTPolarity::NPN ? DeviceType::BJT_NPN : DeviceType::BJT_PNP), nodes_{collector, intrinsic_base, emitter}, card_(card), temp_(card.tnom) {
    if (const char* error = card_.error()) throw std::runtime_error("BJT " + name + ": " + error);
    card_.fc = std::min(card_.fc, kBjtMaxFc);
    set_parallel_copies(card_.copies);
    set_temperature(temp_);
    connect_substrate(substrate.value_or(NODE_GND));
    if (card_.tf > 0.0) phase_delay_ = card_.tf * ((std::numbers::pi_v<Real> / 180.0) * card_.ptf);
    if (!std::isfinite(phase_delay_)) throw std::invalid_argument("BJT " + name + ": excess phase delay is out of range");
    if (base_contact && p_.rb > 0.0 && *base_contact != intrinsic_base) {
        base_contact_ = base_contact;
        nodes_.push_back(*base_contact);
        if (card_.xcjc >= 0.0 && card_.xcjc <= 1.0) xcjc_ = card_.xcjc;
    }
    if (substrate) nodes_.push_back(*substrate);
}

template <BJTPolarity Pol>
void BJT<Pol>::set_temperature(Real temp_kelvin) {
    if (temp_kelvin <= 0.0) {
        throw std::runtime_error("Temperature must be positive: " + name_);
    }
    try {
        p_ = card_.at(temp_kelvin, Pol == BJTPolarity::PNP);
    } catch (const DeviceEvaluationError& e) {
        throw DeviceEvaluationError("BJT " + name_ + ": " + e.what());
    }
    temp_ = temp_kelvin;
    vt_ = core::compute_thermal_voltage(temp_kelvin);
}

// SPICE's Gummel-Poon model:
//   If = IBE (exp(vbe/(NF vt)) - 1),            Ir = IBC (exp(vbc/(NR vt)) - 1)
//   ILE = ISE (exp(vbe/(NE vt)) - 1),           ILC = ISC (exp(vbc/(NC vt)) - 1)
//   q1 = 1 / (1 - vbc/VAF - vbe/VAR),  q2 = If/IKF + Ir/IKR
//   qb = q1 (1 + (1 + 4 q2)^NKF) / 2
//   Ic = (If - Ir) / qb - Ir/BR - ILC - GMIN vbc
//   Ib = If/BF + ILE + Ir/BR + ILC + GMIN (vbe + vbc)
// with IBE = IBC = IS unless the card has both, NKF = 1/2,
// and one GMIN in parallel with each junction, outside the transport
// current, the base charge qb and the division by BF and BR, as ngspice-47
// has it (run 2026-12-22, changing vbe and vbc one at a time)
template <BJTPolarity Pol>
typename BJT<Pol>::Evaluation BJT<Pol>::evaluate(Real vbe, Real vbc) const {
    const Junction forward = junction(vbe, p_.nf * vt_, p_.ibe);
    const Junction reverse = junction(vbc, p_.nr * vt_, p_.ibc);
    const Junction leak_be = junction(vbe, p_.ne * vt_, p_.ise);
    const Junction leak_bc = junction(vbc, p_.nc * vt_, p_.isc);
    const Real i_f = forward.i, g_f = forward.g;
    const Real i_r = reverse.i, g_r = reverse.g;

    Real inv_q1 = 1.0;
    if (p_.vaf > 0.0) inv_q1 -= vbc / p_.vaf;
    if (p_.var > 0.0) inv_q1 -= vbe / p_.var;
    const bool q1_limited = inv_q1 <= 1e-4;
    inv_q1 = std::max(inv_q1, 1e-4);  // the base of a punched-through device
    const Real q1 = 1.0 / inv_q1;
    const Real dq1_be = (!q1_limited && p_.var > 0.0) ? q1 * q1 / p_.var : 0.0;
    const Real dq1_bc = (!q1_limited && p_.vaf > 0.0) ? q1 * q1 / p_.vaf : 0.0;
    Real q2 = 0.0;
    if (p_.ikf > 0.0) q2 += i_f / p_.ikf;
    if (p_.ikr > 0.0) q2 += i_r / p_.ikr;
    const Real charge = std::max(0.0, 1.0 + 4.0 * q2);
    const Real root = p_.nkf == 0.5 ? std::sqrt(charge) : std::pow(charge, p_.nkf);
    // d root / d q2, over 2
    const Real slope = root <= 0.0 ? 0.0 : p_.nkf == 0.5 ? 1.0 / root : 2.0 * p_.nkf * root / charge;
    const Real qb = q1 * (1.0 + root) / 2.0;
    const Real dqb_be = dq1_be * (1.0 + root) / 2.0 +
                        (p_.ikf > 0.0 ? q1 * g_f * slope / p_.ikf : 0.0);
    const Real dqb_bc = dq1_bc * (1.0 + root) / 2.0 +
                        (p_.ikr > 0.0 ? q1 * g_r * slope / p_.ikr : 0.0);
    const Real transport = (i_f - i_r) / qb;

    Evaluation e;
    auto& c = e.currents;
    c.qb = qb;
    e.dqb_dvbe = dqb_be;
    e.dqb_dvbc = dqb_bc;
    if (phase_delay_ > 0.0) {
        e.forward_transport = i_f / qb;
        e.dforward_dvbe = (g_f - e.forward_transport * dqb_be) / qb;
        e.dforward_dvbc = -e.forward_transport * dqb_bc / qb;
    }
    c.ic = transport - i_r / p_.beta_r - leak_bc.i - junction_gmin_ * vbc;
    c.ib = i_f / p_.beta_f + leak_be.i + i_r / p_.beta_r + leak_bc.i + junction_gmin_ * (vbe + vbc);
    auto& d = e.derivatives;
    d.dic_dvbe = (g_f - transport * dqb_be) / qb;
    d.dic_dvbc = (-g_r - transport * dqb_bc) / qb - g_r / p_.beta_r - leak_bc.g - junction_gmin_;
    d.dib_dvbe = g_f / p_.beta_f + leak_be.g + junction_gmin_;
    d.dib_dvbc = g_r / p_.beta_r + leak_bc.g + junction_gmin_;
    return e;
}

template <BJTPolarity Pol>
typename BJT<Pol>::Currents BJT<Pol>::currents(Real vbe, Real vbc) const {
    return evaluate(vbe, vbc).currents;
}

template <BJTPolarity Pol>
typename BJT<Pol>::Derivatives BJT<Pol>::derivatives(Real vbe, Real vbc) const {
    return evaluate(vbe, vbc).derivatives;
}

template <BJTPolarity Pol>
Real BJT<Pol>::get_base_resistance(Real vbe, Real vbc) const {
    return base_resistance(currents(vbe, vbc));
}

template <BJTPolarity Pol>
Real BJT<Pol>::base_resistance(const Currents& c) const {
    if (p_.rb <= 0.0) {
        return 0.0;
    }
    if (p_.rb == p_.rbm) return p_.rb;
    return modulated_base_resistance(p_, c.qb, c.ib);
}

template <BJTPolarity Pol>
Real BJT<Pol>::base_contact_conductance(const Currents& c) const {
    // The resistance at the intrinsic junction bias
    return 1.0 / base_resistance(c);
}

// The slopes by vbe and vbc of the current v / r that flows from the contact
// to the base of the NPN-like device, r being base_resistance: -v / r^2 dr
template <BJTPolarity Pol>
std::array<Real, 2> BJT<Pol>::base_contact_slopes(const Evaluation& point, Real v) const {
    core::Dual<2> qb(point.currents.qb), ib(point.currents.ib);
    qb.slope = {point.dqb_dvbe, point.dqb_dvbc};
    ib.slope = {point.derivatives.dib_dvbe, point.derivatives.dib_dvbc};
    return (v / modulated_base_resistance(p_, qb, ib)).slope;
}

template <BJTPolarity Pol>
typename BJT<Pol>::JunctionStorage BJT<Pol>::junction_storage(Real vbe, Real vbc,
                                                              const Evaluation& bias) const {
    const auto be = core::depletion(vbe, p_.cje, p_.vje, p_.mje, p_.fc);
    const auto bc = core::depletion(vbc, xcjc_ * p_.cjc, p_.vjc, p_.mjc, p_.fc);
    const auto forward = junction(vbe, p_.nf * vt_, p_.ibe);
    const auto reverse = junction(vbc, p_.nr * vt_, p_.ibc);
    const Real qb = bias.currents.qb;
    Real diffusion = p_.tf * forward.i / qb;
    Real forward_slope = p_.tf * forward.g;
    Real voltage_slope = 0.0;
    const bool modulated = p_.xtf != 0.0 && p_.tf != 0.0 && vbe > 0.0;
    if (modulated) {
        // Additional forward charge is (TF If/qb) w, where
        // w = XTF exp(Vbc/(1.44 VTF)) a², a = If/(If + ITF).
        // An omitted or zero VTF or ITF makes its factor one.
        const Real sum = forward.i + p_.itf;
        if (p_.itf != 0.0 && sum == 0.0)
            throw DeviceEvaluationError("BJT " + name_ + ": forward current + ITF is zero");
        const Real a = p_.itf == 0.0 ? 1.0 : forward.i / sum;
        const Real voltage_factor = p_.vtf == 0.0 ? 1.0 : std::exp((vbc / 1.44) / p_.vtf);
        const Real w = p_.xtf * a * a * voltage_factor;
        const Real extra = diffusion * w;
        diffusion += extra;
        // d(If a²)/dIf = a² (3 - 2a).
        forward_slope += forward_slope * w * (3.0 - 2.0 * a);
        if (p_.vtf != 0.0) voltage_slope = (extra / 1.44) / p_.vtf;
    }
    const Real cbe = be.c + (forward_slope - diffusion * bias.dqb_dvbe) / qb;
    const Real cross = voltage_slope - diffusion * bias.dqb_dvbc / qb;
    if (modulated && (!std::isfinite(diffusion) || !std::isfinite(cbe) || !std::isfinite(cross)))
        throw DeviceEvaluationError("BJT " + name_ + ": forward transit charge or derivative is out of range");
    return {{be.q + diffusion, bc.q + p_.tr * reverse.i},
            {modulated ? cbe : std::max(0.0, cbe), std::max(0.0, bc.c + p_.tr * reverse.g)}, cross};
}

template <BJTPolarity Pol>
typename BJT<Pol>::Charges BJT<Pol>::junction_charges(Real vbe, Real vbc) const {
    return junction_storage(vbe, vbc, evaluate(vbe, vbc)).q;
}

template <BJTPolarity Pol>
typename BJT<Pol>::Capacitances BJT<Pol>::capacitances(Real vbe, Real vbc) const {
    return junction_storage(vbe, vbc, evaluate(vbe, vbc)).caps;
}

template <BJTPolarity Pol>
std::array<Real, 2> BJT<Pol>::junction_voltages(const DenseVector& v, bool ground_at_zero) const {
    auto voltage = [&](NodeId n) -> Real {
        if (n == NODE_GND) return 0.0;
        const std::size_t k = ground_at_zero ? n : n - 1;
        return k < v.size() ? v[k] : 0.0;
    };
    const Real vc = voltage(nodes_[0]), vb = voltage(nodes_[1]), ve = voltage(nodes_[2]);
    return {polarity * (vb - ve), polarity * (vb - vc)};
}

template <BJTPolarity Pol>
Real BJT<Pol>::branch_voltage(const DenseVector& v, bool ground_at_zero, NodeId p, NodeId n) {
    if (ground_at_zero)
        return polarity * (core::accepted_node_voltage(v, p) - core::accepted_node_voltage(v, n));
    return polarity * (core::safe_get_node_voltage(v, p) - core::safe_get_node_voltage(v, n));
}

template <BJTPolarity Pol>
void BJT<Pol>::stamp_dc_nonlinear(MNASystem& mna, const DenseVector& node_voltages) const {
    stamp_nonlinear(mna, node_voltages, false);
}

template <BJTPolarity Pol>
void BJT<Pol>::stamp_nonlinear(MNASystem& mna, const DenseVector& node_voltages, bool transient) const {
    auto [vbe, vbc] = junction_voltages(node_voltages, false);

    // Limit the step of each junction voltage from its last evaluation
    // (SPICE's pnjlim); at convergence the limited voltages are the voltages
    Real vbe_lim = vbe, vbc_lim = vbc;
    if (enable_voltage_limiting_) {
        vbe_lim = core::limit_junction_step(vbe, iteration_.vbe, p_.nf * vt_, core::compute_vcrit(p_.nf * vt_, p_.ibe));
        vbc_lim = core::limit_junction_step(vbc, iteration_.vbc, p_.nr * vt_, core::compute_vcrit(p_.nr * vt_, p_.ibc));
    }
    iteration_.vbe = vbe_lim;
    iteration_.vbc = vbc_lim;
    iteration_.limited = (vbe_lim != vbe) || (vbc_lim != vbc);

    Evaluation e = evaluate(vbe_lim, vbc_lim);
    if (transient && phase_delay_ > 0.0 && history_.valid) {
        const auto phase = advance_phase(e.forward_transport);
        e.currents.ic += phase.next.current - e.forward_transport;
        e.derivatives.dic_dvbe -= phase.history_weight * e.dforward_dvbe;
        e.derivatives.dic_dvbc -= phase.history_weight * e.dforward_dvbc;
    }
    const auto& c = e.currents;
    const auto& d = e.derivatives;

    // The terminal currents into collector and base are polarity times the
    // NPN-like device's, and their derivatives by the node voltages are the
    // same for both polarities (polarity^2 = 1): with vbe = p (Vb - Ve) and
    // vbc = p (Vb - Vc), dIc/dVb = dic_dvbe + dic_dvbc, dIc/dVe = -dic_dvbe,
    // dIc/dVc = -dic_dvbc. The Norton currents are polarity times
    // i - di/dvbe vbe - di/dvbc vbc.
    const Real ic_eq = polarity * (c.ic - d.dic_dvbe * vbe_lim - d.dic_dvbc * vbc_lim);
    const Real ib_eq = polarity * (c.ib - d.dib_dvbe * vbe_lim - d.dib_dvbc * vbc_lim);

    const int nc = index_of(nodes_[0]), nb = index_of(nodes_[1]), ne = index_of(nodes_[2]);
    stamp_jacobian(mna.G, e);
    stamp_substrate(mna, node_voltages);
    if (nc >= 0) mna.b[nc] -= ic_eq;
    if (nb >= 0) mna.b[nb] -= ib_eq;
    if (ne >= 0) mna.b[ne] += ic_eq + ib_eq;
}

// ngspice-47 includes substrate conduction in DC and transient. AC and
// pole-zero analysis use only the substrate capacitance at the resulting bias.
template <BJTPolarity Pol>
void BJT<Pol>::stamp_substrate(MNASystem& mna, const DenseVector& voltages) const {
    const auto [p, n] = substrate_nodes_;
    if (p == n) return;
    const Real requested = branch_voltage(voltages, false, p, n);
    Real v = requested;
    Junction diode;
    if (p_.iss > 0.0) {
        const Real nvt = p_.ns * vt_;
        if (enable_voltage_limiting_) {
            v = core::limit_junction_step(requested, iteration_.vsub, nvt, core::compute_vcrit(nvt, p_.iss));
            iteration_.limited |= v != requested;
        }
        if (v >= -3.0 * nvt) {
            const Real x = v / nvt;
            diode = {p_.iss * std::expm1(x), p_.iss * std::exp(x) / nvt};
        } else {
            // Match the value and slope at -3 nVt and approach -ISS at reverse bias.
            const Real ratio = (-3.0 / std::numbers::e_v<Real>) * (nvt / v);
            const Real tail = p_.iss * ratio * ratio * ratio;
            diode = {tail - p_.iss, -3.0 * tail / v};
        }
    }
    iteration_.vsub = v;
    const Real offset = polarity * (diode.i - diode.g * v);
    if (!std::isfinite(offset) || !std::isfinite(diode.g))
        throw DeviceEvaluationError("BJT " + name_ + ": substrate diode current or derivative is out of range");
    stamp_admittance(mna.G, p, n, p, n, junction_gmin_ + diode.g);
    if (p != NODE_GND) mna.b[p - 1] -= offset;
    if (n != NODE_GND) mna.b[n - 1] += offset;
}

template <BJTPolarity Pol>
void BJT<Pol>::stamp_gmin(MNASystem& mna, const DenseVector& node_voltages) const {
    (void)mna;
    (void)node_voltages;
    // GMIN is part of the junction currents (currents())
}

template <BJTPolarity Pol>
void BJT<Pol>::stamp_transient(MNASystem& mna, const DenseVector& node_voltages, Real timestep,
                               IntegrationMethod method, const BDFCoefficients* bdf_coef,
                               const TR_BDF2_Coefficients* tr_bdf2_coef) const {
    if (!is_dynamic()) {
        stamp_dc_nonlinear(mna, node_voltages);
        return;
    }
    cap_dt_ = timestep;
    cap_method_ = method;
    cap_bdf_ = bdf_coef ? std::optional<BDFCoefficients>(*bdf_coef) : std::nullopt;
    cap_tr_bdf2_ = tr_bdf2_coef ? std::optional<TR_BDF2_Coefficients>(*tr_bdf2_coef) : std::nullopt;
    cap_stamped_ = true;
    stamp_nonlinear(mna, node_voltages, true);

    // i = a Q(v) + history. Newton's slope is a dQ/dv and its
    // equivalent current is i minus the slope times the evaluation voltage.
    // The two intrinsic voltages use the same Newton limiting as the DC current.
    const Real vbe = iteration_.vbe, vbc = iteration_.vbc;
    const auto charge = junction_storage(vbe, vbc, evaluate(vbe, vbc));
    const auto& h = history_;
    auto stamp = [&](NodeId p, NodeId n, const auto& samples, Real old_current, Real q,
                     Real c, Real v, Real cross = 0.0) {
        const auto step = samples.companion(method, 1.0, timestep, old_current, bdf_coef, tr_bdf2_coef);
        const Real offset = step.i_eq + step.g * (q - c * v - cross * vbc);
        device_utils::stamp_capacitor_companion(mna, index_of(p), index_of(n),
                                                step.g * c, polarity * offset, 1.0);
        if (cross != 0.0)
            stamp_admittance(mna.G, p, n, base(), collector(), step.g * cross);
    };
    stamp(base(), emitter(), h.qbe, h.ibe, charge.q.qbe, charge.caps.cbe, vbe, charge.dqbe_dvbc);
    stamp(base(), collector(), h.qbc, h.ibc, charge.q.qbc, charge.caps.cbc, vbc);
    if (has_external_capacitance()) {
        const Real vbx = external_junction_voltage(node_voltages, false);
        const auto bx = external_depletion(vbx);
        stamp(*base_contact_, collector(), h.qbx, h.ibx, bx.q, bx.c, vbx);
    }
    if (p_.cjs > 0.0) {
        const auto [p, n] = substrate_nodes_;
        const Real vsub = iteration_.vsub;
        const auto sub = substrate_depletion(vsub);
        stamp(p, n, h.qsub, h.isub, sub.q, sub.c, vsub);
    }
}

// The SPICE transient excess-phase approximation filters forward transport:
// tau² y''/3 + tau y' + y = If/qb. Backward Euler on y and tau*y'
// uses the actual interval between samples, including a TR-BDF2 substep.
template <BJTPolarity Pol>
typename BJT<Pol>::PhaseStep BJT<Pol>::advance_phase(Real forward_transport) const {
    const Real dt = cap_tr_bdf2_ && cap_method_ == IntegrationMethod::TR_BDF2 && cap_tr_bdf2_->stage_dt > 0.0
                    ? cap_tr_bdf2_->stage_dt : cap_dt_;
    const Real scale = std::max(phase_delay_, dt);
    const Real t = phase_delay_ / scale, h = dt / scale;
    const Real den = t * t + 3.0 * h * (t + h);
    const Real old_weight = t * (t + 3.0 * h) / den;
    const Real new_weight = 3.0 * h * h / den;
    const Real mixed = t * h / den;
    const auto& old = history_.phase;
    return {{old_weight * old.current + new_weight * forward_transport + mixed * old.scaled_rate,
             t * t / den * old.scaled_rate + 3.0 * mixed * (forward_transport - old.current)}, old_weight};
}

template <BJTPolarity Pol>
void BJT<Pol>::stamp_ac(ComplexMNASystem& sys, Real omega, const DenseVector& dc_solution) const {
    auto stamp = [&](NodeId p, NodeId n, NodeId cp, NodeId cn, Real capacitance) {
        stamp_admittance(sys.Y, p, n, cp, cn, Complex(0, omega * capacitance));
    };
    stamp_small_signal(sys.Y, dc_solution, [&](NodeId p, NodeId n, Real c) { stamp(p, n, p, n, c); }, stamp);
    if (phase_delay_ > 0.0) {
        // ngspice-47 rotates gm+go, the collector-current slope by Vbe
        // at fixed Vbc. The phase current flows from collector to emitter.
        const auto [vbe, vbc] = junction_voltages(dc_solution, false);
        const Real angle = omega * phase_delay_;
        const Real half_sine = std::sin(0.5 * angle);
        const Complex rotation_minus_one(-2.0 * half_sine * half_sine, -std::sin(angle));
        stamp_admittance(sys.Y, collector(), emitter(), base(), emitter(),
                         derivatives(vbe, vbc).dic_dvbe * rotation_minus_one);
    }
}

template <BJTPolarity Pol>
void BJT<Pol>::accept_solution(const DenseVector& node_voltages) {
    // node_voltages holds ground at element 0
    const auto [vbe, vbc] = junction_voltages(node_voltages, true);
    const auto point = evaluate(vbe, vbc);
    const Charges q = junction_storage(vbe, vbc, point).q;
    auto& h = history_;
    if (phase_delay_ > 0.0) {
        h.phase = cap_stamped_ && h.valid ? advance_phase(point.forward_transport).next
                                          : PhaseState{point.forward_transport, 0.0};
    }
    const auto* tr = cap_tr_bdf2_ ? &*cap_tr_bdf2_ : nullptr;
    auto accept = [&](auto& samples, Real& current, Real value) {
        if (cap_stamped_ && h.valid) {
            samples.accept_step(value, 1.0, current, cap_method_, cap_dt_,
                                cap_bdf_ ? &*cap_bdf_ : nullptr, tr);
        } else {
            current = 0.0;
            samples.initialize(value);
        }
    };
    accept(h.qbe, h.ibe, q.qbe);
    accept(h.qbc, h.ibc, q.qbc);
    if (has_external_capacitance()) {
        accept(h.qbx, h.ibx, external_depletion(external_junction_voltage(node_voltages, true)).q);
    } else {
        h.qbx.initialize(0.0);
        h.ibx = 0.0;
    }
    if (p_.cjs > 0.0) {
        const auto [p, n] = substrate_nodes_;
        accept(h.qsub, h.isub, substrate_depletion(branch_voltage(node_voltages, true, p, n)).q);
    }
    h.valid = true;
    cap_stamped_ = false;
}

template <BJTPolarity Pol>
void BJT<Pol>::save_state() {
    saved_history_ = history_;
    saved_iteration_ = iteration_;
}

template <BJTPolarity Pol>
void BJT<Pol>::restore_state() {
    history_ = saved_history_;
    iteration_ = saved_iteration_;
    cap_stamped_ = false;
}

template <BJTPolarity Pol>
void BJT<Pol>::reset_state() {
    history_ = History{};
    saved_history_ = History{};
    iteration_ = {};
    saved_iteration_ = {};
    cap_stamped_ = false;
    cap_bdf_.reset();
    cap_tr_bdf2_.reset();
}

template <BJTPolarity Pol>
void BJT<Pol>::append_charges(const DenseVector& node_voltages, std::vector<Real>& charges) const {
    if (!is_dynamic()) return;
    const auto [vbe, vbc] = junction_voltages(node_voltages, true);
    const Charges q = junction_charges(vbe, vbc);
    charges.insert(charges.end(), {q.qbe, q.qbc});
    if (has_external_capacitance())
        charges.push_back(external_depletion(external_junction_voltage(node_voltages, true)).q);
    if (p_.cjs > 0.0) {
        const auto [p, n] = substrate_nodes_;
        charges.push_back(substrate_depletion(branch_voltage(node_voltages, true, p, n)).q);
    }
}

template <BJTPolarity Pol>
std::vector<NoiseSource> BJT<Pol>::get_noise_sources(const DenseVector& dc_solution,
                                                     Real frequency) const {
    // Shot noise 2 q |Ic| from collector to emitter and 2 q |Ib| from base to
    // emitter, and flicker noise KF |Ib|^AF / f^FF from base to emitter
    const auto [vbe, vbc] = junction_voltages(dc_solution, false);
    const Currents c = currents(vbe, vbc);
    std::vector<NoiseSource> sources;
    constexpr Real q = 1.602176634e-19;
    sources.push_back({name_ + "_shot_ic", nodes_[0], nodes_[2], 2.0 * q * std::abs(c.ic), true});
    sources.push_back({name_ + "_shot_ib", nodes_[1], nodes_[2], 2.0 * q * std::abs(c.ib), true});
    if (base_contact_) {
        const Real thermal = core::thermal_noise_current_sq(base_contact_conductance(c), 1.0, temp_);
        sources.push_back({name_ + "_rb_thermal", *base_contact_, base(), thermal, true});
    }
    if (p_.kf > 0.0 && frequency > 0.0) {
        sources.push_back({name_ + "_flicker", nodes_[1], nodes_[2],
                           p_.kf * std::pow(std::abs(c.ib), p_.af) / std::pow(frequency, p_.ff), true});
    }
    return sources;
}

namespace {

/// A parameter of the transistor itself. RB, RE, RC, XCJC, SUBS, TNOM and those
/// of the quasi-saturation shape the elements around it.
Real BJTParams::* own_parameter(std::string name) {
    std::ranges::transform(name, name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    const auto parameter = bjt_parameter(name);
    for (const auto other : {&BJTParams::rb, &BJTParams::re, &BJTParams::rc, &BJTParams::tre1, &BJTParams::tre2,
                             &BJTParams::trc1, &BJTParams::trc2, &BJTParams::xcjc, &BJTParams::subs,
                             &BJTParams::tnom, &BJTParams::ptf}) {
        if (parameter == other) return nullptr;
    }
    if (std::ranges::find(kQuasiSaturation, parameter) != kQuasiSaturation.end()) return nullptr;
    return parameter;
}

}  // namespace

// The values are the card's, at TNOM and for the area 1, in both; the device
// then takes them at its temperature
template <BJTPolarity Pol>
std::optional<Real> BJT<Pol>::get_parameter(const std::string& param_name) const {
    const auto parameter = own_parameter(param_name);
    if (!parameter) return std::nullopt;
    const Real value = card_.*parameter;
    // IBE and IBC that the card leaves out are IS, and RBM is RB
    return !std::isnan(value) ? value : parameter == &BJTParams::rbm ? card_.rb : card_.is;
}

template <BJTPolarity Pol>
bool BJT<Pol>::set_parameter(const std::string& param_name, Real value) {
    const auto parameter = own_parameter(param_name);
    if (!parameter || !std::isfinite(value)) return false;
    // Below 0 these have no meaning
    for (const auto other : {&BJTParams::vaf, &BJTParams::var, &BJTParams::ikf, &BJTParams::ikr, &BJTParams::irb,
                             &BJTParams::rbm, &BJTParams::ise, &BJTParams::isc, &BJTParams::cje, &BJTParams::cjc,
                             &BJTParams::cjs, &BJTParams::kf}) {
        if (parameter == other && value < 0.0) return false;
    }
    const BJTParams before = card_;
    card_.*parameter = value;
    card_.fc = std::min(card_.fc, kBjtMaxFc);
    try {
        if (card_.error()) throw DeviceEvaluationError(card_.error());
        set_temperature(temp_);
    } catch (const DeviceEvaluationError&) {
        card_ = before;
        return false;
    }
    return true;
}

template <BJTPolarity Pol>
std::vector<std::string> BJT<Pol>::get_perturbable_parameters() const {
    return {"IS", "BF", "NF", "BR", "NR", "VAF", "VAR", "IKF", "IKR"};
}

template <BJTPolarity Pol>
OperatingValues BJT<Pol>::operating_values(const DenseVector& x) const {
    const auto [vbe, vbc] = junction_voltages(x, false);
    const auto point = evaluate(vbe, vbc);
    const auto caps = junction_storage(vbe, vbc, point).caps;
    const Real outer = has_external_capacitance() ? external_depletion(external_junction_voltage(x, false)).c : 0.0;
    // The hybrid pi of the inner transistor: gpi and cpi from base to emitter,
    // gmu and cmu from base to collector, and from collector to emitter
    // gm vbe and go
    const auto& d = point.derivatives;
    const Real gmu = d.dib_dvbc, go = -d.dic_dvbc - gmu;
    return {{"ic", polarity * point.currents.ic}, {"ib", polarity * point.currents.ib},
            {"vbe", polarity * vbe}, {"vbc", polarity * vbc}, {"vce", polarity * (vbe - vbc)},
            {"gm", d.dic_dvbe - go}, {"gpi", d.dib_dvbe}, {"gmu", gmu}, {"go", go},
            {"cpi", caps.cbe}, {"cmu", caps.cbc + outer}};
}

template class BJT<BJTPolarity::NPN>;
template class BJT<BJTPolarity::PNP>;

}  // namespace kirimaspice::devices
