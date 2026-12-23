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
#include "kirimaspice/devices/device_evaluation_error.hpp"
#include "kirimaspice/core/device_utils.hpp"
#include "kirimaspice/core/dual.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <tuple>
#include <type_traits>
#include <utility>
#include <spdlog/spdlog.h>

/// The log prints the value of a number that carries derivatives.
template <std::size_t N>
struct fmt::formatter<kirimaspice::core::Dual<N>> : fmt::formatter<kirimaspice::Real> {
    auto format(const kirimaspice::core::Dual<N>& x, format_context& context) const {
        return formatter<kirimaspice::Real>::format(x.value, context);
    }
};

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
constexpr Real ni_cm = 1.45e10;            // Intrinsic concentration [cm^-3]

inline Real limit_exp(Real x) {
    return std::exp(std::clamp(x, -50.0, 50.0));
}

inline Real softplus(Real x, Real smooth) {
    if (smooth <= 0.0) {
        return std::max(x, 0.0);
    }
    Real scaled = std::clamp(x / smooth, -40.0, 40.0);
    return smooth * std::log1p(std::exp(scaled));
}

inline Real logistic(Real x, Real scale) {
    if (scale <= 0.0) {
        return x >= 0.0 ? 1.0 : 0.0;
    }
    Real scaled = std::clamp(x / scale, -40.0, 40.0);
    return 0.5 * (1.0 + std::tanh(scaled * 0.5));
}

template <typename T>
inline T guard_positive(const T& value, const std::type_identity_t<T>& fallback) {
    if (!std::isfinite(value_of(value)) || value_of(value) <= 0.0) {
        return fallback;
    }
    return value;
}

// EXP_THRESHOLD, MAX_EXP and MIN_EXP of the BSIM4 4.8.3 code
constexpr Real kExpThreshold = 34.0;
constexpr Real kMaxExp = 5.834617425e14;
constexpr Real kMinExp = 1.713908431e-15;

/// v where it is positive and about 0 where it is negative, with a transition
/// of the width of scale.
template <typename T>
T smooth_positive(const T& v, const T& scale) {
    const T ratio = v / scale;
    return ratio > kExpThreshold ? v : scale * log1p(exp(max(ratio, T(-kExpThreshold))));
}

/// The flat-band voltage vfb, limited smoothly to the gate-to-bulk voltage vgb
/// (Vfbeff of b4ld.c).
template <typename T>
T effective_flat_band(Real vfb, const T& vgb) {
    const T margin = vfb - vgb - 0.02;
    return vfb - 0.5 * (margin + sqrt(margin * margin + 0.08 * std::abs(vfb)));
}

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

// Charge partition for the normalized device, ordered G, D, S, B.
// The effective drain bias and the bulk field charge come from the selected
// capacitance model (BSIM4 4.8.3 sections 7.4.1 through 7.4.3). The oxide
// capacitance c depends on the bias in the last of them.
template <typename T, typename C>
std::array<T, 4> inversion_charges(T drive, T vd, T abulk, C c, T field_charge,
                                   Real xpart, Real mean_offset = 1e-20) {
    const T drop = abulk * vd;
    const T mean = drive - 0.5 * drop + mean_offset;
    const T shape = 0.5 - drop / (12.0 * mean);
    const T channel = c * (drive - drop * shape);
    const T bulk = c * (1.0 - abulk) * vd * shape - field_charge;

    T source;
    if (xpart < 0.5) {  // 40/60 partition at saturation
        const T moment = drive * (drive * (drive - 4.0 * drop / 3.0) +
                            2.0 * drop * drop / 3.0) - 2.0 * drop * drop * drop / 15.0;
        source = -0.5 * c * moment / (mean * mean);
    } else if (xpart > 0.5) {
        source = -c * (0.5 * drive + 0.25 * drop - drop * drop / (24.0 * mean));
    } else {
        source = -0.5 * channel;
    }
    const T drain = -channel - source;
    return {channel - bulk, drain, source, bulk};
}

// The gate voltage less the voltage across the depleted layer of the
// poly-silicon gate (BSIM4 4.8.3, BSIM4polyDepletion of b4ld.c). vgs counts
// from the source or, for GISL, from the drain, in the device's own polarity.
// A smooth limit keeps the voltage of the layer below 1.12 V, the band gap.
template <typename T>
T effective_gate_voltage(const BSIM4Params& p, const T& vgs) {
    if (!(p.ngate > 1e18 && p.ngate < 1e25) || vgs <= p.poly_onset) return vgs;
    const Real coxe = p.epsrox * eps0 / p.toxe;
    const Real scale = 1e6 * qElectron * kBsim4EpsSi * p.ngate / (coxe * coxe);  // [V]
    const T excess = vgs - p.poly_onset;
    const T oxide = 2.0 * excess / (1.0 + sqrt(1.0 + 2.0 * excess / scale));
    const T margin = 1.12 - 0.5 * oxide * oxide / scale - 0.05;
    return vgs - (1.12 - 0.5 * (margin + sqrt(margin * margin + 0.224)));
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
    // Compute derived parameters from basic parameters at nominal temperature
    params_.compute_derived_params(params_.tnom);
}

Real BSIM4Core::unified_flicker_power(const BSIM4BiasState<Real>& bias, const BSIM4ThresholdState<Real>& th,
                                      const BSIM4ChannelCurrent<Real>& current, Real noise_length) const {
    // BSIM4 10.2-10.8, evaluated at 1 Hz. Currents and widths include
    // every finger of one device, before the parallel and noise multipliers.
    const Real length = dimensions_.length;
    const Real fingers = std::max(params_.nf, 1.0);
    const Real width = fingers * dimensions_.width;
    const Real ids = fingers * current.ids_conductance * current.vdseff;
    if (!(ids > 0.0 && params_.noia > 0.0 && params_.mult_fn > 0.0)) return 0.0;

    constexpr Real boltzmann = 1.380649e-23;
    const Real kt = boltzmann * th.temperature;
    const Real vt = bsim4_thermal_voltage(th.temperature);
    const Real cox = params_.epsrox * eps0 / params_.toxe;
    const Real nstar = vt * (cox + th.depletion_capacitance + params_.cit) / qElectron;
    const Real n0 = cox * th.vgsteff / qElectron;
    const Real change = n0 * th.abulk * current.vdseff / (th.vgsteff + 2.0 * vt);
    const Real nl = n0 - change;
    const Real drain_density = nl + nstar;
    const Real integrated_traps = params_.noia * std::log1p(change / drain_density) +
                                  change * (params_.noib + 0.5 * params_.noic * (n0 + nl));
    const Real length_factor = 1e10 * noise_length * noise_length;
    Real inversion = kt * qElectron * qElectron * th.ueff * ids /
                     (cox * length_factor * noise_bulk_charge(th)) * integrated_traps;
    if (params_.em > 0.0 && params_.litl > 0.0) {
        const Real field = (bias.vds - current.vdseff) / params_.litl + params_.em;
        const Real field_ratio = field / (th.esat_length / length);
        if (field_ratio > 1.0) {
            const Real shortening = params_.litl * std::log(field_ratio);
            const Real drain_traps = params_.noia + nl * (params_.noib + nl * params_.noic);
            inversion += kt * ids * ids * shortening * drain_traps /
                         (width * length_factor * drain_density * drain_density);
        }
    }
    const Real weak = kt * params_.noia * ids * ids / (1e10 * width * length * nstar * nstar);
    if (!(inversion > 0.0 && weak > 0.0)) return 0.0;
    // The harmonic combination avoids multiplying very small spectra.
    const Real lower = std::min(inversion, weak);
    return params_.parallel_copies() * params_.mult_fn * lower / (1.0 + lower / std::max(inversion, weak));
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
    const Real vd = compute_vdseff(vgsteff / abulk, bias.vds, 0.02);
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
    // Thread-safety: Lock mutex to prevent concurrent modification of params_
    // This is necessary because evaluate() modifies the mutable params_ member
    // during temperature-dependent calculations (compute_derived_params).
    // Each BSIM4 device has its own BSIM4Core, so this lock only serializes
    // calls within a single device instance, not across different devices.
    std::lock_guard<std::mutex> lock(evaluate_mutex_);

    // CRITICAL FIX: Create a LOCAL copy of params for this specific temperature
    // This prevents multiple evaluate() calls at different temperatures from interfering
    // The temperature dependence chain: T → Vt → phi → Xdep → lt1 → Theta0 → Delt_vth → Vth

    // DEBUG: Log phi before save
    spdlog::debug("[evaluate call {}] BEFORE save: phi={:.6e}, sqrtPhi={:.6e}, Xdep0={:.6e}",
                 eval_call_count_, params_.phi, params_.sqrtPhi, params_.Xdep0);

    // Validate the requested temperature before changing the material parameters.
    if (params_.uses_nondefault_temperature_model()) params_.saturation_velocity(temperature);
    const Real noise_length = dimensions_.length - 2.0 * params_.lintnoi;
    if (noise && params_.fnoimod == 1 && !(noise_length > 0.0)) {
        throw DeviceEvaluationError("BSIM4 effective flicker-noise length must be positive");
    }
    BSIM4Params saved_params = params_;  // Save original params

    // CRITICAL: Store nominal-temperature values for Vth calculation
    // The k1ox term and V0 (in Delt_vth) need NOMINAL temperature references, not operating temperature values
    const Real sqrtPhi_nom = params_.sqrtPhi;  // For k1ox body effect term
    const Real vbi_nom = params_.vbi;          // For V0 = vbi - phi in Delt_vth
    const Real phi_nom = params_.phi;          // For V0 = vbi - phi in Delt_vth
    const bool tunnelling = params_.computes_gate_tunnelling();
    const Real flat_band_nom = tunnelling ? zero_bias_flat_band(temperature) : 0.0;

    spdlog::debug("[evaluate call {}] AFTER save: saved phi={:.6e}, sqrtPhi={:.6e}, vbi={:.6e}, Xdep0={:.6e}",
                 eval_call_count_, saved_params.phi, saved_params.sqrtPhi, saved_params.vbi, saved_params.Xdep0);
    spdlog::debug("[evaluate call {}] Nominal values for Vth calculation:", eval_call_count_);
    spdlog::debug("  sqrtPhi_nom = {:.6e} (for k1ox term)", sqrtPhi_nom);
    spdlog::debug("  vbi_nom     = {:.6e} (for V0 in Delt_vth)", vbi_nom);
    spdlog::debug("  phi_nom     = {:.6e} (for V0 in Delt_vth)", phi_nom);
    spdlog::debug("  V0_nom      = vbi_nom - phi_nom = {:.6e} V", vbi_nom - phi_nom);

    params_.compute_derived_params(temperature);  // Compute temp-dependent params on mutable member

    spdlog::debug("[evaluate call {}] AFTER compute_derived (T={:.2f}K): phi={:.6e}, sqrtPhi={:.6e}, Xdep0={:.6e}",
                 eval_call_count_, temperature, params_.phi, params_.sqrtPhi, params_.Xdep0);

    const Real mult_current = params_.parallel_copies() *
                              std::max(params_.nf, 1.0) *
                              params_.channel_current_factor();

    // The channel at gate, drain and bulk voltages relative to the source.
    // compute_bias swaps drain and source when Vds < 0, so the current
    // then changes sign.
    auto channel_at = [&]<typename T>(const T& g, const T& d, const T& b) {
        const auto bias = compute_bias<T>(g, d, 0.0, b, temperature);
        const auto th = compute_threshold(bias, temperature, theta0vb0, sqrtPhi_nom, vbi_nom, phi_nom);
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
            const auto gate = gate_tunnelling(channel, flat_band_nom, temperature);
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
            const auto gate = gate_tunnelling(channel, flat_band_nom, temperature);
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

    // Restore original params to prevent interference between multiple evaluate() calls
    params_ = saved_params;

    spdlog::debug("[evaluate call {}] AFTER restore: phi={:.6e}, sqrtPhi={:.6e}, Xdep0={:.6e}",
                 eval_call_count_, params_.phi, params_.sqrtPhi, params_.Xdep0);
    spdlog::debug("[evaluate call {}] Returning: vth={:.6e} V, vdsat={:.6e} V\n",
                 eval_call_count_, op.vth, op.vdsat);
    eval_call_count_++;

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
    const Real k = p.k1ox;
    const T depletion = k == 0.0 ? T(0.0) : depleted < 0.0 ? -depleted :
                        k * (sqrt(0.25 * k * k + depleted) - 0.5 * k);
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
    const auto bias = compute_bias(v[0], v[1], v[2], v[3], temperature);
    // Vbs,CV follows the terminal voltage in reverse bias.
    const T arg = bias.vgs_eff - (bias.vbs < 0.0 ? bias.vbs : p.phi - bias.phis) - p.vfbcv;
    const T body = p.k1ox * bias.sqrt_phis;
    const T drive = bias.vgs_eff - (p.vfbcv + p.phi + body);
    auto forward = [&]() -> std::array<T, 4> {
        if (arg <= 0.0 || drive <= 0.0) {  // accumulation or depletion
            const Real half_k = 0.5 * p.k1ox;
            const T gate = oxide_cap * (arg <= 0.0 ? arg : p.k1ox * (sqrt(half_k * half_k + arg) - half_k));
            return {gate, T(0.0), T(0.0), -gate};
        }
        const auto th = compute_threshold(bias, temperature, theta0vb0, p.sqrtPhi, p.vbi, p.phi);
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
    std::lock_guard<std::mutex> lock(evaluate_mutex_);
    if (jacobian) *jacobian = {};
    const auto& p = params_;  // nominal material parameters; Vtm and Vth use operating T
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
        const auto bias = compute_bias(v[0], v[1], v[2], v[3], temperature);
        const auto th = compute_threshold(bias, temperature, theta0vb0, p.sqrtPhi, p.vbi, p.phi);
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
        const Real k = p.k1ox;
        if (use_centroid) {
            // Accumulation and depletion share the field-dependent Debye centroid.
            const T field = (vgb - vfb) / (1e8 * p.toxp);
            const T depth = debye * exp(clamp(acde * field, -34.0, 34.0));
            const Real link = 1e-3 * p.toxp;
            const T separation = debye - depth - link;
            // Rationalized smaller root avoids cancellation in accumulation.
            const T centroid = 2.0 * debye * depth /
                (debye + depth + link + sqrt(separation * separation + 4.0 * link * debye));
            cacc = area * p.coxp / (1.0 + p.coxp * centroid / p.epssub);

            // Inversion centroid and gate-bias-dependent surface potential.
            const Real body_factor = k > 0.0 ? k : 0.5;
            const T dphi = vt * log1p((2.0 * body_factor * p.sqrtPhi + vgst) * vgst /
                                              (guard_positive(p.moin, 15.0) * vt * body_factor * body_factor));
            const T diff = vgst - dphi - 0.001;
            drive = 0.5 * (diff + sqrt(diff * diff + 0.004 * vgst));
            c = area * compute_coxeff_and_beta(vgst, T(0.0)).first;
        }
        const T vfbeff = effective_flat_band(vfb, vgb);
        const T dep = vgb - vfbeff - vgst;
        const T depletion = k == 0.0 ? T(0.0) : dep < 0.0 ? dep :
                            k * (sqrt(0.25 * k * k + dep) - 0.5 * k);
        const T field_charge = cacc * (vfbeff - vfb + depletion);

        const T vd = compute_vdseff(drive / abulk, bias.vds, 0.02);
        return physical_charges(inversion_charges(drive, vd, abulk, c, field_charge, p.xpart),
                                bias.reverse_mode, polarity_);
    };

    return charges_with_jacobian(charge, voltages, jacobian);
}

BSIM4Capacitances BSIM4Core::compute_capacitances(Real vg, Real vd, Real vs, Real vb,
                                                  Real vth, Real temperature) const {
    std::lock_guard<std::mutex> lock(evaluate_mutex_);

    // Effective dimensions, as the current takes them: NF fingers of Weff
    const Real weff = std::max(params_.nf, 1.0) * dimensions_.width;
    const Real leff = dimensions_.length;

    Real cgs = 0.0, cgd = 0.0, cgb = 0.0;
    if ((params_.capmod < 0 || params_.capmod > 2) && params_.xpart >= 0.0) {
        const auto bias = compute_bias(vg, vd, vs, vb, temperature);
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
BSIM4BiasState<T> BSIM4Core::compute_bias(const T& vg, const T& vd, const T& vs, const T& vb,
                                          Real temperature) const {
    (void)temperature; // unused for now; bias uses temperature-independent params
    BSIM4BiasState<T> bias;
    const Real type = polarity_;

    // Drain-Source Swapping for Vds < 0 (ngspice b4ld.c compatible)
    // BSIM4 model assumes Vds >= 0; if Vds < 0, swap drain and source terminals
    T vd_eff = vd;
    T vs_eff = vs;
    const T vds_original = type * (vd - vs);

    if (vds_original < 0.0) {
        // Reverse mode: swap drain and source node voltages
        std::swap(vd_eff, vs_eff);
        bias.reverse_mode = true;
        spdlog::trace("BSIM4: Reverse mode activated (Vds={:.6f}V < 0), swapping D/S", vds_original);
    } else {
        bias.reverse_mode = false;
    }

    // Calculate terminal voltages with swapped terminals if needed
    bias.vgs = type * (vg - vs_eff);
    bias.vgd = type * (vg - vd_eff);
    bias.vds = type * (vd_eff - vs_eff);  // Now always >= 0
    bias.vbs = type * (vb - vs_eff);
    bias.vdb = type * (vd_eff - vb);

    bias.vgs_eff = effective_gate_voltage(params_, bias.vgs);

    // ===================================================================
    // DEBUG: Trace vbs → vbs_eff transformation for large body bias (M3)
    // ===================================================================
    const bool debug_vbs = (bias.vbs < -1.5 && vbs_debug_count_ < 5);  // Target M3 device
    if (debug_vbs) {
        spdlog::debug("=== compute_bias() call {} - vbs_eff transformation (M3) ===", vbs_debug_count_);
        spdlog::debug("  Input vbs (after clamp)   = {:+.6e} V", bias.vbs);
        spdlog::debug("  params_.vbsc              = {:+.6e} V", params_.vbsc);
        spdlog::debug("  params_.phi               = {:+.6e} V", params_.phi);
    }

    // vbsc smoothing: only apply if vbsc is non-zero (ngspice b4ld.c pattern)
    // When vbsc = 0 (default), skip smoothing and use vbs directly to avoid
    // the multiplication-by-zero bug: vbs_eff = vbsc * (1 + T2) = 0
    const Real vbsc = params_.vbsc;
    if (std::abs(vbsc) > 1e-10) {
        // vbsc smoothing is active
        const T T0 = bias.vbs - vbsc - 0.001;
        const T T1 = sqrt(T0 * T0 - 0.004 * vbsc);
        if (T0 >= 0.0) {
            bias.vbs_eff = vbsc + 0.5 * (T0 + T1);
            if (debug_vbs) {
                spdlog::debug("  [Stage 1: vbsc smoothing ACTIVE, T0 >= 0 branch]");
                spdlog::debug("    T0 = vbs - vbsc - 0.001  = {:+.6e}", T0);
                spdlog::debug("    T1 = sqrt(T0^2 - 0.004*vbsc) = {:+.6e}", T1);
                spdlog::debug("    vbs_eff = vbsc + 0.5*(T0+T1) = {:+.6e} V", bias.vbs_eff);
            }
        } else {
            const T T2 = -0.002 / (T1 - T0);
            bias.vbs_eff = vbsc * (1.0 + T2);
            if (debug_vbs) {
                spdlog::debug("  [Stage 1: vbsc smoothing ACTIVE, T0 < 0 branch]");
                spdlog::debug("    T0 = vbs - vbsc - 0.001  = {:+.6e}", T0);
                spdlog::debug("    T1 = sqrt(T0^2 - 0.004*vbsc) = {:+.6e}", T1);
                spdlog::debug("    T2 = -0.002 / (T1 - T0)  = {:+.6e}", T2);
                spdlog::debug("    vbs_eff = vbsc * (1 + T2) = {:+.6e} V", bias.vbs_eff);
            }
        }
    } else {
        // vbsc = 0: skip smoothing, use vbs directly
        bias.vbs_eff = bias.vbs;
        if (debug_vbs) {
            spdlog::debug("  [Stage 1: vbsc smoothing SKIPPED (vbsc ≈ 0)]");
            spdlog::debug("    vbs_eff = vbs = {:+.6e} V (no smoothing)", bias.vbs_eff);
        }
    }

    // CRITICAL FIX: Calculate phi at OPERATING temperature for bias.phis
    // NOTE: params_.phi is at NOMINAL temperature (for V0_nom in Delt_vth)
    //       but bias.phis needs OPERATING temperature phi
    // Formula: phi = Vt * ln(ndep/ni) + phin + 0.4
    // BSIM4 ngspice-compatible: Use phi from params_ (calculated at tnom in compute_derived_params)
    // DO NOT recalculate phi at operating temperature (causes excessive temperature dependence)
    // Reference: ngspice b4ld.c:1054 "Phis = pParam->BSIM4phi - Vbseff"
    const Real T9 = 0.95 * params_.phi;
    const T T0_corr = T9 - bias.vbs_eff - 0.001;
    const T T1_corr = sqrt(T0_corr * T0_corr + 0.004 * T9);
    const T vbs_eff_stage1 = bias.vbs_eff;  // Save for debug
    bias.vbs_eff = T9 - 0.5 * (T0_corr + T1_corr);

    if (debug_vbs) {
        spdlog::debug("  [Stage 2: phi smoothing]");
        spdlog::debug("    params_.phi (at tnom, ngspice-compatible) = {:+.6e} V", params_.phi);
        spdlog::debug("    T9 = 0.95 * params_.phi  = {:+.6e}", T9);
        spdlog::debug("    T0_corr = T9 - vbs_eff_stage1 - 0.001 = {:+.6e}", T0_corr);
        spdlog::debug("    T1_corr = sqrt(T0_corr^2 + 0.004*T9) = {:+.6e}", T1_corr);
        spdlog::debug("    vbs_eff_stage1 (after stage 1) = {:+.6e} V", vbs_eff_stage1);
        spdlog::debug("    vbs_eff_final = T9 - 0.5*(T0_corr+T1_corr) = {:+.6e} V", bias.vbs_eff);
    }

    bias.phis = params_.phi - bias.vbs_eff;
    bias.sqrt_phis = sqrt(max(bias.phis, 1e-6));

    if (debug_vbs) {
        spdlog::debug("  [Final results]");
        spdlog::debug("    phis = params_.phi - vbs_eff = {:+.6e} V", bias.phis);
        spdlog::debug("    sqrt_phis                    = {:+.6e}", bias.sqrt_phis);
        spdlog::debug("=== End compute_bias() call {} ===\n", vbs_debug_count_);
        vbs_debug_count_++;
    }
    return bias;
}

template <typename T>
BSIM4ThresholdState<T> BSIM4Core::compute_threshold(const BSIM4BiasState<T>& bias,
                                                    Real temperature, Real theta0vb0,
                                                    Real sqrtPhi_nom, Real vbi_nom, Real phi_nom) const {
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
        const T x = body_coefficient * bias.vbs_eff;
        const T factor = x >= -0.5 ? 1.0 + x : (1.0 + 3.0 * x) / (3.0 + 8.0 * x);
        const T length = params_.factor1 * sqrt_xdep * factor;
        if (length <= 0.0) return 0.0;
        return short_channel_factor<T>(numerator / length);
    };
    const T Theta0 = rolloff(params_.dvt1 * leff, params_.dvt2);
    T shift_factor = params_.dvt0 * Theta0;
    if (params_.dvt0w != 0.0) {
        shift_factor += params_.dvt0w * rolloff(params_.dvt1w * weff * leff, params_.dvt2w);
    }
    const Real V0_nom = vbi_nom - phi_nom;
    const T Delt_vth = shift_factor * V0_nom;
    if (debug_delt_count_ < 3) {
        spdlog::debug("BSIM4 threshold rolloff: Vbseff={:.6e}, Xdep={:.6e}, Theta0={:.6e}, shift={:.6e} V",
                      bias.vbs_eff, Xdep, Theta0, Delt_vth);
        debug_delt_count_++;
    }

    // CRITICAL FIX: Use phi_nom (nominal temperature) not params_.phi (operating temperature)
    // ngspice b4ld.c uses pParam->BSIM4phi which is calculated at NOMINAL temperature
    // See ngspice b4temp.c line 1298: pParam->BSIM4phi = Vtm0 * log(ndep/ni) + phin + 0.4
    const Real Vth_NarrowW = params_.toxe * phi_nom / (weff + params_.w0);

    // Calculate Lpe_Vb factor (lateral non-uniform doping at body bias)
    // From ngspice b4ld.c line 1119:
    //   Lpe_Vb = sqrt(1.0 + pParam->BSIM4lpeb / Leff);
    const Real Lpe_Vb = std::sqrt(1.0 + params_.lpeb / leff);

    // Calculate T1 term (length-dependent correction)
    // From ngspice b4ld.c lines 1100-1103:
    //   T0 = sqrt(1.0 + pParam->BSIM4lpe0 / Leff);
    //   T1 = pParam->BSIM4k1ox * (T0 - 1.0) * pParam->BSIM4sqrtPhi
    //      + (pParam->BSIM4kt1 + pParam->BSIM4kt1l / Leff + pParam->BSIM4kt2 * Vbseff) * TempRatio;
    const Real T0_lpe = std::sqrt(1.0 + params_.lpe0 / leff);
    const Real TempRatio = (temp - params_.tnom) / params_.tnom;
    const Real T1_lpe = params_.k1ox * (T0_lpe - 1.0) * params_.sqrtPhi;
    const T T1_temp = (params_.kt1 + params_.kt1l / leff + params_.kt2 * bias.vbs_eff) * TempRatio;
    const T T1 = T1_lpe + T1_temp;

    // BSIM4 threshold DIBL (manual 2.32–2.34). The low-eta continuation
    // measured in ngspice-47 meets the linear branch with unit slope.
    const Real eta0 = params_.dibl_coefficient(temp);
    const T eta = eta0 + params_.etab * bias.vbs_eff;
    const T eta_eff = eta < 1e-4 ? (2e-4 - eta) / (3.0 - 2e4 * eta) : eta;
    const T DIBL_Sft = eta_eff * theta0vb0 * bias.vds;

    // VTH0 is signed as on the card (negative for a PMOS); the threshold of
    // the N-channel equations takes TYPE * VTH0 (BSIM4 4.8.3 b4ld.c)
    Real term_vth0 = params_.type * params_.vth0;
    // Use k1ox and Lpe_Vb instead of simple k1
    // ngspice formula: (k1ox * sqrtPhis - k1 * sqrtPhi) * Lpe_Vb
    // CRITICAL FIX: Use sqrtPhi_nom (nominal temperature value) NOT params_.sqrtPhi (operating temperature value)
    // The k1ox term requires the DIFFERENCE between bias-dependent sqrtPhis and nominal-temperature sqrtPhi_nom
    const T sqrtPhis = bias.sqrt_phis;  // Bias-dependent surface potential (operating temperature)
    T term_k1 = (params_.k1ox * sqrtPhis - params_.k1 * sqrtPhi_nom) * Lpe_Vb;
    T term_k2 = -params_.k2ox * bias.vbs_eff;  // Changed from k2 to k2ox with minus sign
    T term_delt = -Delt_vth;
    T term_k3 = (params_.k3 + params_.k3b * bias.vbs_eff) * Vth_NarrowW;
    T term_T1 = T1;
    T term_dibl_sft = -DIBL_Sft;

    if (vth_debug_count_ < 60) {  // Log first 60 calls to capture convergence
        spdlog::debug("==== BSIM4 compute_threshold DEBUG [call {}] ====", vth_debug_count_);
        spdlog::debug("  Input:  vgs_eff={:.6f} V, vds={:.6f} V, vbs_eff={:.6f} V", bias.vgs_eff, bias.vds, bias.vbs_eff);
        spdlog::debug("  Temperature: {:.6f} K ({:.2f}°C), Tnom: {:.6f} K, TempRatio: {:.6f}",
                     temp, temp - 273.15, params_.tnom, TempRatio);
        spdlog::debug("  Vth components:");
        spdlog::debug("    vth0      = {:+.6e} V", term_vth0);
        spdlog::debug("    k1ox term = {:+.6e} V (k1ox={:.3f}, Lpe_Vb={:.3f})", term_k1, params_.k1ox, Lpe_Vb);
        spdlog::debug("      sqrtPhis (bias-dep) = {:.6f}, sqrtPhi_nom (nominal) = {:.6f}, diff = {:.6f}",
                     sqrtPhis, sqrtPhi_nom, sqrtPhis - sqrtPhi_nom);
        spdlog::debug("      [For comparison: params_.sqrtPhi (operating T) = {:.6f}]", params_.sqrtPhi);
        spdlog::debug("      (k1ox * sqrtPhis - k1 * sqrtPhi_nom) = ({:.3f} * {:.6f} - {:.3f} * {:.6f}) = {:.6f}",
                     params_.k1ox, sqrtPhis, params_.k1, sqrtPhi_nom,
                     params_.k1ox * sqrtPhis - params_.k1 * sqrtPhi_nom);
        spdlog::debug("    k2ox term = {:+.6e} V (k2ox={:.3f}, vbs_eff={:.6f})", term_k2, params_.k2ox, bias.vbs_eff);
        spdlog::debug("    -Delt_vth = {:+.6e} V (dvt0={:.3e}, Theta0={:.6e})", term_delt, params_.dvt0, Theta0);
        spdlog::debug("    k3 term   = {:+.6e} V", term_k3);
        spdlog::debug("    T1 (lpe+temp) = {:+.6e} V (lpe0={:.3e})", term_T1, params_.lpe0);
        spdlog::debug("      T1_lpe  = {:+.6e} V", T1_lpe);
        spdlog::debug("      T1_temp = {:+.6e} V", T1_temp);
        spdlog::debug("    -DIBL_Sft = {:+.6e} V (eta0={:.3e}, theta0vb0={:.3e}, vds={:.6f})",
                     term_dibl_sft, eta0, theta0vb0, bias.vds);
        vth_debug_count_++;
    }

    // Complete BSIM4.8.3 Vth formula
    // From ngspice b4ld.c lines 1121-1124:
    //   Vth = vth0 + (k1ox * sqrtPhis - k1 * sqrtPhi) * Lpe_Vb
    //         - k2ox * Vbseff - Delt_vth - T2
    //         + (k3 + k3b * Vbseff) * Vth_NarrowW
    //         + T1 - DIBL_Sft;
    // Delt_vth above includes both length and narrow-width rolloff.
    th.vth = term_vth0 + term_k1 + term_k2 + term_delt + term_k3 + term_T1 + term_dibl_sft;

    // DEBUG: Print final Vth (continue from vth_debug_count_)
    // TEMPORARY: Use warning for investigation
    if (vth_final_count_ < 5) {
        spdlog::debug("  FINAL Vth = {:+.6e} V (for mobility calc: e_eff = T0/toxe)", th.vth);
        vth_final_count_++;
    }

    // ===================================================================
    // Compute Abulk (bulk charge effect factor) - ngspice b4ld.c compatible
    // Reference: ngspice b4ld.c lines 1200-1240
    // ===================================================================
    // ngspice formula:
    //   T9 = 0.5 * k1ox * Lpe_Vb / sqrtPhis
    //   T1 = T9 + k2ox - k3b * Vth_NarrowW
    //   T9 = sqrt(xj * Xdep)
    //   tmp1 = Leff + 2.0 * T9
    //   T5 = Leff / tmp1
    //   tmp2 = a0 * T5
    //   tmp3 = weff + b1
    //   tmp4 = b0 / tmp3
    //   T2 = tmp2 + tmp4
    //   Abulk0 = 1.0 + T1 * T2

    // Calculate Lpe_Vb (lateral non-uniform doping factor)
    const Real Lpe_Vb_abulk = std::sqrt(1.0 + params_.lpeb / leff);

    // T1: Body effect contribution (k1ox/sqrtPhis + k2ox - k3b*Vth_NarrowW)
    const T sqrtPhis_safe = max(sqrtPhis, 0.01);
    const T T9_k1 = 0.5 * params_.k1ox * Lpe_Vb_abulk / sqrtPhis_safe;
    const T T1_body = T9_k1 + params_.k2ox - params_.k3b * Vth_NarrowW;

    // T2: Geometry factor (a0*T5 + b0/(weff+b1))
    const T T9_geom = sqrt(params_.xj * Xdep);
    const T tmp1_geom = leff + 2.0 * T9_geom;
    const T T5_geom = leff / max(tmp1_geom, 1e-20);
    const T tmp2_a0 = params_.a0 * T5_geom;
    const Real tmp3_w = weff + params_.b1;
    const Real tmp4_b0 = params_.b0 / std::max(tmp3_w, 1e-20);
    const T T2_geom = tmp2_a0 + tmp4_b0;

    // Abulk0 = 1 + T1 * T2
    const T Abulk0 = 1.0 + T1_body * T2_geom;

    // AGS gate-bias modulation - ngspice b4ld.c formula:
    // T7 = T5^3, T8 = ags * a0 * T7, dAbulk_dVg = -T1 * T8
    // Abulk = Abulk0 + dAbulk_dVg * Vgsteff, of Abulk0 before its limit
    const T T6_geom = T5_geom * T5_geom;
    const T T7_geom = T5_geom * T6_geom;  // T5^3
    const T T8_ags = params_.ags * params_.a0 * T7_geom;
    const T dAbulk_dVg = -T1_body * T8_ags;

    // Subthreshold slope factor n with CDSC/CDSCB/CDSCD (ngspice b4ld.c)
    const Real epsilon_ox = guard_positive(params_.epsrox, 3.9) * eps0;
    const Real Cox_phys = epsilon_ox / guard_positive(params_.toxe, 5e-10);
    const Real epssub = kBsim4EpsSi;
    const T cdep0 = sqrt(kBsim4Charge * epssub * params_.ndep * 1.0e6 / (2.0 * max(bias.phis, 1e-6)));
    // ngspice b4ld.c: tmp1 = epssub / Xdep (no cit here)
    // cit is added only once in tmp4, not in tmp1
    th.depletion_capacitance = cdep0;
    const T tmp1_n = cdep0;  // Bug fix: removed + params_.cit
    const Real nfactor = params_.subthreshold_factor(temp);
    const T tmp2_n = nfactor * tmp1_n;
    const T tmp3_n = params_.cdsc + params_.cdscb * bias.vbs_eff + params_.cdscd * bias.vds;
    const T tmp4_n = (tmp2_n + tmp3_n * Theta0 + params_.cit) / Cox_phys;
    th.n = tmp4_n >= -0.5 ? 1.0 + tmp4_n : (1.0 + 3.0 * tmp4_n) / (3.0 + 8.0 * tmp4_n);

    // DEBUG: n calculation breakdown
    if (n_debug_count_ < 5) {
        spdlog::debug("n calculation [debug {}]:", n_debug_count_);
        spdlog::debug("  cdep0     = {:.6e}", cdep0);
        spdlog::debug("  tmp1_n    = cdep0 = {:.6e}", tmp1_n);
        spdlog::debug("  tmp2_n    = nfactor * tmp1_n = {:.3e} * {:.6e} = {:.6e}",
                     nfactor, tmp1_n, tmp2_n);
        spdlog::debug("  tmp3_n    = cdsc + cdscb*Vbs + cdscd*Vds = {:.6e}", tmp3_n);
        spdlog::debug("  Theta0    = {:.6e}", Theta0);
        spdlog::debug("  tmp3_n*Theta0 = {:.6e}", tmp3_n * Theta0);
        spdlog::debug("  Cox_phys  = {:.6e}", Cox_phys);
        spdlog::debug("  tmp4_n    = (tmp2_n + tmp3_n*Theta0 + cit) / Cox_phys = {:.6e}", tmp4_n);
        spdlog::debug("  n (raw)   = 1 + tmp4_n = {:.6f}", 1.0 + tmp4_n);
        spdlog::debug("  n         = {:.6f}", th.n);
        n_debug_count_++;
    }

    const Real Vtm = bsim4_thermal_voltage(temp);
    // Pocket-implant DITS, BSIM4 2.20–2.22. The logarithmic shift depends
    // on the subthreshold swing.
    if (params_.dvtp0 > 0.0) {
        const Real ratio = params_.dvtp0 / leff;
        const Real base = std::log1p(ratio);
        const T exponent = -params_.dvtp1 * bias.vds;
        // log(1 + ratio + ratio*exp(x)) = base + log(1 + exp(z)).
        // Only exponentiate a nonpositive argument, including for negative DVTP1.
        const T z = std::log(ratio) - base + exponent;
        const Real vt_pocket = params_.tempmod == 2 || params_.tempmod == 3
                               ? bsim4_thermal_voltage(params_.tnom) : Vtm;
        th.vth += th.n * (vt_pocket * (base + max(z, 0.0) + log1p(exp(-abs(z)))));
    }
    if (pocket_amplitude_ != 0.0) {
        th.vth -= pocket_amplitude_ * tanh(params_.dvtp4 * bias.vds);
    }
    compute_gate_overdrive(bias, th);
    const T vgsteff = th.vgsteff;

    // The code of BSIM4 bends either factor below 0.1 smoothly towards 0.05
    // and sets no upper limit.
    auto limited = [](const T& a) -> T { return a < 0.1 ? (0.2 - a) / (3.0 - 20.0 * a) : a; };
    th.abulk0 = limited(Abulk0);

    // Body-bias factor 1 / (1 + KETA Vbseff) of Abulk (BSIM4 manual,
    // eq. 5.1; the BSIM4 4.8.3 code, with its smooth form below
    // KETA Vbseff = -0.9)
    const T T2_keta = params_.keta * bias.vbs_eff;
    const T keta_factor = T2_keta >= -0.9 ? 1.0 / (1.0 + T2_keta) : (17.0 + 20.0 * T2_keta) / (0.8 + T2_keta);
    th.keta_factor = keta_factor;

    T Abulk = limited(Abulk0 + dAbulk_dVg * vgsteff);
    th.abulk = Abulk * keta_factor;

    // Vdsat below takes Abulk with the KETA factor, as in b4ld.c
    Abulk *= keta_factor;

    // DEBUG: Print Abulk value with ngspice-compatible AGS formula
    if (abulk_call_count_ < 5) {  // Print first 5 calls to see convergence
        spdlog::debug("BSIM4 Abulk [call {}] ngspice AGS formula:", abulk_call_count_);
        spdlog::debug("  vgs={:.4f}V, vth={:.4f}V, vgsteff={:.4f}V",
                     bias.vgs, th.vth, vgsteff);
        spdlog::debug("  T1_body={:.4e}, T2_geom={:.4e}, T5_geom={:.4f}",
                     T1_body, T2_geom, T5_geom);
        spdlog::debug("  Abulk0 (1+T1*T2)={:.4f}, dAbulk_dVg={:.4e}",
                     1.0 + T1_body * T2_geom, dAbulk_dVg);
        spdlog::debug("  Abulk = {:.4f} + ({:.4e})*{:.4f} = {:.4f}",
                     1.0 + T1_body * T2_geom, dAbulk_dVg, vgsteff, Abulk);
        abulk_call_count_++;
    }

    // For mobility calculation, use max(vgsteff, 0) to avoid negative gate overdrive
    // This is physically correct: mobility degradation only occurs in strong inversion
    const T vgsteff_for_mobility = max(vgsteff, 0.0);
    th.ueff = compute_mobility(vgsteff_for_mobility, th.vth, bias.vbs_eff, temp);
    const Real vsat = params_.saturation_velocity(temp);
    th.vsat = vsat;

    // Vdsat calculation with Abulk
    // EsatL = (2.0 * VSAT / mobility) * Leff (ngspice b4ld.c line 1827)
    // CRITICAL: Factor 2.0 is essential for correct vdsat calculation
    // Mobility normalization critical for accurate vdsat in short-channel devices
    const T mobility_safe = max(th.ueff, 1e-6);  // Guard: minimum 1e-6 m²/V-s
    const T Esat = 2.0 * vsat / mobility_safe;
    const T EsatL = Esat * leff;
    th.esat_length = EsatL;

    // vdsat branch selection logic

    // Calculate Lambda (channel-length modulation parameter)
    // NOTE: Using a1/a2-based compute_lambda() as pclm/leff approach failed
    // Lambda = pclm/leff = 2.89e7 caused T0 < 0, breaking vdsat calculation
    // Root cause: Circular dependency (vdsat needs Lambda, VADIBL needs vdsat, Lambda needs VADIBL)
    const T Lambda = compute_lambda(vgsteff);

    // Calculate Rds (drain-source resistance)
    const T Rds = compute_rds(vgsteff, bias.sqrt_phis, temp);

    // Calculate Vgst2Vtm with +2.0*Vtm term (Bug fix)
    const T Vgst2Vtm = vgsteff + 2.0 * Vtm;

    // Get effective channel width
    const Real Weff = dimensions_.width;

    // Branch selection: ngspice uses Branch 2 when (Rds != 0.0) || (Lambda != 1.0)
    // Reference: ngspice b4ld.c lines 1620-1679
    // CRITICAL FIX (Priority 1): Match ngspice condition exactly: Branch 1 only when BOTH Rds=0 AND Lambda=1
    // Previous code used Branch 1 when Lambda≈1.0 (regardless of Rds), causing 28.15% Vdsat error
    // The WVCoxRds fix (vsat instead of vgsteff) solved the numerical instability in Branch 2
    spdlog::debug("=== vdsat Branch Selection ===");
    spdlog::debug("  prwg   = {:.6e}", params_.prwg);
    spdlog::debug("  Rds    = {:.6e} Ω", Rds);
    spdlog::debug("  Lambda = {:.6e}", Lambda);
    const bool use_simple_formula = (abs(Rds) < 1e-9) && (abs(Lambda - 1.0) < 1e-9);
    spdlog::debug("  Condition: (Rds < 1e-9) && (|Lambda - 1.0| < 1e-9) = {}", use_simple_formula);

    if (use_simple_formula) {
        // Branch 1: Simple formula (ngspice b4ld.c lines 1620-1635)
        // Used when BOTH Rds=0.0 AND Lambda=1.0 (ngspice exact condition)
        spdlog::debug("  → Using Branch 1 (Simple formula)");
        const T T0 = 1.0 / (Abulk * EsatL + Vgst2Vtm);
        const T T3 = EsatL * Vgst2Vtm;
        th.vdsat = T3 * T0;
        spdlog::debug("  → vdsat = {:.6e} V (Branch 1)", th.vdsat);
    } else {
        // Branch 2: Complex formula (ngspice b4ld.c lines 1636-1679)
        // Used when Rds≠0.0 OR Lambda≠1.0 (includes WVCoxRds with vsat fix)
        spdlog::debug("  → Using Branch 2 (Complex formula)");
        th.vdsat = compute_vdsat_complex(Vgst2Vtm, Abulk, EsatL, Rds, Lambda, Weff, vgsteff, vsat);
        spdlog::debug("  → vdsat = {:.6e} V (Branch 2)", th.vdsat);
    }

    th.vdsat = max(th.vdsat, 0.0);

    // Removed vdsat floor approach - causes regressions
    // The subthreshold correction will be applied at the current stage instead

    // Log Abulk, EsatL, vdsat calculation details (only when converged)
    if (vgsteff > 0.1 && vdsat_log_count_ < 15) {  // Only log for non-zero vgsteff (increased limit)
        spdlog::debug("BSIM4 vdsat calculation details (converged, call #{}):", vdsat_log_count_);
        spdlog::debug("  vgsteff  = {:.6e} V", vgsteff);
        spdlog::debug("  ueff     = {:.6e} m²/Vs (mobility_safe)", mobility_safe);
        spdlog::debug("  vsat     = {:.6e} m/s", vsat);
        spdlog::debug("  Esat     = 2*vsat/ueff = {:.6e} V/m", Esat);
        spdlog::debug("  leff     = {:.6e} m", leff);
        spdlog::debug("  EsatL    = Esat*leff = {:.6e} V", EsatL);
        spdlog::debug("  Abulk    = {:.6e}", Abulk);
        spdlog::debug("  vgsteff/EsatL = {:.6e}", vgsteff/max(EsatL, 1e-12));
        spdlog::debug("  Denominator = Abulk + vgsteff/EsatL = {:.6e}", Abulk + vgsteff/EsatL);
        spdlog::debug("  vdsat    = {:.6e} V", th.vdsat);
        vdsat_log_count_++;
    }

    // DEBUG: Print vdsat calculation
    if (!debug_vdsat_printed_) {
        spdlog::debug("BSIM4 vdsat calculation:");
        spdlog::debug("  vgsteff       = {:+.6e} V", vgsteff);
        spdlog::debug("  ueff (mobility) = {:+.6e} m²/V-s", th.ueff);
        spdlog::debug("  vsat          = {:+.6e} m/s", vsat);
        spdlog::debug("  leff          = {:+.6e} m", leff);
        spdlog::debug("  EsatL         = {:+.6e} V (vsat/mobility*leff)", EsatL);
        spdlog::debug("  Abulk         = {:+.6e}", Abulk);
        spdlog::debug("  vdsat         = {:+.6e} V", th.vdsat);
        debug_vdsat_printed_ = true;
    }

    // Store temperature for use in compute_cdrain


    // ===================================================================
    // Calculate PvagTerm (used by both VADIBL and Cclm)
    // Reference: BSIM4.8.3 b4ld.c lines 1860-1875
    // ===================================================================
    T PvagTerm = 1.0;
    if (EsatL > 1e-10) {
        const T T8_pvag = params_.pvag / EsatL;
        const T T9_pvag = T8_pvag * vgsteff;
        if (T9_pvag > -0.9) {
            PvagTerm = 1.0 + T9_pvag;
        } else {
            const T T4_pvag = 1.0 / (17.0 + 20.0 * T9_pvag);
            PvagTerm = (0.8 + T9_pvag) * T4_pvag;
        }
    }
    // Store PvagTerm in ThresholdState for use in compute_cdrain
    th.pvag_term = PvagTerm;

    // DEBUG: PvagTerm calculation (first 2 calls)
    if (pvag_count_ < 2) {
        spdlog::debug("=== PvagTerm Calculation (call {}) ===", pvag_count_);
        spdlog::debug("  pvag     = {:.6e}", params_.pvag);
        spdlog::debug("  EsatL    = {:.6e} V", EsatL);
        spdlog::debug("  vgsteff  = {:.6e} V", vgsteff);
        if (EsatL > 1e-10) {
            const T T8_pvag_dbg = params_.pvag / EsatL;
            const T T9_pvag_dbg = T8_pvag_dbg * vgsteff;
            spdlog::debug("  T8_pvag  = {:.6e} (pvag/EsatL)", T8_pvag_dbg);
            spdlog::debug("  T9_pvag  = {:.6e} (T8×vgsteff)", T9_pvag_dbg);
        }
        spdlog::debug("  PvagTerm = {:.6f}", PvagTerm);
        pvag_count_++;
    }

    // ===================================================================
    // Calculate and store VADIBL for use in evaluate()
    // Reference: BSIM4.8.3 b4ld.c lines 1913-1961
    // ===================================================================

    // T5 is the short-channel factor of DROUT Leff / lt0 (b4temp.c), with the
    // depletion width Xdep0 at Vbs = 0
    const Real lt0 = params_.factor1 * std::sqrt(params_.Xdep0);
    const Real T0_t5 = params_.drout * leff / std::max(lt0, 1e-10);
    const Real T5 = bsim4_short_channel_factor(T0_t5).value;

    // Calculate thetaRout = pdiblc1 * T5 + pdiblc2
    const Real thetaRout = params_.pdiblc1 * T5 + params_.pdiblc2;

    // DEBUG: thetaRout calculation (first 2 calls)
    if (theta_count_ < 2) {
        spdlog::debug("=== thetaRout Calculation (call {}) ===", theta_count_);
        spdlog::debug("  drout     = {:.6e}", params_.drout);
        spdlog::debug("  leff      = {:.6e} m", leff);
        spdlog::debug("  toxe      = {:.6e} m", params_.toxe);
        spdlog::debug("  epsrox    = {:.6e}", params_.epsrox);
        spdlog::debug("  Xdep0     = {:.6e} m", params_.Xdep0);
        spdlog::debug("  lt0       = {:.6e} m", lt0);
        spdlog::debug("  T0_t5     = {:.6e} (drout×leff/lt0)", T0_t5);
        spdlog::debug("  T5        = {:.6e}", T5);
        spdlog::debug("  pdiblc1   = {:.6e}", params_.pdiblc1);
        spdlog::debug("  pdiblc2   = {:.6e}", params_.pdiblc2);
        spdlog::debug("  thetaRout = {:.6e}", thetaRout);
        theta_count_++;
    }

    // Apply body-effect correction with pdiblcb
    const T T7 = params_.pdiblcb * bias.vbs_eff;
    T vadibl_factor = 1.0;
    if (T7 >= -0.9) {
        vadibl_factor = 1.0 / (1.0 + T7);
    } else {
        const T T4_vb = 1.0 / (0.8 + T7);
        vadibl_factor = (17.0 + 20.0 * T7) * T4_vb;
    }

    // Calculate VADIBL (DIBL voltage), as large as MAX_EXP without DIBL
    T VADIBL = kMaxExp;
    if (thetaRout > kMinExp) {
        const T T0_va = Vgst2Vtm * Abulk * th.vdsat;
        const T T1_va = Vgst2Vtm + Abulk * th.vdsat;
        VADIBL = (Vgst2Vtm - T0_va / T1_va) / thetaRout * vadibl_factor;

        // DEBUG: VADIBL calculation details (first 2 calls)
        if (vadibl_calc_count_ < 2) {
            spdlog::debug("=== VADIBL Calculation (call {}) ===", vadibl_calc_count_);
            spdlog::debug("  vgsteff    = {:.6e} V", vgsteff);
            spdlog::debug("  Vtm        = {:.6e} V", Vtm);
            spdlog::debug("  Vgst2Vtm   = {:.6e} V (vgsteff + 2×Vtm)", Vgst2Vtm);
            spdlog::debug("  Abulk      = {:.6e}", Abulk);
            spdlog::debug("  vdsat      = {:.6e} V", th.vdsat);
            spdlog::debug("  T0_va      = {:.6e} (Vgst2Vtm × Abulk × vdsat)", T0_va);
            spdlog::debug("  T1_va      = {:.6e} (Vgst2Vtm + Abulk × vdsat)", T1_va);
            spdlog::debug("  Numerator  = {:.6e} (Vgst2Vtm - T0_va/T1_va)", Vgst2Vtm - T0_va / T1_va);
            spdlog::debug("  thetaRout  = {:.6e} (pdiblc1={:.4f}, pdiblc2={:.4f})", thetaRout, params_.pdiblc1, params_.pdiblc2);
            spdlog::debug("  vadibl_factor = {:.6f}", vadibl_factor);
            spdlog::debug("  VADIBL(raw)= {:.6e} V", VADIBL);
            vadibl_calc_count_++;
        }
    }

    // Apply PvagTerm multiplication (ngspice b4ld.c line 1955)
    // CRITICAL FIX: This multiplication was missing, causing 28.53% error
    VADIBL *= PvagTerm;

    // Store VADIBL in ThresholdState
    th.vadibl = VADIBL;

    // ===================================================================
    // Calculate and store VADITS and the pocket factor
    // Reference: BSIM4.8.3 b4ld.c lines 1765-1990
    // ===================================================================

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

    return th;
}

// Vgsteff Smoothing Function
template <typename T>
void BSIM4Core::compute_gate_overdrive(const BSIM4BiasState<T>& bias, BSIM4ThresholdState<T>& th) const {
    // Physical constants (local definitions to avoid dependency on external headers)
    const Real pi = 3.14159265358979323846;  // Pi

    const Real Vtm = bsim4_thermal_voltage(th.temperature);
    const T n = th.n;

    // Raw Vgst (can be negative in subthreshold region)
    const T Vgst = bias.vgs_eff - th.vth;

    // Derived parameters
    // mstar: Vgsteff smoothing factor (default: 0.5 when minv=0.0)
    const Real mstar = 0.5 + std::atan(params_.minv) / pi;

    // voffcbn: Offset voltage for smoothing
    const Real voffcbn = params_.current_overdrive_offset(th.temperature, dimensions_.length);

    // cdep0: Depletion capacitance [F/m²]
    // Formula: cdep0 = sqrt(q * ε_sub * N_dep / (2 * φ))
    const Real epssub = kBsim4EpsSi;
    const Real cdep0 = std::sqrt(kBsim4Charge * epssub * params_.ndep * 1.0e6 / (2.0 * params_.phi));

    // coxe: Oxide capacitance [F/m²]
    const Real epsilon_ox = guard_positive(params_.epsrox, 3.9) * eps0;
    const Real coxe = epsilon_ox / guard_positive(params_.toxe, 5e-10);

    // T0 = n * Vtm
    const T T0 = n * Vtm;

    // T1 = mstar * Vgst
    const T T1 = mstar * Vgst;

    // T2 = T1 / T0 = (mstar * Vgst) / (n * Vtm)
    const T T2 = T1 / max(T0, 1e-12);

    // T10 by region
    T T10;

    constexpr Real EXP_THRESHOLD = 34.0;  // exp(34) ≈ 5.8e14 (ngspice default)
    constexpr Real MIN_EXP = 1.713908431e-15;  // exp(-34)

    if (T2 > EXP_THRESHOLD) {
        // Strong inversion region: Vgsteff ≈ mstar * Vgst
        T10 = T1;

    } else if (T2 < -EXP_THRESHOLD) {
        // Deep cutoff region: Vgsteff approaches small positive constant
        T10 = n * (Vtm * std::log1p(MIN_EXP));

    } else {
        // Subthreshold/weak inversion region: EXPONENTIAL SMOOTHING
        // This is the KEY region that fixes VDS scaling!
        T10 = n * (Vtm * log1p(exp(T2)));  // = n * Vtm * log(1 + exp((mstar*Vgst)/(n*Vtm)))
    }

    // Calculate T9 (quantum correction factor)
    // Reference: ngspice b4ld.c lines 1265-1291
    const T T1_offset = voffcbn - (1.0 - mstar) * Vgst;
    const T T2_offset = T1_offset / max(T0, 1e-12);

    T T9;

    if (T2_offset < -EXP_THRESHOLD) {
        // Deep cutoff
        const Real T3 = coxe * MIN_EXP / std::max(cdep0, 1e-12);
        T9 = mstar + T3 * n;

    } else if (T2_offset > EXP_THRESHOLD) {
        // Strong inversion
        const Real T3 = coxe * std::exp(EXP_THRESHOLD) / std::max(cdep0, 1e-12);
        T9 = mstar + T3 * n;

    } else {
        // Normal range: quantum correction
        const T ExpVgst_offset = exp(T2_offset);
        const Real T3 = coxe / std::max(cdep0, 1e-12);
        const T T4 = T3 * ExpVgst_offset;

        T9 = mstar + n * T4;

        // DEBUG: T9 calculation
        if (t9_debug_count_ < 2) {
            spdlog::debug("==== T9 (quantum) Debug (call {}) ====", t9_debug_count_);
            spdlog::debug("  T1_offset = {:.6e} (voffcbn - (1-mstar)*Vgst)", T1_offset);
            spdlog::debug("  T2_offset = {:.6e} (T1_offset / n*Vtm)", T2_offset);
            spdlog::debug("  ExpVgst_offset = {:.6e} (exp(T2_offset))", ExpVgst_offset);
            spdlog::debug("  T3 = {:.6e} (coxe/cdep0, coxe={:.6e}, cdep0={:.6e})", T3, coxe, cdep0);
            spdlog::debug("  mstar-1 = {:.6e}", mstar - 1.0);
            spdlog::debug("  Vtm = {:.6e}", Vtm);
            t9_debug_count_++;
        }
    }

    // Vgsteff = T10 / T9 (BSIM4 manual, eq. 3.7; BSIM4 4.8.3 b4ld.c)
    const T Vgsteff = T10 / max(T9, 1e-12);

    spdlog::debug("==== Vgsteff Smoothing Function ====");
    spdlog::debug("  Inputs:");
    spdlog::debug("    Vgst (raw)     = {:.6e} V (can be negative)", Vgst);
    spdlog::debug("    n              = {:.6e}", n);
    spdlog::debug("    Vtm            = {:.6e} V", Vtm);
    spdlog::debug("    mstar          = {:.6e} (from minv={:.6e})", mstar, params_.minv);
    spdlog::debug("    voffcbn        = {:.6e} V", voffcbn);
    spdlog::debug("    cdep0          = {:.6e} F/m²", cdep0);
    spdlog::debug("    coxe           = {:.6e} F/m²", coxe);
    spdlog::debug("  Intermediate:");
    spdlog::debug("    T2 = (mstar*Vgst)/(n*Vtm) = {:.6e}", T2);
    spdlog::debug("    Region: {}", (T2 > EXP_THRESHOLD) ? "Strong inversion" :
                                    (T2 < -EXP_THRESHOLD) ? "Deep cutoff" :
                                    "Subthreshold/weak inversion");
    spdlog::debug("    T10            = {:.6e}", T10);
    spdlog::debug("    T9             = {:.6e}", T9);
    spdlog::debug("  Output:");
    spdlog::debug("    Vgsteff        = {:.6e} V (always positive!)", Vgsteff);

    th.vgsteff = Vgsteff;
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
// compute_vdseff
// Extracted from compute_cdrain (Accurate Vdseff smoothing block).
// Reference: ngspice b4ld.c lines 1682-1721.
//--------------------------------------------------------------------------------------
template <typename T>
T BSIM4Core::compute_vdseff(const T& vdsat, const T& vds, Real delta) const {
    // T1 = Vdsat - Vds - delta
    const T T1 = vdsat - vds - delta;

    // T2 = sqrt(T1² + 4·delta·Vdsat)
    const T T2 = sqrt(T1 * T1 + 4.0 * delta * vdsat);
    // Rationalize Vdsat - (T1 + T2)/2. The original difference loses
    // precision near the drain/source interchange.
    const T sum = vdsat + vds + delta + T2;
    const T Vdseff = sum > 0.0 ? vds * (2.0 * vdsat / sum) : 0.0;

    // Clamp to physical limits
    return max(Vdseff > vds ? vds : Vdseff, 0.0);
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
    const T vdseff = compute_vdseff(th.vdsat, bias.vds, params_.delta);

    // gche, the channel conductance [A/V]. The smoothed Vgsteff covers the
    // subthreshold, linear and saturation regions with one formula.
    const T fgche2 = 1.0 + vdseff / max(th.esat_length, 1e-9);
    const T fgche1 = vgsteff * (1.0 - 0.5 * th.abulk * vdseff / max(Vgst2Vtm, 1e-9));
    const T gche = beta * fgche1 / max(fgche2, 1e-9);

    spdlog::trace("BSIM4 gche calculation:");
    spdlog::trace("  vgsteff  = {:.6e} V", vgsteff);
    spdlog::trace("  vdsat    = {:.6e} V", th.vdsat);
    spdlog::trace("  vdseff   = {:.6e} V", vdseff);
    spdlog::trace("  fgche1   = {:.6e}", fgche1);
    spdlog::trace("  fgche2   = {:.6e} (1 + vdseff/EsatL)", fgche2);
    spdlog::trace("  gche     = {:.6e} A/V (beta * fgche1 / fgche2)", gche);
    spdlog::trace("  EsatL    = {:.6e} V", th.esat_length);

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
        const T Lambda = max(compute_lambda(vgsteff), 0.001);  // Prevent division by zero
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

Real BSIM4Core::compute_ids(Real vgs, Real vds, Real vbs, Real temperature,
                            Real& vth_out, Real& vdsat_out) const {
    const Real T = guard_positive(temperature, params_.tnom);
    const Real Vt = bsim4_thermal_voltage(T);

    const Real weff = guard_positive(dimensions_.width, 1e-9);
    const Real leff = guard_positive(dimensions_.length, 1e-9);
    const Real toxe = guard_positive(params_.toxe, 5e-10);
    const Real epsilon_ox = guard_positive(params_.epsrox, 3.9) * eps0;
    const Real cox = epsilon_ox / toxe;

    const Real ni = ni_cm;
    const Real nsub = std::max(params_.nsub, 1e15);
    const Real phi_thermal = 2.0 * Vt * std::log(nsub / ni);
    const Real phi = std::max(params_.phi, phi_thermal);

    const Real sqrt_phi = std::sqrt(std::max(phi, 1e-6));
    const Real sqrt_term = std::sqrt(std::max(phi - vbs, 1e-6)) - sqrt_phi;
    const Real dvth_body = params_.k1 * sqrt_term + params_.k2 * vbs;

    Real dvth_sce = 0.0;
    if (params_.dvt0 > 0.0 && params_.dvt1 > 0.0) {
        const Real epsilon_si = kBsim4EpsSi;
        const Real lt = std::sqrt(std::max(epsilon_si * toxe / epsilon_ox, 1e-18));
        const Real theta_sce = params_.dvt0 / (1.0 + params_.dvt2 * vbs);
        dvth_sce = -theta_sce * phi * std::exp(-params_.dvt1 * leff / lt);
    }

    Real dvth_dibl = 0.0;
    if (vds > 0.0) {
        const Real eta = params_.dibl_coefficient(T) + params_.etab * vbs;
        dvth_dibl = -eta * vds;
    }

    Real dvth_wpe = 0.0;
    if (params_.k3 > 0.0 && params_.w0 > 0.0 && weff < params_.w0) {
        dvth_wpe = params_.k3 * (params_.w0 / weff - 1.0);
    }

    const Real delta_temp = T - params_.tnom;
    const Real dvth_temp = params_.kt1 * delta_temp + params_.kt2 * vbs * delta_temp;

    const Real vth = params_.vth0 + dvth_body + dvth_sce + dvth_dibl + dvth_wpe + dvth_temp;
    vth_out = vth;

    const Real vgt = vgs - vth;
    const Real smooth = std::max(3.0 * Vt, 1e-3);
    const Real vgt_eff = softplus(vgt, smooth);

    // For simplified compute_ids(), use vbs directly without bias smoothing
    Real mu_eff = compute_mobility(vgt_eff, vth, vbs, T);
    mu_eff = guard_positive(mu_eff, 1e-4);

    const Real vsat_temp = params_.saturation_velocity(T);
    const Real vsat_volt = std::max(leff * vsat_temp / mu_eff, 1e-3);
    const Real vdsat = vgt_eff / (1.0 + vgt_eff / vsat_volt);
    vdsat_out = vdsat;

    Real beta = mu_eff * cox * (weff / leff);
    if (params_.mult_i != 1.0) {
        beta *= params_.channel_current_factor();
    }
    if (params_.mult_fn != 1.0) {
        beta *= std::max(params_.mult_fn, 1e-3);
    }

    const Real n = std::max(params_.subthreshold_factor(T), 1.0);
    const Real ids0 = n * Vt * Vt * cox * weff / leff;
    Real ids_sub = ids0 * limit_exp((vgs - vth - params_.current_overdrive_offset(T, dimensions_.length)) / (n * Vt));
    ids_sub *= (1.0 - limit_exp(-std::max(vds, 0.0) / (n * Vt)));

    Real ids_lin = beta * (vgt_eff * vds - 0.5 * vds * vds);
    ids_lin = std::max(ids_lin, 0.0);
    Real ids_sat = 0.5 * beta * vdsat * vdsat;

    const Real sat_blend = logistic(vds - vdsat, std::max(5.0 * Vt, 5e-3));
    Real ids_inv = (1.0 - sat_blend) * ids_lin + sat_blend * ids_sat;

    if (vds > vdsat) {
        const Real lambda = std::max(params_.pclm, 0.0) / std::max(leff, 1e-9);
        ids_inv *= (1.0 + lambda * (vds - vdsat));
    }

    const Real inversion_blend = logistic(vgt, std::max(5.0 * Vt, 5e-3));
    Real ids_total = (1.0 - inversion_blend) * ids_sub + inversion_blend * ids_inv;

    ids_total = std::max(ids_total, 0.0);

    return ids_total;
}

template <typename T>
T BSIM4Core::compute_mobility(const T& vgt_eff, const T& vth, const T& vbs_eff, Real temperature) const {
    // BSIM4 4.8.3 sections 13.2 and 6. U0 is in m^2/Vs.
    const Real temp = guard_positive(temperature, params_.tnom);
    const Real t_ratio = temp / params_.tnom;
    const auto [ua, ub, uc, ud] = params_.mobility_coefficients(temp);
    const Real length_factor = 1.0 - params_.up * std::exp(-dimensions_.length / params_.lp);
    const Real u0temp = params_.u0 * length_factor * std::pow(t_ratio, params_.ute);

    // In model 5 the flat-band field offset replaces the bias-dependent
    // threshold in the Coulomb scattering term (BSIM4 5.15).
    const Real toxe = guard_positive(params_.toxe, 5e-10);
    const T scattering_voltage = params_.mobmod == 5 ? T(params_.vtfbphi1) : vth;
    const T smoothing = sqrt(scattering_voltage * scattering_voltage + 1e-4);
    const T oxide_factor = toxe / (vgt_eff + 2.0 * smoothing);
    const T coulomb = ud * oxide_factor * oxide_factor * scattering_voltage * scattering_voltage;

    // The degradation term T5 of each MOBMOD (MTRLMOD = 0)
    T t5;
    switch (params_.mobmod) {
        case 1:
        case 5: {
            const T offset = params_.mobmod == 5 ? T(params_.vtfbphi1) : 2.0 * vth;
            const T eeff = (vgt_eff + offset) / toxe;
            t5 = eeff * (ua + ub * eeff) * (1.0 + uc * vbs_eff) + coulomb;
            break;
        }
        case 2: {
            const T eeff = (vgt_eff + params_.vtfbphi1) / toxe;
            t5 = exp(params_.eu * log(eeff)) * (ua + uc * vbs_eff) + coulomb;
            break;
        }
        default: {
            const T eeff = (vgt_eff + 2.0 * vth) / toxe;
            t5 = eeff * (ua + uc * vbs_eff + ub * eeff) + coulomb;
            break;
        }
    }
    // 1 + T5, kept positive by the smooth form below T5 = -0.8
    const T denomi = (t5 >= -0.8) ? 1.0 + t5 : (0.6 + t5) / (7.0 + 10.0 * t5);
    return u0temp / denomi;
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

/// Calculate Lambda (channel-length modulation parameter)
/// Reference: ngspice b4ld.c lines 1593-1609
template <typename T>
T BSIM4Core::compute_lambda(const T& vgsteff) const {
    const Real a1 = params_.a1;
    const Real a2 = params_.a2;

    if (a1 == 0.0) {
        // Default case (a1 = 0.0): Lambda = a2
        return a2;
    } else if (a1 > 0.0) {
        // Positive a1 case
        const Real T0 = 1.0 - a2;
        const T T1 = T0 - a1 * vgsteff - 0.0001;
        const T T2 = sqrt(T1 * T1 + 0.0004 * T0);
        return a2 + T0 - 0.5 * (T1 + T2);
    } else {
        // Negative a1 case (a1 < 0.0)
        const T T1 = a2 + a1 * vgsteff - 0.0001;
        const T T2 = sqrt(T1 * T1 + 0.0004 * a2);
        return 0.5 * (T1 + T2);
    }
}

/// Calculate vdsat using complex formula (Branch 2)
/// Reference: ngspice b4ld.c lines 1636-1679
template <typename T>
T BSIM4Core::compute_vdsat_complex(const T& Vgst2Vtm, const T& Abulk, const T& EsatL, const T& Rds,
                                   const T& Lambda, Real Weff, const T& vgsteff, Real vsat) const {
    // These detailed logs were useful.4 debugging but swamp test output.
    // Keep them at debug level and guard with should_log to avoid formatting cost when disabled.
    if (spdlog::should_log(spdlog::level::debug)) {
        spdlog::debug("=== compute_vdsat_complex() inputs ===");
        spdlog::debug("  Vgst2Vtm = {:.6e} V", Vgst2Vtm);
        spdlog::debug("  Abulk    = {:.6e}", Abulk);
        spdlog::debug("  EsatL    = {:.6e} V", EsatL);
        spdlog::debug("  Rds      = {:.6e} Ω", Rds);
        spdlog::debug("  Lambda   = {:.6e}", Lambda);
        spdlog::debug("  Weff     = {:.6e} m", Weff);
        spdlog::debug("  vgsteff  = {:.6e} V", vgsteff);
        spdlog::debug("  vsat     = {:.6e} m/s", vsat);
    }

    // WVCox calculation (WITHOUT Rds!)
    // Reference: ngspice b4ld.c line 1581: WVCox = Weff * here->BSIM4vsattemp * model->BSIM4coxe;
    const Real Cox = params_.epsrox * eps0 / params_.toxe;
    const Real WVCox = Weff * vsat * Cox;

    // WVCoxRds calculation
    // Reference: ngspice b4ld.c line 1582: WVCoxRds = WVCox * Rds;
    // CRITICAL FIX: ngspice uses WVCoxRds in T9/T6 calculation!
    // Previous bug: used WVCox instead of WVCoxRds, causing 26% vdsat error
    const T WVCoxRds = WVCox * Rds;

    if (spdlog::should_log(spdlog::level::debug)) {
        spdlog::debug("  Cox      = {:.6e} F/m²", Cox);
        spdlog::debug("  WVCox    = {:.6e} (WITHOUT Rds)", WVCox);
        spdlog::debug("  WVCoxRds = {:.6e} (WITH Rds={:.3f} Ω)", WVCoxRds, Rds);
    }

    // Intermediate terms (using WVCoxRds per ngspice b4ld.c lines 1584-1587)
    const T T9 = Abulk * WVCoxRds;  // ngspice: T9 uses WVCoxRds, not WVCox!
    // const Real T8 = Abulk * T9;  // Unused in current implementation
    const T T7 = Vgst2Vtm * T9;
    const T T6 = Vgst2Vtm * WVCoxRds;  // ngspice: T6 uses WVCoxRds, not WVCox!

    // T0 calculation
    // Guard against Lambda=0 division
    const T Lambda_safe = guard_positive(Lambda, 1e-12);
    const T T0 = 2.0 * Abulk * (T9 - 1.0 + 1.0 / Lambda_safe);

    // T1 calculation
    const T T1 = Vgst2Vtm * (2.0 / Lambda_safe - 1.0)
                  + Abulk * EsatL + 3.0 * T7;

    // T2 calculation
    const T T2 = Vgst2Vtm * (EsatL + 2.0 * T6);

    // T3 calculation (square root term)
    const T T3 = sqrt(T1 * T1 - 2.0 * T0 * T2);

    // The smaller root of T0*V^2/2 - T1*V + T2 = 0. Rationalizing
    // the difference avoids cancellation as Rds tends to zero and gives
    // the linear limit T2/T1 when the quadratic coefficient vanishes.
    const T half_sum = 0.5 * T1 + 0.5 * T3;
    const T magnitude = guard_positive(abs(T0), 1e-12);
    const T Vdsat = T1 >= 0.0 && half_sum > 0.0 ? T2 / half_sum
                    : (T1 - T3) / (std::signbit(value_of(T0)) ? -magnitude : magnitude);

    if (spdlog::should_log(spdlog::level::debug)) {
        spdlog::debug("  Intermediate terms:");
        spdlog::debug("    T9 = {:.6e}", T9);
        spdlog::debug("    T7 = {:.6e}", T7);
        spdlog::debug("    T6 = {:.6e}", T6);
        spdlog::debug("    T0 = {:.6e}", T0);
        spdlog::debug("    T1 = {:.6e}", T1);
        spdlog::debug("    T2 = {:.6e}", T2);
        spdlog::debug("    T3 = {:.6e}", T3);
        spdlog::debug("  Vdsat  = {:.6e} V", Vdsat);
    }

    return Vdsat;
}

}  // namespace kirimaspice::devices
