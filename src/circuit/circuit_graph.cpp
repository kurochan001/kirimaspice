// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Nodes, device registration, probes and subcircuit expansion.
#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/circuit/behavioral_lines.hpp"
#include "kirimaspice/circuit/floating_nodes.hpp"
#include "kirimaspice/circuit/subcircuit.hpp"
#include "kirimaspice/core/types.hpp"  // For SimulationConfig and ModelDefinition
#include "kirimaspice/core/constants.hpp"  // For MAX_SUBCIRCUIT_ITERATIONS
#include "kirimaspice/devices/device.hpp"
#include "kirimaspice/devices/ground_path.hpp"
#include "kirimaspice/devices/voltage_source.hpp"
#include "kirimaspice/devices/self_heating.hpp"
#include "kirimaspice/devices/switch.hpp"
#include "kirimaspice/devices/cccs.hpp"
#include "kirimaspice/devices/ccvs.hpp"
#include "kirimaspice/devices/mutual_inductance.hpp"
#include "kirimaspice/devices/behavioral_source.hpp"
#include "kirimaspice/util/ascii.hpp"
#include "kirimaspice/util/string_utils.hpp"

#include <fmt/format.h>
#include <fmt/ranges.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kirimaspice::circuit {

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
        c = util::to_lower(c);
    }
    return folded;
}

void require_node_name(const std::string& name) {
    if (name.find(',') == std::string::npos) return;
    throw std::invalid_argument(fmt::format(
        "the node name '{}' has a comma, and v(a,b) is the voltage between two nodes; only spaces separate the nodes", name));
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

    require_node_name(name);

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
    return num_nodes() - 1 + number_branches();
}

std::uint32_t CircuitGraph::number_branches() const {
    for (const auto& device : devices_) {
        if (!device->own_branch() && device->needs_own_branch()) device->set_own_branch(own_branches_++);
    }
    return num_branches();
}

std::uint32_t CircuitGraph::prepare() const {
    using Flow = devices::Device::Flow;
    auto steady = floating_groups(*this, Flow::STEADY);
    // A node with a path at DC has one in every analysis
    auto changing = steady.empty() ? steady : floating_groups(*this, Flow::CHANGING);
    if (!ground_path_ && !steady.empty()) {
        ground_path_ = std::make_shared<devices::GroundPath>(std::numeric_limits<DeviceId>::max());
        devices_.push_back(ground_path_);
    }
    if (ground_path_) {
        ground_path_->set_groups(Flow::STEADY, std::move(steady));
        ground_path_->set_groups(Flow::CHANGING, std::move(changing));
    }
    return number_branches();
}

void CircuitGraph::tell_floating_nodes(bool at_dc) const {
    if (!ground_path_) return;
    using Flow = devices::Device::Flow;
    const auto nodes = ground_path_->newly_held(at_dc ? Flow::STEADY : Flow::CHANGING);
    if (nodes.empty()) return;
    spdlog::warn("no {}path to ground from {}: 1 Tohm to ground added", at_dc ? "DC " : "", names_of(*this, nodes));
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
    for (const auto& device : devices_) {
        // Counted from the end (devices::Device::own_row)
        if (device->own_branch() && nodes + num_branches() == index + 1 + *device->own_branch()) return "I(" + device->name() + ")";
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
    const DenseVector zero(num_unknowns(), 0.0);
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
    const auto scope = std::make_shared<InstanceScope>();
    scope->around = instance.around;
    std::vector<SubstitutedLine> expanded_lines = definition.substitute_parameters(
        instance.instance_params, subcircuit_line_reader_->global_params(),
        subcircuit_line_reader_->global_functions(), subcircuit_line_reader_->random_numbers(), scope.get());
    const std::size_t instances_before = instances.size();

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
    subcircuits_->set_scope(instances_before, scope);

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
