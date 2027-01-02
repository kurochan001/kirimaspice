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
#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <tuple>

namespace kirimaspice::devices {
namespace {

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
                               const BSIM4Params& params, std::optional<NodeId> gate_electrode,
                               std::optional<JunctionBodies> junction_bodies)
    : Device(id, name, device_type),
      nodes_({drain, gate, source, bulk}),
      drain_(drain), gate_(gate), source_(source), bulk_(bulk), gate_electrode_(gate_electrode),
      junction_bodies_(junction_bodies),
      params_(params),
      core_(params_, P == Polarity::P) {
    if (gate_electrode_) nodes_.push_back(*gate_electrode_);
    if (junction_bodies_) nodes_.insert(nodes_.end(), {junction_bodies_->drain, junction_bodies_->source});
    // The derived parameters (Xdep0, factor1, ...) are computed here, as the
    // core computes its own, so that the device does not depend on whether
    // its caller computed them (subcircuit expansion did not). TYPE is the
    // polarity, as in the core.
    params_.type = (P == Polarity::P) ? -1.0 : 1.0;
    params_.compute_derived_params();
    set_junctions(params_.junction_diode(false, temperature_), params_.junction_diode(true, temperature_));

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
    const auto drain = junction(false), source = junction(true);
    temperature_ = temp_kelvin;
    set_junctions(drain, source);
    core_.prepare(temp_kelvin);
    last_point_.reset();
    last_charges_.reset();
    last_junctions_.reset();
    evaluated_at_.reset();

    spdlog::debug("{} {}: temperature set to {:.2f} K", polarity_name(), name(), temp_kelvin);
}

template<Polarity P>
void MOSFET_BSIM4<P>::set_junctions(const BSIM4JunctionDiode& drain, const BSIM4JunctionDiode& source) {
    drain_diode_ = drain;
    source_diode_ = source;
    // The channel below threshold grows at most by the factor e in a thermal
    // voltage
    steepest_ = std::min({core::compute_thermal_voltage(temperature_), drain.steepest(), source.steepest()});
}

template<Polarity P>
const BSIM4OperatingPoint& MOSFET_BSIM4<P>::operating_point(const BSIM4Terminals& v) const {
    return last_point_.at(v, [&] { return core_.evaluate(v[0], v[1], v[2], v[3], temperature_, theta0vb0_); });
}

template<Polarity P>
auto MOSFET_BSIM4<P>::evaluation_point(const Voltages& v) const -> const Voltages& {
    // The delayed charge of the channel and Meyer's capacitances read the
    // evaluation at the voltages themselves
    if (!evaluated_at_ || params_.trnqsmod == 1 || !params_.uses_terminal_charges()) return v;
    const Voltages& last = *evaluated_at_;
    const Real reach = tangent_reach_.step(steepest_);
    const Real shift = v.intrinsic[kSource] - last.intrinsic[kSource];
    const auto near = [&](Real now, Real then) { return std::abs(now - then - shift) <= reach; };
    const bool all = near(v.intrinsic[kGate], last.intrinsic[kGate]) && near(v.intrinsic[kDrain], last.intrinsic[kDrain]) &&
                     near(v.intrinsic[kBulk], last.intrinsic[kBulk]) && near(v.overlap_gate, last.overlap_gate) &&
                     near(v.drain_body, last.drain_body) && near(v.source_body, last.source_body);
    return all ? last : v;
}

template<Polarity P>
auto MOSFET_BSIM4<P>::evaluated_charges(const Voltages& at) const -> const Evaluation& {
    return last_charges_.at(at, [&] {
        const auto& v = at.intrinsic;
        Evaluation q;
        // Only the Meyer capacitances take the threshold voltage
        const bool terminal_charges = params_.uses_terminal_charges();
        const Real vth = terminal_charges ? 0.0 : operating_point(v).vth;
        q.branches = core_.compute_capacitances(at.overlap_gate, v[1], v[2], v[3], vth, temperature_,
                                                at.drain_body, at.source_body);
        if (terminal_charges) {
            q.terminal = core_.intrinsic_charges(v, temperature_, theta0vb0_, &q.slopes, last_point_.known(v));
        }
        return q;
    });
}

template<Polarity P>
auto MOSFET_BSIM4<P>::charges(const Voltages& v) const -> Charges {
    const Voltages& at = evaluation_point(v);
    const Evaluation& there = evaluated_charges(at);
    Charges q{capacitive_branches(there.branches, at, v), there.terminal, there.slopes};
    if (&at != &v && params_.uses_terminal_charges()) {
        const Real shift = v.intrinsic[kSource] - at.intrinsic[kSource];
        for (const auto j : {kGate, kDrain, kBulk}) {
            const Real step = v.intrinsic[j] - at.intrinsic[j] - shift;
            for (std::size_t i = 0; i < q.terminal.size(); ++i) q.terminal[i] += there.slopes[i][j] * step;
        }
    }
    return q;
}

template<Polarity P>
auto MOSFET_BSIM4<P>::junction_currents(const Voltages& v) const -> const JunctionCurrents& {
    const std::array<Real, 2> forward{Traits::voltage_sign * (v.drain_body - v.intrinsic[kDrain]),
                                      Traits::voltage_sign * (v.source_body - v.intrinsic[kSource])};
    return last_junctions_.at(forward, [&] {
        return JunctionCurrents{drain_diode_.evaluate(forward[0]), source_diode_.evaluate(forward[1])};
    });
}

//==============================================================================
// DC Analysis
//==============================================================================

template<Polarity P>
void MOSFET_BSIM4<P>::add_gmin(System& system) const {
    const Real g = junction_gmin_ * params_.m * params_.mult_i;
    device_utils::stamp_conductance_ds(system.G, junction_body(false), kDrain, g);
    device_utils::stamp_conductance_ds(system.G, junction_body(true), kSource, g);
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
    add_currents(system, node_voltages, Analysis::DC);
    system.stamp(mna, terminal_nodes());
}

template<Polarity P>
void MOSFET_BSIM4<P>::stamp_dc_nonlinear(MNASystem& mna, const DenseVector& node_voltages) const {
    System system;
    add_currents(system, node_voltages, Analysis::DC);
    system.stamp(mna, terminal_nodes());
}

template<Polarity P>
void MOSFET_BSIM4<P>::add_currents(System& system, const DenseVector& node_voltages, Analysis analysis) const {
    const Voltages at_terminals = voltages_of(node_voltages);
    const auto [vg, vd, vs, vb] = at_terminals.intrinsic;

    // The channel is evaluated and linearized at voltages whose steps from
    // the last evaluation are limited; at convergence they equal the iterate,
    // or are so near that its tangent holds there (evaluation_point)
    Real vgs = vg - vs;
    Real vds = vd - vs;
    const core::FetVoltages iterate{Traits::voltage_sign * vgs, Traits::voltage_sign * vds};
    core::FetVoltages at = iterate;
    if (enable_voltage_limiting_ && last_evaluation_) {
        at = core::limit_fet_steps(iterate, last_evaluation_->voltages, last_evaluation_->vth);
    }
    limited_in_last_stamp_ = at != iterate;
    const bool tangent = analysis == Analysis::TRANSIENT && !limited_in_last_stamp_;
    Voltages where = tangent ? evaluation_point(at_terminals) : at_terminals;
    const JunctionCurrents& junctions = junction_currents(where);
    const Real drain_forward = where.drain_body - where.intrinsic[kDrain];
    const Real source_forward = where.source_body - where.intrinsic[kSource];
    evaluated_at_ = where;
    if (limited_in_last_stamp_) {
        // The steps of the junctions are not limited, so that no one point
        // has the whole device
        evaluated_at_.reset();
        where.intrinsic[kGate] = vs + Traits::voltage_sign * at.vgs;
        where.intrinsic[kDrain] = vs + Traits::voltage_sign * at.vds;
    }
    const BSIM4OperatingPoint& op = operating_point(where.intrinsic);
    vgs = where.intrinsic[kGate] - where.intrinsic[kSource];
    vds = where.intrinsic[kDrain] - where.intrinsic[kSource];
    const Real vbs = where.intrinsic[kBulk] - where.intrinsic[kSource];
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
    auto stamp_diode = [&](bool source, Terminal diffusion, Real voltage) {
        if (!(source ? source_diode_ : drain_diode_).active()) return;
        const Terminal body = junction_body(source);
        const auto [current, slope] = junctions[source];
        device_utils::stamp_conductance_ds(system.G, body, diffusion, scale * slope);
        const Real offset = scale * (Traits::current_sign * current - slope * voltage);
        system.b[body] -= offset;
        system.b[diffusion] += offset;
    };
    stamp_diode(false, kDrain, drain_forward);
    stamp_diode(true, kSource, source_forward);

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
    add_currents(system, node_voltages, Analysis::TRANSIENT);

    const Voltages at_terminals = voltages_of(node_voltages);
    const Charges at_bias = charges(at_terminals);

    // The companion of each capacitance (device_utils::capacitor_companion),
    // the current g v + i_eq from the first terminal to the second
    cap_dt_ = timestep;
    cap_method_ = method;
    cap_bdf_ = bdf_coef ? std::optional<BDFCoefficients>(*bdf_coef) : std::nullopt;
    cap_tr_bdf2_ = tr_bdf2_coef ? std::optional<TR_BDF2_Coefficients>(*tr_bdf2_coef) : std::nullopt;
    const auto& branches = at_bias.branches;
    const Terminal overlap = overlap_gate();
    const Terminal positive[] = {overlap, overlap, overlap, junction_body(false), junction_body(true)};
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

    if (params_.trnqsmod == 1) {
        add_delayed_charging(system, at_terminals.intrinsic, at_bias,
                             h.channel_q.companion(method, 1.0, timestep, h.channel_i, bdf_coef, tr_bdf2_coef));
    } else if (params_.uses_terminal_charges()) {
        const auto& q = at_bias.terminal;
        const auto& dq = at_bias.slopes;
        const auto& v = at_terminals.intrinsic;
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

// BSIM4 manual, section 9.1.1: the current that charges the channel is its
// deficit of charge over the relaxation time. The gate gives all of it, and
// the drain and the source take it in the ratio of their charges in
// equilibrium. As in the BSIM4 4.8.3 code (b4ld.c), the depletion charge has no
// current of its own then.
template<Polarity P>
void MOSFET_BSIM4<P>::add_delayed_charging(System& system, const BSIM4Terminals& v, const Charges& at_bias,
                                           const device_utils::CapacitorCompanion& step) const {
    const auto& op = operating_point(v);
    const auto& q = at_bias.terminal;
    const auto& dq = at_bias.slopes;
    const Real equilibrium = q[kDrain] + q[kSource];
    const auto [charge, deficit, slope] = channel_charge(equilibrium, op.charge_rate, step);
    const Real current = op.charge_rate * deficit;

    // Without a charge there is no ratio: the one that XPART names
    const bool reverse = Traits::voltage_sign * (v[kDrain] - v[kSource]) < 0.0;
    const Real at_channel_drain = params_.xpart < 0.5 ? 0.4 : params_.xpart > 0.5 ? 0.0 : 0.5;
    const bool has_ratio = std::abs(equilibrium) > 1e-5 * core_.oxide_capacitance();
    const Real drain = has_ratio ? q[kDrain] / equilibrium : reverse ? 1.0 - at_channel_drain : at_channel_drain;

    const auto [dg, dd, db] = op.d_charge_rate;
    const BSIM4Terminals d_rate{dg, dd, -(dg + dd + db), db};
    Real into_drain = drain * current, into_source = (1.0 - drain) * current;
    for (std::size_t j = 0; j < v.size(); ++j) {
        const Real d_equilibrium = dq[kDrain][j] + dq[kSource][j];
        const Real d_current = slope * (op.charge_rate * d_equilibrium + deficit * d_rate[j]);
        const Real d_drain = has_ratio ? (dq[kDrain][j] - drain * d_equilibrium) / equilibrium : 0.0;
        const Real at_drain = drain * d_current + current * d_drain;
        const Real at_source = d_current - at_drain;
        system.G.add_entry(kDrain, j, at_drain);
        system.G.add_entry(kSource, j, at_source);
        system.G.add_entry(kGate, j, -d_current);
        into_drain -= at_drain * v[j];
        into_source -= at_source * v[j];
    }
    system.b[kDrain] -= into_drain;
    system.b[kSource] -= into_source;
    system.b[kGate] += into_drain + into_source;
}

template<Polarity P>
Real MOSFET_BSIM4<P>::channel_charge_at(const Voltages& at, const Charges& charges) const {
    const Real equilibrium = charges.terminal[kDrain] + charges.terminal[kSource];
    if (cap_dt_ <= 0.0) return equilibrium;
    const auto step = history_.channel_q.companion(cap_method_, 1.0, cap_dt_, history_.channel_i,
                                                   cap_bdf_ ? &*cap_bdf_ : nullptr, cap_tr_bdf2_ ? &*cap_tr_bdf2_ : nullptr);
    return channel_charge(equilibrium, operating_point(at.intrinsic).charge_rate, step).charge;
}

//==============================================================================
// AC Analysis
//==============================================================================

template<Polarity P>
template<class NodeVoltage>
auto MOSFET_BSIM4<P>::voltages(NodeVoltage node_voltage) const -> Voltages {
    const auto nodes = terminal_nodes();
    auto at = [&](Terminal terminal) -> Real { return node_voltage(nodes[terminal]); };
    return {{at(kGate), at(kDrain), at(kSource), at(kBulk)}, at(overlap_gate()), at(kDrainBody), at(kSourceBody)};
}

template<Polarity P>
auto MOSFET_BSIM4<P>::voltages_of(const DenseVector& solution) const -> Voltages {
    return voltages([&](NodeId node) { return core::safe_get_node_voltage(solution, node); });
}

template<Polarity P>
auto MOSFET_BSIM4<P>::accepted_voltages_of(const DenseVector& solution) const -> Voltages {
    return voltages([&](NodeId node) { return core::accepted_node_voltage(solution, node); });
}

template<Polarity P>
auto MOSFET_BSIM4<P>::capacitive_branches(const BSIM4Capacitances& c, const Voltages& at, const Voltages& v)
    -> std::array<CapacitiveBranch, 5> {
    const auto across = [](const Voltages& u) -> std::array<Real, 5> {
        const auto [vg, vd, vs, vb] = u.intrinsic;
        return {u.overlap_gate - vs, u.overlap_gate - vd, u.overlap_gate - vb, u.drain_body - vd, u.source_body - vs};
    };
    const auto now = across(v);
    std::array<CapacitiveBranch, 5> branches{{{now[0], c.cgs, c.qgs}, {now[1], c.cgd, c.qgd}, {now[2], c.cgb},
                                              {now[3], c.cbd, c.qbd}, {now[4], c.cbs, c.qbs}}};
    if (&at != &v) {
        const auto then = across(at);
        for (std::size_t k = 0; k < branches.size(); ++k) {
            auto& branch = branches[k];
            if (branch.nonlinear_charge) *branch.nonlinear_charge += branch.capacitance * (now[k] - then[k]);
        }
    }
    return branches;
}

// BSIM4 9.2.2 puts the three physical overlaps on the electrode for
// RGATEMOD=3. The intrinsic terminal charges still follow the inner gate.
// Outside the defined CAPMOD range the legacy Meyer branches are combined.
template<Polarity P>
auto MOSFET_BSIM4<P>::overlap_gate() const -> Terminal {
    const bool at_electrode = gate_electrode_ && params_.rgatemod == 3 && params_.capmod >= 0 && params_.capmod <= 2;
    return at_electrode ? kElectrode : kGate;
}

// The gate tunnelling of IGCMOD and IGBMOD is a current at DC. With an
// electrode the resistance of the channel's input lies behind it.
template<Polarity P>
std::vector<Device::CurrentPath> MOSFET_BSIM4<P>::current_paths(Flow flow) const {
    const bool tunnelling = params_.igcmod != 0 || params_.igbmod != 0;
    auto paths = insulated_gate_paths(drain_, gate_, source_, bulk_, flow == Flow::CHANGING || tunnelling);
    if (gate_electrode_) paths.push_back({*gate_electrode_, gate_});
    if (junction_bodies_) {
        paths.push_back({junction_bodies_->drain, drain_});
        paths.push_back({junction_bodies_->source, source_});
    }
    return paths;
}

template<Polarity P>
auto MOSFET_BSIM4<P>::terminal_nodes() const -> std::array<NodeId, kTerminals> {
    const auto [drain_body, source_body] = junction_bodies_.value_or(JunctionBodies{bulk_, bulk_});
    return {gate_, drain_, source_, bulk_, gate_electrode_.value_or(gate_), drain_body, source_body};
}

template<Polarity P>
auto MOSFET_BSIM4<P>::terminal_admittance(Real omega, const DenseVector& solution,
                                          std::vector<DelayedCurrent>* delayed) const -> TerminalAdmittance {
    const Voltages at = voltages_of(solution);
    const auto [vg, vd, vs, vb] = at.intrinsic;
    const auto op = core_.evaluate(vg, vd, vs, vb, temperature_, theta0vb0_);
    const auto caps = core_.compute_capacitances(at.overlap_gate, vd, vs, vb, op.vth, temperature_,
                                                 at.drain_body, at.source_body);
    TerminalAdmittance y{};
    if (params_.uses_terminal_charges()) {
        BSIM4ChargeJacobian dq;
        core_.intrinsic_charges(at.intrinsic, temperature_, theta0vb0_, &dq);
        for (size_t i = 0; i < dq.size(); ++i) {
            for (size_t j = 0; j < dq[i].size(); ++j) y[i][j] = {0.0, omega * dq[i][j]};
        }
    }

    constexpr auto gate = kGate, drain = kDrain, source = kSource, bulk = kBulk, electrode = kElectrode;
    auto current = [&](int from, int to, Real gm, Real gds, Real gmb) {
        const BSIM4Terminals slopes = {gm, gds, -(gm + gds + gmb), gmb};
        for (size_t j = 0; j < slopes.size(); ++j) {
            y[from][j] += slopes[j];
            y[to][j] -= slopes[j];
        }
    };
    current(drain, source, op.gm, op.gds, op.gmb);
    if (params_.acnqsmod == 1) {
        // The channel's current and its charges at the drain and at the source
        // follow the voltages with the relaxation time tau, by the factor
        // 1 / (1 + j omega tau); the bulk's charge at once, and the gate has
        // the rest (BSIM4 manual, section 9.1.2; b4acld.c)
        const Complex share = delayed ? 0.0 : omega == 0.0 ? 1.0 : op.charge_rate / Complex(op.charge_rate, omega);
        const std::array<NodeId, 4> nodes{gate_, drain_, source_, bulk_};
        for (const int end : {drain, source}) {
            if (delayed) {
                DelayedCurrent& i = delayed->emplace_back(DelayedCurrent{nodes[end], gate_, op.charge_rate, nodes, {}, {}});
                for (size_t j = 0; j < nodes.size(); ++j) {
                    i.g[j] = y[end][j].real();
                    i.c[j] = y[end][j].imag() / omega;
                }
            }
            for (size_t j = 0; j < nodes.size(); ++j) y[end][j] *= share;
        }
        for (size_t j = 0; j < nodes.size(); ++j) y[gate][j] = -(y[drain][j] + y[source][j] + y[bulk][j]);
    }
    auto branch = [&](int p, int n, Complex admittance) {
        y[p][p] += admittance;
        y[n][n] += admittance;
        y[p][n] -= admittance;
        y[n][p] -= admittance;
    };
    const Real scale = params_.m * params_.mult_i;
    const Real gbd = drain_diode_.evaluate(Traits::voltage_sign * (at.drain_body - vd)).second;
    const Real gbs = source_diode_.evaluate(Traits::voltage_sign * (at.source_body - vs)).second;
    const int overlap = overlap_gate();
    branch(overlap, source, {0.0, omega * caps.cgs});
    branch(overlap, drain, {0.0, omega * caps.cgd});
    branch(overlap, bulk, {0.0, omega * caps.cgb});
    branch(junction_body(false), drain, {scale * (gbd + junction_gmin_), omega * caps.cbd});
    branch(junction_body(true), source, {scale * (gbs + junction_gmin_), omega * caps.cbs});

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
    const Voltages at = accepted_voltages_of(node_voltages);
    const Charges at_bias = charges(at);
    const auto& branches = at_bias.branches;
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

    if (params_.trnqsmod == 1) {
        accept(h.channel_q, h.channel_i, channel_charge_at(at, at_bias), 1.0);
    } else if (params_.uses_terminal_charges()) {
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
    evaluated_at_.reset();
    saved_evaluated_at_.reset();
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
    const Voltages at = accepted_voltages_of(node_voltages);
    const Charges at_bias = this->charges(at);
    for (const auto& branch : at_bias.branches) {
        charges.push_back(branch.charge());
    }
    if (params_.trnqsmod == 1) {
        charges.push_back(channel_charge_at(at, at_bias));
    } else if (params_.uses_terminal_charges()) {
        charges.insert(charges.end(), at_bias.terminal.begin(), at_bias.terminal.end());
    }
}

//==============================================================================
// Noise Analysis
//==============================================================================

template<Polarity P>
std::vector<NoiseSource> MOSFET_BSIM4<P>::get_noise_sources(const DenseVector& dc_solution,
                                                              Real frequency) const {
    std::vector<NoiseSource> sources;

    const auto [vg, vd, vs, vb] = voltages_of(dc_solution).intrinsic;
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
        const Real coxe = params_.coxe();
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

template<Polarity P>
OperatingValues MOSFET_BSIM4<P>::operating_values(const DenseVector& x) const {
    const Voltages at = voltages_of(x);
    const auto [vg, vd, vs, vb] = at.intrinsic;
    const auto channel = core_.evaluate(vg, vd, vs, vb, temperature_, theta0vb0_);
    const Evaluation& gate = evaluated_charges(at);
    const auto& slopes = gate.slopes[kGate];
    // The core gives the current and the voltages at the terminals already
    return FetOperatingPoint{.id = channel.ids, .vgs = vg - vs, .vds = vd - vs, .vbs = vb - vs,
                             .vth = channel.vth, .vdsat = channel.vdsat,
                             .gm = channel.gm, .gds = channel.gds, .gmb = channel.gmb,
                             .cgs = gate.branches.cgs - slopes[kSource],
                             .cgd = gate.branches.cgd - slopes[kDrain],
                             .cgb = gate.branches.cgb - slopes[kBulk]}
        .values(1.0);
}

template class MOSFET_BSIM4<Polarity::N>;
template class MOSFET_BSIM4<Polarity::P>;

} // namespace kirimaspice::devices
