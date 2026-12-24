// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "kirimaspice/devices/bjt_params.hpp"

#include <cmath>

namespace kirimaspice::devices {

bool set_bjt_parameter(BJTParams& p, const std::string& key, Real value) {
    if (key == "is") p.is = value;
    else if (key == "bf" || key == "beta_f") p.beta_f = value;
    else if (key == "nf" || key == "n") p.nf = value;
    else if (key == "br") p.beta_r = value;
    else if (key == "nr") p.nr = value;
    else if (key == "vaf" || key == "va") p.vaf = value;
    else if (key == "var" || key == "vb") p.var = value;
    else if (key == "ikf" || key == "ik") p.ikf = value;
    else if (key == "ikr") p.ikr = value;
    else if (key == "rb") p.rb = value;
    else if (key == "rbm") {
        p.rbm = value;
        p.rbm_given = true;
    }
    else if (key == "irb") p.irb = value;
    else if (key == "re") p.re = value;
    else if (key == "rc") p.rc = value;
    else if (key == "ise") p.ise = value;
    else if (key == "ne") p.ne = value;
    else if (key == "isc") p.isc_leak = value;
    else if (key == "nc") p.nc = value;
    else if (key == "cje") p.cje = value;
    else if (key == "vje" || key == "pe") p.vje = value;
    else if (key == "mje" || key == "me") p.mje = value;
    else if (key == "cjc") p.cjc = value;
    else if (key == "vjc" || key == "pc") p.vjc = value;
    else if (key == "mjc" || key == "mc") p.mjc = value;
    else if (key == "cjs" || key == "ccs") p.cjs = value;
    else if ((key == "vjs" || key == "ps") && value > 0.0) p.vjs = value;
    else if (key == "iss" && value >= 0.0) p.iss = value;
    else if (key == "ns" && value > 0.0) p.ns = value;
    else if (key == "mjs" || key == "ms") p.mjs = value;
    else if (key == "subs" && (value == 1.0 || value == -1.0)) p.subs = static_cast<int>(value);
    else if (key == "xcjc" && value >= 0.0 && value <= 1.0) p.xcjc = value;
    else if (key == "fc") p.fc = value;
    else if (key == "tf") p.tf = value;
    else if (key == "xtf") p.xtf = value;
    else if (key == "vtf") p.vtf = value;
    else if (key == "itf") p.itf = value;
    else if (key == "ptf" && value >= 0.0) p.ptf = value;
    else if (key == "tr") p.tr = value;
    else if (key == "kf") p.kf = value;
    else if (key == "af") p.af = value;
    else if (key == "ff") p.ff = value;
    else if (key == "xti") p.xti = value;
    else if (key == "xtb") p.xtb = value;
    else if (key == "eg") p.eg = value;
    else if (key == "tnom") p.tnom = value + 273.15;
    else return false;
    return true;
}

BJTParams BJTParams::sized(Real area, Real m) const {
    BJTParams p = *this;
    p.size = size * area * m;
    p.copies = copies * m;
    const Real factor = area * m;
    if (p.isc > 0.0) p.isc *= factor;
    for (Real* extensive : {&p.is, &p.ise, &p.isc_leak, &p.iss, &p.ikf, &p.ikr, &p.irb, &p.itf, &p.cje, &p.cjc, &p.cjs}) {
        *extensive *= factor;
    }
    for (Real* resistance : {&p.rb, &p.rbm, &p.re, &p.rc}) *resistance /= factor;
    // The flicker noise KF |Ib|^AF of m transistors with Ib / m each
    p.kf *= std::pow(m, 1.0 - p.af);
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
