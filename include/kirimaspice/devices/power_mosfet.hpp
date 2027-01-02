// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The vertical power MOSFET of the cards of type VDMOS, which ngspice and
// LTspice read. It is a circuit of elements: the channel with the gate
// charges (PowerMosfet), the body diode (Diode), and the resistances, of
// which that of the drain may saturate (DriftResistance).

#pragma once

#include "kirimaspice/core/device_utils.hpp"
#include "kirimaspice/core/dual.hpp"
#include "kirimaspice/devices/device.hpp"
#include "kirimaspice/devices/diode.hpp"

#include <array>
#include <limits>
#include <optional>
#include <string>
#include <vector>

namespace kirimaspice::devices {

/// The card, at TNOM, for one transistor. The names, the defaults and the
/// equations are those of ngspice (section 7.7 of its manual and, for the
/// equations, which the manual does not give, src/spicelib/devices/vdmos of
/// ngspice-47, Modified BSD, read 2026-12-25).
struct PowerMosfetParams {
    static constexpr Real kNotGiven = std::numeric_limits<Real>::quiet_NaN();

    bool p_channel = false;
    // Channel
    Real vto = kNotGiven;      ///< Threshold voltage, negative for a P channel [V]; NaN: 3 or -3
    Real kp = kNotGiven;       ///< Transconductance [A/V^2]; NaN: 20, or 10 for a P channel
    Real lambda = 0.0;         ///< Channel length modulation [1/V]
    Real theta = 0.0;          ///< Fall of the mobility with the gate voltage [1/V]
    Real mtriode = 1.0;        ///< Factor of the conductance in the triode region
    Real ksubthres = 0.1;      ///< Slope of the weak inversion [V]; 0: none
    Real subshift = 0.0;       ///< Its shift along the gate voltage [V]
    // Resistances [ohm]; 0: none
    Real rd = 0.0, rs = 0.0, rg = 0.0, rb = 0.0;
    Real rds = 0.0;            ///< Between the terminals drain and source
    Real rq = kNotGiven;       ///< Quasi-saturation of RD: the resistance [ohm]
    Real vq = kNotGiven;       ///< and the voltage [V]; only together
    // Gate charges
    Real cgs = 1.4e-9;         ///< [F]
    Real cgdmax = 2e-9;        ///< CGD of a positive VGD [F]
    Real cgdmin = 2e-11;       ///< and of a negative one [F]
    Real a = 1.0;              ///< Steepness of the change between them [1/V]
    // Body diode
    Real is = 1e-14, n = 1.0, cjo = 5e-10, vj = 0.8, m = 0.5, fc = 0.5, tt = 0.0, vp = 0.0, eg = 1.11, xti = 3.0;
    Real bv = 0.0;             ///< Breakdown voltage [V]; 0: none
    Real ibv = 1e-10, nbv = 1.0;
    // Noise
    Real kf = 0.0, af = 1.0;
    // Temperature
    Real tnom = 300.15;                     ///< [K]
    Real tcvth = 0.0;                       ///< Of VTO [V/K]
    Real mu = -1.5;                         ///< Exponent of KP
    Real texp0 = kNotGiven, texp1 = 0.3;    ///< Exponents of RD, which replaces TRD1 and TRD2, and of RQ
    Real trd1 = 0.0, trd2 = 0.0, trg1 = 0.0, trg2 = 0.0, trs1 = 0.0, trs2 = 0.0, trb1 = 0.0, trb2 = 0.0;
    Real tksubthres1 = 0.0, tksubthres2 = 0.0;
    Real copies = 1.0;                      ///< M of the element

    /// What the model cannot take, or null
    const char* error() const;
    /// The parameter of a name in small letters, or null
    static Real PowerMosfetParams::*named(const std::string& name);
    /// The channel of the whole element at a temperature; VTO as for an N channel
    PowerMosfetParams at(Real temp) const;
    /// The card of the body diode, without RB
    DiodeParams body_diode() const;
    /// Whether the resistance of the drain follows a law that a resistor does not have
    bool has_drift_law() const { return rd > 0.0 && (quasi_saturates() || texp0 == texp0); }
    bool quasi_saturates() const { return rq > 0.0 && vq == vq; }
};

/// The channel of a power MOSFET and its gate charges, between the inner
/// drain, gate and source. With VGST = VGS - VTO, for VDS >= 0:
///   V = KSUBTHRES ln(1 + exp((VGST - SUBSHIFT) / KSUBTHRES))
///   B = KP (1 + LAMBDA VDS) / (1 + THETA max(VGST, 0))
///   ID = B / 2 V^2                    where V <= MTRIODE VDS
///   ID = B U (V - U / 2),  U = MTRIODE VDS  elsewhere
/// and for VDS < 0 the same with the drain and the source exchanged.
/// CGS is constant, and CGD, with S = (CGDMAX - CGDMIN) / (1 + pi / 2), is
///   CGDMAX - S + S tanh(A VGD) for VGD > 0, CGDMAX - S + S atan(A VGD) below
class PowerMosfet : public Device {
public:
    /// The drain current with its derivatives in VGS and VDS
    using Value = core::Dual<2>;

    PowerMosfet(DeviceId id, const std::string& name, NodeId drain, NodeId gate, NodeId source,
                const PowerMosfetParams& card);

    const std::vector<NodeId>& nodes() const override { return nodes_; }
    std::vector<CurrentPath> current_paths(Flow flow) const override {
        return insulated_gate_paths(nodes_[0], nodes_[1], nodes_[2], std::nullopt, flow == Flow::CHANGING && is_dynamic());
    }

    /// The drain current at the voltages of an N channel
    Value drain_current(Real vgs, Real vds) const;
    /// CGD and its charge at VGD of an N channel
    core::Depletion gate_drain_charge(Real vgd) const;

    void stamp_dc_linear(MNASystem&, const DenseVector&) const override {}
    void stamp_dc_nonlinear(MNASystem& mna, const DenseVector& node_voltages) const override;
    void stamp_transient(MNASystem& mna, const DenseVector& node_voltages, Real timestep, IntegrationMethod method,
                         const BDFCoefficients* bdf_coef = nullptr,
                         const TR_BDF2_Coefficients* tr_bdf2_coef = nullptr) const override;
    void stamp_ac(ComplexMNASystem& sys, Real omega, const DenseVector& dc_solution) const override;
    std::vector<NoiseSource> get_noise_sources(const DenseVector& dc_solution, Real frequency) const override;
    OperatingValues operating_values(const DenseVector& x) const override;

    bool is_linear() const override { return false; }
    bool is_dynamic() const override { return p_.cgs > 0.0 || p_.cgdmax > 0.0 || p_.cgdmin > 0.0; }

    void set_temperature(Real temp_kelvin) override;
    void set_voltage_limiting(bool enable) override { enable_voltage_limiting_ = enable; }
    bool limited_in_last_stamp() const override { return limited_; }

    Checkpoint checkpoint() override {
        return checkpoint_fields(history_, saved_history_, last_, limited_, enable_voltage_limiting_);
    }
    void save_state() override { saved_history_ = history_; }
    void restore_state() override;
    void reset_state() override;
    void accept_solution(const DenseVector& node_voltages) override;
    Real get_charge() const override { return history_[0].last_voltage() + history_[1].last_voltage(); }
    void append_charges(const DenseVector& node_voltages, std::vector<Real>& charges) const override;

    /// The parameters of the channel, the gate and the noise, as on the card
    std::optional<Real> get_parameter(const std::string& param_name) const override;
    bool set_parameter(const std::string& param_name, Real value) override;
    std::vector<std::string> get_perturbable_parameters() const override {
        return {"VTO", "KP", "LAMBDA", "THETA", "MTRIODE", "KSUBTHRES"};
    }

private:
    /// VGS and VDS of an N channel
    template <class NodeVoltage>
    core::FetVoltages channel_voltages(NodeVoltage voltage) const {
        const Real s = voltage(nodes_[2]);
        return {polarity_ * (voltage(nodes_[1]) - s), polarity_ * (voltage(nodes_[0]) - s)};
    }
    /// The charges of CGS and CGD of an N channel
    std::array<core::Depletion, 2> gate_charges(const core::FetVoltages& v) const;

    std::vector<NodeId> nodes_;  // drain, gate, source
    Real polarity_;
    PowerMosfetParams card_, p_;  // at TNOM, and at the present temperature with the M copies
    Real temp_;
    std::array<device_utils::CapacitorHistory, 2> history_, saved_history_;  // of the charges of CGS and CGD

    bool enable_voltage_limiting_ = true;
    mutable core::FetVoltages last_;  // the voltages of the last evaluation
    mutable bool limited_ = false;
};

/// The resistance of the drain of a power MOSFET, with quasi-saturation:
///   R = RD(T) + RQ(T) U / (U + |VQ|),  U = max(VDS, 0) between the terminals
/// (V. D'Alessandro, F. Frisina and N. Rinaldi, "A new SPICE model of VDMOS
/// transistors including thermal and quasi-saturation effects", EPE 2001, in
/// the form of ngspice-47.)
class DriftResistance : public Device {
public:
    DriftResistance(DeviceId id, const std::string& name, NodeId drain, NodeId inner_drain, NodeId source,
                    const PowerMosfetParams& card);

    const std::vector<NodeId>& nodes() const override { return nodes_; }
    std::vector<CurrentPath> current_paths(Flow) const override { return {{nodes_[0], nodes_[1]}}; }

    /// The resistance of the whole element at VDS of an N channel, with its derivative in it
    core::Dual<1> resistance(Real vds) const;

    void stamp_dc_linear(MNASystem&, const DenseVector&) const override {}
    void stamp_dc_nonlinear(MNASystem& mna, const DenseVector& node_voltages) const override;
    void stamp_transient(MNASystem& mna, const DenseVector& node_voltages, Real, IntegrationMethod,
                         const BDFCoefficients* = nullptr, const TR_BDF2_Coefficients* = nullptr) const override {
        stamp_dc_nonlinear(mna, node_voltages);
    }
    void stamp_ac(ComplexMNASystem& sys, Real omega, const DenseVector& dc_solution) const override;
    std::vector<NoiseSource> get_noise_sources(const DenseVector& dc_solution, Real frequency) const override;
    bool is_linear() const override { return false; }
    bool is_dynamic() const override { return false; }
    void set_temperature(Real temp_kelvin) override;

    /// RD, RQ and VQ of the card
    std::optional<Real> get_parameter(const std::string& param_name) const override;
    bool set_parameter(const std::string& param_name, Real value) override;
    std::vector<std::string> get_perturbable_parameters() const override { return {"RD", "RQ", "VQ"}; }

private:
    std::vector<NodeId> nodes_;  // drain, inner drain, source
    Real polarity_;
    PowerMosfetParams card_;
    Real temp_, rd_ = 0.0, rq_ = 0.0;  // of the whole element at the present temperature
};

}  // namespace kirimaspice::devices
