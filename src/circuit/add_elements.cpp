// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Sources, bridges, passive elements, switches and transmission lines.
#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/circuit/signal_expression.hpp"
#include "kirimaspice/devices/resistor.hpp"
#include "kirimaspice/devices/bridge.hpp"
#include "kirimaspice/devices/capacitor.hpp"
#include "kirimaspice/devices/inductor.hpp"
#include "kirimaspice/devices/voltage_source.hpp"
#include "kirimaspice/devices/waveform.hpp"
#include "kirimaspice/devices/current_source.hpp"
#include "kirimaspice/devices/switch.hpp"
#include "kirimaspice/devices/vcvs.hpp"
#include "kirimaspice/devices/cccs.hpp"
#include "kirimaspice/devices/vccs.hpp"
#include "kirimaspice/devices/ccvs.hpp"
#include "kirimaspice/devices/mutual_inductance.hpp"
#include "kirimaspice/devices/tline_lossless.hpp"
#include "kirimaspice/devices/tline_lossy.hpp"
#include "kirimaspice/devices/behavioral_source.hpp"
#include "kirimaspice/devices/frequency_response.hpp"
#include "kirimaspice/util/source_syntax.hpp"

#include <fmt/format.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kirimaspice::circuit {

void CircuitGraph::add_bridge(const std::string& name, const std::vector<std::string>& inputs,
                              const std::vector<std::string>& outputs, const ModelDefinition& model) {
    const bool dac = model.device_type == DeviceType::DAC_BRIDGE;
    if ((!dac && model.device_type != DeviceType::ADC_BRIDGE) ||
        inputs.empty() || inputs.size() != outputs.size()) {
        throw std::invalid_argument(name + ": expected matching input and output vectors and a bridge model");
    }
    if (std::ranges::any_of(bridge_names_, [&](const auto& other) {
            return fold_node_name(other) == fold_node_name(name);
        })) throw std::invalid_argument(name + ": duplicate bridge");
    for (std::size_t i = 0; i < inputs.size(); ++i) {
        const auto channel = inputs.size() == 1 ? name : fmt::format("{}[{}]", name, i);
        const NodeId node = add_node(dac ? outputs[i] : inputs[i]);
        const auto digital = fold_node_name(dac ? inputs[i] : outputs[i]);
        const auto id = next_device_id_++;
        if (dac) {
            auto source = std::make_shared<devices::DacBridge>(id, channel, node, digital, model);
            source->set_branch_id(static_cast<BranchId>(voltage_sources_.size()));
            register_device(channel, source);
            voltage_sources_.push_back(std::move(source));
            auto [edge, inserted] = boost::add_edge(node, NODE_GND, graph_);
            if (inserted) graph_[edge].device_id = id;
        } else {
            register_device(channel, std::make_shared<devices::AdcBridge>(id, channel, node, digital, model));
        }
    }
    bridge_names_.push_back(name);
}

void CircuitGraph::add_resistor(const std::string& name,
                                const std::string& np,
                                const std::string& nn,
                                Real resistance) {
    // Add nodes if they don't exist
    NodeId np_id = add_node(np);
    NodeId nn_id = add_node(nn);

    // Create Resistor device
    DeviceId id = next_device_id_++;
    auto resistor = std::make_shared<devices::Resistor>(id, name, np_id, nn_id, resistance);

    // Add to device list
    register_device(name, resistor);

    // Add edge to graph
    auto [edge, success] = boost::add_edge(np_id, nn_id, graph_);
    if (success) {
        graph_[edge].device_id = id;
    }

    spdlog::debug("Added resistor: {} {} {} {}Ω", name, np, nn, resistance);
}

void CircuitGraph::add_capacitor(const std::string& name,
                                 const std::string& np,
                                 const std::string& nn,
                                 Real capacitance,
                                 std::optional<Real> initial_condition) {
    NodeId np_id = add_node(np);
    NodeId nn_id = add_node(nn);

    DeviceId id = next_device_id_++;
    auto capacitor = std::make_shared<devices::Capacitor>(id, name, np_id, nn_id, capacitance);
    if (initial_condition) {
        capacitor->set_initial_condition(*initial_condition);
    }

    register_device(name, capacitor);

    auto [edge, success] = boost::add_edge(np_id, nn_id, graph_);
    if (success) {
        graph_[edge].device_id = id;
    }

    spdlog::debug("Added capacitor: {} {} {} {}F", name, np, nn, capacitance);
}

void CircuitGraph::add_inductor(const std::string& name,
                                const std::string& np,
                                const std::string& nn,
                                Real inductance,
                                std::optional<Real> initial_condition) {
    NodeId np_id = add_node(np);
    NodeId nn_id = add_node(nn);

    DeviceId id = next_device_id_++;
    auto inductor = std::make_shared<devices::Inductor>(id, name, np_id, nn_id, inductance);
    if (initial_condition) {
        inductor->set_initial_condition(*initial_condition);
    }

    register_device(name, inductor);

    auto [edge, success] = boost::add_edge(np_id, nn_id, graph_);
    if (success) {
        graph_[edge].device_id = id;
    }

    spdlog::debug("Added inductor: {} {} {} {}H", name, np, nn, inductance);
}

void CircuitGraph::add_voltage_source(const std::string& name,
                                      const std::string& np,
                                      const std::string& nn,
                                      Real dc_value,
                                      Real ac_magnitude,
                                      Real ac_phase) {
    NodeId np_id = add_node(np);
    NodeId nn_id = add_node(nn);

    DeviceId id = next_device_id_++;
    auto vsource = std::make_shared<devices::VoltageSource>(id, name, np_id, nn_id, dc_value,
                                                            ac_magnitude, ac_phase);

    // Assign branch ID for MNA (voltage sources need extra current variable)
    BranchId branch_id = static_cast<BranchId>(voltage_sources_.size());
    vsource->set_branch_id(branch_id);
    voltage_sources_.push_back(vsource);

    register_device(name, vsource);

    auto [edge, success] = boost::add_edge(np_id, nn_id, graph_);
    if (success) {
        graph_[edge].device_id = id;
    }

    spdlog::debug("Added voltage source: {} {} {} {}V (branch={})", name, np, nn, dc_value, branch_id);
}

void CircuitGraph::add_current_source(const std::string& name,
                                      const std::string& np,
                                      const std::string& nn,
                                      Real dc_value,
                                      Real ac_magnitude,
                                      Real ac_phase) {
    NodeId np_id = add_node(np);
    NodeId nn_id = add_node(nn);

    DeviceId id = next_device_id_++;
    auto isource = std::make_shared<devices::CurrentSource>(id, name, np_id, nn_id, dc_value,
                                                            ac_magnitude, ac_phase);

    register_device(name, isource);

    auto [edge, success] = boost::add_edge(np_id, nn_id, graph_);
    if (success) {
        graph_[edge].device_id = id;
    }

    spdlog::debug("Added current source: {} {} {} IDC={}A AC={}A∠{}°",
                 name, np, nn, dc_value, ac_magnitude, ac_phase);
}

std::shared_ptr<devices::BehavioralSource> CircuitGraph::add_behavioral_source(const std::string& name,
                                         const std::string& np,
                                         const std::string& nn,
                                         BehavioralSourceType type,
                                         const std::string& expression,
                                         const std::map<std::string, std::string>& functions,
                                         const std::map<std::string, Real>& parameters) {
    NodeId np_id = add_node(np);
    NodeId nn_id = add_node(nn);

    DeviceId id = next_device_id_++;

    auto compiled = std::make_shared<SignalExpression>(expression, functions, parameters);
    std::vector<NodeId> referenced_ids;
    for (const auto& node : compiled->nodes()) {
        referenced_ids.push_back(add_node(node));
    }

    using Source = devices::BehavioralSource;
    const auto set = [compiled, referenced_ids](const Source::Point& at) {
        for (std::size_t i = 0; i < referenced_ids.size(); ++i) {
            const NodeId node = referenced_ids[i];
            const auto k = static_cast<std::size_t>(node) - 1;
            compiled->voltages()[i] = (node == NODE_GND || k >= at.x.size()) ? 0.0 : at.x[k];
        }
        for (std::size_t i = 0; i < compiled->currents().size() && i < at.branches.size(); ++i) {
            const std::size_t k = at.num_nodes + static_cast<std::size_t>(at.branches[i]);
            compiled->currents()[i] = k < at.x.size() ? at.x[k] : 0.0;
        }
        std::copy(at.time_values.begin(), at.time_values.end(), compiled->time_values().begin());
    };

    auto bsource = std::make_shared<Source>(
        id, name, np_id, nn_id, type, expression,
        [compiled, set](const Source::Point& at) {
            set(at);
            return compiled->evaluate(at.moment.time, at.temperature, at.moment.hertz);
        },
        referenced_ids, compiled->sources());
    std::vector<Source::TimeCall> calls;
    for (std::size_t k = 0; k < compiled->time_calls().size(); ++k) {
        const auto& written = compiled->time_calls()[k];
        auto& call = calls.emplace_back(Source::TimeCall{written.function, {}});
        for (std::size_t place = 0; place < util::kTimeArguments; ++place) {
            const auto which = static_cast<util::TimeArgument>(place);
            if (!written.given[which]) continue;
            call.arguments[which].constant = written.constant[which];
            call.arguments[which].evaluate = [compiled, set, k, which](const Source::Point& at) {
                set(at);
                return compiled->argument(k, which, at.moment.time, at.temperature, at.moment.hertz);
            };
        }
    }
    bsource->set_time_calls(std::move(calls));
    bsource->set_reads_frequency(compiled->reads_frequency());

    // If voltage source, add to voltage_sources_ and assign branch_id
    if (type == BehavioralSourceType::VOLTAGE) {
        BranchId branch_id = static_cast<BranchId>(voltage_sources_.size());
        bsource->set_branch_id(branch_id);
        voltage_sources_.push_back(bsource);
    }

    register_device(name, bsource);

    auto [edge, success] = boost::add_edge(np_id, nn_id, graph_);
    if (success) {
        graph_[edge].device_id = id;
    }

    spdlog::debug("Added behavioral source: {} {} {} {}={}",
                 name, np, nn,
                 (type == BehavioralSourceType::VOLTAGE ? "V" : "I"),
                 expression);
    return bsource;
}

void CircuitGraph::add_sin_voltage_source(const std::string& name,
                                          const std::string& np,
                                          const std::string& nn,
                                          Real offset,
                                          Real amplitude,
                                          Real frequency,
                                          Real delay,
                                          Real damping,
                                          Real phase) {
    add_voltage_source_with_waveform(
        name, np, nn, 0.0, false, 0.0, 0.0,
        std::make_shared<devices::SinWaveform>(offset, amplitude, frequency, delay, damping,
                                                phase));
}

void CircuitGraph::add_pulse_voltage_source(const std::string& name,
                                            const std::string& np,
                                            const std::string& nn,
                                            Real v1,
                                            Real v2,
                                            Real delay,
                                            Real rise_time,
                                            Real fall_time,
                                            Real pulse_width,
                                            Real period) {
    add_voltage_source_with_waveform(
        name, np, nn, 0.0, false, 0.0, 0.0,
        std::make_shared<devices::PulseWaveform>(v1, v2, delay, rise_time, fall_time,
                                                  pulse_width, period));
}

void CircuitGraph::add_pwl_voltage_source(const std::string& name,
                                          const std::string& np,
                                          const std::string& nn,
                                          const std::vector<std::pair<Real, Real>>& points) {
    add_voltage_source_with_waveform(name, np, nn, 0.0, false, 0.0, 0.0,
                                     std::make_shared<devices::PWLWaveform>(points));
}

void CircuitGraph::add_voltage_source_with_waveform(
    const std::string& name, const std::string& np, const std::string& nn, Real dc_value,
    bool dc_given, Real ac_magnitude, Real ac_phase,
    std::shared_ptr<const devices::Waveform> waveform) {
    add_voltage_source(name, np, nn, dc_value, ac_magnitude, ac_phase);
    std::dynamic_pointer_cast<devices::VoltageSource>(get_device(name))
        ->set_waveform(std::move(waveform), dc_given);
}

void CircuitGraph::add_current_source_with_waveform(
    const std::string& name, const std::string& np, const std::string& nn, Real dc_value,
    bool dc_given, Real ac_magnitude, Real ac_phase,
    std::shared_ptr<const devices::Waveform> waveform) {
    add_current_source(name, np, nn, dc_value, ac_magnitude, ac_phase);
    std::dynamic_pointer_cast<devices::CurrentSource>(get_device(name))
        ->set_waveform(std::move(waveform), dc_given);
}

//==============================================================================
// Controlled Sources
//==============================================================================

void CircuitGraph::add_vcvs(const std::string& name,
                             const std::string& np,
                             const std::string& nn,
                             const std::string& ncp,
                             const std::string& ncn,
                             Real gain) {
    NodeId np_id = add_node(np);
    NodeId nn_id = add_node(nn);
    NodeId ncp_id = add_node(ncp);
    NodeId ncn_id = add_node(ncn);

    DeviceId id = next_device_id_++;
    auto vcvs = std::make_shared<devices::VCVS>(id, name, np_id, nn_id, ncp_id, ncn_id, gain);

    // Assign branch ID for MNA (VCVS needs extra current variable like voltage source)
    BranchId branch_id = static_cast<BranchId>(voltage_sources_.size());
    vcvs->set_branch_id(branch_id);
    voltage_sources_.push_back(vcvs);

    register_device(name, vcvs);

    // Add edges: output side (np-nn) and control side (ncp-ncn)
    auto [edge_out, success_out] = boost::add_edge(np_id, nn_id, graph_);
    if (success_out) {
        graph_[edge_out].device_id = id;
    }

    auto [edge_ctrl, success_ctrl] = boost::add_edge(ncp_id, ncn_id, graph_);
    if (success_ctrl) {
        graph_[edge_ctrl].device_id = id;
    }

    spdlog::debug("Added VCVS: {} np={} nn={} ncp={} ncn={} gain={} (branch={})",
                  name, np, nn, ncp, ncn, gain, branch_id);
}

void CircuitGraph::add_switch(const std::string& name, const std::string& np, const std::string& nn,
                              const std::string& ncp, const std::string& ncn,
                              const devices::SwitchParams& params) {
    const NodeId np_id = add_node(np), nn_id = add_node(nn);
    const NodeId ncp_id = add_node(ncp), ncn_id = add_node(ncn);
    const DeviceId id = next_device_id_++;
    register_device(name, std::make_shared<devices::Switch>(id, name, np_id, nn_id, ncp_id, ncn_id, params));
    for (const auto& [from, to] : {std::pair{np_id, nn_id}, std::pair{ncp_id, ncn_id}}) {
        const auto [edge, added] = boost::add_edge(from, to, graph_);
        if (added) graph_[edge].device_id = id;
    }
}

void CircuitGraph::add_switch(const std::string& name, const std::string& np, const std::string& nn,
                              const std::string& control_vsource_name,
                              const devices::SwitchParams& params) {
    const NodeId np_id = add_node(np), nn_id = add_node(nn);
    const DeviceId id = next_device_id_++;
    register_device(name, std::make_shared<devices::Switch>(id, name, np_id, nn_id, control_vsource_name, params));
    const auto [edge, added] = boost::add_edge(np_id, nn_id, graph_);
    if (added) graph_[edge].device_id = id;
}

void CircuitGraph::add_cccs(const std::string& name,
                             const std::string& np,
                             const std::string& nn,
                             const std::string& control_vsource_name,
                             Real gain) {
    NodeId np_id = add_node(np);
    NodeId nn_id = add_node(nn);

    DeviceId id = next_device_id_++;
    auto cccs = std::make_shared<devices::CCCS>(id, name, np_id, nn_id, control_vsource_name, gain);

    register_device(name, cccs);

    // Add edge: output side (np-nn)
    auto [edge, success] = boost::add_edge(np_id, nn_id, graph_);
    if (success) {
        graph_[edge].device_id = id;
    }

    spdlog::debug("Added CCCS: {} np={} nn={} control={} gain={}",
                  name, np, nn, control_vsource_name, gain);

    // Note: control_branch_id will be resolved later by DC/Transient/AC solver
    // after all voltage sources have been assigned branch IDs
}

void CircuitGraph::add_vccs(const std::string& name,
                             const std::string& np,
                             const std::string& nn,
                             const std::string& ncp,
                             const std::string& ncn,
                             Real transconductance) {
    NodeId np_id = add_node(np);
    NodeId nn_id = add_node(nn);
    NodeId ncp_id = add_node(ncp);
    NodeId ncn_id = add_node(ncn);

    DeviceId id = next_device_id_++;
    auto vccs = std::make_shared<devices::VCCS>(id, name, np_id, nn_id, ncp_id, ncn_id, transconductance);

    register_device(name, vccs);

    // Add edges: output side (np-nn) and control side (ncp-ncn)
    auto [edge_out, success_out] = boost::add_edge(np_id, nn_id, graph_);
    if (success_out) {
        graph_[edge_out].device_id = id;
    }

    auto [edge_ctrl, success_ctrl] = boost::add_edge(ncp_id, ncn_id, graph_);
    if (success_ctrl) {
        graph_[edge_ctrl].device_id = id;
    }

    spdlog::debug("Added VCCS: {} np={} nn={} ncp={} ncn={} Gm={}S",
                  name, np, nn, ncp, ncn, transconductance);
}

void CircuitGraph::add_frequency_response(const std::string& name, const std::string& out, const std::string& in,
                                          devices::FrequencyTable table) {
    const NodeId out_id = add_node(out), in_id = add_node(in);
    const DeviceId id = next_device_id_++;
    register_device(name, std::make_shared<devices::FrequencyResponse>(id, name, out_id, in_id, std::move(table)));
    // Both nodes have a conductance to ground
    for (const NodeId node : {out_id, in_id}) {
        if (const auto [edge, success] = boost::add_edge(node, NODE_GND, graph_); success) graph_[edge].device_id = id;
    }
}

void CircuitGraph::add_ccvs(const std::string& name,
                             const std::string& np,
                             const std::string& nn,
                             const std::string& control_vsource_name,
                             Real transresistance) {
    NodeId np_id = add_node(np);
    NodeId nn_id = add_node(nn);

    DeviceId id = next_device_id_++;
    auto ccvs = std::make_shared<devices::CCVS>(id, name, np_id, nn_id, control_vsource_name, transresistance);

    // Assign branch ID for MNA (CCVS needs extra current variable like voltage source)
    BranchId branch_id = static_cast<BranchId>(voltage_sources_.size());
    ccvs->set_branch_id(branch_id);
    voltage_sources_.push_back(ccvs);

    register_device(name, ccvs);

    // Add edge: output side (np-nn)
    auto [edge, success] = boost::add_edge(np_id, nn_id, graph_);
    if (success) {
        graph_[edge].device_id = id;
    }

    spdlog::debug("Added CCVS: {} np={} nn={} control={} H={}Ω (branch={})",
                  name, np, nn, control_vsource_name, transresistance, branch_id);

    // Note: control_branch_id will be resolved later by DC/Transient/AC solver
    // after all voltage sources have been assigned branch IDs
}

//==============================================================================
// Mutual Inductance
//==============================================================================

void CircuitGraph::add_mutual_inductance(const std::string& name,
                                         const std::string& inductor1_name,
                                         const std::string& inductor2_name,
                                         Real coupling_coefficient) {
    DeviceId id = next_device_id_++;
    auto mutual = std::make_shared<devices::MutualInductance>(
        id, name, inductor1_name, inductor2_name, coupling_coefficient);

    register_device(name, mutual);

    spdlog::debug("Added MutualInductance: {} (L1={}, L2={}, k={})",
                  name, inductor1_name, inductor2_name, coupling_coefficient);

    // Note: Inductor references will be resolved later by resolve_mutual_inductance_references()
    // after all inductors have been added to the circuit
}

//==============================================================================
// Lossless Transmission Line
//==============================================================================

void CircuitGraph::add_tline_lossless(const std::string& name,
                                      const std::string& ap, const std::string& an,
                                      const std::string& bp, const std::string& bn,
                                      Real z0, Real td) {
    DeviceId id = next_device_id_++;
    NodeId ap_id = add_node(ap);
    NodeId an_id = add_node(an);
    NodeId bp_id = add_node(bp);
    NodeId bn_id = add_node(bn);

    auto tline = std::make_shared<devices::TLineLossless>(
        id, name, ap_id, an_id, bp_id, bn_id, z0, td);

    register_device(name, tline);

    spdlog::debug("Added TLineLossless: {} (A={},{}, B={},{}, Z0={} Ω, TD={} s)",
                  name, ap, an, bp, bn, z0, td);
}

//==============================================================================
// Lossy Transmission Line (O-element)
//==============================================================================

void CircuitGraph::add_tline_lossy(const std::string& name,
                                   const std::string& ap, const std::string& an,
                                   const std::string& bp, const std::string& bn,
                                   Real r_per_m, Real l_per_m, Real c_per_m, Real g_per_m,
                                   Real td) {
    DeviceId id = next_device_id_++;
    NodeId ap_id = add_node(ap);
    NodeId an_id = add_node(an);
    NodeId bp_id = add_node(bp);
    NodeId bn_id = add_node(bn);

    auto tline = std::make_shared<devices::TLineLossy>(
        id, name, ap_id, an_id, bp_id, bn_id, r_per_m, l_per_m, c_per_m, g_per_m, td);

    register_device(name, tline);

    spdlog::debug("Added TLineLossy: {} (A={},{}, B={},{}, R={} Ω/m, L={} H/m, C={} F/m, G={} S/m, TD={} s)",
                  name, ap, an, bp, bn, r_per_m, l_per_m, c_per_m, g_per_m, td);
}

//==============================================================================
// Lumped LC Ladder Transmission Line
//==============================================================================

void CircuitGraph::add_tline_lumped(const std::string& name,
                                    const std::string& ap, const std::string& an,
                                    const std::string& bp, const std::string& /*bn*/,
                                    Real z0, Real td,
                                    int num_sections) {
    // Validate parameters
    if (num_sections < 1) {
        throw std::runtime_error("T-line lumped model requires at least 1 section: " + name);
    }
    if (z0 <= 0.0) {
        throw std::runtime_error("T-line characteristic impedance must be positive: " + name);
    }
    if (td <= 0.0) {
        throw std::runtime_error("T-line propagation delay must be positive: " + name);
    }

    // Calculate LC values for π-type ladder
    // L_section = Z0 × TD / N
    // C_section = TD / Z0 / N
    Real L_section = z0 * td / static_cast<Real>(num_sections);
    Real C_section = td / z0 / static_cast<Real>(num_sections);

    spdlog::info("Expanding T-line {} into {} LC sections (L={:.6e} H, C={:.6e} F per section)",
                 name, num_sections, L_section, C_section);

    // Build π-type ladder: ap --L-- n1 --L-- n2 ... --L-- bp
    //                           |C     |C         |C
    //                           an     an         an

    std::string current_pos = ap;  // Current positive node
    std::string current_neg = an;  // Current negative node (reference)

    for (int i = 0; i < num_sections; ++i) {
        // Determine next positive node
        std::string next_pos;
        if (i == num_sections - 1) {
            // Last section connects to bp
            next_pos = bp;
        } else {
            // Internal node: {name}_n{i+1}
            next_pos = name + "_n" + std::to_string(i + 1);
        }

        // Add series inductor: current_pos -- L -- next_pos
        std::string L_name = name + "_L" + std::to_string(i + 1);
        add_inductor(L_name, current_pos, next_pos, L_section);

        // Add shunt capacitor at next_pos: next_pos -- C -- current_neg
        // Note: For differential ports, capacitor is between pos and neg terminals
        std::string C_name = name + "_C" + std::to_string(i + 1);
        add_capacitor(C_name, next_pos, current_neg, C_section);

        // Move to next section
        current_pos = next_pos;
    }

    spdlog::debug("Added T-line lumped model: {} ({} sections, Z0={} Ω, TD={} s)",
                  name, num_sections, z0, td);
}

} // namespace kirimaspice::circuit
