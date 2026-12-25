// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The 0 V sources that the parser puts in series with the terminals of
// elements whose current the netlist reads.

#pragma once

#include "kirimaspice/core/types.hpp"

#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace kirimaspice::parser {

// The current probes of the netlist (SimulationConfig::current_probes). A B
// expression reads the current of an element as I(name): directly for a
// voltage source, an E or H source and a voltage-form B source, whose
// current is an unknown of the circuit, and for any other element with
// terminals through a 0 V source in series with its first terminal, as
// ngspice-45.2 does (v_r1 between in and in_vmeas_0 for I(R1) of
// R1 in 0 1k; run 2026-11-28). This finds the elements that need one, in
// each scope: an I(name) in a .SUBCKT names an element of that body. A K
// line has no terminal, and a name no element of the scope has gets none;
// both are errors of CircuitGraph::resolve_controlled_source_references.
void read_current_probes(const std::string& content, SimulationConfig& config);

// Puts the current probes of a scope (its table of read_current_probes) into
// a line of that scope. In a B line, each I(name) of a probed element reads
// the probe instead, I(v_name). The line of a probed element takes the
// probe's node, <node>_vmeas_<k>, in place of its first node, and the
// probe's own line, v_<name> <node> <node>_vmeas_<k> 0, is returned, to be
// read after it: the current into the element's first terminal is the
// probe's branch current.
std::optional<std::vector<std::string>> apply_current_probe(std::vector<std::string>& tokens,
                                                            const std::map<std::string, std::size_t>& probes);

}  // namespace kirimaspice::parser
