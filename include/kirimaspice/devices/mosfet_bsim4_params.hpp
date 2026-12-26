// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception AND ECL-2.0

// Parts of this file are based on the BSIM4 4.8.3 model code (b4ld.c, b4temp.c, b4set.c),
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

// include/kirimaspice/devices/mosfet_bsim4_params.hpp
// BSIM4.8.3 MOSFET Model Parameters
// Reference: BSIM4.8.3 User's Manual (UC Berkeley, 2025)
#pragma once

#include <algorithm>
#include <array>

#include "kirimaspice/core/types.hpp"
#include "kirimaspice/devices/bsim_binning.hpp"
#include "kirimaspice/devices/bsim_equations.hpp"

#include <limits>
#include <optional>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace kirimaspice::devices {

// BSIM4's thermal voltage [V] at a temperature in kelvin. The model's k/q
// is measurable from the slope of its surface potential versus ln(NDEP).
constexpr Real bsim4_thermal_voltage(Real kelvin) {
    return 8.617087e-5 * kelvin;
}

// BSIM4's vacuum and silicon permittivities [F/m] and electron charge [C].
// They differ from CODATA's in the sixth or seventh digit, which moves a
// threshold voltage by microvolts. ngspice-47's (run 2026-12-22) follow from
// the short-channel shift of its threshold and from the K1 that it computes
// from GAMMA1 = 5.753e-12 sqrt(NDEP) / Coxe.
inline constexpr Real kBsim4Eps0 = 8.85418e-12;
inline constexpr Real kBsim4EpsSi = 1.03594e-10;
inline constexpr Real kBsim4Charge = 1.60219e-19;
/// The electron charge [C] of the noise spectra and of the depleted layer of
/// the gate, where the BSIM4 4.8.3 code takes the program's own constant
inline constexpr Real kElectronCharge = 1.602176634e-19;

/// Effective dimensions of one finger in metres (BSIM4 section 1.3).
struct BSIM4Dimensions {
    Real length, width, cv_length, cv_width, junction_width;

    const char* validation_error() const {
        auto valid = [](Real x) { return std::isfinite(x) && x > 0.0; };
        if (!valid(length) || !valid(width)) return "BSIM4 requires positive effective I-V length and width";
        if (!valid(cv_length) || !valid(cv_width)) return "BSIM4 requires positive effective C-V length and width";
        if (!valid(junction_width)) return "BSIM4 requires positive effective junction width";
        return nullptr;
    }
};

// Diffusion area and the two distinct junction edges of a physical terminal.
struct BSIM4JunctionGeometry {
    Real area, isolation_edge, gate_edge;
};

struct BSIM4JunctionTrap {
    Real current_scale{}, emission_voltage{}, voltage_scale{};
    void check_temperature() const;
    std::pair<Real, Real> evaluate(Real voltage) const;
};

struct BSIM4JunctionDiode {
    Real saturation_current{}, thermal_voltage{}, forward_current{};
    Real forward_voltage = std::numeric_limits<Real>::infinity();
    Real breakdown_voltage{}, breakdown_factor{}, zero_bias_breakdown_current{};
    Real reverse_voltage = -std::numeric_limits<Real>::infinity();
    Real reverse_excess_current{};
    std::array<BSIM4JunctionTrap, 3> traps{};
    std::size_t trap_count{};
    bool active() const { return saturation_current != 0.0 || trap_count != 0; }
    /// The least voltage in which one of its currents grows by the factor e [V]:
    /// NJ thermal voltages forward and at the breakdown, NJTS and the like of
    /// them for the tunnelling in reverse
    Real steepest() const;
    // Current [A] and slope [S] at the signed forward bias of one junction.
    std::pair<Real, Real> evaluate(Real voltage) const;

private:
    std::pair<Real, Real> diffusion_current(Real voltage) const;
};

/// BSIM4.8.3 model parameters
/// Default values from BSIM4.8.3 User's Manual Table 7.1
/// Total: ~300 parameters
struct BSIM4Params {
    // Device polarity: +1 for NMOS, -1 for PMOS (ngspice model->type)
    Real type = 1.0;
    Real version = 4.83;    ///< Declared BSIM4 version (4.8.3 default)
    //==========================================================================
    // Process Parameters
    //==========================================================================

    Real toxe = 3.0e-9;     ///< Electrical gate oxide thickness [m] (30Å default)
    /// Physical gate oxide thickness, and the one at which K1 and K2 were
    /// extracted [m]; TOXE unless given
    Real toxp = std::numeric_limits<Real>::quiet_NaN();
    Real toxm = std::numeric_limits<Real>::quiet_NaN();
    Real epsrox = 3.9;      ///< Dielectric constant of gate oxide relative to vacuum

    // The materials with MTRLMOD = 1 (BSIM4 manual, chapter 8)
    Real eot = 1.5e-9;      ///< Thickness of the SiO2 that gives the capacitance of the gate dielectric [m]
    Real vddeot = std::numeric_limits<Real>::quiet_NaN();  ///< Gate voltage at which EOT counts [V]; 1.5, or -1.5 for PMOS
    Real tempeot = 300.15;  ///< Temperature at which EOT counts [K]
    Real leffeot = 1.0;     ///< Channel length at which EOT counts [m]: a long one, as in b4set.c
    Real weffeot = 10.0;    ///< Channel width at which EOT counts [m]
    Real phig = 4.05;       ///< Work function of the gate [eV]
    Real epsrgate = 11.7;   ///< Dielectric constant of the gate; 0 for a metal
    Real easub = 4.05;      ///< Electron affinity of the substrate [eV]
    Real epsrsub = 11.7;    ///< Dielectric constant of the substrate
    Real ni0sub = 1.45e10;  ///< Intrinsic carrier density of the substrate at 300.15 K [cm⁻³]
    Real bg0sub = 1.16;     ///< Band gap of the substrate at 0 K [eV]
    Real tbgasub = 7.02e-4; ///< Its change with the temperature [eV/K]
    Real tbgbsub = 1108.0;  ///< The temperature of that change [K]
    /// Whether the flat-band voltage follows from PHIG and NSUB when the card
    /// gives neither VFB nor VTH0
    bool work_functions_given = false;

    Real cdsc = 2.4e-4;     ///< Drain/Source to channel coupling capacitance [F/m²]
    Real cdscb = 0.0;       ///< Body-bias sensitivity of cdsc [F/(Vm²)]
    Real cdscd = 0.0;       ///< Drain-bias sensitivity of cdsc [F/(Vm²)]
    Real cit = 0.0;         ///< Interface trap capacitance [F/m²]
    Real nfactor = 1.0;     ///< Subthreshold swing factor
    Real tnfactor = 0.0;    ///< Swing-factor slope per relative temperature change
    Real xj = 1.5e-7;       ///< Junction depth [m]
    Real vsat = 8.0e4;      ///< Saturation velocity at tnom [m/s]
    Real at = 3.3e4;        ///< Temperature coefficient of vsat [m/s]
    Real a0 = 1.0;          ///< Non-uniform depletion width effect coefficient
    Real ags = 0.0;         ///< Gate bias coefficient of Abulk
    Real a1 = 0.0;          ///< Non-saturation effect coefficient [V⁻¹]
    Real a2 = 1.0;          ///< Non-saturation effect coefficient
    Real keta = -0.047;     ///< Body-bias coefficient of non-uniform depletion width
    Real ketac = std::numeric_limits<Real>::quiet_NaN();  ///< The same for the charges [1/V]; NaN: KETA
    Real nsub = 6.0e16;     ///< Substrate doping concentration [cm⁻³]
    Real ndep = 1.7e17;     ///< Channel doping concentration [cm⁻³]
    Real nsd = 1.0e20;      ///< S/D doping concentration [cm⁻³]
    Real ngate = 0.0;       ///< Poly-gate doping concentration [cm⁻³]
    Real phi = 0.7;         ///< Surface potential parameter [V]
    Real phin = 0.0;        ///< Poly-silicon depletion effect [V] (typically negative, BSIM4.8.3)
    Real gamma1 = 0.0;      ///< Body-effect coefficient near interface [V^0.5]
    Real gamma2 = 0.0;      ///< Body-effect coefficient in bulk [V^0.5]
    Real vbx = 0.0;         ///< Vbs at which gamma changes from gamma1 to gamma2 [V]
    Real vbm = -3.0;        ///< Maximum Vbs [V]
    // Whether these were given on the .MODEL card: when neither K1 nor K2
    // is, they are computed from GAMMA1, GAMMA2, VBX and VBM (BSIM4 manual,
    // section 2.2 and appendix A.18, Notes 1, 3 and 5). K1 and K2 count as
    // given by default, so that values set directly in code are used;
    // bsim4_params_from_model marks them not given when the card has neither.
    bool k1_given = true;
    bool k2_given = true;
    bool gamma1_given = false;
    bool gamma2_given = false;
    bool vbx_given = false;
    // NDEP that the card does not give follows from GAMMA1 when that is given
    bool ndep_given = true;
    // VTH0 that the card does not give follows from the flat-band voltage,
    // TYPE (VFB + phi + K1 sqrt(phi)), with VFB = -1 V unless the card gives
    // it (BSIM4 manual, appendix A, the notes to VTH0 and VFB); values set in
    // code count as given
    bool vth0_given = true;
    bool vfb_given = false;
    Real vfb = -1.0;        ///< Flat-band voltage of the card [V] (see vfb_given)
    // U0, EU and UCS default by TYPE (compute_derived_params); values set in
    // code count as given
    bool u0_given = true;
    bool eu_given = true;
    bool ucs_given = true;
    Real xt = 1.55e-7;      ///< Doping depth [m]
    Real ados = 1.0;        ///< Gate density of states coefficient A
        Real bdos = 1.0;        ///< Gate density of states coefficient B
    Real vbsc = 0.0;        ///< Body-source critical voltage (BSIM4 internally derived)
    Real Xdep0 = 1e-7;      ///< Zero-bias depletion depth [m]
    Real litl = 0.0;        ///< Characteristic length of CLM and SCBE [m] (derived)
    Real sqrtPhi = 1.0;     ///< Convenience value sqrt(phi)
    Real factor1 = 1.0;     ///< Derived helper for short-channel effects
    Real k1ox = 0.0;        ///< Oxide-thickness corrected body-effect coefficient (derived from k1)
    Real k2ox = 0.0;        ///< Oxide-thickness corrected k2 coefficient (derived from k2)
    // theta0vb0 moved to instance-specific (MOSFET_BSIM4_N/P::theta0vb0_)
    // Real theta0vb0 = 0.0;   ///< DIBL coefficient theta at Vbs=0 (derived) - NOW INSTANCE-SPECIFIC
    Real vbi = 0.7;         ///< Built-in voltage [V] (derived: Vtm0 * log(nsd * ndep / (ni * ni)))

    // Quantum Correction Parameters (Coxeff calculation)
    Real vtfbphi2 = 0.0;    ///< Vt*(Vfb+phi) for quantum correction [V] (derived)
    Real vtfbphi1 = 0.0;    ///< Field term of MOBMOD 2: 2 or 2.5 (TYPE VTH0 - VFB - phi) [V] (derived)
    Real epssub = 0.0;      ///< Substrate permittivity [F/m] (derived)
    Real coxp = 0.0;        ///< Physical oxide capacitance (toxp-based) [F/m²] (derived)
    Real threshold = 0.0;   ///< TYPE VTH0 with the shifts by the layout and DELVTO [V] (derived)
    Real poly_onset = 0.0;  ///< VFB + phi, the gate voltage from which the poly-gate depletes [V] (derived)
    Real leakage_offset = 0.0;   ///< Flat-band voltage of the overlaps in GIDL and GISL [V] (derived)
    Real mobility_offset = 0.0;  ///< That the work function takes from the field of the mobility [V] (derived)

    //==========================================================================
    // Threshold Voltage Parameters
    //==========================================================================

    Real vth0 = 0.7;        ///< Threshold voltage at Vbs=0, long/wide channel [V]
    Real k1 = 0.0;          ///< First-order body-effect coefficient [V^0.5] (BSIM4 default, matches ngspice)
    Real k2 = 0.0;          ///< Second-order body-effect coefficient
    Real k3 = 80.0;         ///< Narrow width effect coefficient
    Real k3b = 0.0;         ///< Body-effect coefficient of k3
    Real w0 = 2.5e-6;       ///< Narrow width parameter [m]
    Real dvt0 = 2.2;        ///< Short-channel effect coefficient 0
    Real dvt1 = 0.53;       ///< Short-channel effect coefficient 1
    Real dvt2 = -0.032;     ///< Short-channel effect coefficient 2 [V⁻¹]
    Real dvt0w = 0.0;       ///< Narrow width effect coefficient 0 [m⁻¹]
    Real dvt1w = 5.3e6;     ///< Narrow width effect coefficient 1 [m⁻¹]
    Real dvt2w = -0.032;    ///< Narrow width effect coefficient 2 [V⁻¹]
    Real drout = 0.56;      ///< DIBL coefficient of output resistance
    Real dsub = 0.56;       ///< DIBL coefficient in linear region
    Real lpe0 = 1.74e-7;    ///< Lateral non-uniform doping parameter at Vbs=0 [m] (ngspice default)
    Real lpeb = 0.0;        ///< Lateral non-uniform doping effect on Vth [Vm]
    Real dvtp0 = 0.0;       ///< Pocket-implant length [m]
    Real dvtp1 = 0.0;       ///< Drain-bias dependence of the pocket length [1/V]
    Real dvtp2 = 0.0;       ///< Length-dependent asymmetric shift [V m^DVTP3]
    Real dvtp3 = 0.0;       ///< Length exponent of the asymmetric shift
    Real dvtp4 = 0.0;       ///< Drain-bias scale of the asymmetric shift [1/V]
    Real dvtp5 = 0.0;       ///< Length-independent asymmetric shift [V]

    //==========================================================================
    // Mobility Parameters
    //==========================================================================

    Real u0 = 0.067;        ///< Low-field mobility at tnom [m²/Vs] (NMOS default; see u0_given)
    Real ua = 1.0e-9;       ///< First-order mobility degradation coefficient [m/V]
    // BSIM4 manual, appendix A, and the BSIM4 4.8.3 code (b4set.c): 1.0e-19
    Real ub = 1.0e-19;      ///< Second-order mobility degradation coefficient [(m/V)²]
    // UA, UC and UC1 default by MOBMOD (bsim4_params_from_model); these are
    // the defaults for MOBMOD = 0 (BSIM4 manual, appendix A)
    Real uc = -0.0465e-9;   ///< Body-effect coefficient of mobility degradation [m/V²]
    Real ud = 0.0;          ///< Vds dependence of mobility degradation
    Real up = 0.0;          ///< Mobility channel length coefficient [1/m²]
    Real lp = 1.0e-8;       ///< Mobility channel length exponential coefficient [m]
    Real eu = 1.67;         ///< Exponent of mobility degradation
    Real ucs = 1.67;        ///< Exponent of the Coulomb scattering of MOBMOD 3
    Real ucste = -4.775e-3; ///< Temperature exponent of UCS
    Real voff = -0.08;      ///< Offset voltage in subthreshold region [V]
    Real tvoff = 0.0;       ///< Relative temperature coefficient of VOFF [1/K]
    Real voffl = 0.0;       ///< Channel length dependence of voff [Vm]
    Real minv = 0.0;        ///< Vgsteff fitting parameter for moderate inversion
    Real minvcv = 0.0;      ///< Vgsteff fitting parameter for CV in moderate inversion
    Real fprout = 0.0;      ///< Pocket implant coefficient of output resistance [V/sqrt(m)]
    Real pdits = 0.0;       ///< Drain-induced threshold shift coefficient of output resistance [1/V]
    Real pditsd = 0.0;      ///< Drain bias dependence of the DITS Early voltage [1/V]
    Real pditsl = 0.0;      ///< Length dependence of the DITS Early voltage [1/m]
    Real delta = 0.01;      ///< Effective Vds parameter [V]
    Real rsh = 0.0;         ///< Source/drain diffusion sheet resistance [ohm/square]
    Real rdsw = 200.0;      ///< Parasitic resistance per width [Ω·µm]
    Real rdswmin = 0.0;     ///< Minimum rdsw at large gate overdrive [Ω·µm]
    Real rswmin = 0.0, rdwmin = 0.0;  ///< External S/D resistance floors per width
    Real rsw = 100.0;       ///< Source parasitic resistance per width [Ω·µm]
    Real rdw = 100.0;       ///< Drain parasitic resistance per width [Ω·µm]
    Real prwg = 1.0;        ///< Gate-bias effect on rdsw [V⁻¹] (BSIM4.8.3 default = 1.0)
    Real prwb = 0.0;        ///< Body-effect on rdsw [V⁻⁰·⁵]
    Real prt = 0.0;         ///< Temperature coefficient of parasitic resistance [Ω·µm]
    Real eta0 = 0.08;       ///< DIBL effect in subthreshold region
    Real teta0 = 0.0;       ///< DIBL coefficient slope per relative temperature change
    Real etab = -0.07;      ///< Body-bias coefficient of DIBL effect [V⁻¹]

    //==========================================================================
    // Channel Length Modulation & DIBL Parameters
    //==========================================================================

    Real pclm = 1.3;        ///< Channel length modulation parameter
    Real pdiblc1 = 0.39;    ///< First DIBL effect correction parameter
    Real pdiblc2 = 0.0086;  ///< Second DIBL effect correction parameter
    Real pdiblcb = 0.0;     ///< Body-effect coefficient of DIBL correction
    Real pscbe1 = 4.24e8;   ///< First substrate current body-effect parameter [V/m]
    Real pscbe2 = 1.0e-5;   ///< Second substrate current body-effect parameter [m/V]
    Real pvag = 0.0;        ///< Gate dependence of Early voltage
    Real wr = 1.0;          ///< Width dependence of rds
    Real dwg = 0.0;         ///< Gate bias coefficient of Weff [m/V]
    Real dwb = 0.0;         ///< Body bias coefficient of Weff [m/V^0.5]
    Real b0 = 0.0;          ///< Abulk narrow width parameter [m]
    Real b1 = 0.0;          ///< Abulk narrow width parameter [m]
    Real alpha0 = 0.0;      ///< Impact-ionization current [m/V]
    Real alpha1 = 0.0;      ///< Length-independent part of alpha0 [1/V]
    Real beta0 = 0.0;       ///< Exponent of the impact-ionization current [V]; 0 turns it off

    // The velocity overshoot counts for a positive LAMBDA of the card, and the
    // limit of the velocity at the source end for a positive VTL
    bool velocity_overshoot = false, source_velocity_limit = false;
    Real lambda = 0.0;      ///< Velocity overshoot coefficient [m^3/(V s)]
    Real vtl = 2.0e5;       ///< Thermal velocity [m/s]
    /// Backscattering coefficient of the velocity limit. The BSIM4 4.8.3 code
    /// says that it raises a value below 3 to 3, but computes with the value.
    Real xn = 3.0;
    Real lc = 5.0e-9;       ///< Length of the backscattering [m]

    //==========================================================================
    // Temperature Parameters
    //==========================================================================

    Real tnom = 300.15;     ///< Parameter measurement temperature [K] (27°C)
    Real kt1 = -0.11;       ///< Temperature coefficient of Vth [V]
    Real kt1l = 0.0;        ///< Channel length sensitivity of kt1 [Vm]
    Real kt2 = 0.022;       ///< Body-bias coefficient of Vth temperature effect
    Real ute = -1.5;        ///< Mobility temperature exponent
    Real ua1 = 1.0e-9;      ///< Temperature coefficient of ua [m/V]
    Real ub1 = -1.0e-18;    ///< Temperature coefficient of ub [(m/V)²]
    Real uc1 = -0.056e-9;   ///< Temperature coefficient of uc [m/V²] (MOBMOD = 0)
    Real ud1 = 0.0;         ///< Temperature coefficient of ud
    // Note: 'at' and 'prt' are already defined in Process and Mobility sections

    //==========================================================================
    // The tunnelling current through the gate oxide: from the gate to the
    // channel (Igc) and to the overlaps with source and drain (Igs, Igd)
    // with IGCMOD, and to the bulk (Igb) with IGBMOD. A NaN stands for the
    // default, which depends on the polarity or, for PIGCD, on the bias.
    //==========================================================================

    int igcmod = 0;         ///< 0: no current; 1: Igc with VTH0; 2: Igc with Vth
    int igbmod = 0;         ///< 0: no current; 1: Igb
    Real aigc = std::numeric_limits<Real>::quiet_NaN();    ///< Barrier of Igc [(F s²/g)^0.5/m]
    Real bigc = std::numeric_limits<Real>::quiet_NaN();    ///< Its slope in the oxide voltage [(F s²/g)^0.5/(m V)]
    Real cigc = std::numeric_limits<Real>::quiet_NaN();    ///< Its second coefficient [1/V]
    Real aigs = std::numeric_limits<Real>::quiet_NaN();    ///< The same for Igs
    Real bigs = std::numeric_limits<Real>::quiet_NaN();
    Real cigs = std::numeric_limits<Real>::quiet_NaN();
    Real aigd = std::numeric_limits<Real>::quiet_NaN();    ///< The same for Igd
    Real bigd = std::numeric_limits<Real>::quiet_NaN();
    Real cigd = std::numeric_limits<Real>::quiet_NaN();
    Real aigbacc = 1.36e-2; ///< The same for Igb in accumulation
    Real bigbacc = 1.71e-3;
    Real cigbacc = 0.075;
    Real aigbinv = 1.11e-2; ///< The same for Igb in inversion
    Real bigbinv = 9.49e-4;
    Real cigbinv = 0.006;
    Real eigbinv = 1.1;     ///< Oxide voltage at which Igb in inversion starts [V]
    Real nigc = 1.0;        ///< Swing factor of the carriers of Igc
    Real nigbacc = 1.0;     ///< Swing factor of the carriers of Igb in accumulation
    Real nigbinv = 3.0;     ///< Swing factor of the carriers of Igb in inversion
    Real dlcig = 0.0;       ///< Length of the overlap that carries Igs [m]
    Real dlcigd = 0.0;      ///< Length of the overlap that carries Igd [m]
    Real poxedge = 1.0;     ///< Oxide thickness of the overlaps over TOXE
    Real pigcd = std::numeric_limits<Real>::quiet_NaN();   ///< Fall of Igc along the channel per volt of Vdseff [1/V]
    Real ntox = 1.0;        ///< Exponent of the ratio TOXREF / TOXE
    Real toxref = 3.0e-9;   ///< Reference oxide thickness [m]
    Real vfbsdoff = 0.0;    ///< Offset of the flat band of the overlaps [V]
    Real tvfbsdoff = 0.0;   ///< Its temperature coefficient [1/K]

    //==========================================================================
    // GIDL and GISL: the gate-induced leakage from the drain, and from the
    // source, to the bulk. A parameter of GISL that is NaN takes the value
    // of its counterpart of GIDL.
    //==========================================================================

    int gidlmod = 0;        ///< 0: the original equation; 1: that of BSIM4.7, with RGIDL, KGIDL and FGIDL
    Real agidl = 0.0;       ///< Pre-exponential coefficient [S], 0 for no leakage
    Real bgidl = 2.3e9;     ///< Exponential coefficient [V/m]
    Real cgidl = 0.5;       ///< Body-bias coefficient [V³]
    Real egidl = 0.8;       ///< Band bending at the onset [V]
    Real rgidl = 1.0;       ///< Gate-bias coefficient
    Real kgidl = 0.0;       ///< Body-bias coefficient of GIDLMOD 1 [V]
    Real fgidl = 1.0;       ///< Body-bias offset of GIDLMOD 1 [V]
    Real agisl = std::numeric_limits<Real>::quiet_NaN();
    Real bgisl = std::numeric_limits<Real>::quiet_NaN();
    Real cgisl = std::numeric_limits<Real>::quiet_NaN();
    Real egisl = std::numeric_limits<Real>::quiet_NaN();
    Real rgisl = std::numeric_limits<Real>::quiet_NaN();
    Real kgisl = std::numeric_limits<Real>::quiet_NaN();
    Real fgisl = std::numeric_limits<Real>::quiet_NaN();
    Real gidlclamp = -1.0e-5; ///< Upper limit of Vbd - FGIDL in GIDLMOD 1 [V], below zero
    Real idovvdsc = 1.0e-9;   ///< Clamp for Idov-Vds term in CV/Noise equations

    //==========================================================================
    // Stress of the shallow trench isolation (BSIM4 manual, chapter 14): it
    // depends on the distances SA and SB of the gate from the edges of the
    // diffusion, relative to those of the transistor that the card describes
    //==========================================================================

    Real saref = 1.0e-6;    ///< SA of the card's transistor [m]
    Real sbref = 1.0e-6;    ///< SB of the card's transistor [m]
    Real wlod = 0.0;        ///< Width correction in the size factors below [m]
    Real ku0 = 0.0;         ///< Change of the mobility [m]
    Real kvsat = 0.0;       ///< The same for the saturation velocity, relative to KU0, from -1 to 1
    Real kvth0 = 0.0;       ///< Shift of the threshold voltage [V m]
    Real tku0 = 0.0;        ///< Temperature coefficient of KU0
    Real lku0 = 0.0;        ///< Length factor of KU0 [m^LLODKU0]
    Real wku0 = 0.0;        ///< Width factor of KU0 [m^WLODKU0]
    Real pku0 = 0.0;        ///< Factor of KU0 by both
    Real llodku0 = 0.0;     ///< Exponent of the length for KU0
    Real wlodku0 = 0.0;     ///< Exponent of the width for KU0
    Real lkvth0 = 0.0;      ///< Length factor of KVTH0 [m^LLODVTH]
    Real wkvth0 = 0.0;      ///< Width factor of KVTH0 [m^WLODVTH]
    Real pkvth0 = 0.0;      ///< Factor of KVTH0 by both
    Real llodvth = 0.0;     ///< Exponent of the length for KVTH0
    Real wlodvth = 0.0;     ///< Exponent of the width for KVTH0
    Real stk2 = 0.0;        ///< Shift of K2 [m]
    Real lodk2 = 1.0;       ///< Exponent of the size factor of KVTH0 in the shift of K2
    Real steta0 = 0.0;      ///< Shift of ETA0 [m]
    Real lodeta0 = 1.0;     ///< Exponent of the size factor of KVTH0 in the shift of ETA0

    //==========================================================================
    // Proximity of the well's edge (BSIM4 manual, chapter 15), by the integrals
    // SCA, SCB and SCC of the element line or the distance SC
    //==========================================================================

    int wpemod = 0;         ///< 1: computed
    Real web = 0.0;         ///< Weight of SCB
    Real wec = 0.0;         ///< Weight of SCC
    Real kvth0we = 0.0;     ///< Shift of the threshold voltage [V]
    Real k2we = 0.0;        ///< Shift of K2
    Real ku0we = 0.0;       ///< Relative change of the mobility
    Real scref = 1.0e-6;    ///< Reference distance of the integrals [m]

    //==========================================================================
    // Gate Overlap Capacitance Parameters
    //==========================================================================

    Real cgso = std::numeric_limits<Real>::quiet_NaN(); ///< Gate-source overlap capacitance per width [F/m]
    Real cgdo = std::numeric_limits<Real>::quiet_NaN(); ///< Gate-drain overlap capacitance per width [F/m]
    Real cgbo = std::numeric_limits<Real>::quiet_NaN(); ///< Gate-bulk overlap capacitance per length [F/m]
    Real cgsl = 0.0;        ///< New gate-source overlap capacitance [F/m]
    Real cgdl = 0.0;        ///< New gate-drain overlap capacitance [F/m]
    Real ckappas = 0.6;     ///< S/D to channel coupling coefficient
    Real ckappad = std::numeric_limits<Real>::quiet_NaN(); ///< Defaults to CKAPPAS
    Real cf = std::numeric_limits<Real>::quiet_NaN(); ///< Outer fringe [F/m], derived from TOXE if omitted
    Real xpart = 0.0;       ///< Drain charge partition selector (negative disables intrinsic charge)
    int cvchargemod = 0;    ///< Effective gate overdrive selector for C-V
    Real voffcvl = 0.0;     ///< Length correction to the C-V overdrive offset [V m]
    Real dlc = std::numeric_limits<Real>::quiet_NaN();  ///< C-V length reduction (defaults to LINT)
    Real dwc = std::numeric_limits<Real>::quiet_NaN();  ///< C-V width reduction (defaults to WINT)
    Real clc = 1.0e-7;      ///< Constant term for short-channel Leff CV model [m]
    Real cle = 0.6;         ///< Exponential term for short-channel Leff CV model
    Real vfbcv = -1.0;      ///< Flat-band voltage for C-V model [V]
    Real acde = 1.0;        ///< Exponential coefficient for finite charge thickness
    Real moin = 15.0;       ///< Coefficient for gate-bias-dependent surface potential
    Real noff = 1.0;        ///< C-V turn-on/off parameter
    Real voffcv = 0.0;      ///< C-V lateral shift parameter [V]
    Real tvoffcv = 0.0;     ///< Relative temperature coefficient of VOFFCV [1/K]

    //==========================================================================
    // Junction Diode Parameters
    //==========================================================================

    Real cjs = 5.0e-4;      ///< Source bottom junction capacitance per area [F/m²]
    Real cjd = 5.0e-4;      ///< Drain bottom junction capacitance per area [F/m²]
    Real mjs = 0.5;         ///< Source bottom junction grading coefficient
    Real mjd = 0.5;         ///< Drain bottom junction grading coefficient
    Real pbs = 1.0;         ///< Source bottom junction built-in potential [V]
    Real pbd = 1.0;         ///< Drain bottom junction built-in potential [V]
    Real cjsws = 5.0e-10;   ///< Source sidewall junction capacitance [F/m]
    Real cjswd = 5.0e-10;   ///< Drain sidewall junction capacitance [F/m]
    Real mjsws = 0.33;      ///< Source sidewall junction grading coefficient
    Real mjswd = 0.33;      ///< Drain sidewall junction grading coefficient
    Real pbsws = 1.0;       ///< Source sidewall junction built-in potential [V]
    Real pbswd = 1.0;       ///< Drain sidewall junction built-in potential [V]
    Real cjswgs = 5.0e-10;  ///< Source gate-edge sidewall junction capacitance [F/m]
    Real cjswgd = 5.0e-10;  ///< Drain gate-edge sidewall junction capacitance [F/m]
    Real mjswgs = 0.33;     ///< Source gate-edge sidewall grading coefficient
    Real mjswgd = 0.33;     ///< Drain gate-edge sidewall grading coefficient
    Real pbswgs = 1.0;      ///< Source gate-edge sidewall built-in potential [V]
    Real pbswgd = 1.0;      ///< Drain gate-edge sidewall built-in potential [V]
    // Bottom, isolation-edge and gate-edge junction C-V temperature coefficients.
    Real tcj = 0.0, tcjsw = 0.0, tcjswg = 0.0;  ///< Capacitance slopes [1/K]
    Real tpb = 0.0, tpbsw = 0.0, tpbswg = 0.0;  ///< Potential slopes [V/K]
    Real jss = 1.0e-4;      ///< Source bottom junction saturation current density [A/m²]
    Real jsd = 1.0e-4;      ///< Drain bottom junction saturation current density [A/m²]
    Real jsws = 0.0;        ///< Source sidewall junction saturation current [A/m]
    Real jswd = 0.0;        ///< Drain sidewall junction saturation current [A/m]
    Real jswgs = 0.0;       ///< Source gate-edge sidewall saturation current [A/m]
    Real jswgd = 0.0;       ///< Drain gate-edge sidewall saturation current [A/m]
    Real njs = 1.0;          ///< Source junction emission coefficient
    Real njd = 1.0;          ///< Drain junction emission coefficient
    Real ijthsrev = 0.1;    ///< Source reverse limiting current [A]
    Real ijthsfwd = 0.1;    ///< Source forward limiting current [A]
    Real ijthdrev = 0.1;    ///< Drain reverse limiting current [A]
    Real ijthdfwd = 0.1;    ///< Drain forward limiting current [A]
    Real xjbvs = 1.0;       ///< Source junction breakdown fitting factor
    Real xjbvd = 1.0;       ///< Drain junction breakdown fitting factor
    Real bvs = 10.0;        ///< Source breakdown voltage [V]
    Real bvd = 10.0;        ///< Drain breakdown voltage [V]
    Real xtis = 3.0;        ///< Source junction current temperature exponent
    Real xtid = 3.0;        ///< Drain junction current temperature exponent

    //==========================================================================
    // Asymmetric S/D Junction Diode Model (a BSIM4 extension)
    //==========================================================================

    Real jtss = 0.0;        ///< Source bottom saturation current density [A/m²]
    Real jtsd = 0.0;        ///< Drain bottom saturation current density [A/m²]
    Real jtssws = 0.0;      ///< Source sidewall saturation current [A/m]
    Real jtsswd = 0.0;      ///< Drain sidewall saturation current [A/m]
    Real jtsswgs = 0.0;     ///< Source gate-edge saturation current [A/m]
    Real jtsswgd = 0.0;     ///< Drain gate-edge saturation current [A/m]
    Real njts = 20.0;       ///< Non-ideality factor for tunneling current
    Real njtsd = 20.0;      ///< Non-ideality factor for drain tunneling
    Real njtssw = 20.0;     ///< Non-ideality factor for source sidewall tunneling
    Real njtsswd = 20.0;    ///< Non-ideality factor for drain sidewall tunneling
    Real njtsswg = 20.0;    ///< Non-ideality factor for source gate-edge tunneling
    Real njtsswgd = 20.0;   ///< Non-ideality factor for drain gate-edge tunneling
    Real jtweff = 0.0;      ///< Gate-edge tunneling width scale [m]
    Real xtss = 0.02, xtsd = 0.02;          ///< Bottom density temperature exponents
    Real xtssws = 0.02, xtsswd = 0.02;      ///< Isolation-edge density temperature exponents
    Real xtsswgs = 0.02, xtsswgd = 0.02;    ///< Gate-edge density temperature exponents
    Real tnjts = 0.0, tnjtsd = 0.0;         ///< Bottom emission temperature coefficients
    Real tnjtssw = 0.0, tnjtsswd = 0.0;     ///< Isolation-edge emission temperature coefficients
    Real tnjtsswg = 0.0, tnjtsswgd = 0.0;   ///< Gate-edge emission temperature coefficients
    Real vtss = 10.0;       ///< Source bottom tunneling voltage scale [V]
    Real vtsd = 10.0;       ///< Drain bottom tunneling voltage scale [V]
    Real vtssws = 10.0;     ///< Source sidewall tunneling voltage scale [V]
    Real vtsswd = 10.0;     ///< Drain sidewall tunneling voltage scale [V]
    Real vtsswgs = 10.0;    ///< Source gate-edge tunneling voltage scale [V]
    Real vtsswgd = 10.0;    ///< Drain gate-edge tunneling voltage scale [V]

    //==========================================================================
    // Noise Parameters
    //==========================================================================

    Real noia = std::numeric_limits<Real>::quiet_NaN(); ///< Trap density coefficient A, polarity-dependent default
    Real noib = std::numeric_limits<Real>::quiet_NaN(); ///< Trap density coefficient B, polarity-dependent default
    Real noic = 8.75e9;     ///< Trap density coefficient C, as in b4set.c (the manual has 8.75)
    Real em = 4.1e7;        ///< Saturation field for noise [V/m]
    Real ntnoi = 1.0;       ///< Noise parameter for thermal noise
    Real lintnoi = 0.0;     ///< Lint offset for noise [m]
    Real ef = 1.0;          ///< Flicker noise frequency exponent
    Real af = 1.0;          ///< Flicker noise current exponent
    Real kf = 0.0;          ///< Flicker noise coefficient
    Real tnoia = 1.5;       ///< Length dependence of the channel-noise coefficient
    Real tnoib = 3.5;       ///< Length dependence of the gate-noise coefficient
    Real tnoic = 0.0;       ///< Length dependence of the gate/drain correlation
    Real rnoia = 0.577;     ///< Channel thermal-noise coefficient
    Real rnoib = 0.5164;    ///< Gate thermal-noise coefficient
    Real rnoic = 0.395;     ///< Gate/drain thermal-noise correlation coefficient

    //==========================================================================
    // Layout-Dependent Parasitics (a BSIM4 extension)
    //==========================================================================

    Real dmcg = 0.0;        ///< Contact center to gate edge [m]
    Real dmci = std::numeric_limits<Real>::quiet_NaN(); ///< Contact center to isolation edge [m], defaults to DMCG
    Real dmdg = 0.0;        ///< Contact center to gate edge of a merged end [m]
    Real dmcgt = 0.0;       ///< Test structure adjustment to DMCG and DMDG [m]
    Real dwj = std::numeric_limits<Real>::quiet_NaN();  ///< Junction width reduction (defaults to DWC) [m]
    Real xrcrg1 = 12.0;     ///< Scale of the channel input conductance
    Real xrcrg2 = 1.0;      ///< Weight of carrier diffusion in the input conductance
    Real rshg = 0.1;        ///< Gate electrode sheet resistance [ohm/square]
    Real xgw = 0.0;         ///< Distance from gate contact to channel edge [m]
    Real xgl = 0.0;         ///< Offset of gate length [m]
    Real ngcon = 1.0;       ///< Number of gate contacts

    //==========================================================================
    // Geometry Scaling Parameters
    //==========================================================================

    Real xl = 0.0;          ///< Length offset due to mask and etch [m]
    Real xw = 0.0;          ///< Width offset due to mask and etch [m]
    Real lint = 0.0;        ///< Length offset for I-V model [m]
    Real ll = 0.0;          ///< Length reduction parameter [m·m]
    Real llc = std::numeric_limits<Real>::quiet_NaN();         ///< Length reduction parameter for C-V [m·m]
    Real lln = 1.0;         ///< Length reduction exponent
    Real lw = 0.0;          ///< Length reduction parameter [m·m]
    Real lwc = std::numeric_limits<Real>::quiet_NaN();         ///< Length reduction parameter for C-V [m·m]
    Real lwn = 1.0;         ///< Length reduction exponent
    Real lwl = 0.0;         ///< Length reduction parameter [m²·m]
    Real lwlc = std::numeric_limits<Real>::quiet_NaN();        ///< Length reduction parameter for C-V [m²·m]
    Real wint = 0.0;        ///< Width offset for I-V model [m]
    Real wl = 0.0;          ///< Width reduction parameter [m·m]
    Real wlc = std::numeric_limits<Real>::quiet_NaN();         ///< Width reduction parameter for C-V [m·m]
    Real wln = 1.0;         ///< Width reduction exponent
    Real ww = 0.0;          ///< Width reduction parameter [m·m]
    Real wwc = std::numeric_limits<Real>::quiet_NaN();         ///< Width reduction parameter for C-V [m·m]
    Real wwn = 1.0;         ///< Width reduction exponent
    Real wwl = 0.0;         ///< Width reduction parameter [m²·m]
    Real wwlc = std::numeric_limits<Real>::quiet_NaN();        ///< Width reduction parameter for C-V [m²·m]

    //==========================================================================
    // Instance Parameters (set for each device)
    //==========================================================================

    Real w = 5.0e-6;        ///< Drawn channel width [m] (5µm default)
    Real l = 5.0e-6;        ///< Drawn channel length [m] (5µm default)
    Real nf = 1.0;          ///< Number of device fingers
    Real m = 1.0;           ///< Multiplier (number of parallel devices)
    Real mult_i = 1.0;      ///< Current variability multiplier
    Real mult_q = 1.0;      ///< Charge variability multiplier
    Real mult_fn = 1.0;     ///< Flicker-noise variability multiplier
    Real min = 0;           ///< Minimize drain (0) or source (1) diffusion for even NF
    Real as = std::numeric_limits<Real>::quiet_NaN(); ///< Source diffusion area [m²], from layout if omitted
    Real ad = std::numeric_limits<Real>::quiet_NaN(); ///< Drain diffusion area [m²], from layout if omitted
    Real ps = std::numeric_limits<Real>::quiet_NaN(); ///< Source perimeter [m], from geometry if omitted
    Real pd = std::numeric_limits<Real>::quiet_NaN(); ///< Drain perimeter [m], from geometry if omitted
    Real nrd = std::numeric_limits<Real>::quiet_NaN(); ///< Drain squares, omitted for layout selection
    Real nrs = std::numeric_limits<Real>::quiet_NaN(); ///< Source squares, omitted for layout selection
    Real sa = 0.0, sb = 0.0;  ///< Distances of the outer gates from the edges of the diffusion [m]; 0: no stress
    Real sd = 0.0;          ///< Distance between neighboring fingers [m]
    /// Integrals of the well proximity; without any of them they follow from SC
    Real sca = std::numeric_limits<Real>::quiet_NaN();
    Real scb = std::numeric_limits<Real>::quiet_NaN();
    Real scc = std::numeric_limits<Real>::quiet_NaN();
    Real sc = 0.0;          ///< Distance from the well's edge [m]
    Real delvto = 0.0;      ///< Shift of the threshold and the flat-band voltage [V]
    Real mulu0 = 1.0;       ///< Factor of the low-field mobility
    Real off = 0.0;         ///< Device disable flag (1=disable, 0=enable)

    //==========================================================================
    // Resistances of the substrate, for the whole device (RBODYMOD; BSIM4
    // manual, section 9.3)
    //==========================================================================

    Real gbmin = 1e-12;     ///< Conductance in parallel with each of them [S]
    // RBODYMOD = 1 [ohm]
    Real rbpb = 50.0;       ///< From the channel's body to the bulk terminal
    Real rbps = 50.0;       ///< From the channel's body to the substrate at the source
    Real rbpd = 50.0;       ///< From the channel's body to the substrate at the drain
    Real rbsb = 50.0;       ///< From the substrate at the source to the bulk terminal
    Real rbdb = 50.0;       ///< From the substrate at the drain to the bulk terminal
    // RBODYMOD = 2: R0 (Leff/um)^L (Weff/um)^W NF^NF of each, or of its
    // horizontal (X) and vertical (Y) contacts in parallel. NaN: not given
    Real rbps0 = std::numeric_limits<Real>::quiet_NaN(), rbpsl = 0.0, rbpsw = 0.0, rbpsnf = 0.0;
    Real rbpd0 = std::numeric_limits<Real>::quiet_NaN(), rbpdl = 0.0, rbpdw = 0.0, rbpdnf = 0.0;
    Real rbpbx0 = 100.0, rbpbxl = 0.0, rbpbxw = 0.0, rbpbxnf = 0.0;
    Real rbpby0 = 100.0, rbpbyl = 0.0, rbpbyw = 0.0, rbpbynf = 0.0;
    Real rbsbx0 = std::numeric_limits<Real>::quiet_NaN(), rbsby0 = std::numeric_limits<Real>::quiet_NaN();
    Real rbdbx0 = std::numeric_limits<Real>::quiet_NaN(), rbdby0 = std::numeric_limits<Real>::quiet_NaN();
    Real rbsdbxl = 0.0, rbsdbxw = 0.0, rbsdbxnf = 0.0;  ///< Of RBSBX0 and RBDBX0
    Real rbsdbyl = 0.0, rbsdbyw = 0.0, rbsdbynf = 0.0;  ///< Of RBSBY0 and RBDBY0

    //==========================================================================
    // Model Selection Flags
    //==========================================================================

    int mobmod = 0;         ///< Mobility model selector (0 to 6)
    int rdsmod = 0;         ///< S/D resistance model selector
    int rgatemod = 0;       ///< Gate resistance model selector
    int rbodymod = 0;       ///< Resistances of the substrate: 0 none, 1 as given, 2 by the size
    int capmod = 2;         ///< Capacitance model selector
    int trnqsmod = 0;       ///< Delay of the channel's charge in the transient: 0 none, 1 by its relaxation time
    int acnqsmod = 0;       ///< Delay of the channel in AC: 0 none, 1 by its relaxation time
    int fnoimod = 1;        ///< Flicker noise model selector
    int tnoimod = 0;        ///< Thermal noise model selector
    int permod = 1;         ///< Given PS and PD include the gate edge when nonzero
    int geomod = 0;         ///< Geometry-dependent parasitics model selector
    int rgeomod = 0;        ///< Source/drain resistance geometry model
    int mtrlmod = 0;        ///< Materials: 0 silicon with an oxide of TOXE, 1 those of the card with EOT
    int mtrlcompatmod = 0;  ///< TOXP and the mobility with MTRLMOD = 1: 0 by EOT and PHIG, 1 by EPSROX as before
    int diomod = 1;         ///< S/D junction diode IV model selector
    int tempmod = 0;        ///< Temperature model selector

    //==========================================================================
    // Binning: the terms LP, WP and PP of the card's parameters P (BSIM4
    // manual, appendix A)
    //==========================================================================

    bool paramchk = true;   ///< Correct values out of their range (limit_to_ranges)
    int binunit = 1;        ///< 1: the terms take micrometres, else metres
    std::vector<bsim::BinningTerm<BSIM4Params>> binning;  ///< Until compute_derived_params applies them

    //==========================================================================
    // Helper Methods
    //==========================================================================

    /// The oxide that the gate's capacitance sees: TOXE of EPSROX, or EOT of SiO2
    Real electrical_oxide() const { return mtrlmod == 1 ? eot : toxe; }  // [m]
    Real oxide_permittivity() const { return (mtrlmod == 1 ? 3.9 : epsrox) * kBsim4Eps0; }  // [F/m]
    Real coxe() const { return oxide_permittivity() / electrical_oxide(); }                 // [F/m^2]

    /// The gate voltage less the voltage across the depleted layer of the gate,
    /// which starts at `onset` (BSIM4 4.8.3, BSIM4polyDepletion of b4ld.c)
    template <typename T>
    T effective_gate_voltage(const T& vgs, Real onset) const {
        const Real permittivity = mtrlmod == 1 ? epsrgate * kBsim4Eps0 : kBsim4EpsSi;
        if (!(ngate > 1e18 && ngate < 1e25 && permittivity > 0.0) || vgs <= onset) return vgs;
        const Real scale = 1e6 * kElectronCharge * permittivity * ngate / (coxe() * coxe());  // [V]
        return bsim::poly_depletion<T>(vgs, vgs - onset, scale);
    }

    /// The band gap [eV] and the intrinsic carrier density [cm^-3] of the substrate
    Real band_gap(Real temperature) const;
    Real intrinsic_density(Real temperature) const;

    bool uses_terminal_charges() const {
        return capmod >= 0 && capmod <= 2 && xpart >= 0.0 && mult_q != 0.0;
    }

    BSIM4Dimensions effective_dimensions() const;
    // Positive instance multipliers may be smaller than one. Retain the
    // existing channel-model fallbacks for a nonpositive multiplier.
    Real parallel_copies() const { return m > 0.0 ? m : 1.0; }
    Real channel_current_factor() const { return mult_i > 0.0 ? mult_i : 1e-3; }

    Real get_leff() const { return effective_dimensions().length; }
    Real get_weff() const { return effective_dimensions().width; }
    Real cv_length() const { return effective_dimensions().cv_length; }
    Real cv_width() const { return effective_dimensions().cv_width; }
    Real junction_width() const { return effective_dimensions().junction_width; }

    // Model-card reduction for default CGBO, before instance size corrections.
    Real cv_width_reduction() const { return std::isnan(dwc) ? wint : dwc; }

    Real asymmetric_pocket_amplitude() const;

    Real gate_electrode_resistance() const;  ///< Lumped electrode resistance [ohm]
    bool has_intrinsic_gate_resistance() const { return rgatemod == 2 || rgatemod == 3; }
    /// Whether the channel's charge follows the voltages with a relaxation time
    bool has_channel_delay() const { return acnqsmod == 1 || trnqsmod == 1; }
    Real diffusion_resistance(bool source) const;  ///< External diffusion resistance [ohm]
    /// Conductances of the substrate [S]
    struct BodyConductances {
        Real source, drain;                  ///< From the channel's body to that at the diffusions
        Real bulk;                           ///< From the channel's body to the bulk terminal
        Real source_to_bulk, drain_to_bulk;  ///< From the body at the diffusions to the bulk terminal
    };
    std::optional<BodyConductances> body_conductances() const;  ///< None with RBODYMOD = 0
    BSIM4JunctionGeometry junction_geometry(bool source) const;
    BSIM4JunctionDiode junction_diode(bool source, Real temperature) const;

    // BSIM4 13.3, 13.4, 13.6 and 13.7. Length corrections are independent of T.
    Real current_overdrive_offset(Real temperature) const {
        return current_overdrive_offset(temperature, get_leff());
    }
    Real current_overdrive_offset(Real temperature, Real leff) const {
        return voff * (1.0 + tvoff * (temperature - tnom)) + voffl / std::max(leff, 1e-9);
    }
    Real cv_overdrive_offset(Real temperature) const {
        return voffcv * (1.0 + tvoffcv * (temperature - tnom));
    }
    Real subthreshold_factor(Real temperature) const {
        return nfactor + tnfactor * ((temperature - tnom) / tnom);
    }
    Real dibl_coefficient(Real temperature) const {
        return eta0 + layout_.eta0 + teta0 * ((temperature - tnom) / tnom);
    }

    /// The flat-band voltage between the gate and the source or drain [V]
    /// (vfbsd in b4temp.c of the BSIM4 4.8.3 code): that of TNOM at every
    /// temperature, and 0 without NGATE. The access resistances of RDSMOD=1
    /// and the gate tunnelling current take it.
    Real diffusion_flat_band() const;
    bool computes_gate_tunnelling() const { return igcmod != 0 || igbmod != 0; }
    /// Throw std::domain_error when a parameter of a selected gate tunnelling
    /// current is out of its range (b4check.c).
    void check_gate_tunnelling() const;

    bool uses_nondefault_temperature_model() const { return tempmod >= 1 && tempmod <= 3; }
    /// Linear temperature scaling of the internal resistance and mobility parameters.
    Real transport_parameter(Real nominal, Real coefficient, Real temperature) const;
    /// UA, UB, UC and UD, in that order (BSIM4 section 13.2).
    std::array<Real, 4> mobility_coefficients(Real temperature) const;
    /// UCS at the operating temperature
    Real coulomb_exponent(Real temperature) const;
    /// VSAT and U0 at the operating temperature; std::domain_error where one
    /// is not positive, as b4check.c stops there
    Real saturation_velocity(Real temperature) const;
    Real low_field_mobility(Real temperature) const;

    /// Initialize derived parameters from basic parameters
    /// Call this after setting basic parameters like ndep, toxe, etc., the
    /// size (W, L, NF) and TYPE: the defaults that follow from other
    /// parameters are filled in, then the binning terms are applied, and the
    /// rest follows from the result, in the order of b4set.c and b4temp.c.
    /// Values out of their range are corrected, or std::domain_error is
    /// thrown, by the rules of b4check.c.
    /// They are those at TNOM (b4temp.c): the temperature of the device enters
    /// the equations by the functions above.
    void compute_derived_params();

    /// What the last compute_derived_params corrected, a sentence each
    std::vector<std::string> corrections;

private:
    /// The work function of the gate less that of the substrate's material with
    /// a doping [cm^-3], of its own type (sign = type) or the opposite one [V]
    Real work_function_difference(Real doping, Real sign) const;
    Real physical_oxide_from_eot() const;

    /// The values of the parameters that the card leaves out and whose
    /// defaults follow from TYPE or from other parameters of the card
    void fill_defaults();
    void apply_binning();
    void limit_to_ranges();
    void check_ranges() const;

    /// What the stress and the well's proximity change
    struct LayoutEffects {
        Real vth0 = 0.0, k2 = 0.0, eta0 = 0.0;  ///< Shifts of the parameters
        Real u0 = 1.0;                          ///< Factor of the mobility
        // 1/SA + 1/SB, by the distances of the centres of the gates, of this
        // transistor and of the card's; and the size factor of KU0
        Real stress = 0.0, reference_stress = 0.0, ku0_size = 1.0;
    };
    LayoutEffects layout_;
    /// The layout_ of the size and the element line's values
    LayoutEffects find_layout_effects();
    /// The factor by the stress of a transport parameter that changes with it
    /// as the mobility does (strength = 1) or in part
    Real stress_factor(Real strength, Real temperature) const;
};

/// BSIM4 parameters from the parameters of a .MODEL card (names in lower
/// case), with the checks of the version and the ranges. The parser and
/// subcircuit expansion both use it, so a model means the same at the top
/// level and inside a subcircuit; the instance values (W, L, M) are set by
/// the caller.
/// The names the model does not take are appended to unused. version is the
/// VERSION of the card as text (ModelDefinition::version, such as "4.8.3"),
/// empty when the card has none.
BSIM4Params bsim4_params_from_model(const std::map<std::string, Real>& model_params,
                                    const std::string& model_name,
                                    std::vector<std::string>* unused = nullptr,
                                    const std::string& version = {});

/// Set an instance parameter (W, L, NF, M, MIN, GEOMOD, AS, AD, PS, PD, NRD, NRS, SA, SB,
/// SD, SCA, SCB, SCC, SC, DELVTO, MULU0 and the MULT_ factors; the name in lower case) and say whether the name is one.
/// The card reader and the element line both set them here, the element line
/// last.
bool set_bsim4_instance_parameter(BSIM4Params& params, const std::string& key, Real value);

} // namespace kirimaspice::devices
