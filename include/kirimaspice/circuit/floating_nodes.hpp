// Copyright (c) 2027 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include "kirimaspice/devices/ground_path.hpp"

#include <string>
#include <vector>

namespace kirimaspice::circuit {

class CircuitGraph;

/// The groups of nodes from which no path leads to ground, found from the
/// elements (Device::current_paths), not from values or a factorization
/// (docs/spec/FLOATING_NODES.md, rule 1). In the order of the netlist, and so are
/// the nodes of each. Empty when every node has a path.
std::vector<devices::GroundPath::Group> floating_groups(const CircuitGraph& circuit, devices::Device::Flow flow);

/// Nodes as a message names them: "a, b and 3 others"
std::string names_of(const CircuitGraph& circuit, const std::vector<NodeId>& nodes);

}  // namespace kirimaspice::circuit
