// Copyright (c) 2027 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "kirimaspice/circuit/floating_nodes.hpp"

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/devices/current_source.hpp"

#include <fmt/format.h>
#include <fmt/ranges.h>

#include <algorithm>
#include <map>
#include <numeric>
#include <utility>

namespace kirimaspice::circuit {

namespace {

/// Sets of nodes, each named by its first node. Ground is the first of all.
class NodeSets {
public:
    explicit NodeSets(std::uint32_t count) : parent_(count) { std::iota(parent_.begin(), parent_.end(), NodeId{}); }

    NodeId of(NodeId node) {
        while (parent_[node] != node) node = parent_[node] = parent_[parent_[node]];
        return node;
    }

    void join(NodeId a, NodeId b) {
        const auto [first, last] = std::minmax({of(a), of(b)});
        parent_[last] = first;
    }

private:
    std::vector<NodeId> parent_;
};

/// A weight for some sets of nodes; the others have 0
using Weights = std::map<NodeId, Real>;

void add(Weights& to, const Weights& weights, Real factor) {
    for (const auto& [set, weight] : weights) {
        if ((to[set] += factor * weight) == 0.0) to.erase(set);
    }
}

}  // namespace

std::string names_of(const CircuitGraph& circuit, const std::vector<NodeId>& nodes) {
    constexpr std::size_t kNamed = 2;
    std::vector<std::uint32_t> rows;
    for (const NodeId node : nodes) rows.push_back(node - 1);
    const auto names = circuit.netlist_nodes(rows, rows.size());
    if (names.empty()) return circuit.unknown_name(rows.front());  // all inside a device
    std::string text = fmt::format("{}", fmt::join(names.begin(), names.begin() + std::min(names.size(), kNamed + 1), ", "));
    if (names.size() > kNamed + 1) text = fmt::format("{}, {} and {} others", names[0], names[1], names.size() - kNamed);
    return text;
}

// Weigh the nodes so that the current of every path adds up to 0 over them,
// and ground with 0. Kirchhoff's laws of the nodes, added up with such weights,
// say nothing: each choice of weights is a voltage that they leave open. Paths
// between two nodes give both the same weight, so that only sets of nodes are
// left. A current that goes and returns (a line at DC) is one equation for the
// weights of up to four sets. What the equations leave free is a group.
std::vector<devices::GroundPath::Group> floating_groups(const CircuitGraph& circuit, devices::Device::Flow flow) {
    NodeSets sets(circuit.num_nodes());
    std::vector<devices::Device::CurrentPath> loops;
    for (const auto& device : circuit.get_devices()) {
        for (const auto& path : device->current_paths(flow)) {
            if (path.back) loops.push_back(path);
            else sets.join(path.from, path.to);
        }
    }

    // The weight of a set by those of the free ones
    std::map<NodeId, Weights> bound;
    const auto weights_of = [&](NodeId node) {
        const NodeId set = sets.of(node);
        if (set == NODE_GND) return Weights{};
        const auto at = bound.find(set);
        return at == bound.end() ? Weights{{set, 1.0}} : at->second;
    };
    for (const auto& loop : loops) {
        Weights sum = weights_of(loop.from);
        add(sum, weights_of(loop.to), -1.0);
        add(sum, weights_of(loop.back->first), 1.0);
        add(sum, weights_of(loop.back->second), -1.0);
        if (sum.empty()) continue;
        // The last set is bound, so that the first ones of the netlist are free
        const auto [last, weight] = *sum.rbegin();
        sum.erase(last);
        Weights of_last;
        add(of_last, sum, -1.0 / weight);
        for (auto& [set, weights] : bound) {
            const auto at = weights.find(last);
            if (at == weights.end()) continue;
            const Real factor = at->second;
            weights.erase(at);
            add(weights, of_last, factor);
        }
        bound[last] = std::move(of_last);
    }

    std::map<NodeId, devices::GroundPath::Group> groups;
    for (NodeId node = 1; node < circuit.num_nodes(); ++node) {
        for (const auto& [set, weight] : weights_of(node)) {
            auto& group = groups[set];
            if (group.nodes.empty()) group.node = set;
            group.nodes.push_back(node);
        }
    }
    if (groups.empty()) return {};
    for (const auto& device : circuit.get_devices()) {
        const auto* source = dynamic_cast<const devices::CurrentSource*>(device.get());
        if (!source) continue;
        // Its current leaves the circuit at np and comes back at nn
        Weights into = weights_of(source->nn());
        add(into, weights_of(source->np()), -1.0);
        for (const auto& [set, share] : into) groups[set].feeds.push_back({source, share});
    }
    std::vector<devices::GroundPath::Group> result;
    for (auto& [set, group] : groups) {
        group.names = names_of(circuit, group.nodes);
        result.push_back(std::move(group));
    }
    return result;
}

}  // namespace kirimaspice::circuit
