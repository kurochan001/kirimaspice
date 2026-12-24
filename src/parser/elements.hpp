// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/parser/elements.hpp
// The element lines
#pragma once

#include "parse_state.hpp"

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace kirimaspice::parser {

// The tokens of a controlled source in the POLY form, E/F/G/H <n+> <n->
// POLY(<n>) <controls> <coefficients>, with POLY(<n>) in one token and each
// control in its own: for E and G, n pairs of nodes, written <a> <b> or
// (<a>,<b>); for F and H, n voltage sources. Nothing for a line in the
// linear form. An error for a dimension that is not a whole number of at
// least 1 or for too few controls.
struct PolyForm {
    std::size_t dimension = 0;
    std::vector<std::string> tokens;  // name, n+, n-, POLY(<n>), controls, coefficients
    std::size_t first_coefficient = 0;
};

void rewrite_behavioral_expression(std::vector<std::string>& tokens, char letter,
                                   const std::function<std::string(const std::string&)>& rewrite);
std::optional<PolyForm> read_poly_form(const std::vector<std::string>& tokens, char letter,
                                       std::size_t line_number);
std::array<std::vector<std::string>, 2> bridge_pins(
        const std::vector<std::string>& tokens, std::size_t line);
ParseError unknown_element_letter(char letter, const std::string& name, std::size_t line);
void parse_element(const std::vector<std::string>& line_tokens, char dev_type,
                   const std::string& dev_name, const std::string& line,
                   ParseState& state);
/// Give the sources that wait for a tran command its times
void resolve_source_times(const std::vector<std::shared_ptr<TimedSourceWaveform>>& sources,
                          const SimulationConfig& config);
std::string map_node_voltages(const std::string& expression,
                              const std::function<std::string(const std::string&)>& map_node,
                              const std::function<std::string(const std::string&)>& map_name,
                              Real copies = 1.0);

} // namespace kirimaspice::parser
