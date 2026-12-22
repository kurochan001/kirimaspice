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

#include "kirimaspice/core/constants.hpp"
#include "kirimaspice/core/device_utils.hpp"
#include "kirimaspice/devices/device.hpp"
#include "kirimaspice/devices/polarity.hpp"
#include "kirimaspice/devices/mosfet_bsim4_params.hpp"
#include "kirimaspice/devices/bsim4_core.hpp"

namespace kirimaspice::devices {

/**
 * @brief MOSFET BSIM4.8.3 device template class
 *
 * BSIM4 (Berkeley Short-channel IGFET Model version 4) is the latest
 * industry-standard compact MOSFET model for IC design. It extends BSIM3
 * with improved models for:
 *   - Gate tunneling current (IGIDL/IGISL)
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
     * @param bulk Bulk/substrate node ID
     * @param params BSIM4 model parameters
     * @param gate_electrode Optional terminal on the contact side of the intrinsic input resistance
     */
    MOSFET_BSIM4(DeviceId id, const std::string& name,
                 NodeId drain, NodeId gate, NodeId source, NodeId bulk,
                 const BSIM4Params& params, std::optional<NodeId> gate_electrode = std::nullopt);

    ~MOSFET_BSIM4() override;

    const std::vector<NodeId>& nodes() const override { return nodes_; }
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

    /// Stamp G + sC about the same operating point as AC. Express the
    /// conserved terminal charges in voltage differences to one common
    /// terminal, requiring at most one storage row per other terminal.
    template<class StampCharge>
    void stamp_small_signal(SparseMatrix& g, const DenseVector& bias, StampCharge stamp_charge) const {
        const auto y = terminal_admittance(1.0, bias);  // Y at 1 rad/s is G + jC.
        const auto ports = admittance_nodes();
        const bool grounded = std::find(nodes_.begin(), nodes_.end(), NODE_GND) != nodes_.end();
        const NodeId reference = grounded ? NODE_GND : source_;
        for (std::size_t i = 0; i < nodes_.size(); ++i) {
            for (std::size_t j = 0; j < nodes_.size(); ++j) {
                const auto p = ports[i], q = ports[j];
                if (p != NODE_GND && q != NODE_GND && y[i][j].real() != 0.0) {
                    g.add_entry(p - 1, q - 1, y[i][j].real());
                }
                if (p != reference && q != reference && y[i][j].imag() != 0.0) {
                    stamp_charge(p, reference, q, reference, y[i][j].imag());
                }
            }
        }
    }

    // Device characteristics
    bool is_linear() const override { return false; }
    bool is_dynamic() const override { return true; }  // Has capacitances

    // Convergence helpers
    void accept_solution(const DenseVector& node_voltages) override;
    /// Back to the state before any transient: no voltage or current history
    void reset_state() override;
    Checkpoint checkpoint() override {
        return checkpoint_fields(history_, saved_history_, cap_dt_, cap_method_, cap_bdf_, cap_tr_bdf2_,
                                 last_evaluation_, saved_last_evaluation_, limited_in_last_stamp_);
    }
    void save_state() override {
        saved_history_ = history_;
        saved_last_evaluation_ = last_evaluation_;
    }
    void restore_state() override {
        history_ = saved_history_;
        last_evaluation_ = saved_last_evaluation_;
        cap_dt_ = 0.0;
    }

    /// Limiting of VGS and VDS between Newton iterations
    /// (core::limit_fet_steps), as SPICE's BSIM4 does; on by default
    void set_voltage_limiting(bool enable) override { enable_voltage_limiting_ = enable; }
    bool limited_in_last_stamp() const override { return limited_in_last_stamp_; }

    // Physical LTE estimation
    Real get_physical_lte(Real chgtol, const DenseVector& node_voltages) const override;

    // Noise analysis
    std::vector<NoiseSource> get_noise_sources(const DenseVector& dc_solution,
                                                Real frequency) const override;

    // Public interface for parameter extraction
    /// Compute threshold voltage with all BSIM4 effects
    /// @param vds Drain-source voltage [V] (for P-channel: use |Vsd|)
    /// @param vbs Bulk-source voltage [V]
    /// @return Threshold voltage Vth [V]
    Real compute_threshold_voltage(Real vds, Real vbs) const;

    /// Compute drain current with all BSIM4 effects
    /// @param vgs Gate-source voltage [V] (for P-channel: use |Vsg|)
    /// @param vds Drain-source voltage [V] (for P-channel: use |Vsd|)
    /// @param vbs Bulk-source voltage [V]
    /// @param vth Threshold voltage [V]
    /// @return Drain current Ids [A]
    Real compute_drain_current(Real vgs, Real vds, Real vbs, Real vth) const;

    /// Get the instance-specific theta0vb0 coefficient (for testing)
    Real get_theta0vb0_for_testing() const { return theta0vb0_; }

    /// Set operating temperature (for temperature sweep support)
    /// @param temp_kelvin Operating temperature [K]
    void set_temperature(Real temp_kelvin);

    // Accessors
    const BSIM4Params& params() const { return params_; }
    NodeId drain() const { return drain_; }
    NodeId gate() const { return gate_; }
    NodeId source() const { return source_; }
    NodeId bulk() const { return bulk_; }

private:
    // The fifth port, when present, is the gate electrode outside the
    // channel input resistance. The intrinsic charges retain four ports.
    using TerminalAdmittance = std::array<std::array<Complex, 5>, 5>;
    std::array<NodeId, 5> admittance_nodes() const;
    NodeId overlap_gate_node() const;
    BSIM4Terminals terminal_voltages(const DenseVector& solution) const;
    TerminalAdmittance terminal_admittance(Real omega, const DenseVector& solution) const;

    // Diagnostic limits belong to this device instance.
    mutable int log_count_ = 0;

    std::vector<NodeId> nodes_;  ///< [drain, gate, source, bulk]
    NodeId drain_;               ///< Drain node
    NodeId gate_;                ///< Gate node
    NodeId source_;              ///< Source node
    NodeId bulk_;                ///< Bulk/substrate node
    std::optional<NodeId> gate_electrode_;
    BSIM4Params params_;         ///< Model parameters
    BSIM4Core core_;             ///< Compact-model core evaluator (DC gm/gds/gmb)

    BSIM4JunctionDiode drain_diode_{}, source_diode_{};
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
    };
    History history_, saved_history_;

    // The last evaluation of the channel in a Newton iteration, from which
    // the next one's step is limited: none in a new device, whose first
    // evaluation is at the iterate itself. The voltages have the signs of an
    // N channel.
    struct Evaluation {
        core::FetVoltages voltages;
        Real vth = 0.0;
    };
    mutable std::optional<Evaluation> last_evaluation_;
    std::optional<Evaluation> saved_last_evaluation_;
    mutable bool limited_in_last_stamp_ = false;
    bool enable_voltage_limiting_ = true;

    mutable Real cap_dt_ = 0.0;
    mutable IntegrationMethod cap_method_ = IntegrationMethod::BACKWARD_EULER;
    mutable std::optional<BDFCoefficients> cap_bdf_;
    mutable std::optional<TR_BDF2_Coefficients> cap_tr_bdf2_;

    // Temperature dependence
    mutable Real temperature_ = 300.15;  ///< Operating temperature [K] (default 27°C)

    // Instance-specific DIBL parameter (theta0vb0)
    Real theta0vb0_ = 0.0;  ///< DIBL coefficient at Vbs=0 (instance-specific)

    // Private helper methods
    /// Compute effective channel width and length
    void compute_effective_dimensions(Real& weff, Real& leff) const;

    /// Compute effective mobility with vertical field degradation
    Real compute_mobility(Real vgs, Real vth, Real weff, Real leff) const;

    /// Compute gate capacitances (Meyer model + overlap capacitances)
    void compute_gate_capacitances(Real vgs, Real vds, Real vbs, Real vth,
                                    Real& cgs, Real& cgd, Real& cgb) const;

    /// Compute junction capacitances (bottom + sidewall + gate-edge)
    void compute_junction_capacitances(Real vbs, Real vbd,
                                        Real& cbd, Real& cbs) const;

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
