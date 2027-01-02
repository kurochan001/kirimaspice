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

// include/kirimaspice/devices/mosfet_bsim4.hpp
// Unified MOSFET BSIM4.8.3 template class
// Reference: BSIM4.8.3 User's Manual (UC Berkeley, 2025)
#pragma once

#include <algorithm>
#include <optional>
#include <span>

#include "kirimaspice/core/constants.hpp"
#include "kirimaspice/core/device_utils.hpp"
#include "kirimaspice/devices/device.hpp"
#include "kirimaspice/devices/polarity.hpp"
#include "kirimaspice/devices/mosfet_bsim4_params.hpp"
#include "kirimaspice/core/last_result.hpp"
#include "kirimaspice/core/tangent_reach.hpp"
#include "kirimaspice/devices/bsim4_core.hpp"

namespace kirimaspice::devices {

/// A current of the small signal that follows the voltages with a relaxation
/// time: the sum of (g + s c) v over the nodes, times 1 / (1 + s / rate)
struct DelayedCurrent {
    NodeId from, to;  ///< Through the device, from the first to the second
    Real rate;        ///< [1/s]
    std::array<NodeId, 4> nodes;
    std::array<Real, 4> g, c;
};

/**
 * @brief MOSFET BSIM4.8.3 device template class
 *
 * BSIM4 (Berkeley Short-channel IGFET Model version 4) is the latest
 * industry-standard compact MOSFET model for IC design. It extends BSIM3
 * with improved models for:
 *   - Gate-induced drain and source leakage (GIDL, GISL)
 *   - STI (Shallow Trench Isolation) stress effects
 *   - Well proximity effects (WPE)
 *   - Asymmetric source/drain junctions
 *   - Layout-dependent parasitics
 *   - High-k metal gate (HKMG) support
 *
 * **Implementation status (+)**:
 *   - DC current model (Ids, gm, gds, gmb)
 *   - Capacitance model (Meyer gate + PN junction)
 *   - AC small-signal model
 *   - Temperature dependence (KT1/KT2/UTE)
 *   - Noise analysis (thermal + flicker)
 *
 * Terminals: drain (D), gate (G), source (S), bulk/substrate (B)
 *
 * For N-channel: standard Vgs, Vds, Vbs convention
 * For P-channel: BSIM4Core handles polarity transformation internally
 *
 * Unified N/P template
 */
template<Polarity P>
class MOSFET_BSIM4 : public Device {
public:
    /// The substrate beside the two diffusions, where the resistances of the
    /// substrate separate it from the body below the channel
    struct JunctionBodies {
        NodeId drain, source;
    };

    /// Polarity traits for compile-time constants
    using Traits = PolarityTraits<P>;

    /// Device type for N-channel or P-channel BSIM4 MOSFET
    static constexpr DeviceType device_type =
        (P == Polarity::N) ? DeviceType::MOSFET_BSIM4_N : DeviceType::MOSFET_BSIM4_P;

    /**
     * @brief Construct BSIM4 MOSFET device with specified polarity
     * @param id Device ID
     * @param name Device name
     * @param drain Drain node ID
     * @param gate Gate node ID
     * @param source Source node ID
     * @param bulk Bulk/substrate node ID: the body below the channel
     * @param params BSIM4 model parameters
     * @param gate_electrode Optional terminal on the contact side of the intrinsic input resistance
     * @param junction_bodies Optional terminals of the two junctions other than the bulk
     */
    MOSFET_BSIM4(DeviceId id, const std::string& name,
                 NodeId drain, NodeId gate, NodeId source, NodeId bulk,
                 const BSIM4Params& params, std::optional<NodeId> gate_electrode = std::nullopt,
                 std::optional<JunctionBodies> junction_bodies = std::nullopt);

    ~MOSFET_BSIM4() override;

    const std::vector<NodeId>& nodes() const override { return nodes_; }
    std::vector<CurrentPath> current_paths(Flow flow) const override;
    std::span<const NodeId> rhs_only_nodes() const override { return nodes_; }
    std::uint32_t extra_node_count() const override { return kExtraInternalNodes; }

    // DC analysis: Nonlinear device requires Newton-Raphson
    void stamp_dc_linear(MNASystem& mna,
                        const DenseVector& node_voltages) const override;

    void stamp_dc_nonlinear(MNASystem& mna,
                           const DenseVector& node_voltages) const override;

    void stamp_gmin(MNASystem& mna, const DenseVector& node_voltages) const override;
    void set_junction_gmin(Real gmin) override { junction_gmin_ = gmin; }

    // Transient analysis: Dynamic device with capacitances
    void stamp_transient(MNASystem& mna,
                        const DenseVector& node_voltages,
                        Real timestep,
                        IntegrationMethod method,
                        const BDFCoefficients* bdf_coef = nullptr,
                        const TR_BDF2_Coefficients* tr_bdf2_coef = nullptr) const override;

    // AC analysis: Small-signal model
    void stamp_ac(ComplexMNASystem& mna,
                 Real frequency,
                 const DenseVector& dc_solution) const override;

    /// Stamp G + sC about the same operating point as AC
    /// (device_utils::stamp_terminal_admittance)
    template<class StampCharge>
    void stamp_small_signal(SparseMatrix& g, const DenseVector& bias, StampCharge stamp_charge,
                            std::vector<DelayedCurrent>& delayed) const {
        const auto ports = terminal_nodes();
        // Y at 1 rad/s is G + jC
        device_utils::stamp_terminal_admittance(g, std::span<const NodeId>(ports),
                                                terminal_admittance(1.0, bias, &delayed), source_, stamp_charge);
    }
    /// Those that stamp_small_signal gives
    std::uint32_t delayed_currents() const override { return params_.acnqsmod == 1 ? 2 : 0; }

    // Device characteristics
    bool is_linear() const override { return false; }
    /// Without the delay, whose equations are those of a small signal
    std::optional<std::string> missing_in_ac_stamps(const DenseVector&, std::size_t) const override {
        return params_.acnqsmod == 1 ? std::optional<std::string>("ACNQSMOD=0") : std::nullopt;
    }
    bool is_dynamic() const override { return true; }  // Has capacitances

    // Convergence helpers
    void accept_solution(const DenseVector& node_voltages) override;
    /// Back to the state before any transient: no voltage or current history
    void reset_state() override;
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

    /// Limiting of VGS and VDS between Newton iterations
    /// (core::limit_fet_steps), as SPICE's BSIM4 does; on by default
    void set_voltage_limiting(bool enable) override { enable_voltage_limiting_ = enable; }
    bool limited_in_last_stamp() const override { return limited_in_last_stamp_; }

    void set_transient_tolerance(Real reltol) override { tangent_reach_.set_tolerance(reltol); }

    // Physical LTE estimation
    void append_charges(const DenseVector& node_voltages, std::vector<Real>& charges) const override;

    OperatingValues operating_values(const DenseVector& x) const override;

    // Noise analysis
    std::vector<NoiseSource> get_noise_sources(const DenseVector& dc_solution,
                                                Real frequency) const override;

    /// Get the instance-specific theta0vb0 coefficient (for testing)
    Real get_theta0vb0_for_testing() const { return theta0vb0_; }

    /// Set operating temperature (for temperature sweep support)
    /// @param temp_kelvin Operating temperature [K]
    void set_temperature(Real temp_kelvin) override;

    // Accessors
    const BSIM4Params& params() const { return params_; }
    NodeId drain() const { return drain_; }
    NodeId gate() const { return gate_; }
    NodeId source() const { return source_; }
    NodeId bulk() const { return bulk_; }

private:
    /// The order of terminal_nodes(): the four of the intrinsic device, the
    /// gate electrode outside the channel input resistance, and the
    /// substrate at the drain and at the source
    enum Terminal { kGate, kDrain, kSource, kBulk, kElectrode, kDrainBody, kSourceBody, kTerminals };
    using TerminalAdmittance = device_utils::TerminalAdmittance<kTerminals>;
    using System = device_utils::TerminalSystem<kTerminals>;
    /// The gate and the bulk stand for those of the last three that are not there
    std::array<NodeId, kTerminals> terminal_nodes() const;
    /// With `delayed`, the currents that ACNQSMOD delays go there and not into the matrix
    TerminalAdmittance terminal_admittance(Real omega, const DenseVector& solution,
                                           std::vector<DelayedCurrent>* delayed = nullptr) const;

    /// The gate's terminal of the overlap capacitances
    Terminal overlap_gate() const;
    /// The bulk's terminal of a junction
    Terminal junction_body(bool source) const {
        return !junction_bodies_ ? kBulk : source ? kSourceBody : kDrainBody;
    }

    struct Voltages {
        BSIM4Terminals intrinsic{};  ///< Of the first four terminals
        Real overlap_gate = 0.0, drain_body = 0.0, source_body = 0.0;
        bool operator==(const Voltages&) const = default;
    };
    /// node_voltage gives the voltage of a node
    template<class NodeVoltage>
    Voltages voltages(NodeVoltage node_voltage) const;
    Voltages voltages_of(const DenseVector& solution) const;           ///< In the stamps' vectors
    Voltages accepted_voltages_of(const DenseVector& solution) const;  ///< In accept_solution's
    /// A capacitance between two terminals
    struct CapacitiveBranch {
        Real voltage, capacitance;
        std::optional<Real> nonlinear_charge{};
        Real sample() const { return nonlinear_charge.value_or(voltage); }
        Real scale() const { return nonlinear_charge ? 1.0 : capacitance; }
        Real charge() const { return nonlinear_charge.value_or(capacitance * voltage); }
    };
    /// The branches at v, on the tangent c to those at the voltages `at`
    static std::array<CapacitiveBranch, 5> capacitive_branches(const BSIM4Capacitances& c, const Voltages& at,
                                                               const Voltages& v);
    void add_gmin(System& system) const;
    /// The analysis that a stamp is for: only the transient takes tangents
    enum class Analysis { DC, TRANSIENT };
    /// The currents of the channel, of the junctions and of the gate
    void add_currents(System& system, const DenseVector& node_voltages, Analysis analysis) const;

    /// The charges at some voltages
    struct Evaluation {
        BSIM4Capacitances branches;  ///< Overlaps and junctions
        BSIM4Terminals terminal{};   ///< Charges of the intrinsic device [C]
        BSIM4ChargeJacobian slopes{};
    };
    /// What the time integration takes at some voltages
    struct Charges {
        std::array<CapacitiveBranch, 5> branches;
        BSIM4Terminals terminal;
        const BSIM4ChargeJacobian& slopes;
    };
    /// With TRNQSMOD = 1 the channel's charge q follows its value qe in
    /// equilibrium with dq/dt = rate (qe - q)
    struct ChannelCharge {
        Real charge;   ///< q at the end of the step [C]
        Real deficit;  ///< qe - q [C]
        /// The share of a change of qe in the deficit
        Real slope;
    };
    static ChannelCharge channel_charge(Real equilibrium, Real rate, const device_utils::CapacitorCompanion& step) {
        const Real slope = step.g > 0.0 ? step.g / (step.g + rate) : 0.0;
        const Real deficit = step.g > 0.0 ? (step.g * equilibrium + step.i_eq) / (step.g + rate) : 0.0;
        return {equilibrium - deficit, deficit, slope};
    }
    /// That at some voltages, at the end of the step of the last stamp; in
    /// equilibrium at an operating point
    Real channel_charge_at(const Voltages& at, const Charges& charges) const;
    /// The channel's charging currents into the drain and the source, and out of the gate
    void add_delayed_charging(System& system, const BSIM4Terminals& v, const Charges& at_bias,
                              const device_utils::CapacitorCompanion& step) const;
    // Those of the last voltages are kept: only for the stamps and the
    // acceptance of a solution, where one thread at a time has the device
    const BSIM4OperatingPoint& operating_point(const BSIM4Terminals& voltages) const;
    const Evaluation& evaluated_charges(const Voltages& at) const;
    /// The charges at v, on their tangent at evaluation_point(v)
    Charges charges(const Voltages& v) const;
    using JunctionCurrents = std::array<std::pair<Real, Real>, 2>;  ///< Current and slope at the drain and at the source
    const JunctionCurrents& junction_currents(const Voltages& v) const;
    mutable core::LastResult<BSIM4Terminals, BSIM4OperatingPoint> last_point_;
    mutable core::LastResult<Voltages, Evaluation> last_charges_;
    mutable core::LastResult<std::array<Real, 2>, JunctionCurrents> last_junctions_;

    std::vector<NodeId> nodes_;  ///< [drain, gate, source, bulk], then those of the optional terminals
    NodeId drain_;               ///< Drain node
    NodeId gate_;                ///< Gate node
    NodeId source_;              ///< Source node
    NodeId bulk_;                ///< Bulk/substrate node
    std::optional<NodeId> gate_electrode_;
    std::optional<JunctionBodies> junction_bodies_;
    BSIM4Params params_;         ///< Model parameters
    BSIM4Core core_;             ///< Compact-model core evaluator (DC gm/gds/gmb)

    /// The junctions at the temperature of the device
    void set_junctions(const BSIM4JunctionDiode& drain, const BSIM4JunctionDiode& source);
    BSIM4JunctionDiode drain_diode_{}, source_diode_{};
    Real steepest_ = 0.0;  ///< The least voltage in which a current of the device grows by the factor e [V]
    Real junction_gmin_ = core::GMIN_DEFAULT;  // GMIN across each bulk junction [S]

    // Branch order is GS, GD, GB, BD, BS. The two TR-BDF2 stages and
    // rejected steps must restore all accepted charges and currents together.
    using Branches = std::array<Real, 5>;
    struct History {
        // Junctions and nonlinear overlaps store charge. Linear overlaps store voltage.
        std::array<device_utils::MultistepHistory, 5> branch_samples;
        Branches branch_i{}, branch_q{};
        std::array<device_utils::MultistepHistory, 4> intrinsic_q;
        BSIM4Terminals intrinsic_i{};
        // The charge of the channel that TRNQSMOD = 1 delays, instead of those four
        device_utils::MultistepHistory channel_q;
        Real channel_i = 0.0;
    };
    History history_, saved_history_;

    // The last evaluation of the channel in a Newton iteration, from which
    // the next one's step is limited: none in a new device, whose first
    // evaluation is at the iterate itself
    mutable std::optional<core::FetEvaluation> last_evaluation_;
    std::optional<core::FetEvaluation> saved_last_evaluation_;
    /// Where a transient evaluates the device for the voltages v: where it
    /// last did while all of them, against the source, are near those there,
    /// and else at v. The point goes with the state of the device, so that a
    /// step taken again gives the same result.
    const Voltages& evaluation_point(const Voltages& v) const;
    mutable std::optional<Voltages> evaluated_at_;
    std::optional<Voltages> saved_evaluated_at_;
    core::TangentReach tangent_reach_;  ///< How near

    mutable bool limited_in_last_stamp_ = false;
    bool enable_voltage_limiting_ = true;

    mutable Real cap_dt_ = 0.0;
    mutable IntegrationMethod cap_method_ = IntegrationMethod::BACKWARD_EULER;
    mutable std::optional<BDFCoefficients> cap_bdf_;
    mutable std::optional<TR_BDF2_Coefficients> cap_tr_bdf2_;

    // Temperature dependence
    Real temperature_ = 300.15;  ///< Operating temperature [K] (default 27°C)

    // Instance-specific DIBL parameter (theta0vb0)
    Real theta0vb0_ = 0.0;  ///< DIBL coefficient at Vbs=0 (instance-specific)

    /// Helper to get polarity name for logging
    static constexpr const char* polarity_name() {
        return (P == Polarity::N) ? "BSIM4_N" : "BSIM4_P";
    }

    static constexpr std::uint32_t kExtraInternalNodes = 9; // dp/gp/sp/bp/q/ge/gm/db/sb

};

// Explicit template instantiation declarations
extern template class MOSFET_BSIM4<Polarity::N>;
extern template class MOSFET_BSIM4<Polarity::P>;

// Type aliases for backward compatibility
using MOSFET_BSIM4_N = MOSFET_BSIM4<Polarity::N>;
using MOSFET_BSIM4_P = MOSFET_BSIM4<Polarity::P>;

} // namespace kirimaspice::devices
