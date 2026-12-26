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

namespace kirimaspice::circuit {
class CircuitGraph;
}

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

// The currents that the directives with outputs read (.PRINT, .SAVE, .PROBE,
// .MEASURE, .FOUR, .TF, .SENS, .WCASE and others, and those commands of a
// .CONTROL block): i(<element>) for the first terminal of any element,
// i(<element>,<terminal>) with its number, its letter or the name of a
// subcircuit's pin, id(M1), ic(Q1) and so on, ix(X1:<pin>), and ngspice's
// @m1[id], and v1#branch for i(V1). A path leads into instances, X1.R1. The current goes into the
// element, as ngspice-47's .probe gives it. Returns the netlist with each of
// them as i(<label>), and in SimulationConfig::output_probes the terminals
// that need a 0 V source. .OPTIONS SAVECURRENTS does the same for every
// terminal of every element, those in instances too, but the pins of the X
// lines, as in ngspice-47 (run 2026-12-26). Any other @m1[gm] is an operating value of the
// element, for SimulationConfig::device_values. What names no terminal stays
// as it is, for the warning of its directive.
std::string read_output_probes(const std::string& content, SimulationConfig& config);

/// Adds the signals of .PROBE to those of .SAVE, when there are any: without
/// them the output files hold every signal
void add_probe_signals(const circuit::CircuitGraph& circuit, SimulationConfig& config);

/// A 0 V source for a current of read_output_probes
struct OutputProbe {
    std::vector<std::string> tokens;  ///< its line, or its name alone when apply_current_probe has put it in already
    std::string label;                ///< what the outputs call its current (CircuitGraph::label_branch)
};

/// Puts the probes of an element into its line: each probed terminal goes to a
/// node of its own, <name>#i<terminal>, and the source v_<name> (the first
/// terminal) or v_<name>_<terminal> from the net to it. element: the name with
/// those of its instances; probed: whether apply_current_probe has one there
std::vector<OutputProbe> apply_output_probes(std::vector<std::string>& tokens, const std::string& element, bool probed,
                                             const SimulationConfig& config);

}  // namespace kirimaspice::parser
