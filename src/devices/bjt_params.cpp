// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "kirimaspice/devices/bjt_params.hpp"

#include "kirimaspice/core/constants.hpp"
#include "kirimaspice/core/device_utils.hpp"
#include "kirimaspice/devices/device_evaluation_error.hpp"
#include "temperature_text.hpp"

#include <cmath>

namespace kirimaspice::devices {

Real BJTParams::* bjt_parameter(const std::string& key) {
    using P = BJTParams;
    static const std::map<std::string, Real P::*> parameters = {
        {"is", &P::is}, {"ibe", &P::ibe}, {"ibc", &P::ibc}, {"bf", &P::beta_f}, {"beta_f", &P::beta_f},
        {"nf", &P::nf}, {"n", &P::nf}, {"br", &P::beta_r}, {"beta_r", &P::beta_r}, {"nr", &P::nr},
        {"ise", &P::ise}, {"ne", &P::ne}, {"isc", &P::isc}, {"nc", &P::nc},
        {"vaf", &P::vaf}, {"va", &P::vaf}, {"var", &P::var}, {"vb", &P::var},
        {"ikf", &P::ikf}, {"ik", &P::ikf}, {"ikr", &P::ikr}, {"nkf", &P::nkf}, {"nk", &P::nkf},
        {"iss", &P::iss}, {"ns", &P::ns}, {"subs", &P::subs},
        {"rb", &P::rb}, {"rbm", &P::rbm}, {"irb", &P::irb}, {"re", &P::re}, {"rc", &P::rc},
        {"cje", &P::cje}, {"vje", &P::vje}, {"pe", &P::vje}, {"mje", &P::mje}, {"me", &P::mje},
        {"cjc", &P::cjc}, {"vjc", &P::vjc}, {"pc", &P::vjc}, {"mjc", &P::mjc}, {"mc", &P::mjc}, {"xcjc", &P::xcjc},
        {"cjs", &P::cjs}, {"ccs", &P::cjs}, {"csub", &P::cjs}, {"vjs", &P::vjs}, {"ps", &P::vjs},
        {"mjs", &P::mjs}, {"ms", &P::mjs}, {"fc", &P::fc},
        {"tf", &P::tf}, {"xtf", &P::xtf}, {"vtf", &P::vtf}, {"itf", &P::itf}, {"ptf", &P::ptf}, {"tr", &P::tr},
        {"rco", &P::rco}, {"vo", &P::vo}, {"gamma", &P::gamma}, {"qco", &P::qco}, {"quasimod", &P::quasimod},
        {"vg", &P::vg}, {"cn", &P::cn}, {"d", &P::d}, {"c2", &P::c2}, {"c4", &P::c4},
        {"kf", &P::kf}, {"af", &P::af}, {"ff", &P::ff},
        {"tnom", &P::tnom}, {"tref", &P::tnom}, {"xti", &P::xti}, {"xtb", &P::xtb}, {"eg", &P::eg},
        {"tlev", &P::tlev}, {"tlevc", &P::tlevc},
        {"tbf1", &P::tbf1}, {"tbf2", &P::tbf2}, {"tbr1", &P::tbr1}, {"tbr2", &P::tbr2},
        {"tis1", &P::tis1}, {"tis2", &P::tis2}, {"tise1", &P::tise1}, {"tise2", &P::tise2},
        {"tisc1", &P::tisc1}, {"tisc2", &P::tisc2}, {"tiss1", &P::tiss1}, {"tiss2", &P::tiss2},
        {"tnf1", &P::tnf1}, {"tnf2", &P::tnf2}, {"tnr1", &P::tnr1}, {"tnr2", &P::tnr2},
        {"tne1", &P::tne1}, {"tne2", &P::tne2}, {"tnc1", &P::tnc1}, {"tnc2", &P::tnc2},
        {"tns1", &P::tns1}, {"tns2", &P::tns2},
        {"tvaf1", &P::tvaf1}, {"tvaf2", &P::tvaf2}, {"tvar1", &P::tvar1}, {"tvar2", &P::tvar2},
        {"tikf1", &P::tikf1}, {"tikf2", &P::tikf2}, {"tikr1", &P::tikr1}, {"tikr2", &P::tikr2},
        {"trb1", &P::trb1}, {"trb", &P::trb1}, {"trb2", &P::trb2}, {"trm1", &P::trm1}, {"trm2", &P::trm2},
        {"trbm1", &P::trm1}, {"trbm2", &P::trm2},
        {"tirb1", &P::tirb1}, {"tirb2", &P::tirb2},
        {"tre1", &P::tre1}, {"tre", &P::tre1}, {"tre2", &P::tre2},
        {"trc1", &P::trc1}, {"trc", &P::trc1}, {"trc2", &P::trc2},
        {"ttf1", &P::ttf1}, {"ttf2", &P::ttf2}, {"titf1", &P::titf1}, {"titf2", &P::titf2},
        {"ttr1", &P::ttr1}, {"ttr2", &P::ttr2},
        {"tmje1", &P::tmje1}, {"tmje2", &P::tmje2}, {"tmjc1", &P::tmjc1}, {"tmjc2", &P::tmjc2},
        {"tmjs1", &P::tmjs1}, {"tmjs2", &P::tmjs2},
        {"cte", &P::cte}, {"ctc", &P::ctc}, {"cts", &P::cts},
        {"tvje", &P::tvje}, {"tvjc", &P::tvjc}, {"tvjs", &P::tvjs},
    };
    const auto found = parameters.find(key);
    return found == parameters.end() ? nullptr : found->second;
}

bool set_bjt_parameter(BJTParams& params, const std::string& key, Real value) {
    using P = BJTParams;
    const auto parameter = bjt_parameter(key);
    if (!parameter) return false;
    // Values that say nothing: the parameter keeps its default and is named as not used
    const bool positive = parameter == &P::vjs || parameter == &P::ns || parameter == &P::ibe || parameter == &P::ibc;
    if (positive && !(value > 0.0)) return false;
    if ((parameter == &P::iss || parameter == &P::ptf || parameter == &P::xcjc) && !(value >= 0.0)) return false;
    if (parameter == &P::xcjc && value > 1.0) return false;
    if (parameter == &P::subs && value != 1.0 && value != -1.0) return false;
    params.*parameter = parameter == &P::tnom ? core::celsius_to_kelvin(value) : value;
    return true;
}

const char* BJTParams::error() const {
    if (!(is > 0.0)) return "IS must be above 0";
    if (!(beta_f > 0.0) || !(beta_r > 0.0)) return "BF and BR must be above 0";
    if (!(nf > 0.0) || !(nr > 0.0) || !(ne > 0.0) || !(nc > 0.0)) return "NF, NR, NE and NC must be above 0";
    if (!(nkf > 0.0)) return "NKF must be above 0";
    if (iss < 0.0 || !(ns > 0.0)) return "ISS must be nonnegative and NS positive";
    if (ptf < 0.0) return "PTF must be nonnegative";
    if (rco > 0.0 && (!(vo > 0.0) || gamma < 0.0 || qco < 0.0)) return "VO must be above 0, GAMMA and QCO nonnegative";
    if (quasimod != 0.0 && quasimod != 1.0) return "QUASIMOD must be 0 or 1";
    if (tlev != 0.0 && tlev != 1.0 && tlev != 3.0) return "TLEV must be 0, 1 or 3";
    if (tlevc != 0.0 && tlevc != 1.0) return "TLEVC must be 0 or 1";
    return nullptr;
}

BJTParams BJTParams::at(Real temp, bool pnp) const {
    BJTParams p = *this;
    const Real rise = temp - tnom, ratio = temp / tnom, vt = core::compute_thermal_voltage(temp);
    const auto quadratic = [&](Real first, Real second) { return 1.0 + rise * (first + rise * second); };
    // A parameter times 1 + T1 dT + T2 dT^2, which must not change its sign
    const auto scale = [&](Real& value, Real first, Real second, const char* name) {
        const Real factor = quadratic(first, second);
        if (value != 0.0 && !(factor > 0.0)) {
            throw DeviceEvaluationError(std::string(name) + " is not above 0 at " + temperature_text(temp));
        }
        value *= factor;
    };
    if (!(p.rbm >= 0.0)) p.rbm = rb;
    if (ise == 0.0) p.ise = c2 * is;
    if (isc == 0.0) p.isc = c4 * is;
    scale(p.vaf, tvaf1, tvaf2, "VAF");
    scale(p.var, tvar1, tvar2, "VAR");
    scale(p.ikf, tikf1, tikf2, "IKF");
    scale(p.ikr, tikr1, tikr2, "IKR");
    scale(p.rb, trb1, trb2, "RB");
    scale(p.rbm, trm1, trm2, "RBM");
    scale(p.irb, tirb1, tirb2, "IRB");
    scale(p.nf, tnf1, tnf2, "NF");
    scale(p.nr, tnr1, tnr2, "NR");
    scale(p.ne, tne1, tne2, "NE");
    scale(p.nc, tnc1, tnc2, "NC");
    scale(p.ns, tns1, tns2, "NS");
    scale(p.tf, ttf1, ttf2, "TF");
    scale(p.itf, titf1, titf2, "ITF");
    scale(p.tr, ttr1, ttr2, "TR");
    scale(p.mje, tmje1, tmje2, "MJE");
    scale(p.mjc, tmjc1, tmjc2, "MJC");
    scale(p.mjs, tmjs1, tmjs2, "MJS");

    // The saturation currents. With r = T/TNOM and f = EG/Vt (r - 1) + XTI ln r:
    //   IS(T) = IS exp(f), the emission coefficients not in it, and ISS too
    //   IBE(T) = IBE exp(f/NF), IBC(T) = IBC exp(f/NR)
    //   ISE(T) = ISE exp(f/NE) / b, ISC(T) = ISC exp(f/NC) / b
    //   BF(T) = BF b, BR(T) = BR b, unless they have coefficients
    // with b = r^XTB, or 1 + XTB dT for TLEV = 1. With TLEV = 3 each current
    // is raised to the power 1 + T1 dT + T2 dT^2 instead, and b = 1.
    // At T = TNOM f = 0 and b = 1 exactly.
    const Real f = eg / vt * (ratio - 1.0) + xti * std::log(ratio);
    const Real b = tlev == 0.0 ? std::pow(ratio, xtb) : tlev == 1.0 ? 1.0 + xtb * rise : 1.0;
    if (!(b > 0.0)) throw DeviceEvaluationError("BF is not above 0 at " + temperature_text(temp));
    const auto saturation = [&](Real& current, Real n, Real beta, Real first, Real second) {
        if (tlev != 3.0) current *= std::exp(f / n) / beta;
        else if (current > 0.0) current = std::pow(current, quadratic(first, second));
    };
    saturation(p.is, 1.0, 1.0, tis1, tis2);
    saturation(p.ibe, nf, 1.0, tis1, tis2);
    saturation(p.ibc, nr, 1.0, tis1, tis2);
    saturation(p.iss, 1.0, 1.0, tiss1, tiss2);
    saturation(p.ise, ne, b, tise1, tise2);
    saturation(p.isc, nc, b, tisc1, tisc2);
    if (tbf1 != 0.0 || tbf2 != 0.0) scale(p.beta_f, tbf1, tbf2, "BF");
    else p.beta_f *= b;
    if (tbr1 != 0.0 || tbr2 != 0.0) scale(p.beta_r, tbr1, tbr2, "BR");
    else p.beta_r *= b;

    // The depletion layers: SPICE's law, or with TLEVC = 1 straight lines
    const auto depletion_layer = [&](Real& cj, Real& vj, Real m, Real cj_slope, Real vj_slope, const char* name) {
        const Real vj_tnom = vj;
        if (tlevc == 1.0) {
            vj -= vj_slope * rise;
            cj *= 1.0 + cj_slope * rise;
        } else {
            vj = core::junction_potential_at(vj_tnom, temp, tnom);
            cj = core::depletion_capacitance_at(cj, vj_tnom, vj, m, temp, tnom);
        }
        if (tlevc == 1.0 && (cj < 0.0 || (cj > 0.0 && !(vj > 0.0)))) {
            throw DeviceEvaluationError(std::string(name) + " or its potential is not above 0 at " +
                                        temperature_text(temp));
        }
    };
    depletion_layer(p.cje, p.vje, p.mje, cte, tvje, "CJE");
    depletion_layer(p.cjc, p.vjc, p.mjc, ctc, tvjc, "CJC");
    depletion_layer(p.cjs, p.vjs, p.mjs, cts, tvjs, "CJS");

    // The epitaxial layer: RCO(T) = RCO r^CN by the mobility, VO(T) = VO r^(CN - D)
    // by the mobility and the saturation velocity, GAMMA(T) as the square of
    // the intrinsic density
    if (rco > 0.0 && quasimod == 1.0) {
        const Real mobility = mobility_exponent(pnp);
        p.rco *= std::pow(ratio, mobility);
        p.vo *= std::pow(ratio, mobility - velocity_exponent(pnp));
        p.gamma *= ratio * ratio * ratio * std::exp(vg / vt * (ratio - 1.0));
    }

    // The size. AREAB belongs to the base-collector junction of a vertical
    // transistor and AREAC to its substrate; a lateral one has them the other
    // way round. ISS has AREA, unless the junctions have their own currents.
    const bool vertical = subs == 0.0 ? !pnp : subs == 1.0;
    const Real size = area * copies;
    const Real base_side = std::isnan(areab) ? size : areab * copies;
    const Real collector_side = std::isnan(areac) ? size : areac * copies;
    const Real bc = vertical ? base_side : collector_side, sub = vertical ? collector_side : base_side;
    for (Real* extensive : {&p.is, &p.ibe, &p.ise, &p.ikf, &p.ikr, &p.irb, &p.itf, &p.cje, &p.qco}) *extensive *= size;
    for (Real* extensive : {&p.ibc, &p.isc, &p.cjc}) *extensive *= bc;
    p.iss *= std::isnan(ibe) ? size : sub;
    p.cjs *= sub;
    for (Real* resistance : {&p.rb, &p.rbm, &p.re, &p.rc, &p.rco}) *resistance /= size;
    // The flicker noise KF |Ib|^AF of M transistors with Ib / M each
    p.kf *= std::pow(copies, 1.0 - af);
    if (std::isnan(p.ibe)) p.ibe = p.is;
    if (std::isnan(p.ibc)) p.ibc = p.is;
    return p;
}

BJTParams bjt_params_from_model(const std::map<std::string, Real>& model_params,
                                std::vector<std::string>* unused) {
    BJTParams params;
    for (const auto& [key, value] : model_params) {
        if (!set_bjt_parameter(params, key, value) && unused) {
            unused->push_back(key);
        }
    }
    return params;
}

}  // namespace kirimaspice::devices
