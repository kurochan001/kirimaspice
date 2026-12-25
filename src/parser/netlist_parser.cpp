// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/parser/netlist_parser.cpp
#include "kirimaspice/parser/netlist_parser.hpp"

#include "binned_models.hpp"
#include "control_commands.hpp"
#include "definitions.hpp"
#include "directives.hpp"
#include "elements.hpp"
#include "netlist_text.hpp"
#include "parse_state.hpp"
#include "semiconductors.hpp"

#include "kirimaspice/circuit/behavioral_lines.hpp"
#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/circuit/subcircuit.hpp"
#include "kirimaspice/core/constants.hpp"
#include "kirimaspice/measure/analysis_measures.hpp"
#include "kirimaspice/parser/control_alterations.hpp"
#include "kirimaspice/util/expression_constants.hpp"
#include "kirimaspice/util/expression_functions.hpp"
#include "kirimaspice/util/expression_names.hpp"
#include "kirimaspice/util/quiet_log.hpp"
#include "kirimaspice/util/string_utils.hpp"
#include "kirimaspice/util/units.hpp"

#include <exprtk.hpp>
#include <fmt/ranges.h>  // fmt::join
#include <spdlog/spdlog.h>
#include <tao/pegtl.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string_view>
#include <utility>

namespace kirimaspice::parser {

using util::parse_value_with_unit;
namespace pegtl = tao::pegtl;

namespace grammar {

// Line content (everything except newline)
struct line_content : pegtl::star<pegtl::not_one<'\n', '\r'>> {};

// Line with newline
struct content_line : pegtl::seq<line_content, pegtl::eol> {};

// Netlist structure: first line is title, then other lines, then EOF
struct netlist : pegtl::seq<
    content_line,  // Title line
    pegtl::star<content_line>,  // Other lines
    pegtl::eof
> {};

} // namespace grammar

template<typename Rule>
struct action {};

// The value of a global .PARAM assignment, a number or an expression in
// braces or not (util::read_parameter_value), with the constants of every
// expression, the parameters given and the .FUNC functions
static Real evaluate_param_value(const std::string& value_str, const std::map<std::string, Real>& params,
                                 const SimulationConfig& config) {
    // The constants of every expression, the parameters known so far and
    // the .FUNC functions
    exprtk::symbol_table<Real> symbol_table;
    for (const auto& constant : util::kExpressionConstants) {
        symbol_table.add_constant(constant.name, constant.value);
    }
    for (const auto& [name, value] : params) {
        // Check ExprTk return value
        if (!symbol_table.add_constant(name, value)) {
            spdlog::warn(".PARAM: Failed to add constant '{}' to symbol table", name);
        }
    }

    util::ExpressionFunctions functions(config.global_funcs, params, &config.random);
    functions.add_to(symbol_table);

    auto evaluate = [&](const std::string& expr) -> Real {
        return functions.evaluate(expr, symbol_table, fmt::format("Failed to parse .PARAM expression '{}'", expr));
    };
    return util::read_parameter_value(value_str, evaluate);
}

// Helper function to process a single line
// The global .FUNC and .PARAM lines, read before every other line, as
// ngspice-47 reads them (run 2026-11-21): an element may use a parameter
// defined after it; of two definitions of a name (in any case) the last is
// used, also by the elements before it; and a parameter's expression takes
// the values of the others, whatever their order, so `.param b={a*2}`
// followed by `.param a=3k` gives b = 6k. The definitions are solved by
// evaluating those whose names they use are known, until none is left; one
// that is never solved (an undefined name, a definition by itself) is an
// error at its line. The values set before parsing (initial_params, as a
// sweep sets them) are kept. .PARAM lines in a .SUBCKT are its own
// (SubcircuitDefinition::substitute_parameters); .FUNC lines are global
// wherever they are.
static void read_global_definitions(const std::string& content, ParseState& state) {
    struct Definition {
        std::string name, value;
        std::size_t line;
    };
    std::vector<Definition> definitions;
    std::istringstream input(content);
    std::string line;
    std::size_t line_number = 0;
    int depth = 0;
    bool inside_control = false;
    while (std::getline(input, line)) {
        ++line_number;
        if (line_number == 1) {
            continue;  // the title
        }
        util::trim_inplace(line);
        if (line.empty() || line[0] != '.') {
            continue;
        }
        // Commands in a .CONTROL block do not define netlist parameters.
        if (util::equals_icase(line, ".CONTROL")) {
            inside_control = true;
            continue;
        }
        if (inside_control) {
            inside_control = !util::equals_icase(line, ".ENDC");
            continue;
        }
        const auto tokens = util::split_netlist_line(line);
        if (tokens.empty()) {
            continue;
        }
        std::string directive = tokens[0];
        util::to_upper_inplace(directive);
        state.line_number = line_number;
        if (directive == ".SUBCKT") {
            ++depth;
        } else if (directive == ".ENDS") {
            depth = std::max(0, depth - 1);
        } else if (directive == ".FUNC") {
            parse_func_directive(line, state);
        } else if (directive == ".PARAM" && depth == 0) {
            if (tokens.size() < 2) {
                throw ParseError("Invalid .PARAM syntax: .PARAM name=value [name2=value2 ...]",
                                 line_number);
            }
            for (std::size_t i = 1; i < tokens.size(); ++i) {
                const std::size_t eq = tokens[i].find('=');
                if (eq == std::string::npos) {
                    throw ParseError(fmt::format("Invalid .PARAM assignment '{}': expected name=value",
                                                 tokens[i]),
                                     line_number);
                }
                std::string name = tokens[i].substr(0, eq);
                std::string value = tokens[i].substr(eq + 1);
                util::trim_inplace(name);
                util::trim_inplace(value);
                definitions.push_back({name, value, line_number});
            }
        }
    }

    // The last definition of each name, in the order of the lines
    std::map<std::string, std::size_t> last;
    for (std::size_t i = 0; i < definitions.size(); ++i) {
        std::string key = definitions[i].name;
        util::to_upper_inplace(key);
        last[key] = i;
    }
    if (const auto temperature = last.find(kTemperatureName); temperature != last.end()) {
        spdlog::warn("Line {}: .PARAM {} is not used: the name is that of the circuit's temperature",
                     definitions[temperature->second].line, definitions[temperature->second].name);
    }
    std::set<std::string> fixed;
    for (const auto& [name, value] : state.config->global_params) {
        std::string key = name;
        util::to_upper_inplace(key);
        fixed.insert(key);
    }
    std::vector<std::size_t> pending;
    for (const auto& [key, index] : last) {
        if (!fixed.count(key)) {
            pending.push_back(index);
        }
    }
    std::sort(pending.begin(), pending.end());

    std::map<std::string, Real> known = state.config->global_params;
    std::map<std::size_t, std::string> errors;
    bool progress = true;
    while (!pending.empty() && progress) {
        progress = false;
        std::vector<std::size_t> still;
        for (const std::size_t index : pending) {
            const Definition& d = definitions[index];
            try {
                known[d.name] = evaluate_param_value(d.value, known, *state.config);
                if (state.config->random.normal) {
                    const util::ExpressionFunctions functions(state.config->global_funcs, known,
                                                              &state.config->random);
                    if (const auto definition = functions.redrawn_definition(d.value)) {
                        state.config->random.redrawn[util::to_upper_copy(d.name)] = *definition;
                    }
                }
                progress = true;
            } catch (const std::exception& e) {
                errors[index] = e.what();
                still.push_back(index);
            }
        }
        pending = std::move(still);
    }
    if (!pending.empty()) {
        const Definition& d = definitions[pending.front()];
        throw ParseError(fmt::format("Error evaluating .PARAM {} = {}: {}", d.name, d.value,
                                     errors[pending.front()]),
                         d.line);
    }
    for (const auto& [name, value] : known) {
        state.config->global_params[name] = value;
        state.evaluator->set_variable(name, value);
    }
    // The functions as well, before any line is read: an element value, an
    // .IF condition and a .PARAM expression may call them wherever the
    // .FUNC line is, as in ngspice-45.2 (run 2026-11-28).
    state.evaluator->set_functions(state.config->global_funcs, state.config->global_params,
                                   &state.config->random);
    state.line_number = 1;
}

// Read the model names that double as element keywords, the names of the
// cards that a size chooses among, and the options that the elements take
// (TNOM, WNFLAG), before any element is built. An option after the element or
// its card applies just as one before them does (ngspice-47).
static void read_model_context(const std::string& content, ParseState& state) {
    static const std::set<std::string> kKeywords = {"NPN", "PNP", "NMOS", "PMOS", "NMF", "PMF"};
    std::istringstream input(content);
    std::string line;
    std::getline(input, line);  // the title
    bool inside_subcircuit = false;
    std::size_t line_number = 1;
    while (std::getline(input, line)) {
        ++line_number;
        const auto statement = util::ltrim_view(line);
        if (statement.empty() || statement.front() != '.') {
            continue;
        }
        const auto directive = statement.substr(0, statement.find_first_of(" \t\v\f\r"));
        if (util::equals_icase(directive, ".MODEL")) {
            const auto rest = util::ltrim_view(statement.substr(directive.size()));
            const auto name = util::to_upper_copy(rest.substr(0, rest.find_first_of(" \t\v\f\r")));
            if (kKeywords.count(name)) {
                state.keyword_named_cards.insert(name);
            }
            if (const auto base = binned_model_base(name); !base.empty() && !inside_subcircuit) {
                state.cards_by_size[std::string(base)].insert(name);
            }
        } else if (util::equals_icase(directive, ".SUBCKT")) {
            inside_subcircuit = true;
        } else if (util::equals_icase(directive, ".ENDS")) {
            inside_subcircuit = false;
        } else if (!inside_subcircuit && (util::equals_icase(directive, ".OPTION") ||
                                         util::equals_icase(directive, ".OPTIONS"))) {
            const auto tokens = util::split_netlist_line(statement);
            for (std::size_t i = 1; i < tokens.size(); ++i) {
                const auto eq = tokens[i].find('=');
                if (eq != std::string::npos && util::equals_icase(tokens[i].substr(0, eq), "wnflag")) {
                    const auto flag = safe_stod(tokens[i].substr(eq + 1), "wnflag");
                    if (flag) state.config->bins_by_finger_width = *flag != 0.0;
                }
            }
            for (std::size_t i = 1; i < tokens.size(); ++i) {
                const auto eq = tokens[i].find('=');
                if (eq == std::string::npos || !util::equals_icase(tokens[i].substr(0, eq), "tnom")) {
                    continue;
                }
                const auto value = tokens[i].substr(eq + 1);
                // Brace expressions see the same global parameters and functions as elements.
                state.line_number = line_number;
                const auto celsius = value.starts_with('{')
                    ? std::optional<Real>(read_element_value(value, state)) : safe_stod(value, "tnom");
                if (celsius) {
                    if (!std::isfinite(*celsius) || core::celsius_to_kelvin(*celsius) <= 0.0) {
                        throw ParseError(".OPTIONS TNOM must be finite and above absolute zero", line_number);
                    }
                    state.config->nominal_temperature_celsius = *celsius;
                    break;  // ngspice-47 takes the first valid TNOM on this line.
                }
            }
        }
    }
    state.line_number = 1;
}

// The current probes of the netlist (SimulationConfig::current_probes). A B
// expression reads the current of an element as I(name): directly for a
// voltage source, an E or H source and a voltage-form B source, whose
// current is an unknown of the circuit, and for any other element with
// terminals through a 0 V source in series with its first terminal, as
// ngspice-45.2 does (v_r1 between in and in_vmeas_0 for I(R1) of
// R1 in 0 1k; run 2026-11-28). This finds the elements that need one, in
// each scope: an I(name) in a .SUBCKT names an element of that body. A K
// line has no terminal, and a name no element of the scope has gets none;
// both are errors of CircuitGraph::resolve_controlled_source_references.
static void read_current_probes(const std::string& content, SimulationConfig& config) {
    struct Scope {
        std::map<std::string, char> letters;  // each element, in upper case, with its letter
        std::set<std::string> voltage_form;   // the elements given by a voltage, V=
        std::vector<std::string> read;        // the names in I(), in the order read
    };
    std::map<std::string, Scope> scopes;
    std::string scope;  // "" at the top level
    std::istringstream input(content);
    std::string line;
    std::size_t line_number = 0;
    const auto same = [](const std::string& name) { return name; };
    while (std::getline(input, line)) {
        if (++line_number == 1) {
            continue;  // the title
        }
        util::trim_inplace(line);
        if (line.empty() || line[0] == '*') {
            continue;
        }
        const auto tokens = util::split_netlist_line(line);
        if (tokens.empty()) {
            continue;
        }
        if (line[0] == '.') {
            if (util::equals_icase(tokens[0], ".SUBCKT") && tokens.size() > 1) {
                scope = util::to_upper_copy(tokens[1]);
            } else if (util::equals_icase(tokens[0], ".ENDS")) {
                scope.clear();
            }
            continue;
        }
        Scope& here = scopes[scope];
        const std::string name = util::to_upper_copy(tokens[0]);
        here.letters[name] = name[0];
        const auto form = circuit::behavioral_form(tokens, name[0]);
        if (!form) {
            continue;
        }
        if (form->kind == 'V' || form->kind == 'L') {
            here.voltage_form.insert(name);
        }
        (void)map_node_voltages(form->expression, same, [&](const std::string& read) {
            here.read.push_back(util::to_upper_copy(read));
            return read;
        });
    }
    for (const auto& [scope_name, here] : scopes) {
        std::size_t count = 0;
        for (const auto& read : here.read) {
            const auto element = here.letters.find(read);
            if (element == here.letters.end()) {
                continue;
            }
            const char letter = element->second;
            if (letter == 'V' || letter == 'E' || letter == 'H' || letter == 'K' || here.voltage_form.contains(read)) {
                continue;
            }
            auto& probes = config.current_probes[scope_name];
            if (!probes.contains(read)) {
                probes.emplace(read, count++);
            }
        }
    }
}

// Puts the current probes of a scope (its table of read_current_probes) into
// a line of that scope. In a B line, each I(name) of a probed element reads
// the probe instead, I(v_name). The line of a probed element takes the
// probe's node, <node>_vmeas_<k>, in place of its first node, and the
// probe's own line, v_<name> <node> <node>_vmeas_<k> 0, is returned, to be
// read after it: the current into the element's first terminal is the
// probe's branch current.
static std::optional<std::vector<std::string>> apply_current_probe(
    std::vector<std::string>& tokens, const std::map<std::string, std::size_t>& probes) {
    if (probes.empty() || tokens.size() < 2) {
        return std::nullopt;
    }
    const char letter = static_cast<char>(std::toupper(static_cast<unsigned char>(tokens[0][0])));
    rewrite_behavioral_expression(tokens, letter, [&](const std::string& expression) {
        return map_node_voltages(
            expression, [](const std::string& node) { return node; },
            [&](const std::string& name) {
                return probes.contains(util::to_upper_copy(name)) ? "v_" + name : name;
            });
    });
    const auto probe = probes.find(util::to_upper_copy(tokens[0]));
    if (probe == probes.end()) {
        return std::nullopt;
    }
    const std::string node = tokens[1];
    tokens[1] = node + "_vmeas_" + std::to_string(probe->second);
    return std::vector<std::string>{"v_" + tokens[0], node, tokens[1], "0"};
}

void process_line(const std::string& raw_line, ParseState& state) {
    std::string line = raw_line;

    util::trim_inplace(line);

    // Skip empty lines or comment lines
    if (line.empty() || line[0] == '*') {
        return;
    }

    // Check for control cards (directives)
    if (line[0] == '.') {
        auto tokens = util::split_netlist_line(line);
        if (tokens.empty()) {
            return;
        }

        // Use to_upper_inplace utility
        std::string directive = tokens[0];
        util::to_upper_inplace(directive);

        state.config->directives_read.insert(directive);
        if (directive == ".OP") { state.config->op_requested = true; return; }
        if (directive == ".AC") {
            parse_ac_directive(tokens, state);
            state.ac_lines.push_back(state.config->ac);
            return;
        }
        if (directive == ".DC") {
            if (parse_dc_directive(tokens, state)) state.dc_lines.push_back(state.config->dc_sweep);
            return;
        }
        if (directive == ".TRAN") {
            if (parse_tran_directive(tokens, state)) state.tran_lines.push_back(state.config->transient);
            return;
        }
        if (directive == ".OPTION" || directive == ".OPTIONS") { parse_options_directive(tokens, state); return; }
        if (directive == ".IC") { parse_ic_directive(tokens, state); return; }
        if (directive == ".NODESET") { parse_nodeset_directive(tokens, state); return; }
        if (directive == ".PRINT") { parse_print_directive(tokens, state); return; }
        if (directive == ".SAVE") { parse_save_directive(tokens, state); return; }
        if (directive == ".GLOBAL") { parse_global_directive(tokens, state); return; }
        if (directive == ".PARAM") {
            // Inside a .SUBCKT, .PARAM is local: kept with the body and
            // evaluated per instance (SubcircuitDefinition::substitute_parameters);
            // a global one was read before every line (read_global_definitions)
            if (state.inside_subcircuit) {
                state.current_subcircuit->add_line(line, state.line_number);
            }
            return;
        }
        if (directive == ".STEP") { parse_step_directive(tokens, state); return; }
        if (directive == ".SENS" || directive == ".SENSITIVITY") { parse_sens_directive(tokens, state); return; }
        if (directive == ".MEAS" || directive == ".MEASURE") {
            parse_measure_directive(tokens, state);
            return;
        }
        if (directive == ".TEMP") { parse_temp_directive(tokens, state); return; }
        if (directive == ".MC" || directive == ".MONTECARLO") { parse_mc_directive(tokens, state); return; }
        if (directive == ".TF") { parse_tf_directive(tokens, state); return; }
        if (directive == ".NOISE") { parse_noise_directive(tokens, state); return; }
        if (directive == ".FOUR" || directive == ".FOURIER") { parse_four_directive(tokens, state); return; }
        if (directive == ".PZ") { parse_pz_directive(tokens, state); return; }
        if (directive == ".DISTO") {
            parse_disto_directive(tokens, state);
            state.disto_lines.push_back(state.config->distortion);
            return;
        }
        if (directive == ".PORT") { parse_port_directive(tokens, state); return; }
        if (directive == ".SP") { parse_sp_directive(tokens, state); return; }
        if (directive == ".WCASE") { parse_wcase_directive(tokens, state); return; }
        if (directive == ".OPTIMIZE") { parse_optimize_directive(tokens, state); return; }
        if (directive == ".FUNC") { return; }  // read before every line (read_global_definitions)
        if (directive == ".MODEL") {
            if (!keep_card_for_instances(tokens, line, state)) parse_model_directive(tokens, state);
            return;
        }
        if (directive == ".SUBCKT") { parse_subckt_directive(tokens, state); return; }
        if (directive == ".ENDS") { parse_ends_directive(tokens, state); return; }

        // .END ends nothing here (the lines after it are read); any other
        // directive is ignored, and named in one warning
        if (directive == ".END") {
            return;
        }
        if (state.warned_directives.insert(directive).second) {
            static const std::set<std::string> kNotSupported = {".TITLE"};
            if (kNotSupported.count(directive)) {
                spdlog::warn("Line {}: {} is not supported and is ignored", state.line_number,
                             tokens[0]);
            } else {
                spdlog::warn("Line {}: unknown directive {} is ignored", state.line_number,
                             tokens[0]);
            }
        }
        return;
    }

    // If inside subcircuit, accumulate lines to internal netlist
    if (state.inside_subcircuit) {
        state.current_subcircuit->add_line(line, state.line_number);
        return;
    }

    // Parse device line
    auto tokens = util::split_netlist_line(line);
    if (tokens.empty()) {
        return;
    }

    // The current probes of the top level, put in when the line is first
    // read: a line deferred for its model comes back as it was rewritten
    std::optional<std::vector<std::string>> probe;
    if (!state.resolving_deferred) {
        if (const auto probes = state.config->current_probes.find("");
            probes != state.config->current_probes.end()) {
            const auto before = tokens;
            probe = apply_current_probe(tokens, probes->second);
            if (tokens != before) {
                line = fmt::format("{}", fmt::join(tokens, " "));
            }
        }
    }

    const char dev_type = static_cast<char>(std::toupper(static_cast<unsigned char>(tokens[0][0])));
    parse_element(tokens, dev_type, tokens[0], line, state);
    if (probe) {
        parse_element(*probe, 'V', probe->front(), fmt::format("{}", fmt::join(*probe, " ")),
                      state);
    }
}

// A body line of the instance `instance` in the names of the circuit: the
// element's name, and those of the elements it names (the controlling source
// of F and H, the inductors of K, the sources in the I(name) of a B
// expression), prefixed with the instance's name, X1.R1; each node mapped by
// map_node; the nodes in the V(node) of a B expression mapped too. Which tokens are nodes is decided as each element parser reads
// its line.
static std::vector<std::string> rename_body_line(
    std::vector<std::string> tokens, const std::string& instance,
    const std::function<std::string(const std::string&)>& map_node,
    const SimulationConfig& config, std::size_t line_number) {
    const std::string prefix = instance + ".";
    const char type = static_cast<char>(std::toupper(static_cast<unsigned char>(tokens[0][0])));
    auto nodes = [&](std::size_t first, std::size_t last) {
        for (std::size_t k = first; k <= last && k < tokens.size(); ++k) {
            tokens[k] = map_node(tokens[k]);
        }
    };
    auto names = [&](std::size_t first, std::size_t last) {
        for (std::size_t k = first; k <= last && k < tokens.size(); ++k) {
            tokens[k] = prefix + tokens[k];
        }
    };
    if (circuit::behavioral_form(tokens, type)) {
        nodes(1, 2);
        rewrite_behavioral_expression(tokens, type, [&](const std::string& expression) {
            return map_node_voltages(expression, map_node, [&](const std::string& name) { return prefix + name; });
        });
        tokens[0] = prefix + tokens[0];
        return tokens;
    }
    switch (type) {
        case 'A': {
            auto pins = bridge_pins(tokens, line_number);
            const auto model = tokens.back();
            tokens.resize(1);
            for (auto& group : pins) {
                tokens.emplace_back("[");
                for (const auto& pin : group) tokens.push_back(map_node(pin));
                tokens.emplace_back("]");
            }
            tokens.push_back(model);
            break;
        }
        case 'R': case 'C': case 'L': case 'V': case 'I': case 'B':
            nodes(1, 2);
            break;
        case 'D':
            nodes(1, diode_model_index(tokens, config) - 1);
            break;
        case 'E': case 'G':
            if (auto form = read_poly_form(tokens, type, line_number)) {
                tokens = std::move(form->tokens);
                nodes(1, 2);
                nodes(4, form->first_coefficient - 1);
                break;
            }
            nodes(1, 4);
            break;
        case 'T': case 'O':
            nodes(1, 4);
            break;
        case 'F': case 'H':
            if (auto form = read_poly_form(tokens, type, line_number)) {
                tokens = std::move(form->tokens);
                nodes(1, 2);
                names(4, form->first_coefficient - 1);
                break;
            }
            nodes(1, 2);
            names(3, 3);
            break;
        case 'W':
            nodes(1, 2);
            names(3, 3);
            break;
        case 'S':
            nodes(1, is_switch_line(tokens) ? 4 : 3);
            break;
        case 'K':
            names(1, 2);
            break;
        case 'Q':
            nodes(1, bjt_model_index(tokens, config) - 1);
            break;
        case 'Z': case 'Y': case 'J':
            nodes(1, 3);
            break;
        case 'M':
            if (tokens.size() < 5) {
                throw ParseError(fmt::format("Invalid MOSFET line in a subcircuit: '{}'",
                                             fmt::join(tokens, " ")), line_number);
            }
            nodes(1, mosfet_model_index(tokens, config) - 1);
            break;
        case 'X': {
            const circuit::InstanceLineParts parts = circuit::split_instance_line(tokens);
            nodes(1, parts.nodes.size());
            break;
        }
        default:
            throw unknown_element_letter(type, tokens[0], line_number);
    }
    tokens[0] = prefix + tokens[0];
    return tokens;
}

// The SubcircuitLineReader of the parser: a body line, renamed into its
// instance (rename_body_line), goes through process_line as a line of the
// top level does, with the models and parameters of the whole netlist.
class BodyLineReader : public circuit::SubcircuitLineReader {
public:
    /// `warned` has the warnings that the netlist's own lines gave
    /// (ParseState::warned_card_names)
    BodyLineReader(const SimulationConfig& config, std::set<std::string> warned)
        : config_(config), warned_(std::move(warned)) {
        for (const auto& [name, value] : config_.global_params) {
            evaluator_.set_variable(name, value);
        }
        evaluator_.set_functions(config_.global_funcs, config_.global_params, &config_.random);
    }

    const std::map<std::string, Real>& global_params() const override {
        return config_.global_params;
    }

    const std::map<std::string, std::string>& global_functions() const override {
        return config_.global_funcs;
    }

    const RandomNumbers& random_numbers() const override { return config_.random; }

    void read(circuit::CircuitGraph& circuit, const std::string& line,
              const std::string& subcircuit_name,
              const std::string& instance_name,
              const std::function<std::string(const std::string&)>& map_node,
              std::size_t line_number,
              const std::map<std::string, Real>& parameters, Real copies) override {
        std::vector<std::string> tokens = util::split_netlist_line(line);
        if (tokens.empty()) {
            return;
        }
        if (tokens[0][0] == '.') {
            // A .MODEL line here is a card of this instance, in place of the
            // one that the instance before it had (keep_card_for_instances).
            // .PARAM lines are the parameters' (substitute_parameters); the
            // other directives of a body are read with the netlist
            if (util::equals_icase(tokens[0], ".MODEL")) {
                SimulationConfig& config = own_config(subcircuit_name);
                config.models.erase(tokens[1]);
                ParseState state;
                state.config = &config;
                state.evaluator = &evaluator_;
                state.line_number = line_number;
                state.warned_card_names.swap(warned_);
                parse_model_directive(tokens, state);
                state.warned_card_names.swap(warned_);
                if (const auto card = config.models.find(tokens[1]); card != config.models.end()) {
                    card->second.of_subcircuit = true;
                }
            }
            return;
        }
        SimulationConfig& config = config_for(subcircuit_name);
        // The current probes of this body (read_current_probes): the probe's
        // line is a line of the body too, read after the element's
        std::optional<std::vector<std::string>> probe;
        if (const auto probes = config_.current_probes.find(util::to_upper_copy(subcircuit_name));
            probes != config_.current_probes.end()) {
            probe = apply_current_probe(tokens, probes->second);
        }
        auto read_tokens = [&](std::vector<std::string> body_tokens) {
            const char type =
                static_cast<char>(std::toupper(static_cast<unsigned char>(body_tokens[0][0])));
            body_tokens = rename_body_line(std::move(body_tokens), instance_name, map_node, config,
                                           line_number);
            ParseState state;
            state.circuit = &circuit;
            state.evaluator = &evaluator_;
            state.config = &config;
            state.line_number = line_number;
            state.resolving_deferred = true;  // every model is known by now
            state.instance_copies = copies;
            if (!parameters.empty()) {
                state.function_parameters = &parameters;
            }
            state.warned_card_names.swap(warned_);
            parse_element(body_tokens, type, body_tokens[0],
                          fmt::format("{}", fmt::join(body_tokens, " ")), state);
            state.warned_card_names.swap(warned_);
        };
        read_tokens(std::move(tokens));
        if (probe) {
            read_tokens(std::move(*probe));
        }
    }

private:
    /// The configuration a body of the subcircuit reads its lines with: the
    /// netlist's, with the subcircuit's own .MODEL lines in place of the
    /// global models of their names (SimulationConfig::subcircuit_models)
    SimulationConfig& config_for(const std::string& subcircuit_name) {
        const auto local = config_.subcircuit_models.find(subcircuit_name);
        if (!scoped_configs_.contains(subcircuit_name) &&
            (local == config_.subcircuit_models.end() || local->second.empty())) {
            return config_;
        }
        return own_config(subcircuit_name);
    }

    /// The configuration of one subcircuit's bodies, apart from the netlist's
    SimulationConfig& own_config(const std::string& subcircuit_name) {
        auto [it, inserted] = scoped_configs_.try_emplace(subcircuit_name, config_);
        const auto local = config_.subcircuit_models.find(subcircuit_name);
        if (inserted && local != config_.subcircuit_models.end()) {
            for (const auto& [name, model] : local->second) {
                it->second.models.erase(name);
                it->second.models.emplace(name, model).first->second.of_subcircuit = true;
            }
        }
        return it->second;
    }

    SimulationConfig config_;
    std::map<std::string, SimulationConfig> scoped_configs_;
    std::set<std::string> warned_;  ///< over all bodies, so that each line warns once
    ExpressionEvaluator evaluator_;
};

// Process each line
template<>
struct action<grammar::content_line> {
    template<typename Input>
    static void apply(const Input& in, ParseState& state) {
        std::string line = in.string();

        // Remove trailing newline
        while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) {
            line.pop_back();
        }

        if (state.line_number == 1) {
            // First line is title
            // Use trim_inplace utility
            util::trim_inplace(line);

            state.circuit->set_title(line);
            spdlog::debug("Parsed title: {}", line);
        } else {
            // Process other lines
            process_line(line, state);
        }

        state.line_number++;
    }
};

// Random numbers that can be drawn once more in the same order
class DrawnNumbers {
public:
    explicit DrawnNumbers(RandomNumbers source) : source_(std::move(source)) {}

    /// The numbers from the first one on
    static RandomNumbers from_the_first(const std::shared_ptr<DrawnNumbers>& drawn) {
        drawn->next_ = 0;
        RandomNumbers out = drawn->source_;
        if (out.uniform) out.uniform = [drawn] { return drawn->draw(drawn->source_.uniform); };
        if (out.normal) out.normal = [drawn] { return drawn->draw(drawn->source_.normal); };
        return out;
    }

private:
    Real draw(const std::function<Real()>& number) {
        if (next_ == drawn_.size()) drawn_.push_back(number());
        return drawn_[next_++];
    }

    RandomNumbers source_;
    std::vector<Real> drawn_;
    std::size_t next_ = 0;
};

// A temperature in degrees Celsius without the rounding of its value in
// kelvin, so that a netlist may compare it with a number
static Real celsius_of(Real kelvin) {
    return std::round((kelvin - core::ZERO_CELSIUS_IN_KELVIN) * 1e9) / 1e9;
}

// The temperature that the lines .TEMP and .OPTIONS TEMP of a netlist give,
// as far as they are written with numbers, in degrees Celsius
static Real written_temperature(const std::string& content) {
    std::optional<Real> option, directive;
    const auto number = [](const std::string& text, std::optional<Real>& value) {
        try {
            value = parse_value_with_unit(text);
        } catch (const std::runtime_error&) {
            // An expression: the temperature is known when the netlist is read
        }
    };
    std::istringstream lines(content);
    std::string line;
    while (std::getline(lines, line)) {
        util::trim_inplace(line);
        if (line.empty() || line.front() != '.') continue;
        const auto tokens = util::split_netlist_line(line);
        if (tokens.size() > 1 && util::equals_icase(tokens.front(), ".TEMP")) number(tokens[1], directive);
        if (!util::starts_with_icase(line, ".OPT")) continue;
        for (const auto& token : tokens) {
            if (util::starts_with_icase(token, "temp=")) number(token.substr(5), option);
        }
    }
    return directive.value_or(option.value_or(27.0));
}

class NetlistParser::Impl {
public:
    NetlistParseResult parse(
        const std::string& netlist,
        const std::unordered_map<std::string, Real>& initial_params = {},
        const RandomNumbers& random = {}
    ) {
        std::string content;
        try {
            content = circuit::behavioral_lines(braces_for_quotes(netlist));
        } catch (const circuit::LineError& e) {
            throw ParseError(e.what(), e.line);
        }
        // The names of the parameters are not case-sensitive
        auto given = initial_params;
        std::optional<Real> celsius;
        for (auto it = given.begin(); it != given.end();) {
            if (!util::equals_icase(it->first, kTemperatureName)) {
                ++it;
                continue;
            }
            celsius = it->second;
            it = given.erase(it);
        }
        auto result = circuit::values_read_temperature(content)
            ? parse_at_temperature(std::make_shared<const std::string>(std::move(content)), given, celsius, random)
            : parse_with_step(content, given, {}, random);
        if (celsius) set_temperature(result.config, core::celsius_to_kelvin(*celsius));
        return result;
    }

    // Legacy: parse and return circuit only (for backward compatibility)
    std::unique_ptr<circuit::CircuitGraph> parse_legacy(const std::string& content) {
        NetlistParseResult result = parse(content);
        return std::move(result.circuit);
    }

private:
    using Parameters = std::unordered_map<std::string, Real>;

    static void set_temperature(SimulationConfig& config, Real kelvin) {
        config.temperature = kelvin;
        config.temperature_explicitly_set = true;
        config.temp_sweep.enabled = false;
    }

    // A netlist whose values read TEMPER, a parameter with the temperature
    // of the circuit in degrees Celsius: `celsius`, or that of the netlist's
    // own .TEMP and .OPTIONS TEMP lines. Another temperature needs the
    // netlist read again (SimulationConfig::read_at_temperature), with the
    // same random numbers.
    NetlistParseResult parse_at_temperature(const std::shared_ptr<const std::string>& content,
                                            const Parameters& given, std::optional<Real> celsius,
                                            const RandomNumbers& random) {
        const auto numbers = std::make_shared<DrawnNumbers>(random);
        const auto read = [&](Real at) {
            return parse_with_step(*content, given, {{kTemperatureName, at}}, DrawnNumbers::from_the_first(numbers));
        };
        // The temperature stands on a line of its own, which may come after
        // the values, or is set by a command of a .CONTROL block
        Real assumed = celsius.value_or(written_temperature(*content));
        auto result = read(assumed);
        const auto temperature_of = [](const SimulationConfig& config) {
            return celsius_of(config.temp_sweep.enabled && !config.temp_sweep.temperatures.empty()
                                  ? config.temp_sweep.temperatures.front() : config.temperature);
        };
        for (int round = 0; !celsius && temperature_of(result.config) != assumed; ++round) {
            if (round == 2) throw ParseError("the temperature of the netlist depends on TEMPER", 0);
            assumed = temperature_of(result.config);
            result = read(assumed);
        }

        let_read_at_temperature(result.config, content, given, numbers);
        return result;
    }

    static void let_read_at_temperature(SimulationConfig& config, const std::shared_ptr<const std::string>& content,
                                        const Parameters& given, const std::shared_ptr<DrawnNumbers>& numbers) {
        config.read_at_temperature = [content, given, numbers,
                                      alterations = config.control_sweeps.alterations](Real kelvin) {
            const util::QuietLog quiet(spdlog::level::err);  // the first reading gave its messages
            Impl parser;
            auto again = std::make_shared<NetlistParseResult>(parser.parse_with_step(
                *content, given, {{kTemperatureName, celsius_of(kelvin)}}, DrawnNumbers::from_the_first(numbers)));
            set_temperature(again->config, kelvin);
            let_read_at_temperature(again->config, content, given, numbers);
            again->circuit->set_simulation_config(&again->config);
            again->circuit->expand_all_subcircuits();
            if (alterations) again->config.control_sweeps.alterations->follow(*alterations);
            return NetlistAtTemperature{{again, again->circuit.get()}, {again, &again->config}};
        };
    }

    // The netlist with the parameters `given` and `more`; without one given,
    // the first value of a .STEP where the netlist cannot be read otherwise
    NetlistParseResult parse_with_step(const std::string& content, const Parameters& given, const Parameters& more,
                                       const RandomNumbers& random) {
        Parameters initial_params = given;
        initial_params.insert(more.begin(), more.end());
        if (!given.empty()) {
            return parse_circuit(content, initial_params, random);
        }
        try {
            return parse_circuit(content, initial_params, random);
        } catch (const ParseError&) {
            // An unseeded parse can fail when a .STEP supplies a parameter
            // used by an element, a .PARAM or an .IF. Try the first value
            // from the deck, accepting it only if the normal parser selects
            // that sweep (after conditionals, control blocks and subcircuits).
            std::istringstream lines(content);
            std::string line;
            std::getline(lines, line);  // title
            std::size_t line_number = 1;
            while (std::getline(lines, line)) {
                ++line_number;
                util::trim_inplace(line);
                if (line.empty() || line.front() != '.') continue;
                const auto tokens = util::split_netlist_line(line);
                if (tokens.empty() || !util::equals_icase(tokens.front(), ".STEP")) continue;
                try {
                    const auto step = read_step_config(tokens, line_number);
                    const Real first = first_step_value(step);
                    auto with_step = initial_params;
                    with_step.emplace(step.param_name, first);
                    auto result = parse_circuit(content, with_step, random);
                    const auto& active = result.config.step_configs;
                    if (!active.empty() && util::equals_icase(active.front().param_name, step.param_name) &&
                        first_step_value(active.front()) == first) {
                        return result;
                    }
                } catch (const std::runtime_error&) {
                    // A directive in a discarded branch may not even be valid.
                }
            }
            throw;
        }
    }

    NetlistParseResult parse_circuit(const std::string& content,
                                     const std::unordered_map<std::string, Real>& initial_params,
                                     const RandomNumbers& random) {
        // Check for empty netlist
        if (content.empty()) {
            throw ParseError("Empty netlist", 1);
        }

        auto circuit = std::make_unique<circuit::CircuitGraph>();
        ExpressionEvaluator eval;
        SimulationConfig config;
        config.global_params.insert(initial_params.begin(), initial_params.end());
        config.random = random;

        std::vector<std::shared_ptr<TimedSourceWaveform>> pending_source_times;
        ParseState state;
        state.circuit = circuit.get();
        state.evaluator = &eval;
        state.config = &config;

        // ngspice-47 resolves global parameters before selecting the elements
        // of an .IF, including definitions that follow the conditional.
        read_global_definitions(content, state);
        std::string preprocessed_content = preprocess_conditionals(content, eval);

        // Preprocess .CONTROL/.ENDC blocks
        ControlBlock control_block;
        control_block.enabled = false;  // Default: no control block
        try {
            preprocessed_content = preprocess_control_blocks(preprocessed_content, control_block);
            if (control_block.enabled) {
                spdlog::debug(".CONTROL/.ENDC block found with {} commands", control_block.commands.size());
                config.control_block = control_block;
                state.pending_source_times = &pending_source_times;
            }
        } catch (const ParseError& e) {
            throw;  // Re-throw ParseError as-is
        } catch (const std::exception& e) {
            throw ParseError(fmt::format(".CONTROL/.ENDC preprocessing failed: {}", e.what()), 0);
        }

        read_current_probes(preprocessed_content, config);
        read_model_context(preprocessed_content, state);

        pegtl::memory_input input(preprocessed_content, "netlist");

        // The grammar reads each line up to its line feed. A line it cannot
        // read ends the parse, so it is an error, not the end of the netlist:
        // the line and every line after it would be dropped. Only a carriage
        // return that does not end a line stops it (without_carriage_returns
        // has removed those that do).
        bool read_to_end = false;
        try {
            read_to_end = pegtl::parse<grammar::netlist, action>(input, state);
        } catch (const pegtl::parse_error& e) {
            throw ParseError(e.what(), state.line_number);
        }
        if (!read_to_end) {
            throw ParseError(
                fmt::format("Line {}: the line cannot be read: it holds a carriage return "
                            "that does not end it",
                            state.line_number),
                state.line_number);
        }

        // A .SUBCKT must end with .ENDS, as ngspice requires ("Mismatch of
        // .subckt ... .ends"); otherwise every later line would be its body
        if (state.inside_subcircuit && state.current_subcircuit) {
            throw ParseError(fmt::format(".SUBCKT {} has no .ENDS",
                                         state.current_subcircuit->name),
                             state.current_subcircuit->definition_line);
        }

        // Parse the elements whose model or subcircuit is defined further
        // down the netlist (UnresolvedDefinition). They are top-level lines,
        // so they are parsed outside any .SUBCKT.
        state.resolving_deferred = true;
        const bool was_inside_subcircuit = state.inside_subcircuit;
        state.inside_subcircuit = false;
        for (const auto& [line, line_number] : state.deferred_elements) {
            state.line_number = line_number;
            process_line(line, state);
        }
        state.inside_subcircuit = was_inside_subcircuit;

        // Resolve control voltage source references for CCCS and CCVS
        circuit->resolve_controlled_source_references();

        // Resolve inductor references for MutualInductance devices
        circuit->resolve_mutual_inductance_references();

        // Execute control block commands (if present)
        ControlAlterations alterations;
        // .OPTIONS may stand after a .TRAN line, whose own values are its times
        for (auto& line : state.tran_lines) {
            const auto own = std::exchange(line, config.transient);
            line.start_time = own.start_time;
            line.end_time = own.end_time;
            line.initial_step = own.initial_step;
            line.max_step = own.max_step;
            line.use_initial_conditions = own.use_initial_conditions;
        }
        LineAnalyses lines(config, std::move(state.dc_lines), std::move(state.tran_lines), std::move(state.ac_lines),
                           std::move(state.disto_lines));
        if (config.control_block.has_value()) {
            execute_control_commands(config.control_block.value(), eval, config, *circuit, alterations, lines);
            resolve_source_times(pending_source_times, config);
        }

        lines.finish(config);

        circuit->set_node_shunt_capacitance(config.cshunt);

        // Subcircuit bodies are read as the top level is, at expansion
        circuit->set_subcircuit_line_reader(std::make_shared<BodyLineReader>(config, std::move(state.warned_card_names)));

        measure::mark_combined_measures(config.measures);

        if (!alterations.empty()) {
            config.control_sweeps.alterations = std::make_shared<ControlAlterations>(std::move(alterations));
        }
        return NetlistParseResult(std::move(circuit), std::move(config));
    }
};

class ExpressionEvaluator::Impl {
public:
    Impl() {
        // IMPORTANT: Do NOT call add_constants() or add_package() with default functions
        // This causes variable name conflicts (e.g., "sum", "min", "max" are built-in functions)
        // Only add explicitly needed constants
        // Check ExprTk return values
        for (const auto& constant : util::kExpressionConstants) {
            if (!symbol_table_.add_constant(constant.name, constant.value)) {
                spdlog::warn("ExpressionEvaluator: Failed to add constant '{}'", constant.name);
            }
        }
    }

    void set_variable(const std::string& name, Real value) {
        // ExprTk identifiers are case insensitive. Keep the backing storage
        // stable for every spelling of a registered name.
        const auto key = util::to_upper_copy(name);
        const auto [it, inserted] = variables_.insert_or_assign(key, value);
        if (inserted && !symbol_table_.add_variable(key, it->second)) {
            variables_.erase(it);
            spdlog::warn("ExpressionEvaluator: Failed to add variable '{}'", name);
        }
    }

    void remove_variable(const std::string& name) {
        const auto it = variables_.find(util::to_upper_copy(name));
        if (it == variables_.end()) return;
        symbol_table_.remove_variable(it->first);
        variables_.erase(it);
    }

    // The .FUNC functions, in place of those set before
    void set_functions(const std::map<std::string, std::string>& global_funcs,
                       const std::map<std::string, Real>& parameters, const RandomNumbers* random) {
        functions_.remove_from(symbol_table_);
        functions_ = util::ExpressionFunctions(global_funcs, parameters, random);
        functions_.add_to(symbol_table_);
    }

    Real evaluate(const std::string& expression) {
        return functions_.evaluate(expression, symbol_table_, "Expression parse error: " + expression);
    }

private:
    exprtk::symbol_table<Real> symbol_table_;
    // IMPORTANT: Use std::map instead of std::unordered_map
    // std::map guarantees that references to elements remain valid when new elements are added
    // ExprTk's symbol_table stores references to variables, so reference stability is critical
    std::map<std::string, Real> variables_;  // Persistent storage for variables

    // User-defined functions (must persist while symbol_table is in use)
    util::ExpressionFunctions functions_;
};

NetlistParser::NetlistParser() : pimpl_(std::make_unique<Impl>()) {}

NetlistParser::~NetlistParser() = default;

NetlistParseResult
NetlistParser::parse_file(
    const std::string& filepath,
    const std::unordered_map<std::string, Real>& initial_params,
    const RandomNumbers& random
) {
    std::ifstream file(filepath);
    if (!file) {
        throw std::runtime_error("Cannot open file: " + filepath);
    }

    const std::string text = read_netlist_file(file, true);

    // Preprocess .INCLUDE directives
    std::filesystem::path file_path(filepath);
    std::filesystem::path base_path = file_path.parent_path();
    if (base_path.empty()) {
        base_path = std::filesystem::current_path();
    }

    std::set<std::filesystem::path> included_files;
    std::string after_includes = preprocess_includes(text, base_path, included_files);

    // Preprocess .LIB directives
    LibraryChain library_chain;
    std::string after_lib = preprocess_lib_sections(after_includes, base_path, library_chain);

    // Preprocess continuation lines
    std::string preprocessed = preprocess_continuations(after_lib);

    spdlog::info("Parsing netlist: {}", filepath);
    return pimpl_->parse(preprocessed, initial_params, random);
}

NetlistParseResult
NetlistParser::parse_string(
    const std::string& netlist,
    const std::unordered_map<std::string, Real>& initial_params,
    const RandomNumbers& random
) {
    // Preprocess .LIB directives
    std::filesystem::path base_path = std::filesystem::current_path();
    LibraryChain library_chain;
    const auto text = without_comments(without_carriage_returns(netlist), true);
    std::string after_lib = preprocess_lib_sections(text, base_path, library_chain);

    // Preprocess continuation lines
    std::string preprocessed = preprocess_continuations(after_lib);
    return pimpl_->parse(preprocessed, initial_params, random);
}

// Legacy methods (for backward compatibility)
std::unique_ptr<circuit::CircuitGraph>
NetlistParser::parse_file_legacy(const std::string& filepath) {
    std::ifstream file(filepath);
    if (!file) {
        throw std::runtime_error("Cannot open file: " + filepath);
    }

    const std::string text = read_netlist_file(file, true);

    // Preprocess .INCLUDE directives
    std::filesystem::path file_path(filepath);
    std::filesystem::path base_path = file_path.parent_path();
    if (base_path.empty()) {
        base_path = std::filesystem::current_path();
    }

    std::set<std::filesystem::path> included_files;
    std::string after_includes = preprocess_includes(text, base_path, included_files);

    // Preprocess .LIB directives
    LibraryChain library_chain;
    std::string after_lib = preprocess_lib_sections(after_includes, base_path, library_chain);

    // Preprocess continuation lines
    std::string preprocessed = preprocess_continuations(after_lib);

    spdlog::info("Parsing netlist (legacy): {}", filepath);
    return pimpl_->parse_legacy(preprocessed);
}

std::unique_ptr<circuit::CircuitGraph>
NetlistParser::parse_string_legacy(const std::string& netlist) {
    // Preprocess .LIB directives
    std::filesystem::path base_path = std::filesystem::current_path();
    LibraryChain library_chain;
    const auto text = without_comments(without_carriage_returns(netlist), true);
    std::string after_lib = preprocess_lib_sections(text, base_path, library_chain);

    // Preprocess continuation lines
    std::string preprocessed = preprocess_continuations(after_lib);
    return pimpl_->parse_legacy(preprocessed);
}

ExpressionEvaluator::ExpressionEvaluator()
    : pimpl_(std::make_unique<Impl>()) {}

ExpressionEvaluator::~ExpressionEvaluator() = default;

void ExpressionEvaluator::set_variable(const std::string& name, Real value) {
    pimpl_->set_variable(name, value);
}

void ExpressionEvaluator::remove_variable(const std::string& name) {
    pimpl_->remove_variable(name);
}

void ExpressionEvaluator::set_functions(const std::map<std::string, std::string>& global_funcs,
                                        const std::map<std::string, Real>& parameters,
                                        const RandomNumbers* random) {
    pimpl_->set_functions(global_funcs, parameters, random);
}

Real ExpressionEvaluator::evaluate(const std::string& expression) {
    return pimpl_->evaluate(expression);
}

} // namespace kirimaspice::parser
