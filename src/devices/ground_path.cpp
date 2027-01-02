// Copyright (c) 2027 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "kirimaspice/devices/ground_path.hpp"

#include "kirimaspice/devices/current_source.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

namespace kirimaspice::devices {

void GroundPath::set_groups(Flow flow, std::vector<Group> groups) {
    groups_[index(flow)] = std::move(groups);
    held_.assign(groups_[index(Flow::STEADY)].size(), false);
    nodes_.clear();
    for (const auto& of_flow : groups_) {
        for (const Group& group : of_flow) {
            if (!std::ranges::contains(nodes_, group.node)) nodes_.push_back(group.node);
        }
    }
}

void GroundPath::leave_held(const std::function<bool(NodeId)>& held) {
    const auto& groups = groups_[index(Flow::STEADY)];
    for (std::size_t k = 0; k < groups.size(); ++k) held_[k] = std::ranges::any_of(groups[k].nodes, held);
}

std::vector<NodeId> GroundPath::newly_held(Flow flow) {
    std::vector<NodeId> nodes;
    const auto& groups = groups_[index(flow)];
    for (std::size_t k = 0; k < groups.size(); ++k) {
        if (flow == Flow::STEADY && held_[k]) continue;
        std::ranges::copy_if(groups[k].nodes, std::back_inserter(nodes), [&](NodeId node) { return !told_.contains(node); });
    }
    std::ranges::sort(nodes);  // the order of the netlist
    nodes.erase(std::ranges::unique(nodes).begin(), nodes.end());  // a node of two groups
    told_.insert(nodes.begin(), nodes.end());
    return nodes;
}

void GroundPath::continue_from(const Device& other) {
    const auto& told = static_cast<const GroundPath&>(other).told_;
    told_.insert(told.begin(), told.end());
}

void GroundPath::require_small_current(const Group& group, Flow flow) const {
    Real current = 0.0;
    for (const Feed& feed : group.feeds) current += feed.share * feed.source->present_value();
    if (std::abs(current) <= kLargestCurrent) return;
    const bool at_dc = flow == Flow::STEADY;
    throw FloatingCurrentError(fmt::format(
        "{:.3g} A flows into {}, from where no {}path leads to ground{}", current, group.names, at_dc ? "DC " : "",
        at_dc ? ": there is no operating point (UIC starts a transient without one, and .IC gives a voltage)" : ""));
}

void GroundPath::stamp_dc_linear(MNASystem& mna, const DenseVector&) const {
    const auto& groups = groups_[index(Flow::STEADY)];
    for (std::size_t k = 0; k < groups.size(); ++k) {
        if (held_[k]) continue;
        require_small_current(groups[k], Flow::STEADY);
        mna.G.add_entry(groups[k].node - 1, groups[k].node - 1, conductance(groups[k]));
    }
}

void GroundPath::stamp_transient(MNASystem& mna, const DenseVector&, Real, IntegrationMethod, const BDFCoefficients*,
                                 const TR_BDF2_Coefficients*) const {
    for (const Group& group : groups_[index(Flow::CHANGING)]) {
        require_small_current(group, Flow::CHANGING);
        mna.G.add_entry(group.node - 1, group.node - 1, conductance(group));
    }
}

void GroundPath::stamp_ac(ComplexMNASystem& sys, Real omega, const DenseVector&) const {
    for (const Group& group : groups_[index(omega == 0.0 ? Flow::STEADY : Flow::CHANGING)]) {
        sys.Y.add_entry(group.node - 1, group.node - 1, Complex(conductance(group)));
    }
}

void GroundPath::stamp_small_signal(MNASystem& mna) const {
    for (const Group& group : groups_[index(Flow::CHANGING)]) {
        mna.G.add_entry(group.node - 1, group.node - 1, kConductance);
    }
}

bool GroundPath::is_static() const {
    // The current into a group is looked at for each step
    return std::ranges::all_of(groups_[index(Flow::CHANGING)], [](const Group& group) { return group.feeds.empty(); });
}

}  // namespace kirimaspice::devices
