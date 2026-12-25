// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/parser/directives.hpp
// The lines that begin with a dot
#pragma once

#include "parse_state.hpp"

#include "kirimaspice/parser/control_alterations.hpp"

#include <string>
#include <vector>

namespace kirimaspice::parser {

void parse_ac_directive(const std::vector<std::string>& tokens, ParseState& state);
void parse_sp_directive(const std::vector<std::string>& tokens, ParseState& state);
void parse_noise_directive(const std::vector<std::string>& tokens, ParseState& state);
bool parse_dc_directive(const std::vector<std::string>& tokens, ParseState& state);
bool parse_tran_directive(const std::vector<std::string>& tokens, ParseState& state);
bool run_control_analysis(const std::string& directive, const std::vector<std::string>& args,
                          std::size_t line_number, parser::ExpressionEvaluator& evaluator, SimulationConfig& config,
                          circuit::CircuitGraph& circuit, ControlAlterations& edits);
void parse_options_directive(const std::vector<std::string>& tokens, ParseState& state);
void parse_ic_directive(const std::vector<std::string>& tokens, ParseState& state);
void parse_nodeset_directive(const std::vector<std::string>& tokens, ParseState& state);
void parse_print_directive(const std::vector<std::string>& tokens, ParseState& state);
void parse_probe_directive(const std::vector<std::string>& tokens, ParseState& state);
void parse_save_directive(const std::vector<std::string>& tokens, ParseState& state);
void parse_global_directive(const std::vector<std::string>& tokens, ParseState& state);
StepConfig read_step_config(const std::vector<std::string>& tokens, std::size_t line_number);
Real first_step_value(const StepConfig& step);
void parse_step_directive(const std::vector<std::string>& tokens, ParseState& state);
void parse_sens_directive(const std::vector<std::string>& tokens, ParseState& state);
void parse_measure_directive(const std::vector<std::string>& tokens, ParseState& state);
void parse_temp_directive(const std::vector<std::string>& tokens, ParseState& state);
void parse_mc_directive(const std::vector<std::string>& tokens, ParseState& state);
void parse_tf_directive(const std::vector<std::string>& tokens, ParseState& state);
void parse_four_directive(const std::vector<std::string>& tokens, ParseState& state);
void parse_pz_directive(const std::vector<std::string>& tokens, ParseState& state);
void parse_disto_directive(const std::vector<std::string>& tokens, ParseState& state);
void make_port(const std::string& source, Real number, const std::string& np, const std::string& nn,
               Real z0, ParseState& state);
void parse_port_directive(const std::vector<std::string>& tokens, ParseState& state);
void parse_wcase_directive(const std::vector<std::string>& tokens, ParseState& state);
void parse_optimize_directive(const std::vector<std::string>& tokens, ParseState& state);
void parse_func_directive(const std::string& line, ParseState& state);

} // namespace kirimaspice::parser
