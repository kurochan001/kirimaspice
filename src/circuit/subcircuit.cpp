// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/circuit/subcircuit.cpp
#include "kirimaspice/circuit/subcircuit.hpp"
#include "kirimaspice/circuit/behavioral_lines.hpp"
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
#include <string_view>
#include <regex>
#include <sstream>
#include <fmt/format.h>
#include <fmt/ranges.h>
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
            "Subcircuit '{}' is already defined", def.name));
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

void SubcircuitRegistry::alter_parameter(const std::string& subcircuit, const std::string& name,
                                         const std::string& text) {
    const auto it = definitions_.find(util::to_upper_copy(subcircuit));
    if (it == definitions_.end()) throw std::runtime_error(fmt::format("Subcircuit '{}' is not defined", subcircuit));
    it->second.altered_params[util::to_upper_copy(name)] = text;
}

void SubcircuitRegistry::add_instance(const SubcircuitInstance& instance) {
    // Verify that the subcircuit type is defined
    if (!has_subcircuit(instance.subcircuit_type)) {
        throw std::runtime_error(fmt::format(
            "Subcircuit instance '{}' references undefined subcircuit type '{}'",
            instance.instance_name, instance.subcircuit_type));
    }

    // An instance name, as an element name, is used once (CircuitGraph::
    // register_device); a second X1 would otherwise not be expanded
    for (const auto& other : instances_) {
        if (util::equals_icase(other.instance_name, instance.instance_name)) {
            throw std::runtime_error(fmt::format(
                "Element '{}' is already defined", instance.instance_name));
        }
    }

    instances_.push_back(instance);
}

std::vector<std::string> SubcircuitRegistry::check_circular_references() const {
    // Build dependency graph: subcircuit_name -> the subcircuits that it uses, each with its line
    std::map<std::string, std::vector<std::pair<std::string, std::size_t>>> dependencies;

    for (const auto& [name, def] : definitions_) {
        dependencies[name] = {};

        // The type of each instance line in the body, itself included: a
        // definition that holds an instance of itself never ends
        for (std::size_t i = 0; i < def.internal_netlist_lines.size(); ++i) {
            const auto& line = def.internal_netlist_lines[i];
            const auto first = line.find_first_not_of(" \t");
            if (first == std::string::npos || std::toupper(static_cast<unsigned char>(line[first])) != 'X') {
                continue;
            }
            std::string type = split_instance_line(util::split_netlist_line(line)).type;
            std::transform(type.begin(), type.end(), type.begin(),
                           [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
            if (has_subcircuit(type)) {
                dependencies[name].emplace_back(
                    type, i < def.internal_line_numbers.size() ? def.internal_line_numbers[i] : def.definition_line);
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
    const std::map<std::string, std::vector<std::pair<std::string, std::size_t>>>& dependencies,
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
        for (const auto& [dep, line] : dependencies.at(subckt_name)) {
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

                throw LineError(fmt::format(
                    "Circular subcircuit reference detected: {}", cycle_path), line);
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

// Whether the first word of a line is `directive`
bool is_directive(const std::string& line, std::string_view directive) {
    const auto first = line.find_first_not_of(" \t");
    return first != std::string::npos && line.size() - first >= directive.size() &&
           util::equals_icase(line.substr(first, directive.size()), directive) &&
           (line.size() == first + directive.size() ||
            std::isspace(static_cast<unsigned char>(line[first + directive.size()])));
}

// NAME=value or NAME={expression}, as on a global .PARAM line
const std::regex& parameter_assignment() {
    static const std::regex assignment(R"(([A-Za-z_][A-Za-z0-9_]*)\s*=\s*(\{[^}]*\}|[^\s{}=]+))");
    return assignment;
}

}  // namespace

bool SubcircuitDefinition::defines_parameter(const std::string& param_name) const {
    return has_parameter(util::to_upper_copy(param_name)) ||
           std::ranges::any_of(internal_netlist_lines, [&](const std::string& line) {
               if (!is_directive(line, ".PARAM")) return false;
               const std::sregex_iterator first(line.begin(), line.end(), parameter_assignment());
               return std::any_of(first, std::sregex_iterator(),
                                  [&](const auto& match) { return util::equals_icase(match[1].str(), param_name); });
           });
}

bool SubcircuitDefinition::uses_parameter(const std::string& param_name) const {
    const auto reads = [&](const std::string& text) { return util::reads_name(text, param_name); };
    // What a .PARAM line of the body assigns, the X line replaces
    return has_parameter(param_name) || defines_parameter(param_name) ||
           std::any_of(internal_netlist_lines.begin(), internal_netlist_lines.end(), reads) ||
           std::any_of(default_expressions.begin(), default_expressions.end(),
                       [&](const auto& entry) { return reads(entry.second); });
}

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

        return netlist_functions.evaluate(expression, symbol_table, fmt::format(
            "Failed to parse parameter expression '{{{}}}' in subcircuit '{}'", expression, name));
    };

    const std::regex& assignment = parameter_assignment();
    const auto is_param_line = [&](const std::string& line) { return is_directive(line, ".PARAM"); };

    const auto line_of = [&](std::size_t index) {
        return index < internal_line_numbers.size() ? internal_line_numbers[index] : definition_line;
    };

    // The definitions of each name, in order: the default of the .SUBCKT
    // line, then the .PARAM lines of the body
    struct Definition {
        std::string text;
        std::size_t line;
    };
    std::map<std::string, std::vector<Definition>> definitions;
    for (const auto& [key, text] : default_expressions) {
        definitions[upper(key)].push_back({text, definition_line});
    }
    for (std::size_t i = 0; i < internal_netlist_lines.size(); ++i) {
        const std::string& line = internal_netlist_lines[i];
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
            throw LineError(fmt::format(
                "Cannot read '{}' of a .PARAM line in subcircuit '{}'", rest.substr(bad), name), line_of(i));
        }
        for (auto it = std::sregex_iterator(line.begin(), line.end(), assignment);
             it != std::sregex_iterator(); ++it) {
            definitions[upper((*it)[1].str())].push_back({(*it)[2].str(), line_of(i)});
        }
    }
    auto given = instance_params;
    for (const auto& [key, text] : altered_params) {
        definitions[key] = {{text, definition_line}};
        std::erase_if(given, [&key = key](const auto& entry) { return util::equals_icase(entry.first, key); });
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
    for (const auto& [key, value] : given) {
        scope[upper(key)] = value;
        hide_global(upper(key));
    }

    // What is left to evaluate of each name: its last definition, after those
    // it is written in terms of. The X line's value stands for every
    // definition that does not name itself (ngspice-42 gives a body with
    // .param q=2k the 7k of q=7k on the X line; run 2026-12-18).
    struct Pending {
        std::string name;
        std::vector<Definition> steps;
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
        while (first != texts.begin() && names_itself(std::prev(first)->text)) {
            --first;
        }
        Pending entry{key, {}, std::nullopt};
        const bool on_instance = std::any_of(given.begin(), given.end(),
            [&key = key](const auto& entry) { return util::equals_icase(entry.first, key); });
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
        std::size_t error_line = definition_line;
        for (auto& entry : pending) {
            auto value = entry.before;
            std::optional<std::string> redrawn;
            std::size_t line = definition_line;
            try {
                for (const auto& step : entry.steps) {
                    line = step.line;
                    const std::string text = util::substitute_parameter_names(step.text, [&](const std::string& word) {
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
                    error_line = line;
                }
                waiting.push_back(std::move(entry));
            }
        }
        if (waiting.size() == pending.size()) {
            throw LineError(error, error_line);
        }
        pending = std::move(waiting);
    }

    std::vector<SubstitutedLine> substituted_lines;
    substituted_lines.reserve(internal_netlist_lines.size());

    // `line` with each {expression} replaced by its value
    const auto with_values = [&](const std::string& line, std::size_t line_number) {
        static const std::regex braces(R"(\{([^}]+)\})");
        std::string replaced_line;
        std::size_t last_pos = 0;
        for (auto it = std::sregex_iterator(line.begin(), line.end(), braces); it != std::sregex_iterator(); ++it) {
            const std::string expression = (*it)[1].str();  // Content inside {}
            replaced_line += line.substr(last_pos, static_cast<std::size_t>(it->position()) - last_pos);
            try {
                // Write the value in its shortest form that reads back as the
                // same double, so that no digits are lost (std::to_chars)
                char buffer[64];
                const auto written = std::to_chars(buffer, buffer + sizeof(buffer), evaluate(expression));
                replaced_line.append(buffer, written.ptr);
            } catch (const std::exception& e) {
                throw LineError(fmt::format(
                    "Error evaluating parameter expression '{{{}}}' in subcircuit '{}': {}",
                    expression, name, e.what()), line_number);
            }
            last_pos = static_cast<std::size_t>(it->position() + it->length());
        }
        return replaced_line + line.substr(last_pos);
    };

    for (std::size_t i = 0; i < internal_netlist_lines.size(); ++i) {
        const std::string& line = internal_netlist_lines[i];
        const std::size_t line_number = line_of(i);
        if (is_param_line(line)) {
            continue;  // a .PARAM line is not an element
        }

        // The expression of an element that is given by one (behavioral_lines)
        // is compiled with its node voltages when the line is read
        // (CircuitGraph::add_behavioral_source), so it is not evaluated here:
        // the names of this instance's parameters are written as their values,
        // as ngspice-45.2 reads B1 o 0 V={g*V(i)} and V=g*V(i) in a body. The
        // name and the nodes are kept, also a node with a parameter's name,
        // and so is TEMPER, which the expression reads while an analysis runs.
        auto tokens = util::split_netlist_line(behavioral_line(line));
        const auto form = tokens.empty() ? std::nullopt : behavioral_form(tokens, upper(tokens[0])[0]);
        if (!form) {
            substituted_lines.push_back({with_values(line, line_number), {}, line_number});
            continue;
        }
        for (std::size_t k = 3; k + 1 < tokens.size(); ++k) tokens[k] = with_values(tokens[k], line_number);
        set_behavioral_expression(tokens, util::substitute_parameter_names(
            form->expression, [&](const std::string& parameter) -> std::optional<Real> {
                const auto it = scope.find(upper(parameter));
                return it == scope.end() || it->first == "TEMPER" ? std::nullopt : std::optional(it->second);
            }));
        substituted_lines.push_back({fmt::format("{}", fmt::join(tokens, " ")), scope, line_number});
    }

    // An element may stand before the card it uses
    std::stable_partition(substituted_lines.begin(), substituted_lines.end(),
                          [&](const SubstitutedLine& line) { return is_directive(line.text, ".MODEL"); });
    return substituted_lines;
}

} // namespace kirimaspice::circuit
