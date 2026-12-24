// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include "kirimaspice/core/types.hpp"

#include <map>
#include <string>

namespace kirimaspice::devices {

/// The default IS of a bipolar transistor [A], that of ngspice-45.2 (its
/// showmod of an NPN card without parameters, run 2026-11-28). The cards the
/// parser reads (BJTParams), the constructors of BJT_NPN and BJT_PNP and
/// CircuitGraph::add_bjt_npn and add_bjt_pnp take it from here.
inline constexpr Real kDefaultBjtIs = 1e-16;

/// The largest FC of a bipolar transistor: a larger one is taken as this,
/// as in ngspice-45.2 ("parameter fc limited to 0.9999", run 2026-11-29)
inline constexpr Real kBjtMaxFc = 0.9999;

/// The parameters of a bipolar transistor, as the constructors of BJT_NPN and
/// BJT_PNP take them, with SPICE's defaults (0 for VAF, VAR, IKF and IKR is
/// infinite). TNOM is in kelvin.
struct BJTParams {
    Real is = kDefaultBjtIs, beta_f = 100.0, nf = 1.0;
    Real isc = -1.0;  ///< B-C saturation current of the transport model, -1: IS
    Real beta_r = 1.0, nr = 1.0;
    Real vaf = 0.0, var = 0.0, ikf = 0.0, ikr = 0.0;
    Real rb = 0.0, rbm = 0.0, irb = 0.0;
    /// RE and RC: resistors in series with the emitter and the collector,
    /// which CircuitGraph::add_bjt builds when they are positive
    Real re = 0.0, rc = 0.0;
    Real ise = 0.0, ne = 1.5;
    Real isc_leak = 0.0, nc = 2.0;  ///< SPICE's ISC and NC, the B-C leakage
    Real cje = 0.0, vje = 0.75, mje = 0.33;
    Real cjc = 0.0, vjc = 0.75, mjc = 0.33;
    Real fc = 0.5;  ///< The depletion capacitances are straight lines from FC VJE and FC VJC on
    Real tf = 0.0, tr = 0.0;
    Real kf = 0.0, af = 1.0, ff = 1.0;
    Real xti = 3.0, xtb = 0.0, eg = 1.11;
    Real tnom = 300.15;
    bool rbm_given = false; // The default RBM is RB. A card may explicitly set RBM to zero.
    Real xcjc = 1.0; // Fraction of CJC at the intrinsic base.
    Real xtf = 0.0, vtf = 0.0, itf = 0.0; // Forward transit-time modulation.
    Real cjs = 0.0, vjs = 0.75, mjs = 0.0;
    Real iss = 0.0, ns = 1.0; // Substrate saturation current and emission coefficient.
    int subs = 0; // Omitted: vertical for NPN, lateral for PNP.
    Real ptf = 0.0; // Excess phase in degrees at 1/(2 pi TF).
    /// AREA M, by which sized() has multiplied the parameters, and M
    Real size = 1.0, copies = 1.0;

    /// The parameters of `m` transistors of the area `area` in parallel: the
    /// currents and capacitances multiplied by both, the resistances
    /// divided, as the SPICE manuals mark them
    BJTParams sized(Real area, Real m) const;
};

/// Set one parameter by its SPICE name in lower case (IS, BF, NF, BR, NR,
/// VAF or VA, VAR or VB, IKF or IK, IKR, RB, RBM, IRB, RE, RC, ISE, NE, ISC, NC,
/// CJE, VJE or PE, MJE or ME, CJC, VJC or PC, MJC or MC, XCJC, CJS or CCS,
/// VJS or PS, MJS or MS, SUBS, ISS, NS, FC, TF, XTF, VTF, ITF, PTF, TR, KF, AF,
/// FF, XTI, XTB, EG and TNOM in degrees Celsius; N for NF on an element line)
/// and say whether the name is one. The model card and the element line both
/// set the parameters here, the element line last.
bool set_bjt_parameter(BJTParams& params, const std::string& key, Real value);

/// The parameters of a .MODEL card (names in lower case)
/// The names that set_bjt_parameter does not take are appended to unused
BJTParams bjt_params_from_model(const std::map<std::string, Real>& model_params,
                                std::vector<std::string>* unused = nullptr);

}  // namespace kirimaspice::devices
