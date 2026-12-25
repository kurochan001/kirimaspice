// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception AND ECL-2.0

// Parts of this file are based on the BSIM4 4.8.3 model code (b4ld.c, b4temp.c, b4noi.c),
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

// Equations that BSIM3v3 and BSIM4 share. They are templates of the scalar
// type T: Real, or core::Dual where derivatives are wanted, whose own
// overloads argument-dependent lookup finds.

#pragma once

#include "kirimaspice/core/device_utils.hpp"
#include "kirimaspice/core/dual.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <type_traits>

namespace kirimaspice::devices::bsim {

// EXP_THRESHOLD, MAX_EXP and MIN_EXP of the BSIM4 4.8.3 code
inline constexpr Real kExpThreshold = 34.0;
inline constexpr Real kMaxExp = 5.834617425e14;
inline constexpr Real kMinExp = 1.713908431e-15;

template <typename T>
T guard_positive(const T& value, const std::type_identity_t<T>& fallback) {
    using core::value_of;
    return std::isfinite(value_of(value)) && value_of(value) > 0.0 ? value : fallback;
}

/// v where it is positive and about 0 where it is negative, with a transition
/// of the width of scale.
template <typename T>
T smooth_positive(const T& v, const T& scale) {
    using std::exp, std::log1p, std::max;
    const T ratio = v / scale;
    return ratio > kExpThreshold ? v : scale * log1p(exp(max(ratio, T(-kExpThreshold))));
}

// 1 + x with a continuation below a limit of x that stays positive and meets
// it with the same value and slope. The limit is that of the quantity: -0.5
// for the body-bias factor of a characteristic length and for the subthreshold
// swing, -0.8 for the degradation of the mobility, and -0.9 for the rest.

/// The bulk charge factor Abulk, bent smoothly towards 0.05 below 0.1. It has
/// no upper limit.
template <typename T>
T positive_bulk_charge(const T& a) {
    return a < 0.1 ? (0.2 - a) / (3.0 - 20.0 * a) : a;
}

template <typename T>
T positive_above_half(const T& x) {
    return x >= -0.5 ? 1.0 + x : (1.0 + 3.0 * x) / (3.0 + 8.0 * x);
}
template <typename T>
T positive_mobility_degradation(const T& x) {
    return x >= -0.8 ? 1.0 + x : (0.6 + x) / (7.0 + 10.0 * x);
}
template <typename T>
T positive_above_tenth(const T& x) {
    return x >= -0.9 ? 1.0 + x : (0.8 + x) / (17.0 + 20.0 * x);
}

/// The DIBL coefficient ETA0 + ETAB Vbseff, kept positive below 1e-4.
template <typename T>
T positive_dibl(const T& eta) {
    return eta < 1e-4 ? (2e-4 - eta) / (3.0 - 2e4 * eta) : eta;
}

/// The parameter lambda = A1 Vgsteff + A2 of the drain saturation voltage,
/// limited smoothly to 1 for A1 > 0 and to 0 for A1 < 0.
template <typename T>
T saturation_lambda(Real a1, Real a2, const T& vgsteff) {
    using std::sqrt;
    if (a1 == 0.0) return a2;
    if (a1 > 0.0) {
        const Real room = 1.0 - a2;
        const T t = room - a1 * vgsteff - 1e-4;
        return a2 + room - 0.5 * (t + sqrt(t * t + 4e-4 * room));
    }
    const T t = a2 + a1 * vgsteff - 1e-4;
    return 0.5 * (t + sqrt(t * t + 4e-4 * a2));
}

/// The drain saturation voltage, the smaller root of a V^2/2 - b V + c = 0,
/// from drive = Vgsteff + 2 kT/q, the bulk charge factor, Esat Leff,
/// Weff vsat Cox Rds and lambda.
template <typename T>
T saturation_voltage(const T& drive, const T& abulk, const T& esat_length, const T& wvcox_rds, const T& lambda_) {
    using core::value_of;
    using std::abs, std::sqrt;
    const T lambda = guard_positive(lambda_, 1e-12);
    const T resistive = abulk * wvcox_rds;
    const T a = 2.0 * abulk * (resistive - 1.0 + 1.0 / lambda);
    const T b = drive * (2.0 / lambda - 1.0) + abulk * esat_length + 3.0 * drive * resistive;
    const T c = drive * (esat_length + 2.0 * drive * wvcox_rds);
    const T root = sqrt(b * b - 2.0 * a * c);
    // Rationalized: no cancellation as Rds tends to zero, and the linear
    // limit c/b where a vanishes
    const T half_sum = 0.5 * b + 0.5 * root;
    if (b >= 0.0 && half_sum > 0.0) return c / half_sum;
    const T magnitude = guard_positive(abs(a), 1e-12);
    return (b - root) / (std::signbit(value_of(a)) ? -magnitude : magnitude);
}

/// Vdseff: the drain voltage up to vdsat, with a transition of the width delta.
template <typename T>
T effective_drain_voltage(const T& vdsat, const T& vds, Real delta) {
    using std::max, std::sqrt;
    const T t = vdsat - vds - delta;
    // Rationalized Vdsat - (t + sqrt(t^2 + 4 delta Vdsat)) / 2, which keeps
    // its precision near the drain/source interchange
    const T sum = vdsat + vds + delta + sqrt(t * t + 4.0 * delta * vdsat);
    const T vdseff = sum > 0.0 ? vds * (2.0 * vdsat / sum) : T(0.0);
    return max(vdseff > vds ? vds : vdseff, T(0.0));
}

/// The channel width at a bias (BSIM3v3.3 manual, B.1.9; BSIM4 manual, section
/// 1.3), from the width without bias, DWG, DWB and the rise of sqrt(Phis) over
/// its value at Vbs = 0. A smooth limit keeps it above 10 nm.
template <typename T>
T channel_width(Real width, Real dwg, Real dwb, const T& vgsteff, const T& sqrt_phis_rise) {
    const T w = width - 2.0 * (dwg * vgsteff + dwb * sqrt_phis_rise);
    return w < 2e-8 ? 2e-8 * (4e-8 - w) / (6e-8 - 2.0 * w) : w;
}

/// The impact-ionization current from the drain to the bulk over the channel
/// current (BSIM3v3.3 manual, B.1.7; BSIM4 manual, section 6.1), from
/// alpha = ALPHA0 + ALPHA1 Leff and excess = Vds - Vdseff.
template <typename T>
T impact_ionization(Real alpha, Real beta0, Real leff, const T& excess) {
    using std::exp, std::min;
    if (!(alpha > 0.0 && beta0 > 0.0 && excess > 0.0)) return 0.0;
    return alpha / leff * excess * exp(-min(beta0 / excess, T(300.0)));
}

/// 1 / (2 cosh(x) - 2), which tells how the potential at the ends of a
/// channel reaches its middle, for x > 0 with a limit at large x
template <typename T>
T short_channel_factor(const T& x) {
    using std::exp;
    if (x >= kExpThreshold) return 1.0 / (kMaxExp - 2.0);
    const T t1 = exp(x);
    const T t2 = t1 - 1.0;
    return t1 / (t2 * t2 + 2.0 * t1 * kMinExp);
}

/// The gate voltage less the voltage across the depleted layer of the
/// poly-silicon gate, for a gate voltage by `excess` above the flat band and
/// surface potential, and scale = q eps_si Ngate / Cox^2 [V]. A smooth limit
/// keeps the voltage of the layer below 1.12 V, the band gap.
template <typename T>
T poly_depletion(const T& vgs, const T& excess, Real scale) {
    using std::sqrt;
    const T oxide = 2.0 * excess / (1.0 + sqrt(1.0 + 2.0 * excess / scale));
    const T margin = 1.12 - 0.5 * oxide * oxide / scale - 0.05;
    return vgs - (1.12 - 0.5 * (margin + sqrt(margin * margin + 0.224)));
}

/// The flat-band voltage vfb, limited smoothly to the gate-to-bulk voltage vgb
/// (VFBeff of the capacitance models).
template <typename T>
T effective_flat_band(Real vfb, const T& vgb) {
    using std::sqrt;
    const T margin = vfb - vgb - 0.02;
    return vfb - 0.5 * (margin + sqrt(margin * margin + 0.08 * std::abs(vfb)));
}

/// The voltage across the oxide of a depleted bulk, from the part dep of the
/// gate voltage above the flat band that is not in the channel.
template <typename T>
T depletion_voltage(Real k1, const T& dep) {
    using std::sqrt;
    if (k1 == 0.0) return 0.0;
    return dep < 0.0 ? dep : k1 * (sqrt(0.25 * k1 * k1 + dep) - 0.5 * k1);
}

/// Thickness of the charge layer in accumulation and depletion [m] from the
/// field (Vgb - Vfb) / Tox [MV/cm] times ACDE (N/2e16)^-1/4; debye is a third
/// of the Debye length.
template <typename T>
T accumulation_centroid(Real debye, Real oxide_thickness, const T& field) {
    using std::clamp, std::exp, std::sqrt;
    const T depth = debye * exp(clamp(field, -kExpThreshold, kExpThreshold));
    const Real link = 1e-3 * oxide_thickness;
    const T separation = debye - depth - link;
    return 2.0 * debye * depth / (debye + depth + link + sqrt(separation * separation + 4.0 * link * debye));
}

/// The gate overdrive less the change of the surface potential in inversion
/// (the charge-thickness models).
template <typename T>
T centroid_drive(const T& vgsteff, Real k1, Real sqrt_phi, Real moin, Real vt) {
    using std::log1p, std::sqrt;
    const Real k = k1 > 0.0 ? k1 : 0.5;
    const T dphi = vt * log1p((2.0 * k * sqrt_phi + vgsteff) * vgsteff / (guard_positive(moin, 15.0) * vt * k * k));
    const T diff = vgsteff - dphi - 0.001;
    return 0.5 * (diff + sqrt(diff * diff + 0.004 * vgsteff));
}

/// Intrinsic carrier density of silicon [cm^-3]; vt is kT/q at the temperature [K]
inline Real intrinsic_density(Real temperature, Real vt) {
    return 1.45e10 * std::pow(temperature / 300.15, 1.5) *
           std::exp(21.5565981 - core::silicon_band_gap(temperature) / (2.0 * vt));
}

/// K1 and K2 from the doping, for a card that gives neither (BSIM3v3.3 manual,
/// A.10, notes nI-2 to nI-7; BSIM4 manual, appendix A.18). Dopings are per
/// cm^3, xt in m. gamma1, gamma2 and vbx are NaN where the card leaves them out;
/// VBM and VBX count as negative.
struct BodyEffect {
    Real k1, k2;
};
inline BodyEffect body_effect(Real phi, Real cox, Real channel_doping, Real substrate_doping, Real xt, Real vbm,
                              Real gamma1, Real gamma2, Real vbx) {
    if (std::isnan(vbx)) vbx = phi - 7.7348e-4 * channel_doping * xt * xt;
    vbx = -std::abs(vbx);
    vbm = -std::abs(vbm);
    if (std::isnan(gamma1)) gamma1 = 5.753e-12 * std::sqrt(channel_doping) / cox;
    if (std::isnan(gamma2)) gamma2 = 5.753e-12 * std::sqrt(substrate_doping) / cox;
    const Real t = std::sqrt(phi - vbx) - std::sqrt(phi);
    const Real k2 = (gamma1 - gamma2) * t / (2.0 * (std::sqrt(phi * (phi - vbm)) - phi) + vbm);
    return {gamma2 - 2.0 * k2 * std::sqrt(phi - vbm), k2};
}

// Charge partition for the normalized device, ordered G, D, S, B.
// The effective drain bias and the bulk field charge come from the selected
// capacitance model (BSIM4 4.8.3 sections 7.4.1 through 7.4.3, BSIM3v3.3
// section B.2.3). The oxide capacitance c depends on the bias in the
// charge-thickness models.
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

/// The channel as the unified flicker noise model sees it. noise_length is
/// the effective length with the offset LINTNOI, and mean_abulk the bulk
/// charge factor without the factor of KETA.
struct FlickerChannel {
    Real ids, vgsteff, excess, vdseff, abulk, mean_abulk, ueff, esat;
    Real width, length, noise_length;
    Real cox, litl, vt;
};

/// The traps, the charge density N*, the thermal energy in the unit that
/// belongs to the traps, and the factor of the attenuation of the wave
/// function: BSIM3 and BSIM4 give NOIA to NOIC in different units.
struct FlickerTraps {
    Real noia, noib, noic, em;
    Real n_star, thermal_energy, attenuation;
    Real electron_charge;
};

/// The unified flicker noise (BSIM3 8.1.2, BSIM4 10.2 to 10.8) at 1 Hz
[[nodiscard]] inline Real unified_flicker_noise(const FlickerChannel& c, const FlickerTraps& t) {
    if (!(c.ids > 0.0 && t.noia > 0.0)) return 0.0;
    const Real n0 = c.cox * c.vgsteff / t.electron_charge;
    const Real change = n0 * c.abulk * c.vdseff / (c.vgsteff + 2.0 * c.vt);
    const Real nl = n0 - change;
    const Real drain_density = nl + t.n_star;
    const Real integrated_traps = t.noia * std::log1p(change / drain_density) +
                                  change * (t.noib + 0.5 * t.noic * (n0 + nl));
    const Real length_factor = t.attenuation * c.noise_length * c.noise_length;
    Real inversion = t.thermal_energy * t.electron_charge * t.electron_charge * c.ueff * c.ids /
                     (c.cox * length_factor * c.mean_abulk) * integrated_traps;
    if (t.em > 0.0 && c.litl > 0.0) {
        const Real field_ratio = (c.excess / c.litl + t.em) / c.esat;
        if (field_ratio > 1.0) {
            const Real shortening = c.litl * std::log(field_ratio);
            const Real drain_traps = t.noia + nl * (t.noib + nl * t.noic);
            inversion += t.thermal_energy * c.ids * c.ids * shortening * drain_traps /
                         (c.width * length_factor * drain_density * drain_density);
        }
    }
    const Real weak = t.thermal_energy * t.noia * c.ids * c.ids /
                      (t.attenuation * c.width * c.length * t.n_star * t.n_star);
    if (!(inversion > 0.0 && weak > 0.0)) return 0.0;
    // The harmonic combination avoids multiplying very small spectra
    const Real lower = std::min(inversion, weak);
    return lower / (1.0 + lower / std::max(inversion, weak));
}

}  // namespace kirimaspice::devices::bsim
