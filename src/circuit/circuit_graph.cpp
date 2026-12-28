// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/circuit/circuit_graph.cpp
#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/circuit/behavioral_lines.hpp"
#include "kirimaspice/circuit/subcircuit.hpp"
#include "kirimaspice/circuit/signal_expression.hpp"
#include "kirimaspice/core/types.hpp"  // For SimulationConfig and ModelDefinition
#include "kirimaspice/core/constants.hpp"  // For MAX_SUBCIRCUIT_ITERATIONS
#include "kirimaspice/devices/device.hpp"
#include "kirimaspice/devices/resistor.hpp"
#include "kirimaspice/devices/bridge.hpp"
#include "kirimaspice/devices/capacitor.hpp"
#include "kirimaspice/devices/inductor.hpp"
#include "kirimaspice/devices/voltage_source.hpp"
#include "kirimaspice/devices/waveform.hpp"
#include "kirimaspice/devices/current_source.hpp"
#include "kirimaspice/devices/diode.hpp"
#include "kirimaspice/devices/bjt_npn.hpp"
#include "kirimaspice/devices/bjt_pnp.hpp"
#include "kirimaspice/devices/epitaxial_layer.hpp"
#include "kirimaspice/devices/piecewise_diode.hpp"
#include "kirimaspice/devices/power_mosfet.hpp"
#include "kirimaspice/devices/self_heating.hpp"
#include "kirimaspice/devices/mosfet_level1.hpp"  // Unified MOSFET Level 1
#include "kirimaspice/devices/mosfet_level3.hpp"  // Unified MOSFET Level 3
#include "kirimaspice/devices/mosfet_bsim3.hpp"  // Unified BSIM3 template
#include "kirimaspice/devices/bsim4_access_resistance.hpp"
#include "kirimaspice/devices/mosfet_bsim4.hpp"  // Unified BSIM4 template
#include "kirimaspice/devices/mosfet_sic.hpp"    // Unified SiC MOSFET
#include "kirimaspice/devices/gan_hemt.hpp"      // Unified GaN HEMT
#include "kirimaspice/devices/finfet.hpp"        // Unified FinFET
#include "kirimaspice/devices/vdmos.hpp"         // Unified VDMOS
#include "kirimaspice/devices/igbt.hpp"          // Unified IGBT
#include "kirimaspice/devices/scr.hpp"           // Unified SCR
#include "kirimaspice/devices/switch.hpp"
#include "kirimaspice/devices/triac.hpp"
#include "kirimaspice/devices/mesfet.hpp"
#include "kirimaspice/devices/jfet.hpp"        // Unified MESFET
#include "kirimaspice/devices/jfet_level2.hpp"
#include "kirimaspice/devices/vcvs.hpp"
#include "kirimaspice/devices/cccs.hpp"
#include "kirimaspice/devices/vccs.hpp"
#include "kirimaspice/devices/ccvs.hpp"
#include "kirimaspice/devices/mutual_inductance.hpp"
#include "kirimaspice/devices/tline_lossless.hpp"
#include "kirimaspice/devices/tline_lossy.hpp"
#include "kirimaspice/devices/behavioral_source.hpp"
#include <spdlog/spdlog.h>
#include <fmt/format.h>
#include <fmt/ranges.h>  // fmt::join
#include <stdexcept>
#include <algorithm>
#include <limits>
#include <set>

#include "kirimaspice/util/expression_names.hpp"
#include "kirimaspice/util/string_utils.hpp"
#include "kirimaspice/util/units.hpp"
#include "kirimaspice/util/source_syntax.hpp"

namespace kirimaspice::circuit {

//==============================================================================
// Helper Functions
//==============================================================================

namespace {

using kirimaspice::util::parse_value_with_unit;

} // anonymous namespace

//==============================================================================
// CircuitGraph Implementation
//==============================================================================

CircuitGraph::CircuitGraph()
    : next_node_id_(0)
    , next_device_id_(0)
    , subcircuits_(std::make_unique<SubcircuitRegistry>())
    , config_(nullptr) {

    // Add ground node (GND = node 0)
    add_node(std::string(NODE_GND_NAME));

    spdlog::debug("CircuitGraph created");
}

CircuitGraph::~CircuitGraph() = default;

// Move constructor and assignment (defined here to allow incomplete SubcircuitRegistry type)
CircuitGraph::CircuitGraph(CircuitGraph&&) noexcept = default;
CircuitGraph& CircuitGraph::operator=(CircuitGraph&&) noexcept = default;

void CircuitGraph::set_simulation_config(const SimulationConfig* config) {
    config_ = config;
    spdlog::debug("SimulationConfig set (subcircuit expansion takes its models from the parser's reader)");
}

//==============================================================================
// Node Management
//==============================================================================
// Node names are compared without case, as SPICE does: "OUT" and "out" are
// one node, kept under its name in lower case (add_node, get_node_id,
// has_node)
std::string fold_node_name(const std::string& name) {
    std::string folded = name;
    for (char& c : folded) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return folded;
}

NodeId CircuitGraph::add_node(const std::string& written) {
    const std::string name = fold_node_name(written);
    if (is_ground_name(name) && name != NODE_GND_NAME) {
        return NODE_GND;  // gnd in any case is ground
    }

    // Check if node already exists
    auto it = node_map_.find(name);
    if (it != node_map_.end()) {
        return it->second;  // Return existing node ID
    }

    // Create new node
    NodeId id = next_node_id_++;

    // Add to maps
    node_map_[name] = id;

    // Expand node_names_ vector if needed
    if (id >= node_names_.size()) {
        node_names_.resize(id + 1);
    }
    node_names_[id] = name;

    // Add vertex to Boost.Graph
    auto vertex = boost::add_vertex(graph_);
    graph_[vertex].id = id;
    graph_[vertex].name = name;

    spdlog::debug("Added node: {} (ID={})", name, id);

    return id;
}

NodeId CircuitGraph::get_node_id(const std::string& written) const {
    if (is_ground_name(written)) {
        return NODE_GND;
    }
    const std::string name = fold_node_name(written);
    auto it = node_map_.find(name);
    if (it == node_map_.end()) {
        throw std::runtime_error(fmt::format("Node not found: {}", name));
    }
    return it->second;
}

bool CircuitGraph::has_node(const std::string& name) const {
    return is_ground_name(name) || node_map_.find(fold_node_name(name)) != node_map_.end();
}

std::uint32_t CircuitGraph::num_nodes() const {
    return static_cast<std::uint32_t>(node_map_.size());
}

std::uint32_t CircuitGraph::num_unknowns() const {
    return num_nodes() - 1 + static_cast<std::uint32_t>(voltage_sources_.size());
}

std::string CircuitGraph::unknown_name(std::uint32_t index) const {
    const std::uint32_t nodes = num_nodes() - 1;
    if (index < nodes) {
        const NodeId id = index + 1;
        return "V(" + (id < node_names_.size() ? node_names_[id] : std::to_string(id)) + ")";
    }
    if (index - nodes < voltage_sources_.size()) {
        return "I(" + branch_names()[index - nodes] + ")";
    }
    return "unknown " + std::to_string(index);
}

std::vector<std::string> CircuitGraph::get_node_names() const {
    std::vector<std::string> names;
    names.reserve(node_names_.size());

    for (const auto& name : node_names_) {
        if (!name.empty()) {
            names.push_back(name);
        }
    }

    return names;
}

//==============================================================================
// Device Management
//==============================================================================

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

void CircuitGraph::add_diode(const std::string& name, const std::string& anode, const std::string& cathode,
                             const devices::DiodeParams& card) {
    const NodeId anode_id = add_node(anode), cathode_id = add_node(cathode);
    const NodeId charge = card.soft_recovery() ? add_node(name + "#qp") : NODE_GND;
    const DeviceId id = next_device_id_++;
    register_device(name, std::make_shared<devices::Diode>(id, name, anode_id, cathode_id, card, charge));
    if (auto [edge, success] = boost::add_edge(anode_id, cathode_id, graph_); success) {
        graph_[edge].device_id = id;
    }
    spdlog::debug("Added diode: {} {} {} Is={:.3e}A N={:.3f}", name, anode, cathode, card.is, card.n);
}

void CircuitGraph::add_piecewise_diode(const std::string& name, const std::string& anode, const std::string& cathode,
                                       const devices::PiecewiseDiodeParams& params) {
    const NodeId anode_id = add_node(anode), cathode_id = add_node(cathode);
    const DeviceId id = next_device_id_++;
    register_device(name, std::make_shared<devices::PiecewiseDiode>(id, name, anode_id, cathode_id, params));
    if (auto [edge, success] = boost::add_edge(anode_id, cathode_id, graph_); success) {
        graph_[edge].device_id = id;
    }
}

void CircuitGraph::add_diode(const std::string& name,
                             const std::string& anode,
                             const std::string& cathode,
                             Real is,
                             Real n,
                             Real cj0,
                             Real vj,
                             Real m,
                             Real xti,
                             Real eg,
                             Real tnom) {
    devices::DiodeParams card;
    card.is = is;
    card.n = n;
    card.cjo = cj0;
    card.vj = vj;
    card.m = m;
    card.xti = xti;
    card.eg = eg;
    card.tnom = tnom;
    add_diode(name, anode, cathode, card);
}

NodeId CircuitGraph::series_resistor_node(const std::string& device, const std::string& terminal,
                                          const char* node, const char* resistor, Real resistance) {
    if (!(resistance > 0.0)) {
        return add_node(terminal);
    }
    const std::string inner = device + "#" + node;
    add_resistor(device + "#" + resistor, terminal, inner, resistance);
    return add_node(inner);
}

std::pair<std::string, std::string> CircuitGraph::add_fet_contacts(
    const std::string& device, const std::string& drain, const std::string& source, Real rd, Real rs) {
    auto contact = [&](const std::string& terminal, const char* node, const char* resistor, Real r) {
        if (!(r > 0.0)) return terminal;
        const NodeId inner = series_resistor_node(device, terminal, node, resistor, r);
        return node_names_.at(inner);
    };
    return {contact(drain, "drain", "rd", rd), contact(source, "source", "rs", rs)};
}

void CircuitGraph::add_bjt(const std::string& name, const std::string& collector,
                           const std::string& base, const std::string& emitter, bool pnp,
                           const devices::BJTParams& p, const std::optional<std::string>& substrate) {
    // Keep the external terminals in netlist order, then add internal nodes
    // for the contacts that have a series resistance.
    add_node(collector);
    const NodeId contact = add_node(base);
    add_node(emitter);
    const auto substrate_id = substrate ? std::optional(add_node(*substrate)) : std::nullopt;
    const auto contact_node = [&](const std::string& terminal, const char* node, const char* resistor, Real resistance,
                                  Real first, Real second) {
        const NodeId inner = series_resistor_node(name, terminal, node, resistor, resistance / p.emitter_size());
        if (resistance > 0.0 && (first != 0.0 || second != 0.0)) {
            static_cast<devices::Resistor&>(*get_device(name + "#" + resistor))
                .set_temperature_coefficients(first, second, p.tnom);
        }
        return inner;
    };
    // With quasi-saturation the epitaxial layer lies between RC and the
    // intrinsic collector
    const bool layer = p.rco > 0.0;
    const NodeId contact_side = contact_node(collector, layer ? "collcx" : "collector", "rc", p.rc, p.trc1, p.trc2);
    const NodeId collector_id = layer ? add_node(name + "#collector") : contact_side;
    const NodeId emitter_id = contact_node(emitter, "emitter", "re", p.re, p.tre1, p.tre2);
    const NodeId intrinsic_base = p.rb > 0.0 ? add_node(name + "#base") : contact;
    const DeviceId id = next_device_id_++;
    std::shared_ptr<devices::Device> bjt;
    if (pnp) {
        bjt = std::make_shared<devices::BJT_PNP>(
            id, name, collector_id, intrinsic_base, emitter_id, p, contact, substrate_id);
    } else {
        bjt = std::make_shared<devices::BJT_NPN>(
            id, name, collector_id, intrinsic_base, emitter_id, p, contact, substrate_id);
    }
    register_device(name, bjt);
    auto [edge, success] = boost::add_edge(collector_id, emitter_id, graph_);
    if (success) {
        graph_[edge].device_id = id;
    }
    if (layer) {
        const DeviceId layer_id = next_device_id_++;
        register_device(name + "#rco", std::make_shared<devices::EpitaxialLayer>(layer_id, name + "#rco", contact_side,
                                                                                collector_id, intrinsic_base, pnp, p));
        auto [layer_edge, added] = boost::add_edge(contact_side, collector_id, graph_);
        if (added) graph_[layer_edge].device_id = layer_id;
    }
}

void CircuitGraph::add_power_mosfet(const std::string& name, const std::string& drain, const std::string& gate,
                                    const std::string& source, const devices::PowerMosfetParams& p) {
    for (const auto& terminal : {drain, gate, source}) add_node(terminal);
    const auto resistor = [&](const std::string& suffix, const std::string& from, const std::string& to, Real resistance,
                              Real first, Real second) {
        add_resistor(name + suffix, from, to, resistance / p.copies);
        static_cast<devices::Resistor&>(*get_device(name + suffix)).set_temperature_coefficients(first, second, p.tnom);
    };
    // The inner end of a resistance, or the terminal without one
    const auto inner = [&](const std::string& terminal, const char* node, Real resistance) {
        return resistance > 0.0 ? name + "#" + node : terminal;
    };
    const std::string inner_drain = inner(drain, "drain", p.rd), inner_gate = inner(gate, "gate", p.rg);
    const std::string inner_source = inner(source, "source", p.rs), body = inner(source, "bodyend", p.rb);
    if (p.rg > 0.0) resistor("#rg", gate, inner_gate, p.rg, p.trg1, p.trg2);
    if (p.rs > 0.0) resistor("#rs", source, inner_source, p.rs, p.trs1, p.trs2);
    if (p.rds > 0.0) resistor("#rds", drain, source, p.rds, 0.0, 0.0);
    const auto place = [&](const std::string& element, NodeId from, NodeId to, const auto& make) {
        const DeviceId id = next_device_id_++;
        register_device(element, make(id));
        if (auto [edge, success] = boost::add_edge(from, to, graph_); success) graph_[edge].device_id = id;
    };
    const NodeId d = add_node(drain), s = add_node(source);
    const NodeId channel_drain = add_node(inner_drain), channel_source = add_node(inner_source);
    if (p.has_drift_law()) {
        place(name + "#rd", d, channel_drain, [&](DeviceId id) {
            return std::make_shared<devices::DriftResistance>(id, name + "#rd", d, channel_drain, s, p);
        });
    } else if (p.rd > 0.0) {
        resistor("#rd", drain, inner_drain, p.rd, p.trd1, p.trd2);
    }
    place(name, channel_drain, channel_source, [&](DeviceId id) {
        return std::make_shared<devices::PowerMosfet>(id, name, channel_drain, add_node(inner_gate), channel_source, p);
    });

    // The body diode, with RB at the source, lies beside the channel and RD
    // and RS. It conducts from the source of an N channel to its drain
    if (p.rb > 0.0) resistor("#rb", source, body, p.rb, p.trb1, p.trb2);
    if (p.p_channel) add_diode(name + "#body", drain, body, p.body_diode());
    else add_diode(name + "#body", body, drain, p.body_diode());
    get_device(name + "#body")->set_parallel_copies(p.copies);
}

void CircuitGraph::add_bjt_npn(const std::string& name,
                               const std::string& collector,
                               const std::string& base,
                               const std::string& emitter,
                               Real is,
                               Real beta_f,
                               Real n,
                               Real kf,
                               Real af,
                               Real ff,
                               Real ise,
                               Real ne,
                               Real isc_leak,
                               Real nc) {
    NodeId collector_id = add_node(collector);
    NodeId base_id = add_node(base);
    NodeId emitter_id = add_node(emitter);

    DeviceId id = next_device_id_++;
    auto bjt = std::make_shared<devices::BJT_NPN>(id, name, collector_id, base_id, emitter_id,
                                                    is, beta_f, n,
                                                    -1.0, 1.0, 1.0,  // isc, beta_r, nr (defaults)
                                                    0.0, 0.0,        // vaf, var (Early effect, defaults to no effect)
                                                    0.0, 0.0,        // ikf, ikr (high-current effect, defaults to no effect)
                                                    0.0, 0.0, 0.0,   // rb, rbm, irb (base resistance, defaults to no resistance)
                                                    ise, ne, isc_leak, nc,  // ise, ne, isc_leak, nc (non-ideal currents)
                                                    0.0, 0.75, 0.33,  // cje, vje, mje
                                                    0.0, 0.75, 0.33,  // cjc, vjc, mjc
                                                    0.0, 0.0,         // tf, tr
                                                    kf, af, ff);      // Noise parameters

    register_device(name, bjt);

    // Add edges: C-B and B-E (BJT is a 3-terminal device)
    auto [edge_cb, success_cb] = boost::add_edge(collector_id, base_id, graph_);
    if (success_cb) {
        graph_[edge_cb].device_id = id;
    }

    auto [edge_be, success_be] = boost::add_edge(base_id, emitter_id, graph_);
    if (success_be) {
        graph_[edge_be].device_id = id;
    }

    spdlog::debug("Added BJT_NPN: {} C={} B={} E={} Is={:.3e}A βF={:.1f} N={:.3f} Kf={:.3e} AF={:.2f} FF={:.2f}",
                  name, collector, base, emitter, is, beta_f, n, kf, af, ff);
}

void CircuitGraph::add_bjt_pnp(const std::string& name,
                               const std::string& collector,
                               const std::string& base,
                               const std::string& emitter,
                               Real is,
                               Real beta_f,
                               Real n,
                               Real kf,
                               Real af,
                               Real ff,
                               Real ise,
                               Real ne,
                               Real isc_leak,
                               Real nc) {
    NodeId collector_id = add_node(collector);
    NodeId base_id = add_node(base);
    NodeId emitter_id = add_node(emitter);

    DeviceId id = next_device_id_++;
    auto bjt = std::make_shared<devices::BJT_PNP>(id, name, collector_id, base_id, emitter_id,
                                                    is, beta_f, n,
                                                    -1.0, 1.0, 1.0,  // isc, beta_r, nr (defaults)
                                                    0.0, 0.0,        // vaf, var (Early effect, defaults to no effect)
                                                    0.0, 0.0,        // ikf, ikr (high-current effect, defaults to no effect)
                                                    0.0, 0.0, 0.0,   // rb, rbm, irb (base resistance, defaults to no resistance)
                                                    ise, ne, isc_leak, nc,  // ise, ne, isc_leak, nc (non-ideal currents)
                                                    0.0, 0.75, 0.33,  // cje, vje, mje
                                                    0.0, 0.75, 0.33,  // cjc, vjc, mjc
                                                    0.0, 0.0,         // tf, tr
                                                    kf, af, ff);      // Noise parameters

    register_device(name, bjt);

    // Add edges: C-B and B-E (BJT is a 3-terminal device)
    auto [edge_cb, success_cb] = boost::add_edge(collector_id, base_id, graph_);
    if (success_cb) {
        graph_[edge_cb].device_id = id;
    }

    auto [edge_be, success_be] = boost::add_edge(base_id, emitter_id, graph_);
    if (success_be) {
        graph_[edge_be].device_id = id;
    }

    spdlog::debug("Added BJT_PNP: {} C={} B={} E={} Is={:.3e}A βF={:.1f} N={:.3f} Kf={:.3e} AF={:.2f} FF={:.2f}",
                  name, collector, base, emitter, is, beta_f, n, kf, af, ff);
}

void CircuitGraph::add_mosfet_n(const std::string& name,
                                const std::string& drain,
                                const std::string& gate,
                                const std::string& source,
                                Real kp,
                                Real w,
                                Real l,
                                Real vth,
                                Real cgso,
                                Real cgdo,
                                Real cgbo,
                                Real kf,
                                Real af,
                                Real gamma,
                                Real kt1,
                                Real kt2,
                                Real ute,
                                Real tnom) {
    NodeId drain_id = add_node(drain);
    NodeId gate_id = add_node(gate);
    NodeId source_id = add_node(source);

    DeviceId id = next_device_id_++;
    auto mosfet = std::make_shared<devices::MOSFET_N>(id, name, drain_id, gate_id, source_id,
                                                        kp, w, l, vth,
                                                        cgso, cgdo, cgbo,  // Overlap capacitances
                                                        kf, af, gamma,     // Noise parameters
                                                        kt1, kt2, ute, tnom); // Temperature parameters

    register_device(name, mosfet);

    // Add edges: D-G and G-S (MOSFET is a 3-terminal device)
    auto [edge_dg, success_dg] = boost::add_edge(drain_id, gate_id, graph_);
    if (success_dg) {
        graph_[edge_dg].device_id = id;
    }

    auto [edge_gs, success_gs] = boost::add_edge(gate_id, source_id, graph_);
    if (success_gs) {
        graph_[edge_gs].device_id = id;
    }

    Real beta = kp * w / l;
    spdlog::info("Added MOSFET_N: {} DevID={} D={}({}) G={}({}) S={}({}) Kp={:.3e} W={:.3e} L={:.3e} Vth={:.3f} β={:.3e}",
                  name, id, drain, drain_id, gate, gate_id, source, source_id, kp, w, l, vth, beta);
}

void CircuitGraph::add_mosfet_p(const std::string& name,
                                const std::string& drain,
                                const std::string& gate,
                                const std::string& source,
                                Real kp,
                                Real w,
                                Real l,
                                Real vth,
                                Real cgso,
                                Real cgdo,
                                Real cgbo,
                                Real kf,
                                Real af,
                                Real gamma,
                                Real kt1,
                                Real kt2,
                                Real ute,
                                Real tnom) {
    NodeId drain_id = add_node(drain);
    NodeId gate_id = add_node(gate);
    NodeId source_id = add_node(source);

    DeviceId id = next_device_id_++;
    auto mosfet = std::make_shared<devices::MOSFET_P>(id, name, drain_id, gate_id, source_id,
                                                        kp, w, l, vth,
                                                        cgso, cgdo, cgbo,  // Overlap capacitances
                                                        kf, af, gamma,     // Noise parameters
                                                        kt1, kt2, ute, tnom); // Temperature parameters

    register_device(name, mosfet);

    // Add edges: D-G and G-S (MOSFET is a 3-terminal device)
    auto [edge_dg, success_dg] = boost::add_edge(drain_id, gate_id, graph_);
    if (success_dg) {
        graph_[edge_dg].device_id = id;
    }

    auto [edge_gs, success_gs] = boost::add_edge(gate_id, source_id, graph_);
    if (success_gs) {
        graph_[edge_gs].device_id = id;
    }

    Real beta = kp * w / l;
    spdlog::info("Added MOSFET_P: {} DevID={} D={}({}) G={}({}) S={}({}) Kp={:.3e} W={:.3e} L={:.3e} Vth={:.3f} β={:.3e}",
                  name, id, drain, drain_id, gate, gate_id, source, source_id, kp, w, l, vth, beta);
}

//==============================================================================
// MOSFET Level 3
//==============================================================================

void CircuitGraph::add_mosfet_level3_n(const std::string& name,
                                         const std::string& drain,
                                         const std::string& gate,
                                         const std::string& source,
                                         const std::string& bulk,
                                         const devices::MOSFETLevel3Params& params) {
    // The terminals first, so that a device without RD and RS has the nodes
    // it had; then RD and RS (series_resistor_node), between the drain and
    // the source and the nodes of the channel
    add_node(drain);
    NodeId gate_id = add_node(gate);
    add_node(source);
    NodeId bulk_id = add_node(bulk);
    const auto [rd, rs] = params.contact_resistances();
    NodeId drain_id = series_resistor_node(name, drain, "drain", "rd", rd);
    NodeId source_id = series_resistor_node(name, source, "source", "rs", rs);

    DeviceId id = next_device_id_++;
    auto mosfet = std::make_shared<devices::MOSFET_Level3_N>(id, name, drain_id, gate_id, source_id, bulk_id, params);

    register_device(name, mosfet);

    // Add edges: D-G and G-S
    auto [edge_dg, success_dg] = boost::add_edge(drain_id, gate_id, graph_);
    if (success_dg) {
        graph_[edge_dg].device_id = id;
    }

    auto [edge_gs, success_gs] = boost::add_edge(gate_id, source_id, graph_);
    if (success_gs) {
        graph_[edge_gs].device_id = id;
    }

    spdlog::debug("Added MOSFET_Level3_N: {} D={} G={} S={} B={} W={:.3e}m L={:.3e}m VTO={:.3f}V",
                  name, drain, gate, source, bulk, params.w, params.l, params.vto);
}

void CircuitGraph::add_mosfet_level3_p(const std::string& name,
                                         const std::string& drain,
                                         const std::string& gate,
                                         const std::string& source,
                                         const std::string& bulk,
                                         const devices::MOSFETLevel3Params& params) {
    // The terminals first, so that a device without RD and RS has the nodes
    // it had; then RD and RS (series_resistor_node), between the drain and
    // the source and the nodes of the channel
    add_node(drain);
    NodeId gate_id = add_node(gate);
    add_node(source);
    NodeId bulk_id = add_node(bulk);
    const auto [rd, rs] = params.contact_resistances();
    NodeId drain_id = series_resistor_node(name, drain, "drain", "rd", rd);
    NodeId source_id = series_resistor_node(name, source, "source", "rs", rs);

    DeviceId id = next_device_id_++;
    auto mosfet = std::make_shared<devices::MOSFET_Level3_P>(id, name, drain_id, gate_id, source_id, bulk_id, params);

    register_device(name, mosfet);

    // Add edges: D-G and G-S
    auto [edge_dg, success_dg] = boost::add_edge(drain_id, gate_id, graph_);
    if (success_dg) {
        graph_[edge_dg].device_id = id;
    }

    auto [edge_gs, success_gs] = boost::add_edge(gate_id, source_id, graph_);
    if (success_gs) {
        graph_[edge_gs].device_id = id;
    }

    spdlog::debug("Added MOSFET_Level3_P: {} D={} G={} S={} B={} W={:.3e}m L={:.3e}m VTO={:.3f}V",
                  name, drain, gate, source, bulk, params.w, params.l, params.vto);
}

//==============================================================================
// BSIM3 MOSFETs
//==============================================================================

template <class Mosfet>
void CircuitGraph::add_mosfet_bsim3(const std::string& name, const std::string& drain, const std::string& gate,
                                    const std::string& source, const std::string& bulk,
                                    const devices::BSIM3Params& params) {
    const NodeId drain_id = series_resistor_node(name, drain, "drain", "rd", params.diffusion_resistance(false));
    const NodeId gate_id = add_node(gate);
    const NodeId source_id = series_resistor_node(name, source, "source", "rs", params.diffusion_resistance(true));
    const NodeId bulk_id = add_node(bulk);

    const DeviceId id = next_device_id_++;
    register_device(name, std::make_shared<Mosfet>(id, name, drain_id, gate_id, source_id, bulk_id, params));
    for (const auto& [from, to] : {std::pair{drain_id, gate_id}, {gate_id, source_id}}) {
        const auto [edge, added] = boost::add_edge(from, to, graph_);
        if (added) graph_[edge].device_id = id;
    }
    spdlog::debug("Added BSIM3: {} D={} G={} S={} B={} W={:.3e}m L={:.3e}m", name, drain, gate, source, bulk,
                  params.w, params.l);
}

void CircuitGraph::add_mosfet_bsim3_n(const std::string& name, const std::string& drain, const std::string& gate,
                                      const std::string& source, const std::string& bulk,
                                      const devices::BSIM3Params& params) {
    add_mosfet_bsim3<devices::MOSFET_BSIM3_N>(name, drain, gate, source, bulk, params);
}

void CircuitGraph::add_mosfet_bsim3_p(const std::string& name, const std::string& drain, const std::string& gate,
                                      const std::string& source, const std::string& bulk,
                                      const devices::BSIM3Params& params) {
    add_mosfet_bsim3<devices::MOSFET_BSIM3_P>(name, drain, gate, source, bulk, params);
}

template<class Mosfet>
void CircuitGraph::add_mosfet_bsim4(const std::string& name, const std::string& drain, const std::string& gate,
                                    const std::string& source, const std::string& bulk,
                                    const devices::BSIM4Params& card) {
    // The resistances below take the parameters of this size and polarity
    devices::BSIM4Params params = card;
    params.type = Mosfet::device_type == DeviceType::MOSFET_BSIM4_N ? 1.0 : -1.0;
    params.compute_derived_params();
    for (const auto& correction : params.corrections) {
        if (warned_corrections_.insert(correction).second) spdlog::warn("{}: BSIM4 {}", name, correction);
    }
    const Real gate_resistance = params.gate_electrode_resistance();
    const bool external_ldd = params.rdsmod == 1;
    const NodeId drain_id = external_ldd ? add_node(name + "#drain")
        : series_resistor_node(name, drain, "drain", "rd", params.diffusion_resistance(false));
    const NodeId contact = series_resistor_node(name, gate, "gate", "rg", gate_resistance);
    const bool input_resistance = params.has_intrinsic_gate_resistance();
    const NodeId gate_id = input_resistance ? add_node(name + "#gate_intrinsic") : contact;
    const NodeId source_id = external_ldd ? add_node(name + "#source")
        : series_resistor_node(name, source, "source", "rs", params.diffusion_resistance(true));
    NodeId bulk_id = add_node(bulk);
    std::optional<typename Mosfet::JunctionBodies> junction_bodies;
    if (const auto conductances = params.body_conductances()) {
        const std::string body = name + "#body", at_drain = name + "#drain_body", at_source = name + "#source_body";
        bulk_id = add_node(body);
        junction_bodies = {add_node(at_drain), add_node(at_source)};
        const auto connect = [&](const char* resistor, const std::string& from, const std::string& to, Real conductance) {
            if (conductance > 0.0) add_resistor(name + resistor, from, to, 1.0 / conductance);
        };
        connect("#rbpb", body, bulk, conductances->bulk);
        connect("#rbps", body, at_source, conductances->source);
        connect("#rbpd", body, at_drain, conductances->drain);
        connect("#rbsb", at_source, bulk, conductances->source_to_bulk);
        connect("#rbdb", at_drain, bulk, conductances->drain_to_bulk);
    }
    if (external_ldd) {
        const auto model = std::make_shared<const devices::BSIM4Params>(params);
        auto add_access = [&](const std::string& terminal, NodeId inner, bool is_source) {
            const NodeId outer = add_node(terminal);
            const auto branch = static_cast<BranchId>(voltage_sources_.size());
            const auto access_name = name + (is_source ? "#rs" : "#rd");
            auto access = std::make_shared<devices::BSIM4AccessResistance>(
                next_device_id_++, access_name, outer, inner, gate_id, bulk_id, branch, model, is_source, params.type);
            voltage_sources_.push_back(access);
            register_device(access_name, access);
            auto [edge, added] = boost::add_edge(outer, inner, graph_);
            if (added) graph_[edge].device_id = access->id();
        };
        add_access(drain, drain_id, false);
        add_access(source, source_id, true);
    }

    DeviceId id = next_device_id_++;
    auto mosfet = std::make_shared<Mosfet>(id, name, drain_id, gate_id, source_id, bulk_id, params,
                                           input_resistance ? std::optional<NodeId>(contact) : std::nullopt,
                                           junction_bodies);

    register_device(name, mosfet);

    // Add edges: D-G and G-S
    auto [edge_dg, success_dg] = boost::add_edge(drain_id, gate_id, graph_);
    if (success_dg) {
        graph_[edge_dg].device_id = id;
    }

    auto [edge_gs, success_gs] = boost::add_edge(gate_id, source_id, graph_);
    if (success_gs) {
        graph_[edge_gs].device_id = id;
    }

    if (input_resistance) {
        auto [edge, added] = boost::add_edge(contact, gate_id, graph_);
        if (added) graph_[edge].device_id = id;
    }
    spdlog::debug("Added BSIM4: {} D={} G={} S={} B={} W={:.3e}m L={:.3e}m VTH0={:.3f}V",
                  name, drain, gate, source, bulk, params.w, params.l, params.vth0);
}

void CircuitGraph::add_mosfet_bsim4_n(const std::string& name,
                                       const std::string& drain,
                                       const std::string& gate,
                                       const std::string& source,
                                       const std::string& bulk,
                                       const devices::BSIM4Params& params) {
    add_mosfet_bsim4<devices::MOSFET_BSIM4_N>(name, drain, gate, source, bulk, params);
}

void CircuitGraph::add_mosfet_bsim4_p(const std::string& name,
                                       const std::string& drain,
                                       const std::string& gate,
                                       const std::string& source,
                                       const std::string& bulk,
                                       const devices::BSIM4Params& params) {
    add_mosfet_bsim4<devices::MOSFET_BSIM4_P>(name, drain, gate, source, bulk, params);
}

//==============================================================================
// SiC MOSFET
//==============================================================================

void CircuitGraph::add_mosfet_sic_n(const std::string& name,
                                     const std::string& drain,
                                     const std::string& gate,
                                     const std::string& source,
                                     Real kp, Real w, Real l, Real vth,
                                     Real theta, Real rdrift, Real nfs, Real vbd,
                                     Real cgso, Real cgdo, Real cgbo,
                                     Real cjo, Real pb, Real mj,
                                     Real kf, Real af, Real ef, Real gamma,
                                     Real kt1, Real kt2, Real ute, Real rdtemp, Real tnom) {
    NodeId drain_id = add_node(drain);
    NodeId gate_id = add_node(gate);
    NodeId source_id = add_node(source);

    DeviceId id = next_device_id_++;
    auto mosfet = std::make_shared<devices::MOSFET_SiC_N>(
        id, name, drain_id, gate_id, source_id,
        kp, w, l, vth,
        theta, rdrift, nfs, vbd,
        cgso, cgdo, cgbo,
        cjo, pb, mj,
        kf, af, ef, gamma,
        kt1, kt2, ute, rdtemp, tnom);

    register_device(name, mosfet);

    // Add edges: D-G and G-S
    auto [edge_dg, success_dg] = boost::add_edge(drain_id, gate_id, graph_);
    if (success_dg) {
        graph_[edge_dg].device_id = id;
    }

    auto [edge_gs, success_gs] = boost::add_edge(gate_id, source_id, graph_);
    if (success_gs) {
        graph_[edge_gs].device_id = id;
    }

    spdlog::debug("Added MOSFET_SiC_N: {} D={} G={} S={} Kp={:.3e}A/V² W={:.3e}m L={:.3e}m "
                  "Vth={:.3f}V β={:.3e}A/V² Rdrift={:.3e}Ω THETA={:.3e}V⁻¹ Vbd={:.1f}V",
                  name, drain, gate, source, kp, w, l, vth, kp * w / l, rdrift, theta, vbd);
}

void CircuitGraph::add_mosfet_sic_p(const std::string& name,
                                     const std::string& drain,
                                     const std::string& gate,
                                     const std::string& source,
                                     Real kp, Real w, Real l, Real vth,
                                     Real theta, Real rdrift, Real nfs, Real vbd,
                                     Real cgso, Real cgdo, Real cgbo,
                                     Real cjo, Real pb, Real mj,
                                     Real kf, Real af, Real ef, Real gamma,
                                     Real kt1, Real kt2, Real ute, Real rdtemp, Real tnom) {
    NodeId drain_id = add_node(drain);
    NodeId gate_id = add_node(gate);
    NodeId source_id = add_node(source);

    DeviceId id = next_device_id_++;
    auto mosfet = std::make_shared<devices::MOSFET_SiC_P>(
        id, name, drain_id, gate_id, source_id,
        kp, w, l, vth,
        theta, rdrift, nfs, vbd,
        cgso, cgdo, cgbo,
        cjo, pb, mj,
        kf, af, ef, gamma,
        kt1, kt2, ute, rdtemp, tnom);

    register_device(name, mosfet);

    // Add edges: D-G and G-S
    auto [edge_dg, success_dg] = boost::add_edge(drain_id, gate_id, graph_);
    if (success_dg) {
        graph_[edge_dg].device_id = id;
    }

    auto [edge_gs, success_gs] = boost::add_edge(gate_id, source_id, graph_);
    if (success_gs) {
        graph_[edge_gs].device_id = id;
    }

    spdlog::debug("Added MOSFET_SiC_P: {} D={} G={} S={} Kp={:.3e}A/V² W={:.3e}m L={:.3e}m "
                  "Vth={:.3f}V β={:.3e}A/V² Rdrift={:.3e}Ω THETA={:.3e}V⁻¹ Vbd={:.1f}V",
                  name, drain, gate, source, kp, w, l, vth, kp * w / l, rdrift, theta, vbd);
}

//==============================================================================
// GaN HEMT
//==============================================================================

void CircuitGraph::add_gan_hemt_n(const std::string& name,
                                   const std::string& drain,
                                   const std::string& gate,
                                   const std::string& source,
                                   Real beta, Real vth, Real lambda,
                                   Real rs, Real rd, Real vbd, Real trap,
                                   Real cgs, Real cgd, Real cds,
                                   Real kf, Real af, Real ef,
                                   Real kt1, Real kt2, Real ute, Real tnom) {
    NodeId drain_id = add_node(drain);
    NodeId gate_id = add_node(gate);
    NodeId source_id = add_node(source);

    DeviceId id = next_device_id_++;
    auto hemt = std::make_shared<devices::GaN_HEMT_N>(
        id, name, drain_id, gate_id, source_id,
        beta, vth, lambda,
        rs, rd, vbd, trap,
        cgs, cgd, cds,
        kf, af, ef,
        kt1, kt2, ute, tnom);

    register_device(name, hemt);

    // Add edges: D-G and G-S
    auto [edge_dg, success_dg] = boost::add_edge(drain_id, gate_id, graph_);
    if (success_dg) {
        graph_[edge_dg].device_id = id;
    }

    auto [edge_gs, success_gs] = boost::add_edge(gate_id, source_id, graph_);
    if (success_gs) {
        graph_[edge_gs].device_id = id;
    }

    spdlog::debug("Added GaN_HEMT_N: {} D={} G={} S={} β={:.3e}A/V² Vth={:.3f}V λ={:.3e}V⁻¹ "
                  "RS={:.3e}Ω RD={:.3e}Ω Vbd={:.1f}V",
                  name, drain, gate, source, beta, vth, lambda, rs, rd, vbd);
}

void CircuitGraph::add_gan_hemt_p(const std::string& name,
                                   const std::string& drain,
                                   const std::string& gate,
                                   const std::string& source,
                                   Real beta, Real vth, Real lambda,
                                   Real rs, Real rd, Real vbd, Real trap,
                                   Real cgs, Real cgd, Real cds,
                                   Real kf, Real af, Real ef,
                                   Real kt1, Real kt2, Real ute, Real tnom) {
    NodeId drain_id = add_node(drain);
    NodeId gate_id = add_node(gate);
    NodeId source_id = add_node(source);

    DeviceId id = next_device_id_++;
    auto hemt = std::make_shared<devices::GaN_HEMT_P>(
        id, name, drain_id, gate_id, source_id,
        beta, vth, lambda,
        rs, rd, vbd, trap,
        cgs, cgd, cds,
        kf, af, ef,
        kt1, kt2, ute, tnom);

    register_device(name, hemt);

    // Add edges: D-G and G-S
    auto [edge_dg, success_dg] = boost::add_edge(drain_id, gate_id, graph_);
    if (success_dg) {
        graph_[edge_dg].device_id = id;
    }

    auto [edge_gs, success_gs] = boost::add_edge(gate_id, source_id, graph_);
    if (success_gs) {
        graph_[edge_gs].device_id = id;
    }

    spdlog::debug("Added GaN_HEMT_P: {} D={} G={} S={} β={:.3e}A/V² Vth={:.3f}V λ={:.3e}V⁻¹ "
                  "RS={:.3e}Ω RD={:.3e}Ω Vbd={:.1f}V",
                  name, drain, gate, source, beta, vth, lambda, rs, rd, vbd);
}

void CircuitGraph::add_finfet_n(const std::string& name,
                                 const std::string& drain,
                                 const std::string& gate,
                                 const std::string& source,
                                 int nfin, Real hfin, Real tfin,
                                 Real vth, Real u0, Real vsat, Real ss, Real dibl, Real tox,
                                 Real cgs, Real cgd,
                                 Real kf, Real af, Real kt1, Real tnom, Real l) {
    NodeId drain_id = add_node(drain);
    NodeId gate_id = add_node(gate);
    NodeId source_id = add_node(source);

    DeviceId id = next_device_id_++;
    auto finfet = std::make_shared<devices::FinFET_N>(
        id, name, drain_id, gate_id, source_id,
        nfin, hfin, tfin, vth, u0, vsat, ss, dibl, tox,
        cgs, cgd, kf, af, kt1, tnom, l);

    register_device(name, finfet);

    // Add edges: D-G and G-S
    auto [edge_dg, success_dg] = boost::add_edge(drain_id, gate_id, graph_);
    if (success_dg) {
        graph_[edge_dg].device_id = id;
    }

    auto [edge_gs, success_gs] = boost::add_edge(gate_id, source_id, graph_);
    if (success_gs) {
        graph_[edge_gs].device_id = id;
    }

    spdlog::debug("Added FinFET_N: {} D={} G={} S={} NFin={} Hfin={:.1f}nm Vth={:.3f}V "
                  "SS={:.1f}mV/dec DIBL={:.3f}V/V",
                  name, drain, gate, source, nfin, hfin * 1e9, vth, ss * 1e3, dibl);
}

void CircuitGraph::add_finfet_p(const std::string& name,
                                 const std::string& drain,
                                 const std::string& gate,
                                 const std::string& source,
                                 int nfin, Real hfin, Real tfin,
                                 Real vth, Real u0, Real vsat, Real ss, Real dibl, Real tox,
                                 Real cgs, Real cgd,
                                 Real kf, Real af, Real kt1, Real tnom, Real l) {
    NodeId drain_id = add_node(drain);
    NodeId gate_id = add_node(gate);
    NodeId source_id = add_node(source);

    DeviceId id = next_device_id_++;
    auto finfet = std::make_shared<devices::FinFET_P>(
        id, name, drain_id, gate_id, source_id,
        nfin, hfin, tfin, vth, u0, vsat, ss, dibl, tox,
        cgs, cgd, kf, af, kt1, tnom, l);

    register_device(name, finfet);

    // Add edges: D-G and G-S
    auto [edge_dg, success_dg] = boost::add_edge(drain_id, gate_id, graph_);
    if (success_dg) {
        graph_[edge_dg].device_id = id;
    }

    auto [edge_gs, success_gs] = boost::add_edge(gate_id, source_id, graph_);
    if (success_gs) {
        graph_[edge_gs].device_id = id;
    }

    spdlog::debug("Added FinFET_P: {} D={} G={} S={} NFin={} Hfin={:.1f}nm Vth={:.3f}V "
                  "SS={:.1f}mV/dec DIBL={:.3f}V/V",
                  name, drain, gate, source, nfin, hfin * 1e9, vth, ss * 1e3, dibl);
}

void CircuitGraph::add_vdmos_n(const std::string& name,
                                const std::string& drain,
                                const std::string& gate,
                                const std::string& source,
                                Real vto, Real kp, Real rds, Real vbd, Real lambda,
                                Real cgs, Real cgdmax, Real cgdmin, Real cds,
                                Real kf, Real af, Real ef, Real gamma,
                                Real kt1, Real kt2, Real ute, Real rtc, Real tnom) {
    NodeId drain_id = add_node(drain);
    NodeId gate_id = add_node(gate);
    NodeId source_id = add_node(source);

    DeviceId id = next_device_id_++;
    auto vdmos = std::make_shared<devices::VDMOS_N>(
        id, name, drain_id, gate_id, source_id,
        vto, kp, rds, vbd, lambda,
        cgs, cgdmax, cgdmin, cds,
        kf, af, ef, gamma,
        kt1, kt2, ute, rtc, tnom);

    register_device(name, vdmos);

    // Add edges: D-G and G-S
    auto [edge_dg, success_dg] = boost::add_edge(drain_id, gate_id, graph_);
    if (success_dg) {
        graph_[edge_dg].device_id = id;
    }

    auto [edge_gs, success_gs] = boost::add_edge(gate_id, source_id, graph_);
    if (success_gs) {
        graph_[edge_gs].device_id = id;
    }

    spdlog::debug("Added VDMOS_N: {} D={} G={} S={} VTO={:.3f}V KP={:.3e}A/V² "
                  "RDS={:.3e}Ω VBD={:.1f}V λ={:.3e}V⁻¹",
                  name, drain, gate, source, vto, kp, rds, vbd, lambda);
}

void CircuitGraph::add_vdmos_p(const std::string& name,
                                const std::string& drain,
                                const std::string& gate,
                                const std::string& source,
                                Real vto, Real kp, Real rds, Real vbd, Real lambda,
                                Real cgs, Real cgdmax, Real cgdmin, Real cds,
                                Real kf, Real af, Real ef, Real gamma,
                                Real kt1, Real kt2, Real ute, Real rtc, Real tnom) {
    NodeId drain_id = add_node(drain);
    NodeId gate_id = add_node(gate);
    NodeId source_id = add_node(source);

    DeviceId id = next_device_id_++;
    auto vdmos = std::make_shared<devices::VDMOS_P>(
        id, name, drain_id, gate_id, source_id,
        vto, kp, rds, vbd, lambda,
        cgs, cgdmax, cgdmin, cds,
        kf, af, ef, gamma,
        kt1, kt2, ute, rtc, tnom);

    register_device(name, vdmos);

    // Add edges: D-G and G-S
    auto [edge_dg, success_dg] = boost::add_edge(drain_id, gate_id, graph_);
    if (success_dg) {
        graph_[edge_dg].device_id = id;
    }

    auto [edge_gs, success_gs] = boost::add_edge(gate_id, source_id, graph_);
    if (success_gs) {
        graph_[edge_gs].device_id = id;
    }

    spdlog::debug("Added VDMOS_P: {} D={} G={} S={} VTO={:.3f}V KP={:.3e}A/V² "
                  "RDS={:.3e}Ω VBD={:.1f}V λ={:.3e}V⁻¹",
                  name, drain, gate, source, vto, kp, rds, vbd, lambda);
}

void CircuitGraph::add_igbt_n(const std::string& name,
                               const std::string& collector,
                               const std::string& gate,
                               const std::string& emitter,
                               Real vge_th, Real kp, Real vce_sat, Real tau, Real area,
                               Real cge, Real cce,
                               Real kf, Real af,
                               Real kt1, Real kt2, Real ute, Real tcv, Real tnom) {
    NodeId collector_id = add_node(collector);
    NodeId gate_id = add_node(gate);
    NodeId emitter_id = add_node(emitter);

    DeviceId id = next_device_id_++;
    auto igbt = std::make_shared<devices::IGBT_N>(
        id, name, collector_id, gate_id, emitter_id,
        vge_th, kp, vce_sat, tau, area,
        cge, cce,
        kf, af,
        kt1, kt2, ute, tcv, tnom);

    register_device(name, igbt);

    // Add edges: C-G and G-E
    auto [edge_cg, success_cg] = boost::add_edge(collector_id, gate_id, graph_);
    if (success_cg) {
        graph_[edge_cg].device_id = id;
    }

    auto [edge_ge, success_ge] = boost::add_edge(gate_id, emitter_id, graph_);
    if (success_ge) {
        graph_[edge_ge].device_id = id;
    }

    spdlog::debug("Added IGBT_N: {} C={} G={} E={} VGE_TH={:.3f}V KP={:.3e}A/V² "
                  "VCE_SAT={:.3f}V TAU={:.3e}s AREA={}",
                  name, collector, gate, emitter, vge_th, kp, vce_sat, tau, area);
}

void CircuitGraph::add_igbt_p(const std::string& name,
                               const std::string& collector,
                               const std::string& gate,
                               const std::string& emitter,
                               Real veg_th, Real kp, Real vce_sat, Real tau, Real area,
                               Real ceg, Real cec,
                               Real kf, Real af,
                               Real kt1, Real kt2, Real ute, Real tcv, Real tnom) {
    NodeId collector_id = add_node(collector);
    NodeId gate_id = add_node(gate);
    NodeId emitter_id = add_node(emitter);

    DeviceId id = next_device_id_++;
    auto igbt = std::make_shared<devices::IGBT_P>(
        id, name, collector_id, gate_id, emitter_id,
        veg_th, kp, vce_sat, tau, area,
        ceg, cec,
        kf, af,
        kt1, kt2, ute, tcv, tnom);

    register_device(name, igbt);

    // Add edges: C-G and G-E
    auto [edge_cg, success_cg] = boost::add_edge(collector_id, gate_id, graph_);
    if (success_cg) {
        graph_[edge_cg].device_id = id;
    }

    auto [edge_ge, success_ge] = boost::add_edge(gate_id, emitter_id, graph_);
    if (success_ge) {
        graph_[edge_ge].device_id = id;
    }

    spdlog::debug("Added IGBT_P: {} C={} G={} E={} VEG_TH={:.3f}V KP={:.3e}A/V² "
                  "VCE_SAT={:.3f}V TAU={:.3e}s AREA={}",
                  name, collector, gate, emitter, veg_th, kp, vce_sat, tau, area);
}

//==============================================================================
// SCR (Silicon Controlled Rectifier / Thyristor)
//==============================================================================

void CircuitGraph::add_scr_n(const std::string& name,
                              const std::string& anode,
                              const std::string& cathode,
                              const std::string& gate,
                              Real vbf, Real igt, Real ih, Real il, Real vgt,
                              Real ron, Real vtm, Real dv_dt, Real tnom) {
    NodeId anode_id = add_node(anode);
    NodeId cathode_id = add_node(cathode);
    NodeId gate_id = add_node(gate);

    DeviceId id = next_device_id_++;
    auto scr = std::make_shared<devices::SCR_N>(
        id, name, anode_id, cathode_id, gate_id,
        vbf, igt, ih, il, vgt, ron, vtm, dv_dt, tnom);

    register_device(name, scr);

    // Add edges: A-K (main power path) and G-K (gate control)
    auto [edge_ak, success_ak] = boost::add_edge(anode_id, cathode_id, graph_);
    if (success_ak) {
        graph_[edge_ak].device_id = id;
    }

    auto [edge_gk, success_gk] = boost::add_edge(gate_id, cathode_id, graph_);
    if (success_gk) {
        graph_[edge_gk].device_id = id;
    }

    spdlog::debug("Added SCR_N: {} A={} K={} G={} VBF={:.1f}V IGT={:.3e}A "
                  "IH={:.3e}A IL={:.3e}A VGT={:.3f}V RON={:.3f}Ω VTM={:.3f}V",
                  name, anode, cathode, gate, vbf, igt, ih, il, vgt, ron, vtm);
}

void CircuitGraph::add_scr_p(const std::string& name,
                              const std::string& cathode,
                              const std::string& anode,
                              const std::string& gate,
                              Real vbf, Real igt, Real ih, Real il, Real vgt,
                              Real ron, Real vtm, Real dv_dt, Real tnom) {
    NodeId cathode_id = add_node(cathode);
    NodeId anode_id = add_node(anode);
    NodeId gate_id = add_node(gate);

    DeviceId id = next_device_id_++;
    auto scr = std::make_shared<devices::SCR_P>(
        id, name, cathode_id, anode_id, gate_id,
        vbf, igt, ih, il, vgt, ron, vtm, dv_dt, tnom);

    register_device(name, scr);

    // Add edges: K-A (main power path, reverse polarity) and G-A (gate control)
    auto [edge_ka, success_ka] = boost::add_edge(cathode_id, anode_id, graph_);
    if (success_ka) {
        graph_[edge_ka].device_id = id;
    }

    auto [edge_ga, success_ga] = boost::add_edge(gate_id, anode_id, graph_);
    if (success_ga) {
        graph_[edge_ga].device_id = id;
    }

    spdlog::debug("Added SCR_P: {} K={} A={} G={} VBF={:.1f}V IGT={:.3e}A "
                  "IH={:.3e}A IL={:.3e}A VGT={:.3f}V RON={:.3f}Ω VTM={:.3f}V",
                  name, cathode, anode, gate, vbf, igt, ih, il, vgt, ron, vtm);
}

//==============================================================================
// TRIAC
//==============================================================================

void CircuitGraph::add_triac(const std::string& name,
                              const std::string& mt2,
                              const std::string& mt1,
                              const std::string& gate,
                              Real vbo, Real igt, Real ih, Real vgt,
                              Real ron, Real vtm, Real dv_dt, Real tnom) {
    NodeId mt2_id = add_node(mt2);
    NodeId mt1_id = add_node(mt1);
    NodeId gate_id = add_node(gate);

    DeviceId id = next_device_id_++;
    auto triac = std::make_shared<devices::TRIAC>(
        id, name, mt2_id, mt1_id, gate_id,
        vbo, igt, ih, vgt, ron, vtm, dv_dt, tnom);

    register_device(name, triac);

    // Add edges: MT2-MT1 (main power path, bidirectional) and G-MT1 (gate control)
    auto [edge_mt, success_mt] = boost::add_edge(mt2_id, mt1_id, graph_);
    if (success_mt) {
        graph_[edge_mt].device_id = id;
    }

    auto [edge_g, success_g] = boost::add_edge(gate_id, mt1_id, graph_);
    if (success_g) {
        graph_[edge_g].device_id = id;
    }

    spdlog::debug("Added TRIAC: {} MT2={} MT1={} G={} VBO={:.1f}V IGT={:.3e}A "
                  "IH={:.3e}A VGT={:.3f}V RON={:.3f}Ω VTM={:.3f}V DV_DT={:.1f}V/μs",
                  name, mt2, mt1, gate, vbo, igt, ih, vgt, ron, vtm, dv_dt);
}

//==============================================================================
// MESFET
//==============================================================================

void CircuitGraph::add_jfet(const std::string& name, const std::string& drain,
                            const std::string& gate, const std::string& source, bool p_channel,
                            Real beta, Real vto, Real lambda, Real is, Real n, Real cgs, Real cgd,
                            Real pb, Real fc, Real tnom, Real eg, Real vto_per_kelvin, Real bex,
                            std::optional<Real> betatce, Real kf, Real af, Real doping_tail) {
    const NodeId drain_id = add_node(drain);
    const NodeId gate_id = add_node(gate);
    const NodeId source_id = add_node(source);
    const DeviceId id = next_device_id_++;
    std::shared_ptr<devices::Device> device;
    auto make = [&](auto jfet) {
        jfet->set_nominal_temperature(tnom);
        jfet->set_energy_gap(eg);
        jfet->set_temperature_coefficients(vto_per_kelvin, bex, betatce);
        jfet->set_temperature(tnom);
        jfet->set_flicker_noise(kf, af);
        device = jfet;
    };
    if (p_channel) {
        make(std::make_shared<devices::JFET_P>(id, name, drain_id, gate_id, source_id, beta, vto, lambda, is,
                                               n, cgs, cgd, pb, fc, doping_tail));
    } else {
        make(std::make_shared<devices::JFET_N>(id, name, drain_id, gate_id, source_id, beta, vto, lambda, is,
                                               n, cgs, cgd, pb, fc, doping_tail));
    }
    register_device(name, device);
    auto [edge_dg, success_dg] = boost::add_edge(drain_id, gate_id, graph_);
    if (success_dg) {
        graph_[edge_dg].device_id = id;
    }
    auto [edge_gs, success_gs] = boost::add_edge(gate_id, source_id, graph_);
    if (success_gs) {
        graph_[edge_gs].device_id = id;
    }
    spdlog::debug("Added {}: {} D={} G={} S={} BETA={:.3e} VTO={:.3f} LAMBDA={:.3f}",
                  p_channel ? "JFET_P" : "JFET_N", name, drain, gate, source, beta, vto, lambda);
}

void CircuitGraph::add_jfet_level2(const std::string& name, const std::string& drain, const std::string& gate,
                                   const std::string& source, bool p_channel, const devices::JfetLevel2Card& card,
                                   Real size) {
    const NodeId drain_id = add_node(drain), gate_id = add_node(gate), source_id = add_node(source);
    devices::JfetLevel2::SlowNodes slow;
    if (card.has_slow_voltages()) {
        const NodeId gate_source = add_node(name + "#vgs");
        slow.voltages = {gate_source, add_node(name + "#vgd")};
    }
    if (card.has_slow_power()) slow.power = add_node(name + "#power");
    const DeviceId id = next_device_id_++;
    const auto device = std::make_shared<devices::JfetLevel2>(id, name, p_channel, drain_id, gate_id, source_id, slow,
                                                              card, size);
    register_device(name, device);
    const auto connect = [&](NodeId a, NodeId b) {
        if (auto [edge, success] = boost::add_edge(a, b, graph_); success) graph_[edge].device_id = id;
    };
    connect(drain_id, gate_id);
    connect(gate_id, source_id);
    for (std::size_t k = 3; k < device->nodes().size(); ++k) connect(device->nodes()[k], NODE_GND);
}

void CircuitGraph::add_mesfet_n(const std::string& name,
                                 const std::string& drain,
                                 const std::string& gate,
                                 const std::string& source,
                                 int model,
                                 Real beta, Real vto, Real lambda, Real alpha, Real b, Real vp,
                                 Real cgs, Real cgd, Real cds,
                                 Real kf, Real af, Real ef, Real tnom) {
    // Convert node names to IDs
    NodeId drain_id = add_node(drain);
    NodeId gate_id = add_node(gate);
    NodeId source_id = add_node(source);

    // Generate device ID
    DeviceId id = next_device_id_++;

    // Create MESFET_N device with appropriate model
    devices::MESFETModel mesfet_model = (model == 1) ?
        devices::MESFETModel::CURTICE : devices::MESFETModel::STATZ;

    auto mesfet = std::make_shared<devices::MESFET_N>(
        id, name, drain_id, gate_id, source_id,
        mesfet_model, beta, vto, lambda, alpha, b, vp,
        cgs, cgd, cds, kf, af, ef, tnom);

    // Add to devices list
    register_device(name, mesfet);

    // Add graph edges: D-G and G-S
    auto [edge_dg, success_dg] = boost::add_edge(drain_id, gate_id, graph_);
    if (success_dg) {
        graph_[edge_dg].device_id = id;
    }

    auto [edge_gs, success_gs] = boost::add_edge(gate_id, source_id, graph_);
    if (success_gs) {
        graph_[edge_gs].device_id = id;
    }

    // Log debug message
    std::string model_str = (model == 1) ? "Curtice" : "Statz";
    spdlog::debug("Added MESFET_N: {} D={} G={} S={} model={} BETA={:.3e}A/V² "
                  "VTO={:.3f}V LAMBDA={:.3f}/V CGS={:.3e}F CGD={:.3e}F",
                  name, drain, gate, source, model_str, beta, vto, lambda, cgs, cgd);
}

void CircuitGraph::add_mesfet_p(const std::string& name,
                                 const std::string& drain,
                                 const std::string& gate,
                                 const std::string& source,
                                 int model,
                                 Real beta, Real vto, Real lambda, Real alpha, Real b, Real vp,
                                 Real cgs, Real cgd, Real cds,
                                 Real kf, Real af, Real ef, Real tnom) {
    // Convert node names to IDs
    NodeId drain_id = add_node(drain);
    NodeId gate_id = add_node(gate);
    NodeId source_id = add_node(source);

    // Generate device ID
    DeviceId id = next_device_id_++;

    // Create MESFET_P device with appropriate model
    devices::MESFETModel mesfet_model = (model == 1) ?
        devices::MESFETModel::CURTICE : devices::MESFETModel::STATZ;

    auto mesfet = std::make_shared<devices::MESFET_P>(
        id, name, drain_id, gate_id, source_id,
        mesfet_model, beta, vto, lambda, alpha, b, vp,
        cgs, cgd, cds, kf, af, ef, tnom);

    // Add to devices list
    register_device(name, mesfet);

    // Add graph edges: D-G and G-S
    auto [edge_dg, success_dg] = boost::add_edge(drain_id, gate_id, graph_);
    if (success_dg) {
        graph_[edge_dg].device_id = id;
    }

    auto [edge_gs, success_gs] = boost::add_edge(gate_id, source_id, graph_);
    if (success_gs) {
        graph_[edge_gs].device_id = id;
    }

    // Log debug message
    std::string model_str = (model == 1) ? "Curtice" : "Statz";
    spdlog::debug("Added MESFET_P: {} D={} G={} S={} model={} BETA={:.3e}A/V² "
                  "VTO={:.3f}V LAMBDA={:.3f}/V CGS={:.3e}F CGD={:.3e}F",
                  name, drain, gate, source, model_str, beta, vto, lambda, cgs, cgd);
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

namespace {

// The key of an element name in the circuit's map: element names are not
// case-sensitive, as in SPICE (node names are)
std::string device_key(const std::string& name) {
    return util::to_upper_copy(name);
}

}  // namespace

void CircuitGraph::register_device(const std::string& name,
                                   const std::shared_ptr<devices::Device>& device) {
    if (device_map_.contains(device_key(name))) {
        throw std::runtime_error(fmt::format("Element '{}' is already defined", name));
    }
    devices_.push_back(device);
    device_map_.emplace(device_key(name), device);
}

void CircuitGraph::add_self_heating(const std::string& name, std::size_t first, const std::string& junction,
                                    const std::optional<std::string>& case_node, const devices::HeatPathCard& card,
                                    Real copies) {
    const NodeId tj = add_node(junction);
    const auto tc = case_node ? std::optional(add_node(*case_node)) : std::nullopt;
    const auto scale = case_node ? devices::JunctionScale::CELSIUS : devices::JunctionScale::RISE;
    for (std::size_t i = first; i < devices_.size(); ++i) {
        devices_[i] = std::make_shared<devices::HeatedElement>(devices_[i], tj, scale);
        device_map_.at(device_key(devices_[i]->name())) = devices_[i];
    }
    const DeviceId id = next_device_id_++;
    const auto path = std::make_shared<devices::HeatPath>(id, name + "#thermal", tj, tc, card);
    path->set_parallel_copies(copies);
    register_device(name + "#thermal", path);
    if (auto [edge, success] = boost::add_edge(tj, tc.value_or(NODE_GND), graph_); success) graph_[edge].device_id = id;
}

std::uint32_t CircuitGraph::num_devices() const {
    return static_cast<std::uint32_t>(devices_.size());
}

const std::vector<std::shared_ptr<devices::Device>>& CircuitGraph::get_devices() const {
    return devices_;
}

std::shared_ptr<devices::Device> CircuitGraph::get_device(const std::string& name) const {
    auto it = device_map_.find(device_key(name));
    if (it == device_map_.end()) {
        throw std::runtime_error(fmt::format("Device not found: {}", name));
    }
    return it->second;
}

void CircuitGraph::mark_probe(const std::string& source) {
    probes_.insert(device_key(source));
}

bool CircuitGraph::is_probe(const std::string& source) const {
    return probes_.contains(device_key(source));
}

void CircuitGraph::label_branch(const std::string& source, const std::string& label) {
    mark_probe(source);
    branch_labels_[device_key(source)] = label;
}

bool CircuitGraph::is_labelled(const std::string& source) const {
    return branch_labels_.contains(device_key(source));
}

void CircuitGraph::follow_probes(DenseVector& voltages) const {
    std::vector<std::pair<NodeId, NodeId>> probes;
    for (const auto& source : voltage_sources_) {
        if (is_probe(source->name())) probes.emplace_back(source->nodes().at(0), source->nodes().at(1));
    }
    // The net of an element in an instance may lie behind the probe of the
    // instance itself, so once more for each level
    for (bool changed = true; changed;) {
        changed = false;
        for (const auto& [net, behind] : probes) {
            changed = changed || voltages[behind] != voltages[net];
            voltages[behind] = voltages[net];
        }
    }
}

std::set<std::string> CircuitGraph::probe_nodes() const {
    std::set<NodeId> behind;
    for (const auto& source : voltage_sources_) {
        if (is_labelled(source->name())) behind.insert(source->nodes().at(1));
    }
    std::set<std::string> names;
    if (behind.empty()) return names;
    for (const auto& name : get_node_names()) {
        if (behind.contains(get_node_id(name))) names.insert(name);
    }
    return names;
}

std::vector<std::string> CircuitGraph::branch_names() const {
    std::vector<std::string> names;
    names.reserve(voltage_sources_.size());
    for (const auto& source : voltage_sources_) {
        const auto label = branch_labels_.find(device_key(source->name()));
        names.push_back(label == branch_labels_.end() ? source->name() : label->second);
    }
    return names;
}

std::optional<BranchId> CircuitGraph::current_branch(const std::string& name) const {
    const auto branch_of = [&](const std::string& key) -> std::optional<BranchId> {
        const auto found = device_map_.find(key);
        if (found == device_map_.end()) return std::nullopt;
        const auto it = std::find(voltage_sources_.begin(), voltage_sources_.end(), found->second);
        if (it == voltage_sources_.end()) return std::nullopt;
        return static_cast<BranchId>(it - voltage_sources_.begin());
    };
    if (const auto branch = branch_of(device_key(name))) return branch;
    const auto labelled = std::ranges::find_if(branch_labels_, [&](const auto& entry) {
        return util::equals_icase(entry.second, name);
    });
    return labelled == branch_labels_.end() ? std::nullopt : branch_of(labelled->first);
}

void CircuitGraph::set_device_values(std::vector<SimulationConfig::DeviceValue> values) {
    device_values_ = std::move(values);
}

/// The wanted operating values at a solution, empty for those that no device
/// has; device_of(name) is a device of the circuit, or nullptr
template <class DeviceOf>
static std::vector<std::optional<Real>> read_device_values(const std::vector<SimulationConfig::DeviceValue>& wanted,
                                                           const DeviceOf& device_of, const DenseVector& solution) {
    std::vector<std::optional<Real>> values;
    const devices::Device* last = nullptr;
    devices::OperatingValues all;  // those of the last device
    for (const auto& one : wanted) {
        auto& value = values.emplace_back();
        const devices::Device* device = device_of(one.device);
        if (!device) continue;
        if (device != last) all = device->operating_values(solution);
        last = device;
        const auto named = std::ranges::find(all, one.value, &devices::OperatingValue::name);
        if (named != all.end()) value = named->value;
    }
    return values;
}

std::vector<std::string> CircuitGraph::device_value_names() const {
    const auto device_of = [&](const std::string& name) -> const devices::Device* {
        const auto found = device_map_.find(device_key(name));
        return found == device_map_.end() ? nullptr : found->second.get();
    };
    const DenseVector zero(num_nodes() - 1 + voltage_sources_.size(), 0.0);
    const auto values = read_device_values(device_values_, device_of, zero);
    std::vector<std::string> names;
    for (std::size_t k = 0; k < values.size(); ++k) names.push_back(values[k] ? device_values_[k].signal : "");
    return names;
}

std::optional<std::size_t> CircuitGraph::device_value(const std::string& signal) const {
    if (signal.empty() || device_values_.empty()) return std::nullopt;
    const auto names = device_value_names();
    const auto found = std::ranges::find_if(names, [&](const auto& name) { return util::equals_icase(name, signal); });
    if (found == names.end()) return std::nullopt;
    return static_cast<std::size_t>(found - names.begin());
}

DenseVector CircuitGraph::device_values(const DenseVector& solution) const {
    const auto device_of = [&](const std::string& name) -> const devices::Device* {
        const auto found = device_map_.find(device_key(name));
        return found == device_map_.end() ? nullptr : found->second.get();
    };
    DenseVector values;
    for (const auto& value : read_device_values(device_values_, device_of, solution)) {
        values.push_back(value.value_or(std::numeric_limits<Real>::quiet_NaN()));
    }
    return values;
}

// What another element names must exist: an error with the line of `device`
std::shared_ptr<devices::Device> CircuitGraph::named_by(const devices::Device& device, const std::string& name) const {
    const auto found = device_map_.find(device_key(name));
    if (found == device_map_.end()) {
        throw LineError(fmt::format("{}: no element is named {}", device.name(), name), device.netlist_line());
    }
    return found->second;
}

void CircuitGraph::resolve_controlled_source_references() {
    // Resolve control voltage source references for CCCS and CCVS
    for (auto& device : devices_) {
        if (device->type() == DeviceType::ISWITCH) {
            auto& current_switch = static_cast<devices::Switch&>(*device);
            const auto branch = current_branch(current_switch.control_vsource_name());
            if (!branch) {
                throw LineError(fmt::format("{}: the control {} is not a voltage source of the circuit",
                                            device->name(), current_switch.control_vsource_name()),
                                device->netlist_line());
            }
            current_switch.set_control_branch_id(*branch);
            continue;
        }
        if (device->type() == DeviceType::BEHAVIORAL_SOURCE) {
            // The branch of each source whose current the expression reads,
            // I(name): a source whose current is an unknown of the circuit
            // (voltage_sources_: V, E, H and voltage-form B), as for F and H.
            // For any other element with terminals the parser has put a 0 V
            // source in series and named that one here (its
            // read_current_probes); what reaches this error is a K line, an
            // element of another scope, or a name no element has
            auto bsource = std::dynamic_pointer_cast<devices::BehavioralSource>(device);
            if (!bsource || bsource->controlling_sources().empty()) {
                continue;
            }
            std::vector<BranchId> branches;
            for (const auto& source : bsource->controlling_sources()) {
                const auto branch = current_branch(source);
                if (!branch) {
                    const bool exists = device_map_.contains(device_key(source));
                    throw LineError(fmt::format(
                        "{}: I({}) reads the current into the first terminal of an element of "
                        "the B source's own .SUBCKT or of the top level; {}",
                        bsource->name(), source,
                        exists ? fmt::format("{} is not one (a K line has no terminal)", source)
                                : fmt::format("no element is named {}", source)), device->netlist_line());
                }
                branches.push_back(*branch);
            }
            bsource->set_controlling_branches(std::move(branches));
            continue;
        }
        if (device->type() == DeviceType::CCCS) {
            auto cccs = std::dynamic_pointer_cast<devices::CCCS>(device);
            if (!cccs) {
                throw std::runtime_error("Failed to cast CCCS device");
            }

            // Find controlling voltage source
            std::string control_name = cccs->control_vsource_name();
            auto control_device = named_by(*device, control_name);

            // Try VoltageSource first
            auto vsource = std::dynamic_pointer_cast<devices::VoltageSource>(control_device);
            if (vsource) {
                cccs->set_control_branch_id(vsource->branch_id());
                spdlog::debug("CCCS {}: resolved control '{}' → branch_id={}",
                             cccs->name(), control_name, vsource->branch_id());
                continue;
            }

            // Not a voltage source
            throw LineError(
                fmt::format("CCCS {}: control device '{}' is not a voltage source",
                           cccs->name(), control_name), device->netlist_line());
        }

        if (device->type() == DeviceType::CCVS) {
            auto ccvs = std::dynamic_pointer_cast<devices::CCVS>(device);
            if (!ccvs) {
                throw std::runtime_error("Failed to cast CCVS device");
            }

            // Find controlling voltage source
            std::string control_name = ccvs->control_vsource_name();
            auto control_device = named_by(*device, control_name);

            // Try VoltageSource first
            auto vsource = std::dynamic_pointer_cast<devices::VoltageSource>(control_device);
            if (vsource) {
                ccvs->set_control_branch_id(vsource->branch_id());
                spdlog::debug("CCVS {}: resolved control '{}' → branch_id={}",
                             ccvs->name(), control_name, vsource->branch_id());
                continue;
            }

            // Not a voltage source
            throw LineError(
                fmt::format("CCVS {}: control device '{}' is not a voltage source",
                           ccvs->name(), control_name), device->netlist_line());
        }
    }

    spdlog::debug("Resolved all controlled source references");
}

void CircuitGraph::resolve_mutual_inductance_references() {
    // Resolve inductor references for MutualInductance devices
    for (auto& device : devices_) {
        if (device->type() == DeviceType::MUTUAL_INDUCTANCE) {
            auto mutual = std::dynamic_pointer_cast<devices::MutualInductance>(device);
            if (!mutual) {
                throw std::runtime_error("Failed to cast MutualInductance device");
            }

            // Find L1 (first inductor)
            std::string l1_name = mutual->inductor1_name();
            auto l1_device = named_by(*device, l1_name);
            if (l1_device->type() != DeviceType::INDUCTOR) {
                throw LineError(
                    fmt::format("MutualInductance {}: {} is not an inductor",
                               mutual->name(), l1_name), device->netlist_line());
            }

            // Find L2 (second inductor)
            std::string l2_name = mutual->inductor2_name();
            auto l2_device = named_by(*device, l2_name);
            if (l2_device->type() != DeviceType::INDUCTOR) {
                throw LineError(
                    fmt::format("MutualInductance {}: {} is not an inductor",
                               mutual->name(), l2_name), device->netlist_line());
            }

            // Set inductor pointers
            mutual->set_inductors(l1_device.get(), l2_device.get());

            spdlog::debug("MutualInductance {}: resolved L1={}, L2={}, M={:.3e}H",
                         mutual->name(), l1_name, l2_name, mutual->mutual_inductance());
        }
    }

    // Inductors that two or more K lines couple among themselves form one
    // group, whose inductance matrix is inverted as a whole
    // (MutualInductance::CoupledGroup): the inductors joined by K lines,
    // found by union-find, in the order the K lines name them
    std::vector<std::shared_ptr<devices::MutualInductance>> mutuals;
    for (auto& device : devices_) {
        if (device->type() == DeviceType::MUTUAL_INDUCTANCE) {
            mutuals.push_back(std::dynamic_pointer_cast<devices::MutualInductance>(device));
        }
    }
    std::vector<const devices::Device*> inductors;
    std::map<const devices::Device*, std::size_t> index_of;
    auto index = [&](const devices::Device* d) {
        auto [it, inserted] = index_of.try_emplace(d, inductors.size());
        if (inserted) inductors.push_back(d);
        return it->second;
    };
    std::vector<std::pair<std::size_t, std::size_t>> pairs;
    for (const auto& k : mutuals) {
        pairs.emplace_back(index(get_device(k->inductor1_name()).get()),
                           index(get_device(k->inductor2_name()).get()));
    }
    std::vector<std::size_t> parent(inductors.size());
    for (std::size_t i = 0; i < parent.size(); ++i) parent[i] = i;
    std::function<std::size_t(std::size_t)> find = [&](std::size_t i) {
        return parent[i] == i ? i : (parent[i] = find(parent[i]));
    };
    for (const auto& [a, b] : pairs) parent[find(a)] = find(b);
    std::map<std::size_t, std::vector<std::size_t>> k_of_root;
    for (std::size_t m = 0; m < mutuals.size(); ++m) k_of_root[find(pairs[m].first)].push_back(m);
    for (const auto& [root, ks] : k_of_root) {
        if (ks.size() < 2) {
            mutuals[ks.front()]->clear_group();  // a pair keeps its own stamps
            continue;
        }
        auto group = std::make_shared<devices::MutualInductance::CoupledGroup>();
        std::map<std::size_t, std::size_t> local;
        auto local_index = [&](std::size_t global) {
            auto [it, inserted] = local.try_emplace(global, group->inductors.size());
            if (inserted) group->inductors.push_back(inductors[global]);
            return it->second;
        };
        for (const std::size_t m : ks) {
            const std::size_t i = local_index(pairs[m].first);
            const std::size_t j = local_index(pairs[m].second);
            group->couplings.push_back({i, j, mutuals[m].get()});
        }
        for (std::size_t n = 0; n < ks.size(); ++n) {
            mutuals[ks[n]]->set_group(group, n == 0);
        }
        spdlog::debug("Coupled inductors: {} K lines couple {} inductors, stamped by {}", ks.size(),
                      group->inductors.size(), mutuals[ks.front()]->name());
    }

    spdlog::debug("Resolved all mutual inductance references");
}

//==============================================================================
// Subcircuit Management
//==============================================================================

SubcircuitRegistry& CircuitGraph::subcircuits() {
    return *subcircuits_;
}

const SubcircuitRegistry& CircuitGraph::subcircuits() const {
    return *subcircuits_;
}

//==============================================================================
// Subcircuit Expansion
//==============================================================================

void CircuitGraph::expand_subcircuit_instance(const std::string& instance_name) {
    // Find the instance
    const auto& instances = subcircuits_->get_instances();
    auto inst_it = std::find_if(instances.begin(), instances.end(),
        [&](const SubcircuitInstance& inst) {
            return inst.instance_name == instance_name;
        });

    if (inst_it == instances.end()) {
        throw std::runtime_error(fmt::format(
            "Subcircuit instance '{}' not found", instance_name));
    }

    // A copy: the nested instances of the body are added to the same vector
    const SubcircuitInstance instance = *inst_it;

    // Get subcircuit definition
    const SubcircuitDefinition& definition = subcircuits_->get_subcircuit(instance.subcircuit_type);

    // Verify pin count matches
    if (instance.connected_nodes.size() != definition.pins.size()) {
        throw LineError(fmt::format(
            "Subcircuit instance '{}' has {} pins, but definition '{}' expects {} pins",
            instance_name, instance.connected_nodes.size(),
            definition.name, definition.pins.size()), instance.instance_line);
    }

    // Create pin mapping: internal_pin_name -> external_node_name. Node
    // names are compared without case (fold_node_name), as in add_node, so
    // a pin or a .GLOBAL node matches the body however either is written
    std::map<std::string, std::string> pin_mapping;
    for (size_t i = 0; i < definition.pins.size(); ++i) {
        pin_mapping[fold_node_name(definition.pins[i])] = instance.connected_nodes[i];
    }
    std::set<std::string> global_nodes;
    for (const auto& global : subcircuits_->get_global_nodes()) {
        global_nodes.insert(fold_node_name(global));
    }

    spdlog::debug("Expanding subcircuit instance '{}' of type '{}'",
                  instance_name, definition.name);

    if (!subcircuit_line_reader_) {
        throw std::runtime_error(fmt::format(
            "Subcircuit instance '{}': no reader for subcircuit bodies (the netlist parser sets one)",
            instance_name));
    }

    // Perform parameter substitution
    // Merges instance parameters with default parameters and evaluates {expression} patterns
    std::vector<SubstitutedLine> expanded_lines = definition.substitute_parameters(
        instance.instance_params, subcircuit_line_reader_->global_params(),
        subcircuit_line_reader_->global_functions(), subcircuit_line_reader_->random_numbers());

    // The circuit's node for a node of the body: a pin's external node, a
    // global node, ground, or the node of this instance, X1.n1
    auto map_node = [&](const std::string& node) -> std::string {
        const std::string folded = fold_node_name(node);
        auto pin_it = pin_mapping.find(folded);
        if (pin_it != pin_mapping.end()) {
            return pin_it->second;
        }
        if (global_nodes.count(folded) > 0) {
            return node;
        }
        if (is_ground_name(node)) {
            return std::string(NODE_GND_NAME);
        }
        return instance_name + "." + node;
    };

    // Each element line of the body, as the parser reads a line of the top
    // level (SubcircuitLineReader)
    for (const auto& [line, parameters, line_number] : expanded_lines) {
        const auto first = line.find_first_not_of(" \t");
        if (first == std::string::npos || line[first] == '*') {
            continue;
        }
        subcircuit_line_reader_->read(*this, line, definition.name, instance_name, map_node,
                                      line_number, parameters, instance.copies);
    }

    spdlog::info("Subcircuit instance '{}' expanded successfully ({} internal devices)",
                 instance_name, definition.internal_netlist_lines.size());
}

void CircuitGraph::expand_all_subcircuits() try {
    // Nested subcircuit expansion with iterative approach

    // 1. Check for circular references and get topological sort order
    auto sorted_definitions = subcircuits_->check_circular_references();

    if (!sorted_definitions.empty()) {
        spdlog::debug("Subcircuit expansion order (topological sort): {}",
                      fmt::join(sorted_definitions, " -> "));
    }

    // 2. Get initial instances
    const auto& initial_instances = subcircuits_->get_instances();

    if (initial_instances.empty()) {
        spdlog::debug("No subcircuit instances to expand");
        add_node_shunts();
        if (after_expansion_) after_expansion_(*this);
        return;
    }

    spdlog::info("Expanding {} initial subcircuit instance(s)", initial_instances.size());

    // 3. Iterative expansion: expand instances, which may register new nested instances
    std::set<std::string> expanded_instances;
    bool has_new_instances = true;
    int iteration = 0;
    // Use centralized constant from constants.hpp
    constexpr int MAX_ITERATIONS = core::MAX_SUBCIRCUIT_ITERATIONS;

    while (has_new_instances && iteration < MAX_ITERATIONS) {
        has_new_instances = false;

        // Make a copy of the current instances to avoid iterator invalidation
        // (expansion may call add_instance(), causing vector reallocation)
        std::vector<SubcircuitInstance> current_instances = subcircuits_->get_instances();

        spdlog::trace("Expansion iteration {}: {} total instances, {} already expanded",
                     iteration, current_instances.size(), expanded_instances.size());

        for (const auto& instance : current_instances) {
            // Skip if already expanded
            if (expanded_instances.contains(instance.instance_name)) {
                continue;
            }

            // Expand this instance (may register new nested X instances)
            spdlog::debug("Expanding instance '{}' (type: {})",
                         instance.instance_name, instance.subcircuit_type);

            expand_subcircuit_instance(instance.instance_name);
            expanded_instances.insert(instance.instance_name);
            has_new_instances = true;

            // New nested instances may have been added during expansion
        }

        ++iteration;
    }

    if (iteration >= MAX_ITERATIONS) {
        throw std::runtime_error(fmt::format(
            "Subcircuit expansion exceeded maximum iterations ({}). "
            "Check for excessive nesting or circular references.", MAX_ITERATIONS));
    }

    spdlog::info("Subcircuit expansion completed in {} iteration(s), {} instance(s) expanded",
                iteration, expanded_instances.size());

    // The controlling sources of F and H and the inductors of K that the
    // expansion added, as the parser resolves those of the top level
    resolve_controlled_source_references();
    resolve_mutual_inductance_references();
    add_node_shunts();
    if (after_expansion_) after_expansion_(*this);
} catch (const LineError& error) {
    // The parser knows the file of the line
    if (subcircuit_line_reader_) subcircuit_line_reader_->refuse(error.what(), error.line);
    throw;
}

void CircuitGraph::set_node_shunt_capacitance(Real capacitance) {
    node_shunt_capacitance_ = capacitance;
    add_node_shunts();
}

std::set<NodeId> CircuitGraph::behind_probes() const {
    std::set<NodeId> behind;
    for (const auto& source : voltage_sources_) {
        if (is_probe(source->name())) behind.insert(source->nodes().at(1));
    }
    return behind;
}

bool CircuitGraph::is_internal_node(const std::string& node) const {
    const auto separator = node.rfind('#');
    return separator != std::string::npos && device_map_.contains(device_key(node.substr(0, separator)));
}

std::vector<std::string> CircuitGraph::netlist_nodes(const std::vector<std::uint32_t>& rows, std::size_t limit) const {
    std::vector<std::string> names;
    const auto behind = behind_probes();
    for (const auto row : rows) {
        if (names.size() == limit) break;
        if (row >= num_nodes() - 1 || behind.contains(row + 1)) continue;
        const auto& node = node_names_.at(row + 1);
        if (!is_internal_node(node)) names.push_back(node);
    }
    return names;
}

void CircuitGraph::add_node_shunts() {
    if (!(node_shunt_capacitance_ > 0.0)) return;
    // Behind a probe of a current lies the net before it, which has its capacitor
    const auto behind = behind_probes();
    for (; num_shunted_nodes_ < node_names_.size(); ++num_shunted_nodes_) {
        const std::string node = node_names_[num_shunted_nodes_];
        if (!is_internal_node(node) && !behind.contains(get_node_id(node))) add_capacitor("cshunt#" + node, node, "0", node_shunt_capacitance_);
    }
}

} // namespace kirimaspice::circuit
