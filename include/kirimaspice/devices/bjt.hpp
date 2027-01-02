// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include "kirimaspice/core/constants.hpp"
#include "kirimaspice/core/device_utils.hpp"
#include "kirimaspice/devices/bjt_params.hpp"
#include "kirimaspice/devices/device.hpp"

#include <array>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace kirimaspice::devices {

enum class BJTPolarity { NPN, PNP };

/// The bipolar transistor of SPICE's Gummel-Poon model, one class for NPN and
/// PNP. A PNP device is the mirror of an NPN device: its junction voltages are
/// Veb and Vcb, and its terminal currents are the negatives of the NPN
/// device's at those voltages. Every analysis takes the device from the same
/// evaluate() for the currents and their analytic derivatives, and the
/// capacitances from junction_charges().
///
/// The junction voltages are those of the NPN-like device: vbe and vbc are
/// Vbe and Vbc for NPN, Veb and Vcb for PNP. The currents are then those that
/// flow into the collector and the base of the NPN-like device.
///
/// RE and RC are resistors outside the device, which CircuitGraph::add_bjt
/// builds between the terminals and internal nodes. With positive RB the
/// graph also supplies an external base contact. The device evaluates its
/// resistance from the intrinsic bias in DC, transient, AC, noise and PZ.
/// XCJC splits collector depletion capacitance between these base nodes.
/// XTF, VTF and ITF modulate forward diffusion charge. The substrate
/// stores depletion charge at the internal collector (vertical) or base (lateral).
/// Without a substrate terminal the substrate is ground.
template <BJTPolarity Pol>
class BJT : public Device {
public:
    static constexpr Real polarity = (Pol == BJTPolarity::NPN) ? 1.0 : -1.0;

    BJT(DeviceId id, const std::string& name, NodeId collector, NodeId base, NodeId emitter,
        Real is = kDefaultBjtIs, Real beta_f = 100.0, Real nf = 1.0, Real isc = -1.0,
        Real beta_r = 1.0,
        Real nr = 1.0, Real vaf = 0.0, Real var = 0.0, Real ikf = 0.0, Real ikr = 0.0,
        Real rb = 0.0, Real rbm = 0.0, Real irb = 0.0, Real ise = 0.0, Real ne = 1.5,
        Real isc_leak = 0.0, Real nc = 2.0, Real cje = 0.0, Real vje = 0.75, Real mje = 0.33,
        Real cjc = 0.0, Real vjc = 0.75, Real mjc = 0.33, Real tf = 0.0, Real tr = 0.0,
        Real kf = 0.0, Real af = 1.0, Real ff = 1.0, Real xti = 3.0, Real xtb = 0.0,
        Real eg = 1.11, Real tnom = 300.15, Real fc = 0.5);

    BJT(DeviceId id, const std::string& name, NodeId collector, NodeId intrinsic_base,
        NodeId emitter, const BJTParams& params, std::optional<NodeId> base_contact = std::nullopt,
        std::optional<NodeId> substrate = std::nullopt);

    const std::vector<NodeId>& nodes() const override { return nodes_; }
    std::vector<CurrentPath> current_paths(Flow) const override {
        std::vector<CurrentPath> paths{{nodes_[0], nodes_[1]}, {nodes_[1], nodes_[2]},
                                       {substrate_nodes_.first, substrate_nodes_.second}};
        if (base_contact_) paths.push_back({*base_contact_, nodes_[1]});
        return paths;
    }
    NodeId collector() const { return nodes_[0]; }
    NodeId base() const { return nodes_[1]; }
    NodeId emitter() const { return nodes_[2]; }

    void stamp_dc_linear(MNASystem& mna, const DenseVector& node_voltages) const override {
        (void)mna;
        (void)node_voltages;
    }
    void stamp_dc_nonlinear(MNASystem& mna, const DenseVector& node_voltages) const override;
    void stamp_transient(MNASystem& mna, const DenseVector& node_voltages, Real timestep,
                         IntegrationMethod method, const BDFCoefficients* bdf_coef = nullptr,
                         const TR_BDF2_Coefficients* tr_bdf2_coef = nullptr) const override;
    void stamp_ac(ComplexMNASystem& sys, Real omega, const DenseVector& dc_solution) const override;
    /// Linearize at the original circuit's bias. AC stamps jωC and pole-zero
    /// analysis collects each capacitance on its physical terminal pair.
    /// The three-argument form returns the additional signed dQbe/dVbc.
    template<class Matrix, class StampCapacitance>
    Real stamp_small_signal(Matrix& matrix, const DenseVector& bias, StampCapacitance stamp_c) const {
        const auto [vbe, vbc] = junction_voltages(bias, false);
        const auto point = evaluate(vbe, vbc);
        stamp_jacobian(matrix, point);
        stamp_base_resistance_slopes(matrix, point, bias);
        const auto charge = junction_storage(vbe, vbc, point);
        const auto& caps = charge.caps;
        stamp_c(base(), emitter(), caps.cbe);
        stamp_c(base(), collector(), caps.cbc);
        if (has_external_capacitance()) {
            stamp_c(*base_contact_, collector(), external_depletion(external_junction_voltage(bias, false)).c);
        }
        if (p_.cjs > 0.0) {
            const auto [p, n] = substrate_nodes_;
            stamp_c(p, n, substrate_depletion(branch_voltage(bias, false, p, n)).c);
        }
        return charge.dqbe_dvbc;
    }

    /// The current that charges the B-E port also depends on dVbc/dt.
    template<class Matrix, class StampCapacitance, class StampControlled>
    void stamp_small_signal(Matrix& matrix, const DenseVector& bias, StampCapacitance stamp_c,
                            StampControlled stamp_controlled) const {
        const Real cross = stamp_small_signal(matrix, bias, stamp_c);
        if (cross != 0.0) stamp_controlled(base(), emitter(), base(), collector(), cross);
    }

    void stamp_gmin(MNASystem& mna, const DenseVector& node_voltages) const override;
    void set_junction_gmin(Real gmin) override { junction_gmin_ = gmin; }

    bool is_linear() const override { return false; }
    bool rhs_rows_covered_by_matrix() const override { return true; }
    bool is_dynamic() const override { return p_.cje > 0.0 || p_.cjc > 0.0 || p_.cjs > 0.0 || p_.tf > 0.0 || p_.tr > 0.0; }

    void accept_solution(const DenseVector& node_voltages) override;
    Checkpoint checkpoint() override {
        return checkpoint_fields(history_, saved_history_, enable_voltage_limiting_, iteration_, saved_iteration_,
                                 cap_dt_, cap_method_, cap_bdf_, cap_tr_bdf2_, cap_stamped_);
    }

    void save_state() override;
    void restore_state() override;
    void reset_state() override;
    Real get_charge() const override { return history_.qbe.latest() + history_.qbc.latest() + history_.qbx.latest() + history_.qsub.latest(); }
    void append_charges(const DenseVector& node_voltages, std::vector<Real>& charges) const override;

    OperatingValues operating_values(const DenseVector& x) const override;
    std::vector<NoiseSource> get_noise_sources(const DenseVector& dc_solution,
                                               Real frequency) const override;

    std::optional<Real> get_parameter(const std::string& param_name) const override;
    bool set_parameter(const std::string& param_name, Real value) override;
    std::vector<std::string> get_perturbable_parameters() const override;

    void set_voltage_limiting(bool enable) override { enable_voltage_limiting_ = enable; }
    bool voltage_limiting_enabled() const { return enable_voltage_limiting_; }
    bool limited_in_last_stamp() const override { return iteration_.limited; }

    /// Take the parameters of the card at temp_kelvin (BJTParams::at)
    void set_temperature(Real temp_kelvin) override;

    /// The card, at TNOM and for the area 1
    const BJTParams& params() const { return card_; }
    // Parameters of the whole element at the present temperature
    Real saturation_current() const { return p_.is; }
    Real forward_beta() const { return p_.beta_f; }
    Real forward_emission_coefficient() const { return p_.nf; }
    Real collector_saturation_current() const { return p_.ibc; }
    Real reverse_beta() const { return p_.beta_r; }
    Real reverse_emission_coefficient() const { return p_.nr; }
    Real forward_early_voltage() const { return p_.vaf; }
    Real reverse_early_voltage() const { return p_.var; }
    Real get_xti() const { return card_.xti; }
    Real get_xtb() const { return card_.xtb; }
    Real get_eg() const { return card_.eg; }
    Real get_tnom() const { return card_.tnom; }

    /// The collector and base currents of the NPN-like device at the junction
    /// voltages vbe and vbc (SPICE's Gummel-Poon equations)
    struct Currents {
        Real ic = 0.0, ib = 0.0;
        Real qb = 1.0;  ///< the normalized base charge
    };
    Currents currents(Real vbe, Real vbc) const;

    /// Their derivatives by vbe and vbc
    struct Derivatives {
        Real dic_dvbe = 0.0, dic_dvbc = 0.0, dib_dvbe = 0.0, dib_dvbc = 0.0;
    };
    Derivatives derivatives(Real vbe, Real vbc) const;

    Real get_collector_current(Real vbe, Real vbc) const { return currents(vbe, vbc).ic; }
    Real get_base_current(Real vbe, Real vbc) const { return currents(vbe, vbc).ib; }
    Real get_collector_conductance_vbe(Real vbe, Real vbc) const { return derivatives(vbe, vbc).dic_dvbe; }
    Real get_collector_conductance_vbc(Real vbe, Real vbc) const { return derivatives(vbe, vbc).dic_dvbc; }
    Real get_base_conductance_vbe(Real vbe, Real vbc) const { return derivatives(vbe, vbc).dib_dvbe; }
    Real get_base_conductance_vbc(Real vbe, Real vbc) const { return derivatives(vbe, vbc).dib_dvbc; }
    // The PNP names of the same, at Veb and Vcb
    Real get_collector_conductance_veb(Real veb, Real vcb) const { return get_collector_conductance_vbe(veb, vcb); }
    Real get_collector_conductance_vcb(Real veb, Real vcb) const { return get_collector_conductance_vbc(veb, vcb); }
    Real get_base_conductance_veb(Real veb, Real vcb) const { return get_base_conductance_vbe(veb, vcb); }
    Real get_base_conductance_vcb(Real veb, Real vcb) const { return get_base_conductance_vbc(veb, vcb); }
    Real get_transconductance(Real vbe, Real vbc) const { return get_collector_conductance_vbe(vbe, vbc); }
    Real get_input_conductance(Real vbe, Real vbc) const { return get_base_conductance_vbe(vbe, vbc); }
    Real get_feedback_conductance(Real vbe, Real vbc) const { return get_collector_conductance_vbc(vbe, vbc); }

    /// SPICE's base resistance: RBM + (RB - RBM) / qb, or with IRB
    /// RBM + 3 (RB - RBM) (tan z - z) / (z tan^2 z).
    Real get_base_resistance(Real vbe, Real vbc) const;

    /// The capacitances of the B-E and B-C junctions: depletion (CJE, VJE,
    /// MJE; CJC, VJC, MJC; FC for both) and diffusion (TF If / qb, TR Ir)
    struct Capacitances {
        Real cbe = 0.0, cbc = 0.0;
    };
    Capacitances capacitances(Real vbe, Real vbc) const;
    Real get_input_capacitance(Real vbe, Real vbc) const { return capacitances(vbe, vbc).cbe; }
    Real get_feedback_capacitance(Real vbe, Real vbc) const { return capacitances(vbe, vbc).cbc; }

private:
    struct Evaluation {
        Currents currents;
        Derivatives derivatives;
        Real dqb_dvbe = 0.0, dqb_dvbc = 0.0;
        Real forward_transport = 0.0, dforward_dvbe = 0.0, dforward_dvbc = 0.0;
    };
    Evaluation evaluate(Real vbe, Real vbc) const;
    Real base_resistance(const Currents& currents) const;
    Real base_contact_conductance(const Currents& currents) const;
    std::array<Real, 2> base_contact_slopes(const Evaluation& point, Real v) const;

    template<class Matrix>
    void stamp_jacobian(Matrix& matrix, const Evaluation& point) const {
        const auto& d = point.derivatives;
        const auto nc = collector(), nb = base(), ne = emitter();
        auto add = [&](NodeId row, NodeId col, Real g) {
            if (row != NODE_GND && col != NODE_GND) matrix.add_entry(row - 1, col - 1, g);
        };
        // Collector: Ic leaves the node into the device
        add(nc, nb, d.dic_dvbe + d.dic_dvbc);
        add(nc, ne, -d.dic_dvbe);
        add(nc, nc, -d.dic_dvbc);
        // Base: Ib leaves the node into the device
        add(nb, nb, d.dib_dvbe + d.dib_dvbc);
        add(nb, ne, -d.dib_dvbe);
        add(nb, nc, -d.dib_dvbc);
        // Emitter: Ic + Ib come out of the device into the node
        add(ne, nb, -(d.dic_dvbe + d.dic_dvbc + d.dib_dvbe + d.dib_dvbc));
        add(ne, ne, d.dic_dvbe + d.dib_dvbe);
        add(ne, nc, d.dic_dvbc + d.dib_dvbc);
        if (base_contact_) {
            const auto contact = *base_contact_;
            const Real gx = base_contact_conductance(point.currents);
            add(nb, nb, gx);
            add(nb, contact, -gx);
            add(contact, nb, -gx);
            add(contact, contact, gx);
        }
    }

    /// The current through the base resistance changes with the junction
    /// voltages too, where RBM is not RB: the resistance follows the bias. The
    /// Newton iterations go without these slopes, which changes their number
    /// and not their result.
    template<class Matrix>
    void stamp_base_resistance_slopes(Matrix& matrix, const Evaluation& point, const DenseVector& bias) const {
        if (!base_contact_ || p_.rb == p_.rbm) return;
        const auto contact = *base_contact_;
        const auto slopes = base_contact_slopes(point, branch_voltage(bias, false, contact, base()));
        // From the contact to the base, by Vbe and by Vbc
        for (const auto& [other, slope] : {std::pair{emitter(), slopes[0]}, std::pair{collector(), slopes[1]}}) {
            for (const auto& [row, sign] : {std::pair{contact, 1.0}, std::pair{base(), -1.0}}) {
                if (row == NODE_GND) continue;
                if (base() != NODE_GND) matrix.add_entry(row - 1, base() - 1, sign * slope);
                if (other != NODE_GND) matrix.add_entry(row - 1, other - 1, -sign * slope);
            }
        }
    }

    /// The charges of the two junctions, whose derivatives are capacitances()
    struct Charges {
        Real qbe = 0.0, qbc = 0.0;
    };
    struct JunctionStorage {
        Charges q;
        Capacitances caps;
        Real dqbe_dvbc;
    };
    JunctionStorage junction_storage(Real vbe, Real vbc, const Evaluation& bias) const;
    Charges junction_charges(Real vbe, Real vbc) const;
    /// The junction voltages of the NPN-like device from node voltages
    /// (node k at element k - 1, or at element k when ground_at_zero)
    std::array<Real, 2> junction_voltages(const DenseVector& v, bool ground_at_zero) const;

    bool has_external_capacitance() const { return xcjc_ < 1.0 && p_.cjc > 0.0; }
    void stamp_nonlinear(MNASystem& mna, const DenseVector& voltages, bool transient) const;
    void connect_substrate(NodeId substrate);
    void stamp_substrate(MNASystem& mna, const DenseVector& voltages) const;
    static Real branch_voltage(const DenseVector& v, bool ground_at_zero, NodeId p, NodeId n);
    Real external_junction_voltage(const DenseVector& v, bool ground_at_zero) const {
        return branch_voltage(v, ground_at_zero, *base_contact_, collector());
    }
    core::Depletion substrate_depletion(Real voltage) const {
        // The substrate junction continues linearly from zero forward bias.
        return core::depletion(voltage, p_.cjs, p_.vjs, p_.mjs, 0.0);
    }
    core::Depletion external_depletion(Real vbx) const {
        return core::depletion(vbx, (1.0 - xcjc_) * p_.cjc, p_.vjc, p_.mjc, p_.fc);
    }

    std::vector<NodeId> nodes_;  // intrinsic C/B/E, then optional contact and substrate
    std::optional<NodeId> base_contact_;
    std::pair<NodeId, NodeId> substrate_nodes_{NODE_GND, NODE_GND};
    BJTParams card_;  // at TNOM and for the area 1, with the size of the element
    BJTParams p_;     // of the whole element at the present temperature (BJTParams::at)
    Real temp_;       // the present temperature [K]: TNOM until set_temperature
    Real vt_;
    Real junction_gmin_ = core::GMIN_DEFAULT;  // GMIN across each junction [S]
    Real xcjc_ = 1.0;         // XCJC with a base contact
    Real phase_delay_ = 0.0;  // PTF at the frequency 1/(2 pi TF), as a time

    bool enable_voltage_limiting_ = true;
    struct JunctionIteration {
        Real vbe = 0.0, vbc = 0.0, vsub = 0.0;
        bool limited = false;
    };
    mutable JunctionIteration iteration_;
    JunctionIteration saved_iteration_;

    // Integrate each physical charge using the unit-capacitance companion.
    // Its samples are Q, and its accepted derivative is the junction current.
    struct PhaseState {
        Real current = 0.0;
        Real scaled_rate = 0.0;  // phase_delay * d(current)/dt
    };
    struct PhaseStep {
        PhaseState next;
        Real history_weight;    // 1 - d(next.current)/d(forward_transport)
    };
    PhaseStep advance_phase(Real forward_transport) const;

    struct History {
        PhaseState phase;
        device_utils::MultistepHistory qbe, qbc, qbx, qsub;
        Real ibe = 0.0, ibc = 0.0, ibx = 0.0, isub = 0.0;
        bool valid = false;
    };
    History history_;
    History saved_history_;
    mutable Real cap_dt_ = 0.0;
    mutable IntegrationMethod cap_method_ = IntegrationMethod::BACKWARD_EULER;
    mutable std::optional<BDFCoefficients> cap_bdf_;
    mutable std::optional<TR_BDF2_Coefficients> cap_tr_bdf2_;
    mutable bool cap_stamped_ = false;
};

extern template class BJT<BJTPolarity::NPN>;
extern template class BJT<BJTPolarity::PNP>;

}  // namespace kirimaspice::devices
