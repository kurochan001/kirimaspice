// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The parameters of BSIM3v3.3 (BSIM3v3.3 MOSFET Model User's Manual, UC
// Berkeley, 2005, appendices A and D).

#pragma once

#include "kirimaspice/core/types.hpp"

#include <limits>
#include <map>
#include <string>
#include <vector>

namespace kirimaspice::devices {

struct BSIM3Params {
    /// A parameter whose value follows from others when the card leaves it out
    static constexpr Real kFromOthers = std::numeric_limits<Real>::quiet_NaN();

    // Model selectors (A.1)
    int mobmod = 1;   ///< Mobility: 1, 2 or 3
    int capmod = 3;   ///< Capacitance: 0 to 3
    int noimod = 1;   ///< Noise: 1 to 6
    int binunit = 1;  ///< 1: the binning terms take micrometres, else metres

    // Process (A.8)
    Real tox = 1.5e-8;            ///< Gate oxide thickness [m]
    Real toxm = kFromOthers;      ///< Tox at which the parameters were extracted [m] (TOX)
    Real xj = 1.5e-7;             ///< Junction depth [m]
    Real gamma1 = kFromOthers;    ///< Body-effect coefficient near the surface [V^1/2] (from NCH)
    Real gamma2 = kFromOthers;    ///< Body-effect coefficient in the bulk [V^1/2] (from NSUB)
    Real nch = kFromOthers;       ///< Channel doping [cm^-3] (from GAMMA1, or 1.7e17)
    Real nsub = 6.0e16;           ///< Substrate doping [cm^-3]
    Real vbx = kFromOthers;       ///< Vbs at which the depletion width is XT [V]
    Real xt = 1.55e-7;            ///< Doping depth [m]

    // Threshold and drain current (A.2)
    Real vth0 = 0.7;              ///< Threshold at Vbs = 0 for large L [V], signed as on the card
    Real vfb = kFromOthers;       ///< Flat-band voltage [V]
    Real k1 = 0.5;                ///< First-order body effect [V^1/2]
    Real k2 = 0.0;                ///< Second-order body effect
    Real k3 = 80.0;               ///< Narrow width coefficient
    Real k3b = 0.0;               ///< Body effect of K3 [1/V]
    Real w0 = 2.5e-6;             ///< Narrow width parameter [m]
    Real nlx = 1.74e-7;           ///< Lateral non-uniform doping [m]
    Real vbm = -3.0;              ///< Largest body bias in the threshold [V]
    Real dvt0 = 2.2;              ///< Short-channel effect on Vth
    Real dvt1 = 0.53;
    Real dvt2 = -0.032;           ///< [1/V]
    Real dvt0w = 0.0;             ///< Narrow-width effect on Vth for short channels
    Real dvt1w = 5.3e6;           ///< [1/m]
    Real dvt2w = -0.032;          ///< [1/V]
    Real u0 = 670.0;              ///< Mobility at TNOM [cm^2/Vs]
    Real ua = 2.25e-9;            ///< First-order mobility degradation [m/V]
    Real ub = 5.87e-19;           ///< Second-order mobility degradation [(m/V)^2]
    Real uc = kFromOthers;        ///< Body effect of the degradation (-4.65e-11 m/V^2, MOBMOD 3: -0.0465 1/V)
    Real vsat = 8.0e4;            ///< Saturation velocity at TNOM [m/s]
    Real a0 = 1.0;                ///< Bulk charge effect, channel length
    Real ags = 0.0;               ///< Gate bias of Abulk [1/V]
    Real b0 = 0.0;                ///< Bulk charge effect, channel width [m]
    Real b1 = 0.0;                ///< Its width offset [m]
    Real keta = -0.047;           ///< Body bias of the bulk charge effect [1/V]
    Real a1 = 0.0;                ///< First non-saturation parameter [1/V]
    Real a2 = 1.0;                ///< Second non-saturation parameter
    Real rdsw = 0.0;              ///< Source/drain resistance per width [ohm um^WR]
    Real prwb = 0.0;              ///< Its body effect [V^-1/2]
    Real prwg = 0.0;              ///< Its gate bias effect [1/V]
    Real wr = 1.0;                ///< Exponent of the width in Rds
    Real wint = 0.0;              ///< Width offset [m]
    Real lint = 0.0;              ///< Length offset [m]
    Real dwg = 0.0;               ///< Gate dependence of Weff [m/V]
    Real dwb = 0.0;               ///< Body dependence of Weff [m/V^1/2]
    Real voff = -0.08;            ///< Offset voltage in subthreshold [V]
    Real nfactor = 1.0;           ///< Subthreshold swing factor
    Real eta0 = 0.08;             ///< DIBL coefficient in subthreshold
    Real etab = -0.07;            ///< Its body-bias coefficient [1/V]
    Real dsub = kFromOthers;      ///< Its exponent (DROUT)
    Real cit = 0.0;               ///< Interface trap capacitance [F/m^2]
    Real cdsc = 2.4e-4;           ///< Drain/source to channel coupling [F/m^2]
    Real cdscb = 0.0;             ///< [F/(V m^2)]
    Real cdscd = 0.0;             ///< [F/(V m^2)]
    Real pclm = 1.3;              ///< Channel length modulation
    Real pdiblc1 = 0.39;          ///< DIBL effect on Rout
    Real pdiblc2 = 0.0086;
    Real pdiblcb = 0.0;           ///< [1/V]
    Real drout = 0.56;            ///< Its length dependence
    Real pscbe1 = 4.24e8;         ///< Substrate current body effect [V/m]
    Real pscbe2 = 1.0e-5;         ///< [m/V]
    Real pvag = 0.0;              ///< Gate dependence of the Early voltage
    Real delta = 0.01;            ///< Transition of Vdseff [V]
    Real ngate = 0.0;             ///< Doping of the poly gate [cm^-3], 0 for a metal
    Real alpha0 = 0.0;            ///< Impact ionization [m/V]
    Real alpha1 = 0.0;            ///< Its length scaling [1/V]
    Real beta0 = 30.0;            ///< [V]
    Real rsh = 0.0;               ///< Sheet resistance of source and drain [ohm]
    Real js = 1.0e-4;             ///< Junction saturation current per area [A/m^2]
    Real jsw = 0.0;               ///< and per perimeter [A/m]
    Real ijth = 0.1;              ///< Limiting current of the junctions [A]

    // Capacitances (A.3)
    Real xpart = 0.0;             ///< Charge partition: < 0.5 40/60, 0.5 50/50, > 0.5 0/100
    Real cgso = kFromOthers;      ///< Gate-source overlap [F/m]
    Real cgdo = kFromOthers;      ///< Gate-drain overlap [F/m]
    Real cgbo = kFromOthers;      ///< Gate-bulk overlap [F/m] (2 DWC Cox)
    Real cgsl = 0.0;              ///< Lightly doped gate-source overlap [F/m]
    Real cgdl = 0.0;              ///< Lightly doped gate-drain overlap [F/m]
    Real ckappa = 0.6;            ///< Its voltage [V]
    Real cf = kFromOthers;        ///< Fringing capacitance [F/m]
    Real clc = 1.0e-7;            ///< Short-channel C-V [m]
    Real cle = 0.6;
    Real dlc = kFromOthers;       ///< Length offset, C-V [m] (LINT)
    Real dwc = kFromOthers;       ///< Width offset, C-V [m] (WINT)
    Real vfbcv = -1.0;            ///< Flat band of CAPMOD 0 [V]
    Real noff = 1.0;              ///< Vgsteff,cv
    Real voffcv = 0.0;            ///< [V]
    Real acde = 1.0;              ///< Charge thickness in accumulation [m/V]
    Real moin = 15.0;             ///< Surface potential in inversion
    Real cj = 5.0e-4;             ///< Junction, bottom [F/m^2]
    Real mj = 0.5;
    Real pb = 1.0;                ///< [V]
    Real cjsw = 5.0e-10;          ///< Junction, sidewall [F/m]
    Real mjsw = 0.33;
    Real pbsw = 1.0;              ///< [V]
    Real cjswg = kFromOthers;     ///< Junction, gate sidewall [F/m] (CJSW)
    Real mjswg = kFromOthers;     ///< (MJSW)
    Real pbswg = kFromOthers;     ///< [V] (PBSW)

    // Channel length and width (A.5)
    Real wl = 0.0, wln = 1.0, ww = 0.0, wwn = 1.0, wwl = 0.0;
    Real ll = 0.0, lln = 1.0, lw = 0.0, lwn = 1.0, lwl = 0.0;
    Real llc = kFromOthers, lwc = kFromOthers, lwlc = kFromOthers;
    Real wlc = kFromOthers, wwc = kFromOthers, wwlc = kFromOthers;

    // Temperature (A.6)
    Real tnom = 300.15;           ///< [K]
    Real ute = -1.5;
    Real kt1 = -0.11;             ///< [V]
    Real kt1l = 0.0;              ///< [V m]
    Real kt2 = 0.022;
    Real ua1 = 4.31e-9;           ///< [m/V]
    Real ub1 = -7.61e-18;         ///< [(m/V)^2]
    Real uc1 = kFromOthers;       ///< (-5.6e-11 m/V^2, MOBMOD 3: -0.056 1/V)
    Real at = 3.3e4;              ///< [m/s]
    Real prt = 0.0;               ///< [ohm um]
    Real nj = 1.0;                ///< Emission coefficient of the junctions
    Real xti = 3.0;
    Real tpb = 0.0, tpbsw = 0.0, tpbswg = 0.0;  ///< [V/K]
    Real tcj = 0.0, tcjsw = 0.0, tcjswg = 0.0;  ///< [1/K]

    // Noise (A.7). NOIA to NOIC default to values of the polarity.
    Real noia = kFromOthers;
    Real noib = kFromOthers;
    Real noic = kFromOthers;
    Real em = 4.1e7;              ///< Saturation field [V/m]
    Real af = 1.0;
    Real ef = 1.0;
    Real kf = 0.0;
    Real lintnoi = 0.0;           ///< Offset of the length in the flicker noise [m]

    // The element line
    Real w = 5.0e-6;              ///< [m]
    Real l = 5.0e-6;              ///< [m]
    Real as = 0.0, ad = 0.0;      ///< Areas of source and drain [m^2]
    Real ps = 0.0, pd = 0.0;      ///< Their perimeters [m]
    Real nrs = 1.0, nrd = 1.0;    ///< Their squares
    Real m = 1.0;                 ///< Devices in parallel

    /// The binning terms of one parameter (appendix D):
    /// P = P0 + length / Leff + width / Weff + both / (Leff Weff)
    struct Binning {
        Real BSIM3Params::* parameter;
        Real length = 0.0, width = 0.0, both = 0.0;
    };
    std::vector<Binning> binning;

    /// Effective channel length and width without the bias dependence (B.1.9) [m]
    Real get_leff() const;
    Real get_weff() const;
    /// Those of the capacitance models (B.2.1) [m]
    Real get_leff_cv() const;
    Real get_weff_cv() const;

    /// Series resistance RSH NRS or RSH NRD of the M devices in parallel [ohm]
    Real diffusion_resistance(bool source) const { return rsh * (source ? nrs : nrd) / m; }

    /// What makes the parameters unusable, or nullptr
    const char* error() const;
    bool validate() const { return error() == nullptr; }
};

/// The parameters of a .MODEL card of LEVEL 8 or 49, whose names are in lower
/// case. The names that BSIM3v3.3 does not have, or that are not used here,
/// are added to `unused`.
BSIM3Params bsim3_params_from_card(const std::map<std::string, Real>& card, bool p_channel,
                                   std::vector<std::string>* unused = nullptr);

/// Set a parameter of the element line (W, L, AS, AD, PS, PD, NRS, NRD, M).
/// False when there is no such parameter.
bool set_bsim3_instance_parameter(BSIM3Params& params, const std::string& name, Real value);

/// The parameter of a card with this name, or nullptr
Real BSIM3Params::* bsim3_card_parameter(const std::string& name);

}  // namespace kirimaspice::devices
