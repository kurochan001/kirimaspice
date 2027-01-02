// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/parser/definitions.cpp
#include "definitions.hpp"

#include "model_alterations.hpp"

#include "kirimaspice/devices/mosfet_bsim3_params.hpp"
#include "kirimaspice/devices/mosfet_bsim4_params.hpp"
#include "kirimaspice/devices/mosfet_level3_params.hpp"
#include "kirimaspice/util/ascii.hpp"
#include "kirimaspice/util/expression_constants.hpp"
#include "kirimaspice/util/expression_functions.hpp"
#include "kirimaspice/util/expression_names.hpp"
#include "kirimaspice/util/source_syntax.hpp"
#include "kirimaspice/util/string_utils.hpp"
#include "kirimaspice/util/units.hpp"

#include <fmt/ranges.h>  // fmt::join
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <sstream>
#include <utility>

namespace kirimaspice::parser {

using util::parse_value_with_unit;

// The models of the scope that a .MODEL line stands in
static ModelTable& model_scope(ParseState& state) {
    return state.inside_subcircuit ? state.config->subcircuit_models[state.current_subcircuit->name]
                                   : state.config->models;
}

// Whether the body of a subcircuit, or one around its definition, has cards of its own
bool has_subcircuit_models(const SimulationConfig& config, const std::string& subcircuit) {
    const auto own = config.subcircuit_models.find(subcircuit);
    if (own != config.subcircuit_models.end() && !own->second.empty()) return true;
    const auto around = config.subcircuit_around.find(subcircuit);
    return around != config.subcircuit_around.end() && has_subcircuit_models(config, around->second);
}

// Puts the cards of a subcircuit's own .MODEL lines in place of the cards of
// the netlist with their names, and before them those of the bodies around its
// definition
void use_subcircuit_models(SimulationConfig& config, const std::string& subcircuit) {
    if (const auto around = config.subcircuit_around.find(subcircuit); around != config.subcircuit_around.end()) {
        use_subcircuit_models(config, std::string(around->second));
    }
    const auto own = config.subcircuit_models.find(subcircuit);
    if (own == config.subcircuit_models.end()) return;
    for (const auto& [name, model] : own->second) {
        config.models.erase(name);
        config.models.emplace(name, model).first->second.of_subcircuit = true;
    }
}

// Whether the scope of a .MODEL line has a card of that name already, which
// is then used; the line is named in a warning
static bool warn_if_model_defined(const std::string& model_name, ParseState& state) {
    const auto warn = [&](const std::string& earlier) {
        spdlog::warn("Line {}: model {} is defined again{}; the first definition is used",
                     state.line_number, earlier,
                     state.inside_subcircuit
                         ? fmt::format(" in .SUBCKT {}", state.current_subcircuit->name)
                         : std::string());
        return true;
    };
    const auto& cards = model_scope(state);
    if (const auto earlier = cards.find(model_name); earlier != cards.end()) {
        return warn(earlier->second.name);
    }
    if (state.inside_subcircuit) {
        const auto earlier = state.instance_cards.find(util::to_upper_copy(model_name));
        if (earlier != state.instance_cards.end()) {
            return warn(earlier->second);
        }
    }
    return false;
}

// Keeps a .MODEL line of a .SUBCKT body with the body when it holds an
// expression in braces, which may use the parameters of the instance, or
// stands in an .IF block, which each instance decides:
// SubcircuitDefinition::substitute_parameters evaluates it for each instance,
// and BodyLineReader reads the card then. False for a card that is the same
// in every instance.
bool keep_card_for_instances(const std::vector<std::string>& tokens, const std::string& line,
                             ParseState& state) {
    if (!state.inside_subcircuit || tokens.size() < 3) return false;
    const std::string name = util::to_upper_copy(tokens[1]);
    const bool in_block = state.open_blocks > 0;
    // Behind a card in a block only the instance knows whether it is the first of its name
    // One of an unknown type, as for a compact model that is not loaded, is an error for an instance only
    if (!in_block && !state.cards_in_blocks.contains(name) && line.find('{') == std::string::npos &&
        known_card_type(tokens)) {
        return false;
    }
    if (!warn_if_model_defined(tokens[1], state)) {
        if (in_block) {
            state.cards_in_blocks.insert(name);
        } else if (!state.cards_in_blocks.contains(name)) {
            state.instance_cards.emplace(name, tokens[1]);
        }
        state.current_subcircuit->add_line(line, state.line_number);
    }
    return true;
}

// What cards for LTspice tell the reader of a data sheet, which no equation
// uses: the maker (mfg=OnSemi), the kind (type=Schottky) and the ratings of a
// diode, of a bipolar transistor, and of a power MOSFET, whose RON and QG are
// ratings too.
static bool is_told_to_the_reader(DeviceType type, const std::string& key, const std::string& value) {
    if (key == "mfg") return true;
    if (key == "type") return !value.empty() && (util::is_alpha(value[0]) || value[0] == '"');
    switch (type) {
        case DeviceType::DIODE:
            return key == "vpk" || key == "ipk" || key == "iave" || key == "irms" || key == "diss";
        case DeviceType::BJT_NPN:
        case DeviceType::BJT_PNP:
            return key == "vceo" || key == "icrating";
        case DeviceType::POWER_MOSFET_N:
        case DeviceType::POWER_MOSFET_P:
            return key == "vds" || key == "ron" || key == "qg";
        default:
            return false;
    }
}

// The type of a .MODEL card, by the word behind its name; nothing for an unknown one
std::optional<DeviceType> known_card_type(const std::vector<std::string>& tokens) {
    // Extract device type (may have parameters attached like "NPN(IS=1e-14")
    std::string device_type_str = tokens[2];
    size_t paren_pos = device_type_str.find('(');
    if (paren_pos != std::string::npos) {
        device_type_str = device_type_str.substr(0, paren_pos);
    }
    std::transform(device_type_str.begin(), device_type_str.end(), device_type_str.begin(), util::to_upper);

    // The words after the type, with or without parentheses around them
    const auto has_word = [&](std::string_view word) {
        for (size_t i = 2; i < tokens.size(); ++i) {
            std::string text = tokens[i];
            std::ranges::replace_if(text, [](char c) { return c == '(' || c == ')' || c == ','; }, ' ');
            const auto words = util::split_netlist_tokens(text);
            if (std::ranges::any_of(words, [&](const std::string& w) { return util::equals_icase(w, word); })) return true;
        }
        return false;
    };

    // Parse device type
    DeviceType device_type;
    if (device_type_str == "DAC_BRIDGE") {
        device_type = DeviceType::DAC_BRIDGE;
    } else if (device_type_str == "ADC_BRIDGE") {
        device_type = DeviceType::ADC_BRIDGE;
    } else if (device_type_str == "SW") {
        device_type = DeviceType::VSWITCH;
    } else if (device_type_str == "CSW") {
        device_type = DeviceType::ISWITCH;
    } else if (device_type_str == "LTRA") {
        device_type = DeviceType::TLINE_LOSSY;
    } else if (device_type_str == "R" || device_type_str == "RES") {
        device_type = DeviceType::RESISTOR;
    } else if (device_type_str == "C") {
        device_type = DeviceType::CAPACITOR;
    } else if (device_type_str == "L") {
        device_type = DeviceType::INDUCTOR;
    } else if (device_type_str == "NPN") {
        device_type = DeviceType::BJT_NPN;
    } else if (device_type_str == "PNP") {
        device_type = DeviceType::BJT_PNP;
    } else if (device_type_str == "D" || device_type_str == "DIODE") {
        device_type = DeviceType::DIODE;
    } else if (device_type_str == "NMOS") {
        device_type = DeviceType::MOSFET_N;
    } else if (device_type_str == "PMOS") {
        device_type = DeviceType::MOSFET_P;
    } else if (device_type_str == "VDMOS" || device_type_str == "VDMOSN" || device_type_str == "VDMOSP") {
        // The channel is a word among the parameters, NCHAN or PCHAN; N without one
        device_type = device_type_str == "VDMOSP" || has_word("PCHAN") ? DeviceType::POWER_MOSFET_P
                                                                       : DeviceType::POWER_MOSFET_N;
    } else if (device_type_str == "NMF") {
        device_type = DeviceType::MESFET_N;
    } else if (device_type_str == "PMF") {
        device_type = DeviceType::MESFET_P;
    } else if (device_type_str == "NJF") {
        device_type = DeviceType::JFET_N;
    } else if (device_type_str == "PJF") {
        device_type = DeviceType::JFET_P;
    } else {
        return std::nullopt;
    }
    return device_type;
}

static DeviceType model_card_type(const std::vector<std::string>& tokens, std::size_t line_number) {
    if (const auto type = known_card_type(tokens)) return *type;
    throw ParseError(fmt::format("Unknown .MODEL device type: {} (expected R, C, L, NPN, PNP, D, NMOS, PMOS, VDMOS, NMF, PMF, NJF, PJF, SW, CSW, LTRA, DAC_BRIDGE, ADC_BRIDGE)",
                                 util::to_upper_copy(tokens[2].substr(0, tokens[2].find('(')))), line_number);
}

void parse_model_directive(const std::vector<std::string>& tokens, ParseState& state) {
    // Parse .MODEL directive (Device model definitions)
    // Syntax: .MODEL <model_name> <type>(<param1>=<value1> <param2>=<value2> ...)
    // Example: .MODEL 2N3904 NPN(IS=1e-14 BF=200 VAF=100)
    if (tokens.size() < 3) {
        throw ParseError("Invalid .MODEL syntax: .MODEL <name> <type>(<params>)",
                        state.line_number);
    }

    std::string model_name = tokens[1];

    DeviceType device_type = model_card_type(tokens, state.line_number);

    // Parse parameters from parentheses or space-separated
    std::map<std::string, Real> params;
    std::string model_version;  // VERSION, as text

    // Reconstruct parameter string (may span multiple tokens)
    // Include tokens[2] in case it contains parameters (e.g., "NPN(IS=1e-14")
    std::string param_str;
    for (size_t i = 2; i < tokens.size(); ++i) {
        param_str += tokens[i];
        if (i + 1 < tokens.size()) param_str += " ";
    }

    // Extract content inside parentheses OR use space-separated parameters
    size_t paren_open = param_str.find('(');
    size_t paren_close = param_str.rfind(')');

    std::string params_content;
    if (paren_open != std::string::npos && paren_close != std::string::npos
        && paren_close > paren_open) {
        // Parentheses syntax: NMOS(LEVEL=8 VTH0=0.7)
        params_content = param_str.substr(paren_open + 1,
                                         paren_close - paren_open - 1);
    } else if (tokens.size() > 3) {
        // Space-separated syntax: NMOS LEVEL=8 VTH0=0.7
        // tokens[3] onwards are parameters
        for (size_t i = 3; i < tokens.size(); ++i) {
            params_content += tokens[i];
            if (i + 1 < tokens.size()) params_content += " ";
        }
    }

    // Parse key=value pairs. Each is one token, whatever blanks stood around
    // its '=' (util::split_netlist_line), and a brace expression stays in its
    // token when the text is split again.
    if (!params_content.empty()) {
        for (const std::string& current : util::split_netlist_tokens(params_content)) {
            const size_t eq_pos = current.find('=');
            if (eq_pos == std::string::npos) {
                continue;
            }
            std::string key = current.substr(0, eq_pos);
            const std::string value_str = current.substr(eq_pos + 1);

            if (key.empty() || value_str.empty()) {
                continue;
            }

            // Convert key to lowercase
            std::transform(key.begin(), key.end(), key.begin(), util::to_lower);

            if (is_told_to_the_reader(device_type, key, value_str)) continue;

            // VERSION is text, such as 4.8.3, not a number: it is kept as
            // written, for the model that compares it (bsim4_params_from_model)
            if (key == "version") {
                model_version = value_str;
                if (model_version.size() >= 2 &&
                    (model_version.front() == '\'' || model_version.front() == '"') &&
                    model_version.back() == model_version.front()) {
                    model_version = model_version.substr(1, model_version.size() - 2);
                }
                continue;
            }

            // Parse value (support expressions in { } )
            Real value;
            try {
                if (value_str.size() >= 2 && value_str.front() == '{' && value_str.back() == '}') {
                    std::string expr = value_str.substr(1, value_str.size() - 2);
                    value = state.evaluator->evaluate(expr);
                } else {
                    value = parse_value_with_unit(value_str);
                }
            } catch (const std::runtime_error& e) {
                throw ParseError(fmt::format(".MODEL {}: {}: {}", model_name, current, e.what()),
                                 state.line_number);
            }

            params[key] = value;
        }
    }

    // The LEVEL of a MOSFET card selects the device. A LEVEL that no device
    // has is an error, as in ngspice-47, not level 1.
    if (device_type == DeviceType::MOSFET_N || device_type == DeviceType::MOSFET_P) {
        auto level_it = params.find("level");
        if (level_it != params.end()) {
            int level = static_cast<int>(level_it->second);
            // LEVEL 9, ngspice's MOS9, and LEVEL 4, its BSIM1, are among the
            // levels no device has
            static constexpr int known_levels[] = {1, 3, 8, 10, 11, 12, 14, 20, 21, 49, 54};
            if (level_it->second != static_cast<Real>(level) ||
                std::find(std::begin(known_levels), std::end(known_levels), level) ==
                    std::end(known_levels)) {
                throw ParseError(
                    fmt::format("MOSFET model {}: LEVEL={} is not implemented (levels 1, 3, "
                                "8/49, 10, 11, 12, 14/54, 20, 21)",
                                model_name, level_it->second),
                    state.line_number);
            }
            if (level == 3) {
                // MOSFET Level 3 model
                if (device_type == DeviceType::MOSFET_N) {
                    device_type = DeviceType::MOSFET_LEVEL3_N;
                    spdlog::info("Detected Level 3 N-channel MOSFET model: {} (LEVEL={})",
                                model_name, level);
                } else {
                    device_type = DeviceType::MOSFET_LEVEL3_P;
                    spdlog::info("Detected Level 3 P-channel MOSFET model: {} (LEVEL={})",
                                model_name, level);
                }
            } else if (level == 8 || level == 49) {
                // BSIM3v3 model (ngspice uses LEVEL=8 or LEVEL=49)
                if (device_type == DeviceType::MOSFET_N) {
                    device_type = DeviceType::MOSFET_BSIM3_N;
                    spdlog::info("Detected BSIM3 N-channel MOSFET model: {} (LEVEL={})",
                                model_name, level);
                } else {
                    device_type = DeviceType::MOSFET_BSIM3_P;
                    spdlog::info("Detected BSIM3 P-channel MOSFET model: {} (LEVEL={})",
                                model_name, level);
                }
            } else if (level == 14 || level == 54) {
                // BSIM4 model: LEVEL 14 (as in ngspice) or 54, another number in use for it
                if (device_type == DeviceType::MOSFET_N) {
                    device_type = DeviceType::MOSFET_BSIM4_N;
                    spdlog::info("Detected BSIM4 N-channel MOSFET model: {} (LEVEL={})",
                                model_name, level);
                } else {
                    device_type = DeviceType::MOSFET_BSIM4_P;
                    spdlog::info("Detected BSIM4 P-channel MOSFET model: {} (LEVEL={})",
                                model_name, level);
                }
            } else if (level == 10) {
                // SiC MOSFET model
                if (device_type == DeviceType::MOSFET_N) {
                    device_type = DeviceType::MOSFET_SIC_N;
                    spdlog::info("Detected SiC N-channel MOSFET model: {} (LEVEL={})",
                                model_name, level);
                } else {
                    device_type = DeviceType::MOSFET_SIC_P;
                    spdlog::info("Detected SiC P-channel MOSFET model: {} (LEVEL={})",
                                model_name, level);
                }
            } else if (level == 11) {
                // GaN HEMT model
                if (device_type == DeviceType::MOSFET_N) {
                    device_type = DeviceType::GAN_HEMT_N;
                    spdlog::info("Detected GaN N-channel HEMT model: {} (LEVEL={})",
                                model_name, level);
                } else {
                    device_type = DeviceType::GAN_HEMT_P;
                    spdlog::info("Detected GaN P-channel HEMT model: {} (LEVEL={})",
                                model_name, level);
                }
            } else if (level == 12) {
                // FinFET model
                if (device_type == DeviceType::MOSFET_N) {
                    device_type = DeviceType::FINFET_N;
                    spdlog::info("Detected FinFET N-channel model: {} (LEVEL={})",
                                model_name, level);
                } else {
                    device_type = DeviceType::FINFET_P;
                    spdlog::info("Detected FinFET P-channel model: {} (LEVEL={})",
                                model_name, level);
                }
            } else if (level == 20) {
                // VDMOS model
                if (device_type == DeviceType::MOSFET_N) {
                    device_type = DeviceType::VDMOS_N;
                    spdlog::info("Detected VDMOS N-channel model: {} (LEVEL={})",
                                model_name, level);
                } else {
                    device_type = DeviceType::VDMOS_P;
                    spdlog::info("Detected VDMOS P-channel model: {} (LEVEL={})",
                                model_name, level);
                }
            } else if (level == 21) {
                // IGBT model
                if (device_type == DeviceType::MOSFET_N) {
                    device_type = DeviceType::IGBT_N;
                    spdlog::info("Detected IGBT N-channel model: {} (LEVEL={})",
                                model_name, level);
                } else {
                    device_type = DeviceType::IGBT_P;
                    spdlog::info("Detected IGBT P-channel model: {} (LEVEL={})",
                                model_name, level);
                }
            }
        }
    }

    // The model parameters are in netlist units here. Only semiconductor
    // cards inherit TNOM. Bridges, switches and lines have no temperature model.
    if (state.config->nominal_temperature_celsius &&
        device_type != DeviceType::ADC_BRIDGE && device_type != DeviceType::DAC_BRIDGE &&
        device_type != DeviceType::VSWITCH && device_type != DeviceType::ISWITCH &&
        device_type != DeviceType::TLINE_LOSSY) {
        params.try_emplace("tnom", *state.config->nominal_temperature_celsius);
    }

    // Store model definition
    ModelDefinition model;
    model.name = model_name;
    model.device_type = device_type;
    model.params = params;
    model.version = model_version;
    model.line = state.line_number;

    // A .MODEL in a .SUBCKT is local to its body, where it hides a global
    // model of its name (BodyLineReader); one at the top level is global.
    // Model names are compared without regard to case (find_model), and of
    // two definitions of a name in one scope the first is used, as in
    // ngspice-47 (run 2026-11-21); the second is named in a warning.
    if (warn_if_model_defined(model_name, state)) {
        return;
    }
    if (state.altered_models && !state.inside_subcircuit) alter_model_card(model, "", *state.altered_models);
    model_scope(state)[model_name] = model;

    spdlog::debug("Parsed .MODEL {} ({} parameters)", model_name, params.size());
}

void parse_subckt_directive(const std::vector<std::string>& tokens, ParseState& state) {
    // Parse .SUBCKT directive
    // Syntax: .SUBCKT <name> <pin1> <pin2> ... [PARAM=VALUE ...]
    if (tokens.size() < 2) {
        throw ParseError("Invalid .SUBCKT syntax: .SUBCKT <name> <pin1> <pin2> ...",
                        state.line_number);
    }

    std::string subckt_name = tokens[1];
    std::vector<std::string> pins;
    std::map<std::string, Real> params;
    std::map<std::string, std::string> expressions;

    // Parse pins and parameters; the keyword PARAMS: before the parameters
    // is optional, as in ngspice
    for (size_t i = 2; i < tokens.size(); ++i) {
        const std::string& token = tokens[i];
        if (util::equals_icase(token, "PARAMS:")) {
            continue;
        }

        // Check if parameter (contains '=')
        size_t eq_pos = token.find('=');
        if (eq_pos != std::string::npos) {
            // Parameter: PARAM=VALUE
            std::string param_name = token.substr(0, eq_pos);
            std::string param_value_str = token.substr(eq_pos + 1);

            // Convert param name to upper case (SPICE convention)
            std::transform(param_name.begin(), param_name.end(), param_name.begin(), util::to_upper);

            // An expression may use the other parameters, so that its value
            // belongs to an instance (SubcircuitDefinition::substitute_parameters).
            // It has one here only when the global parameters are enough.
            params.erase(param_name);
            expressions.erase(param_name);
            if (param_value_str.starts_with('{') && param_value_str.ends_with('}')) {
                expressions[param_name] = param_value_str;
                try {
                    params[param_name] = read_element_value(param_value_str, state);
                } catch (const std::runtime_error&) {
                }
            } else {
                params[param_name] = read_element_value(param_value_str, state);
            }
        } else {
            // Pin name
            pins.push_back(token);
        }
    }

    // Create subcircuit definition
    circuit::SubcircuitDefinition def(subckt_name, pins, state.line_number);
    def.default_params = params;
    def.default_expressions = expressions;

    if (state.inside_subcircuit) {
        state.outer_bodies.push_back({std::move(*state.current_subcircuit), std::move(state.instance_cards),
                                      state.open_blocks, std::move(state.cards_in_blocks)});
    }
    state.current_subcircuit = def;
    state.inside_subcircuit = true;
    state.instance_cards.clear();
    state.open_blocks = 0;
    state.cards_in_blocks.clear();

    spdlog::debug("Started .SUBCKT: name={}, pins={}, params={}",
                 subckt_name, pins.size(), params.size());
}

void parse_ends_directive(const std::vector<std::string>& tokens, ParseState& state) {
    // End of subcircuit definition
    if (!state.inside_subcircuit) {
        throw ParseError(".ENDS without matching .SUBCKT", state.line_number);
    }

    // Optionally verify subcircuit name matches
    if (tokens.size() > 1) {
        std::string ends_name = tokens[1];
        if (ends_name != state.current_subcircuit->name) {
            spdlog::warn("Line {}: .ENDS name '{}' does not match .SUBCKT name '{}'",
                        state.line_number, ends_name, state.current_subcircuit->name);
        }
    }

    // Register subcircuit in circuit
    try {
        state.circuit->subcircuits().register_subcircuit(*state.current_subcircuit);
    } catch (const std::runtime_error& e) {
        throw ParseError(e.what(), state.current_subcircuit->definition_line);
    }

    spdlog::debug("Ended .SUBCKT: name={}, internal_lines={}",
                 state.current_subcircuit->name,
                 state.current_subcircuit->internal_netlist_lines.size());

    // The body around it goes on, if any
    state.inside_subcircuit = !state.outer_bodies.empty();
    if (state.inside_subcircuit) {
        auto& outer = state.outer_bodies.back();
        state.current_subcircuit = std::move(outer.definition);
        state.instance_cards = std::move(outer.instance_cards);
        state.open_blocks = outer.open_blocks;
        state.cards_in_blocks = std::move(outer.cards_in_blocks);
        state.outer_bodies.pop_back();
    } else {
        state.current_subcircuit.reset();
    }
}

} // namespace kirimaspice::parser
