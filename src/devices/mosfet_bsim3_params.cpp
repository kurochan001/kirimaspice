// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "kirimaspice/devices/mosfet_bsim3_params.hpp"

#include "kirimaspice/core/constants.hpp"

#include <cmath>
#include <set>
#include <string_view>

namespace kirimaspice::devices {
namespace {

using P = BSIM3Params;

/// The parameters of a card that are numbers (appendix A). The second list
/// holds those that can be binned (appendix D).
const std::map<std::string, Real P::*>& card_parameters() {
    static const std::map<std::string, Real P::*> parameters = {
        {"tox", &P::tox}, {"toxm", &P::toxm}, {"xj", &P::xj}, {"gamma1", &P::gamma1}, {"gamma2", &P::gamma2},
        {"nch", &P::nch}, {"nsub", &P::nsub}, {"vbx", &P::vbx}, {"xt", &P::xt},
        {"vth0", &P::vth0}, {"vtho", &P::vth0}, {"vto", &P::vth0}, {"vfb", &P::vfb},
        {"k1", &P::k1}, {"k2", &P::k2}, {"k3", &P::k3}, {"k3b", &P::k3b}, {"w0", &P::w0}, {"nlx", &P::nlx},
        {"vbm", &P::vbm}, {"dvt0", &P::dvt0}, {"dvt1", &P::dvt1}, {"dvt2", &P::dvt2},
        {"dvt0w", &P::dvt0w}, {"dvt1w", &P::dvt1w}, {"dvt2w", &P::dvt2w},
        {"u0", &P::u0}, {"uo", &P::u0}, {"ua", &P::ua}, {"ub", &P::ub}, {"uc", &P::uc}, {"vsat", &P::vsat},
        {"a0", &P::a0}, {"ags", &P::ags}, {"b0", &P::b0}, {"b1", &P::b1}, {"keta", &P::keta},
        {"a1", &P::a1}, {"a2", &P::a2}, {"rdsw", &P::rdsw}, {"prwb", &P::prwb}, {"prwg", &P::prwg}, {"wr", &P::wr},
        {"wint", &P::wint}, {"lint", &P::lint}, {"dwg", &P::dwg}, {"dwb", &P::dwb},
        {"voff", &P::voff}, {"nfactor", &P::nfactor}, {"eta0", &P::eta0}, {"etab", &P::etab}, {"dsub", &P::dsub},
        {"cit", &P::cit}, {"cdsc", &P::cdsc}, {"cdscb", &P::cdscb}, {"cdscd", &P::cdscd},
        {"pclm", &P::pclm}, {"pdiblc1", &P::pdiblc1}, {"pdiblc2", &P::pdiblc2}, {"pdiblcb", &P::pdiblcb},
        {"drout", &P::drout}, {"pscbe1", &P::pscbe1}, {"pscbe2", &P::pscbe2}, {"pvag", &P::pvag},
        {"delta", &P::delta}, {"ngate", &P::ngate}, {"alpha0", &P::alpha0}, {"alpha1", &P::alpha1},
        {"beta0", &P::beta0}, {"rsh", &P::rsh}, {"js", &P::js}, {"jsw", &P::jsw}, {"jssw", &P::jsw},
        {"ijth", &P::ijth},
        {"xpart", &P::xpart}, {"cgso", &P::cgso}, {"cgdo", &P::cgdo}, {"cgbo", &P::cgbo},
        {"cgsl", &P::cgsl}, {"cgs1", &P::cgsl}, {"cgdl", &P::cgdl}, {"cgd1", &P::cgdl},
        {"ckappa", &P::ckappa}, {"cf", &P::cf}, {"clc", &P::clc}, {"cle", &P::cle}, {"dlc", &P::dlc}, {"dwc", &P::dwc},
        {"vfbcv", &P::vfbcv}, {"noff", &P::noff}, {"voffcv", &P::voffcv}, {"acde", &P::acde}, {"moin", &P::moin},
        {"cj", &P::cj}, {"mj", &P::mj}, {"pb", &P::pb}, {"cjsw", &P::cjsw}, {"mjsw", &P::mjsw}, {"pbsw", &P::pbsw},
        {"cjswg", &P::cjswg}, {"mjswg", &P::mjswg}, {"pbswg", &P::pbswg},
        {"wl", &P::wl}, {"wln", &P::wln}, {"ww", &P::ww}, {"wwn", &P::wwn}, {"wwl", &P::wwl},
        {"ll", &P::ll}, {"lln", &P::lln}, {"lw", &P::lw}, {"lwn", &P::lwn}, {"lwl", &P::lwl},
        {"llc", &P::llc}, {"lwc", &P::lwc}, {"lwlc", &P::lwlc},
        {"wlc", &P::wlc}, {"wwc", &P::wwc}, {"wwlc", &P::wwlc},
        {"ute", &P::ute}, {"kt1", &P::kt1}, {"kt1l", &P::kt1l}, {"kt2", &P::kt2},
        {"ua1", &P::ua1}, {"ub1", &P::ub1}, {"uc1", &P::uc1}, {"at", &P::at}, {"prt", &P::prt},
        {"nj", &P::nj}, {"xti", &P::xti}, {"tpb", &P::tpb}, {"tpbsw", &P::tpbsw}, {"tpbswg", &P::tpbswg},
        {"tcj", &P::tcj}, {"tcjsw", &P::tcjsw}, {"tcjswg", &P::tcjswg},
        {"noia", &P::noia}, {"noib", &P::noib}, {"noic", &P::noic}, {"em", &P::em},
        {"af", &P::af}, {"ef", &P::ef}, {"kf", &P::kf}, {"lintnoi", &P::lintnoi},
        {"w", &P::w}, {"l", &P::l}, {"as", &P::as}, {"ad", &P::ad}, {"ps", &P::ps}, {"pd", &P::pd},
        {"nrs", &P::nrs}, {"nrd", &P::nrd}};
    return parameters;
}

bool can_be_binned(const std::string& name) {
    static const std::set<std::string> names = {
        "cdsc", "cdscb", "cdscd", "cit", "nfactor", "xj", "vsat", "at", "a0", "ags", "a1", "a2", "keta",
        "nsub", "nch", "ngate", "gamma1", "gamma2", "vbx", "vbm", "xt", "k1", "kt1", "kt1l", "kt2", "k2", "k3",
        "k3b", "w0", "nlx", "dvt0", "dvt1", "dvt2", "dvt0w", "dvt1w", "dvt2w", "drout", "dsub", "vth0", "ua",
        "ua1", "ub", "ub1", "uc", "uc1", "u0", "ute", "voff", "delta", "rdsw", "prwg", "prwb", "prt", "eta0",
        "etab", "pclm", "pdiblc1", "pdiblc2", "pdiblcb", "pscbe1", "pscbe2", "pvag", "wr", "dwg", "dwb", "b0",
        "b1", "cgsl", "cgdl", "ckappa", "cf", "clc", "cle", "alpha0", "alpha1", "beta0", "vfbcv", "vfb", "acde",
        "moin", "noff", "voffcv"};
    return names.contains(name);
}

/// The offset of a length or width (B.1.9, B.2.1) from its constant part and
/// its coefficients of L^-ln, W^-wn and their product.
Real dimension_offset(const P& p, Real constant, Real length, Real width, Real both, Real ln, Real wn) {
    const Real by_length = std::pow(p.l, -ln), by_width = std::pow(p.w, -wn);
    return constant + length * by_length + width * by_width + both * by_length * by_width;
}

Real given_or(Real value, Real otherwise) { return std::isnan(value) ? otherwise : value; }

}  // namespace

Real BSIM3Params::* bsim3_card_parameter(const std::string& name) {
    const auto found = card_parameters().find(name);
    return found == card_parameters().end() ? nullptr : found->second;
}

Real BSIM3Params::get_leff() const { return l - 2.0 * dimension_offset(*this, lint, ll, lw, lwl, lln, lwn); }
Real BSIM3Params::get_weff() const { return w - 2.0 * dimension_offset(*this, wint, wl, ww, wwl, wln, wwn); }
Real BSIM3Params::get_leff_cv() const {
    return l - 2.0 * dimension_offset(*this, given_or(dlc, lint), given_or(llc, ll), given_or(lwc, lw),
                                      given_or(lwlc, lwl), lln, lwn);
}
Real BSIM3Params::get_weff_cv() const {
    return w - 2.0 * dimension_offset(*this, given_or(dwc, wint), given_or(wlc, wl), given_or(wwc, ww),
                                      given_or(wwlc, wwl), wln, wwn);
}

const char* BSIM3Params::error() const {
    if (!(tox > 0.0)) return "TOX must be positive";
    if (!std::isnan(toxm) && !(toxm > 0.0)) return "TOXM must be positive";
    if (!(l > 0.0)) return "L must be positive";
    if (!(w > 0.0)) return "W must be positive";
    if (!(get_leff() > 0.0)) return "the effective channel length L - 2 LINT is not positive";
    if (!(get_weff() > 0.0)) return "the effective channel width W - 2 WINT is not positive";
    if (!(get_leff_cv() > 0.0)) return "the effective channel length L - 2 DLC is not positive";
    if (!(get_weff_cv() > 0.0)) return "the effective channel width W - 2 DWC is not positive";
    if (!(u0 > 0.0)) return "U0 must be positive";
    if (!(vsat > 0.0)) return "VSAT must be positive";
    if (!(delta >= 0.0)) return "DELTA must not be negative";
    if (!(tnom > 0.0)) return "TNOM must be above absolute zero";
    if (!std::isnan(nch) && !(nch > 0.0)) return "NCH must be positive";
    if (!(nsub > 0.0)) return "NSUB must be positive";
    if (!(xj > 0.0)) return "XJ must be positive";
    if (ngate < 0.0 || ngate > 1e25) return "NGATE must be from 0 to 1e25";
    if (ijth < 0.0) return "IJTH must not be negative";
    if (!(m > 0.0)) return "M must be positive";
    if (mobmod < 1 || mobmod > 3) return "MOBMOD must be 1, 2 or 3";
    if (capmod < 0 || capmod > 3) return "CAPMOD must be 0, 1, 2 or 3";
    if (noimod < 1 || noimod > 6) return "NOIMOD must be 1 to 6";
    return nullptr;
}

// Dopings, and their binning terms, are per cm^3. A value above the largest
// plausible one is per m^3 (ngspice-47, runs of 2026-12-25).
static Real per_cm3(const std::string& parameter, Real value) {
    const Real largest = parameter == "nch" ? 1e20 : parameter == "ngate" ? 1e23 : std::numeric_limits<Real>::infinity();
    return value > largest ? value * 1e-6 : value;
}

BSIM3Params bsim3_params_from_card(const std::map<std::string, Real>& card, bool p_channel,
                                   std::vector<std::string>* unused) {
    BSIM3Params p;
    if (p_channel) p.u0 = 250.0;
    // The threshold follows from VFB, and K1 and K2 from the doping, on a
    // card without them (A.10, notes nI-1 and nI-2)
    p.vth0 = p.k1 = p.k2 = P::kFromOthers;

    for (const auto& [name, value] : card) {
        const auto selector = [&](int& target) { target = static_cast<int>(std::lround(value)); };
        if (name == "level" || name == "version" || name == "paramchk") continue;
        if (name == "mobmod") { selector(p.mobmod); continue; }
        if (name == "capmod") { selector(p.capmod); continue; }
        if (name == "noimod") { selector(p.noimod); continue; }
        if (name == "binunit") { selector(p.binunit); continue; }
        if (name == "lmin" || name == "lmax" || name == "wmin" || name == "wmax") continue;
        if (name == "tnom") { p.tnom = core::celsius_to_kelvin(value); continue; }
        if (const auto parameter = bsim3_card_parameter(name)) {
            p.*parameter = per_cm3(name, value);
            continue;
        }
        const std::string base = name.substr(1);
        if (std::string_view("lwp").find(name[0]) != std::string_view::npos && can_be_binned(base)) {
            p.binning.push_back({bsim3_card_parameter(base), name[0], per_cm3(base, value)});
            continue;
        }
        if (unused && !((name == "nqsmod" || name == "acnqsmod" || name == "acm") && value == 0.0)) {
            unused->push_back(name);
        }
    }
    return p;
}

bool set_bsim3_instance_parameter(BSIM3Params& p, const std::string& name, Real value) {
    static const std::map<std::string, Real P::*> parameters = {
        {"w", &P::w}, {"l", &P::l}, {"as", &P::as}, {"ad", &P::ad}, {"ps", &P::ps}, {"pd", &P::pd},
        {"nrs", &P::nrs}, {"nrd", &P::nrd}, {"m", &P::m}};
    const auto found = parameters.find(name);
    if (found == parameters.end()) return false;
    p.*(found->second) = value;
    return true;
}

}  // namespace kirimaspice::devices
