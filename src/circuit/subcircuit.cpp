// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/circuit/subcircuit.cpp
#include "kirimaspice/circuit/subcircuit.hpp"
#include "kirimaspice/core/constants.hpp"
#include "kirimaspice/util/expression_constants.hpp"
#include "kirimaspice/util/expression_functions.hpp"
#include "kirimaspice/util/expression_names.hpp"
#include "kirimaspice/util/string_utils.hpp"
#include "kirimaspice/util/units.hpp"
#include <algorithm>
#include <optional>
#include <cctype>
#include <charconv>
#include <stdexcept>
#include <regex>
#include <sstream>
#include <fmt/format.h>
#include <exprtk.hpp>

namespace kirimaspice::circuit {

//==============================================================================
// Instance lines
//==============================================================================

InstanceLineParts split_instance_line(const std::vector<std::string>& tokens) {
    InstanceLineParts parts;
    // The keyword PARAMS: before the parameters is optional, as in ngspice
    const auto is_params_keyword = [](const std::string& token) {
        return util::equals_icase(token, "PARAMS:");
    };
    std::size_t type_index = 0;
    for (std::size_t i = tokens.size(); i-- > 1;) {
        if (tokens[i].find('=') == std::string::npos && !is_params_keyword(tokens[i])) {
            type_index = i;
            break;
        }
    }
    if (type_index == 0) {
        return parts;
    }
    parts.type = tokens[type_index];
    parts.nodes.assign(tokens.begin() + 1, tokens.begin() + static_cast<std::ptrdiff_t>(type_index));
    for (std::size_t i = type_index + 1; i < tokens.size(); ++i) {
        if (is_params_keyword(tokens[i])) {
            continue;
        }
        const auto eq = tokens[i].find('=');
        std::string name = tokens[i].substr(0, eq);
        std::transform(name.begin(), name.end(), name.begin(),
                       [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        parts.assignments.emplace_back(std::move(name), tokens[i].substr(eq + 1));
    }
    return parts;
}

//==============================================================================
// SubcircuitRegistry Implementation
//==============================================================================

void SubcircuitRegistry::register_subcircuit(const SubcircuitDefinition& def) {
    // Convert name to upper case for case-insensitive lookup
    std::string name_upper = def.name;
    std::transform(name_upper.begin(), name_upper.end(), name_upper.begin(), ::toupper);

    // Check for duplicate definition
    if (definitions_.find(name_upper) != definitions_.end()) {
        throw std::runtime_error(fmt::format(
            "Subcircuit '{}' is already defined (line {})",
            def.name, def.definition_line));
    }

    // Store definition
    definitions_[name_upper] = def;
}

bool SubcircuitRegistry::has_subcircuit(const std::string& name) const {
    std::string name_upper = name;
    std::transform(name_upper.begin(), name_upper.end(), name_upper.begin(), ::toupper);
    return definitions_.find(name_upper) != definitions_.end();
}

const SubcircuitDefinition& SubcircuitRegistry::get_subcircuit(const std::string& name) const {
    std::string name_upper = name;
    std::transform(name_upper.begin(), name_upper.end(), name_upper.begin(), ::toupper);

    auto it = definitions_.find(name_upper);
    if (it == definitions_.end()) {
        throw std::runtime_error(fmt::format("Subcircuit '{}' is not defined", name));
    }

    return it->second;
}

void SubcircuitRegistry::add_instance(const SubcircuitInstance& instance) {
    // Verify that the subcircuit type is defined
    if (!has_subcircuit(instance.subcircuit_type)) {
        throw std::runtime_error(fmt::format(
            "Subcircuit instance '{}' references undefined subcircuit type '{}' (line {})",
            instance.instance_name, instance.subcircuit_type, instance.instance_line));
    }

    // An instance name, as an element name, is used once (CircuitGraph::
    // register_device); a second X1 would otherwise not be expanded
    for (const auto& other : instances_) {
        if (util::equals_icase(other.instance_name, instance.instance_name)) {
            throw std::runtime_error(fmt::format(
                "Element '{}' is already defined (line {})", instance.instance_name,
                instance.instance_line));
        }
    }

    instances_.push_back(instance);
}

std::vector<std::string> SubcircuitRegistry::check_circular_references() const {
    // Build dependency graph: subcircuit_name -> list of used subcircuits
    std::map<std::string, std::vector<std::string>> dependencies;

    for (const auto& [name, def] : definitions_) {
        dependencies[name] = {};

        // The type of each instance line in the body, itself included: a
        // definition that holds an instance of itself never ends
        for (const auto& line : def.internal_netlist_lines) {
            const auto first = line.find_first_not_of(" \t");
            if (first == std::string::npos || std::toupper(static_cast<unsigned char>(line[first])) != 'X') {
                continue;
            }
            std::string type = split_instance_line(util::split_netlist_line(line)).type;
            std::transform(type.begin(), type.end(), type.begin(),
                           [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
            if (has_subcircuit(type)) {
                dependencies[name].push_back(type);
            }
        }
    }

    // Topological sort using DFS (post-order traversal)
    std::map<std::string, int> visited;  // 0=unvisited, 1=visiting, 2=visited
    std::vector<std::string> path;       // Current DFS path (for error messages)
    std::vector<std::string> sorted_order;  // Post-order result (leaves last)

    // Initialize all nodes as unvisited
    for (const auto& [name, _] : definitions_) {
        visited[name] = 0;
    }

    // Perform DFS from each unvisited node
    for (const auto& [name, _] : definitions_) {
        if (visited[name] == 0) {
            dfs_topological_sort(name, visited, dependencies, sorted_order, path);
        }
    }

    // Reverse to get dependency order (leaves first)
    std::reverse(sorted_order.begin(), sorted_order.end());

    return sorted_order;
}

void SubcircuitRegistry::dfs_topological_sort(
    const std::string& subckt_name,
    std::map<std::string, int>& visited,
    const std::map<std::string, std::vector<std::string>>& dependencies,
    std::vector<std::string>& result,
    std::vector<std::string>& path,
    int depth) const {

    // Check recursion depth to prevent stack overflow
    if (depth > core::MAX_SUBCIRCUIT_DEPTH) {
        throw std::runtime_error(fmt::format(
            "Subcircuit nesting depth exceeded maximum ({}) at '{}'. "
            "Check for excessive nesting.",
            core::MAX_SUBCIRCUIT_DEPTH, subckt_name));
    }

    // Mark as visiting
    visited[subckt_name] = 1;
    path.push_back(subckt_name);

    // Visit all dependencies
    if (dependencies.find(subckt_name) != dependencies.end()) {
        for (const auto& dep : dependencies.at(subckt_name)) {
            if (visited[dep] == 1) {
                // Circular reference detected!
                // Build cycle path from the point where cycle starts
                std::string cycle_path;
                bool in_cycle = false;
                for (const auto& node : path) {
                    if (node == dep) {
                        in_cycle = true;
                    }
                    if (in_cycle) {
                        if (!cycle_path.empty()) {
                            cycle_path += " -> ";
                        }
                        cycle_path += node;
                    }
                }
                cycle_path += " -> " + dep;

                throw std::runtime_error(fmt::format(
                    "Circular subcircuit reference detected: {}", cycle_path));
            }

            // Recursively visit unvisited dependencies
            if (visited[dep] == 0) {
                dfs_topological_sort(dep, visited, dependencies, result, path, depth + 1);
            }
        }
    }

    // Mark as visited (post-order: after all dependencies)
    visited[subckt_name] = 2;
    path.pop_back();

    // Add to result in post-order (leaves will be last)
    result.push_back(subckt_name);
}

//==============================================================================
// SubcircuitDefinition Parameter Substitution
//==============================================================================

namespace {

/// The B line `line` with the names of `scope` (upper case) written as their
/// values in its expression, the text after its first V= or I= token, or
/// nothing for a line that is not a B source with an expression. The name and
/// the nodes are kept as written, also a node with a parameter's name.
std::optional<std::string> substitute_behavioral_expression(
    const std::string& line, const std::map<std::string, Real>& scope) {
    const auto first = line.find_first_not_of(" \t");
    if (first == std::string::npos || (line[first] != 'B' && line[first] != 'b')) {
        return std::nullopt;
    }
    const std::vector<std::string> tokens = util::split_netlist_line(line);
    for (std::size_t i = 3; i < tokens.size(); ++i) {
        const std::string& token = tokens[i];
        if (token.size() < 2 || token[1] != '=' ||
            (std::toupper(static_cast<unsigned char>(token[0])) != 'V' &&
             std::toupper(static_cast<unsigned char>(token[0])) != 'I')) {
            continue;
        }
        std::string expression = token.substr(2);
        for (std::size_t j = i + 1; j < tokens.size(); ++j) {
            expression += " " + tokens[j];
        }
        std::string out;
        for (std::size_t j = 0; j < i; ++j) {
            out += tokens[j] + " ";
        }
        out += token.substr(0, 2);
        out += util::substitute_parameter_names(expression, [&](const std::string& name) -> std::optional<Real> {
            std::string key = name;
            std::transform(key.begin(), key.end(), key.begin(),
                           [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
            const auto it = scope.find(key);
            return it == scope.end() ? std::nullopt : std::optional<Real>(it->second);
        });
        return out;
    }
    return std::nullopt;
}

}  // namespace

std::vector<SubstitutedLine> SubcircuitDefinition::substitute_parameters(
    const std::map<std::string, Real>& instance_params,
    const std::map<std::string, Real>& global_params,
    const std::map<std::string, std::string>& functions,
    const RandomNumbers& random) const {

    // Names are not case-sensitive, as in ExprTk, so each is kept in upper
    // case: RV and rv are one parameter.
    const auto upper = [](std::string param_name) {
        std::transform(param_name.begin(), param_name.end(), param_name.begin(),
                       [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        return param_name;
    };
    // The parameters as far as they are known: in the end, those that the
    // lines of the body see
    std::map<std::string, Real> scope;

    // The same constants and .FUNC functions as at the top level, added
    // first as there; the functions' bodies see this instance's parameters
    util::ExpressionFunctions netlist_functions(functions, {}, &random);
    auto evaluate = [&](const std::string& expression) -> Real {
        netlist_functions.set_parameters(scope);
        exprtk::symbol_table<Real> symbol_table;
        for (const auto& constant : util::kExpressionConstants) {
            symbol_table.add_constant(constant.name, constant.value);
        }
        netlist_functions.add_to(symbol_table);
        for (const auto& [param_name, value] : scope) {
            symbol_table.add_constant(param_name, value);
        }

        exprtk::expression<Real> expr;
        expr.register_symbol_table(symbol_table);
        exprtk::parser<Real> parser;
        if (!parser.compile(netlist_functions.prepare(expression), expr)) {
            throw std::runtime_error(fmt::format(
                "Failed to parse parameter expression '{{{}}}' in subcircuit '{}': {}",
                expression, name, parser.error()));
        }
        return expr.value();
    };

    // NAME=value or NAME={expression}, as on a global .PARAM line
    static const std::regex assignment(R"(([A-Za-z_][A-Za-z0-9_]*)\s*=\s*(\{[^}]*\}|[^\s{}=]+))");
    const auto is_directive = [](const std::string& line, std::string_view directive) {
        const auto first = line.find_first_not_of(" \t");
        return first != std::string::npos && line.size() - first >= directive.size() &&
               util::equals_icase(line.substr(first, directive.size()), directive) &&
               (line.size() == first + directive.size() ||
                std::isspace(static_cast<unsigned char>(line[first + directive.size()])));
    };
    const auto is_param_line = [&](const std::string& line) { return is_directive(line, ".PARAM"); };

    // The definitions of each name, in order: the default of the .SUBCKT
    // line, then the .PARAM lines of the body
    std::map<std::string, std::vector<std::string>> definitions;
    for (const auto& [key, text] : default_expressions) {
        definitions[upper(key)].push_back(text);
    }
    for (const auto& line : internal_netlist_lines) {
        if (!is_param_line(line)) {
            continue;
        }
        // Every character after .PARAM belongs to an assignment: what none
        // takes, such as x={1k without its closing brace, is an error, as on
        // a global .PARAM line, not dropped
        std::string rest = line.substr(line.find_first_not_of(" \t") + 6);
        rest = std::regex_replace(rest, assignment, " ");
        const auto bad = rest.find_first_not_of(" \t,");
        if (bad != std::string::npos) {
            throw std::runtime_error(fmt::format(
                "Cannot read '{}' of a .PARAM line in subcircuit '{}'", rest.substr(bad), name));
        }
        for (auto it = std::sregex_iterator(line.begin(), line.end(), assignment);
             it != std::sregex_iterator(); ++it) {
            definitions[upper((*it)[1].str())].push_back((*it)[2].str());
        }
    }

    // A parameter of the instance hides the global one of its name, with the
    // definition from which that one draws its random numbers
    const auto hide_global = [&](const std::string& key) { netlist_functions.redrawn().erase(key); };
    for (const auto& [key, value] : global_params) {
        scope[upper(key)] = value;
    }
    for (const auto& [key, value] : default_params) {
        if (!default_expressions.contains(key)) {
            scope[upper(key)] = value;
            hide_global(upper(key));
        }
    }
    for (const auto& [key, value] : instance_params) {
        scope[upper(key)] = value;
        hide_global(upper(key));
    }

    // What is left to evaluate of each name: its last definition, after those
    // it is written in terms of. The X line's value stands for every
    // definition that does not name itself (ngspice-42 gives a body with
    // .param q=2k the 7k of q=7k on the X line; run 2026-12-18).
    struct Pending {
        std::string name;
        std::vector<std::string> steps;
        std::optional<Real> before;  // the name's value that the first step sees
    };
    std::vector<Pending> pending;
    for (const auto& [key, texts] : definitions) {
        const auto names_itself = [&key = key](const std::string& text) {
            bool found = false;
            (void)util::substitute_parameter_names(text, [&](const std::string& word) {
                found = found || util::equals_icase(word, key);
                return std::optional<Real>();
            });
            return found;
        };
        auto first = texts.end();
        while (first != texts.begin() && names_itself(*std::prev(first))) {
            --first;
        }
        Pending entry{key, {}, std::nullopt};
        const bool on_instance = std::any_of(instance_params.begin(), instance_params.end(),
            [&key = key](const auto& given) { return util::equals_icase(given.first, key); });
        if (first != texts.begin() && !on_instance) {
            --first;  // a definition of its own starts the name anew
        } else if (const auto outer = scope.find(key); outer != scope.end()) {
            entry.before = outer->second;
        }
        entry.steps.assign(first, texts.end());
        if (!entry.steps.empty()) {
            pending.push_back(std::move(entry));
        }
    }
    // A name that has no value yet is in no scope, so that a definition that
    // uses it waits for it and does not take a global value of that name
    for (const auto& entry : pending) {
        scope.erase(entry.name);
        hide_global(entry.name);
    }
    while (!pending.empty()) {
        std::vector<Pending> waiting;
        std::string error;
        for (auto& entry : pending) {
            auto value = entry.before;
            std::optional<std::string> redrawn;
            try {
                for (const auto& step : entry.steps) {
                    const std::string text = util::substitute_parameter_names(step, [&](const std::string& word) {
                        return util::equals_icase(word, entry.name) ? value : std::nullopt;
                    });
                    // A number or an expression, in braces or not, as on a
                    // global .PARAM line (util::read_parameter_value)
                    value = util::read_parameter_value(text, evaluate);
                    redrawn = netlist_functions.redrawn_definition(text);
                }
                scope[entry.name] = *value;
                if (redrawn) netlist_functions.redrawn()[entry.name] = *redrawn;
            } catch (const std::exception& e) {
                if (error.empty()) {
                    error = fmt::format("Error evaluating .PARAM {} in subcircuit '{}': {}",
                                        entry.name, name, e.what());
                }
                waiting.push_back(std::move(entry));
            }
        }
        if (waiting.size() == pending.size()) {
            throw std::runtime_error(error);
        }
        pending = std::move(waiting);
    }

    std::vector<SubstitutedLine> substituted_lines;
    substituted_lines.reserve(internal_netlist_lines.size());

    // Regular expression to match {expression} patterns
    static const std::regex param_pattern(R"(\{([^}]+)\})");

    for (const auto& line : internal_netlist_lines) {
        if (is_param_line(line)) {
            continue;  // a .PARAM line is not an element
        }

        // A B source's expression is compiled with its node voltages when
        // the line is read (CircuitGraph::add_behavioral_source), so its
        // braces are not evaluated here: the names of this instance's
        // parameters are written as their values, in braces or not, as
        // ngspice-45.2 reads B1 o 0 V={g*V(i)} and V=g*V(i) in a body.
        if (auto behavioral = substitute_behavioral_expression(line, scope)) {
            substituted_lines.push_back({std::move(*behavioral), scope});
            continue;
        }

        auto words_begin = std::sregex_iterator(line.begin(), line.end(), param_pattern);
        auto words_end = std::sregex_iterator();

        if (words_begin == words_end) {
            // No parameters to substitute
            substituted_lines.push_back({line, {}});
            continue;
        }

        // Replace each {expression} by its value
        std::string replaced_line;
        size_t last_pos = 0;
        for (std::sregex_iterator i = words_begin; i != words_end; ++i) {
            std::smatch m = *i;
            std::string expression = m[1].str();  // Content inside {}

            // Add text before the match
            replaced_line += line.substr(last_pos, m.position() - last_pos);

            try {
                Real result = evaluate(expression);

                // Write the value in its shortest form that reads back as the
                // same double, so that no digits are lost (std::to_chars)
                char buffer[64];
                const auto written = std::to_chars(buffer, buffer + sizeof(buffer), result);
                replaced_line.append(buffer, written.ptr);

            } catch (const std::exception& e) {
                throw std::runtime_error(fmt::format(
                    "Error evaluating parameter expression '{{{}}}' in subcircuit '{}': {}",
                    expression, name, e.what()));
            }

            last_pos = m.position() + m.length();
        }

        // Add remaining text after last match
        replaced_line += line.substr(last_pos);
        substituted_lines.push_back({replaced_line, {}});
    }

    // An element may stand before the card it uses
    std::stable_partition(substituted_lines.begin(), substituted_lines.end(),
                          [&](const SubstitutedLine& line) { return is_directive(line.text, ".MODEL"); });
    return substituted_lines;
}

} // namespace kirimaspice::circuit
