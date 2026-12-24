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
    params_.compute_derived_params();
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
    params_.saturation_velocity(temp_kelvin);
    params_.low_field_mobility(temp_kelvin);
    auto junction = [&](bool source) {
        const auto diode = params_.junction_diode(source, temp_kelvin);
        for (std::size_t i = 0; i < diode.trap_count; ++i) diode.traps[i].check_temperature();
        return diode;
    };
    const auto drain = junction(false);
    source_diode_ = junction(true);
    drain_diode_ = drain;
    temperature_ = temp_kelvin;
    core_.prepare(temp_kelvin);
    last_point_.reset();
    last_charges_.reset();

    spdlog::debug("{} {}: temperature set to {:.2f} K", polarity_name(), name(), temp_kelvin);
}

template<Polarity P>
const BSIM4OperatingPoint& MOSFET_BSIM4<P>::operating_point(const BSIM4Terminals& v) const {
    return last_point_.at(v, [&] { return core_.evaluate(v[0], v[1], v[2], v[3], temperature_, theta0vb0_); });
}

template<Polarity P>
auto MOSFET_BSIM4<P>::charges(const BSIM4Terminals& v, Real overlap_gate) const -> const Charges& {
    return last_charges_.at({v[0], v[1], v[2], v[3], overlap_gate}, [&] {
        Charges at_bias;
        // Only the Meyer capacitances take the threshold voltage
        const bool terminal_charges = params_.uses_terminal_charges();
        const Real vth = terminal_charges ? 0.0 : operating_point(v).vth;
        at_bias.branches = core_.compute_capacitances(overlap_gate, v[1], v[2], v[3], vth, temperature_);
        if (terminal_charges) {
            at_bias.terminal = core_.intrinsic_charges(v, temperature_, theta0vb0_, &at_bias.slopes);
        }
        return at_bias;
    });
}

//==============================================================================
// DC Analysis
//==============================================================================

template<Polarity P>
void MOSFET_BSIM4<P>::add_gmin(System& system) const {
    const Real g = junction_gmin_ * params_.m * params_.mult_i;
    device_utils::stamp_conductance_ds(system.G, kBulk, kDrain, g);
    device_utils::stamp_conductance_ds(system.G, kBulk, kSource, g);
}

template<Polarity P>
void MOSFET_BSIM4<P>::stamp_gmin(MNASystem& mna, const DenseVector&) const {
    System system;
    add_gmin(system);
    system.stamp(mna, terminal_nodes());
}

template<Polarity P>
void MOSFET_BSIM4<P>::stamp_dc_linear(MNASystem& mna, const DenseVector& node_voltages) const {
    System system;
    add_gmin(system);
    add_currents(system, node_voltages);
    system.stamp(mna, terminal_nodes());
}

template<Polarity P>
void MOSFET_BSIM4<P>::stamp_dc_nonlinear(MNASystem& mna, const DenseVector& node_voltages) const {
    System system;
    add_currents(system, node_voltages);
    system.stamp(mna, terminal_nodes());
}

template<Polarity P>
void MOSFET_BSIM4<P>::add_currents(System& system, const DenseVector& node_voltages) const {
    const auto [vg, vd, vs, vb] = terminal_voltages(node_voltages);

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
    const BSIM4OperatingPoint& op = operating_point(
        limited_in_last_stamp_ ? BSIM4Terminals{vs + vgs, vs + vds, vs, vb} : BSIM4Terminals{vg, vd, vs, vb});
    last_evaluation_ = std::isfinite(op.vth)
        ? std::optional(core::FetEvaluation{at, Traits::voltage_sign * op.vth}) : std::nullopt;

    if (gate_electrode_) {
        const Real drop = core::safe_get_node_voltage(node_voltages, *gate_electrode_) - vg;
        const auto slopes = input_current_slopes(op, drop);
        for (std::size_t j = 0; j < slopes.size(); ++j) {
            system.G.add_entry(kElectrode, j, slopes[j]);
            system.G.add_entry(kGate, j, -slopes[j]);
        }
        const auto [dg, dd, db] = op.d_input_conductance;
        const Real correction = drop * (dg * vgs + dd * vds + db * vbs);
        system.b[kElectrode] += correction;
        system.b[kGate] -= correction;
    }

    const Real scale = params_.m * params_.mult_i;
    auto stamp_diode = [&](const BSIM4JunctionDiode& diode, Terminal diffusion, Real forward) {
        if (!diode.active()) return;
        const auto [current, slope] = diode.evaluate(forward);
        device_utils::stamp_conductance_ds(system.G, kBulk, diffusion, scale * slope);
        const Real offset = Traits::current_sign * scale * (current - slope * forward);
        system.b[kBulk] -= offset;
        system.b[diffusion] += offset;
    };
    stamp_diode(drain_diode_, kDrain, Traits::voltage_sign * (vb - vd));
    stamp_diode(source_diode_, kSource, Traits::voltage_sign * (vb - vs));

    // A current from one terminal to another as a function of Vgs, Vds and
    // Vbs: Newton's linearization at the voltages the model was evaluated at
    auto stamp_current = [&](Terminal from, Terminal to, Real current, Real gm, Real gds, Real gmb) {
        for (Real* x : {&current, &gm, &gds, &gmb}) {
            if (!std::isfinite(*x)) *x = 0.0;
        }
        const BSIM4Terminals slopes{gm, gds, -(gm + gds + gmb), gmb};
        for (std::size_t j = 0; j < slopes.size(); ++j) {
            system.G.add_entry(from, j, slopes[j]);
            system.G.add_entry(to, j, -slopes[j]);
        }
        const Real norton = current - gm * vgs - gds * vds - gmb * vbs;
        system.b[from] -= norton;
        system.b[to] += norton;
    };
    stamp_current(kDrain, kSource, op.ids, op.gm, op.gds, op.gmb);
    for (const auto& [from, to, leakage] : {std::tuple{kDrain, kBulk, op.gidl}, {kSource, kBulk, op.gisl},
                                            {kDrain, kBulk, op.drain_impact}, {kSource, kBulk, op.source_impact},
                                            {kGate, kSource, op.gate_source}, {kGate, kDrain, op.gate_drain},
                                            {kGate, kBulk, op.gate_bulk}}) {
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
    System system;
    add_gmin(system);
    add_currents(system, node_voltages);

    const auto v = terminal_voltages(node_voltages);
    const auto [vg, vd, vs, vb] = v;
    const Real v_overlap = core::safe_get_node_voltage(node_voltages, overlap_gate_node());
    const Charges& at_bias = charges(v, v_overlap);

    // The companion of each capacitance (device_utils::capacitor_companion),
    // the current g v + i_eq from the first terminal to the second
    cap_dt_ = timestep;
    cap_method_ = method;
    cap_bdf_ = bdf_coef ? std::optional<BDFCoefficients>(*bdf_coef) : std::nullopt;
    cap_tr_bdf2_ = tr_bdf2_coef ? std::optional<TR_BDF2_Coefficients>(*tr_bdf2_coef) : std::nullopt;
    const auto branches = capacitive_branches(at_bias.branches, v_overlap, vd, vs, vb);
    const Terminal overlap = overlap_gate_node() == gate_ ? kGate : kElectrode;
    const Terminal positive[] = {overlap, overlap, overlap, kBulk, kBulk};
    const Terminal negative[] = {kSource, kDrain, kBulk, kDrain, kSource};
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
        device_utils::stamp_capacitor_companion(system, positive[k], negative[k], cc.g, cc.i_eq, 1.0);
    }

    if (params_.uses_terminal_charges()) {
        const auto& q = at_bias.terminal;
        const auto& dq = at_bias.slopes;
        for (std::size_t i = 0; i < q.size(); ++i) {
            // Apply the integration rule to Qi itself. Its Newton slope is
            // the present-time coefficient times the full row dQi/dV.
            const auto cc = h.intrinsic_q[i].companion(method, 1.0, timestep, h.intrinsic_i[i],
                                                      bdf_coef, tr_bdf2_coef);
            Real current = cc.g * q[i] + cc.i_eq;
            for (std::size_t j = 0; j < v.size(); ++j) {
                const Real g = cc.g * dq[i][j];
                system.G.add_entry(i, j, g);
                current -= g * v[j];
            }
            system.b[i] -= current;
        }
    }
    system.stamp(mna, terminal_nodes());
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
std::array<NodeId, 5> MOSFET_BSIM4<P>::terminal_nodes() const {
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

    constexpr auto gate = kGate, drain = kDrain, source = kSource, bulk = kBulk, electrode = kElectrode;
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
    current(drain, bulk, op.drain_impact.gm, op.drain_impact.gds, op.drain_impact.gmb);
    current(source, bulk, op.source_impact.gm, op.source_impact.gds, op.source_impact.gmb);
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
    const auto nodes = terminal_nodes();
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

    const Real v_overlap = core::accepted_node_voltage(node_voltages, overlap_gate_node());
    const Charges& at_bias = charges({vg, vd, vs, vb}, v_overlap);
    const auto branches = capacitive_branches(at_bias.branches, v_overlap, vd, vs, vb);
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
        const auto& q = at_bias.terminal;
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
void MOSFET_BSIM4<P>::append_charges(const DenseVector& node_voltages, std::vector<Real>& charges) const {
    const Real vg = core::accepted_node_voltage(node_voltages, gate_);
    const Real vd = core::accepted_node_voltage(node_voltages, drain_);
    const Real vs = core::accepted_node_voltage(node_voltages, source_);
    const Real vb = core::accepted_node_voltage(node_voltages, bulk_);
    const Real v_overlap = core::accepted_node_voltage(node_voltages, overlap_gate_node());

    const Charges& at_bias = this->charges({vg, vd, vs, vb}, v_overlap);
    for (const auto& branch : capacitive_branches(at_bias.branches, v_overlap, vd, vs, vb)) {
        charges.push_back(branch.charge());
    }
    if (params_.uses_terminal_charges()) {
        charges.insert(charges.end(), at_bias.terminal.begin(), at_bias.terminal.end());
    }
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
        const auto nodes = terminal_nodes();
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
