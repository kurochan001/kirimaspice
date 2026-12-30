// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Objectives, variables and limits for .WCASE and .OPTIMIZE.
#include "directives.hpp"
#include "kirimaspice/util/string_utils.hpp"
#include "kirimaspice/util/units.hpp"

#include <fmt/format.h>
#include <algorithm>
#include <optional>
#include <string_view>
#include <utility>

namespace kirimaspice::parser {

using util::parse_value_with_unit;

// MAX or MIN of .WCASE and .OPTIMIZE, in either case: whether it is MAX
static bool parse_maximize(const std::string& word, std::string_view directive, std::string_view expected,
                           const ParseState& state) {
    if (util::equals_icase(word, "MAX") || util::equals_icase(word, "MAXIMIZE")) return true;
    if (util::equals_icase(word, "MIN") || util::equals_icase(word, "MINIMIZE")) return false;
    throw ParseError(fmt::format("Invalid {} objective: {} (expected {})", directive, word, expected),
                     state.line_number);
}

// The text after `key` (as "VAR=") at the start of a word, in either case
static std::optional<std::string> value_after(const std::string& word, std::string_view key) {
    if (word.size() < key.size() || !util::equals_icase(word.substr(0, key.size()), key)) return std::nullopt;
    return word.substr(key.size());
}

static std::vector<std::string> split_at(const std::string& text, char separator) {
    std::vector<std::string> parts(1);
    for (const char c : text) {
        if (c == separator) {
            parts.emplace_back();
        } else {
            parts.back() += c;
        }
    }
    return parts;
}

// A parameter that .WCASE varies or .OPTIMIZE searches stands on the line once: of two
// the last value would hold in every run, whatever limits the other has
template<class Entry>
static void require_one_of(const std::string& name, const std::vector<Entry>& before, std::string Entry::*name_of,
                           const std::string& what, const ParseState& state) {
    if (std::ranges::any_of(before, [&](const Entry& entry) { return util::equals_icase(entry.*name_of, name); })) {
        throw ParseError(fmt::format("Invalid {}: {} is given twice", what, name), state.line_number);
    }
}

void parse_wcase_directive(const std::vector<std::string>& tokens, ParseState& state) {
    // Parse .WCASE directive (Worst-case analysis)
    // Syntax: .WCASE <DC|TRAN|AC> <output> <MAX|MIN> [VAR=<parameter>:<deviation>%[,...]] ...
    // Example: .WCASE DC v(out) MAX
    // Example: .WCASE AC bandwidth MIN VAR=r1:10%,X1.C1.capacitance:20%
    if (tokens.size() < 4) {
        throw ParseError("Invalid .WCASE syntax: .WCASE <DC|TRAN|AC> <output> <MAX|MIN> [VAR=<parameter>:<deviation>%,...]",
                         state.line_number);
    }

    WorstCaseConfig wcase;
    wcase.enabled = true;
    if (util::equals_icase(tokens[1], "DC")) {
        wcase.analysis_type = WorstCaseConfig::AnalysisType::DC;
    } else if (util::equals_icase(tokens[1], "TRAN") || util::equals_icase(tokens[1], "TRANSIENT")) {
        wcase.analysis_type = WorstCaseConfig::AnalysisType::TRAN;
    } else if (util::equals_icase(tokens[1], "AC")) {
        wcase.analysis_type = WorstCaseConfig::AnalysisType::AC;
    } else {
        throw ParseError(fmt::format("Invalid .WCASE analysis type: {} (expected DC, TRAN, or AC)", tokens[1]),
                         state.line_number);
    }
    wcase.output_variable = tokens[2];
    wcase.objective = parse_maximize(tokens[3], ".WCASE", "MAX or MIN", state) ? WorstCaseConfig::Objective::MAXIMIZE
                                                                              : WorstCaseConfig::Objective::MINIMIZE;

    for (std::size_t i = 4; i < tokens.size(); ++i) {
        const auto list = value_after(tokens[i], "VAR=");
        if (!list) {
            throw ParseError(fmt::format("Invalid .WCASE word: {} (expected VAR=<parameter>:<deviation>%)", tokens[i]),
                             state.line_number);
        }
        for (const auto& entry : split_at(*list, ',')) {
            const auto parts = split_at(entry, ':');
            if (parts.size() != 2 || parts[0].empty() || parts[1].size() < 2 || !parts[1].ends_with('%')) {
                throw ParseError(fmt::format("Invalid .WCASE VAR format: {} (expected <parameter>:<deviation>%)", entry),
                                 state.line_number);
            }
            WorstCaseConfig::ParameterVariation variation;
            variation.parameter_name = parts[0];
            variation.deviation_percent = parse_value_with_unit(parts[1].substr(0, parts[1].size() - 1));
            if (!(variation.deviation_percent >= 0.0 && variation.deviation_percent <= 100.0)) {
                throw ParseError(fmt::format("Invalid .WCASE deviation: {}% (must be 0-100%)",
                                             variation.deviation_percent), state.line_number);
            }
            require_one_of(variation.parameter_name, wcase.variations, &WorstCaseConfig::ParameterVariation::parameter_name,
                           ".WCASE VAR", state);
            wcase.variations.push_back(std::move(variation));
        }
    }
    if (state.config->wcase.enabled) state.config->earlier_wcase.push_back(std::move(state.config->wcase));
    state.config->wcase = std::move(wcase);
}

void parse_optimize_directive(const std::vector<std::string>& tokens, ParseState& state) {
    // Parse .OPTIMIZE directive (Circuit optimization)
    // Syntax: .OPTIMIZE <algorithm> OBJECTIVE=<output> <MIN|MAX|TARGET=<value>> PARAM=<name>:<init>:<lb>:<ub> ...
    //         [CONSTRAINT=<output>:<lb>:<ub>] ... [TOL=<relative tolerance>]
    // Example: .OPTIMIZE COBYLA OBJECTIVE=v(out) MAX PARAM=R1.resistance:1k:100:10k
    if (tokens.size() < 4) {
        throw ParseError("Invalid .OPTIMIZE syntax: .OPTIMIZE <algorithm> OBJECTIVE=<output> <MIN|MAX|TARGET=<value>> "
                         "PARAM=<name>:<init>:<lb>:<ub> ...", state.line_number);
    }

    OptimizerConfig optimizer;
    optimizer.enabled = true;
    if (util::equals_icase(tokens[1], "COBYLA")) {
        optimizer.algorithm = OptimizerConfig::Algorithm::COBYLA;
    } else if (util::equals_icase(tokens[1], "BOBYQA")) {
        optimizer.algorithm = OptimizerConfig::Algorithm::BOBYQA;
    } else if (util::equals_icase(tokens[1], "SLSQP")) {
        optimizer.algorithm = OptimizerConfig::Algorithm::SLSQP;
    } else if (util::equals_icase(tokens[1], "NELDERMEAD") || util::equals_icase(tokens[1], "NELDER-MEAD")) {
        optimizer.algorithm = OptimizerConfig::Algorithm::NELDERMEAD;
    } else {
        throw ParseError(fmt::format("Invalid .OPTIMIZE algorithm: {} (expected COBYLA, BOBYQA, SLSQP, or NELDERMEAD)",
                                     tokens[1]), state.line_number);
    }

    const auto objective = value_after(tokens[2], "OBJECTIVE=");
    if (!objective || objective->empty()) {
        throw ParseError("Invalid .OPTIMIZE syntax: missing OBJECTIVE=<output>", state.line_number);
    }
    optimizer.objective_measure = *objective;
    if (const auto target = value_after(tokens[3], "TARGET=")) {
        optimizer.objective = OptimizerConfig::Objective::TARGET;
        optimizer.target = parse_value_with_unit(*target);
    } else {
        const bool maximize = parse_maximize(tokens[3], ".OPTIMIZE", "MAX, MIN or TARGET=<value>", state);
        optimizer.objective = maximize ? OptimizerConfig::Objective::MAXIMIZE : OptimizerConfig::Objective::MINIMIZE;
    }

    for (std::size_t i = 4; i < tokens.size(); ++i) {
        if (const auto definition = value_after(tokens[i], "PARAM=")) {
            // "R1.resistance:1k:100:10k"
            const auto parts = split_at(*definition, ':');
            if (parts.size() != 4 || parts[0].empty()) {
                throw ParseError(fmt::format("Invalid .OPTIMIZE PARAM format: {} (expected name:init:lb:ub)", *definition),
                                 state.line_number);
            }
            OptimizerConfig::OptimizationParameter parameter;
            parameter.parameter_name = parts[0];
            parameter.initial_value = parse_value_with_unit(parts[1]);
            parameter.lower_bound = parse_value_with_unit(parts[2]);
            parameter.upper_bound = parse_value_with_unit(parts[3]);
            if (parameter.lower_bound >= parameter.upper_bound) {
                throw ParseError(fmt::format("Invalid .OPTIMIZE PARAM bounds: lb={} >= ub={}",
                                             parameter.lower_bound, parameter.upper_bound), state.line_number);
            }
            require_one_of(parameter.parameter_name, optimizer.parameters, &OptimizerConfig::OptimizationParameter::parameter_name,
                           ".OPTIMIZE PARAM", state);
            optimizer.parameters.push_back(std::move(parameter));
        } else if (const auto limits = value_after(tokens[i], "CONSTRAINT=")) {
            // "power:0:1"; an empty bound is none, "gain:10:"
            const auto parts = split_at(*limits, ':');
            if (parts.size() != 3 || parts[0].empty() || (parts[1].empty() && parts[2].empty())) {
                throw ParseError(fmt::format("Invalid .OPTIMIZE CONSTRAINT format: {} (expected name:lb:ub)", *limits),
                                 state.line_number);
            }
            OptimizerConfig::Constraint constraint;
            constraint.measure_name = parts[0];
            if (!parts[1].empty()) constraint.lower_bound = parse_value_with_unit(parts[1]);
            if (!parts[2].empty()) constraint.upper_bound = parse_value_with_unit(parts[2]);
            if (constraint.lower_bound > constraint.upper_bound) {
                throw ParseError(fmt::format("Invalid .OPTIMIZE CONSTRAINT bounds: lb={} > ub={}",
                                             constraint.lower_bound, constraint.upper_bound), state.line_number);
            }
            optimizer.constraints.push_back(std::move(constraint));
        } else if (const auto tolerance = value_after(tokens[i], "TOL=")) {
            const Real value = parse_value_with_unit(*tolerance);
            if (!(value > 0.0 && value < 1.0)) {
                throw ParseError(fmt::format("Invalid .OPTIMIZE TOL: {} (expected between 0 and 1)", *tolerance),
                                 state.line_number);
            }
            optimizer.tolerances.xtol_rel = optimizer.tolerances.ftol_rel = value;
        } else {
            throw ParseError(fmt::format("Invalid .OPTIMIZE word: {} (expected PARAM=, CONSTRAINT= or TOL=)", tokens[i]),
                             state.line_number);
        }
    }
    if (optimizer.parameters.empty()) {
        throw ParseError(".OPTIMIZE requires at least one PARAM=...", state.line_number);
    }
    if (state.config->optimizer.enabled) state.config->earlier_optimizer.push_back(std::move(state.config->optimizer));
    state.config->optimizer = std::move(optimizer);
}

} // namespace kirimaspice::parser
