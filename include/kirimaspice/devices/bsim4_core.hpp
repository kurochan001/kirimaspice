// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception AND ECL-2.0

// Parts of this file are based on the BSIM4 4.8.3 model code (b4ld.c, b4temp.c),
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

#pragma once

#include "kirimaspice/core/dual.hpp"
#include "kirimaspice/core/types.hpp"
#include "kirimaspice/devices/mosfet_bsim4_params.hpp"
#include <array>
#include <limits>
#include <optional>
#include <utility>

namespace kirimaspice::devices {

/// A leakage current from one terminal to another, with its derivatives.
struct BSIM4Leakage {
    Real current = 0.0;  ///< Physical current into the first terminal [A]
    Real gm = 0.0;       ///< Its derivative in Vgs [S]
    Real gds = 0.0;      ///< Its derivative in Vds [S]
    Real gmb = 0.0;      ///< Its derivative in Vbs [S]
};

/// What the charges of CAPMOD 1 and 2 take from the bias and the threshold voltage
template <typename T>
struct BSIM4ChargeBias {
    T vgs_eff = 0.0;  ///< Gate voltage less the drop in the poly gate [V]
    T vgb = 0.0;      ///< The same to the limited voltage of the body [V]
    T vds = 0.0;
    T vth = 0.0;
    T n = 1.0;        ///< Factor of the subthreshold swing
    T abulk = 1.0;    ///< Bulk-charge factor of the C-V models
    bool reverse_mode = false;  ///< Drain and source have changed places
};

struct BSIM4OperatingPoint {
    Real ids = 0.0;    ///< Channel current (A), positive from drain to source
    Real gm = 0.0;     ///< dIds/dVgs (S)
    Real gds = 0.0;    ///< dIds/dVds (S)
    Real gmb = 0.0;    ///< dIds/dVbs (S)
    Real vth = 0.0;    ///< Effective threshold voltage (V)
    Real vdsat = 0.0;  ///< Velocity-saturation drain voltage (V)
    Real input_conductance = 0.0; ///< Intrinsic gate-to-channel charging conductance [S]
    std::array<Real, 3> d_input_conductance{}; ///< Derivatives in physical Vgs, Vds, Vbs [S/V]
    Real charge_rate = 0.0; ///< 1 / tau of the channel's charge, with has_channel_delay() [1/s]
    std::array<Real, 3> d_charge_rate{}; ///< Derivatives in physical Vgs, Vds, Vbs [1/(Vs)]
    BSIM4Leakage gidl;  ///< Gate-induced leakage from the drain to the bulk
    BSIM4Leakage gisl;  ///< Gate-induced leakage from the source to the bulk
    /// Impact ionization, from the end of the channel that is its drain to the bulk
    BSIM4Leakage drain_impact, source_impact;
    BSIM4Leakage gate_source;  ///< Tunnelling from the gate to the source (Igs and Igcs)
    BSIM4Leakage gate_drain;   ///< Tunnelling from the gate to the drain (Igd and Igcd)
    BSIM4Leakage gate_bulk;    ///< Tunnelling from the gate to the bulk (Igb)
    /// For intrinsic_charges() at the same voltages, with its derivatives in
    /// Vgs, Vds and Vbs; none where CAPMOD does not take it
    std::optional<BSIM4ChargeBias<core::Dual<3>>> charge_bias;
};

struct BSIM4NoiseOperatingPoint {
    Real ids = 0.0;                  ///< Total physical drain-to-source channel current [A]
    Real thermal_conductance = 0.0;  ///< Channel noise power divided by 4kT [S]
    Real unified_flicker_power = 0.0; ///< Unified channel noise at 1 Hz [A²/Hz]
    Real induced_noise_conductance = 0.0; ///< Total mode-2 drain noise divided by 4kT [S]
    Real gate_noise_time = 0.0;          ///< Gate-induced noise time constant [s]
    Real gate_noise_correlation = 0.0;   ///< Magnitude of the quadrature correlation
    Real source_noise_resistance = 0.0; ///< Series voltage noise power divided by 4kT [ohm]
    Real gate_source = 0.0, gate_drain = 0.0, gate_bulk = 0.0; ///< Gate tunnelling currents [A]
};

// Physical terminals in gate, drain, source, bulk order.
using BSIM4Terminals = std::array<Real, 4>;
using BSIM4ChargeJacobian = std::array<BSIM4Terminals, 4>;

struct BSIM4Capacitances {
    Real cgs = 0.0;
    Real cgd = 0.0;
    Real cgb = 0.0;
    Real cbd = 0.0;
    Real cbs = 0.0;
    // Total gate-side branch charge [C] when the overlap depends on bias.
    std::optional<Real> qgs, qgd;
    // Bulk-side diffusion junction depletion charges [C].
    Real qbd = 0.0, qbs = 0.0;
};

// The states of the channel equations. T is Real, or core::Dual where the
// derivatives in the terminal voltages are wanted: the equations are written
// once, and their derivatives follow from them.

template <typename T>
struct BSIM4BiasState {
    T vgs = 0.0;
    T vgd = 0.0;
    T vds = 0.0;
    T vbs = 0.0;
    T vdb = 0.0;
    T vgs_eff = 0.0;
    T vbs_eff = 0.0;
    T phis = 0.0;
    T sqrt_phis = 0.0;
    bool reverse_mode = false;  ///< True if Vds < 0 (drain-source swap applied)
};

template <typename T>
struct BSIM4ThresholdState {
    T vth = 0.0;
    T abulk = 1.0;
    T abulk0 = 1.0;       ///< Base Abulk (at Vgsteff=0)
    T abulk_unlimited = 1.0;  ///< Abulk0 before its lower limit
    T abulk_slope = 0.0;      ///< d Abulk / d Vgsteff, by AGS [1/V]
    T keta_factor = 1.0;  ///< 1 / (1 + KETA Vbseff), the body-bias factor of Abulk
    T n = 1.0;
    T ueff = 0.0;
    T depletion_capacitance = 0.0; ///< Depletion capacitance per unit area [F/m²]
    T width = 0.0;        ///< Effective channel width at the bias [m]
    T esat = 0.0;         ///< Saturation field [V/m]
    T esat_length = 0.0;  ///< Its product with the effective channel length [V], and the velocity overshoot
    T vdsat = 0.0;
    T vdseff = 0.0;       ///< Vds, limited smoothly to vdsat [V]
    T vadibl = std::numeric_limits<Real>::infinity();  ///< DIBL Early voltage [V]
    T vadits = std::numeric_limits<Real>::infinity();  ///< DITS Early voltage [V]
    T pocket_factor = 1.0;  ///< Pocket implant correction shared by CLM and DITS
    T pvag_term = 1.0;  ///< PVAG model term [dimensionless]
    T vgsteff = 0.0;  ///< Effective gate overdrive shared by the channel equations [V].
};

/// Currents of one finger, from drain to source in the orientation of the bias.
template <typename T>
struct BSIM4ChannelCurrent {
    T ids = 0.0;                ///< Channel current [A]
    T ids_conductance = 0.0;    ///< The same before the multiplication by Vdseff [A/V]
    T vdseff = 0.0;             ///< Effective Vds of that multiplication [V]
    T substrate = 0.0;          ///< Impact-ionization current from the drain to the bulk [A]
    T input_conductance = 0.0;  ///< Intrinsic gate-to-channel charging conductance [S]
};

/// Tunnelling currents of one finger, from the gate to each other terminal
/// (not swapped at Vds < 0), positive for a positive gate of an N-channel
/// device.
template <typename T>
struct BSIM4GateCurrents {
    T source = 0.0, drain = 0.0, bulk = 0.0;
};

/// BSIM4's short-channel factor of a length ratio x, about 1 / (2 (cosh x - 1)),
/// and its derivative with respect to x. The BSIM4 4.8.3 code computes it as
/// e^x / ((e^x - 1)^2 + 2 e^x MIN_EXP), and from x = EXP_THRESHOLD = 34 on
/// takes the constant 1 / (MAX_EXP - 2) with zero derivative, where the factor
/// is about e^-x. Theta0 of Vth takes it of DVT1 Leff / lt1, theta0vb0 of the
/// DIBL shift of DSUB Leff / lt0, and thetaRout of the output resistance of
/// DROUT Leff / lt0, with lt0 = factor1 sqrt(Xdep0).
struct BSIM4ShortChannelFactor {
    Real value = 0.0;
    Real derivative = 0.0;  ///< d value / d x
};
BSIM4ShortChannelFactor bsim4_short_channel_factor(Real x);

/// The equations of a BSIM4 device: currents, charges, capacitances and noise
/// at given voltages. An evaluation changes nothing in the object, so several
/// threads may evaluate one device at the same time.
class BSIM4Core {
public:
    BSIM4Core(const BSIM4Params& params, bool p_channel);
    const BSIM4Dimensions& dimensions() const { return dimensions_; }
    /// Coxe over the whole gate, for the charges [F]
    Real oxide_capacitance() const;

    /// Compute what the equations take from the card and this temperature
    /// once. An evaluation at any other temperature computes it for itself.
    void prepare(Real temperature) { prepared_ = constants(temperature); }

    /// Evaluate BSIM4 operating point
    /// @param vg Gate voltage [V]
    /// @param vd Drain voltage [V]
    /// @param vs Source voltage [V]
    /// @param vb Bulk voltage [V]
    /// @param temperature Operating temperature [K]
    /// @param theta0vb0 Instance-specific DIBL coefficient at Vbs=0
    /// @return Operating point (ids, gm, gds, gmb, vth, vdsat)
    BSIM4OperatingPoint evaluate(Real vg, Real vd, Real vs, Real vb,
                                   Real temperature, Real theta0vb0) const;
    BSIM4NoiseOperatingPoint evaluate_noise(Real vg, Real vd, Real vs, Real vb,
                                            Real temperature, Real theta0vb0) const;

    /// Quasi-static intrinsic charges [C] and optional dQi/dVj [F] (BSIM4 chapter 7).
    /// With the operating point of evaluate() at the same voltages they take
    /// its threshold voltage and do not compute it again.
    BSIM4Terminals intrinsic_charges(const BSIM4Terminals& voltages, Real temperature,
                                     Real theta0vb0, BSIM4ChargeJacobian* jacobian = nullptr,
                                     const BSIM4OperatingPoint* at_voltages = nullptr) const;

    /// Two-terminal overlap and junction capacitances, plus Meyer branches for legacy modes.
    /// Uses the same polarity handling as evaluate(): vgs/vds are internally
    /// transformed to positive values for P-channel. vth is the threshold as
    /// evaluate() returns it, with the device's sign; the junction voltages
    /// are positive in each junction's forward direction.
    BSIM4Capacitances compute_capacitances(Real vg, Real vd, Real vs, Real vb,
                                           Real vth, Real temperature) const {
        return compute_capacitances(vg, vd, vs, vb, vth, temperature, vb, vb);
    }
    /// With the voltages of the substrate at the drain and at the source,
    /// which the junctions take, apart from that of the body vb
    BSIM4Capacitances compute_capacitances(Real vg, Real vd, Real vs, Real vb, Real vth, Real temperature,
                                           Real drain_body, Real source_body) const;

private:
    /// What the equations take from the card, the dimensions and the
    /// temperature, but not from the voltages
    struct Constants {
        Real given_temperature;  ///< The temperature that was asked for [K]
        Real temperature;        ///< The same, or TNOM where it is not positive [K]
        Real vt;                 ///< kT/q [V]
        Real coxe;               ///< Oxide capacitance of TOXE [F/m²]
        Real flat_band;          ///< zero_bias_flat_band [V]
        // Threshold voltage and swing
        Real narrow_width;       ///< TOXE phi / (Weff + W0) [V]
        Real lpeb_factor;        ///< sqrt(1 + LPEB / Leff)
        Real lpe0_shift;         ///< Shift by LPE0 [V]
        Real temperature_rise;   ///< T / TNOM - 1
        Real width_abulk;        ///< B0 / (Weff + B1)
        Real eta0;               ///< DIBL coefficient at zero body bias
        Real swing;              ///< NFACTOR at the temperature
        Real pocket_base, pocket_exponent;  ///< ln(1 + r) and ln(r / (1 + r)), r = DVTP0 / Leff
        Real pocket_vt;          ///< kT/q of the pocket-implant shift [V]
        // Vgsteff
        Real mstar;              ///< Its factor by MINV
        Real voff;               ///< Its offset voltage [V]
        Real cox_ratio;          ///< Coxe over the depletion capacitance at Vbs = 0
        // Mobility, saturation velocity, series and output resistance
        std::array<Real, 4> degradation;  ///< UA, UB, UC and UD
        Real u0;                 ///< Low-field mobility [m²/Vs]
        Real coulomb_exponent, overdrive_at_threshold;  ///< Of MOBMOD 3
        Real vsat;               ///< [m/s]
        Real rds0, rdswmin;      ///< RDSW and RDSWMIN of one finger [Ω]
        Real theta_rout;         ///< DIBL coefficient of the output resistance
        Real source_velocity;    ///< Limit of the velocity at the source end [m/s]; 0: none
        // C-V models
        Real cv_abulk;           ///< 1 + (CLC / Lactive)^CLE
        Real cv_mstar;           ///< Factor of the C-V overdrive by MINVCV
        Real cv_voff;            ///< Offset voltage of the C-V overdrive [V]
        Real debye, acde;        ///< A third of the Debye length [m], and ACDE for the doping
        Real channel_capacitance;  ///< Coxe WeffCV LeffCV of one finger [F]
    };
    Constants constants(Real temperature) const;
    /// Those of prepare(), or new ones in own
    const Constants& constants_at(Real temperature, std::optional<Constants>& own) const {
        if (prepared_ && prepared_->given_temperature == temperature) return *prepared_;
        return own.emplace(constants(temperature));
    }

    template <typename T>
    struct Channel {
        BSIM4BiasState<T> bias;
        BSIM4ThresholdState<T> th;
        BSIM4ChannelCurrent<T> current;
    };

    BSIM4OperatingPoint evaluate_bias(Real vg, Real vd, Real vs, Real vb, Real temperature,
                                      Real theta0vb0, BSIM4NoiseOperatingPoint* noise) const;

    /// Flat-band voltage at zero body and drain bias (vfbzb of b4temp.c) [V],
    /// from the parameters at TNOM.
    Real zero_bias_flat_band(Real temperature) const;
    /// Tunnelling currents through the gate oxide
    template <typename T>
    BSIM4GateCurrents<T> gate_tunnelling(const Channel<T>& channel, const Constants& k) const;

    template <typename T>
    std::array<T, 4> piecewise_charges(const std::array<T, 4>& v, const Constants& k, Real theta0vb0,
                                       Real oxide_cap) const;

    template <typename T>
    BSIM4BiasState<T> compute_bias(const T& vg, const T& vd, const T& vs, const T& vb) const;
    /// The threshold voltage, the swing factor n and the parts of Abulk that
    /// do not depend on Vgsteff
    template <typename T>
    BSIM4ThresholdState<T> compute_threshold(const BSIM4BiasState<T>& bias, const Constants& k, Real theta0vb0) const;
    /// The body-bias factor of Abulk in the charges, by KETAC
    template <typename T>
    T charge_body_factor(const BSIM4BiasState<T>& bias, const BSIM4ThresholdState<T>& th) const;
    template <typename T>
    BSIM4ChargeBias<T> charge_bias(const BSIM4BiasState<T>& bias, const BSIM4ThresholdState<T>& th,
                                   const Constants& k) const;
    /// The rest of the state: Vgsteff, Abulk, mobility, Vdsat and the Early voltages
    template <typename T>
    void compute_saturation(const BSIM4BiasState<T>& bias, BSIM4ThresholdState<T>& th, const Constants& k) const;
    Real unified_flicker_power(const BSIM4BiasState<Real>& bias, const BSIM4ThresholdState<Real>& th,
                              const BSIM4ChannelCurrent<Real>& current, const Constants& k,
                              Real noise_length) const;
    void induced_gate_noise(const BSIM4BiasState<Real>& bias, const BSIM4ThresholdState<Real>& th,
                            Real vdseff, const Constants& k, BSIM4NoiseOperatingPoint& noise) const;
    Real thermal_noise_conductance(const BSIM4BiasState<Real>& bias, const BSIM4ThresholdState<Real>& th,
                                   const Constants& k) const;
    template <typename T>
    BSIM4ChannelCurrent<T> compute_cdrain(const BSIM4BiasState<T>& bias, const BSIM4ThresholdState<T>& th,
                                          const Constants& k) const;
    template <typename T>
    T compute_mobility(const T& vgt_eff, const T& vth, const T& vbs_eff, const Constants& k) const;
    /// Internal series resistance parameters at operating temperature [Ω].
    std::pair<Real, Real> compute_rds0(Real temperature) const;

    /// Calculate Rds (bias-dependent drain-source resistance) [Ω]
    /// Reference: ngspice b4ld.c lines 1313-1336
    /// @param vgsteff Effective gate overdrive voltage [V]
    /// @param sqrtPhis Square root of surface potential [V^0.5]
    template <typename T>
    T compute_rds(const T& vgsteff, const T& sqrtPhis, const Constants& k) const;

    /// Depletion capacitance per unit area at the surface potential phis [F/m²]
    template <typename T>
    T depletion_capacitance(const T& phis) const;
    /// Factor n of the subthreshold swing
    template <typename T>
    T swing_factor(const BSIM4BiasState<T>& bias, const T& depletion, const T& theta0, const Constants& k) const;
    /// Vgsteff at VGS = VTH and VDS = VBS = 0, which scales the screening of
    /// MOBMOD 3 (VgsteffVth of the BSIM4 4.8.3 code, b4temp.c) [V]
    Real overdrive_at_threshold(const Constants& k) const;
    /// Effective gate overdrive (BSIM4 manual, eq. 3.7).
    template <typename T>
    void compute_gate_overdrive(const BSIM4BiasState<T>& bias, BSIM4ThresholdState<T>& th, const Constants& k) const;

    /// Compute quantum-corrected Coxeff and transconductance parameter beta.
    /// Reference: ngspice b4ld.c lines 1810-1827.
    /// @param vgsteff Effective gate overdrive [V]
    /// @param ueff    Effective mobility [m²/V·s]
    /// @return pair {Coxeff [F/m²], beta [A/V²]}
    template <typename T>
    std::pair<T, T> compute_coxeff_and_beta(const T& vgsteff, const T& ueff, const T& width) const;

    /// Substrate current body-effect voltage VASCBE.
    /// Reference: ngspice b4ld.c lines 1992-2011. Must be called after Vdseff is known.
    /// @param vds    Actual drain-source voltage [V]
    /// @param Vdseff Effective drain voltage [V]
    /// @param leff   Effective channel length [m]
    /// @return VASCBE [V]
    template <typename T>
    T compute_vascbe(const T& vds, const T& Vdseff, Real leff) const;

    BSIM4Params params_;  ///< Those of the card, with the derived ones, which are at TNOM
    const BSIM4Dimensions dimensions_;
    const BSIM4JunctionGeometry drain_geometry_, source_geometry_;
    Real polarity_;  ///< +1 for N-channel, -1 for P-channel
    const Real pocket_amplitude_;  ///< Size-dependent coefficient of tanh(DVTP4 Vds) [V]
    Real electrode_resistance_;  ///< Of the gate, in series with the channel's for its delay (RGATEMOD = 2) [ohm]
    std::optional<Constants> prepared_;
};

}  // namespace kirimaspice::devices
