// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/parser/semiconductors.hpp
// The element lines of diodes, transistors, switches and thyristors
#pragma once

#include "parse_state.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace kirimaspice::parser {

std::size_t diode_model_index(const std::vector<std::string>& tokens, const SimulationConfig& config);
void parse_diode_device(const std::vector<std::string>& tokens, const std::string& dev_name, ParseState& state);
bool is_switch_line(const std::vector<std::string>& tokens);
/// Whether the model of an M line is known and a card of type VDMOS
bool is_power_mosfet_line(const std::vector<std::string>& tokens, const SimulationConfig& config);
void parse_current_switch_device(const std::vector<std::string>& tokens, const std::string& dev_name,
                                 ParseState& state);
void parse_scr_device(const std::vector<std::string>& tokens, const std::string& dev_name, ParseState& state);
void parse_triac_device(const std::vector<std::string>& tokens, const std::string& dev_name, ParseState& state);
void parse_jfet_device(const std::vector<std::string>& tokens, const std::string& dev_name,
                       ParseState& state);
void parse_mesfet_device(const std::vector<std::string>& tokens, const std::string& dev_name, ParseState& state);
std::size_t bjt_model_index(const std::vector<std::string>& tokens, const SimulationConfig& config);
void parse_bjt_device(const std::vector<std::string>& tokens, const std::string& dev_name, ParseState& state);
std::size_t mosfet_model_index(const std::vector<std::string>& tokens,
                               const SimulationConfig& config);
void parse_mosfet_device(const std::vector<std::string>& tokens, const std::string& dev_name, const std::string& line, ParseState& state);

} // namespace kirimaspice::parser
