// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The BSIM3v3.3 MOSFET as a device of the circuit. Its equations are in
// BSIM3Core.
#pragma once

#include "kirimaspice/core/constants.hpp"
#include "kirimaspice/core/device_utils.hpp"
#include "kirimaspice/core/last_result.hpp"
#include "kirimaspice/core/tangent_reach.hpp"
#include "kirimaspice/devices/bsim3_core.hpp"
#include "kirimaspice/devices/device.hpp"
#include "kirimaspice/devices/mosfet_bsim3_params.hpp"
#include "kirimaspice/devices/polarity.hpp"

#include <array>
#include <optional>
#include <string>
#include <vector>

namespace kirimaspice::devices {

/// A MOSFET of LEVEL 8 or 49 with the terminals drain, gate, source and bulk.
/// RSH NRD and RSH NRS are resistors of their own (CircuitGraph adds them).
template <Polarity P>
class MOSFET_BSIM3 : public Device {
public:
    using Traits = PolarityTraits<P>;

    static constexpr DeviceType device_type =
        (P == Polarity::N) ? DeviceType::MOSFET_BSIM3_N : DeviceType::MOSFET_BSIM3_P;

    enum class Region {
        CUTOFF,     ///< VGS up to the threshold voltage
        LINEAR,     ///< VDS below the saturation voltage
        SATURATION
    };

    /// VTH0 of params has the sign of the card: negative for a P device that
    /// is off at VGS = 0. Throws std::invalid_argument when a parameter has no
    /// usable value (BSIM3Params::error).
    MOSFET_BSIM3(DeviceId id, const std::string& name, NodeId drain, NodeId gate, NodeId source, NodeId bulk,
                 const BSIM3Params& params);

    const std::vector<NodeId>& nodes() const override { return nodes_; }
    std::vector<CurrentPath> current_paths(Flow flow) const override {
        return insulated_gate_paths(nodes_[0], nodes_[1], nodes_[2], nodes_[3], flow == Flow::CHANGING);
    }
    std::span<const NodeId> rhs_only_nodes() const override { return nodes_; }
    bool is_linear() const override { return false; }
    bool is_dynamic() const override { return true; }

    void stamp_dc_linear(MNASystem& mna, const DenseVector& node_voltages) const override;
    void stamp_dc_nonlinear(MNASystem& mna, const DenseVector& node_voltages) const override;
    void stamp_gmin(MNASystem& mna, const DenseVector& node_voltages) const override;
    void set_junction_gmin(Real gmin) override { junction_gmin_ = gmin; }
    void set_transient_tolerance(Real reltol) override { tangent_reach_.set_tolerance(reltol); }
    void stamp_transient(MNASystem& mna, const DenseVector& node_voltages, Real timestep, IntegrationMethod method,
                         const BDFCoefficients* bdf_coef = nullptr,
                         const TR_BDF2_Coefficients* tr_bdf2_coef = nullptr) const override;
    void stamp_ac(ComplexMNASystem& mna, Real omega, const DenseVector& dc_solution) const override;

    /// Stamp G + sC about the operating point (device_utils::stamp_terminal_admittance)
    template <class StampCharge>
    void stamp_small_signal(SparseMatrix& g, const DenseVector& bias, StampCharge stamp_charge) const {
        // Y at 1 rad/s is G + jC
        device_utils::stamp_terminal_admittance(g, terminals(), terminal_admittance(1.0, bias), source(), stamp_charge);
    }

    OperatingValues operating_values(const DenseVector& x) const override;
    std::vector<NoiseSource> get_noise_sources(const DenseVector& dc_solution, Real frequency) const override;

    Checkpoint checkpoint() override {
        return checkpoint_fields(history_, saved_history_, cap_dt_, cap_method_, cap_bdf_, cap_tr_bdf2_,
                                 last_evaluation_, saved_last_evaluation_, evaluated_at_, saved_evaluated_at_,
                                 limited_in_last_stamp_);
    }
    void save_state() override {
        saved_history_ = history_;
        saved_last_evaluation_ = last_evaluation_;
        saved_evaluated_at_ = evaluated_at_;
    }
    void restore_state() override {
        history_ = saved_history_;
        last_evaluation_ = saved_last_evaluation_;
        evaluated_at_ = saved_evaluated_at_;
        cap_dt_ = 0.0;
    }
    void accept_solution(const DenseVector& node_voltages) override;
    void accept_solution(const DenseVector& node_voltages, Real /*time*/) { accept_solution(node_voltages); }
    void reset_state() override;
    void append_charges(const DenseVector& node_voltages, std::vector<Real>& charges) const override;

    /// Limiting of VGS and VDS between Newton iterations (core::limit_fet_steps)
    void set_voltage_limiting(bool enable) override { enable_voltage_limiting_ = enable; }
    bool limited_in_last_stamp() const override { return limited_in_last_stamp_; }

    /// The parameters of the element line and of the card, by name. A value
    /// the model cannot take changes nothing.
    std::optional<Real> get_parameter(const std::string& name) const override;
    bool set_parameter(const std::string& name, Real value) override;
    std::vector<std::string> get_perturbable_parameters() const override {
        return {"W", "L", "VTH0", "U0", "TOX", "VSAT"};
    }

    /// The operating temperature [K]
    void set_temperature(Real temperature) override;
    Real get_temperature() const { return core_.temperature(); }

    /// The parameters as the card and the element line give them
    const BSIM3Params& params() const { return card_; }
    NodeId drain() const { return nodes_[0]; }
    NodeId gate() const { return nodes_[1]; }
    NodeId source() const { return nodes_[2]; }
    NodeId bulk() const { return nodes_[3]; }

    // The device at one bias, with voltages and current in its own polarity
    // (VSG, VSD and VSB of a P device)
    Region get_region(Real vgs, Real vds, Real vbs) const;
    Real get_drain_current(Real vgs, Real vds, Real vbs) const { return core_.evaluate({vgs, vds, vbs}).ids.value; }
    Real get_transconductance(Real vgs, Real vds, Real vbs) const { return slope(0, vgs, vds, vbs); }
    Real get_output_conductance(Real vgs, Real vds, Real vbs) const { return slope(1, vgs, vds, vbs); }
    Real get_bulk_transconductance(Real vgs, Real vds, Real vbs) const { return slope(2, vgs, vds, vbs); }
    /// Capacitances of the gate to the other terminals, -dQg/dV [F]
    void get_gate_capacitances(Real vgs, Real vds, Real vbs, Real& cgs, Real& cgd, Real& cgb) const;
    /// Junction capacitances at forward voltages [F]
    void get_junction_capacitances(Real vbd, Real vbs, Real& cbd, Real& cbs) const;

private:
    static constexpr std::size_t kTerminals = 4;
    using Terminals = std::array<NodeId, kTerminals>;

    /// The nodes in the order of BSIM3Terminal
    Terminals terminals() const { return {gate(), drain(), source(), bulk()}; }
    Real slope(std::size_t voltage, Real vgs, Real vds, Real vbs) const {
        return core_.evaluate({vgs, vds, vbs}).ids.slope[voltage];
    }
    device_utils::TerminalAdmittance<kTerminals> terminal_admittance(Real omega, const DenseVector& solution) const;

    using System = device_utils::TerminalSystem<kTerminals>;
    void add_gmin(System& system) const;
    /// The currents of the channel, of the substrate and of the junctions
    enum class Analysis { DC, TRANSIENT };
    void add_currents(System& system, const DenseVector& node_voltages, Analysis analysis) const;

    /// Where a transient evaluates the device for the voltages v: where it
    /// last did while VGS, VDS and VBS are near those there, and else at v.
    /// The point goes with the state of the device, so that a step taken again
    /// gives the same result.
    BSIM3Voltages evaluation_point(const BSIM3Voltages& v) const;
    mutable std::optional<BSIM3Voltages> evaluated_at_;
    std::optional<BSIM3Voltages> saved_evaluated_at_;
    core::TangentReach tangent_reach_;  ///< How near

    /// The charges at v, on their tangent at evaluation_point(v)
    BSIM3Charges charges(const BSIM3Voltages& v) const;

    // The results at the last evaluation are kept: only for the stamps and the
    // acceptance of a solution, where one thread at a time has the device
    void forget_last_results();
    mutable core::LastResult<BSIM3Voltages, BSIM3OperatingPoint> last_point_;
    mutable core::LastResult<BSIM3Voltages, BSIM3Charges> last_charges_;
    mutable core::LastResult<BSIM3Voltages, std::array<BSIM3Value, 2>> last_junctions_;  ///< At the drain and at the source

    std::vector<NodeId> nodes_;  ///< drain, gate, source, bulk
    BSIM3Params card_;
    BSIM3Core core_;
    Real junction_gmin_ = core::GMIN_DEFAULT;  ///< GMIN across each bulk junction [S]

    /// The accepted charges of the terminals and the currents that go with them
    struct History {
        std::array<device_utils::MultistepHistory, kTerminals> charge;
        std::array<Real, kTerminals> current{};
    };
    History history_, saved_history_;

    // The last evaluation of the channel in a Newton iteration, from which
    // the step of the next one is limited
    mutable std::optional<core::FetEvaluation> last_evaluation_;
    std::optional<core::FetEvaluation> saved_last_evaluation_;
    mutable bool limited_in_last_stamp_ = false;
    bool enable_voltage_limiting_ = true;

    // The step of the last transient stamp
    mutable Real cap_dt_ = 0.0;
    mutable IntegrationMethod cap_method_ = IntegrationMethod::BACKWARD_EULER;
    mutable std::optional<BDFCoefficients> cap_bdf_;
    mutable std::optional<TR_BDF2_Coefficients> cap_tr_bdf2_;
};

extern template class MOSFET_BSIM3<Polarity::N>;
extern template class MOSFET_BSIM3<Polarity::P>;

using MOSFET_BSIM3_N = MOSFET_BSIM3<Polarity::N>;
using MOSFET_BSIM3_P = MOSFET_BSIM3<Polarity::P>;

}  // namespace kirimaspice::devices
