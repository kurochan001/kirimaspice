// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/devices/mosfet_level3.hpp
// Unified MOSFET Level 3 template class
#pragma once

#include "kirimaspice/core/constants.hpp"
#include "kirimaspice/core/device_utils.hpp"
#include "kirimaspice/core/dual.hpp"
#include "kirimaspice/devices/device.hpp"
#include "kirimaspice/devices/polarity.hpp"
#include "kirimaspice/devices/mosfet_junctions.hpp"
#include "kirimaspice/devices/mosfet_level3_params.hpp"
#include "kirimaspice/devices/mosfet_meyer.hpp"
#include "kirimaspice/devices/mosfet_overlap.hpp"
#include <cmath>
#include <optional>

namespace kirimaspice::devices {

/**
 * @brief MOSFET Level 3 (Semi-empirical model) device template class
 *
 * SPICE's level 3: the channel of A. Vladimirescu and S. Liu (UCB/ERL
 * M80/7, 1980) in evaluate_forward, the bulk junctions of MosBulkJunctions,
 * Meyer's gate capacitances (meyer_fractions), the gate overlaps and the
 * channel noise of mos_channel_noise. The currents, capacitances and noise
 * powers are those of the element's M copies; GMIN is not multiplied.
 *
 * **Key parameters**:
 * - η (eta)    = static feedback (DIBL effect) [dimensionless]
 * - κ (kappa)  = saturation field factor [dimensionless]
 * - δ (delta)  = width effect on threshold [dimensionless]
 * - θ (theta)  = mobility degradation [1/V]
 * - vmax       = maximum drift velocity [m/s]
 *
 * For N-channel: Vgs_eff = Vg - Vs, Vds_eff = Vd - Vs, Vth > 0
 * For P-channel: Vgs_eff = Vs - Vg, Vds_eff = Vs - Vd, |Vth| used
 *
 * Unified N/P template
 */
template<Polarity P>
class MOSFET_Level3 : public Device {
public:
    /// Polarity traits for compile-time constants
    using Traits = PolarityTraits<P>;

    /// Device type for N-channel or P-channel Level 3 MOSFET
    static constexpr DeviceType device_type =
        (P == Polarity::N) ? DeviceType::MOSFET_LEVEL3_N : DeviceType::MOSFET_LEVEL3_P;

    /// Operating region
    enum class Region {
        CUTOFF,     ///< Below threshold
        LINEAR,     ///< Triode region
        SATURATION  ///< Pinch-off region
    };

    /**
     * @brief Construct Level 3 MOSFET device with specified polarity
     * @param id Device ID
     * @param name Device name
     * @param drain Drain node
     * @param gate Gate node
     * @param source Source node
     * @param bulk Bulk (substrate) node
     * @param params Level 3 model parameters
     */
    MOSFET_Level3(DeviceId id, const std::string& name,
                  NodeId drain, NodeId gate, NodeId source, NodeId bulk,
                  const MOSFETLevel3Params& params);

    ~MOSFET_Level3() override = default;

    // Device interface
    const std::vector<NodeId>& nodes() const override { return nodes_; }
    std::vector<CurrentPath> current_paths(Flow flow) const override {
        return insulated_gate_paths(nodes_[0], nodes_[1], nodes_[2], nodes_[3], flow == Flow::CHANGING);
    }
    bool is_linear() const override { return false; }
    bool rhs_rows_covered_by_matrix() const override { return true; }

    /// Set the operating temperature [K] of the channel, its derivatives and
    /// noise, the bulk junctions and the gate capacitances.
    void set_temperature(Real temp_kelvin) override;
    /// Always: TOX, which has a default, gives the gate its capacitance.
    bool is_dynamic() const override { return true; }

    void set_junction_gmin(Real gmin) override { junctions_.set_gmin(gmin); }

    /// Limiting of VGS and VDS (core::limit_fet_steps) and of the bulk
    /// junction voltages between Newton iterations, as SPICE's level 3 does;
    /// on by default
    void set_voltage_limiting(bool enable) override { enable_voltage_limiting_ = enable; }
    bool limited_in_last_stamp() const override { return limited_in_last_stamp_; }

    Real get_charge() const override {
        return history_.charge() + gate_history_.charge() + junctions_.charge();
    }

    void stamp_dc_linear(MNASystem& mna,
                        const DenseVector& node_voltages) const override;

    void stamp_dc_nonlinear(MNASystem& mna,
                           const DenseVector& node_voltages) const override;

    void stamp_transient(MNASystem& mna, const DenseVector& node_voltages,
                        Real timestep, IntegrationMethod method,
                        const BDFCoefficients* bdf_coef = nullptr,
                        const TR_BDF2_Coefficients* tr_bdf2_coef = nullptr) const override;

    void stamp_ac(ComplexMNASystem& sys, Real omega,
                 const DenseVector& dc_solution) const override;

    /// The level-3 AC model: the biased channel and bulk junctions, and the
    /// gate's intrinsic and overlap and the junctions' capacitances. AC uses
    /// jωC for each capacitance, pole-zero analysis retains the pair and C.
    template<class Matrix, class StampCapacitance>
    void stamp_small_signal(Matrix& matrix, const DenseVector& bias, StampCapacitance stamp_c) const {
        Real vd, vg, vs, vb, vgs, vds, vbs;
        terminal_voltages(bias, vd, vg, vs, vb);
        compute_effective_voltages(vd, vg, vs, vb, vgs, vds, vbs);
        const auto [gm, gds, gmb] = linearize(vgs, vds, vbs).ids.slope;
        stamp_channel(matrix, gm, gds, gmb);
        for (const auto& [terminal, cap] : overlaps()) {
            if (cap > 0.0) stamp_c(gate(), terminal, cap);
        }
        for (const auto& [terminal, cap] : gate_branches(vgs, vds, vbs)) {
            if (cap > 0.0 && terminal != gate()) stamp_c(gate(), terminal, cap);
        }
        junctions_.stamp_conductances(matrix, junction_nodes(), bias);
        junctions_.stamp_capacitances(junction_nodes(), bias, stamp_c);
    }

    OperatingValues operating_values(const DenseVector& x) const override;
    std::vector<NoiseSource> get_noise_sources(const DenseVector& dc_solution,
                                               Real frequency) const override;

    Checkpoint checkpoint() override { return checkpoint_fields(*this); }

    void save_state() override;
    void restore_state() override;
    void reset_state() override;
    void accept_solution(const DenseVector& node_voltages) override;
    void append_charges(const DenseVector& node_voltages, std::vector<Real>& charges) const override;

    // Parameter access
    std::optional<Real> get_parameter(const std::string& param_name) const override;
    Checkpoint parameter_checkpoint(const std::string& parameter) override {
        if (!util::equals_icase(parameter, "vto") && !util::equals_icase(parameter, "vth") &&
            !util::equals_icase(parameter, "gamma"))
            return Device::parameter_checkpoint(parameter);
        // A card may derive both quantities from substrate doping. Applying
        // set_parameter to a default would turn it into an explicit value.
        auto restore = checkpoint_fields(params_.vto, params_.vto_given, params_.gamma,
                                         params_.gamma_given, gamma_);
        return [this, restore] {
            restore();
            set_temperature(temperature_);
        };
    }
    bool set_parameter(const std::string& param_name, Real value) override;
    std::vector<std::string> get_perturbable_parameters() const override;

    // Accessors
    const MOSFETLevel3Params& parameters() const { return params_; }
    Real threshold_voltage_nominal() const { return params_.vto; }
    Real oxide_capacitance() const { return cox_; }
    Real transconductance_parameter() const { return beta_; }
    NodeId drain() const { return nodes_[0]; }
    NodeId gate() const { return nodes_[1]; }
    NodeId source() const { return nodes_[2]; }
    NodeId bulk() const { return nodes_[3]; }

    /// Threshold with body effect at VDS = 0 (ETA lowers it as VDS rises)
    Real get_threshold_voltage(Real v_bs_eff) const;

    /// Operating region (for VDS < 0, of the device with drain and source swapped)
    Region get_region(Real v_gs_eff, Real v_ds_eff, Real v_bs_eff) const;

    /// Drain current at the effective voltages (VGS, VDS, VBS for N; VSG,
    /// VSD, VSB for P): positive from drain to source for N (source to drain
    /// for P), negative for VDS < 0, where drain and source swap roles
    Real get_drain_current(Real v_gs_eff, Real v_ds_eff, Real v_bs_eff) const;

    /// Get transconductance gm = dIds/dVgs
    Real get_transconductance(Real v_gs_eff, Real v_ds_eff, Real v_bs_eff) const;

    /// Get output conductance gds = dIds/dVds
    Real get_output_conductance(Real v_gs_eff, Real v_ds_eff, Real v_bs_eff) const;

    /// Get bulk transconductance gmb = dIds/dVbs
    Real get_bulk_transconductance(Real v_gs_eff, Real v_ds_eff, Real v_bs_eff) const;

    /// The intrinsic gate capacitances [F] at the effective voltages
    MeyerCapacitances get_intrinsic_gate_capacitances(Real v_gs_eff, Real v_ds_eff, Real v_bs_eff) const;

    // Gate capacitances with the overlaps, and those of the bulk junctions at
    // a forward voltage [F]
    Real get_gate_source_capacitance(Real v_gs_eff, Real v_ds_eff, Real v_bs_eff) const;
    Real get_gate_drain_capacitance(Real v_gs_eff, Real v_ds_eff, Real v_bs_eff) const;
    Real get_gate_bulk_capacitance(Real v_gs_eff, Real v_ds_eff, Real v_bs_eff) const;
    Real get_bulk_source_capacitance(Real v_bs_eff) const { return junctions_.capacitance(1, v_bs_eff); }
    Real get_bulk_drain_capacitance(Real v_bd_eff) const { return junctions_.capacitance(0, v_bd_eff); }

    // Physical constants
    static constexpr Real gmin_default = 1e-12;
    static constexpr Real k_boltzmann = 1.380649e-23;
    static constexpr Real q_electron = 1.602176634e-19;
    static constexpr Real eps_si = 1.03594e-10;  // ε_Si = 11.7 × ε_0
    static constexpr Real eps_ox = core::OXIDE_PERMITTIVITY;  // ε_ox = 3.9 × ε_0

protected:
    /// Get effective threshold voltage (|Vth| for P-channel)
    Real get_effective_threshold() const {
        if constexpr (Traits::use_abs_threshold) {
            return std::abs(params_.vto);
        } else {
            return params_.vto;
        }
    }

    /// Convert terminal voltages to effective Vgs, Vds, Vbs
    /// For N-channel: v_gs_eff = vg - vs, v_ds_eff = vd - vs, v_bs_eff = vb - vs
    /// For P-channel: v_gs_eff = vs - vg (= vsg), v_ds_eff = vs - vd (= vsd), v_bs_eff = vs - vb (= vsb)
    void compute_effective_voltages(Real vd, Real vg, Real vs, Real vb,
                                    Real& v_gs_eff, Real& v_ds_eff, Real& v_bs_eff) const {
        if constexpr (P == Polarity::N) {
            v_gs_eff = vg - vs;
            v_ds_eff = vd - vs;
            v_bs_eff = vb - vs;
        } else {
            v_gs_eff = vs - vg;  // vsg
            v_ds_eff = vs - vd;  // vsd
            v_bs_eff = vs - vb;  // vsb
        }
    }

private:
    // Derivatives of the drain current by the gate, drain, bulk and source
    // voltages. The same terminal orientation applies to both polarities.
    template<class Matrix>
    void stamp_channel(Matrix& matrix, Real gm, Real gds, Real gmb) const {
        auto add = [&](NodeId row, NodeId col, Real value) {
            if (row != NODE_GND && col != NODE_GND) matrix.add_entry(row - 1, col - 1, value);
        };
        const Real gss = gm + gds + gmb;
        add(drain(), gate(), gm);
        add(drain(), drain(), gds);
        add(drain(), bulk(), gmb);
        add(drain(), source(), -gss);
        add(source(), gate(), -gm);
        add(source(), drain(), -gds);
        add(source(), bulk(), -gmb);
        add(source(), source(), gss);
    }

    void stamp_terminal_gmin(MNASystem& mna) const;

    /// Terminal voltages from a vector with node k at element k - 1
    void terminal_voltages(const DenseVector& v, Real& vd, Real& vg, Real& vs, Real& vb) const;

    /// VTO at TNOM, from the card or from the substrate and gate work function.
    Real nominal_threshold() const;

    /// KP, or UO Cox when the card gives no KP [A/V^2]
    Real process_transconductance() const;

    /// The channel at one bias. The equations are written once for a scalar
    /// type T: Real gives the values, core::Dual the derivatives as well.
    template<typename T>
    struct PointOf {
        T ids = 0.0;    ///< drain current [A]
        T vth = 0.0;    ///< threshold [V]
        T von = 0.0;    ///< onset of strong inversion (Vth without NFS) [V]
        T vdsat = 0.0;  ///< saturation voltage [V]
        T beyond_vdsat = 0.0;  ///< VDS - Vdsat where KAPPA modulates the length, else 0 [V]
    };
    using Point = PointOf<Real>;
    using Linearization = PointOf<core::Dual<3>>;  ///< derivatives in VGS, VDS and VBS

    /// The SPICE level 3 equations at VDS >= 0
    template<typename T>
    PointOf<T> evaluate_forward(const T& vgs, const T& vds, const T& vbs) const;

    /// All copies of the device at either sign of VDS. In reverse mode drain
    /// and source swap roles, and vth, von and vdsat are those of that bias.
    template<typename T>
    PointOf<T> evaluate_channel(const T& v_gs_eff, const T& v_ds_eff, const T& v_bs_eff) const;

    /// evaluate_channel with gm, gds and gmb as the slopes of the current
    Linearization linearize(Real v_gs_eff, Real v_ds_eff, Real v_bs_eff) const;

    /// sqrt(PHI - VBS) and PHI - VBS, continued smoothly for VBS > 0
    template<typename T>
    void body_potential(const T& vbs, T& sqphbs, T& phibs) const;

    /// The short-channel factor Fs of the depletion charge (1 without XJ)
    template<typename T>
    T short_channel_factor(const T& sqphbs) const;

    std::vector<NodeId> nodes_;  ///< [Drain, Gate, Source, Bulk]
    MOSFETLevel3Params params_;  ///< Model parameters

    // Derived parameters
    Real temperature_;  ///< Operating temperature [K]
    Real mobility_;     ///< Low-field mobility at the operating temperature [m²/(V s)]
    Real phi_tnom_;  ///< Supplied or derived at the model temperature
    Real cox_;    ///< Oxide capacitance per unit area [F/m²]
    Real beta_;   ///< Transconductance parameter [A/V²]
    Real fs_;     ///< Surface state factor
    Real phi_ = 0.6;            ///< PHI, given or from NSUB [V]
    Real gamma_ = 0.0;          ///< GAMMA, given or from NSUB [V^0.5]
    Real xd_ = 0.0;             ///< sqrt(2 epsSi / (q NSUB)), 0 without NSUB [m/V^0.5]
    Real vbi_ = 0.0;            ///< TYPE VTO - GAMMA sqrt(PHI) [V]
    Real sigma_ = 0.0;          ///< static feedback, ETA 8.15e-22 / (Cox Leff^3) [V/V]
    Real narrow_factor_ = 0.0;  ///< DELTA pi epsSi / (2 Cox) [m]

    GateOverlaps overlaps() const {
        return {{{source(), params_.copies * params_.cgso * params_.get_weff()},
                 {drain(), params_.copies * params_.cgdo * params_.get_weff()},
                 {bulk(), params_.copies * params_.cgbo * params_.get_leff()}}};
    }
    GateOverlapHistory history_, saved_history_;

    MeyerGateHistory::Branches gate_branches(Real v_gs_eff, Real v_ds_eff, Real v_bs_eff) const {
        const auto c = get_intrinsic_gate_capacitances(v_gs_eff, v_ds_eff, v_bs_eff);
        return {{{source(), c.gs}, {drain(), c.gd}, {bulk(), c.gb}}};
    }
    /// voltage: the voltage of a node. The stamps' vectors and those of
    /// accept_solution and append_charges place the nodes differently.
    template<class Voltage>
    MeyerGateHistory::Branches gate_branches(Voltage voltage) const {
        Real vgs, vds, vbs;
        compute_effective_voltages(voltage(drain()), voltage(gate()), voltage(source()), voltage(bulk()), vgs, vds, vbs);
        return gate_branches(vgs, vds, vbs);
    }
    MeyerGateHistory::Branches accepted_gate_branches(const DenseVector& voltages) const {
        return gate_branches([&](NodeId n) { return core::accepted_node_voltage(voltages, n); });
    }
    MeyerGateHistory gate_history_, saved_gate_history_;

    MosBulkJunctions::Nodes junction_nodes() const { return {bulk(), drain(), source()}; }
    MosBulkJunctions junctions_{Traits::voltage_sign};
    // The last evaluation of the channel in a Newton iteration, from which
    // the next one's step is limited: none in a new device, whose first
    // evaluation is at the iterate itself
    struct Evaluation : core::FetEvaluation {
        Real beyond_vdsat = 0.0;  ///< Point::beyond_vdsat
    };
    mutable std::optional<Evaluation> last_evaluation_;
    std::optional<Evaluation> saved_last_evaluation_;

    /// Limit a step of |VDS| - Vdsat that leaves saturation. Above Vdsat the
    /// current rises as the square root of this voltage x (KAPPA), with an
    /// infinite slope at 0, so that the tangent at x reaches the wrong side of
    /// 0 when the solution is less than x / 4 away from it, and the iteration
    /// goes back and forth. The chord from 0 to x is twice as steep and
    /// proposes the middle of the step. On which side of 0 the middle lies
    /// says on which side the solution is: the step stops there if it is
    /// still in saturation, and is taken in full if not.
    static Real limit_saturation_step(Real proposed, Real last) {
        const Real middle = 0.5 * (proposed + last);
        return (last > 0.0 && proposed < 0.0 && middle > 0.0) ? middle : proposed;
    }
    bool enable_voltage_limiting_ = true;
    mutable bool limited_in_last_stamp_ = false;
};

// Explicit template instantiation declarations
extern template class MOSFET_Level3<Polarity::N>;
extern template class MOSFET_Level3<Polarity::P>;

// Type aliases for backward compatibility
using MOSFET_Level3_N = MOSFET_Level3<Polarity::N>;
using MOSFET_Level3_P = MOSFET_Level3<Polarity::P>;

} // namespace kirimaspice::devices
