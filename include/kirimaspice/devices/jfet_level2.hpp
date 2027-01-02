// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/devices/jfet_level2.hpp
// The JFET of an NJF or PJF card with LEVEL=2: the model of A. E. Parker and
// D. J. Skellern, "A Realistic Large-Signal MESFET Model for SPICE", IEEE
// Transactions on Microwave Theory and Techniques 45 (1997), 1563-1571.

#pragma once

#include "kirimaspice/core/constants.hpp"
#include "kirimaspice/core/device_utils.hpp"
#include "kirimaspice/core/dual.hpp"
#include "kirimaspice/devices/device.hpp"

#include <array>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace kirimaspice::devices {

/// The values of such a card, for a device of area 1. The defaults are those
/// of ngspice-47.
struct JfetLevel2Card {
    // The channel
    Real beta = 1e-4;              ///< BETA [A/V^Q]
    Real vto = -2.0;               ///< VTO [V]
    Real lambda = 0.0;             ///< LAMBDA [1/V]
    Real vbi = 1.0;                ///< VBI or PB, the potential of the gate junctions [V]
    Real p = 2.0, q = 2.0;         ///< P and Q, the exponents of the linear region and of saturation
    Real xi = 1000.0, mxi = 0.0;   ///< XI and MXI, of the saturation of the velocity
    Real z = 1.0;                  ///< Z, the width of the knee
    Real vst = 0.0, mvst = 0.0;    ///< VST [V] and MVST [1/V], of the current below VTO
    // How VTO moves with the voltages of the gate, slowly and at once
    Real lfgam = 0.0, lfg1 = 0.0, lfg2 = 0.0;
    std::optional<Real> hfgam;     ///< LFGAM when the card does not give it
    Real hfg1 = 0.0, hfg2 = 0.0;
    Real hfeta = 0.0, hfe1 = 0.0, hfe2 = 0.0;
    Real taug = 0.0;               ///< TAUG, the time of the slow part [s]
    Real delta = 0.0, taud = 0.0;  ///< DELTA [1/W] and TAUD [s], how the power lowers the current
    // The gate junctions and the capacitances
    Real is = 1e-14, n = 1.0;      ///< IS [A] and N
    Real ibd = 0.0, vbd = 1.0;     ///< IBD [A] and VBD [V], of the breakdown
    Real cgs = 0.0, cgd = 0.0, cds = 0.0;  ///< [F]
    Real fc = 0.5, xc = 0.0, acgam = 0.0;
    // The noise, and the temperature of the values above [K]
    Real kf = 0.0, af = 1.0;
    Real tnom = 300.15;

    /// What the model cannot take, or null
    const char* error() const;
    /// Whether the current reads the averages of the gate's voltages
    bool has_slow_voltages() const;
    /// Whether it reads the average of the power
    bool has_slow_power() const { return taud > 0.0 && delta != 0.0; }
};

/// The equations, for the N channel (all signs change for the P channel) and
/// VDS >= 0 (else drain and source change places), with <v> the average of v
/// over TAUG, <v> + TAUG d<v>/dt = v:
///   VGST = VGS - VTO - gl <VGD> - gh (VGD - <VGD>) - eh (VGS - <VGS>)
///   gl = LFGAM - LFG1 <VGS> + LFG2 <VGD>, gh likewise with HFGAM, HFG1, HFG2
///   eh = HFETA - HFE1 <VGD> + HFE2 <VGS>
///   VGT = V ln(1 + exp(VGST/V)), V = VST (1 + MVST VDS); max(VGST, 0) without
///   VDP = VDS P/Q (VGT/W)^(P-Q), W = VBI - VTO
///   VSAT = X VGT/(X + VGT), X = XI W + MXI VGT, a = VDP sqrt(1 + Z)/VSAT
///   VDT = VSAT/2 (sqrt((a + 1)^2 + Z) - sqrt((a - 1)^2 + Z))
///   I = area BETA (1 + LAMBDA VDS) (VGT^Q - (VGT - VDT)^Q)
///   ID = I/(1 + h), h + TAUD dh/dt = DELTA/area I VDS
/// Each gate junction carries area (IS (exp(v/(N Vt)) - 1)
/// - IBD (exp(-v/VBD) - 1)) with GMIN in parallel. The gate's charge
/// (gate_charge) is split between them as SPICE does it, and CDS is a fixed
/// capacitance from drain to source.
///
/// The published description (psfet.pdf in the documents of ngspice) gives
/// the equations but LAMBDA, MXI and CDS, found with runs of ngspice-47. It
/// also gives the drain and the source charges of their own, which ngspice
/// does not have, and other defaults of Z and HFGAM. The code of ngspice's
/// model was not read: its files carry no licence.
///
/// The averages and h are unknowns of the circuit, the voltages of the nodes
/// <name>#vgs, <name>#vgd and <name>#power, so that every analysis has them.
class JfetLevel2 : public Device {
public:
    /// The unknowns that the card needs besides the three terminals
    struct SlowNodes {
        std::optional<std::pair<NodeId, NodeId>> voltages;  ///< <VGS> and <VGD>
        std::optional<NodeId> power;                        ///< h
    };

    /// @param slow the nodes that has_slow_voltages() and has_slow_power() of
    /// the card ask for, @param area the area factor times M
    JfetLevel2(DeviceId id, const std::string& name, bool p_channel, NodeId drain, NodeId gate, NodeId source,
               const SlowNodes& slow, const JfetLevel2Card& card, Real area);

    const std::vector<NodeId>& nodes() const override { return nodes_; }
    /// The averages and h have conductances to ground of their own
    std::vector<CurrentPath> current_paths(Flow) const override {
        std::vector<CurrentPath> paths{{nodes_[0], nodes_[1]}, {nodes_[1], nodes_[2]}};
        for (std::size_t k = kTerminals; k < nodes_.size(); ++k) paths.push_back({nodes_[k], NODE_GND});
        return paths;
    }
    bool is_linear() const override { return false; }
    bool is_dynamic() const override { return has_gate_charge() || card_.cds > 0.0 || nodes_.size() > kTerminals; }
    // Each current has conductances in the rows where it enters
    bool rhs_rows_covered_by_matrix() const override { return true; }

    void stamp_dc_linear(MNASystem&, const DenseVector&) const override {}
    void stamp_dc_nonlinear(MNASystem& mna, const DenseVector& x) const override;
    void stamp_transient(MNASystem& mna, const DenseVector& x, Real timestep, IntegrationMethod method,
                         const BDFCoefficients* bdf_coef = nullptr,
                         const TR_BDF2_Coefficients* tr_bdf2_coef = nullptr) const override;
    void stamp_ac(ComplexMNASystem& sys, Real omega, const DenseVector& bias) const override;

    /// The channel's thermal noise 8/3 k T gm, with the gm of slow signals,
    /// and KF |ID|^AF / f, as in ngspice-47
    std::vector<NoiseSource> get_noise_sources(const DenseVector& bias, Real frequency) const override;
    OperatingValues operating_values(const DenseVector& x) const override;

    bool limited_in_last_stamp() const override { return limited_; }
    void set_voltage_limiting(bool enable) override { limiting_ = enable; }
    void set_junction_gmin(Real gmin) override { gmin_ = gmin; }
    /// IS exp((T/TNOM - 1) 1.11/Vt), and VBI, CGS and CGD by SPICE's law of a
    /// junction; the other values do not move
    void set_temperature(Real kelvin) override;

    Checkpoint checkpoint() override { return checkpoint_fields(state_, saved_, last_junction_, limited_); }
    void save_state() override { saved_ = state_; }
    void restore_state() override { state_ = saved_; }
    void reset_state() override;
    void accept_solution(const DenseVector& node_voltages) override;
    void append_charges(const DenseVector& node_voltages, std::vector<Real>& charges) const override;

private:
    static constexpr std::size_t kTerminals = 3;

    // What the channel reads, in the frame of the N channel, in this order:
    // VGS, VGD, <VGS>, <VGD> and h
    static constexpr std::size_t kInputs = 5;
    using Inputs = std::array<Real, kInputs>;
    using Variable = core::Dual<kInputs>;
    struct Channel {
        Variable current;  // ID, from drain to source
        Variable power;    // DELTA/area I VDS, to which h goes
    };
    Channel channel(const Inputs& at) const;
    // The current I of a device of area 1 for VDS >= 0
    Variable forward_current(const Variable& vgs, const Variable& vgd, const Variable& slow_gs,
                             const Variable& slow_gd) const;

    // The channel's current with the averages at their values: its
    // derivatives are those of signals slower than TAUG and TAUD
    struct SlowChannel {
        Real id, gm, gds;
    };
    SlowChannel slow_channel(Real vgs, Real vgd) const;

    // A gate junction without its GMIN
    struct Junction {
        Real current, conductance;
    };
    Junction junction(Real v) const;
    Real limited_junction_voltage(Real v, std::optional<Real>& last) const;

    bool has_gate_charge() const { return card_.cgs > 0.0 || card_.cgd > 0.0; }
    device_utils::GateCharge gate_charge(Real vgs, Real vgd) const;
    std::array<core::Depletion, 2> gate_branches(const device_utils::GateVoltages& v) const;

    // The inputs at a solution; `voltage` gives the voltage of a node
    template <class Voltage>
    Inputs inputs(const Voltage& voltage) const;
    Inputs inputs_at(const DenseVector& x) const;
    Inputs accepted_inputs(const DenseVector& node_voltages) const;

    // The currents linearized at x: the conductances into the matrix, and the
    // rest of each current into `rhs`, for Newton's iteration, where the
    // voltages of the junctions are limited
    template <class Matrix>
    void stamp_currents(Matrix& matrix, const DenseVector& x, DenseVector* rhs) const;

    int row(std::size_t k) const { return nodes_[k] == NODE_GND ? -1 : static_cast<int>(nodes_[k] - 1); }

    Real sign_;                             // 1 for the N channel, -1 for the P channel
    std::vector<NodeId> nodes_;             // drain, gate, source, then those of SlowNodes
    std::optional<std::size_t> slow_gs_, slow_gd_, slow_power_;  // the places of these there
    JfetLevel2Card card_;
    Real area_;
    Real gmin_ = core::GMIN_DEFAULT;
    Real temperature_ = core::kSpiceReferenceTemperature;
    Real is_ = 0.0, nvt_ = 0.0, vbi_ = 0.0, cgs_ = 0.0, cgd_ = 0.0;  // at the temperature, for area 1

    struct State {
        device_utils::GateVoltages last;  // of the accepted point
        device_utils::CapacitorHistory gate_source, gate_drain, drain_source, slow_gs, slow_gd, slow_power;
    };
    State state_, saved_;
    mutable std::array<std::optional<Real>, 2> last_junction_;  // VGS and VGD of the last evaluation
    bool limiting_ = true;
    mutable bool limited_ = false;
};

}  // namespace kirimaspice::devices
