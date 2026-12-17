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

#include "kirimaspice/core/types.hpp"
#include "kirimaspice/devices/mosfet_bsim4_params.hpp"
#include <array>
#include <limits>
#include <mutex>
#include <optional>
#include <utility>

namespace kirimaspice::devices {

struct BSIM4OperatingPoint {
    Real ids = 0.0;    ///< Drain current (A), positive from drain to source
    Real gm = 0.0;     ///< dIds/dVgs (S)
    Real gds = 0.0;    ///< dIds/dVds (S)
    Real gmb = 0.0;    ///< dIds/dVbs (S)
    Real vth = 0.0;    ///< Effective threshold voltage (V)
    Real vdsat = 0.0;  ///< Velocity-saturation drain voltage (V)

    // Conductance-First architecture (Option 3)
    Real ids_conductance = 0.0;  ///< Ids before Vdseff multiplication [A/V] (ngspice line 2118)
    Real vdseff = 0.0;           ///< Effective Vds used in final multiplication [V]
    Real input_conductance = 0.0; ///< Intrinsic gate-to-channel charging conductance [S]
    std::array<Real, 3> d_input_conductance{}; ///< Derivatives in physical Vgs, Vds, Vbs [S/V]
};

struct BSIM4NoiseOperatingPoint {
    Real ids = 0.0;                  ///< Total physical drain-to-source channel current [A]
    Real thermal_conductance = 0.0;  ///< Channel noise power divided by 4kT [S]
    Real unified_flicker_power = 0.0; ///< Unified channel noise at 1 Hz [A²/Hz]
    Real induced_noise_conductance = 0.0; ///< Total mode-2 drain noise divided by 4kT [S]
    Real gate_noise_time = 0.0;          ///< Gate-induced noise time constant [s]
    Real gate_noise_correlation = 0.0;   ///< Magnitude of the quadrature correlation
    Real source_noise_resistance = 0.0; ///< Series voltage noise power divided by 4kT [ohm]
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

struct BSIM4BiasState {
    Real vgs = 0.0;
    Real vgd = 0.0;
    Real vds = 0.0;
    Real vbs = 0.0;
    Real vdb = 0.0;
    Real vgs_eff = 0.0;
    Real dVgs_eff_dVg = 1.0;
    Real vbs_eff = 0.0;
    Real dVbs_eff_dVb = 1.0;
    Real phis = 0.0;
    Real sqrt_phis = 0.0;
    Real dPhis_dVb = 0.0;
    Real dsqrtPhis_dVb = 0.0;
    bool reverse_mode = false;  ///< True if Vds < 0 (drain-source swap applied)
};

struct BSIM4ThresholdState {
    Real vth = 0.0;
    Real dVth_dVb = 0.0;
    Real dVth_dVd = 0.0;
    Real abulk = 1.0;
    Real dAbulk_dVb = 0.0;  ///< Body derivative of Abulk for gmb calculation
    // Store Abulk0 and dAbulk_dVg for deferred Abulk calculation
    Real abulk0 = 1.0;       ///< Base Abulk (at Vgsteff=0)
    Real dAbulk_dVg = 0.0;   ///< AGS sensitivity: dAbulk/dVgsteff
    Real keta_factor = 1.0;  ///< 1 / (1 + KETA Vbseff), the body-bias factor of Abulk
    Real n = 1.0;
    Real dn_dVd = 0.0;  ///< VDS derivative of n factor (CDSCD*Vds dependence)
    Real dn_dVb = 0.0;  ///< VBS derivative of n factor (CDSCB dependence)
    Real ueff = 0.0;
    Real vsat = 0.0;
    Real depletion_capacitance = 0.0; ///< Depletion capacitance per unit area [F/m²]
    Real esat_length = 0.0;  ///< Saturation field times effective channel length [V]
    Real vdsat = 0.0;
    Real temperature = 300.15;  ///< Operating temperature [K]
    Real vadibl = 1e6;  ///< DIBL voltage [V]
    Real vadits = std::numeric_limits<Real>::infinity();  ///< DITS Early voltage [V]
    Real pocket_factor = 1.0;  ///< Pocket implant correction shared by CLM and DITS
    Real vasat = 0.0;   ///< Saturation voltage [V]
    Real cclm = 1e6;    ///< CLM coefficient [dimensionless]
    Real vascbe = 1e6;  ///< SCBE voltage [V]
    Real pvag_term = 1.0;  ///< PVAG model term [dimensionless]
    Real vgsteff = 0.0;  ///< Effective gate overdrive shared by the channel equations [V].
    Real dVgsteff_dVg = 0.0, dVgsteff_dVd = 0.0, dVgsteff_dVb = 0.0;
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

/// Lightweight evaluator for BSIM4 DC operating points.
/// This is an intermediate step toward the full BSIM4.8.3 implementation.
///
/// theta0vb0 is now passed as an argument (instance-specific)
class BSIM4Core {
public:
    BSIM4Core(const BSIM4Params& params, bool p_channel);
    const BSIM4Dimensions& dimensions() const { return dimensions_; }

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
    BSIM4Terminals intrinsic_charges(const BSIM4Terminals& voltages, Real temperature,
                                     Real theta0vb0, BSIM4ChargeJacobian* jacobian = nullptr) const;

    /// Two-terminal overlap and junction capacitances, plus Meyer branches for legacy modes.
    /// Uses the same polarity handling as evaluate(): vgs/vds are internally
    /// transformed to positive values for P-channel. vth is the threshold as
    /// evaluate() returns it, with the device's sign; the junction voltages
    /// are positive in each junction's forward direction.
    BSIM4Capacitances compute_capacitances(Real vg, Real vd, Real vs, Real vb,
                                           Real vth, Real temperature) const;

private:
    BSIM4OperatingPoint evaluate_bias(Real vg, Real vd, Real vs, Real vb, Real temperature,
                                      Real theta0vb0, BSIM4NoiseOperatingPoint* noise) const;

    // Diagnostic limits belong to this device instance.
    mutable std::uint64_t eval_call_count_ = 0;
    mutable int vbs_debug_count_ = 0;
    mutable int debug_delt_count_ = 0;
    mutable int vth_debug_count_ = 0;
    mutable int vth_final_count_ = 0;
    mutable int dvth_debug_count_ = 0;
    mutable int vth_call_count_ = 0;
    mutable int abulk_call_count_ = 0;
    mutable int n_debug_count_ = 0;
    mutable int vdsat_log_count_ = 0;
    mutable bool debug_vdsat_printed_ = false;
    mutable int pvag_count_ = 0;
    mutable int theta_count_ = 0;
    mutable int vadibl_calc_count_ = 0;
    mutable int t9_debug_count_ = 0;
    mutable int dt9_debug_count_ = 0;
    mutable int vgsteff_debug_count_ = 0;

    BSIM4Terminals piecewise_charges(const BSIM4Terminals& v, Real temperature, Real theta0vb0,
                                    Real oxide_cap, Real abulk_factor, BSIM4ChargeJacobian* jacobian) const;

    BSIM4BiasState compute_bias(Real vg, Real vd, Real vs, Real vb, Real temperature) const;
    BSIM4ThresholdState compute_threshold(const BSIM4BiasState& bias,
                                           Real temperature, Real theta0vb0,
                                           Real sqrtPhi_nom, Real vbi_nom, Real phi_nom) const;
    Real unified_flicker_power(const BSIM4BiasState& bias, const BSIM4ThresholdState& th,
                              const BSIM4OperatingPoint& current, Real noise_length) const;
    void induced_gate_noise(const BSIM4BiasState& bias, const BSIM4ThresholdState& th,
                            Real vdseff, BSIM4NoiseOperatingPoint& noise) const;
    Real thermal_noise_conductance(const BSIM4BiasState& bias, const BSIM4ThresholdState& th) const;
    BSIM4OperatingPoint compute_cdrain(const BSIM4BiasState& bias, const BSIM4ThresholdState& th) const;
    Real compute_ids(Real vgs, Real vds, Real vbs, Real temperature,
                     Real& vth_out, Real& vdsat_out) const;
    Real compute_mobility(Real vgt_eff, Real vth, Real vbs_eff, Real temperature) const;
    /// Internal series resistance parameters at operating temperature [Ω].
    std::pair<Real, Real> compute_rds0(Real temperature) const;

    /// Calculate Rds (bias-dependent drain-source resistance) [Ω]
    /// Reference: ngspice b4ld.c lines 1313-1336
    /// @param vgsteff Effective gate overdrive voltage [V]
    /// @param sqrtPhis Square root of surface potential [V^0.5]
    /// @param temperature Operating temperature [K]
    Real compute_rds(Real vgsteff, Real sqrtPhis, Real temperature) const;

    /// Calculate Lambda (channel-length modulation parameter)
    /// Reference: ngspice b4ld.c lines 1593-1609
    /// @param vgsteff Effective gate overdrive voltage [V]
    /// @return Lambda coefficient (dimensionless)
    Real compute_lambda(Real vgsteff) const;

    /// Calculate vdsat using complex formula (Branch 2)
    /// Reference: ngspice b4ld.c lines 1636-1679
    /// @param Vgst2Vtm Vgsteff + 2.0*Vtm [V]
    /// @param Abulk Bulk charge effect coefficient
    /// @param EsatL Esat × Leff [V]
    /// @param Rds Drain-source resistance [Ω]
    /// @param Lambda Channel-length modulation parameter
    /// @param Weff Effective channel width [m]
    /// @param vgsteff Effective gate overdrive voltage [V]
    /// @param vsat Saturation velocity [m/s] (vsattemp in ngspice)
    /// @return Vdsat (velocity saturation drain voltage) [V]
    Real compute_vdsat_complex(Real Vgst2Vtm, Real Abulk, Real EsatL,
                                Real Rds, Real Lambda, Real Weff, Real vgsteff, Real vsat) const;

    /// Effective gate overdrive and its bias derivatives (BSIM4 manual, eq. 3.7).
    void compute_gate_overdrive(const BSIM4BiasState& bias, BSIM4ThresholdState& th) const;

    /// Calculate GIDL current (Gate-Induced Drain Leakage) [A]
    /// Reference: BSIM4.8.3 User's Manual Section 6.7, ngspice b4ld.c lines 2100-2130
    /// @param vgs Gate-source voltage [V]
    /// @param vds Drain-source voltage [V]
    /// @param vbs Bulk-source voltage [V]
    /// @return GIDL current [A] (always non-negative)
    Real compute_gidl(Real vgs, Real vds, Real vbs) const;

    /// Calculate GISL current (Gate-Induced Source Leakage) [A]
    /// Reference: BSIM4.8.3 User's Manual Section 6.7, ngspice b4ld.c lines 2140-2170
    /// @param vgs Gate-source voltage [V]
    /// @param vds Drain-source voltage [V]
    /// @param vbs Bulk-source voltage [V]
    /// @return GISL current [A] (always non-negative)
    Real compute_gisl(Real vgs, Real vds, Real vbs) const;

    /// Compute quantum-corrected Coxeff and transconductance parameter beta.
    /// Reference: ngspice b4ld.c lines 1810-1827.
    /// @param vgsteff Effective gate overdrive [V]
    /// @param ueff    Effective mobility [m²/V·s]
    /// @return pair {Coxeff [F/m²], beta [A/V²]}
    std::pair<Real, Real> compute_coxeff_and_beta(Real vgsteff, Real ueff) const;

    /// Smoothed effective drain voltage Vdseff and its Vds-derivative.
    /// Reference: ngspice b4ld.c lines 1682-1721.
    /// @param vdsat Saturation drain voltage [V]
    /// @param vds   Actual drain-source voltage [V]
    /// @param delta Smoothing parameter
    /// @return pair {Vdseff [V], dVdseff/dVds}
    std::pair<Real, Real> compute_vdseff(Real vdsat, Real vds, Real delta) const;

    /// Substrate current body-effect voltage VASCBE.
    /// Reference: ngspice b4ld.c lines 1992-2011. Must be called after Vdseff is known.
    /// @param vds    Actual drain-source voltage [V]
    /// @param Vdseff Effective drain voltage [V]
    /// @param leff   Effective channel length [m]
    /// @return VASCBE [V]
    Real compute_vascbe(Real vds, Real Vdseff, Real leff) const;

    mutable BSIM4Params params_;  // mutable to allow temperature updates in evaluate()
    const BSIM4Dimensions dimensions_;
    const BSIM4JunctionGeometry drain_geometry_, source_geometry_;
    Real polarity_;  ///< +1 for N-channel, -1 for P-channel
    const Real pocket_amplitude_;  ///< Size-dependent coefficient of tanh(DVTP4 Vds) [V]

    /// Mutex to protect evaluate() from concurrent access
    /// The evaluate() method modifies mutable params_ during temperature-dependent
    /// calculations, which would cause data races if called from multiple threads.
    /// This mutex serializes access within a single device instance.
    /// Note: Each BSIM4 device has its own BSIM4Core, so inter-device parallelism
    /// is unaffected. This only prevents concurrent calls on the SAME device.
    mutable std::mutex evaluate_mutex_;
};

}  // namespace kirimaspice::devices
