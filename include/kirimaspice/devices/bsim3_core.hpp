// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The equations of BSIM3v3.3 (BSIM3v3.3 MOSFET Model User's Manual, UC
// Berkeley, 2005). Section numbers in this file and in bsim3_core.cpp are
// those of the manual.

#pragma once

#include "kirimaspice/core/dual.hpp"
#include "kirimaspice/devices/mosfet_bsim3_params.hpp"

#include <array>

namespace kirimaspice::devices {

/// Voltages against the source in the device's own polarity: positive VGS
/// turns an N device on, and so it does a P device.
struct BSIM3Voltages {
    Real vgs = 0.0, vds = 0.0, vbs = 0.0;
    bool operator==(const BSIM3Voltages&) const = default;
};

/// A current or charge with its derivatives in VGS, VDS and VBS
using BSIM3Value = core::Dual<3>;
/// The charges of the terminals, in the order of BSIM3Terminal [C]
using BSIM3Charges = std::array<BSIM3Value, 4>;

/// The terminals, in the order of the charges
enum BSIM3Terminal { kBsim3Gate, kBsim3Drain, kBsim3Source, kBsim3Bulk };

/// What the current and the charges both take from the voltages, for a channel
/// with VDS >= 0
template <typename T>
struct BSIM3Threshold {
    T vgs_eff;           ///< Gate voltage less the drop in the poly gate [V]
    T vbseff;            ///< Limited body bias [V]
    T sqrt_phis, phis;   ///< Surface potential at this body bias [V], and its root
    T n;                 ///< Factor of the subthreshold swing
    T vth;               ///< Threshold voltage [V]
    T abulk0;            ///< Bulk-charge factor at the threshold
};

/// The M devices at one bias, in the device's own polarity.
struct BSIM3OperatingPoint {
    BSIM3Value ids;               ///< Channel current from drain to source [A]
    BSIM3Value drain_substrate;   ///< Impact ionization current from drain to bulk [A]
    BSIM3Value source_substrate;  ///< and from source to bulk, for VDS < 0 [A]
    Real vth = 0.0;               ///< Threshold voltage [V]
    Real vdsat = 0.0;             ///< Drain saturation voltage [V]
    BSIM3Threshold<BSIM3Value> threshold;  ///< For the charges at the same voltages
};

/// Noise of the M devices: the power of the current from drain to source
struct BSIM3NoiseOperatingPoint {
    Real thermal_conductance = 0.0;  ///< Thermal noise divided by 4 kT [S]
    Real flicker_power = 0.0;        ///< Flicker noise at 1 Hz [A^2/Hz]
};

class BSIM3Core {
public:
    BSIM3Core(const BSIM3Params& card, bool p_channel, Real temperature = 300.15);

    void set_temperature(Real temperature);
    Real temperature() const { return temperature_; }

    BSIM3OperatingPoint evaluate(const BSIM3Voltages& v) const;

    /// Charges of gate, drain, source and bulk [C]: channel, overlaps and
    /// junctions. With the operating point of evaluate() at the same voltages
    /// they take its threshold voltage and do not compute it again.
    BSIM3Charges charges(const BSIM3Voltages& v, const BSIM3OperatingPoint* at_voltages = nullptr) const;
    /// Those of the channel and the overlaps alone
    BSIM3Charges gate_charges(const BSIM3Voltages& v, const BSIM3OperatingPoint* at_voltages = nullptr) const;

    BSIM3NoiseOperatingPoint noise(const BSIM3Voltages& v) const;

    /// Current from the bulk into the source or drain and its slope, at the
    /// forward voltage v (9.1), without GMIN
    std::pair<Real, Real> junction_current(bool source, Real v) const;
    /// The same current at a bias of the device, with its derivatives
    BSIM3Value junction(bool source, const BSIM3Voltages& v) const;
    /// Charge of the same junction and its capacitance (9.2)
    std::pair<Real, Real> junction_charge(bool source, Real v) const;

    /// The parameters of this device: with their defaults, binned, at TNOM
    const BSIM3Params& params() const { return p_; }

private:
    /// The channel at one bias with VDS >= 0. threshold() gives the first
    /// line and what the charges take, and channel() all.
    template <typename T>
    struct Channel : BSIM3Threshold<T> {
        T abulk_unlimited, abulk_slope, abulk_body_bias;
        T vgsteff, ueff, weff, abulk, rds;
        T esat_length, vdsat, vdseff, ids, substrate;
    };

    template <typename T>
    T bounded_body_bias(const T& vbs) const;
    template <typename T>
    Channel<T> threshold(const T& vgs, const T& vds, const T& vbs) const;
    template <typename T>
    Channel<T> channel(const T& vgs, const T& vds, const T& vbs) const;
    template <typename T>
    std::array<T, 4> channel_charges(const BSIM3Threshold<T>& c, const T& vds, const T& vbs) const;
    template <typename T>
    T overlap_charge(Real constant, Real lightly_doped, const T& v) const;
    Real flicker_noise(const Channel<Real>& c, Real vds) const;

    BSIM3Params p_;
    Real type_ = 1.0;  ///< +1 for N, -1 for P
    Real temperature_ = 300.15;

    // At TNOM (A.10)
    Real leff_ = 0.0, weff_ = 0.0, leff_cv_ = 0.0, weff_cv_ = 0.0;
    Real cox_ = 0.0;                    ///< [F/m^2]
    Real phi_ = 0.0, sqrt_phi_ = 0.0;   ///< Surface potential [V]
    Real vbi_ = 0.0;                    ///< Built-in potential of the source [V]
    Real k1ox_ = 0.0, k2ox_ = 0.0;
    Real vth0_ = 0.0;                   ///< In the device's own polarity [V]
    Real vbc_ = 0.0;                    ///< Largest reverse body bias of the threshold [V]
    Real xdep0_ = 0.0, cdep0_ = 0.0;
    Real length_scale_ = 0.0;           ///< sqrt(eps_si / Cox) [m^1/2]
    Real litl_ = 0.0;
    Real dibl_ = 0.0, theta_rout_ = 0.0;
    Real poly_onset_ = 0.0, poly_scale_ = 0.0;
    Real debye_ = 0.0, acde_ = 0.0;     ///< A third of the Debye length [m], and ACDE for the doping
    Real lateral_ = 0.0;                ///< Threshold shift by NLX [V]
    Real cv_abulk_ = 0.0;               ///< 1 + (CLC / Lactive)^CLE

    // At the operating temperature (B.1.11, 9.1, 9.2.3)
    Real vt_ = 0.0;
    Real vth_shift_ = 0.0, vth_shift_bulk_ = 0.0;
    Real u0_ = 0.0, ua_ = 0.0, ub_ = 0.0, uc_ = 0.0, vsat_ = 0.0, rds0_ = 0.0;
    Real flat_band_ = 0.0;              ///< Without bias, of CAPMOD 1 to 3 [V]
    std::array<Real, 2> junction_is_{}; ///< Saturation currents of drain and source [A]
    Real junction_nvt_ = 0.0;
};

}  // namespace kirimaspice::devices
