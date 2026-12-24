// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception AND ECL-2.0

// Parts of this file are based on the BSIM4 4.8.3 model code (b4ld.c, b4temp.c, b4check.c),
// as distributed by UC Berkeley and in ngspice. That code carries this notice:
//
//   Copyright (c) 2025 University of California
//   Project Directors: Prof. Sayeef Salahuddin and Prof. Chenming Hu
//   Developers list: https://www.bsim.berkeley.edu/models/bsim4/auth_bsim4/
//
//   Licensed under Educational Community License, Version 2.0 (the "License"); you may
//   not use this file except in compliance with the License. You may obtain a copy of the
//   license at http://opensource.org/licenses/ECL-2.0
//   Unless required by applicable law or agreed to in writing, software distributed under
//   the License is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY
//   KIND, either express or implied. See the License for the specific language governing
//   permissions and limitations under the License.
//
// Modified for this project: rewritten in C++ with a different structure.

#include "kirimaspice/devices/bsim4_core.hpp"
#include "kirimaspice/devices/bsim_equations.hpp"
#include "kirimaspice/devices/device_evaluation_error.hpp"
#include "kirimaspice/core/device_utils.hpp"
#include "kirimaspice/core/dual.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <tuple>
#include <type_traits>
#include <utility>

namespace kirimaspice::devices {
namespace {

using core::value_of;

// The equations of the channel are templates of the scalar type T: Real, or
// core::Dual, whose own overloads argument-dependent lookup finds.
using std::abs;
using std::clamp;
using std::exp;
using std::log;
using std::log1p;
using std::max;
using std::min;
using std::sqrt;
using std::tanh;

constexpr Real qElectron = 1.602176634e-19;  // C, of the noise spectra and the poly-gate depletion
constexpr Real eps0 = kBsim4Eps0;

using bsim::effective_drain_voltage;
using bsim::effective_flat_band;
using bsim::guard_positive;
using bsim::inversion_charges;
using bsim::kExpThreshold;
using bsim::kMaxExp;
using bsim::kMinExp;
using bsim::smooth_positive;

template <typename T>
T short_channel_factor(const T& x) {
    if (x >= kExpThreshold) {
        return 1.0 / (kMaxExp - 2.0);
    }
    const T t1 = exp(x);
    const T t2 = t1 - 1.0;
    return t1 / (t2 * t2 + 2.0 * t1 * kMinExp);
}

template <typename T>
std::array<T, 4> physical_charges(std::array<T, 4> q, bool reverse, Real polarity) {
    if (reverse) std::swap(q[1], q[2]);
    for (auto& value : q) value *= polarity;
    return q;
}

// The charges that charge(voltages) gives for any scalar type, and their
// derivatives in the voltages when a jacobian is asked for. One evaluation
// gives both, on the side of the drain/source interchange that compute_bias
// chooses. A common voltage shift leaves every charge unchanged, which fixes
// the source column.
template <typename Charge>
BSIM4Terminals charges_with_jacobian(const Charge& charge, const BSIM4Terminals& voltages,
                                     BSIM4ChargeJacobian* jacobian) {
    if (!jacobian) return charge(voltages);
    using Voltage = core::Dual<3>;
    const auto charges = charge(std::array<Voltage, 4>{Voltage::variable(voltages[0], 0),
                                                       Voltage::variable(voltages[1], 1), voltages[2],
                                                       Voltage::variable(voltages[3], 2)});
    BSIM4Terminals q;
    for (std::size_t i = 0; i < q.size(); ++i) {
        q[i] = charges[i].value;
        const auto& [dg, dd, db] = charges[i].slope;
        (*jacobian)[i] = {dg, dd, -(dg + dd + db), db};
    }
    return q;
}

// BSIM4 sections 11.2 and 13.6. Each diffusion region has its own
// zero-bias capacitance, built-in potential and grading exponent.
core::Depletion junction_depletion(const BSIM4Params& p, const BSIM4JunctionGeometry& geometry,
                                  bool source, Real voltage, Real temperature) {
    const Real dt = temperature - p.tnom;
    core::Depletion total;
    auto add = [&](Real size, Real density, Real potential, Real grading, Real tc, Real tp) {
        const Real c0 = size * density * std::max(0.0, 1.0 + tc * dt);
        if (c0 <= 0.0) return;
        const Real pb = std::max(0.01, std::max(0.1, potential) - tp * dt);
        const auto region = core::depletion(voltage, c0, pb, grading, 0.0);
        total.q += region.q;
        total.c += region.c;
    };
    add(geometry.area, source ? p.cjs : p.cjd, source ? p.pbs : p.pbd,
        source ? p.mjs : p.mjd, p.tcj, p.tpb);
    add(geometry.isolation_edge, source ? p.cjsws : p.cjswd, source ? p.pbsws : p.pbswd,
        source ? p.mjsws : p.mjswd, p.tcjsw, p.tpbsw);
    add(geometry.gate_edge, source ? p.cjswgs : p.cjswgd, source ? p.pbswgs : p.pbswgd,
        source ? p.mjswgs : p.mjswgd, p.tcjswg, p.tpbswg);
    return total;
}

// The gate voltage less the voltage across the depleted layer of the
// poly-silicon gate (BSIM4 4.8.3, BSIM4polyDepletion of b4ld.c). vgs counts
// from the source or, for GISL, from the drain, in the device's own polarity.
template <typename T>
T effective_gate_voltage(const BSIM4Params& p, const T& vgs) {
    if (!(p.ngate > 1e18 && p.ngate < 1e25) || vgs <= p.poly_onset) return vgs;
    const Real coxe = p.epsrox * eps0 / p.toxe;
    const Real scale = 1e6 * qElectron * kBsim4EpsSi * p.ngate / (coxe * coxe);  // [V]
    return bsim::poly_depletion<T>(vgs, vgs - p.poly_onset, scale);
}

/// Exp with the limits of the BSIM4 4.8.3 code.
template <typename T>
T limited_exp(const T& x) {
    return exp(clamp(x, -kExpThreshold, kExpThreshold));
}

/// The barrier of the gate oxide that carriers tunnel through: AIGC, BIGC and
/// CIGC, or their counterparts of another current.
struct OxideBarrier {
    Real a, b, c;

    /// The probability of tunnelling at the oxide voltage vox. scale is the
    /// constant B of the carriers times the oxide thickness.
    template <typename T>
    T transparency(Real scale, const T& vox) const {
        return limited_exp(-scale * (a - b * vox) * (1.0 + c * vox));
    }
};

/// The bulk charge factor in the noise equations: b4ld.c keeps Abulk for
/// b4noi.c before the body-bias factor of KETA.
Real noise_bulk_charge(const BSIM4ThresholdState<Real>& th) {
    return th.abulk / th.keta_factor;
}

/// The parameters of GIDL, or those of GISL.
struct LeakageCard {
    Real a, b, c, e, r, k, f;
};

// The gate-induced leakage current of one end of the channel (BSIM4 4.8.3,
// b4ld.c), for a width in m. The end is the "drain" here: for GISL the
// caller interchanges drain and source.
template <typename T>
T gate_induced_leakage(const BSIM4Params& p, const LeakageCard& card, Real width,
                       const T& vds, const T& vgs, const T& vbd) {
    constexpr Real kLimit = 100.0, kMinExpl = 3.720075976e-44, kMaxExpl = 2.688117142e+43;
    const bool original = p.gidlmod == 0;
    // The field [V/m] in the overlap, where silicon lies under the oxide
    const T field = (vds - (original ? 1.0 : card.r) * effective_gate_voltage(p, vgs) - card.e) / (3.0 * p.toxe);
    if (card.a <= 0.0 || card.b <= 0.0 || field <= 0.0) return 0.0;
    const T exponent = card.b / field;
    const T tunnelling = width * card.a * field * (exponent < kLimit ? exp(-exponent) : T(kMinExpl));
    if (original) {
        if (card.c <= 0.0 || vbd > 0.0) return 0.0;
        const T cubed = -vbd * vbd * vbd;
        return tunnelling * (cubed / (card.c + cubed));
    }
    // GIDLMOD = 1, where CGIDL counts only by its sign
    if (card.c < 0.0) return 0.0;
    const T body = card.k / min(vbd - card.f, T(p.gidlclamp));
    return tunnelling * (body < kLimit ? exp(body) : T(kMaxExpl));
}

}  // namespace

BSIM4ShortChannelFactor bsim4_short_channel_factor(Real x) {
    const auto factor = short_channel_factor(core::Dual<1>::variable(x, 0));
    return {factor.value, factor.slope[0]};
}

BSIM4Core::BSIM4Core(const BSIM4Params& params, bool p_channel)
    : params_(params), dimensions_(params.effective_dimensions()),
      drain_geometry_(params.junction_geometry(false)), source_geometry_(params.junction_geometry(true)),
      polarity_(p_channel ? -1.0 : 1.0),
      pocket_amplitude_(params.asymmetric_pocket_amplitude()) {
    // Align parameter polarity with device type for vtfbphi2/vfb calculations
    params_.type = polarity_;
    if (std::isnan(params_.noia)) params_.noia = p_channel ? 6.188e40 : 6.25e41;
    if (std::isnan(params_.noib)) params_.noib = p_channel ? 1.5e25 : 3.125e26;
    // BSIM4 manual section 7.5.1, eq. 7.86. An explicit CF=0 disables the
    // outer fringe on both sides of the gate.
    if (std::isnan(params_.cf)) {
        params_.cf = (2.0 * params_.epsrox * eps0 / std::numbers::pi) *
                     std::log1p(4.0e-7 / params_.toxe);
    }
    if (const char* error = dimensions_.validation_error()) throw std::domain_error(error);
    // BSIM4 section 7.5 and appendix A, note 6. An explicitly supplied
    // zero disables that overlap. Only an explicitly positive DLC selects
    // the oxide-length formula, even when the C-V length defaults to LINT.
    const Real coxe = params_.epsrox * eps0 / params_.toxe;
    auto overlap = [&](Real supplied, Real ldd) {
        if (!std::isnan(supplied)) return supplied;
        return params_.dlc > 0.0 ? std::max(params_.dlc * coxe - ldd, 0.0)
                                 : 0.6 * params_.xj * coxe;
    };
    if (std::isnan(params_.ckappad)) params_.ckappad = params_.ckappas;
    // GISL takes the parameters of GIDL that its own card lines leave out
    for (auto [gisl, gidl] : {std::pair{&BSIM4Params::agisl, &BSIM4Params::agidl},
                              {&BSIM4Params::bgisl, &BSIM4Params::bgidl},
                              {&BSIM4Params::cgisl, &BSIM4Params::cgidl},
                              {&BSIM4Params::egisl, &BSIM4Params::egidl},
                              {&BSIM4Params::rgisl, &BSIM4Params::rgidl},
                              {&BSIM4Params::kgisl, &BSIM4Params::kgidl},
                              {&BSIM4Params::fgisl, &BSIM4Params::fgidl}}) {
        if (std::isnan(params_.*gisl)) params_.*gisl = params_.*gidl;
    }
    // The barrier of the gate oxide to electrons, or to holes
    params_.check_gate_tunnelling();
    for (auto [parameter, electrons, holes] : {std::tuple{&BSIM4Params::aigc, 1.36e-2, 9.80e-3},
                                               {&BSIM4Params::aigs, 1.36e-2, 9.80e-3},
                                               {&BSIM4Params::aigd, 1.36e-2, 9.80e-3},
                                               {&BSIM4Params::bigc, 1.71e-3, 7.59e-4},
                                               {&BSIM4Params::bigs, 1.71e-3, 7.59e-4},
                                               {&BSIM4Params::bigd, 1.71e-3, 7.59e-4},
                                               {&BSIM4Params::cigc, 0.075, 0.03},
                                               {&BSIM4Params::cigs, 0.075, 0.03},
                                               {&BSIM4Params::cigd, 0.075, 0.03}}) {
        if (std::isnan(params_.*parameter)) params_.*parameter = p_channel ? holes : electrons;
    }
    params_.ckappas = std::max(0.02, params_.ckappas);
    params_.ckappad = std::max(0.02, params_.ckappad);
    params_.cgso = overlap(params_.cgso, params_.cgsl);
    params_.cgdo = overlap(params_.cgdo, params_.cgdl);
    if (std::isnan(params_.cgbo)) params_.cgbo = 2.0 * params_.cv_width_reduction() * coxe;
    params_.compute_derived_params();
}

Real BSIM4Core::unified_flicker_power(const BSIM4BiasState<Real>& bias, const BSIM4ThresholdState<Real>& th,
                                      const BSIM4ChannelCurrent<Real>& current, Real noise_length) const {
    // BSIM4 10.2-10.8, evaluated at 1 Hz. Currents and widths include
    // every finger of one device, before the parallel and noise multipliers.
    const Real length = dimensions_.length;
    const Real fingers = std::max(params_.nf, 1.0);
    const Real width = fingers * dimensions_.width;
    const Real ids = fingers * current.ids_conductance * current.vdseff;
    if (!(ids > 0.0 && params_.mult_fn > 0.0)) return 0.0;

    constexpr Real boltzmann = 1.380649e-23;
    const Real vt = bsim4_thermal_voltage(th.temperature);
    const Real cox = params_.epsrox * eps0 / params_.toxe;
    const Real nstar = vt * (cox + th.depletion_capacitance + params_.cit) / qElectron;
    return params_.parallel_copies() * params_.mult_fn *
           bsim::unified_flicker_noise({ids, th.vgsteff, bias.vds - current.vdseff, current.vdseff, th.abulk,
                                        noise_bulk_charge(th), th.ueff, th.esat_length / length, width, length,
                                        noise_length, cox, params_.litl, vt},
                                       {params_.noia, params_.noib, params_.noic, params_.em, nstar,
                                        boltzmann * th.temperature, 1e10, qElectron});
}

void BSIM4Core::induced_gate_noise(const BSIM4BiasState<Real>& bias, const BSIM4ThresholdState<Real>& th,
                                  Real vdseff, BSIM4NoiseOperatingPoint& noise) const {
    // BSIM4 10.15-10.21. Express the reciprocal denominator with Vgsteff
    // in the numerator to retain the weak-inversion limit.
    const Real vg = th.vgsteff;
    const Real vt2 = 2.0 * bsim4_thermal_voltage(th.temperature);
    const Real length = dimensions_.length;
    const Real drop = th.abulk * vdseff / (vg + vt2);  // 1 - eta
    const Real sum = 2.0 - drop;                       // 1 + eta
    const Real inv = vg / (sum * vg + noise_bulk_charge(th) * vt2);
    const Real ratio = drop * inv;
    const Real lv = 1.0 + vdseff / th.esat_length;   // Lvsat / Leff
    const Real gamma = (0.5 * sum + drop * ratio / 6.0) / lv;
    const Real delta = lv * lv * lv * inv * inv / 6.0 *
                       (sum - (5.0 * sum * inv + 1.0) * drop * ratio / 15.0 +
                        drop * ratio * ratio * ratio / 9.0);
    const Real epsilon = lv * ratio * (1.0 - ratio * ratio / 3.0) / 6.0;

    const Real drive = vg / th.esat_length;
    const Real length_factor = length * drive * drive;
    const Real beta = params_.rnoia * (1.0 + params_.tnoia * length_factor);
    const Real theta = params_.rnoib * (1.0 + params_.tnoib * length_factor);
    const Real drain_factor = gamma * 3.0 * beta * beta;
    const Real gate_factor = delta * 3.75 * theta * theta;
    if (!(drain_factor > 0.0 && gate_factor > 0.0)) return;

    // The low-field channel conductance and active C-V area of one copy
    // set the roll-off. Parallel copies scale power without changing it.
    const auto [cox, transconductance] = compute_coxeff_and_beta(vg, th.ueff);
    const Real fingers = std::max(params_.nf, 1.0);
    const Real gche = transconductance * vg * 0.5 * sum / lv;
    const Real resistance = compute_rds(vg, bias.sqrt_phis, th.temperature);
    const Real gd0 = fingers * transconductance * vg / (1.0 + gche * resistance);
    if (!(gd0 > 0.0)) return;
    const Real cap = fingers * cox * dimensions_.cv_length * dimensions_.cv_width;
    const Real correlation = params_.rnoic * (1.0 + params_.tnoic * length_factor);
    const Real c = std::clamp(epsilon / std::sqrt(gamma * delta) * correlation / 0.395, 0.0, 1.0);
    noise.induced_noise_conductance = params_.parallel_copies() * params_.channel_current_factor() *
                                      gd0 * drain_factor;
    noise.gate_noise_time = (cap / gd0) * std::sqrt(gate_factor / drain_factor);
    noise.gate_noise_correlation = c;
    noise.thermal_conductance = noise.induced_noise_conductance * (1.0 - c) * (1.0 + c);
}

Real BSIM4Core::thermal_noise_conductance(const BSIM4BiasState<Real>& bias, const BSIM4ThresholdState<Real>& th) const {
    // BSIM4 10.10: use the I-V overdrive, the C-V lengths and bulk factor,
    // and the effective oxide capacitance at this bias.
    const Real fingers = std::max(params_.nf, 1.0);
    const Real length_cv = dimensions_.cv_length;
    const Real abulk = th.abulk0 * th.keta_factor * (1.0 + std::pow(params_.clc / length_cv, params_.cle));
    const Real vgsteff = th.vgsteff;
    const Real vd = effective_drain_voltage<Real>(vgsteff / abulk, bias.vds, 0.02);
    const Real drop = abulk * vd;
    const Real mean = vgsteff - 0.5 * drop;
    const Real coxeff = compute_coxeff_and_beta(vgsteff, th.ueff).first;
    const Real qinv = fingers * length_cv * dimensions_.cv_width * coxeff *
                      (mean + drop * drop / (12.0 * (mean + 1e-20)));

    // Equation 10.9 puts the diffusion resistance in series with the
    // conductance of the inversion layer. NF fingers share the voltage.
    const Real channel = th.ueff * qinv / (dimensions_.length * dimensions_.length);
    const Real resistance = compute_rds(vgsteff, bias.sqrt_phis, th.temperature) / fingers;
    return params_.parallel_copies() * params_.channel_current_factor() *
           channel / (1.0 + resistance * channel);
}

BSIM4OperatingPoint BSIM4Core::evaluate(Real vg, Real vd, Real vs, Real vb,
                                        Real temperature, Real theta0vb0) const {
    return evaluate_bias(vg, vd, vs, vb, temperature, theta0vb0, nullptr);
}

BSIM4NoiseOperatingPoint BSIM4Core::evaluate_noise(Real vg, Real vd, Real vs, Real vb,
                                                   Real temperature, Real theta0vb0) const {
    BSIM4NoiseOperatingPoint noise;
    noise.ids = evaluate_bias(vg, vd, vs, vb, temperature, theta0vb0, &noise).ids;
    return noise;
}

BSIM4OperatingPoint BSIM4Core::evaluate_bias(Real vg, Real vd, Real vs, Real vb, Real temperature,
                                             Real theta0vb0, BSIM4NoiseOperatingPoint* noise) const {
    if (params_.uses_nondefault_temperature_model()) params_.saturation_velocity(temperature);  // checks it
    const Real noise_length = dimensions_.length - 2.0 * params_.lintnoi;
    if (noise && params_.fnoimod == 1 && !(noise_length > 0.0)) {
        throw DeviceEvaluationError("BSIM4 effective flicker-noise length must be positive");
    }
    const bool tunnelling = params_.computes_gate_tunnelling();
    const Real flat_band = tunnelling ? zero_bias_flat_band(temperature) : 0.0;

    const Real mult_current = params_.parallel_copies() *
                              std::max(params_.nf, 1.0) *
                              params_.channel_current_factor();

    // The channel at gate, drain and bulk voltages relative to the source.
    // compute_bias swaps drain and source when Vds < 0, so the current
    // then changes sign.
    auto channel_at = [&]<typename T>(const T& g, const T& d, const T& b) {
        const auto bias = compute_bias<T>(g, d, 0.0, b);
        auto th = compute_threshold(bias, temperature, theta0vb0);
        compute_saturation(bias, th);
        return Channel<T>{bias, th, compute_cdrain(bias, th)};
    };
    // The physical current from drain to source of an oriented current
    auto drain_to_source = [&](const auto& ids, bool reverse) {
        return (reverse ? -polarity_ : polarity_) * ids * mult_current;
    };

    const Real vgs = vg - vs, vds = vd - vs, vbs = vb - vs;
    const bool partition_noise = noise && params_.tnoimod == 1;
    BSIM4OperatingPoint op;
    if (!noise || partition_noise) {
        // One evaluation gives the currents and their derivatives in the
        // physical Vgs, Vds and Vbs. At Vds = 0 they are those of the
        // orientation that compute_bias chooses there.
        using Voltage = core::Dual<3>;
        const auto channel = channel_at(Voltage::variable(vgs, 0), Voltage::variable(vds, 1),
                                        Voltage::variable(vbs, 2));
        const auto& current = channel.current;
        const Voltage ids = drain_to_source(current.ids, channel.bias.reverse_mode);
        op.ids = ids.value;
        op.gm = ids.slope[0];
        op.gds = ids.slope[1];
        op.gmb = ids.slope[2];
        const Voltage input = current.input_conductance * mult_current;
        op.input_conductance = input.value;
        op.d_input_conductance = input.slope;
        op.vth = polarity_ * channel.th.vth.value;
        op.vdsat = polarity_ * channel.th.vdsat.value;

        // The leakage of each end depends on its own voltages, whichever of
        // the two is the drain of the channel.
        auto leakage = [&](const LeakageCard& card, const Voltage& d, const Voltage& g, const Voltage& b) {
            const Voltage i = polarity_ * params_.parallel_copies() * params_.channel_current_factor() *
                              gate_induced_leakage(params_, card, drain_geometry_.gate_edge, d, g, b);
            return BSIM4Leakage{i.value, i.slope[0], i.slope[1], i.slope[2]};
        };
        const auto& p = params_;
        const Voltage g = Voltage::variable(vgs, 0) * polarity_, d = Voltage::variable(vds, 1) * polarity_,
                      b = Voltage::variable(vbs, 2) * polarity_;
        op.gidl = leakage({p.agidl, p.bgidl, p.cgidl, p.egidl, p.rgidl, p.kgidl, p.fgidl}, d, g, b - d);
        op.gisl = leakage({p.agisl, p.bgisl, p.cgisl, p.egisl, p.rgisl, p.kgisl, p.fgisl}, -d, g - d, b);

        if (tunnelling) {
            const auto gate = gate_tunnelling(channel, flat_band, temperature);
            auto scaled = [&](const Voltage& finger) {
                const Voltage i = polarity_ * mult_current * finger;
                return BSIM4Leakage{i.value, i.slope[0], i.slope[1], i.slope[2]};
            };
            op.gate_source = scaled(gate.source);
            op.gate_drain = scaled(gate.drain);
            op.gate_bulk = scaled(gate.bulk);
        }
    }

    if (noise) {
        const auto channel = channel_at(vgs, vds, vbs);
        const auto& [bias, th, current] = channel;
        if (tunnelling) {
            const auto gate = gate_tunnelling(channel, flat_band, temperature);
            noise->gate_source = polarity_ * mult_current * gate.source;
            noise->gate_drain = polarity_ * mult_current * gate.drain;
            noise->gate_bulk = polarity_ * mult_current * gate.bulk;
        }
        op.ids = drain_to_source(current.ids, bias.reverse_mode);
        if (params_.fnoimod == 1) {
            noise->unified_flicker_power = unified_flicker_power(bias, th, current, noise_length);
        }
        if (params_.tnoimod == 2) {
            induced_gate_noise(bias, th, current.vdseff, *noise);
        } else if (params_.tnoimod == 0 && params_.ntnoi > 0.0) {
            noise->thermal_conductance = params_.ntnoi * thermal_noise_conductance(bias, th);
        } else if (partition_noise) {
            // BSIM4 10.11-10.14. Express the transconductances in the
            // intrinsic forward orientation before partitioning the noise.
            const Real gm_bulk = bias.reverse_mode ? -(op.gm + op.gmb) : op.gm + op.gmb;
            const Real gd = bias.reverse_mode ? op.gds + op.gm + op.gmb : op.gds;
            const Real length = dimensions_.length;
            const Real drive = th.vgsteff / std::max(th.esat_length, 1e-9);
            const Real factor = length * drive * drive;
            const Real beta = params_.rnoia * (1.0 + params_.tnoia * factor);
            const Real theta = std::min({0.9, 0.9 * beta, params_.rnoib * (1.0 + params_.tnoib * factor)});
            const Real conductance = mult_current * std::max(current.ids_conductance, params_.idovvdsc);
            if (conductance > 0.0) {
                noise->source_noise_resistance = theta * theta / conductance;
                const Real total = gd + beta * gm_bulk;
                const Real source = gd + gm_bulk;
                noise->thermal_conductance = std::max(0.0, total * total / conductance -
                                                           source * source * noise->source_noise_resistance);
            }
        }
    }

    return op;
}

Real BSIM4Core::zero_bias_flat_band(Real temperature) const {
    const auto& p = params_;
    const Real leff = dimensions_.length, weff = dimensions_.width;
    // Geometry uses nominal phi
    const Real lt = p.factor1 * std::sqrt(p.Xdep0);
    const Real rolloff = p.dvt0 * bsim4_short_channel_factor(p.dvt1 * leff / lt).value +
                         p.dvt0w * bsim4_short_channel_factor(p.dvt1w * weff * leff / lt).value;
    // Modes 2 and 3 apply the flat-band slope of BSIM4 13.2. Modes
    // 0 and 1 take the zero-bias threshold slope in 7.20.
    const Real slope = p.tempmod == 2 || p.tempmod == 3 ? -p.kt1 : p.kt1 + p.kt1l / leff;
    return polarity_ * p.vth0 - p.phi - p.k1 * p.sqrtPhi -
           rolloff * (p.vbi - p.phi) + p.k3 * p.toxe * p.phi / (weff + p.w0) +
           p.k1ox * p.sqrtPhi * (std::sqrt(1.0 + p.lpe0 / leff) - 1.0) +
           slope * (temperature / p.tnom - 1.0);
}

// The direct tunnelling of BSIM4 4.8.3 (b4ld.c, b4temp.c): a supply of
// carriers at the gate voltage v, times the transparency of the oxide barrier
// at the voltage across the oxide.
template <typename T>
BSIM4GateCurrents<T> BSIM4Core::gate_tunnelling(const Channel<T>& channel, Real flat_band,
                                                Real temperature) const {
    const auto& p = params_;
    const auto& [bias, th, current] = channel;
    const Real vt = bsim4_thermal_voltage(p.tempmod < 2 ? temperature : p.tnom);
    // Electrons tunnel from the conduction band, and holes from the valence band
    constexpr Real kElectronA = 4.97232e-7, kElectronB = 7.45669e11;  // [A/V^2], [(g/(F s^2))^0.5]
    constexpr Real kHoleA = 3.42537e-7, kHoleB = 1.16645e12;
    auto oxide_factor = [&](Real thickness) {
        return std::pow(p.toxref / thickness, p.ntox) / (thickness * thickness);
    };
    const Real channel_area = dimensions_.width * dimensions_.length * oxide_factor(p.toxe);

    // The voltage across the oxide in accumulation, and in depletion and inversion
    const T vfbeff = effective_flat_band(flat_band, bias.vgs_eff - bias.vbs_eff);
    const T accumulation = max(flat_band - vfbeff, T(0.0));
    const T depleted = bias.vgs_eff - vfbeff - bias.vbs_eff - th.vgsteff;
    const T voltage = bsim::depletion_voltage(p.k1ox, depleted);
    const T depletion = depleted < 0.0 ? -voltage : voltage;
    const T inversion = depletion + th.vgsteff;

    BSIM4GateCurrents<T> gate;
    if (p.igcmod != 0) {
        const bool holes = polarity_ < 0.0;
        const Real a = holes ? kHoleA : kElectronA, b = holes ? kHoleB : kElectronB;

        // Igc, and its division between source and drain, where PIGCD tells
        // how the current falls along the channel
        const T threshold = p.igcmod == 1 ? T(polarity_ * p.vth0) : th.vth;
        const T supply = smooth_positive(bias.vgs_eff - threshold, T(p.nigc * vt));
        const Real scale = b * p.toxe;
        const T igc = a * channel_area * bias.vgs * supply *
                      OxideBarrier{p.aigc, p.bigc, p.cigc}.transparency(scale, inversion);
        T fall = p.pigcd;
        if (std::isnan(p.pigcd)) {
            const T drive = th.vgsteff + 1e-20;
            fall = scale / (drive * drive) * (1.0 - 0.5 * current.vdseff / drive);
        }
        const T x = fall * current.vdseff;
        const T left = limited_exp(-x);
        const T share = x * x + 2e-4;
        gate.source = igc * (x + left - 1.0 + 1e-4) / share;
        gate.drain = igc * (1.0 + 1e-4 - (x + 1.0) * left) / share;
        if (bias.reverse_mode) std::swap(gate.source, gate.drain);

        // Igs and Igd, through the overlaps
        const Real edge_oxide = p.toxe * p.poxedge;
        const Real edge_flat_band = p.diffusion_flat_band() +
                                    p.vfbsdoff * (1.0 + p.tvfbsdoff * (temperature - p.tnom));
        auto edge = [&](const T& v, Real length, const OxideBarrier& barrier) -> T {
            const T field = v - edge_flat_band;
            const T vox = sqrt(field * field + 1e-4);
            return a * dimensions_.width * length * oxide_factor(edge_oxide) * v * vox *
                   barrier.transparency(b * edge_oxide, vox);
        };
        const auto& [vgs, vgd] = bias.reverse_mode ? std::tie(bias.vgd, bias.vgs) : std::tie(bias.vgs, bias.vgd);
        gate.source += edge(vgs, p.dlcig, {p.aigs, p.bigs, p.cigs});
        gate.drain += edge(vgd, p.dlcigd, {p.aigd, p.bigd, p.cigd});
    }
    if (p.igbmod != 0) {
        // Igb takes the constants of electrons for both polarities, and
        // scaled ones in inversion
        const Real scale = kElectronB * p.toxe;
        const T in_accumulation =
            smooth_positive(flat_band - bias.vgs_eff + bias.vbs_eff, T(p.nigbacc * vt)) *
            OxideBarrier{p.aigbacc, p.bigbacc, p.cigbacc}.transparency(scale, accumulation);
        const T in_inversion =
            0.75610 * smooth_positive(inversion - p.eigbinv, T(p.nigbinv * vt)) *
            OxideBarrier{p.aigbinv, p.bigbinv, p.cigbinv}.transparency(1.31724 * scale, inversion);
        gate.bulk = kElectronA * channel_area * (bias.vgs - bias.vbs) * (in_accumulation + in_inversion);
    }
    return gate;
}

// BSIM4 4.8.3 section 7.4.1, in gate, drain and bulk voltages referred to
// the source, with the charges mapped back to the terminals.
template <typename T>
std::array<T, 4> BSIM4Core::piecewise_charges(const std::array<T, 4>& v, Real temperature, Real theta0vb0,
                                              Real oxide_cap, Real abulk_factor) const {
    const auto& p = params_;
    const auto bias = compute_bias(v[0], v[1], v[2], v[3]);
    // Vbs,CV follows the terminal voltage in reverse bias.
    const T arg = bias.vgs_eff - (bias.vbs < 0.0 ? bias.vbs : p.phi - bias.phis) - p.vfbcv;
    const T body = p.k1ox * bias.sqrt_phis;
    const T drive = bias.vgs_eff - (p.vfbcv + p.phi + body);
    auto forward = [&]() -> std::array<T, 4> {
        if (arg <= 0.0 || drive <= 0.0) {  // accumulation or depletion
            const T gate = oxide_cap * (arg <= 0.0 ? arg : bsim::depletion_voltage(p.k1ox, arg));
            return {gate, T(0.0), T(0.0), -gate};
        }
        const auto th = compute_threshold(bias, temperature, theta0vb0);
        const T abulk = th.abulk0 * th.keta_factor * abulk_factor;
        if (bias.vds >= drive / abulk) {  // saturation
            const T channel = (2.0 / 3.0) * oxide_cap * drive;
            const T bulk = oxide_cap * ((1.0 - abulk) * drive / (3.0 * abulk) - body);
            const Real fraction = p.xpart < 0.5 ? 0.4 : p.xpart > 0.5 ? 0.0 : 0.5;
            const T drain = -fraction * channel;
            return {channel - bulk, drain, -channel - drain, bulk};
        }
        return inversion_charges(drive, bias.vds, abulk, oxide_cap, oxide_cap * body, p.xpart, 0.0);
    };
    return physical_charges(forward(), bias.reverse_mode, polarity_);
}

BSIM4Terminals BSIM4Core::intrinsic_charges(const BSIM4Terminals& voltages, Real temperature,
                                            Real theta0vb0, BSIM4ChargeJacobian* jacobian) const {
    if (jacobian) *jacobian = {};
    const auto& p = params_;
    if (!p.uses_terminal_charges()) return {};

    const Real vt = bsim4_thermal_voltage(temperature);
    const Real leff = dimensions_.length;
    const Real length = dimensions_.cv_length;
    const Real width = dimensions_.cv_width;
    const Real area = length * width * p.nf * p.m * p.mult_q;
    if (length <= 0.0 || width <= 0.0 || p.ndep <= 0.0) return {};

    const Real coxe = p.epsrox * eps0 / p.toxe;
    const Real abulk_factor = 1.0 + std::pow(p.clc / length, p.cle);
    if (p.capmod == 0) {
        return charges_with_jacobian([&](const auto& v) {
            return piecewise_charges(v, temperature, theta0vb0, area * coxe, abulk_factor);
        }, voltages, jacobian);
    }

    const Real vfb = zero_bias_flat_band(temperature);
    const Real voffcv = p.cv_overdrive_offset(temperature);
    const bool use_centroid = p.capmod == 2;
    const Real debye = use_centroid ? std::sqrt(p.epssub * bsim4_thermal_voltage(p.tnom) /
                                 (kBsim4Charge * p.ndep * 1e6)) / 3.0 : 0.0;
    const Real acde = use_centroid ? p.acde * std::pow(p.ndep / 2e16, -0.25) : 0.0;
    auto charge = [&]<typename T>(const std::array<T, 4>& v) {
        const auto bias = compute_bias(v[0], v[1], v[2], v[3]);
        const auto th = compute_threshold(bias, temperature, theta0vb0);
        const T vgb = bias.vgs_eff - (bias.vbs_eff < 0.0 ? bias.vbs_eff : p.phi - bias.phis);
        const T abulk = th.abulk0 * th.keta_factor * abulk_factor;
        const Real oxide_cap = area * coxe;
        const T raw = bias.vgs_eff - th.vth;
        const T nvt = th.n * vt;
        T vgst;
        if (p.cvchargemod == 1) {
            const Real mstar = 0.5 + std::atan(p.minvcv) / std::numbers::pi;
            const T offset = voffcv + p.voffcvl / leff - (1.0 - mstar) * raw;
            const Real cdep = p.epssub / p.Xdep0;
            vgst = smooth_positive<T>(mstar * raw, nvt) /
                   (mstar + th.n * coxe / cdep * exp(clamp(offset / nvt, -34.0, 34.0)));
        } else {
            vgst = smooth_positive<T>(raw - voffcv, guard_positive<T>(p.noff * nvt, vt));
        }

        // The single-equation model uses the electrical oxide capacitance
        // and the C-V gate overdrive (BSIM4 4.8.3 section 7.4.2).
        T cacc = oxide_cap;
        T c = cacc;
        T drive = vgst;
        if (use_centroid) {
            // Accumulation and depletion share the field-dependent Debye centroid.
            const T field = (vgb - vfb) / (1e8 * p.toxp);
            const T centroid = bsim::accumulation_centroid<T>(debye, p.toxp, acde * field);
            cacc = area * p.coxp / (1.0 + p.coxp * centroid / p.epssub);

            // Inversion centroid and gate-bias-dependent surface potential.
            drive = bsim::centroid_drive(vgst, p.k1ox, p.sqrtPhi, p.moin, vt);
            c = area * compute_coxeff_and_beta(vgst, T(0.0)).first;
        }
        const T vfbeff = effective_flat_band(vfb, vgb);
        const T field_charge = cacc * (vfbeff - vfb + bsim::depletion_voltage<T>(p.k1ox, vgb - vfbeff - vgst));

        const T vd = effective_drain_voltage<T>(drive / abulk, bias.vds, 0.02);
        return physical_charges(inversion_charges(drive, vd, abulk, c, field_charge, p.xpart),
                                bias.reverse_mode, polarity_);
    };

    return charges_with_jacobian(charge, voltages, jacobian);
}

BSIM4Capacitances BSIM4Core::compute_capacitances(Real vg, Real vd, Real vs, Real vb,
                                                  Real vth, Real temperature) const {
    // Effective dimensions, as the current takes them: NF fingers of Weff
    const Real weff = std::max(params_.nf, 1.0) * dimensions_.width;
    const Real leff = dimensions_.length;

    Real cgs = 0.0, cgd = 0.0, cgb = 0.0;
    if ((params_.capmod < 0 || params_.capmod > 2) && params_.xpart >= 0.0) {
        const auto bias = compute_bias(vg, vd, vs, vb);
        // Gate oxide capacitance
        const Real epsilon_ox = params_.epsrox * eps0;
        Real cox = epsilon_ox / params_.toxe;   // [F/m²]
        Real cgate = cox * weff * leff;         // total gate cap

        // Gate capacitances (Meyer-style) using unified vgs/vds (already polarity-adjusted).
        // vth comes with the device's sign, as evaluate() returns it (-0.5 V for
        // a P device of VTH0 -0.5 V); in the device's own terms it is polarity * vth
        vth = polarity_ * vth;
        Real vgs = bias.vgs;
        Real vds = bias.vds;
        Real vbs = bias.vbs;
        Real vgs_eff = vgs - vth;

        if (vgs_eff < 0.0) {
            cgb = cgate; // cutoff: all to bulk
        } else {
            // Velocity saturation dependent vdsat (simple)
            Real vdsat = vgs_eff;
            // The saturation velocity at the temperature, as the current takes it
            const Real vsat_temp = params_.saturation_velocity(temperature);
            {
                Real mu_eff = compute_mobility(vgs_eff, vth, vbs, temperature);
                Real vsat_l = leff * vsat_temp / guard_positive(mu_eff, params_.u0);
                if (vsat_l > 0.0) {
                    vdsat = vgs_eff / (1.0 + vgs_eff / vsat_l);
                }
            }

            if (vds < vdsat) {
                cgs = (2.0 / 3.0) * cgate;
                cgd = (2.0 / 3.0) * cgate;
            } else {
                cgs = (2.0 / 3.0) * cgate;
                cgd = 0.0;
            }
        }
    }

    // Gate overlaps use the active C-V dimensions of every finger (7.92–94).
    const Real width_cv = params_.nf * dimensions_.cv_width;
    cgs += (params_.cgso + params_.cf) * width_cv;
    cgd += (params_.cgdo + params_.cf) * width_cv;
    cgb += params_.cgbo * params_.nf * dimensions_.cv_length;

    // The junctions belong to the physical source and drain (not swapped),
    // and their voltages are positive in the forward direction: Vbs and Vbd
    // for N, Vsb and Vdb for P, whose bulk is n-type
    const Real vbs_raw = polarity_ * (vb - vs);
    const Real vbd_raw = polarity_ * (vb - vd);

    const auto drain = junction_depletion(params_, drain_geometry_, false, vbd_raw, temperature);
    const auto source = junction_depletion(params_, source_geometry_, true, vbs_raw, temperature);

    // M devices in parallel carry M times every capacitance, as they carry
    // M times the current (evaluate's mult_current); the NF fingers are in
    // weff already. The instance's MULT_Q multiplies every charge, the
    // gate's, the overlaps' and the junctions' alike, as in ngspice-47
    // (MULT_Q = 2 doubles both the gate's and the drain's capacitance there,
    // run 2026-11-21)
    const Real m = params_.parallel_copies() * params_.mult_q;
    BSIM4Capacitances caps;
    caps.cgs = m * cgs;
    caps.cgd = m * cgd;
    caps.cgb = m * cgb;
    caps.cbd = m * drain.c;
    caps.cbs = m * source.c;
    caps.qbd = polarity_ * m * drain.q;
    caps.qbs = polarity_ * m * source.q;
    if (m != 0.0 && (params_.capmod == 1 || params_.capmod == 2)) {
        // BSIM4 7.87–7.90. Work in polarity-normalized physical Vgs/Vgd.
        // AC needs dQ/dV and transient needs Q including the linear overlap.
        auto add_ldd = [&](Real voltage, Real per_width, Real kappa, Real& cap,
                           std::optional<Real>& charge) {
            if (per_width == 0.0) return;
            const Real x = polarity_ * voltage;
            constexpr Real delta = 0.02;
            const Real u = x + delta;
            const Real radius = std::hypot(u, 2.0 * std::sqrt(delta));
            const Real z = u > 0.0 ? -2.0 * delta / (u + radius) : (u - radius) / 2.0;
            const Real root = std::sqrt(1.0 - 4.0 * z / kappa);
            const Real dz = 0.5 * (1.0 - u / radius);
            const Real scale = m * width_cv * per_width;
            charge = cap * voltage + polarity_ * scale * ((x - z) + 2.0 * z / (1.0 + root));
            cap += scale * (1.0 - dz * (1.0 - 1.0 / root));
        };
        add_ldd(vg - vs, params_.cgsl, params_.ckappas, caps.cgs, caps.qgs);
        add_ldd(vg - vd, params_.cgdl, params_.ckappad, caps.cgd, caps.qgd);
    }
    return caps;
}

template <typename T>
BSIM4BiasState<T> BSIM4Core::compute_bias(const T& vg, const T& vd, const T& vs, const T& vb) const {
    BSIM4BiasState<T> bias;

    // The equations hold for Vds >= 0: below it, drain and source change places
    bias.reverse_mode = polarity_ * (vd - vs) < 0.0;
    const T& drain = bias.reverse_mode ? vs : vd;
    const T& source = bias.reverse_mode ? vd : vs;
    bias.vgs = polarity_ * (vg - source);
    bias.vgd = polarity_ * (vg - drain);
    bias.vds = polarity_ * (drain - source);
    bias.vbs = polarity_ * (vb - source);
    bias.vdb = polarity_ * (drain - vb);

    bias.vgs_eff = effective_gate_voltage(params_, bias.vgs);

    // Vbseff (BSIM4 4.8.3 b4ld.c): Vbs, limited smoothly to VBSC from below ...
    const Real vbsc = params_.vbsc;
    bias.vbs_eff = bias.vbs;
    if (std::abs(vbsc) > 1e-10) {
        const T T0 = bias.vbs - vbsc - 0.001;
        const T T1 = sqrt(T0 * T0 - 0.004 * vbsc);
        if (T0 >= 0.0) {
            bias.vbs_eff = vbsc + 0.5 * (T0 + T1);
        } else {
            const T T2 = -0.002 / (T1 - T0);
            bias.vbs_eff = vbsc * (1.0 + T2);
        }
    }
    // ... and to 0.95 phi from above, with phi at TNOM
    const Real T9 = 0.95 * params_.phi;
    const T T0 = T9 - bias.vbs_eff - 0.001;
    bias.vbs_eff = T9 - 0.5 * (T0 + sqrt(T0 * T0 + 0.004 * T9));

    bias.phis = params_.phi - bias.vbs_eff;
    bias.sqrt_phis = sqrt(max(bias.phis, 1e-6));
    return bias;
}

template <typename T>
BSIM4ThresholdState<T> BSIM4Core::compute_threshold(const BSIM4BiasState<T>& bias,
                                                    Real temperature, Real theta0vb0) const {
    BSIM4ThresholdState<T> th;
    const Real temp = guard_positive(temperature, params_.tnom);
    th.temperature = temp;
    const Real leff = dimensions_.length;
    const Real weff = dimensions_.width;

    const T Xdep = params_.Xdep0 * bias.sqrt_phis / guard_positive(params_.sqrtPhi, 1e-6);

    // Length and narrow-width threshold rolloff have the same body-bias
    // dependence, with separate coefficients (BSIM4 sections 2.4 and 2.5).
    const T sqrt_xdep = sqrt(max(Xdep, 1e-12));
    auto rolloff = [&](Real numerator, Real body_coefficient) -> T {
        const T factor = bsim::positive_above_half<T>(body_coefficient * bias.vbs_eff);
        const T length = params_.factor1 * sqrt_xdep * factor;
        if (length <= 0.0) return 0.0;
        return short_channel_factor<T>(numerator / length);
    };
    const T Theta0 = rolloff(params_.dvt1 * leff, params_.dvt2);
    T shift_factor = params_.dvt0 * Theta0;
    if (params_.dvt0w != 0.0) {
        shift_factor += params_.dvt0w * rolloff(params_.dvt1w * weff * leff, params_.dvt2w);
    }
    // Vbi and phi are those at TNOM (b4temp.c), as phi is in the terms below
    const T Delt_vth = shift_factor * (params_.vbi - params_.phi);

    const Real Vth_NarrowW = params_.toxe * params_.phi / (weff + params_.w0);
    const Real Lpe_Vb = std::sqrt(1.0 + params_.lpeb / leff);

    // The lateral non-uniform doping and the temperature
    const Real TempRatio = (temp - params_.tnom) / params_.tnom;
    const Real T1_lpe = params_.k1ox * (std::sqrt(1.0 + params_.lpe0 / leff) - 1.0) * params_.sqrtPhi;
    const T T1_temp = (params_.kt1 + params_.kt1l / leff + params_.kt2 * bias.vbs_eff) * TempRatio;
    const T T1 = T1_lpe + T1_temp;

    // BSIM4 threshold DIBL (manual 2.32–2.34)
    const Real eta0 = params_.dibl_coefficient(temp);
    const T eta_eff = bsim::positive_dibl<T>(eta0 + params_.etab * bias.vbs_eff);
    const T DIBL_Sft = eta_eff * theta0vb0 * bias.vds;

    // The threshold voltage of b4ld.c. VTH0 is signed as on the card
    // (negative for a PMOS); the threshold of the N-channel equations takes
    // TYPE * VTH0. Delt_vth holds the rolloff in length and in width.
    const T& sqrtPhis = bias.sqrt_phis;
    th.vth = params_.type * params_.vth0 + (params_.k1ox * sqrtPhis - params_.k1 * params_.sqrtPhi) * Lpe_Vb -
             params_.k2ox * bias.vbs_eff - Delt_vth + (params_.k3 + params_.k3b * bias.vbs_eff) * Vth_NarrowW +
             T1 - DIBL_Sft;

    // Abulk (b4ld.c): Abulk0 = 1 + T1_body * (A0 T5 + B0 / (Weff + B1)) with
    // T5 = Leff / (Leff + 2 sqrt(XJ Xdep)), and its slope in Vgsteff by AGS
    const T T1_body = 0.5 * params_.k1ox * Lpe_Vb / max(sqrtPhis, 0.01) + params_.k2ox - params_.k3b * Vth_NarrowW;
    const T T5_geom = leff / max(leff + 2.0 * sqrt(params_.xj * Xdep), 1e-20);
    const T T2_geom = params_.a0 * T5_geom + params_.b0 / std::max(weff + params_.b1, 1e-20);
    th.abulk_unlimited = 1.0 + T1_body * T2_geom;
    th.abulk_slope = -T1_body * (params_.ags * params_.a0 * (T5_geom * T5_geom * T5_geom));
    th.abulk0 = bsim::positive_bulk_charge<T>(th.abulk_unlimited);

    // Body-bias factor 1 / (1 + KETA Vbseff) of Abulk (BSIM4 manual,
    // eq. 5.1; the BSIM4 4.8.3 code, with its smooth form below
    // KETA Vbseff = -0.9)
    th.keta_factor = 1.0 / bsim::positive_above_tenth<T>(params_.keta * bias.vbs_eff);

    th.depletion_capacitance = depletion_capacitance(bias.phis);
    th.n = swing_factor(bias, th.depletion_capacitance, Theta0, temp);

    // Pocket-implant DITS, BSIM4 2.20–2.22. The logarithmic shift depends
    // on the subthreshold swing.
    if (params_.dvtp0 > 0.0) {
        const Real ratio = params_.dvtp0 / leff;
        const Real base = std::log1p(ratio);
        const T exponent = -params_.dvtp1 * bias.vds;
        // log(1 + ratio + ratio*exp(x)) = base + log(1 + exp(z)).
        // Only exponentiate a nonpositive argument, including for negative DVTP1.
        const T z = std::log(ratio) - base + exponent;
        const Real vt_pocket = bsim4_thermal_voltage(params_.tempmod == 2 || params_.tempmod == 3
                                                         ? params_.tnom : temp);
        th.vth += th.n * (vt_pocket * (base + max(z, 0.0) + log1p(exp(-abs(z)))));
    }
    if (pocket_amplitude_ != 0.0) {
        th.vth -= pocket_amplitude_ * tanh(params_.dvtp4 * bias.vds);
    }
    return th;
}

template <typename T>
void BSIM4Core::compute_saturation(const BSIM4BiasState<T>& bias, BSIM4ThresholdState<T>& th) const {
    const Real temp = th.temperature;
    const Real leff = dimensions_.length;
    compute_gate_overdrive(bias, th);
    const T& vgsteff = th.vgsteff;

    // Vdsat below takes Abulk with the KETA factor, as in b4ld.c
    const T Abulk = bsim::positive_bulk_charge<T>(th.abulk_unlimited + th.abulk_slope * vgsteff) * th.keta_factor;
    th.abulk = Abulk;

    th.ueff = compute_mobility(max(vgsteff, 0.0), th.vth, bias.vbs_eff, temp);
    th.vsat = params_.saturation_velocity(temp);

    // EsatL = 2 VSAT / ueff * Leff
    const T EsatL = 2.0 * th.vsat / max(th.ueff, 1e-6) * leff;
    th.esat_length = EsatL;

    // Vdsat (b4ld.c): the simple form where neither the series resistance nor
    // A1 and A2 count, else the root of a quadratic equation
    const T Lambda = bsim::saturation_lambda(params_.a1, params_.a2, vgsteff);
    const T Rds = compute_rds(vgsteff, bias.sqrt_phis, temp);
    const T Vgst2Vtm = vgsteff + 2.0 * bsim4_thermal_voltage(temp);
    if (abs(Rds) < 1e-9 && abs(Lambda - 1.0) < 1e-9) {
        const T T0 = 1.0 / (Abulk * EsatL + Vgst2Vtm);
        const T T3 = EsatL * Vgst2Vtm;
        th.vdsat = T3 * T0;
    } else {
        const T WVCoxRds = dimensions_.width * th.vsat * (params_.epsrox * eps0 / params_.toxe) * Rds;
        th.vdsat = bsim::saturation_voltage(Vgst2Vtm, Abulk, EsatL, WVCoxRds, Lambda);
    }
    th.vdsat = max(th.vdsat, 0.0);

    // The PVAG term, a factor of VADIBL and of Cclm
    if (EsatL > 1e-10) {
        th.pvag_term = bsim::positive_above_tenth<T>(params_.pvag / EsatL * vgsteff);
    }

    // VADIBL (b4ld.c). thetaRout takes the short-channel factor of DROUT
    // Leff / lt0 (b4temp.c), with the depletion width Xdep0 at Vbs = 0. It is
    // as large as MAX_EXP without DIBL.
    const Real lt0 = params_.factor1 * std::sqrt(params_.Xdep0);
    const Real thetaRout = params_.pdiblc1 * short_channel_factor(params_.drout * leff / std::max(lt0, 1e-10)) +
                           params_.pdiblc2;
    th.vadibl = kMaxExp;
    if (thetaRout > kMinExp) {
        const T body_factor = 1.0 / bsim::positive_above_tenth<T>(params_.pdiblcb * bias.vbs_eff);
        const T T0 = Vgst2Vtm * Abulk * th.vdsat;
        const T T1 = Vgst2Vtm + Abulk * th.vdsat;
        th.vadibl = (Vgst2Vtm - T0 / T1) / thetaRout * body_factor;
    }
    th.vadibl *= th.pvag_term;

    // BSIM4 5.39 and 5.48. Both output-resistance mechanisms use the
    // pocket factor at the effective gate overdrive and operating temperature.
    if (params_.fprout > 0.0) {
        th.pocket_factor = 1.0 / (1.0 + params_.fprout * std::sqrt(leff) / Vgst2Vtm);
    }
    if (params_.pdits > 0.0) {
        const T drain_exponent = params_.pditsd * bias.vds;
        const T drain_factor = exp(drain_exponent < 34.0 ? drain_exponent : 34.0);
        th.vadits = th.pocket_factor * (1.0 + (1.0 + params_.pditsl * leff) * drain_factor) / params_.pdits;
    }
}

template <typename T>
T BSIM4Core::depletion_capacitance(const T& phis) const {
    return sqrt(kBsim4Charge * kBsim4EpsSi * params_.ndep * 1.0e6 / (2.0 * max(phis, 1e-6)));
}

// The factor n of the subthreshold swing (BSIM4 4.8.3 b4ld.c)
template <typename T>
T BSIM4Core::swing_factor(const BSIM4BiasState<T>& bias, const T& depletion, const T& theta0, Real temperature) const {
    const Real coxe = guard_positive(params_.epsrox, 3.9) * eps0 / guard_positive(params_.toxe, 5e-10);
    const T coupling = params_.cdsc + params_.cdscb * bias.vbs_eff + params_.cdscd * bias.vds;
    return bsim::positive_above_half<T>(
        (params_.subthreshold_factor(temperature) * depletion + coupling * theta0 + params_.cit) / coxe);
}

Real BSIM4Core::overdrive_at_threshold(Real temperature) const {
    BSIM4BiasState<Real> bias;  // VGS = VTH, VDS = VBS = 0
    bias.phis = params_.phi;
    bias.sqrt_phis = params_.sqrtPhi;
    const Real theta0 = short_channel_factor<Real>(params_.dvt1 * dimensions_.length /
                                                   (params_.factor1 * std::sqrt(params_.Xdep0)));
    BSIM4ThresholdState<Real> th;
    th.temperature = temperature;
    th.n = swing_factor(bias, depletion_capacitance(bias.phis), theta0, temperature);
    compute_gate_overdrive(bias, th);
    return th.vgsteff;
}

// Vgsteff, the gate overdrive smoothed over the subthreshold region (BSIM4
// manual, eq. 3.7; BSIM4 4.8.3 b4ld.c): the quotient of a softplus of
// mstar Vgst / (n Vtm) and mstar + n Coxe / Cdep0 exp((Voff' - (1 - mstar) Vgst) / (n Vtm)),
// each with its exponent limited to +-EXP_THRESHOLD
template <typename T>
void BSIM4Core::compute_gate_overdrive(const BSIM4BiasState<T>& bias, BSIM4ThresholdState<T>& th) const {
    const Real Vtm = bsim4_thermal_voltage(th.temperature);
    const T& n = th.n;
    const T Vgst = bias.vgs_eff - th.vth;  // negative below the threshold
    const Real mstar = 0.5 + std::atan(params_.minv) / std::numbers::pi;
    const Real voffcbn = params_.current_overdrive_offset(th.temperature, dimensions_.length);
    const Real cdep0 = std::sqrt(kBsim4Charge * kBsim4EpsSi * params_.ndep * 1.0e6 / (2.0 * params_.phi));
    const Real coxe = guard_positive(params_.epsrox, 3.9) * eps0 / guard_positive(params_.toxe, 5e-10);
    const Real ratio = coxe / std::max(cdep0, 1e-12);
    const T nVtm = max(n * Vtm, 1e-12);

    const T T1 = mstar * Vgst;
    const T T2 = T1 / nVtm;
    T T10;
    if (T2 > kExpThreshold) {
        T10 = T1;
    } else if (T2 < -kExpThreshold) {
        T10 = n * (Vtm * std::log1p(kMinExp));
    } else {
        T10 = n * (Vtm * log1p(exp(T2)));
    }

    const T offset = (voffcbn - (1.0 - mstar) * Vgst) / nVtm;
    T T9;
    if (offset < -kExpThreshold) {
        T9 = mstar + ratio * kMinExp * n;
    } else if (offset > kExpThreshold) {
        T9 = mstar + ratio * std::exp(kExpThreshold) * n;
    } else {
        T9 = mstar + n * (ratio * exp(offset));
    }
    th.vgsteff = T10 / max(T9, 1e-12);
}

//--------------------------------------------------------------------------------------
// compute_coxeff_and_beta
// Extracted from compute_cdrain (Quantum-Corrected Gate Capacitance block).
// Reference: ngspice b4ld.c lines 1810-1827.
//--------------------------------------------------------------------------------------
template <typename T>
std::pair<T, T> BSIM4Core::compute_coxeff_and_beta(const T& vgsteff, const T& ueff) const {
    const Real weff = dimensions_.width;
    const Real leff = dimensions_.length;

    // Step 1: Calculate Tcen (carrier effective depth)
    const Real vtfbphi2 = params_.vtfbphi2;
    const Real tmp2 = 2.0e8 * guard_positive(params_.toxp, 5e-10);
    const T T0 = max((vgsteff + vtfbphi2) / tmp2, 1e-20);

    // Power law for density of states (DOS)
    // tmp3 = T0^(bdos * 0.7)
    const T tmp3 = exp(params_.bdos * 0.7 * log(T0));
    const T T1 = 1.0 + tmp3;
    const T Tcen = params_.ados * 1.9e-9 / T1;

    // Step 2: Calculate Coxeff (series capacitance model)
    // Coxeff = (epssub * coxp) / (epssub + coxp * Tcen)

    const Real epssub = kBsim4EpsSi;

    // FIX: Compute coxp from toxp/toxe if not explicitly set
    // Reference: ngspice b4temp.c lines 924-927
    // coxp = ε_ox / toxp (or toxe if toxp not set)
    Real coxp = params_.coxp;
    if (coxp <= 0.0) {
        const Real tox = (params_.toxp > 0.0) ? params_.toxp : params_.toxe;
        coxp = params_.epsrox * eps0 / guard_positive(tox, 1e-9);
    }
    const T Coxeff = epssub * coxp / max(epssub + coxp * Tcen, 1e-20);

    // Transconductance parameter beta (with Coxeff, not Cox)
    const T beta = ueff * Coxeff * weff / guard_positive(leff, 1e-9);

    return {Coxeff, beta};
}

//--------------------------------------------------------------------------------------
// compute_vascbe
// Extracted from compute_cdrain (Substrate Current Body Effect).
// Reference: ngspice b4ld.c lines 1992-2011.
//--------------------------------------------------------------------------------------
template <typename T>
T BSIM4Core::compute_vascbe(const T& vds, const T& Vdseff, Real leff) const {
    // Calculate litl = characteristic length (used in VASCBE calculation)
    // Formula: litl = sqrt(3 * eps_ox / eps_rox * xj * toxe)
    const Real litl_vascbe = params_.litl;  // BSIM4Params::compute_derived_params

    T VASCBE;
    const T diffVds_vascbe = vds - Vdseff;  // For VASCBE calculation only
    if ((params_.pscbe2 > 0.0) && (params_.pscbe1 >= 0.0)) {

        const Real EXP_THRESHOLD = 100.0;  // Same as ngspice MAX_EXP threshold

        if (diffVds_vascbe > params_.pscbe1 * litl_vascbe / EXP_THRESHOLD) {
            const T T0 = params_.pscbe1 * litl_vascbe / max(diffVds_vascbe, 1e-9);
            VASCBE = leff * exp(T0) / params_.pscbe2;
        } else {
            // When diffVds is very small, VASCBE becomes very large
            constexpr Real MAX_EXP = 2.688117142e+43;  // exp(100)
            VASCBE = MAX_EXP * leff / params_.pscbe2;
        }
    } else {
        // When pscbe1 or pscbe2 are not properly set, disable VASCBE
        constexpr Real MAX_EXP = 2.688117142e+43;
        VASCBE = MAX_EXP;
    }
    return VASCBE;
}

// The channel current, for T = Real or with its derivatives for
// T = core::Dual (BSIM4.8.3 User's Manual, chapters 5 and 6; b4ld.c). The
// output-resistance mechanisms multiply the channel
// conductance; the last step multiplies it by Vdseff.
template <typename T>
BSIM4ChannelCurrent<T> BSIM4Core::compute_cdrain(const BSIM4BiasState<T>& bias,
                                                 const BSIM4ThresholdState<T>& th) const {
    const Real temp = th.temperature;
    const Real Vt = bsim4_thermal_voltage(temp);
    const Real leff = dimensions_.length;
    const T& vgsteff = th.vgsteff;
    const T Vgst2Vtm = vgsteff + 2.0 * Vt;

    const T beta = compute_coxeff_and_beta(vgsteff, th.ueff).second;
    const T vdseff = effective_drain_voltage<T>(th.vdsat, bias.vds, params_.delta);

    // gche, the channel conductance [A/V]. The smoothed Vgsteff covers the
    // subthreshold, linear and saturation regions with one formula.
    const T fgche2 = 1.0 + vdseff / max(th.esat_length, 1e-9);
    const T fgche1 = vgsteff * (1.0 - 0.5 * th.abulk * vdseff / max(Vgst2Vtm, 1e-9));
    const T gche = beta * fgche1 / max(fgche2, 1e-9);


    // The internal series resistance (RDSMOD = 0)
    const T Rds = compute_rds(vgsteff, bias.sqrt_phis, temp);
    const T Idl = gche / max(1.0 + gche * Rds, 1e-9);

    // DIBL and drain-induced threshold shift
    const T diffVds = bias.vds - vdseff;
    T conductance = Idl * (1.0 + diffVds * (1.0 / th.vadibl));
    conductance *= 1.0 + diffVds * (1.0 / th.vadits);

    // Channel-length modulation: the factor 1 + ln(Va/Vasat)/Cclm with
    // Va = Vasat + Cclm diffVds (BSIM4 manual, eqs. 5.49 and 5.50)
    if (params_.pclm > 1e-10 && diffVds > 1e-10) {
        const T esat = 2.0 * th.vsat / max(th.ueff, 1e-9);
        const T Cclm = th.pocket_factor * th.pvag_term * (1.0 + Rds * Idl) *
                       (leff + th.vdsat / max(esat, 1e-9)) / (params_.pclm * params_.litl);
        const Real coxe = params_.epsrox * eps0 / params_.toxe;
        const T WVCoxRds = dimensions_.width * th.vsat * coxe * Rds;
        const T Lambda = max(bsim::saturation_lambda(params_.a1, params_.a2, vgsteff), 0.001);  // Prevent division by zero
        const T tmp4 = 1.0 - 0.5 * th.abulk * th.vdsat / max(Vgst2Vtm, 1e-12);
        const T T0_vasat = esat * leff + th.vdsat + 2.0 * (WVCoxRds * vgsteff) * tmp4;
        const T T1_vasat = 2.0 / Lambda - 1.0 + WVCoxRds * th.abulk;
        const T Vasat = T0_vasat / max(abs(T1_vasat), 1e-12);
        const T Va = Vasat + Cclm * diffVds;
        conductance *= 1.0 + log(max(Va / Vasat, 1.0 + 1e-9)) / max(Cclm, 1e-9);
    }

    // Substrate-current body effect
    conductance *= 1.0 + diffVds / max(compute_vascbe(bias.vds, vdseff, leff), 1e-9);

    // BSIM4 9.6. The single-finger channel conductance is available
    // before multiplication by Vdseff, including at zero drain bias.
    const T input_conductance = params_.has_intrinsic_gate_resistance() ?
        params_.xrcrg1 * (conductance + params_.xrcrg2 * beta * Vt) : T(0.0);
    return {max(conductance * vdseff, 0.0), conductance, vdseff, input_conductance};
}

template <typename T>
T BSIM4Core::compute_mobility(const T& vgt_eff, const T& vth, const T& vbs_eff, Real temperature) const {
    // BSIM4 4.8.3 sections 13.2 and 6. U0 is in m^2/Vs.
    const Real temp = guard_positive(temperature, params_.tnom);
    const Real t_ratio = temp / params_.tnom;
    const auto [ua, ub, uc, ud] = params_.mobility_coefficients(temp);
    const Real length_factor = 1.0 - params_.up * std::exp(-dimensions_.length / params_.lp);
    const Real u0temp = params_.u0 * length_factor * std::pow(t_ratio, params_.ute);

    // Modes 4 to 6 are modes 0 to 2 with the flat-band field offset in place of
    // the bias-dependent threshold (BSIM4 5.15).
    const int mode = params_.mobmod;
    const bool flat_band = mode >= 4;
    const Real toxe = guard_positive(params_.toxe, 5e-10);
    const T scattering_voltage = flat_band ? T(params_.vtfbphi1) : vth;
    const T smoothing = sqrt(scattering_voltage * scattering_voltage + 1e-4);
    const T oxide_factor = toxe / (vgt_eff + 2.0 * smoothing);
    const T coulomb = ud * oxide_factor * oxide_factor * scattering_voltage * scattering_voltage;

    // The degradation term T5 of each MOBMOD (MTRLMOD = 0)
    T t5;
    switch (mode) {
        case 1:
        case 5: {
            const T eeff = (vgt_eff + (flat_band ? T(params_.vtfbphi1) : 2.0 * vth)) / toxe;
            t5 = eeff * (ua + ub * eeff) * (1.0 + uc * vbs_eff) + coulomb;
            break;
        }
        case 2:
        case 6: {
            const T eeff = (vgt_eff + params_.vtfbphi1) / toxe;
            t5 = exp(params_.eu * log(eeff)) * (ua + uc * vbs_eff) + coulomb;
            break;
        }
        case 3: {
            // For gates of high permittivity: the field in MV/cm, and Coulomb
            // scattering that the channel's charge screens
            const T eeff = (vgt_eff + params_.vtfbphi1) * 1e-8 / (6.0 * toxe);
            const T screening = 0.5 + 0.5 * vgt_eff / overdrive_at_threshold(temp);
            t5 = exp(params_.eu * log(eeff)) * (ua + uc * vbs_eff) +
                 ud * exp(-params_.coulomb_exponent(temp) * log(screening));
            break;
        }
        default: {
            const T eeff = (vgt_eff + (flat_band ? T(params_.vtfbphi1) : 2.0 * vth)) / toxe;
            t5 = eeff * (ua + uc * vbs_eff + ub * eeff) + coulomb;
            break;
        }
    }
    return u0temp / bsim::positive_mobility_degradation(t5);
}

std::pair<Real, Real> BSIM4Core::compute_rds0(Real temperature) const {
    const Real rdsw = params_.transport_parameter(params_.rdsw, params_.prt, temperature);
    const Real minimum = params_.transport_parameter(params_.rdswmin, params_.prt, temperature);
    // BSIM4 5.17 uses the single finger's diffusion width in micrometres.
    const Real width_factor = std::pow(dimensions_.junction_width * 1e6, params_.wr);
    const Real rds0 = params_.rdsw < 0.0 ? 0.0 : rdsw / width_factor;
    const Real rdswmin = minimum / width_factor;
    return {std::max(rds0, 0.0), std::max(rdswmin, 0.0)};
}

/// Calculate Rds (bias-dependent drain-source resistance) [Ω]
/// Reference: ngspice b4ld.c lines 1313-1336
template <typename T>
T BSIM4Core::compute_rds(const T& vgsteff, const T& sqrtPhis, Real temperature) const {
    // If rdsmod == 1, disable Rds calculation
    if (params_.rdsmod == 1) {
        return 0.0;
    }

    const auto [rds0, rdswmin] = compute_rds0(temperature);

    // Gate-bias effect on rds
    const T T0 = 1.0 + params_.prwg * vgsteff;

    // Body effect on Rds: PRWB times the rise of sqrt(Phis) over its value at
    // Vbs = 0, sqrt(Phi) (BSIM4 4.8.3 b4ld.c), so that it vanishes at Vbs = 0
    const T T1 = params_.prwb * (sqrtPhis - params_.sqrtPhi);

    // Combined effect with smoothing
    const T T2 = 1.0 / T0 + T1;
    const T T3 = T2 + sqrt(T2 * T2 + 0.01);
    const Real T4 = rds0 * 0.5;

    // Final Rds with minimum value
    const T Rds = rdswmin + T3 * T4;

    // Ensure non-negative
    return max(Rds, 0.0);
}

}  // namespace kirimaspice::devices
