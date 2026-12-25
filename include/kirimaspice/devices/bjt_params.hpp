// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include "kirimaspice/core/types.hpp"

#include <array>
#include <limits>
#include <map>
#include <string>
#include <vector>

namespace kirimaspice::devices {

/// The default IS of a bipolar transistor [A], that of ngspice-45.2 (its
/// showmod of an NPN card without parameters, run 2026-11-28). The cards the
/// parser reads (BJTParams), the constructors of BJT_NPN and BJT_PNP and
/// CircuitGraph::add_bjt_npn and add_bjt_pnp take it from here.
inline constexpr Real kDefaultBjtIs = 1e-16;

/// The largest FC of a bipolar transistor: a larger one is taken as this,
/// as in ngspice-45.2 ("parameter fc limited to 0.9999", run 2026-11-29)
inline constexpr Real kBjtMaxFc = 0.9999;

/// The card of a bipolar transistor, at TNOM and for the area 1, and the size
/// of an element. The names and the defaults are those of the ngspice manual
/// (section 7.3.3); 0 for VAF, VAR, IKF and IKR is infinite.
struct BJTParams {
    static constexpr Real kFromOthers = std::numeric_limits<Real>::quiet_NaN();

    // Currents. IBE and IBC replace IS in the B-E and the B-C junction.
    Real is = kDefaultBjtIs, ibe = kFromOthers, ibc = kFromOthers;
    Real beta_f = 100.0, nf = 1.0, beta_r = 1.0, nr = 1.0;
    Real ise = 0.0, ne = 1.5;
    Real isc = 0.0, nc = 2.0;
    Real vaf = 0.0, var = 0.0, ikf = 0.0, ikr = 0.0;
    Real nkf = 0.5;            ///< Exponent of the roll-off at high current
    Real iss = 0.0, ns = 1.0;  ///< Substrate junction
    Real subs = 0.0;           ///< 1 vertical, -1 lateral; 0: vertical for NPN, lateral for PNP
    // Resistances. RE and RC are resistors in series with the emitter and the
    // collector, which CircuitGraph::add_bjt builds when they are positive.
    Real rb = 0.0;
    Real rbm = kFromOthers;    ///< NaN or negative: RB
    Real irb = 0.0;
    Real re = 0.0, rc = 0.0;
    // Charges. The depletion capacitances are straight lines from FC VJE and FC VJC on.
    Real cje = 0.0, vje = 0.75, mje = 0.33;
    Real cjc = 0.0, vjc = 0.75, mjc = 0.33;
    Real xcjc = 1.0;           ///< Fraction of CJC at the intrinsic base
    Real cjs = 0.0, vjs = 0.75, mjs = 0.0;
    Real fc = 0.5;
    Real tf = 0.0, xtf = 0.0, vtf = 0.0, itf = 0.0, tr = 0.0;
    Real ptf = 0.0;            ///< Excess phase in degrees at 1/(2 pi TF)
    // Quasi-saturation (EpitaxialLayer), when RCO is positive. CN and D left
    // out are those of the majority carriers of the collector.
    Real rco = 0.0;            ///< Resistance of the epitaxial layer [Ohm]
    Real vo = 10.0;            ///< Voltage where its carriers reach their saturation velocity [V]
    Real gamma = 1e-11;        ///< Its doping factor
    Real qco = 0.0;            ///< Its charge factor [C]
    Real quasimod = 0.0;       ///< 1: RCO, VO and GAMMA change with the temperature
    Real vg = 1.206, cn = kFromOthers, d = kFromOthers;
    // C2 and C4 of SPICE2: ISE and ISC as multiples of IS, for cards without these
    Real c2 = 0.0, c4 = 0.0;
    // Noise
    Real kf = 0.0, af = 1.0, ff = 1.0;
    // Temperature: TNOM [K], the laws of the currents (TLEV 0, 1 or 3) and of
    // the capacitances (TLEVC 0 or 1), and the coefficients [1/K, 1/K^2]
    Real tnom = 300.15;
    Real xti = 3.0, xtb = 0.0, eg = 1.11;
    Real tlev = 0.0, tlevc = 0.0;
    Real tbf1 = 0.0, tbf2 = 0.0, tbr1 = 0.0, tbr2 = 0.0;
    Real tis1 = 0.0, tis2 = 0.0, tise1 = 0.0, tise2 = 0.0, tisc1 = 0.0, tisc2 = 0.0, tiss1 = 0.0, tiss2 = 0.0;
    Real tnf1 = 0.0, tnf2 = 0.0, tnr1 = 0.0, tnr2 = 0.0, tne1 = 0.0, tne2 = 0.0, tnc1 = 0.0, tnc2 = 0.0;
    Real tns1 = 0.0, tns2 = 0.0;
    Real tvaf1 = 0.0, tvaf2 = 0.0, tvar1 = 0.0, tvar2 = 0.0;
    Real tikf1 = 0.0, tikf2 = 0.0, tikr1 = 0.0, tikr2 = 0.0;
    Real trb1 = 0.0, trb2 = 0.0, trm1 = 0.0, trm2 = 0.0, tirb1 = 0.0, tirb2 = 0.0;
    Real tre1 = 0.0, tre2 = 0.0, trc1 = 0.0, trc2 = 0.0;
    Real ttf1 = 0.0, ttf2 = 0.0, titf1 = 0.0, titf2 = 0.0, ttr1 = 0.0, ttr2 = 0.0;
    Real tmje1 = 0.0, tmje2 = 0.0, tmjc1 = 0.0, tmjc2 = 0.0, tmjs1 = 0.0, tmjs2 = 0.0;
    Real cte = 0.0, ctc = 0.0, cts = 0.0;     ///< of CJE, CJC and CJS with TLEVC = 1
    Real tvje = 0.0, tvjc = 0.0, tvjs = 0.0;  ///< of VJE, VJC and VJS with TLEVC = 1 [V/K]

    // The size of the element: AREA, AREAB and AREAC (NaN: AREA), and M equal
    // transistors in parallel
    Real area = 1.0, areab = kFromOthers, areac = kFromOthers, copies = 1.0;

    /// CN and D: of the electrons of an NPN's collector, the holes of a PNP's
    Real mobility_exponent(bool pnp) const { return cn == cn ? cn : pnp ? 2.2 : 2.42; }
    Real velocity_exponent(bool pnp) const { return d == d ? d : pnp ? 0.52 : 0.87; }
    /// AREA M, by which RE and RC are divided
    Real emitter_size() const { return area * copies; }
    /// What the model cannot take, or null
    const char* error() const;
    /// The parameters of the whole element at a temperature: the card's by
    /// SPICE's laws, then multiplied and divided by the size as the manuals
    /// mark them. NaN is replaced by what it stands for.
    BJTParams at(Real temp, bool pnp) const;
};

/// Set one parameter by its SPICE name in lower case, TNOM in degrees Celsius,
/// and say whether the name is one and the value one that it can have. The
/// model card and the element line both set the parameters here, the element
/// line last.
bool set_bjt_parameter(BJTParams& params, const std::string& key, Real value);
/// The value of a parameter by its SPICE name in lower case, or null
Real BJTParams::* bjt_parameter(const std::string& key);

/// The parameters of the epitaxial layer, which act only with a positive RCO
inline constexpr std::array kQuasiSaturation = {&BJTParams::rco, &BJTParams::vo, &BJTParams::gamma, &BJTParams::qco,
                                                &BJTParams::quasimod, &BJTParams::vg, &BJTParams::cn, &BJTParams::d};

/// The parameters of a .MODEL card (names in lower case)
/// The names that set_bjt_parameter does not take are appended to unused
BJTParams bjt_params_from_model(const std::map<std::string, Real>& model_params,
                                std::vector<std::string>* unused = nullptr);

}  // namespace kirimaspice::devices
