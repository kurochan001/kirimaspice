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
void parse_pss_directive(const std::vector<std::string>& tokens, ParseState& state);
bool parse_tran_directive(const std::vector<std::string>& tokens, ParseState& state);
bool run_control_analysis(const std::string& directive, const std::vector<std::string>& args,
                          LineNumber line, parser::ExpressionEvaluator& evaluator, SimulationConfig& config,
                          circuit::CircuitGraph& circuit, ControlAlterations& edits);

/// A word of an .OPTIONS line: the name in lower case, and the value as
/// written. A switch alone, ADAPTIVE_STEP, has the value 1, as a flag of
/// ngspice or PSpice is on when it is named; another option alone has none.
struct OptionText {
    std::string name;
    std::string value;
};
OptionText split_option(const std::string& token);

/// Whether a switch is off: ADAPTIVE_STEP=0. With another value or none it is on.
bool is_off(const OptionText& option);

/// Whether the option is ngspice's SAVECURRENTS, or one of its forms that add
/// the inner currents of one MOSFET model, SAVECURRENTS_BSIM4
/// (read_output_probes)
bool saves_currents(const std::string& name);
/// Returns the names that are no options, for a message.
std::vector<std::string> parse_options_directive(const std::vector<std::string>& tokens, ParseState& state);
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
/// `command`: of meas in a .CONTROL block, which takes SP too, by the rules of AC
void parse_measure_directive(const std::vector<std::string>& tokens, ParseState& state, bool command = false);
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
