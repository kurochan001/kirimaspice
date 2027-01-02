// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/parser/netlist_parser.cpp
#include "kirimaspice/parser/netlist_parser.hpp"

#ifdef KIRIMASPICE_WITH_OSDI
#include "kirimaspice/osdi/catalog.hpp"
#endif
#include "binned_models.hpp"
#include "control_commands.hpp"
#include "current_probes.hpp"
#include "definitions.hpp"
#include "directives.hpp"
#include "element_words.hpp"
#include "elements.hpp"
#include "inspected_lines.hpp"
#include "netlist_text.hpp"
#include "open_subcircuits.hpp"
#include "parse_state.hpp"
#include "semiconductors.hpp"

#include "kirimaspice/circuit/behavioral_lines.hpp"
#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/circuit/subcircuit.hpp"
#include "kirimaspice/core/constants.hpp"
#include "kirimaspice/measure/analysis_measures.hpp"
#include "kirimaspice/parser/control_alterations.hpp"
#include "kirimaspice/parser/given_values.hpp"
#include "kirimaspice/solvers/element_value.hpp"
#include "kirimaspice/util/ascii.hpp"
#include "kirimaspice/util/conditional_blocks.hpp"
#include "kirimaspice/util/definition_order.hpp"
#include "kirimaspice/util/expression_constants.hpp"
#include "kirimaspice/util/expression_functions.hpp"
#include "kirimaspice/util/expression_names.hpp"
#include "kirimaspice/util/quiet_log.hpp"
#include "kirimaspice/util/sha256.hpp"
#include "kirimaspice/util/string_utils.hpp"
#include "kirimaspice/util/thread_locale.hpp"
#include "kirimaspice/util/units.hpp"

#include <exprtk.hpp>
#include <fmt/ranges.h>  // fmt::join
#include <spdlog/spdlog.h>
#include <tao/pegtl.hpp>

#include <algorithm>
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

// Helper function to process a single line
// The global .FUNC and .PARAM lines, read before every other line, as
// ngspice-47 reads them (run 2026-11-21): an element may use a parameter
// defined after it; of two definitions of a name (in any case) the last is
// used, also by the elements before it; and a parameter's expression takes
// the values of the others, whatever their order, so `.param b={a*2}`
// followed by `.param a=3k` gives b = 6k (util::solve_definitions).
// One that is never solved (an undefined name, a definition by itself) is an
// error at its line. The values set before parsing (initial_params, as a
// sweep sets them) are kept, and what alterparam gave stands after all
// lines and above those values. .PARAM lines in a .SUBCKT are its own
// (SubcircuitDefinition::substitute_parameters); .FUNC lines are global
// wherever they are.
static void read_global_definitions(const std::string& content, ParseState& state,
                                    const std::vector<AlteredParameter>& altered) {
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

    for (const auto& parameter : altered) {
        if (!parameter.subcircuit.empty()) continue;
        definitions.push_back({parameter.name, parameter.text, parameter.line});
        std::erase_if(state.config->global_params,
                      [&](const auto& given) { return util::equals_icase(given.first, parameter.name); });
    }

    // The last definition of each name, in the order of the lines
    std::map<std::string, std::size_t> last;
    for (std::size_t i = 0; i < definitions.size(); ++i) {
        std::string key = definitions[i].name;
        util::to_upper_inplace(key);
        last[key] = i;
    }
    if (const auto temperature = last.find(kTemperatureName); temperature != last.end()) {
        state.line_number = definitions[temperature->second].line;
        spdlog::warn("Line {}: .PARAM {} is not used: the name is that of the circuit's temperature",
                     state.line_number, definitions[temperature->second].name);
    }
    std::set<std::string> fixed;
    for (const auto& [name, value] : state.config->global_params) {
        std::string key = name;
        util::to_upper_inplace(key);
        fixed.insert(key);
    }
    std::set<std::size_t> pending;
    for (const auto& [key, index] : last) {
        if (!fixed.count(key)) pending.insert(index);
    }

    // The values by name, and what the expressions of the definitions see
    std::map<std::string, Real> known = state.config->global_params;
    util::KnownParameters names(state.config->global_funcs, state.config->random);
    const auto add = [&](const std::string& name, Real value) {
        if (!names.add(name, value)) spdlog::warn(".PARAM: Failed to add constant '{}' to symbol table", name);
    };
    for (const auto& [name, value] : known) add(name, value);
    const auto evaluate = [&](const std::string& expression) {
        return names.evaluate(expression, fmt::format("Failed to parse .PARAM expression '{}'", expression));
    };
    std::vector<util::NamedExpression> unsolved;
    for (const std::size_t index : pending) unsolved.push_back({definitions[index].name, definitions[index].value});
    const auto errors = util::solve_definitions(unsolved, [&](std::size_t k) {
        const auto& [name, text] = unsolved[k];
        const Real value = util::read_parameter_value(text, evaluate);
        known[name] = value;
        add(name, value);
        if (const auto definition = names.functions().redrawn_definition(text)) {
            const auto key = util::to_upper_copy(name);
            state.config->random.redrawn[key] = names.functions().redrawn()[key] = *definition;
        }
    });
    if (!errors.empty()) {
        // The one at fault, not one that waits for another of them
        const auto waits = [&](const auto& failed) {
            return std::ranges::any_of(errors, [&](const auto& other) {
                return other.first != failed.first &&
                       util::reads_name(unsolved[failed.first].text, unsolved[other.first].name);
            });
        };
        const auto at_fault = std::ranges::find_if_not(errors, waits);
        const auto& [k, message] = at_fault == errors.end() ? *errors.begin() : *at_fault;
        throw ParseError(fmt::format("Error evaluating .PARAM {} = {}: {}", unsolved[k].name, unsolved[k].text, message),
                         definitions[*std::next(pending.begin(), static_cast<std::ptrdiff_t>(k))].line);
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
// (TNOM, WNFLAG, SCALE), before any element is built. An option after the element or
// its card applies just as one before them does (ngspice-47).
static void read_model_context(const std::string& content, ParseState& state) {
    static const std::set<std::string> kKeywords = {"NPN", "PNP", "NMOS", "PMOS", "NMF", "PMF"};
    std::istringstream input(content);
    std::string line;
    std::getline(input, line);  // the title
    OpenSubcircuits open;
    std::size_t line_number = 1;
    std::size_t scale_line = 0;
    while (std::getline(input, line)) {
        ++line_number;
        const auto statement = util::ltrim_view(line);
        if (statement.empty() || statement.front() != '.') {
            continue;
        }
        const auto directive = statement.substr(0, statement.find_first_of(" \t\v\f\r"));
        open.read(statement);
        if (util::equals_icase(directive, ".MODEL")) {
            const auto rest = util::ltrim_view(statement.substr(directive.size()));
            const auto name = util::to_upper_copy(rest.substr(0, rest.find_first_of(" \t\v\f\r")));
            if (kKeywords.count(name)) {
                state.keyword_named_cards.insert(name);
            }
            if (const auto base = binned_model_base(name); !base.empty() && !open.inside()) {
                state.cards_by_size[std::string(base)].insert(name);
            }
        } else if (!open.inside() && (util::equals_icase(directive, ".OPTION") ||
                                      util::equals_icase(directive, ".OPTIONS"))) {
            const auto tokens = util::split_netlist_line(statement);
            for (std::size_t i = 1; i < tokens.size(); ++i) {
                const auto [name, value] = split_option(tokens[i]);
                if (name != "wnflag") continue;
                const auto flag = safe_stod(value, "wnflag");
                if (flag) state.config->bins_by_finger_width = *flag != 0.0;
            }
            for (std::size_t i = 1; i < tokens.size(); ++i) {
                const auto [name, value] = split_option(tokens[i]);
                if (name != "scale") continue;
                const auto scale = safe_stod(value, "scale");
                if (!scale) continue;
                if (!(*scale > 0.0) || !std::isfinite(*scale)) throw ParseError(".OPTIONS SCALE must be positive", line_number);
                if (scale_line != 0 && *scale != state.config->size_scale) {
                    state.line_number = line_number;
                    spdlog::warn("Line {}: .OPTIONS SCALE is given again: {} is used in place of {}", state.line_number, value,
                                 state.config->size_scale);
                }
                state.config->size_scale = *scale;
                scale_line = line_number;
            }
            for (std::size_t i = 1; i < tokens.size(); ++i) {
                const auto [name, value] = split_option(tokens[i]);
                if (name != "tnom") continue;
                // Brace expressions see the same global parameters and functions as elements.
                state.line_number = line_number;
                const auto celsius = value.starts_with('{')
                    ? std::optional<Real>(read_element_value(value, state)) : safe_stod(value, "tnom");
                if (celsius) {
                    if (!core::valid_kelvin(core::celsius_to_kelvin(*celsius))) {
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

// Inspection needs the connectivity of an external model without constructing
// an instance. Only a simulation can validate the trusted module and its pins.
bool inspect_external(const std::vector<std::string>& tokens, std::size_t line) {
    const auto letter = tokens.front().front();
    if (letter != 'N' && letter != 'n') return false;
    osdi_module_index(tokens, line);
    return true;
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
        // The .IF blocks of a body are decided by each instance
        if (const auto directive = util::conditional_directive(line); directive && state.inside_subcircuit) {
            if (directive->name == ".IF") ++state.open_blocks;
            if (directive->name == ".ENDIF") --state.open_blocks;
            state.current_subcircuit->add_line(line, state.line_number);
            return;
        }
        auto tokens = util::split_netlist_line(line);
        if (tokens.empty()) {
            return;
        }

        // Use to_upper_inplace utility
        std::string directive = tokens[0];
        util::to_upper_inplace(directive);
        if (state.inspected) {
            state.inspected->directives.push_back(
                {line, state.line_number, state.inside_subcircuit ? state.current_subcircuit->definition_line : 0});
        }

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
        if (directive == ".PSS") { parse_pss_directive(tokens, state); return; }
        if (directive == ".TRAN") {
            if (parse_tran_directive(tokens, state)) state.tran_lines.push_back(state.config->transient);
            return;
        }
        if (directive == ".OPTION" || directive == ".OPTIONS") {
            for (const auto& name : parse_options_directive(tokens, state)) spdlog::warn("Unknown .OPTION parameter: {}", name);
            return;
        }
        if (directive == ".IC") { parse_ic_directive(tokens, state); return; }
        if (directive == ".NODESET") { parse_nodeset_directive(tokens, state); return; }
        if (directive == ".PRINT") { parse_print_directive(tokens, state); return; }
        if (directive == ".SAVE") { parse_save_directive(tokens, state); return; }
        if (directive == ".PROBE") { parse_probe_directive(tokens, state); return; }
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

        // .END ends nothing here (the lines after it are read), and .BACKANNO
        // is LTspice's note to its own schematic; any other directive is ignored, and
        // named in one warning
        if (directive == ".END" || directive == ".BACKANNO") {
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
    if (state.inspected && !state.resolving_deferred) {
        state.inspected->elements.push_back({line, state.line_number});
        if (inspect_external(tokens, state.line_number)) return;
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

    const char dev_type = util::to_upper(tokens[0][0]);
    // Those of the outputs need the model, so a line deferred for it comes
    // back without them
    const auto top = state.config->current_probes.find("");
    const bool probed = top != state.config->current_probes.end() && top->second.contains(util::to_upper_copy(tokens[0]));
    const auto output_probes = apply_output_probes(tokens, tokens[0], probed, *state.config);
    const auto deferred = state.deferred_elements.size();
    parse_element(tokens, dev_type, tokens[0], line, state);
    const auto read_probe = [&](const std::vector<std::string>& source) {
        parse_element(source, 'V', source.front(), fmt::format("{}", fmt::join(source, " ")), state);
    };
    if (probe) {
        read_probe(*probe);
        state.circuit->mark_probe(probe->front());
    }
    if (state.deferred_elements.size() != deferred) return;
    for (const auto& [source, label] : output_probes) {
        if (source.size() > 1) read_probe(source);
        state.circuit->label_branch(source.front(), label);
    }
}

// A body line of the instance `instance` in the names of the circuit: the
// element's name, and those of the elements it names (the controlling source
// of F and H, the inductors of K, the sources in the I(name) of a B
// expression), prefixed with the instance's name, X1.R1; each node mapped by
// map_node; the nodes in the V(node) of a B expression mapped too. Which
// tokens are nodes and names: element_words.
static std::vector<std::string> rename_body_line(
    std::vector<std::string> tokens, const std::string& instance,
    const std::function<std::string(const std::string&)>& map_node,
    const SimulationConfig& config, std::size_t line_number) {
    const std::string prefix = instance + ".";
    ElementWords words = element_words(std::move(tokens), config, line_number);
    for (const std::size_t k : words.nodes) words.tokens[k] = map_node(words.tokens[k]);
    for (const std::size_t k : words.elements) words.tokens[k] = prefix + words.tokens[k];
    if (words.expression) {
        rewrite_behavioral_expression(words.tokens, words.type, [&](const std::string& expression) {
            return map_node_voltages(expression, map_node, [&](const std::string& name) { return prefix + name; });
        });
    }
    words.tokens[0] = prefix + words.tokens[0];
    return std::move(words.tokens);
}

// The SubcircuitLineReader of the parser: a body line, renamed into its
// instance (rename_body_line), goes through process_line as a line of the
// top level does, with the models and parameters of the whole netlist.
class BodyLineReader : public circuit::SubcircuitLineReader {
public:
    /// `warned` has the warnings that the netlist's own lines gave
    /// (ParseState::warned_card_names); `altered`: ControlledNetlist::altered_models
    BodyLineReader(const SimulationConfig& config, std::set<std::string> warned, std::vector<AlteredModel> altered,
                   std::shared_ptr<const SourceLines> source, bool inspecting)
        : config_(config), altered_(std::move(altered)), warned_(std::move(warned)), source_(std::move(source)),
          inspecting_(inspecting) {
        for (const auto& [name, value] : config_.global_params) {
            evaluator_.set_variable(name, value);
        }
        evaluator_.set_functions(config_.global_funcs, config_.global_params, &config_.random);
        for (const auto& [inner, outer] : config_.subcircuit_around) outer_subcircuits_.insert(outer);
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
              const std::map<std::string, Real>& parameters, Real copies) override try {
        std::vector<std::string> tokens = util::split_netlist_line(line);
        if (tokens.empty()) {
            return;
        }
        if (instance_name != instance_) enter(subcircuit_name, instance_name);
        if (tokens[0][0] == '.') {
            // A .MODEL line here is a card of this instance
            // (keep_card_for_instances). .PARAM lines are the parameters'
            // (substitute_parameters); the other directives of a body are read
            // with the netlist
            if (util::equals_icase(tokens[0], ".MODEL")) {
                SimulationConfig& config = config_of_instance();
                const std::string card_name = util::to_upper_copy(tokens[1]);
                if (!own_cards_.insert(card_name).second) return;  // the first of a name counts
                put_card(config, card_name);
                ParseState state;
                state.config = &config;
                state.evaluator = &evaluator_;
                state.line_number = {line_number, source_};
                state.warned_card_names.swap(warned_);
                parse_model_directive(tokens, state);
                state.warned_card_names.swap(warned_);
                if (const auto card = config.models.find(tokens[1]); card != config.models.end()) {
                    card->second.of_subcircuit = true;
                    alter_model_card(card->second, instance_name, altered_);
                    if (outer_subcircuits_.contains(subcircuit_name)) cards_for_inner_[instance_name].insert(*card);
                }
            }
            return;
        }
        if (inspecting_ && inspect_external(tokens, line_number)) return;
        SimulationConfig& config = is_altered() ? altered_config() : config_for(subcircuit_name);
        // The current probes of this body (read_current_probes): the probe's
        // line is a line of the body too, read after the element's
        std::optional<std::vector<std::string>> probe;
        bool probed = false;
        if (const auto probes = config_.current_probes.find(util::to_upper_copy(subcircuit_name));
            probes != config_.current_probes.end()) {
            probed = probes->second.contains(util::to_upper_copy(tokens[0]));
            probe = apply_current_probe(tokens, probes->second);
        }
        const auto output_probes = apply_output_probes(tokens, instance_name + "." + tokens[0], probed, config);
        auto read_tokens = [&](std::vector<std::string> body_tokens) {
            const char type =
                util::to_upper(body_tokens[0][0]);
            body_tokens = rename_body_line(std::move(body_tokens), instance_name, map_node, config,
                                           line_number);
            ParseState state;
            state.circuit = &circuit;
            state.evaluator = &evaluator_;
            state.config = &config;
            state.line_number = {line_number, source_};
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
            circuit.mark_probe(instance_name + "." + probe->front());
            read_tokens(std::move(*probe));
        }
        for (const auto& [source, label] : output_probes) {
            if (source.size() > 1) read_tokens(source);
            circuit.label_branch(instance_name + "." + source.front(), label);
        }
    } catch (const ParseError& error) {
        throw source_->placed(error);
    }

    void refuse(const std::string& message, std::size_t line_number) const override {
        throw source_->placed({message, line_number});
    }

private:
    /// The configuration a body of the subcircuit reads its lines with: the
    /// netlist's, with the subcircuit's own .MODEL lines in place of the
    /// global models of their names (SimulationConfig::subcircuit_models)
    SimulationConfig& config_for(const std::string& subcircuit_name) {
        if (!scoped_configs_.contains(subcircuit_name) && !has_subcircuit_models(config_, subcircuit_name)) return config_;
        return own_config(subcircuit_name);
    }

    /// The configuration of one subcircuit's bodies, apart from the netlist's
    SimulationConfig& own_config(const std::string& subcircuit_name) {
        auto [it, inserted] = scoped_configs_.try_emplace(subcircuit_name, config_);
        if (inserted) use_subcircuit_models(it->second, subcircuit_name);
        return it->second;
    }

    /// A card that one of an instance hides, or none, and where it stands
    struct HiddenCard {
        SimulationConfig* config;
        ModelTable::node_type card;
    };

    /// A subcircuit whose cards the lines see, and the instance that has them
    struct Level {
        std::string subcircuit;
        std::string instance;
    };

    /// The lines that follow are those of another instance: the cards that the
    /// one before it had of its own are gone. Those of the instances in whose
    /// bodies its subcircuit is defined are there.
    void enter(const std::string& subcircuit_name, const std::string& instance_name) {
        for (auto& [name, hidden] : cards_of_instance_) {
            hidden.config->models.erase(name);
            if (hidden.card) hidden.config->models.insert(std::move(hidden.card));
        }
        cards_of_instance_.clear();
        own_cards_.clear();
        instance_ = instance_name;
        if (outer_subcircuits_.contains(subcircuit_name)) outer_instances_[instance_name] = subcircuit_name;
        levels_ = {{subcircuit_name, instance_name}};
        std::string path = instance_name;
        for (auto outer = config_.subcircuit_around.find(subcircuit_name); outer != config_.subcircuit_around.end();
             outer = config_.subcircuit_around.find(outer->second)) {
            // The instance of the outer one around this one: no subcircuit
            // holds itself, so that there is one
            do {
                path.resize(std::min(path.rfind('.'), path.size()));
                const auto around = outer_instances_.find(path);
                if (around != outer_instances_.end() && around->second == outer->second) break;
            } while (path.find('.') != std::string::npos);
            levels_.push_back({outer->second, path});
        }
        for (std::size_t k = 1; k < levels_.size(); ++k) {
            const auto cards = cards_for_inner_.find(levels_[k].instance);
            if (cards == cards_for_inner_.end()) continue;
            for (const auto& [name, card] : cards->second) {
                if (cards_of_instance_.contains(util::to_upper_copy(name)) || level_of(name) < k) continue;
                put_card(config_of_instance(), util::to_upper_copy(name));
                config_of_instance().models.emplace(name, card);
            }
        }
    }

    /// The index in levels_ of the subcircuit with the .MODEL line of a name
    /// that is the same in all its instances, or the number of them
    std::size_t level_of(const std::string& name) const {
        for (std::size_t k = 0; k < levels_.size(); ++k) {
            const auto cards = config_.subcircuit_models.find(levels_[k].subcircuit);
            if (cards != config_.subcircuit_models.end() && cards->second.contains(name)) return k;
        }
        return levels_.size();
    }

    /// Makes place for a card of this instance
    void put_card(SimulationConfig& config, const std::string& name) {
        auto hidden = config.models.extract(name);
        cards_of_instance_.try_emplace(name, HiddenCard{&config, std::move(hidden)});
    }

    /// Whether altermod has changed a card that this instance sees
    bool is_altered() const {
        return std::ranges::any_of(altered_, [&](const auto& one) {
            return std::ranges::any_of(levels_, [&](const auto& level) { return util::equals_icase(one.instance, level.instance); });
        });
    }

    /// The configuration of this instance alone
    SimulationConfig& altered_config() {
        const auto known = altered_configs_.find(instance_);
        if (known != altered_configs_.end()) return known->second;
        auto& config = altered_configs_.emplace(instance_, config_for(levels_.front().subcircuit)).first->second;
        for (auto& [name, card] : config.models) {
            const auto level = card.of_subcircuit ? level_of(name) : levels_.size();
            if (level < levels_.size()) alter_model_card(card, levels_[level].instance, altered_);
        }
        return config;
    }

    /// The configuration that the cards of this instance go to
    SimulationConfig& config_of_instance() {
        return is_altered() ? altered_config() : own_config(levels_.front().subcircuit);
    }

    SimulationConfig config_;
    std::map<std::string, SimulationConfig> scoped_configs_;
    std::map<std::string, SimulationConfig> altered_configs_;
    std::vector<AlteredModel> altered_;
    std::string instance_;  ///< the one whose lines are read
    std::vector<Level> levels_;  ///< itself, then those in whose bodies its subcircuit is defined
    std::map<std::string, HiddenCard> cards_of_instance_;  ///< by the names of the cards that are there for it alone
    std::set<std::string> own_cards_;  ///< the names of those that its own lines gave
    std::set<std::string> outer_subcircuits_;  ///< those with definitions in their bodies
    std::map<std::string, std::string> outer_instances_;  ///< the instances of those, with their subcircuits
    std::map<std::string, ModelTable> cards_for_inner_;  ///< the cards of those instances
    std::set<std::string> warned_;  ///< over all bodies, so that each line warns once
    std::shared_ptr<const SourceLines> source_;  ///< of the netlist's lines
    bool inspecting_;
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
            // Process other lines. A number that cannot be read has no line yet
            try {
                process_line(line, state);
            } catch (const ParseError&) {
                throw;
            } catch (const std::runtime_error& e) {
                throw ParseError(e.what(), state.line_number);
            }
        }

        state.line_number = state.line_number + 1;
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
    /// Gets the lines when the netlist is read for the command inspect, which
    /// runs no command of a .CONTROL block
    InspectedLines* inspected = nullptr;

    std::shared_ptr<const GivenValues> given_values;
    std::shared_ptr<const osdi::Catalog> osdi_catalog;
    std::function<void(const std::string&, const std::string&)> file_read;

    /// `netlist`: a text with all its files (whole_netlist), whose lines come from `source`
    NetlistParseResult parse(
        const std::string& netlist,
        const std::shared_ptr<const SourceLines>& source,
        const std::unordered_map<std::string, Real>& initial_params = {},
        const RandomNumbers& random = {}
    ) {
        try {
            return parse_lines(netlist, source, initial_params, random);
        } catch (const ParseError& error) {
            throw source->placed(error);
        } catch (const circuit::LineError& error) {
            throw source->placed({error.what(), error.line});
        }
    }

private:
    using Parameters = std::unordered_map<std::string, Real>;

    // The text of a netlist, and where its lines come from
    struct NetlistText {
        std::string lines;
        std::shared_ptr<const SourceLines> source;
        std::shared_ptr<const GivenValues> given;
        std::shared_ptr<const osdi::Catalog> osdi_catalog;
    };

    NetlistParseResult parse_lines(const std::string& netlist, const std::shared_ptr<const SourceLines>& source,
                                   const Parameters& initial_params, const RandomNumbers& random) {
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
        auto lines = circuit::behavioral_lines(functions_of_param_lines(braces_for_quotes(values_without_marks(netlist))));
        if (given_values) lines += given_values->lines();
        const auto content = std::make_shared<const NetlistText>(std::move(lines), source, given_values, osdi_catalog);
        const bool at_temperature =
            circuit::values_read_temperature(content->lines) || commands_at_several_temperatures(content->lines);
        auto result = at_temperature ? parse_at_temperature(content, given, celsius, random)
                                     : parse_with_step(content, given, {}, random);
        if (celsius) {
            for (auto* config : configurations_of(result.config)) {
                if (!config->temperature_by_command) set_temperature(*config, core::celsius_to_kelvin(*celsius));
            }
        }
        if (given_values && !given_values->times().empty() &&
            std::ranges::none_of(configurations_of(result.config), [](const auto* config) { return config->tran_requested; })) {
            spdlog::warn("a time of .TRAN is given, but the netlist has no transient analysis");
        }
        return result;
    }

    static void set_temperature(SimulationConfig& config, Real kelvin) {
        config.temperature = kelvin;
        config.temperature_explicitly_set = true;
        config.temp_sweep.enabled = false;
    }

    // Whether a .CONTROL block, whose commands may read results, is run at
    // each of the temperatures of a .TEMP line
    static bool commands_at_several_temperatures(const std::string& content) {
        bool commands = false, temperatures = false;
        std::istringstream lines(content);
        for (std::string line; std::getline(lines, line);) {
            util::trim_inplace(line);
            commands = commands || util::starts_with_icase(line, ".control");
            if (util::starts_with_icase(line, ".temp")) temperatures = temperatures || util::split_netlist_line(line).size() > 2;
        }
        return commands && temperatures;
    }

    // Those of all readings of a netlist (ControlSweeps::before_reset), the last
    // being `last`
    static std::vector<SimulationConfig*> configurations_of(SimulationConfig& last) {
        std::vector<SimulationConfig*> all;
        for (const auto& reading : last.control_sweeps.before_reset) all.push_back(reading.config.get());
        all.push_back(&last);
        return all;
    }

    // A netlist whose values read TEMPER, or whose commands may read results
    // at each of several temperatures. TEMPER is a parameter with the temperature
    // of the circuit in degrees Celsius: `celsius`, or that of the netlist's
    // own .TEMP and .OPTIONS TEMP lines. Another temperature needs the
    // netlist read again (SimulationConfig::read_at_temperature), with the
    // same random numbers.
    NetlistParseResult parse_at_temperature(const std::shared_ptr<const NetlistText>& content,
                                            const Parameters& given, std::optional<Real> celsius,
                                            const RandomNumbers& random) {
        const auto numbers = std::make_shared<DrawnNumbers>(random);
        const auto read = [&](Real at) {
            return parse_with_step(content, given, {{kTemperatureName, at}}, DrawnNumbers::from_the_first(numbers));
        };
        // The temperature stands on a line of its own, which may come after
        // the values, or is set by a command of a .CONTROL block
        Real assumed = celsius.value_or(written_temperature(content->lines));
        auto result = read(assumed);
        const auto temperature_of = [&assumed](const SimulationConfig& config) {
            // What option temp has set was known to the reading (parse_circuit)
            if (config.temperature_by_command) return assumed;
            return celsius_of(config.temp_sweep.enabled && !config.temp_sweep.temperatures.empty()
                                  ? config.temp_sweep.temperatures.front() : config.temperature);
        };
        for (int round = 0; !celsius && temperature_of(result.config) != assumed; ++round) {
            if (round == 2) throw ParseError("the temperature of the netlist depends on TEMPER", 0);
            assumed = temperature_of(result.config);
            result = read(assumed);
        }
        // Before a reset another temperature may have been that of the netlist
        for (std::size_t k = 0; !celsius && k < result.config.control_sweeps.before_reset.size(); ++k) {
            auto& reading = result.config.control_sweeps.before_reset[k];
            const Real own = temperature_of(*reading.config);
            if (own == assumed) continue;
            reading = reading_of(std::make_shared<NetlistParseResult>(read(own)), k);
            if (temperature_of(*reading.config) != own) {
                throw ParseError("the temperature of the netlist depends on TEMPER", 0);
            }
        }

        const auto configurations = configurations_of(result.config);
        for (std::size_t k = 0; k < configurations.size(); ++k) {
            let_read_at_temperature(*configurations[k], k, content, given, numbers);
        }
        return result;
    }

    // The netlist as it was read by the k-th reset, or at first
    static NetlistReading reading_of(const std::shared_ptr<NetlistParseResult>& netlist, std::size_t k) {
        const auto& earlier = netlist->config.control_sweeps.before_reset;
        if (k > earlier.size()) {
            throw std::runtime_error("the number of the reset commands that are reached depends on the temperature");
        }
        return k < earlier.size() ? earlier[k] : NetlistReading{{netlist, netlist->circuit.get()}, {netlist, &netlist->config}};
    }

    // Of the k-th reading
    static void let_read_at_temperature(SimulationConfig& config, std::size_t k,
                                        const std::shared_ptr<const NetlistText>& content, const Parameters& given,
                                        const std::shared_ptr<DrawnNumbers>& numbers) {
        if (config.temperature_by_command) {
            // The commands before option temp have run at the netlist's own
            // temperature. Only a sweep asks for others, of this reading alone.
            config.read_at_temperature = [read = config.read_with_parameters](Real kelvin) { return read({}, kelvin); };
            return;
        }
        config.read_at_temperature = [content, given, numbers, k,
                                      alterations = config.control_sweeps.alterations](Real kelvin) {
            const util::QuietLog quiet(spdlog::level::err);  // the first reading gave its messages
            Impl parser;
            const auto again = reading_of(std::make_shared<NetlistParseResult>(parser.parse_with_step(
                content, given, {{kTemperatureName, celsius_of(kelvin)}}, DrawnNumbers::from_the_first(numbers))), k);
            set_temperature(*again.config, kelvin);
            let_read_at_temperature(*again.config, k, content, given, numbers);
            again.circuit->set_simulation_config(again.config.get());
            again.circuit->expand_all_subcircuits();
            if (alterations) again.config->control_sweeps.alterations->follow(*alterations);
            return again;
        };
    }

    // The netlist with the parameters `given` and `more`; without one given,
    // the first value of a .STEP where the netlist cannot be read otherwise
    NetlistParseResult parse_with_step(const std::shared_ptr<const NetlistText>& content, const Parameters& given,
                                       const Parameters& more, const RandomNumbers& random) {
        Parameters initial_params = given;
        initial_params.insert(more.begin(), more.end());
        if (!given.empty()) {
            return parse_circuit(content, initial_params, random, false);
        }
        try {
            return parse_circuit(content, initial_params, random, true);
        } catch (const ParseError&) {
            // An unseeded parse can fail when a .STEP supplies a parameter
            // used by an element, a .PARAM or an .IF. Try the first value
            // from the deck, accepting it only if the normal parser selects
            // that sweep (after conditionals, control blocks and subcircuits).
            std::istringstream lines(content->lines);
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
                    auto result = parse_circuit(content, with_step, random, true);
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

    // The netlist with its .CONTROL block, whose commands `reset` read it again.
    // `before_steps`: with a .STEP line the program reads it again for each value.
    NetlistParseResult parse_circuit(const std::shared_ptr<const NetlistText>& content,
                                     const std::unordered_map<std::string, Real>& initial_params,
                                     const RandomNumbers& random, bool before_steps) {
        const auto read = [&](const ReadingChanges& changes, const ControlledNetlist* same_numbers) {
            const auto numbers = same_numbers ? same_numbers->numbers : std::make_shared<DrawnNumbers>(random);
            // The options of the commands stand behind those of the netlist
            const auto text = changes.options.empty()
                ? content : std::make_shared<const NetlistText>(content->lines + "\n" + changes.options, content->source, content->given);
            auto first = initial_params;
            if (const auto celsius = first.find(kTemperatureName); changes.temperature && celsius != first.end()) {
                celsius->second = celsius_of(*changes.temperature);
            }
            auto netlist = read_circuit(*text, first, DrawnNumbers::from_the_first(numbers), changes, inspected);
            netlist->numbers = numbers;
            if (changes.temperature) {
                set_temperature(netlist->config, *changes.temperature);
                netlist->config.temperature_by_command = true;
            }
            netlist->read_again = [content = text, first, changes, numbers](
                                      const std::map<std::string, Real>& parameters, Real kelvin) {
                auto given = first;
                auto others = changes;
                for (const auto& [name, value] : parameters) {
                    std::erase_if(given, [&](const auto& p) { return util::equals_icase(p.first, name); });
                    std::erase_if(others.parameters, [&](const auto& p) {
                        return p.subcircuit.empty() && util::equals_icase(p.name, name);
                    });
                    given[name] = value;
                }
                // Only a netlist whose values read it has the temperature among them
                if (const auto celsius = given.find(kTemperatureName); celsius != given.end()) {
                    celsius->second = celsius_of(kelvin);
                }
                return read_circuit(*content, given, DrawnNumbers::from_the_first(numbers), others);
            };
            if (!before_steps || netlist->config.step_configs.empty()) {
                netlist->read_for_analysis = [netlist = netlist.get()] { return netlist_for_analysis(*netlist); };
            }
            return netlist;
        };
        std::vector<std::unique_ptr<ControlledNetlist>> readings;
        readings.push_back(read({}, nullptr));
        const bool controlled = readings.front()->config.control_block.has_value();
        if (controlled && !inspected) execute_control_commands(readings, read);

        // The lines ask for their analyses last, of the netlist as it is then
        std::set<AnalysisRequest::Kind> commanded;
        for (const auto& netlist : readings) {
            if (controlled) resolve_source_times(netlist->pending_source_times, netlist->config);
            for (const auto& request : netlist->config.control_sweeps.order) commanded.insert(request.kind);
        }
        if (std::ranges::none_of(readings, [](const auto& netlist) { return netlist->lines.ran(); })) {
            readings.back()->lines.finish(readings.back()->config, commanded);
        }

        std::vector<NetlistReading> before_reset;
        for (auto& netlist : readings) {
            complete_circuit(*netlist, inspected != nullptr);
            auto& circuit = netlist->circuit;
            auto& config = netlist->config;

            measure::mark_combined_measures(config.measures);

            if (!netlist->alterations.empty()) {
                config.control_sweeps.alterations = std::make_shared<ControlAlterations>(std::move(netlist->alterations));
            }
            let_read_with_parameters(config, std::move(netlist->read_again), netlist->source);
            if (netlist == readings.back()) break;
            before_reset.push_back({std::move(circuit), std::make_shared<SimulationConfig>(std::move(config))});
        }
        readings.back()->config.control_sweeps.before_reset = std::move(before_reset);
        return NetlistParseResult(std::move(readings.back()->circuit), std::move(readings.back()->config));
    }

    // What a circuit needs besides its lines
    static void complete_circuit(ControlledNetlist& netlist, bool inspecting = false) {
        netlist.circuit->set_node_shunt_capacitance(netlist.config.cshunt);
        // Subcircuit bodies are read as the top level is, at expansion
        netlist.circuit->set_subcircuit_line_reader(
            std::make_shared<BodyLineReader>(netlist.config, std::move(netlist.warned_card_names), netlist.altered_models,
                                             netlist.source, inspecting));
        if (!netlist.given) return;
        // Those of the subcircuits. An `alter` of the commands comes behind it.
        netlist.circuit->after_expansion([given = netlist.given, own = elements_in(*netlist.circuit, *netlist.given)](circuit::CircuitGraph& circuit) {
            for (const auto& [name, value] : given->elements()) {
                if (!own.contains(name)) set_element(circuit, name, value);
            }
        });
    }

    // Which of the elements of `given` the lines outside the subcircuits have
    static std::set<std::string> elements_in(const circuit::CircuitGraph& circuit, const GivenValues& given) {
        std::set<std::string> names;
        for (const auto& device : circuit.get_devices()) {
            for (const auto& [name, value] : given.elements()) {
                if (util::equals_icase(device->name(), name)) names.insert(name);
            }
        }
        return names;
    }

    static void set_element(const circuit::CircuitGraph& circuit, const std::string& name, Real value) {
        const auto element = solvers::constant_element(circuit, name);
        solvers::check_element_value(element, name, value);
        element.set(value);
    }

    // SimulationConfig::read_with_parameters. The commands of the .CONTROL
    // block are not run again: their alterations are those of `config`.
    static void let_read_with_parameters(SimulationConfig& config, decltype(ControlledNetlist::read_again) read_again,
                                         const std::shared_ptr<const SourceLines>& source) {
        config.read_with_parameters = [read_again = std::move(read_again),
                                       alterations = config.control_sweeps.alterations,
                                       tran_requested = config.tran_requested, transient = config.transient, source](
                                          const std::map<std::string, Real>& parameters, Real kelvin) {
            const util::QuietLog quiet(spdlog::level::err);  // the first reading gave its messages
            const auto fail = [&](const ParseError& e) {
                std::string values;
                for (const auto& [name, value] : parameters) values += fmt::format("{} = {:g}: ", name, value);
                throw ParseError(values + e.what(), source->placed(e));
            };
            NetlistReading again;
            try {
                const std::shared_ptr<ControlledNetlist> netlist = read_again(parameters, kelvin);
                // Its sources without times take those of the commands, as in the first reading
                if (tran_requested && !netlist->config.tran_requested) {
                    netlist->config.tran_requested = true;
                    netlist->config.transient = transient;
                }
                resolve_source_times(netlist->pending_source_times, netlist->config);
                complete_circuit(*netlist);
                set_temperature(netlist->config, kelvin);
                netlist->circuit->set_simulation_config(&netlist->config);
                netlist->circuit->expand_all_subcircuits();
                again = {{netlist, netlist->circuit.get()}, {netlist, &netlist->config}};
            } catch (const ParseError& e) {
                fail(e);
            } catch (const std::runtime_error& e) {
                fail({e.what(), 0});
            }
            if (alterations) alterations->repeat_in(*again.circuit);
            return again;
        };
    }

    // ControlledNetlist::read_for_analysis: a circuit of its own, since the
    // commands work on that of `netlist`, whose subcircuits are not expanded.
    // It has what the program gives to its analyses.
    static NetlistReading netlist_for_analysis(ControlledNetlist& netlist) {
        const auto& temperatures = netlist.config.temp_sweep;
        Real kelvin = temperatures.enabled && !temperatures.temperatures.empty() ? temperatures.temperatures.front()
                                                                                 : netlist.config.temperature;
        const auto& parameters = netlist.config.global_params;
        const auto celsius = parameters.find(kTemperatureName);
        if (celsius != parameters.end()) kelvin = core::celsius_to_kelvin(celsius->second);

        // The alterations belong to `netlist`, which outlives its commands
        const std::shared_ptr<ControlAlterations> alterations(std::shared_ptr<void>(), &netlist.alterations);
        SimulationConfig reader;
        reader.control_sweeps.alterations = alterations;
        reader.tran_requested = netlist.config.tran_requested;
        reader.transient = netlist.config.transient;
        let_read_with_parameters(reader, netlist.read_again, netlist.source);
        auto reading = reader.read_with_parameters({}, kelvin);
        reading.config->read_with_parameters = reader.read_with_parameters;
        if (celsius != parameters.end()) {
            reading.config->read_at_temperature = [read = reader.read_with_parameters](Real at) { return read({}, at); };
        }
        if (!reading.circuit->bridge_names().empty()) {
            throw std::runtime_error(reading.circuit->bridge_names().front() + " requires a mixed-signal session");
        }
        return reading;
    }

    // The netlist up to the commands of its .CONTROL block
    static std::unique_ptr<ControlledNetlist> read_circuit(const NetlistText& text,
                                                           const std::unordered_map<std::string, Real>& initial_params,
                                                           const RandomNumbers& random,
                                                           const ReadingChanges& changes,
                                                           InspectedLines* inspected = nullptr) {
        const std::string& content = text.lines;
        // Check for empty netlist
        if (content.empty()) {
            throw ParseError("Empty netlist", 1);
        }

        auto netlist = std::make_unique<ControlledNetlist>();
        netlist->source = text.source;
        netlist->given = text.given;
        netlist->circuit = std::make_unique<circuit::CircuitGraph>();
        auto& circuit = netlist->circuit;
        auto& eval = netlist->evaluator;
        auto& config = netlist->config;
        config.osdi_catalog = text.osdi_catalog;
        config.global_params.insert(initial_params.begin(), initial_params.end());
        config.random = random;
        if (text.given) config.given_times = text.given->times();

        ParseState state;
        state.line_number.source = text.source;
        state.circuit = circuit.get();
        state.evaluator = &eval;
        state.config = &config;
        state.inspected = inspected;
        if (inspected) *inspected = {};

        // ngspice-47 resolves global parameters before selecting the elements
        // of an .IF, including definitions that follow the conditional.
        read_global_definitions(content, state, changes.parameters);
        state.altered_models = &changes.models;
        std::string preprocessed_content = read_output_probes(
            evaluate_directive_values(
                braces_for_parameter_names(
                    measures_written_out(ac_parts_written_out(write_out_like_cards(
                        name_nested_subcircuits(preprocess_conditionals(content, eval), config.subcircuit_around)))),
                                           config.global_params), eval), config);

        // Preprocess .CONTROL/.ENDC blocks
        ControlBlock control_block;
        control_block.enabled = false;  // Default: no control block
        try {
            preprocessed_content = preprocess_control_blocks(preprocessed_content, control_block);
            if (control_block.enabled) {
                if (config.osdi_catalog) throw ParseError("OSDI does not support .CONTROL", 0);
                spdlog::debug(".CONTROL/.ENDC block found with {} commands", control_block.commands.size());
                config.control_block = control_block;
                state.pending_source_times = &netlist->pending_source_times;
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
                "the line cannot be read: it holds a carriage return that does not end it", state.line_number);
        }

        // A .SUBCKT must end with .ENDS, as ngspice requires ("Mismatch of
        // .subckt ... .ends"); otherwise every later line would be its body
        if (state.inside_subcircuit && state.current_subcircuit) {
            // Of several that are open, one in the other, the outermost
            const auto& first = state.outer_bodies.empty() ? *state.current_subcircuit : state.outer_bodies.front().definition;
            throw ParseError(fmt::format(".SUBCKT {} has no .ENDS", first.name), first.definition_line);
        }

        // Check after the last line so restrictions hold in both orders,
        // and before a .CONTROL block could execute an analysis.
        if (state.pss) {
            const auto& [line, options] = *state.pss;
            if (!config.asks_for_no_analysis() || config.control_block || config.temp_sweep.temperatures.size() > 1) {
                throw ParseError(".PSS requires one analysis at one temperature without .CONTROL", line);
            }
            for (const auto* other : {".STEP", ".MC", ".MONTECARLO", ".WCASE", ".OPTIMIZE",
                                      ".MEAS", ".MEASURE", ".FOUR", ".FOURIER", ".PRINT"}) {
                if (config.directives_read.contains(other))
                    throw ParseError(fmt::format(".PSS cannot be combined with {}", other), line);
            }
            config.periodic = options;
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

        // .PROBE adds to the signals of .SAVE; without one the files hold all
        add_probe_signals(*circuit, config);
        circuit->set_device_values(config.device_values);

        // The elements that other elements name
        try {
            circuit->resolve_controlled_source_references();
            circuit->resolve_mutual_inductance_references();
        } catch (const circuit::LineError& error) {
            throw ParseError(error.what(), error.line);
        }

        if (text.given) {
            const auto names = elements_in(*circuit, *text.given);
            for (const auto& [name, value] : text.given->elements()) {
                if (names.contains(name)) set_element(*circuit, name, value);
            }
        }

        for (const auto& parameter : changes.parameters) {
            // An .IF may have taken the subcircuit out
            if (circuit->subcircuits().has_subcircuit(parameter.subcircuit)) {
                circuit->subcircuits().alter_parameter(parameter.subcircuit, parameter.name, parameter.text);
            }
        }

        // .OPTIONS may stand after a .TRAN line, whose own values are its times
        for (auto& line : state.tran_lines) {
            const auto own = std::exchange(line, config.transient);
            line.start_time = own.start_time;
            line.end_time = own.end_time;
            line.initial_step = own.initial_step;
            line.max_step = own.max_step;
            line.use_initial_conditions = own.use_initial_conditions;
        }
        if (config.osdi_catalog) {
            if (std::ranges::any_of(state.tran_lines, [](const auto& line) { return line.use_initial_conditions; })) {
                throw ParseError("OSDI requires a DC operating point before .TRAN (no UIC)", 0);
            }
            if (config.periodic || config.tf.enabled ||
                !config.sensitivity.outputs.empty() || !config.ac_sensitivity.empty() ||
                config.pz.enabled || config.sparam.enabled || config.distortion.enabled ||
                config.directives_read.contains(".MC") || config.directives_read.contains(".MONTECARLO") ||
                config.wcase.enabled || config.optimizer.enabled) {
                throw ParseError("OSDI supports only .OP, independent-source .DC, .AC, .TRAN and .NOISE", 0);
            }
            for (const auto& sweep : state.dc_lines) {
                if (sweep.parameter || sweep.nested_sweep || sweep.source_name.empty() ||
                    std::string_view("VvIi").find(sweep.source_name.front()) == std::string_view::npos) {
                    throw ParseError("OSDI requires a single independent source for .DC", 0);
                }
            }
        }
        netlist->lines = LineAnalyses(config, std::move(state.dc_lines), std::move(state.tran_lines),
                                      std::move(state.ac_lines), std::move(state.disto_lines));
        netlist->warned_card_names = std::move(state.warned_card_names);
        netlist->altered_models = changes.models;
        return netlist;
    }
};

class ExpressionEvaluator::Impl {
public:
    Impl() {
        // IMPORTANT: Do NOT call add_constants() or add_package() with default functions
        // This causes variable name conflicts (e.g., "sum", "min", "max" are built-in functions)
        // Only add explicitly needed constants
        // Check ExprTk return values
        const util::ThreadLocale plain;  // ExprTk folds names in the locale of the thread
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
        const util::ThreadLocale plain;
        if (inserted && !symbol_table_.add_variable(key, it->second)) {
            variables_.erase(it);
            spdlog::warn("ExpressionEvaluator: Failed to add variable '{}'", name);
        }
    }

    void remove_variable(const std::string& name) {
        const auto it = variables_.find(util::to_upper_copy(name));
        if (it == variables_.end()) return;
        const util::ThreadLocale plain;
        symbol_table_.remove_variable(it->first);
        variables_.erase(it);
    }

    // The .FUNC functions, in place of those set before
    void set_functions(const std::map<std::string, std::string>& global_funcs,
                       const std::map<std::string, Real>& parameters, const RandomNumbers* random) {
        const util::ThreadLocale plain;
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

void NetlistParser::open_trusted_osdi(const std::string& absolute_path) {
#ifdef KIRIMASPICE_WITH_OSDI
    if (pimpl_->osdi_catalog) throw std::invalid_argument("Only one OSDI library may be opened");
    pimpl_->osdi_catalog = std::make_shared<osdi::Catalog>(osdi::Catalog::open_trusted(absolute_path));
#else
    (void)absolute_path;
    throw std::invalid_argument("OSDI is disabled. Build with KIRIMASPICE_WITH_OSDI=ON");
#endif
}

void NetlistParser::on_file_read(std::function<void(const std::string&, const std::string&)> use) { pimpl_->file_read = std::move(use); }

void NetlistParser::set_given_values(std::shared_ptr<const GivenValues> given) { pimpl_->given_values = std::move(given); }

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
    const auto source = std::make_shared<SourceLines>();
    // Only inspect needs the bytes after this
    const auto report_files = [&] {
        for (auto& read : source->files) {
            if (pimpl_->file_read) pimpl_->file_read(read.path.string(), util::sha256(read.bytes));
            read.bytes = {};
        }
    };
    std::string text;
    try {
        text = whole_netlist(file, filepath, true, *source);
    } catch (...) {
        report_files();
        throw;
    }
    report_files();

    spdlog::info("Parsing netlist: {}", filepath);
    return pimpl_->parse(text, source, initial_params, random);
}

NetlistParseResult
NetlistParser::parse_string(
    const std::string& netlist,
    const std::unordered_map<std::string, Real>& initial_params,
    const RandomNumbers& random
) {
    std::istringstream input(netlist);
    const auto source = std::make_shared<SourceLines>();
    const std::string text = whole_netlist(input, {}, false, *source);
    return pimpl_->parse(text, source, initial_params, random);
}

NetlistParseResult NetlistParser::parse_for_inspection(const std::string& text, std::shared_ptr<const SourceLines> source,
                                                       InspectedLines& lines) {
    Impl parser;
    parser.inspected = &lines;
    return parser.parse(text, source);
}

// Legacy methods (for backward compatibility)
std::unique_ptr<circuit::CircuitGraph>
NetlistParser::parse_file_legacy(const std::string& filepath) {
    return std::move(parse_file(filepath).circuit);
}

std::unique_ptr<circuit::CircuitGraph>
NetlistParser::parse_string_legacy(const std::string& netlist) {
    return std::move(parse_string(netlist).circuit);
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
