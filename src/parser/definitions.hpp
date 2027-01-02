// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/parser/definitions.hpp
// The cards of .MODEL and the bodies of .SUBCKT
#pragma once

#include "parse_state.hpp"

#include <optional>
#include <string>
#include <vector>

namespace kirimaspice::parser {

bool keep_card_for_instances(const std::vector<std::string>& tokens, const std::string& line,
                             ParseState& state);
std::optional<DeviceType> known_card_type(const std::vector<std::string>& tokens);
void use_subcircuit_models(SimulationConfig& config, const std::string& subcircuit);
bool has_subcircuit_models(const SimulationConfig& config, const std::string& subcircuit);
void parse_model_directive(const std::vector<std::string>& tokens, ParseState& state);
void parse_subckt_directive(const std::vector<std::string>& tokens, ParseState& state);
void parse_ends_directive(const std::vector<std::string>& tokens, ParseState& state);

} // namespace kirimaspice::parser
