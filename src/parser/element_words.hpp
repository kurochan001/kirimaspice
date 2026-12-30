// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/parser/element_words.hpp
// Which words of an element line are its nodes, the elements that it names
// and its model. The lines of a subcircuit's body are renamed by it
// (rename_body_line), and the command inspect gives the places of these words.
#pragma once

#include "kirimaspice/core/types.hpp"

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kirimaspice::parser {

std::size_t osdi_module_index(const std::vector<std::string>& tokens, std::size_t line_number);

struct ElementWords {
    char type = 0;                      ///< the letter of the element, in upper case
    /// The line; the POLY form and the pins of an A element in words of their own
    std::vector<std::string> tokens;
    std::vector<std::size_t> nodes;     ///< in `tokens`, in the order of the line
    std::vector<std::size_t> elements;  ///< the controlling sources of F, H and W, the inductors of K
    std::size_t model = 0;              ///< where the line has it at a place of its own; else 0
    bool expression = false;            ///< the line has the form of a behavioral source
    bool poly = false;

    /// What the k-th of the nodes is called: d, g, s and b of a MOSFET, + and - of a
    /// resistor. Those of an X line have numbers, as the subcircuit names its pins.
    std::string terminal(std::size_t k) const;
};

/// `config` has the models that the line sees.
/// @throws ParseError for a line that no element has
ElementWords element_words(std::vector<std::string> tokens, const SimulationConfig& config, std::size_t line_number);

/// The names of the terminals of an element of that letter, in the order of its
/// line. S is the switch, whose line has four; an SCR has three.
std::span<const std::string_view> terminal_names(char letter);

} // namespace kirimaspice::parser
