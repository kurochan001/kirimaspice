// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/parser/inspected_lines.hpp
// What the reader of a netlist hands to the command inspect besides the circuit
#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace kirimaspice::parser {

/// The lines of the top level as they are read: those that no .IF leaves out,
/// each with its continuation lines. The bodies stand in the definitions of the
/// subcircuits.
struct InspectedLines {
    struct Line {
        std::string text;
        std::size_t number;          ///< in the netlist with its included files
        std::size_t subcircuit = 0;  ///< the line of the .SUBCKT around it; 0 at the top level
    };
    std::vector<Line> elements;
    std::vector<Line> directives;  ///< also those inside a .SUBCKT
};

} // namespace kirimaspice::parser
