// Copyright (c) 2027 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include "kirimaspice/devices/device.hpp"
#include "kirimaspice/devices/device_evaluation_error.hpp"

#include <array>
#include <functional>
#include <set>
#include <string>
#include <vector>

namespace kirimaspice::devices {

/// Current sources feed nodes from where the current cannot go on
class FloatingCurrentError : public DeviceEvaluationError {
public:
    using DeviceEvaluationError::DeviceEvaluationError;
};

class CurrentSource;

/// What keeps the nodes at a voltage that have no path to ground
/// (docs/spec/FLOATING_NODES.md): 1 Tohm from one node of each such group. The
/// circuit adds it where there is a group (circuit::CircuitGraph::prepare).
///
/// The currents that enter a group add up to 0 but for those of current sources
/// (Device::current_paths). Without one the node has 0 V with any conductance,
/// and the group is the better solved the larger that is: beside 1 kS in the
/// group, 1 pS is lost in the rounding. So it is 1 S there, and 1 pS where a
/// current source feeds the group.
class GroundPath final : public Device {
public:
    static constexpr Real kConductance = 1e-12;    ///< [S]
    static constexpr Real kLargestCurrent = 1e-9;  ///< What it may carry, at 1 kV [A]

    /// A current source that feeds a group, and what part of its current does
    struct Feed {
        const CurrentSource* source;
        Real share;
    };
    struct Group {
        NodeId node;                ///< The one with the conductance
        std::vector<NodeId> nodes;  ///< All, in the order of the netlist
        std::vector<Feed> feeds;
        std::string names;          ///< Of the nodes, for a message
    };

    explicit GroundPath(DeviceId id) : Device(id, "ground path", DeviceType::GROUND_PATH) {}

    void set_groups(Flow flow, std::vector<Group> groups);
    const std::vector<Group>& groups(Flow flow) const { return groups_[index(flow)]; }

    /// An operating point that holds nodes at a voltage (.IC) needs no path
    /// from their groups
    /// @param held whether a node is held
    void leave_held(const std::function<bool(NodeId)>& held);

    /// The nodes of the groups that get a path, without those that an answer
    /// has had before
    std::vector<NodeId> newly_held(Flow flow);
    /// Nor those of the same circuit at another point of a sweep
    void continue_from(const Device& other) override;

    const std::vector<NodeId>& nodes() const override { return nodes_; }
    std::vector<CurrentPath> current_paths(Flow) const override { return {}; }

    /// @throws FloatingCurrentError where a path would carry more than it may
    void stamp_dc_linear(MNASystem& mna, const DenseVector&) const override;
    void stamp_dc_nonlinear(MNASystem&, const DenseVector&) const override {}
    void stamp_transient(MNASystem& mna, const DenseVector&, Real, IntegrationMethod,
                         const BDFCoefficients* = nullptr, const TR_BDF2_Coefficients* = nullptr) const override;
    /// At frequency 0 no current flows through a capacitance
    void stamp_ac(ComplexMNASystem& sys, Real omega, const DenseVector&) const override;
    /// For poles and zeros, whose equation has the capacitances beside it: a
    /// node that only they reach has a pole at 0. 1 pS in every group, since the
    /// input may be a current into it.
    void stamp_small_signal(MNASystem& mna) const;

    bool is_linear() const override { return true; }
    bool is_static() const override;
    bool is_dynamic() const override { return false; }
    bool rhs_rows_covered_by_matrix() const override { return true; }

private:
    static std::size_t index(Flow flow) { return flow == Flow::STEADY ? 0 : 1; }
    static Real conductance(const Group& group) { return group.feeds.empty() ? 1.0 : kConductance; }
    void require_small_current(const Group& group, Flow flow) const;

    std::array<std::vector<Group>, 2> groups_;
    std::vector<bool> held_;  // of the groups at DC
    std::set<NodeId> told_;   // newly_held
    std::vector<NodeId> nodes_;
};

}  // namespace kirimaspice::devices
