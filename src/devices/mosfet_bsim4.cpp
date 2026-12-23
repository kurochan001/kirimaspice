// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception AND ECL-2.0

// Parts of this file are based on the BSIM4 4.8.3 model code (b4ld.c, b4temp.c,
// b4noi.c), as distributed by UC Berkeley and in ngspice. That code carries this notice:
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

// src/devices/mosfet_bsim4.cpp
// Unified MOSFET BSIM4.8.3 template implementation
// Reference: BSIM4.8.3 User's Manual (UC Berkeley, 2025)

#include "kirimaspice/devices/mosfet_bsim4.hpp"
#include "kirimaspice/core/device_utils.hpp"
#include "kirimaspice/core/constants.hpp"
#include <spdlog/spdlog.h>
#include <cmath>
#include <limits>
#include <numbers>
#include <tuple>

namespace kirimaspice::devices {
namespace {

inline int node_index(NodeId node) {
    return (node == NODE_GND) ? -1 : static_cast<int>(node - 1);
}

inline void add_entry_if_valid(MNASystem& mna, int row, int col, Real value) {
    if (row >= 0 && col >= 0 && value != 0.0) {
        mna.G.add_entry(row, col, value);
    }
}

struct CapacitiveBranch {
    Real voltage, capacitance;
    std::optional<Real> nonlinear_charge{};
    Real sample() const { return nonlinear_charge.value_or(voltage); }
    Real scale() const { return nonlinear_charge ? 1.0 : capacitance; }
    Real charge() const { return nonlinear_charge.value_or(capacitance * voltage); }
};

std::array<CapacitiveBranch, 5> capacitive_branches(const BSIM4Capacitances& c,
                                                    Real vg, Real vd, Real vs, Real vb) {
    return {{{vg - vs, c.cgs, c.qgs}, {vg - vd, c.cgd, c.qgd}, {vg - vb, c.cgb},
             {vb - vd, c.cbd, c.qbd}, {vb - vs, c.cbs, c.qbs}}};
}

// Jacobian of I = G(Vgs,Vds,Vbs) * (Ve - Vg), entering the electrode.
// The negative row goes to the intrinsic gate.
std::array<Real, 5> input_current_slopes(const BSIM4OperatingPoint& op, Real drop) {
    const auto [dg, dd, db] = op.d_input_conductance;
    return {drop * dg - op.input_conductance, drop * dd, -drop * (dg + dd + db),
            drop * db, op.input_conductance};
}

// theta0vb0, the DIBL factor of Vth at Vbs = 0: the short-channel factor of
// DSUB Leff / lt0 with lt0 = factor1 sqrt(Xdep0), as the BSIM4 4.8.3 code
// computes it (b4temp.c). Xdep0, factor1 and Leff are positive.
Real theta0vb0_of(const BSIM4Params& p) {
    const Real lt0 = p.factor1 * std::sqrt(p.Xdep0);
    return bsim4_short_channel_factor(p.dsub * p.get_leff() / lt0).value;
}

}  // namespace

//==============================================================================
// Constructor and Destructor
//==============================================================================

template<Polarity P>
MOSFET_BSIM4<P>::MOSFET_BSIM4(DeviceId id, const std::string& name,
                               NodeId drain, NodeId gate, NodeId source, NodeId bulk,
                               const BSIM4Params& params, std::optional<NodeId> gate_electrode)
    : Device(id, name, device_type),
      nodes_({drain, gate, source, bulk}),
      drain_(drain), gate_(gate), source_(source), bulk_(bulk), gate_electrode_(gate_electrode),
      params_(params),
      core_(params_, P == Polarity::P) {
    if (gate_electrode_) nodes_.push_back(*gate_electrode_);
    // The derived parameters (Xdep0, factor1, ...) are computed here, as the
    // core computes its own, so that the device does not depend on whether
    // its caller computed them (subcircuit expansion did not). TYPE is the
    // polarity, as in the core.
    params_.type = (P == Polarity::P) ? -1.0 : 1.0;
    params_.compute_derived_params(params_.tnom);
    drain_diode_ = params_.junction_diode(false, temperature_);
    source_diode_ = params_.junction_diode(true, temperature_);

    // Calculate instance-specific theta0vb0
    // This MUST be done per-instance because it depends on leff.
    // Reference: ngspice b4temp.c, BSIM4temp() function (around line 800+)
    const Real leff = params_.get_leff();
    if (params_.Xdep0 > 0.0 && params_.factor1 > 0.0 && leff > 0.0) {
        theta0vb0_ = theta0vb0_of(params_);
        spdlog::debug("{} {}: theta0vb0 = {:.6e} (leff={:.3e} m)", polarity_name(), name,
                      theta0vb0_, leff);
    } else {
        theta0vb0_ = 0.0;
        spdlog::warn("{} {}: theta0vb0 = 0 (invalid params: Xdep0={:.3e}, factor1={:.3e}, leff={:.3e})",
                     polarity_name(), name, params_.Xdep0, params_.factor1, leff);
    }

    spdlog::trace("MOSFET_{}::MOSFET_{}: {} D={} G={} S={} B={} W={:.3e} L={:.3e}",
                  polarity_name(), polarity_name(), name, drain, gate, source, bulk, params.w, params.l);
}

template<Polarity P>
MOSFET_BSIM4<P>::~MOSFET_BSIM4() = default;

//==============================================================================
// Temperature Support
//==============================================================================

template<Polarity P>
void MOSFET_BSIM4<P>::set_temperature(Real temp_kelvin) {
    // The core keeps the card's parameters at TNOM; evaluate() takes the
    // operating temperature and scales them from TNOM to it.
    // The parser constructs the device before the solver applies .TEMP.
    // Validate the selected temperature before any parallel stamping.
    if (params_.uses_nondefault_temperature_model()) params_.saturation_velocity(temp_kelvin);
    auto junction = [&](bool source) {
        const auto diode = params_.junction_diode(source, temp_kelvin);
        for (std::size_t i = 0; i < diode.trap_count; ++i) diode.traps[i].check_temperature();
        return diode;
    };
    const auto drain = junction(false);
    source_diode_ = junction(true);
    drain_diode_ = drain;
    temperature_ = temp_kelvin;

    // Recompute instance-specific theta0vb0 at new temperature
    const Real leff = params_.get_leff();
    if (params_.Xdep0 > 0.0 && params_.factor1 > 0.0 && leff > 0.0) {
        theta0vb0_ = theta0vb0_of(params_);
    }
    spdlog::debug("{} {}: temperature set to {:.2f} K", polarity_name(), name(), temp_kelvin);
}

//==============================================================================
// DC Analysis
//==============================================================================

template<Polarity P>
void MOSFET_BSIM4<P>::stamp_gmin(MNASystem& mna, const DenseVector&) const {
    const Real g = junction_gmin_ * params_.m * params_.mult_i;
    device_utils::stamp_conductance_ds(mna.G, node_index(bulk_), node_index(drain_), g);
    device_utils::stamp_conductance_ds(mna.G, node_index(bulk_), node_index(source_), g);
}

template<Polarity P>
void MOSFET_BSIM4<P>::stamp_dc_linear(MNASystem& mna, const DenseVector& node_voltages) const {
    stamp_gmin(mna, node_voltages);
    stamp_dc_nonlinear(mna, node_voltages);
}

template<Polarity P>
void MOSFET_BSIM4<P>::stamp_dc_nonlinear(MNASystem& mna, const DenseVector& node_voltages) const {

    const Real vd = (drain_ != NODE_GND) ? node_voltages[drain_ - 1] : 0.0;
    const Real vg = (gate_ != NODE_GND) ? node_voltages[gate_ - 1] : 0.0;
    const Real vs = (source_ != NODE_GND) ? node_voltages[source_ - 1] : 0.0;
    const Real vb = (bulk_ != NODE_GND) ? node_voltages[bulk_ - 1] : 0.0;

    // The channel is evaluated and linearized at voltages whose steps from
    // the last evaluation are limited; they equal the iterate at convergence
    Real vgs = vg - vs;
    Real vds = vd - vs;
    const Real vbs = vb - vs;
    const core::FetVoltages iterate{Traits::voltage_sign * vgs, Traits::voltage_sign * vds};
    core::FetVoltages at = iterate;
    if (enable_voltage_limiting_ && last_evaluation_) {
        at = core::limit_fet_steps(iterate, last_evaluation_->voltages, last_evaluation_->vth);
    }
    limited_in_last_stamp_ = at != iterate;
    if (limited_in_last_stamp_) {
        vgs = Traits::voltage_sign * at.vgs;
        vds = Traits::voltage_sign * at.vds;
    }
    const BSIM4OperatingPoint op = limited_in_last_stamp_
        ? core_.evaluate(vs + vgs, vs + vds, vs, vb, temperature_, theta0vb0_)
        : core_.evaluate(vg, vd, vs, vb, temperature_, theta0vb0_);
    last_evaluation_ = std::isfinite(op.vth)
        ? std::optional(core::FetEvaluation{at, Traits::voltage_sign * op.vth}) : std::nullopt;

    // DEBUG: Log BSIM4 operating point values
    if (log_count_ < 20) {
        spdlog::debug("{} eval [call {}]:", polarity_name(), log_count_);
        spdlog::debug("  Evaluated at: vgs={:.6f}, vds={:.6f}, vbs={:.6f}", vgs, vds, vbs);
        spdlog::debug("  Node voltages: vd={:.6f}, vg={:.6f}, vs={:.6f}, vb={:.6f}", vd, vg, vs, vb);
        spdlog::debug("  DC current: ids={:.6e} A", op.ids);
        spdlog::debug("  Transconductances: gm={:.6e} S, gds={:.6e} S, gmb={:.6e} S", op.gm, op.gds, op.gmb);
        log_count_++;
    }

    const int nd_idx = node_index(drain_);
    const int ng_idx = node_index(gate_);
    const int ns_idx = node_index(source_);
    const int nb_idx = node_index(bulk_);

    if (gate_electrode_) {
        const Real ve = core::safe_get_node_voltage(node_voltages, *gate_electrode_);
        const int electrode = node_index(*gate_electrode_);
        const auto slopes = input_current_slopes(op, ve - vg);
        const std::array indices{ng_idx, nd_idx, ns_idx, nb_idx, electrode};
        for (size_t i = 0; i < indices.size(); ++i) {
            add_entry_if_valid(mna, electrode, indices[i], slopes[i]);
            add_entry_if_valid(mna, ng_idx, indices[i], -slopes[i]);
        }
        const auto [dg, dd, db] = op.d_input_conductance;
        const Real correction = (ve - vg) * (dg * vgs + dd * vds + db * vbs);
        if (electrode >= 0) mna.b[electrode] += correction;
        if (ng_idx >= 0) mna.b[ng_idx] -= correction;
    }

    const Real scale = params_.m * params_.mult_i;
    auto stamp_diode = [&](const BSIM4JunctionDiode& diode, int diffusion, Real forward) {
        if (!diode.active() || nb_idx == diffusion) return;
        const auto [current, slope] = diode.evaluate(forward);
        device_utils::stamp_conductance_ds(mna.G, nb_idx, diffusion, scale * slope);
        const Real offset = Traits::current_sign * scale * (current - slope * forward);
        if (nb_idx >= 0) mna.b[nb_idx] -= offset;
        if (diffusion >= 0) mna.b[diffusion] += offset;
    };
    stamp_diode(drain_diode_, nd_idx, Traits::voltage_sign * (vb - vd));
    stamp_diode(source_diode_, ns_idx, Traits::voltage_sign * (vb - vs));

    // A current from one node to another as a function of Vgs, Vds and Vbs:
    // Newton's linearization at the voltages the model was evaluated at
    auto stamp_current = [&](int from, int to, Real current, Real gm, Real gds, Real gmb) {
        for (Real* x : {&current, &gm, &gds, &gmb}) {
            if (!std::isfinite(*x)) *x = 0.0;
        }
        for (const auto& [column, slope] : {std::pair{ng_idx, gm}, {nd_idx, gds},
                                            {ns_idx, -(gm + gds + gmb)}, {nb_idx, gmb}}) {
            add_entry_if_valid(mna, from, column, slope);
            add_entry_if_valid(mna, to, column, -slope);
        }
        const Real norton = current - gm * vgs - gds * vds - gmb * vbs;
        if (from >= 0) mna.b[from] -= norton;
        if (to >= 0) mna.b[to] += norton;
    };
    stamp_current(nd_idx, ns_idx, op.ids, op.gm, op.gds, op.gmb);
    for (const auto& [from, to, leakage] : {std::tuple{nd_idx, nb_idx, op.gidl},
                                            {ns_idx, nb_idx, op.gisl},
                                            {ng_idx, ns_idx, op.gate_source},
                                            {ng_idx, nd_idx, op.gate_drain},
                                            {ng_idx, nb_idx, op.gate_bulk}}) {
        if (leakage.current != 0.0 || leakage.gm != 0.0) {
            stamp_current(from, to, leakage.current, leakage.gm, leakage.gds, leakage.gmb);
        }
    }
}


//==============================================================================
// Transient Analysis
//==============================================================================

template<Polarity P>
void MOSFET_BSIM4<P>::stamp_transient(MNASystem& mna, const DenseVector& node_voltages,
                                       Real timestep, IntegrationMethod method,
                                       const BDFCoefficients* bdf_coef,
                                       const TR_BDF2_Coefficients* tr_bdf2_coef) const {
    // Step 1: Stamp DC nonlinear model (drain current)
    stamp_gmin(mna, node_voltages);
    stamp_dc_nonlinear(mna, node_voltages);

    // Step 2: Stamp nonlinear capacitances using companion model

    Real vg = (gate_ != NODE_GND) ? node_voltages[gate_ - 1] : 0.0;
    Real vd = (drain_ != NODE_GND) ? node_voltages[drain_ - 1] : 0.0;
    Real vs = (source_ != NODE_GND) ? node_voltages[source_ - 1] : 0.0;
    Real vb = (bulk_ != NODE_GND) ? node_voltages[bulk_ - 1] : 0.0;

    // BSIM4 core capacitances at this bias
    const BSIM4OperatingPoint op = core_.evaluate(vg, vd, vs, vb, temperature_, theta0vb0_);
    const Real v_overlap = core::safe_get_node_voltage(node_voltages, overlap_gate_node());
    const BSIM4Capacitances caps = core_.compute_capacitances(v_overlap, vd, vs, vb, op.vth, temperature_);
    const int nd_idx = (drain_ == NODE_GND) ? -1 : static_cast<int>(drain_ - 1);
    const int ng_idx = (gate_ == NODE_GND) ? -1 : static_cast<int>(gate_ - 1);
    const int ns_idx = (source_ == NODE_GND) ? -1 : static_cast<int>(source_ - 1);
    const int nb_idx = (bulk_ == NODE_GND) ? -1 : static_cast<int>(bulk_ - 1);

    // The companion of each capacitance (device_utils::capacitor_companion),
    // the current g v + i_eq from the first node to the second
    cap_dt_ = timestep;
    cap_method_ = method;
    cap_bdf_ = bdf_coef ? std::optional<BDFCoefficients>(*bdf_coef) : std::nullopt;
    cap_tr_bdf2_ = tr_bdf2_coef ? std::optional<TR_BDF2_Coefficients>(*tr_bdf2_coef) : std::nullopt;
    const auto branches = capacitive_branches(caps, v_overlap, vd, vs, vb);
    const int overlap = node_index(overlap_gate_node());
    const int positive[] = {overlap, overlap, overlap, nb_idx, nb_idx};
    const int negative[] = {ns_idx, nd_idx, nb_idx, nd_idx, ns_idx};
    const auto& h = history_;
    for (std::size_t k = 0; k < branches.size(); ++k) {
        const auto& branch = branches[k];
        auto cc = h.branch_samples[k].companion(method, branch.scale(), timestep, h.branch_i[k],
                                                 bdf_coef, tr_bdf2_coef);
        if (branch.nonlinear_charge) {
            // Linearize the integrated charge at the current Newton voltage.
            cc.i_eq += cc.g * (*branch.nonlinear_charge - branch.capacitance * branch.voltage);
            cc.g *= branch.capacitance;
        }
        device_utils::stamp_capacitor_companion(mna, positive[k], negative[k], cc.g, cc.i_eq, 1.0);
    }

    if (params_.uses_terminal_charges()) {
        const int node[] = {ng_idx, nd_idx, ns_idx, nb_idx};
        const BSIM4Terminals v{vg, vd, vs, vb};
        BSIM4ChargeJacobian dq;
        const auto q = core_.intrinsic_charges(v, temperature_, theta0vb0_, &dq);
        for (int i = 0; i < 4; ++i) {
            if (node[i] < 0) continue;
            // Apply the integration rule to Qi itself. Its Newton slope is
            // the present-time coefficient times the full row dQi/dV.
            const auto cc = h.intrinsic_q[i].companion(method, 1.0, timestep, h.intrinsic_i[i],
                                                      bdf_coef, tr_bdf2_coef);
            Real current = cc.g * q[i] + cc.i_eq;
            for (int j = 0; j < 4; ++j) {
                if (node[j] < 0) continue;
                const Real g = cc.g * dq[i][j];
                mna.G.add_entry(node[i], node[j], g);
                current -= g * v[j];
            }
            mna.b[node[i]] -= current;
        }
    }
}

//==============================================================================
// AC Analysis
//==============================================================================

template<Polarity P>
BSIM4Terminals MOSFET_BSIM4<P>::terminal_voltages(const DenseVector& solution) const {
    return {core::safe_get_node_voltage(solution, gate_), core::safe_get_node_voltage(solution, drain_),
            core::safe_get_node_voltage(solution, source_), core::safe_get_node_voltage(solution, bulk_)};
}

// BSIM4 9.2.2 puts the three physical overlaps on the electrode for
// RGATEMOD=3. The intrinsic terminal charges still follow the inner gate.
// Outside the defined CAPMOD range the legacy Meyer branches are combined.
template<Polarity P>
NodeId MOSFET_BSIM4<P>::overlap_gate_node() const {
    if (params_.rgatemod == 3 && params_.capmod >= 0 && params_.capmod <= 2) {
        return gate_electrode_.value_or(gate_);
    }
    return gate_;
}

template<Polarity P>
std::array<NodeId, 5> MOSFET_BSIM4<P>::admittance_nodes() const {
    return {gate_, drain_, source_, bulk_, gate_electrode_.value_or(NODE_GND)};
}

template<Polarity P>
auto MOSFET_BSIM4<P>::terminal_admittance(Real omega, const DenseVector& solution) const -> TerminalAdmittance {
    const auto voltage = terminal_voltages(solution);
    const auto [vg, vd, vs, vb] = voltage;
    const auto op = core_.evaluate(vg, vd, vs, vb, temperature_, theta0vb0_);
    const Real v_overlap = core::safe_get_node_voltage(solution, overlap_gate_node());
    const auto caps = core_.compute_capacitances(v_overlap, vd, vs, vb, op.vth, temperature_);
    TerminalAdmittance y{};
    if (params_.uses_terminal_charges()) {
        BSIM4ChargeJacobian dq;
        core_.intrinsic_charges(voltage, temperature_, theta0vb0_, &dq);
        for (size_t i = 0; i < dq.size(); ++i) {
            for (size_t j = 0; j < dq[i].size(); ++j) y[i][j] = {0.0, omega * dq[i][j]};
        }
    }

    enum { gate, drain, source, bulk, electrode };
    auto branch = [&](int p, int n, Complex admittance) {
        y[p][p] += admittance;
        y[n][n] += admittance;
        y[p][n] -= admittance;
        y[n][p] -= admittance;
    };
    const Real scale = params_.m * params_.mult_i;
    const Real gbd = drain_diode_.evaluate(Traits::voltage_sign * (vb - vd)).second;
    const Real gbs = source_diode_.evaluate(Traits::voltage_sign * (vb - vs)).second;
    const int overlap = overlap_gate_node() == gate_ ? gate : electrode;
    branch(overlap, source, {0.0, omega * caps.cgs});
    branch(overlap, drain, {0.0, omega * caps.cgd});
    branch(overlap, bulk, {0.0, omega * caps.cgb});
    branch(bulk, drain, {scale * (gbd + junction_gmin_), omega * caps.cbd});
    branch(bulk, source, {scale * (gbs + junction_gmin_), omega * caps.cbs});

    auto current = [&](int from, int to, Real gm, Real gds, Real gmb) {
        const BSIM4Terminals slopes = {gm, gds, -(gm + gds + gmb), gmb};
        for (size_t j = 0; j < slopes.size(); ++j) {
            y[from][j] += slopes[j];
            y[to][j] -= slopes[j];
        }
    };
    current(drain, source, op.gm, op.gds, op.gmb);
    current(drain, bulk, op.gidl.gm, op.gidl.gds, op.gidl.gmb);
    current(source, bulk, op.gisl.gm, op.gisl.gds, op.gisl.gmb);
    current(gate, source, op.gate_source.gm, op.gate_source.gds, op.gate_source.gmb);
    current(gate, drain, op.gate_drain.gm, op.gate_drain.gds, op.gate_drain.gmb);
    current(gate, bulk, op.gate_bulk.gm, op.gate_bulk.gds, op.gate_bulk.gmb);
    if (gate_electrode_) {
        const Real ve = core::safe_get_node_voltage(solution, *gate_electrode_);
        const auto slopes = input_current_slopes(op, ve - vg);
        for (size_t j = 0; j < slopes.size(); ++j) {
            y[electrode][j] += slopes[j];
            y[gate][j] -= slopes[j];
        }
    }
    return y;
}

template<Polarity P>
void MOSFET_BSIM4<P>::stamp_ac(ComplexMNASystem& mna, Real omega, const DenseVector& dc_solution) const {
    const auto y = terminal_admittance(omega, dc_solution);
    const auto nodes = admittance_nodes();
    for (size_t i = 0; i < nodes.size(); ++i) {
        if (nodes[i] == NODE_GND) continue;
        for (size_t j = 0; j < nodes.size(); ++j) {
            if (nodes[j] != NODE_GND) mna.Y.add_entry(nodes[i] - 1, nodes[j] - 1, y[i][j]);
        }
    }
}

//==============================================================================
// State Management
//==============================================================================

template<Polarity P>
void MOSFET_BSIM4<P>::accept_solution(const DenseVector& node_voltages) {
    Real vg = (gate_ != NODE_GND) ? node_voltages[gate_] : 0.0;
    Real vd = (drain_ != NODE_GND) ? node_voltages[drain_] : 0.0;
    Real vs = (source_ != NODE_GND) ? node_voltages[source_] : 0.0;
    Real vb = (bulk_ != NODE_GND) ? node_voltages[bulk_] : 0.0;

    const auto op = core_.evaluate(vg, vd, vs, vb, temperature_, theta0vb0_);
    const Real v_overlap = core::accepted_node_voltage(node_voltages, overlap_gate_node());
    const auto caps = core_.compute_capacitances(v_overlap, vd, vs, vb, op.vth, temperature_);
    const auto branches = capacitive_branches(caps, v_overlap, vd, vs, vb);
    auto& h = history_;
    const auto* tr = cap_tr_bdf2_ ? &*cap_tr_bdf2_ : nullptr;
    const auto* bdf = cap_bdf_ ? &*cap_bdf_ : nullptr;
    auto accept = [&](auto& samples, Real& current, Real value, Real capacitance) {
        if (cap_dt_ > 0.0) {
            samples.accept_step(value, capacitance, current, cap_method_, cap_dt_, bdf, tr);
        } else {
            samples.initialize(value);
            current = 0.0;
        }
    };
    for (std::size_t k = 0; k < branches.size(); ++k) {
        const auto& branch = branches[k];
        accept(h.branch_samples[k], h.branch_i[k], branch.sample(), branch.scale());
        h.branch_q[k] = branch.charge();
    }

    if (params_.uses_terminal_charges()) {
        const auto q = core_.intrinsic_charges({vg, vd, vs, vb}, temperature_, theta0vb0_);
        for (std::size_t i = 0; i < q.size(); ++i) accept(h.intrinsic_q[i], h.intrinsic_i[i], q[i], 1.0);
    }

    cap_dt_ = 0.0;
}

template<Polarity P>
void MOSFET_BSIM4<P>::reset_state() {
    history_ = {};
    saved_history_ = {};
    last_evaluation_.reset();
    saved_last_evaluation_.reset();
    limited_in_last_stamp_ = false;
    cap_dt_ = 0.0;
    cap_method_ = IntegrationMethod::BACKWARD_EULER;
    cap_bdf_.reset();
    cap_tr_bdf2_.reset();
}

//==============================================================================
// Physical LTE Estimation
//==============================================================================

template<Polarity P>
Real MOSFET_BSIM4<P>::get_physical_lte(Real chgtol, const DenseVector& node_voltages) const {
    if (!is_dynamic()) {
        return 0.0;
    }

    const Real vg = core::accepted_node_voltage(node_voltages, gate_);
    const Real vd = core::accepted_node_voltage(node_voltages, drain_);
    const Real vs = core::accepted_node_voltage(node_voltages, source_);
    const Real vb = core::accepted_node_voltage(node_voltages, bulk_);
    const auto& start = cap_dt_ > 0 && cap_tr_bdf2_ && cap_tr_bdf2_->stage == 2
                            ? saved_history_ : history_;

    const BSIM4OperatingPoint op = core_.evaluate(vg, vd, vs, vb, temperature_, theta0vb0_);
    const Real v_overlap = core::accepted_node_voltage(node_voltages, overlap_gate_node());
    const BSIM4Capacitances caps = core_.compute_capacitances(v_overlap, vd, vs, vb, op.vth, temperature_);

    Real total_lte_sq = 0.0;

    const auto branches = capacitive_branches(caps, v_overlap, vd, vs, vb);
    for (std::size_t k = 0; k < branches.size(); ++k) {
        const auto& branch = branches[k];
        if (branch.capacitance <= 0.0 && !branch.nonlinear_charge) continue;
        const Real prev = start.branch_q[k];
        const Real q = branch.charge();
        const Real error = (q - prev) / (chgtol + std::max(std::abs(prev), std::abs(q)));
        total_lte_sq += error * error;
    }

    if (params_.uses_terminal_charges()) {
        const auto q = core_.intrinsic_charges({vg, vd, vs, vb}, temperature_, theta0vb0_);
        for (int i = 0; i < 4; ++i) {
            const Real prev = start.intrinsic_q[i].latest();
            const Real error = (q[i] - prev) / (chgtol + std::max(std::abs(prev), std::abs(q[i])));
            total_lte_sq += error * error;
        }
    }
    return std::sqrt(total_lte_sq);
}

//==============================================================================
// BSIM4.8.3 DC Model - Threshold Voltage
//==============================================================================

template<Polarity P>
void MOSFET_BSIM4<P>::compute_effective_dimensions(Real& weff, Real& leff) const {
    weff = std::max(params_.nf, 1.0) * core_.dimensions().width;
    leff = core_.dimensions().length;
}

template<Polarity P>
Real MOSFET_BSIM4<P>::compute_threshold_voltage(Real vds, Real vbs) const {
    const Real Vt = bsim4_thermal_voltage(temperature_);

    const Real phi_s = 2.0 * Vt * 17.0;

    Real sqrt_term = 0.0;
    if (phi_s - vbs > 0.0) {
        sqrt_term = std::sqrt(phi_s - vbs) - std::sqrt(phi_s);
    } else {
        sqrt_term = -std::sqrt(phi_s);
    }
    Real vth_body = params_.k1 * sqrt_term + params_.k2 * vbs;

    Real weff, leff;
    compute_effective_dimensions(weff, leff);

    Real dvth_sce = 0.0;
    if (params_.dvt0 > 0.0 && params_.dvt1 > 0.0) {
        const Real epsilon_si = kBsim4EpsSi;
        const Real epsilon_ox = 3.9 * kBsim4Eps0;
        Real lt = std::sqrt(epsilon_si * params_.toxe / epsilon_ox);

        Real theta_sce = params_.dvt0 / (1.0 + params_.dvt2 * vbs);
        dvth_sce = -theta_sce * phi_s * std::exp(-params_.dvt1 * leff / lt);
    }

    Real dvth_dibl = 0.0;
    if (vds > 0.0) {
        Real eta_eff = params_.dibl_coefficient(temperature_) * (1.0 - params_.dsub * leff);
        dvth_dibl = -eta_eff * vds;
    }

    Real dvth_wpe = 0.0;
    if (params_.k3 > 0.0 && params_.w0 > 0.0 && weff < params_.w0) {
        dvth_wpe = params_.k3 * (params_.w0 / weff - 1.0);
    }

    Real delta_temp = temperature_ - params_.tnom;
    Real dvth_temp = params_.kt1 * delta_temp + params_.kt2 * vbs * delta_temp;

    Real vth = params_.vth0 + vth_body + dvth_sce + dvth_dibl + dvth_wpe + dvth_temp;

    spdlog::trace("{}: Vth calculation: VTH0={:.4f}V, Body={:.4f}V, SCE={:.4f}V, "
                  "DIBL={:.4f}V, WPE={:.4f}V, Temp={:.4f}V → Vth={:.4f}V",
                  name_, params_.vth0, vth_body, dvth_sce, dvth_dibl, dvth_wpe, dvth_temp, vth);

    return vth;
}

//==============================================================================
// BSIM4.8.3 DC Model - Drain Current
//==============================================================================

template<Polarity P>
Real MOSFET_BSIM4<P>::compute_mobility(Real vgs, Real vth, Real /*weff*/, Real /*leff*/) const {
    Real vgs_eff = vgs - vth;
    if (vgs_eff <= 0.0) {
        return params_.u0;
    }

    Real delta_temp = temperature_ - params_.tnom;
    Real temp_ratio = temperature_ / params_.tnom;
    Real mu0_temp = params_.u0 * std::pow(temp_ratio, params_.ute);

    Real ua_temp, ub_temp, uc_temp;
    if (params_.uses_nondefault_temperature_model()) {
        const auto coefficients = params_.mobility_coefficients(temperature_);
        ua_temp = coefficients[0];
        ub_temp = coefficients[1];
        uc_temp = coefficients[2];
    } else {
        ua_temp = params_.ua + params_.ua1 * delta_temp;
        ub_temp = params_.ub + params_.ub1 * delta_temp;
        uc_temp = params_.uc + params_.uc1 * delta_temp;
    }

    Real e_eff = vgs_eff / params_.toxe;

    Real denom = 1.0 + ua_temp * e_eff + ub_temp * e_eff * e_eff;
    Real mu_eff = mu0_temp / denom;

    if (uc_temp > 0.0) {
        mu_eff *= (1.0 - uc_temp * vgs_eff / params_.vth0);
        if (mu_eff < mu0_temp * 0.1) {
            mu_eff = mu0_temp * 0.1;
        }
    }

    spdlog::trace("{}: Mobility: μ0={:.3e}, μ0(T)={:.3e}, Eeff={:.3e}V/m, μeff={:.3e}m²/V·s",
                  name_, params_.u0, mu0_temp, e_eff, mu_eff);

    return mu_eff;
}

template<Polarity P>
Real MOSFET_BSIM4<P>::compute_drain_current(Real vgs, Real vds, Real /*vbs*/, Real vth) const {
    const Real Vt = bsim4_thermal_voltage(temperature_);

    Real weff, leff;
    compute_effective_dimensions(weff, leff);

    Real vgs_eff = vgs - vth;

    // Subthreshold region
    if (vgs_eff < 0.0) {
        Real n = params_.subthreshold_factor(temperature_);
        if (n < 1.0) n = 1.0;

        const Real voff = params_.current_overdrive_offset(temperature_, leff);
        Real arg = (vgs_eff - voff) / (n * Vt);

        if (arg > 20.0) arg = 20.0;
        if (arg < -20.0) arg = -20.0;

        const Real epsilon_ox = 3.9 * kBsim4Eps0;
        Real cox = epsilon_ox / params_.toxe;
        Real i0 = 2.0 * n * Vt * Vt * cox * weff / leff;

        Real ids_sub = i0 * std::exp(arg);

        Real vds_eff = vds;
        if (vds_eff > 2.0 * n * Vt) {
            vds_eff = 2.0 * n * Vt;
        }
        ids_sub *= (1.0 - std::exp(-vds_eff / (n * Vt)));

        spdlog::trace("{}: Subthreshold: Vgs_eff={:.4f}V, Ids={:.3e}A", name_, vgs_eff, ids_sub);

        return ids_sub;
    }

    // Strong inversion
    Real mu_eff = compute_mobility(vgs, vth, weff, leff);

    const Real epsilon_ox = 3.9 * kBsim4Eps0;
    Real cox = epsilon_ox / params_.toxe;
    Real beta = mu_eff * cox * weff / leff;

    Real delta_temp = temperature_ - params_.tnom;
    Real vsat_temp = params_.uses_nondefault_temperature_model()
                         ? params_.saturation_velocity(temperature_) : params_.vsat - params_.at * delta_temp;
    if (vsat_temp < 0.0) vsat_temp = 0.0;

    Real vdsat = vgs_eff;
    if (vsat_temp > 0.0) {
        Real vsat_l = leff * vsat_temp / mu_eff;
        if (vsat_l > 0.0) {
            vdsat = vgs_eff / (1.0 + vgs_eff / vsat_l);
        }
    }

    if (vdsat < 0.0) vdsat = 0.0;

    Real ids = 0.0;

    if (vds < vdsat) {
        ids = beta * (vgs_eff * vds - 0.5 * vds * vds);
        spdlog::trace("{}: Linear: Vgs_eff={:.4f}V, Vds={:.4f}V, Vdsat={:.4f}V, Ids={:.3e}A",
                      name_, vgs_eff, vds, vdsat, ids);
    } else {
        ids = 0.5 * beta * vdsat * vdsat;

        if (params_.pclm > 0.0 && leff > 0.0) {
            Real lambda = params_.pclm / leff;
            Real clm_factor = 1.0 + lambda * (vds - vdsat);
            if (clm_factor < 0.0) clm_factor = 0.0;
            ids *= clm_factor;
        }

        spdlog::trace("{}: Saturation: Vgs_eff={:.4f}V, Vds={:.4f}V, Vdsat={:.4f}V, Ids={:.3e}A",
                      name_, vgs_eff, vds, vdsat, ids);
    }

    if (ids < 0.0) ids = 0.0;

    return ids;
}

//==============================================================================
// Capacitance Models
//==============================================================================

template<Polarity P>
void MOSFET_BSIM4<P>::compute_gate_capacitances(Real vgs, Real vds, Real vbs, Real vth,
                                                  Real& cgs, Real& cgd, Real& cgb) const {
    // Use BSIM4Core for gate capacitances
    Real vg = vgs;  // Simplified: assume vs = 0
    Real vd = vds;
    Real vs = 0.0;
    Real vb = vbs;

    const BSIM4Capacitances caps = core_.compute_capacitances(vg, vd, vs, vb, vth, temperature_);
    cgs = caps.cgs;
    cgd = caps.cgd;
    cgb = caps.cgb;
}

template<Polarity P>
void MOSFET_BSIM4<P>::compute_junction_capacitances(Real vbs, Real vbd,
                                                      Real& cbd, Real& cbs) const {
    // Use BSIM4Core for junction capacitances
    Real vg = 0.0;
    Real vd = -vbd;  // vbd = vb - vd → vd = vb - vbd
    Real vs = -vbs;  // vbs = vb - vs → vs = vb - vbs
    Real vb = 0.0;

    const BSIM4Capacitances caps = core_.compute_capacitances(vg, vd, vs, vb, 0.0, temperature_);
    cbd = caps.cbd;
    cbs = caps.cbs;
}

//==============================================================================
// Noise Analysis
//==============================================================================

template<Polarity P>
std::vector<NoiseSource> MOSFET_BSIM4<P>::get_noise_sources(const DenseVector& dc_solution,
                                                              Real frequency) const {
    std::vector<NoiseSource> sources;

    const auto voltage = terminal_voltages(dc_solution);
    const auto [vg, vd, vs, vb] = voltage;
    const auto op = core_.evaluate_noise(vg, vd, vs, vb, temperature_, theta0vb0_);
    if (op.thermal_conductance > 0.0) {
        const Real density = core::thermal_noise_current_sq(op.thermal_conductance, 1.0, temperature_);
        sources.push_back({name_ + "_thermal", drain_, source_, density, true});
    }

    // The shot noise of the tunnelling through the gate oxide (b4noi.c)
    for (const auto& [suffix, node, current] : {std::tuple{"_gate_source", source_, op.gate_source},
                                                {"_gate_drain", drain_, op.gate_drain},
                                                {"_gate_bulk", bulk_, op.gate_bulk}}) {
        if (current != 0.0) {
            sources.push_back({name_ + suffix, gate_, node, core::shot_noise_current_sq(current), true});
        }
    }

    if (op.induced_noise_conductance > 0.0) {
        // Mode 2 pairs a fraction of the intrinsic drain current with a
        // gate current in quadrature. Both return through the channel source.
        const bool reverse = Traits::voltage_sign * (vd - vs) < 0.0;
        const Real wt = (2.0 * std::numbers::pi * frequency) * op.gate_noise_time;
        const Complex gate_weight{0.0, std::isinf(wt) ? 1.0 : wt / std::hypot(1.0, wt)};
        const Real drain_weight = op.gate_noise_correlation;
        const Real density = core::thermal_noise_current_sq(op.induced_noise_conductance, 1.0, temperature_);
        NoiseSource induced{name_ + "_induced_gate", NODE_GND, NODE_GND, density, true};
        induced.terminal_weights = {{reverse ? source_ : drain_, drain_weight}, {gate_, gate_weight},
                                    {reverse ? drain_ : source_, -drain_weight - gate_weight}};
        sources.push_back(std::move(induced));
    }

    if (op.source_noise_resistance > 0.0) {
        // A voltage in series with an intrinsic terminal drives all four
        // terminal currents through its column of the device admittance.
        const auto y = terminal_admittance(2.0 * std::numbers::pi * frequency, dc_solution);
        const auto nodes = admittance_nodes();
        const size_t channel_source = Traits::voltage_sign * (vd - vs) < 0.0 ? 1 : 2;
        constexpr Real boltzmann = 1.380649e-23;  // J/K
        const Real density = 4.0 * boltzmann * temperature_ * op.source_noise_resistance;
        NoiseSource partition{name_ + "_source_partition", NODE_GND, NODE_GND, density, false};
        for (size_t i = 0; i < nodes.size(); ++i) {
            partition.terminal_weights.emplace_back(nodes[i], y[i][channel_source]);
        }
        sources.push_back(std::move(partition));
    }

    if (op.unified_flicker_power > 0.0 && frequency > 0.0) {
        const Real density = op.unified_flicker_power / std::pow(frequency, params_.ef);
        sources.push_back({name_ + "_flicker", drain_, source_, density, true});
    }
    if (params_.fnoimod == 0 && params_.kf > 0.0 && params_.mult_fn > 0.0 && frequency > 0.0) {
        // BSIM4 10.1. The channel current includes every finger of one
        // device. ngspice-47 scales the spectrum by both the current and
        // flicker multipliers after evaluating the unscaled channel current.
        const Real current_scale = params_.parallel_copies() * params_.channel_current_factor();
        Real current = std::abs(op.ids) / current_scale;
        // A negative exponent at zero current is singular. ngspice-47
        // bounds the current used for the power at 1e-38 A.
        if (params_.af < 0.0) current = std::max(current, 1e-38);
        const Real coxe = params_.epsrox * kBsim4Eps0 / params_.toxe;
        const Real length = core_.dimensions().length;
        const Real spectrum = core::flicker_noise_simple_sq(current, params_.kf, params_.af, params_.ef, frequency);
        const Real density = current_scale * params_.mult_fn * spectrum / (coxe * length * length);
        if (density > 0.0) sources.push_back({name_ + "_flicker", drain_, source_, density, true});
    }

    return sources;
}

//==============================================================================
// Explicit Template Instantiations
//==============================================================================

template class MOSFET_BSIM4<Polarity::N>;
template class MOSFET_BSIM4<Polarity::P>;

} // namespace kirimaspice::devices
