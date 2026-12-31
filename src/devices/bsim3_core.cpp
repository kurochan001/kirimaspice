// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "kirimaspice/devices/bsim3_core.hpp"

#include "kirimaspice/core/device_utils.hpp"
#include "kirimaspice/devices/bsim_equations.hpp"
#include "kirimaspice/devices/device_evaluation_error.hpp"
#include "kirimaspice/devices/mosfet_bsim4_params.hpp"
#include "temperature_text.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>
#include <string>

namespace kirimaspice::devices {
namespace {

using std::exp;
using std::log;
using std::max;
using std::min;
using std::sqrt;

// The constants of the Berkeley models
constexpr Real kEpsSi = kBsim4EpsSi;
constexpr Real kEpsOx = 3.453133e-11;
constexpr Real kCharge = kBsim4Charge;

Real thermal_voltage(Real temperature) { return bsim4_thermal_voltage(temperature); }

/// exp(-x/2) + 2 exp(-x), the fall of the short-channel effects with the
/// length over the characteristic length
template <typename T>
T short_channel_decay(const T& x) {
    const T e = exp(-0.5 * x);
    return e * (1.0 + 2.0 * e);
}

}  // namespace

BSIM3Core::BSIM3Core(const BSIM3Params& card, bool p_channel, Real temperature)
    : p_(card), type_(p_channel ? -1.0 : 1.0) {
    if (const char* error = p_.error()) throw std::domain_error(std::string("BSIM3: ") + error);

    // Defaults that follow from other parameters of the card (A.2 to A.7)
    const auto fill = [&](Real BSIM3Params::* parameter, Real value) {
        if (std::isnan(p_.*parameter)) p_.*parameter = value;
    };
    fill(&BSIM3Params::toxm, p_.tox);
    fill(&BSIM3Params::dsub, p_.drout);
    fill(&BSIM3Params::uc, p_.mobmod == 3 ? -0.0465 : -4.65e-11);
    fill(&BSIM3Params::uc1, p_.mobmod == 3 ? -0.056 : -5.6e-11);
    fill(&BSIM3Params::cjswg, p_.cjsw);
    fill(&BSIM3Params::mjswg, p_.mjsw);
    fill(&BSIM3Params::pbswg, p_.pbsw);
    fill(&BSIM3Params::noia, p_channel ? 9.9e18 : 1e20);
    fill(&BSIM3Params::noib, p_channel ? 2.4e3 : 5e4);
    fill(&BSIM3Params::noic, p_channel ? 1.4e-12 : -1.4e-12);
    cox_ = kEpsOx / p_.tox;
    const auto overlap = [&](Real lightly_doped) {
        return !std::isnan(p_.dlc) && p_.dlc > 0.0 ? max(p_.dlc * cox_ - lightly_doped, 0.0) : 0.6 * p_.xj * cox_;
    };
    fill(&BSIM3Params::cgso, overlap(p_.cgsl));
    fill(&BSIM3Params::cgdo, overlap(p_.cgdl));
    // The part of the gate over the field oxide, as in BSIM4 and in ngspice-47
    fill(&BSIM3Params::cgbo, 2.0 * cox_ * (std::isnan(p_.dwc) ? p_.wint : p_.dwc));
    fill(&BSIM3Params::cf, 2.0 * kEpsOx / std::numbers::pi * std::log(1.0 + 4e-7 / p_.tox));

    leff_ = p_.get_leff();
    weff_ = p_.get_weff();
    leff_cv_ = p_.get_leff_cv();
    weff_cv_ = p_.get_weff_cv();
    bsim::apply_binning(p_, leff_, weff_);
    if (const char* error = p_.error()) {
        throw std::domain_error(std::string("BSIM3: ") + error + " with the binning terms added");
    }

    // Doping, surface potential and body effect (A.10)
    if (std::isnan(p_.nch)) {
        p_.nch = std::isnan(p_.gamma1) ? 1.7e17
                                       : std::pow(p_.gamma1 * cox_, 2) / (2.0 * kCharge * kEpsSi) * 1e-6;
    }
    const Real vtm0 = thermal_voltage(p_.tnom);
    const Real ni = bsim::intrinsic_density(p_.tnom, vtm0);
    phi_ = 2.0 * vtm0 * std::log(p_.nch / ni);
    if (!(phi_ > 0.0)) throw std::domain_error("BSIM3: NCH is below the intrinsic density");
    sqrt_phi_ = std::sqrt(phi_);
    vbi_ = vtm0 * std::log(p_.nch * 1e20 / (ni * ni));
    xdep0_ = std::sqrt(2.0 * kEpsSi * phi_ / (kCharge * p_.nch * 1e6));
    cdep0_ = std::sqrt(kCharge * kEpsSi * p_.nch * 1e6 / (2.0 * phi_));
    if (std::isnan(p_.k1) && std::isnan(p_.k2)) {
        const auto [k1, k2] = bsim::body_effect(phi_, cox_, p_.nch, p_.nsub, p_.xt, p_.vbm,
                                                p_.gamma1, p_.gamma2, p_.vbx);
        p_.k1 = k1;
        p_.k2 = k2;
        p_.vbm = -std::abs(p_.vbm);
    }
    fill(&BSIM3Params::k1, 0.53);
    fill(&BSIM3Params::k2, -0.0186);
    if (std::isnan(p_.vth0)) {
        fill(&BSIM3Params::vfb, -1.0);
        vth0_ = p_.vfb + phi_ + p_.k1 * sqrt_phi_;
        p_.vth0 = type_ * vth0_;
    } else {
        vth0_ = type_ * p_.vth0;
        fill(&BSIM3Params::vfb, vth0_ - phi_ - p_.k1 * sqrt_phi_);
    }
    k1ox_ = p_.k1 * p_.tox / p_.toxm;
    k2ox_ = p_.k2 * p_.tox / p_.toxm;
    vbc_ = -30.0;
    if (p_.k2 < 0.0) vbc_ = std::clamp(0.9 * (phi_ - std::pow(0.5 * p_.k1 / p_.k2, 2)), -30.0, -3.0);
    vbc_ = min(vbc_, p_.vbm);

    length_scale_ = std::sqrt(kEpsSi / cox_);
    litl_ = std::sqrt(3.0 * p_.xj * p_.tox);
    const Real lt0 = length_scale_ * std::sqrt(xdep0_);
    dibl_ = short_channel_decay(p_.dsub * leff_ / lt0);
    theta_rout_ = p_.pdiblc1 * short_channel_decay(p_.drout * leff_ / lt0) + p_.pdiblc2;
    poly_onset_ = p_.vfb + phi_;
    poly_scale_ = 1e6 * kCharge * kEpsSi * p_.ngate / (cox_ * cox_);
    debye_ = std::sqrt(kEpsSi * vtm0 / (kCharge * p_.nch * 1e6)) / 3.0;
    acde_ = p_.acde * std::pow(p_.nch / 2e16, -0.25);
    lateral_ = k1ox_ * (std::sqrt(1.0 + p_.nlx / leff_) - 1.0) * sqrt_phi_;
    cv_abulk_ = 1.0 + std::pow(p_.clc / leff_cv_, p_.cle);

    set_temperature(temperature);
}

void BSIM3Core::set_temperature(Real temperature) {
    if (!(temperature > 0.0)) throw std::runtime_error("Temperature must be positive (in Kelvin)");
    temperature_ = temperature;
    vt_ = thermal_voltage(temperature);
    const Real ratio = temperature / p_.tnom, rise = ratio - 1.0;
    vth_shift_ = (p_.kt1 + p_.kt1l / leff_) * rise;
    vth_shift_bulk_ = p_.kt2 * rise;
    u0_ = (p_.u0 > 1.0 ? p_.u0 * 1e-4 : p_.u0) * std::pow(ratio, p_.ute);
    ua_ = p_.ua + p_.ua1 * rise;
    ub_ = p_.ub + p_.ub1 * rise;
    uc_ = p_.uc + p_.uc1 * rise;
    vsat_ = p_.vsat - p_.at * rise;
    if (!(vsat_ > 0.0)) {
        throw DeviceEvaluationError("BSIM3: VSAT and AT give no positive saturation velocity at " +
                                    temperature_text(temperature));
    }
    rds0_ = max((p_.rdsw + p_.prt * rise) / std::pow(weff_ * 1e6, p_.wr), 0.0);

    // The flat band of the C-V models is that of the threshold without bias
    flat_band_ = threshold<Real>(0.0, 0.0, 0.0).vth - phi_ - k1ox_ * sqrt_phi_;

    // Junctions (9.4 to 9.7)
    const Real vtm0 = thermal_voltage(p_.tnom);
    junction_nvt_ = p_.nj * vt_;
    const Real scale = std::exp((core::silicon_band_gap(p_.tnom) / vtm0 - core::silicon_band_gap(temperature) / vt_ +
                                 p_.xti * std::log(ratio)) / p_.nj);
    const auto saturation = [&](Real area, Real perimeter) {
        // ngspice-47 gives a junction without area and perimeter 1e-14 A
        return area <= 0.0 && perimeter <= 0.0 ? 1e-14 : scale * (area * p_.js + perimeter * p_.jsw);
    };
    junction_is_ = {saturation(p_.ad, p_.pd), saturation(p_.as, p_.ps)};
}

template <typename T>
T BSIM3Core::bounded_body_bias(const T& vbs) const {
    if (vbs > 0.0) return vbs;
    // vbc + (t + sqrt(t^2 - 4 delta vbc)) / 2, written as vbs plus what the
    // limit adds: exactly 0 at vbs = 0
    constexpr Real delta = 0.001;
    const T t = vbs - vbc_ - delta;
    const T sum = t + sqrt(t * t - 4.0 * delta * vbc_);
    return vbs - delta * (sum + 2.0 * vbc_) / sum;
}

// B.1.1 and B.1.8, the swing factor n of B.1.2, and the bulk charge factor of
// B.1.4 as far as it does not depend on Vgsteff
template <typename T>
BSIM3Core::Channel<T> BSIM3Core::threshold(const T& vgs, const T& vds, const T& vbs) const {
    Channel<T> c;
    const bool depleted_gate = p_.ngate > 1e18 && p_.ngate < 1e25 && vgs > poly_onset_;
    c.vgs_eff = depleted_gate ? bsim::poly_depletion<T>(vgs, vgs - poly_onset_, poly_scale_) : vgs;
    c.vbseff = bounded_body_bias(vbs);
    if (c.vbseff > 0.0) {
        // Forward bias: continued with the same value and slope at zero
        c.phis = phi_ * phi_ / (phi_ + c.vbseff);
        c.sqrt_phis = phi_ * sqrt_phi_ / (phi_ + 0.5 * c.vbseff);
    } else {
        c.phis = phi_ - c.vbseff;
        c.sqrt_phis = sqrt(c.phis);
    }
    const T xdep = xdep0_ * c.sqrt_phis / sqrt_phi_;
    const T lt = length_scale_ * sqrt(xdep);
    const T theta = short_channel_decay<T>(p_.dvt1 * leff_ / (lt * bsim::positive_above_half<T>(p_.dvt2 * c.vbseff)));
    T rolloff = p_.dvt0 * theta;
    if (p_.dvt0w != 0.0) {
        rolloff += p_.dvt0w * short_channel_decay<T>(
            p_.dvt1w * weff_ * leff_ / (lt * bsim::positive_above_half<T>(p_.dvt2w * c.vbseff)));
    }
    const T narrow = (p_.k3 + p_.k3b * c.vbseff) * (p_.tox / (weff_ + p_.w0) * phi_);
    c.vth = vth0_ - p_.k1 * sqrt_phi_ + k1ox_ * c.sqrt_phis - k2ox_ * c.vbseff + lateral_ + narrow -
            rolloff * (vbi_ - phi_) - bsim::positive_dibl<T>(p_.eta0 + p_.etab * c.vbseff) * dibl_ * vds +
            vth_shift_ + vth_shift_bulk_ * c.vbseff;
    c.n = bsim::positive_above_half<T>(
        (p_.nfactor * kEpsSi / xdep + (p_.cdsc + p_.cdscd * vds + p_.cdscb * c.vbseff) * theta + p_.cit) / cox_);

    const T part = leff_ / (leff_ + 2.0 * sqrt(p_.xj * xdep));
    const T body = 0.5 * k1ox_ / c.sqrt_phis;
    c.abulk_unlimited = 1.0 + body * (p_.a0 * part + p_.b0 / (weff_ + p_.b1));
    c.abulk_slope = body * p_.a0 * p_.ags * part * part * part;
    c.abulk_body_bias = 1.0 / bsim::positive_above_tenth<T>(p_.keta * c.vbseff);
    c.abulk0 = bsim::positive_bulk_charge<T>(c.abulk_unlimited) * c.abulk_body_bias;
    return c;
}

template <typename T>
BSIM3Core::Channel<T> BSIM3Core::channel(const T& vgs, const T& vds, const T& vbs) const {
    auto c = threshold(vgs, vds, vbs);

    // B.1.2
    const T vgst = c.vgs_eff - c.vth;
    const T swing = 2.0 * c.n * vt_;
    const T ratio = max(vgst / swing, T(-300.0));
    const T charge = ratio > bsim::kExpThreshold ? vgst : swing * log1p(exp(ratio));
    c.vgsteff = charge / (1.0 + 2.0 * c.n * cox_ / cdep0_ * exp(min(2.0 * p_.voff / swing - ratio, T(300.0))));

    // B.1.9 and B.1.10
    c.weff = bsim::channel_width<T>(weff_, p_.dwg, p_.dwb, c.vgsteff, c.sqrt_phis - sqrt_phi_);
    c.rds = rds0_ * bsim::positive_above_tenth<T>(p_.prwg * c.vgsteff + p_.prwb * (c.sqrt_phis - sqrt_phi_));

    // Bulk charge (B.1.4)
    c.abulk = bsim::positive_bulk_charge<T>(c.abulk_unlimited - c.abulk_slope * c.vgsteff) * c.abulk_body_bias;

    // B.1.3
    const T field = (c.vgsteff + (p_.mobmod == 2 ? T(0.0) : 2.0 * c.vth)) / p_.tox;
    const T degradation = p_.mobmod == 3 ? field * (ua_ + ub_ * field) * (1.0 + uc_ * c.vbseff)
                                         : field * (ua_ + uc_ * c.vbseff + ub_ * field);
    c.ueff = u0_ / bsim::positive_mobility_degradation(degradation);

    // B.1.4 and B.1.5
    const T drive = c.vgsteff + 2.0 * vt_;
    c.esat_length = 2.0 * vsat_ / c.ueff * leff_;
    const T wvcox_rds = c.weff * vsat_ * cox_ * c.rds;
    const T lambda = bsim::saturation_lambda(p_.a1, p_.a2, c.vgsteff);
    c.vdsat = bsim::saturation_voltage(drive, c.abulk, c.esat_length, wvcox_rds, lambda);
    c.vdseff = bsim::effective_drain_voltage(c.vdsat, vds, p_.delta);

    // B.1.6. excess is the drain voltage across the region of velocity
    // saturation, and va the Early voltage of channel-length modulation and DIBL.
    const T excess = max(vds - c.vdseff, T(0.0));
    const T vasat = (c.esat_length + c.vdsat + 2.0 * wvcox_rds * c.vgsteff * (1.0 - 0.5 * c.abulk * c.vdsat / drive)) /
                    (2.0 / lambda - 1.0 + wvcox_rds * c.abulk);
    T va = vasat;
    if (excess > 0.0) {
        T inverse = 0.0;
        if (p_.pclm > 0.0) {
            inverse += p_.pclm * c.abulk * litl_ / (leff_ * (c.abulk + c.vgsteff / c.esat_length) * excess);
        }
        if (theta_rout_ > 0.0) {
            inverse += theta_rout_ * bsim::positive_above_tenth<T>(p_.pdiblcb * c.vbseff) *
                       (c.abulk * c.vdsat + drive) / (drive * drive);
        }
        const T gate = p_.pvag / c.esat_length * c.vgsteff;
        const T gate_factor = gate > -0.9 ? 1.0 + gate : (0.8 + gate) / (17.0 + 20.0 * gate);
        if (inverse > 0.0) va = vasat + gate_factor / inverse;
    }
    const T gche = c.ueff * cox_ * c.weff / leff_ * c.vgsteff * (1.0 - 0.5 * c.abulk * c.vdseff / drive) /
                   (1.0 + c.vdseff / c.esat_length);
    const T linear = gche / (1.0 + gche * c.rds) * c.vdseff * (1.0 + excess / va);
    c.ids = linear;
    if (p_.pscbe2 > 0.0 && excess > 0.0) {
        c.ids = linear * (1.0 + excess * p_.pscbe2 / leff_ * exp(-min(p_.pscbe1 * litl_ / excess, T(300.0))));
    }

    // B.1.7
    c.substrate = bsim::impact_ionization<T>(p_.alpha0 + p_.alpha1 * leff_, p_.beta0, leff_, excess) * linear;
    return c;
}

BSIM3OperatingPoint BSIM3Core::evaluate(const BSIM3Voltages& v) const {
    const auto vgs = BSIM3Value::variable(v.vgs, 0), vds = BSIM3Value::variable(v.vds, 1),
               vbs = BSIM3Value::variable(v.vbs, 2);
    // Below VDS = 0 the drain is the source of the channel
    const bool reverse = v.vds < 0.0;
    const auto c = reverse ? channel<BSIM3Value>(vgs - vds, -vds, vbs - vds) : channel(vgs, vds, vbs);
    BSIM3OperatingPoint op;
    op.ids = (reverse ? -p_.m : p_.m) * c.ids;
    (reverse ? op.source_substrate : op.drain_substrate) = p_.m * c.substrate;
    op.vth = c.vth.value;
    op.vdsat = c.vdsat.value;
    op.threshold = c;
    return op;
}

// B.2.3, for the channel of one device with VDS >= 0
template <typename T>
std::array<T, 4> BSIM3Core::channel_charges(const BSIM3Threshold<T>& c, const T& vds, const T& vbs) const {
    const Real oxide = cox_ * weff_cv_ * leff_cv_;
    const T abulk = c.abulk0 * cv_abulk_;
    const T body_bias = c.vbseff > 0.0 ? phi_ - c.phis : c.vbseff;

    // The charge of the bulk without an inversion layer, with accumulation below 0
    const auto bulk_charge = [&](const T& v) -> T { return v <= 0.0 ? v : bsim::depletion_voltage(k1ox_, v); };

    if (p_.capmod == 0) {
        const T depletion = c.vgs_eff - (vbs > 0.0 ? body_bias : vbs) - p_.vfbcv;
        const T drive = c.vgs_eff - (p_.vfbcv + phi_ + k1ox_ * c.sqrt_phis);
        if (depletion <= 0.0 || drive <= 0.0) {
            const T gate = oxide * bulk_charge(depletion);
            return {gate, 0.0, 0.0, -gate};
        }
        return bsim::inversion_charges<T>(drive, min(vds, drive / abulk), abulk, oxide,
                                          oxide * k1ox_ * c.sqrt_phis, p_.xpart, 0.0);
    }

    const T vgsteff = bsim::smooth_positive<T>(c.vgs_eff - c.vth - p_.voffcv, p_.noff * c.n * vt_);
    const T vgb = c.vgs_eff - body_bias;
    if (p_.capmod == 1) {
        const T field_charge = oxide * bulk_charge(vgb - flat_band_ - vgsteff);
        return bsim::inversion_charges<T>(vgsteff, min(vds, vgsteff / abulk), abulk, oxide, field_charge, p_.xpart);
    }

    T accumulation_oxide = oxide, inversion_oxide = oxide, drive = vgsteff;
    if (p_.capmod == 3) {
        // The charge layers under the oxide (4.4), in series with it
        const T field = acde_ * (vgb - flat_band_) / (1e8 * p_.tox);
        const T centroid = bsim::accumulation_centroid<T>(debye_, p_.tox, field);
        accumulation_oxide = oxide / (1.0 + cox_ * centroid / kEpsSi);
        const T surface = max((vgsteff + max(4.0 * (c.vth - flat_band_ - phi_), T(0.0))) / (2e8 * p_.tox), T(1e-20));
        const T layer = 1.9e-9 / (1.0 + exp(0.7 * log(surface)));
        inversion_oxide = oxide / (1.0 + cox_ * layer / kEpsSi);
        drive = bsim::centroid_drive(vgsteff, k1ox_, sqrt_phi_, p_.moin, vt_);
    }
    const T vfbeff = bsim::effective_flat_band(flat_band_, vgb);
    const T field_charge = accumulation_oxide *
                           (vfbeff - flat_band_ + bsim::depletion_voltage<T>(k1ox_, vgb - vfbeff - vgsteff));
    const T vd = bsim::effective_drain_voltage<T>(drive / abulk, vds, 0.02);
    return bsim::inversion_charges<T>(drive, vd, abulk, inversion_oxide, field_charge, p_.xpart);
}

// B.2.2, for the width of one device
template <typename T>
T BSIM3Core::overlap_charge(Real constant, Real lightly_doped, const T& v) const {
    const T linear = (constant + p_.cf) * weff_cv_ * v;
    if (p_.capmod == 0 || lightly_doped == 0.0) return linear;
    T depleted = min(v, T(0.0));
    if (p_.capmod != 1) {
        constexpr Real delta = 0.02;
        const T u = v + delta;
        const T root = sqrt(u * u + 4.0 * delta);
        // (u - root) / 2 without cancellation
        depleted = u > 0.0 ? -2.0 * delta / (u + root) : 0.5 * (u - root);
    }
    const T root = sqrt(1.0 - 4.0 * depleted / p_.ckappa);
    return linear + lightly_doped * weff_cv_ * (v - depleted + 2.0 * depleted / (1.0 + root));
}

BSIM3Charges BSIM3Core::gate_charges(const BSIM3Voltages& v, const BSIM3OperatingPoint* at_voltages) const {
    const auto vgs = BSIM3Value::variable(v.vgs, 0), vds = BSIM3Value::variable(v.vds, 1),
               vbs = BSIM3Value::variable(v.vbs, 2);
    // Of the channel, whose drain is the source of the device below VDS = 0
    const auto channel_at = [&](const BSIM3Value& gate, const BSIM3Value& drain, const BSIM3Value& bulk) {
        return at_voltages ? channel_charges<BSIM3Value>(at_voltages->threshold, drain, bulk)
                           : channel_charges<BSIM3Value>(threshold(gate, drain, bulk), drain, bulk);
    };
    const bool reverse = v.vds < 0.0;
    auto q = reverse ? channel_at(vgs - vds, -vds, vbs - vds) : channel_at(vgs, vds, vbs);
    if (reverse) std::swap(q[kBsim3Drain], q[kBsim3Source]);
    const auto add = [&](BSIM3Terminal other, const BSIM3Value& charge) {
        q[kBsim3Gate] += charge;
        q[other] -= charge;
    };
    add(kBsim3Source, overlap_charge(p_.cgso, p_.cgsl, vgs));
    add(kBsim3Drain, overlap_charge<BSIM3Value>(p_.cgdo, p_.cgdl, vgs - vds));
    add(kBsim3Bulk, p_.cgbo * leff_cv_ * (vgs - vbs));
    for (auto& charge : q) charge *= p_.m;
    return q;
}

BSIM3Charges BSIM3Core::charges(const BSIM3Voltages& v, const BSIM3OperatingPoint* at_voltages) const {
    auto q = gate_charges(v, at_voltages);
    for (const bool source : {false, true}) {
        const auto [charge, capacitance] = junction_charge(source, source ? v.vbs : v.vbs - v.vds);
        BSIM3Value junction(charge);
        junction.slope = {0.0, source ? 0.0 : -capacitance, capacitance};
        q[kBsim3Bulk] += junction;
        q[source ? kBsim3Source : kBsim3Drain] -= junction;
    }
    return q;
}

std::pair<Real, Real> BSIM3Core::junction_current(bool source, Real v) const {
    const Real is = junction_is_[source];
    if (!(is > 0.0)) return {0.0, 0.0};
    // Above the voltage of IJTH the current goes on along its tangent, and
    // without IJTH above exp(80), beyond any current of a junction
    const Real limit = junction_nvt_ * (p_.ijth > 0.0 ? std::log1p(p_.ijth / is) : 80.0);
    const Real slope = is / junction_nvt_ * std::exp(min(v, limit) / junction_nvt_);
    return {p_.m * (is * std::expm1(min(v, limit) / junction_nvt_) + slope * max(v - limit, 0.0)), p_.m * slope};
}

BSIM3Value BSIM3Core::junction(bool source, const BSIM3Voltages& v) const {
    const auto [current, conductance] = junction_current(source, source ? v.vbs : v.vbs - v.vds);
    BSIM3Value result(current);
    result.slope = {0.0, source ? 0.0 : -conductance, conductance};
    return result;
}

std::pair<Real, Real> BSIM3Core::junction_charge(bool source, Real v) const {
    const Real rise = temperature_ - p_.tnom;
    Real charge = 0.0, capacitance = 0.0;
    const auto add = [&](Real size, Real density, Real potential, Real grading, Real tc, Real tp) {
        const Real c0 = size * density * max(1.0 + tc * rise, 0.0);
        if (!(c0 > 0.0)) return;
        const auto part = core::depletion(v, c0, max(potential - tp * rise, 0.01), grading, 0.0);
        charge += p_.m * part.q;
        capacitance += p_.m * part.c;
    };
    const Real perimeter = source ? p_.ps : p_.pd;
    const Real gate_edge = min(perimeter, weff_);
    add(source ? p_.as : p_.ad, p_.cj, p_.pb, p_.mj, p_.tcj, p_.tpb);
    add(perimeter - gate_edge, p_.cjsw, p_.pbsw, p_.mjsw, p_.tcjsw, p_.tpbsw);
    add(gate_edge, p_.cjswg, p_.pbswg, p_.mjswg, p_.tcjswg, p_.tpbswg);
    return {charge, capacitance};
}

// 8.1.2, the flicker noise of the BSIM3 model of one device at 1 Hz. The
// overdrive and the drain voltage are the effective ones, and the two regions
// are always combined, as ngspice-47 does; the manual changes over at
// VGS = VTH + 0.1 V.
Real BSIM3Core::flicker_noise(const Channel<Real>& c, Real vds) const {
    const Real length = leff_ - 2.0 * p_.lintnoi;
    if (!(length > 0.0)) return 0.0;
    return bsim::unified_flicker_noise(
        {c.ids, c.vgsteff, max(vds - c.vdseff, 0.0), c.vdseff, c.abulk,
         c.abulk * bsim::positive_above_tenth<Real>(p_.keta * c.vbseff), c.ueff, c.esat_length / leff_,
         c.weff, leff_, length, cox_, litl_, vt_},
        {p_.noia, p_.noib, p_.noic, p_.em, 2e14, vt_, 1e8, kCharge});
}

BSIM3NoiseOperatingPoint BSIM3Core::noise(const BSIM3Voltages& v) const {
    const bool reverse = v.vds < 0.0;
    const Real vgs = reverse ? v.vgs - v.vds : v.vgs, vds = std::abs(v.vds), vbs = reverse ? v.vbs - v.vds : v.vbs;
    const auto c = channel<Real>(vgs, vds, vbs);
    const auto op = evaluate({vgs, vds, vbs});
    const auto& [gm, gds, gmb] = op.ids.slope;

    // 8.2 and 8.3
    BSIM3NoiseOperatingPoint result;
    const Real transconductance = std::abs(gm + gds + gmb);
    if (p_.noimod == 2 || p_.noimod == 4) {
        const auto q = channel_charges<Real>(c, vds, vbs);
        const Real mobile = c.ueff * std::abs(q[kBsim3Drain] + q[kBsim3Source]);
        result.thermal_conductance = p_.m * mobile / (leff_ * leff_ + mobile * c.rds);
    } else if (p_.noimod >= 5) {
        const Real saturation = min(vds, c.vdsat) / c.vdsat;
        result.thermal_conductance = 2.0 / 3.0 * transconductance * (1.5 - 0.5 * saturation);
    } else {
        result.thermal_conductance = 2.0 / 3.0 * transconductance;
    }
    // 8.1
    if (p_.noimod == 2 || p_.noimod == 3 || p_.noimod == 6) {
        result.flicker_power = p_.m * flicker_noise(c, vds);
    } else if (p_.kf > 0.0 && c.ids > 0.0) {
        result.flicker_power = p_.m * p_.kf * std::pow(c.ids, p_.af) / (cox_ * leff_ * leff_);
    }
    return result;
}

}  // namespace kirimaspice::devices
