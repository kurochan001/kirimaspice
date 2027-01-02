// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/parser/semiconductors.cpp
#include "semiconductors.hpp"
#include "binned_models.hpp"

#include "kirimaspice/devices/device.hpp"
#include "kirimaspice/devices/diode.hpp"
#include "kirimaspice/devices/jfet_level2.hpp"
#include "kirimaspice/devices/piecewise_diode.hpp"
#include "kirimaspice/devices/resistor.hpp"
#include "kirimaspice/devices/mesfet.hpp"
#include "kirimaspice/devices/mosfet_bsim3_params.hpp"
#include "kirimaspice/devices/mosfet_bsim4_params.hpp"
#include "kirimaspice/devices/mosfet_level3_params.hpp"
#include "kirimaspice/devices/power_mosfet.hpp"
#include "kirimaspice/devices/self_heating.hpp"
#include "kirimaspice/devices/switch.hpp"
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
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace kirimaspice::parser {

// The card that a type keyword on an element line (NPN, PNP, NMOS, PMOS, NMF,
// PMF) names, or nullptr when the keyword names no card and stands for the
// type with its defaults. An element line names a model, and a card of that
// name is that model wherever it lies in the netlist, as in ngspice-45.2
// (run 2026-11-29: Q1 c b 0 NPN with .model NPN NPN(IS=1e-15 BF=50) carries
// 1.18720e-05 A at VBE = 0.6 V, and an M and a Z line take the cards named
// NMOS and NMF that follow them). While such a card is still further down, the
// line is put off as any line whose model comes later is (UnresolvedDefinition);
// a card of that name that the line cannot see, one local to a subcircuit,
// leaves the keyword.
static const ModelDefinition* card_named_as_keyword(const std::string& keyword, ParseState& state) {
    if (const ModelDefinition* model = state.config->find_model(keyword)) {
        return model;
    }
    if (state.keyword_named_cards.count(keyword) && !state.resolving_deferred) {
        throw UnresolvedDefinition(fmt::format("The model {} is defined further down", keyword),
                                   state.line_number);
    }
    return nullptr;
}

// A value of a card that has no meaning below 0 is not used and is named, once
// per card. A series resistance (RE and RC of a bipolar transistor, RD and RS
// of a level-3 MOSFET) is not put in the circuit then
// (CircuitGraph::series_resistor_node takes the positive ones); ngspice-45.2
// puts the negative resistance in the circuit.
static void warn_negative_values(
    ParseState& state, const std::string& what,
    std::initializer_list<std::pair<const char*, Real>> values) {
    for (const auto& [name, value] : values) {
        if (value < 0.0 && state.warned_card_names.insert(what + ": negative " + name).second) {
            spdlog::warn("{}: a negative {} is not used", what, name);
        }
    }
}

// Whether a device heats itself: the word THERMAL behind its model. In front
// of it the word may name a node.
static bool heats_itself(const std::vector<std::string>& tokens, std::size_t model_index) {
    return std::any_of(tokens.begin() + static_cast<std::ptrdiff_t>(std::min(model_index + 1, tokens.size())),
                       tokens.end(), [](const std::string& word) { return util::equals_icase(word, "THERMAL"); });
}

// The thermal resistances and the heat capacity of a card. Without the first
// there is no way for the heat: ngspice-47 leaves the self-heating out then.
static devices::HeatPathCard read_heat_path(const ModelDefinition& model, const std::string& dev_name,
                                            const char* resistance, const char* capacitance, Real case_resistance,
                                            const ParseState& state) {
    const auto value = [&](const char* name, Real fallback) {
        const auto found = model.params.find(name);
        return found == model.params.end() ? fallback : found->second;
    };
    devices::HeatPathCard card{value(resistance, 0.0), value(capacitance, 1e-5), case_resistance};
    if (!model.params.contains(resistance)) {
        throw ParseError(fmt::format("{}: THERMAL needs {} on the card {}", dev_name, util::to_upper_copy(resistance),
                                     model.name), state.line_number);
    }
    if (const char* error = card.error()) {
        throw ParseError(fmt::format("{}: card {}: {}", dev_name, model.name, error), state.line_number);
    }
    return card;
}

// Whether the W and L of the element line give the area and the perimeter of a
// diode: LEVEL=3, whose junction is otherwise that of level 1
static bool is_diode_of_size(const ModelDefinition& model) {
    const auto level = model.params.find("level");
    return level != model.params.end() && level->second == 3.0;
}

// The parameters of a diode's card. Every name that the diode does not use is
// named in a warning. heated: with THERMAL on the element line
static devices::DiodeParams read_diode_card(const ModelDefinition& model, const std::string& name, bool heated,
                                            ParseState& state) {
    using P = devices::DiodeParams;
    P card;
    card.tnom = state.default_tnom_kelvin();
    std::vector<std::string> unused;
    for (const auto& [key, value] : model.params) {
        const auto parameter = P::named(key);
        if (parameter) {
            card.*parameter = parameter == &P::tnom ? core::celsius_to_kelvin(value) : value;
        } else if ((key != "level" || (value != 1.0 && value != 3.0)) && !(key == "xw" && is_diode_of_size(model)) &&
                   !(heated && (key == "rth0" || key == "cth0"))) {
            unused.push_back(key);
        }
    }
    const std::string what = "Diode model " + name;
    warn_unused_card_names(state, what, unused);

    // A negative value of these has no meaning. BV, IBV and the knee currents
    // are not there when they are 0, as in ngspice-47.
    const std::pair<const char*, Real P::*> not_negative[] = {
        {"RS", &P::rs}, {"RSW", &P::rsw}, {"TT", &P::tt}, {"KF", &P::kf}, {"BV", &P::bv}, {"IBV", &P::ibv},
        {"IBVL", &P::ibvl}, {"IKF", &P::ikf}, {"IKR", &P::ikr}, {"IKP", &P::ikp}, {"JSW", &P::jsw},
        {"ISR", &P::isr}, {"JTUN", &P::jtun}, {"JTUNSW", &P::jtunsw}};
    for (const auto& [parameter_name, parameter] : not_negative) {
        warn_negative_values(state, what, {{parameter_name, card.*parameter}});
        if (card.*parameter < 0.0) card.*parameter = P{}.*parameter;
    }
    if (card.ibv == 0.0) card.ibv = P{}.ibv;
    if (const char* error = card.error()) {
        throw ParseError(fmt::format("{}: {}", what, error), state.line_number);
    }
    return card;
}

// Whether a diode's card asks for straight lines in place of the junction, by
// one of the five names that make LTspice take them
static bool is_piecewise_diode(const ModelDefinition& model) {
    return std::ranges::any_of(std::array{"ron", "roff", "vfwd", "vrev", "rrev"},
                               [&](const char* key) { return model.params.contains(key); });
}

static devices::PiecewiseDiodeParams read_piecewise_diode_card(const ModelDefinition& model, const std::string& name,
                                                               ParseState& state) {
    devices::PiecewiseDiodeParams card;
    const std::string what = "Diode model " + name;
    const auto read = [&](const std::string& key, Real value, bool may_be_zero) {
        if (!(value > 0.0 || (may_be_zero && value == 0.0))) {
            throw ParseError(fmt::format("{}: {} must {}", what, util::to_upper_copy(key),
                                         may_be_zero ? "not be negative" : "be positive"), state.line_number);
        }
        return value;
    };
    std::vector<std::string> unused;
    for (const auto& [key, value] : model.params) {
        if (key == "ron") card.on_resistance = read(key, value, false);
        else if (key == "roff") card.off_resistance = read(key, value, false);
        else if (key == "rrev") card.reverse_resistance = read(key, value, false);
        else if (key == "vfwd") card.forward_voltage = read(key, value, true);
        else if (key == "vrev") card.breakdown_voltage = read(key, value, true);
        else if (key == "ilimit") card.forward_limit = read(key, value, false);
        else if (key == "revilimit") card.reverse_limit = read(key, value, false);
        else if (key == "epsilon") card.forward_transition = read(key, value, true);
        else if (key == "revepsilon") card.reverse_transition = read(key, value, true);
        else if (key != "level" || value != 1.0) unused.push_back(key);
    }
    warn_unused_card_names(state, what, unused);
    return card;
}

// D<name> <anode> <cathode> <model> with such a card
static void parse_piecewise_diode(const std::vector<std::string>& tokens, const ModelDefinition& model,
                                  const std::string& model_name, const std::string& dev_name, ParseState& state) {
    if (heats_itself(tokens, 3)) {
        throw ParseError(fmt::format("{}: a diode with RON, ROFF, VFWD, VREV or RREV has no temperature, so no THERMAL",
                                     dev_name), state.line_number);
    }
    for (std::size_t i = 4; i < tokens.size(); ++i) warn_unused_token(state, dev_name, tokens[i]);
    state.circuit->add_piecewise_diode(dev_name, tokens[1], tokens[2],
                                       read_piecewise_diode_card(model, model_name, state));
    state.circuit->get_device(dev_name)->set_parallel_copies(state.copies);
}

// The index of the model token of a D line: 3, or 4 where a node for the
// temperature stands before the model, D<name> <a> <c> <tj> <model> THERMAL
std::size_t diode_model_index(const std::vector<std::string>& tokens, const SimulationConfig& config) {
    if (!heats_itself(tokens, 3) || util::equals_icase(tokens[4], "THERMAL")) return 3;
    const auto names_model = [&](std::size_t i) { return config.find_model(util::to_upper_copy(tokens[i])) != nullptr; };
    if (names_model(4) || names_model(3)) return names_model(4) ? 4 : 3;
    // A model that is not known yet: behind it stands a number or a parameter
    return tokens[4].find('=') != std::string::npos || util::is_digit(tokens[4][0]) ||
                   tokens[4].find_first_of(".{'") == 0 ? 3 : 4;
}

void parse_diode_device(const std::vector<std::string>& tokens, const std::string& dev_name, ParseState& state) {
    // D<name> <anode> <cathode> [<model> [<area>]] [IS=<v>] [N=<v>] [AREA=<v>] [PJ=<v>]
    // D<name> <anode> <cathode> [<tj>] <model> [<area>] THERMAL [AREA=<v>] [PJ=<v>]
    // The defaults of a line without a model are those of an empty card.
    // With a card of LEVEL=3, W=<v> and L=<v> in place of AREA and PJ.
    if (tokens.size() < 3) {
        throw ParseError("Invalid diode syntax: D<name> <anode> <cathode> [model | parameters]", state.line_number);
    }
    const std::string& anode = tokens[1];
    const std::string& cathode = tokens[2];

    devices::DiodeParams card;
    card.tnom = state.default_tnom_kelvin();
    size_t param_start = 3;
    const std::size_t model_index = diode_model_index(tokens, *state.config);
    const bool heated = heats_itself(tokens, model_index);
    devices::HeatPathCard heat_path;
    bool by_size = false;
    Real xw = 0.0;
    std::optional<Real> width, length;
    if (tokens.size() > model_index && tokens[model_index].find('=') == std::string::npos) {
        std::string name = tokens[model_index];
        std::transform(name.begin(), name.end(), name.begin(), util::to_upper);
        const ModelDefinition* model = state.config->find_model(name);
        if (!model) throw UnresolvedDefinition(fmt::format("Undefined diode model: {}", name), state.line_number);
        if (model->device_type != DeviceType::DIODE) {
            throw ParseError(fmt::format("Model {} is not a DIODE model", name), state.line_number);
        }
        if (is_piecewise_diode(*model)) {
            parse_piecewise_diode(tokens, *model, name, dev_name, state);
            return;
        }
        card = read_diode_card(*model, name, heated, state);
        if (heated) heat_path = read_heat_path(*model, dev_name, "rth0", "cth0", 0.0, state);
        by_size = is_diode_of_size(*model);
        if (const auto wider = model->params.find("xw"); by_size && wider != model->params.end()) {
            xw = wider->second * state.config->size_scale;  // in the unit of the line, as in ngspice-47
        }
        param_start = model_index + 1;
    }

    // Parse optional parameters (can override model parameters)
    for (size_t i = param_start; i < tokens.size(); ++i) {
        std::string param = tokens[i];
        std::transform(param.begin(), param.end(), param.begin(), util::to_lower);

        size_t eq_pos = param.find('=');
        if (eq_pos != std::string::npos) {
            const std::string key = param.substr(0, eq_pos), value_str = param.substr(eq_pos + 1);
            const Real value = read_element_value(value_str, state);
            if (key == "is") {
                card.is = value;
            } else if (key == "n") {
                card.n = value;
            } else if (key == "area") {
                card.area = read_area(value_str, dev_name, state);
            } else if (key == "pj" || key == "perim") {
                if (!(value >= 0.0)) {
                    throw ParseError(fmt::format("{}: PJ must not be negative", dev_name), state.line_number);
                }
                card.pj = value;
            } else if (by_size && (key == "w" || key == "l")) {
                (key == "w" ? width : length) = value * state.config->size_scale;
            } else {
                warn_unused_token(state, dev_name, tokens[i]);
            }
        } else if (i == param_start && i > 3 && is_positional_area(tokens[i]) &&
                   !(heated && param == "thermal")) {
            card.area = read_area(tokens[i], dev_name, state);
        } else if (!(heated && param == "thermal")) {
            warn_unused_token(state, dev_name, tokens[i]);
        }
    }
    if (width && length) {
        const Real w = *width + xw, l = *length + xw;
        if (!(w > 0.0 && l > 0.0)) {
            throw ParseError(fmt::format("{}: W and L with XW of the card must be positive", dev_name), state.line_number);
        }
        card.area = w * l;
        card.pj = 2.0 * (w + l);
    } else if (width || length) {
        warn_unused_token(state, dev_name, width ? "W without L" : "L without W");
    }

    // RS, as in SPICE: the junction sits between an internal node and the
    // cathode, and RS between the anode and that node
    const auto add = [&](const std::string& name, const std::string& node, const std::string& resistor,
                         const devices::DiodeParams& junction) {
        std::string junction_anode = anode;
        if (junction.rs > 0.0) {
            junction_anode = node;
            state.circuit->add_resistor(resistor, anode, junction_anode, junction.rs / (junction.area * state.copies));
            static_cast<devices::Resistor&>(*state.circuit->get_device(resistor))
                .set_temperature_coefficients(junction.trs1, junction.trs2, junction.tnom);
        }
        state.circuit->add_diode(name, junction_anode, cathode, junction);
        state.circuit->get_device(name)->set_parallel_copies(state.copies);
    };
    // With RSW the sidewall is a diode of its own, with its own resistance
    std::optional<devices::DiodeParams> sidewall;
    if (card.rsw > 0.0 && card.pj > 0.0) {
        sidewall = card.sidewall();
        card.pj = 0.0;
    }
    const std::size_t first = state.circuit->get_devices().size();
    add(dev_name, dev_name + "#internal", dev_name + "#rs", card);
    if (sidewall) add(dev_name + "#sw", dev_name + "#internalsw", dev_name + "#rsw", *sidewall);
    if (heated) {
        state.circuit->add_self_heating(dev_name, first, model_index == 4 ? tokens[3] : dev_name + "#tj", std::nullopt,
                                        heat_path, state.copies);
    }
}

// The name of a switch's model on an S or W line, and ON or OFF after it. The
// card gives VT and VH (IT and IH for a W), RON and ROFF, with the defaults of
// ngspice-47: 0, 0, 1 ohm and 1/GMIN.
static devices::SwitchParams read_switch_card(const std::vector<std::string>& tokens, std::size_t model_index,
                                              DeviceType type, const std::string& dev_name, ParseState& state) {
    const std::string& name = tokens[model_index];
    const ModelDefinition* model = state.config->find_model(name);
    if (!model) {
        throw UnresolvedDefinition(fmt::format("Undefined switch model: {}", name), state.line_number);
    }
    const bool voltage = type == DeviceType::VSWITCH;
    if (model->device_type != type) {
        throw ParseError(fmt::format("Model {} is not of the type {}", name, voltage ? "SW" : "CSW"),
                         state.line_number);
    }
    devices::SwitchParams params;
    std::vector<std::string> unused;
    for (const auto& [key, value] : model->params) {
        if (key == (voltage ? "vt" : "it")) {
            params.threshold = value;
        } else if (key == (voltage ? "vh" : "ih")) {
            params.hysteresis = value;
        } else if (key == "ron" || key == "roff") {
            if (!(value > 0.0)) {
                throw ParseError(fmt::format("Model {}: {} must be positive", name, util::to_upper_copy(key)),
                                 state.line_number);
            }
            if (key == "ron") {
                params.on_resistance = value;
            } else {
                params.off_resistance = value;
            }
        } else {
            unused.push_back(util::to_upper_copy(key));
        }
    }
    warn_unused_card_names(state, fmt::format("Model {}", name), unused);
    for (std::size_t i = model_index + 1; i < tokens.size(); ++i) {
        if (util::equals_icase(tokens[i], "ON")) {
            params.initially_on = true;
        } else if (util::equals_icase(tokens[i], "OFF")) {
            params.initially_on = false;
        } else {
            warn_unused_token(state, dev_name, tokens[i]);
        }
    }
    return params;
}

// The letter S has two elements, told apart by the form of the line: a switch
// has four nodes and a model, an SCR three nodes and NAME=value parameters
bool is_switch_line(const std::vector<std::string>& tokens) {
    return tokens.size() > 5 && tokens[4].find('=') == std::string::npos &&
           tokens[5].find('=') == std::string::npos;
}

// A switch in a subcircuit instance with M copies: M equal switches in
// parallel, whose control is the voltage of one and the current of all
static void add_switch_copies(devices::SwitchParams& params, bool current_control, const ParseState& state) {
    params.on_resistance /= state.instance_copies;
    if (params.off_resistance) *params.off_resistance /= state.instance_copies;
    if (current_control) {
        params.threshold *= state.instance_copies;
        params.hysteresis *= state.instance_copies;
    }
}

static void parse_voltage_switch_device(const std::vector<std::string>& tokens, const std::string& dev_name,
                                        ParseState& state) {
    // S<name> <n+> <n-> <nc+> <nc-> <model> [ON|OFF]
    auto params = read_switch_card(tokens, 5, DeviceType::VSWITCH, dev_name, state);
    add_switch_copies(params, false, state);
    state.circuit->add_switch(dev_name, tokens[1], tokens[2], tokens[3], tokens[4], params);
    state.circuit->get_device(dev_name)->set_parallel_copies(state.instance_copies);  // of ROFF = 1 / GMIN
}

void parse_current_switch_device(const std::vector<std::string>& tokens, const std::string& dev_name,
                                 ParseState& state) {
    if (tokens.size() < 5) {
        throw ParseError("Invalid switch syntax: W<name> <n+> <n-> V<control> <model> [ON|OFF]",
                         state.line_number);
    }
    auto params = read_switch_card(tokens, 4, DeviceType::ISWITCH, dev_name, state);
    add_switch_copies(params, true, state);
    state.circuit->add_switch(dev_name, tokens[1], tokens[2], tokens[3], params);
    state.circuit->get_device(dev_name)->set_parallel_copies(state.instance_copies);
}

void parse_scr_device(const std::vector<std::string>& tokens, const std::string& dev_name, ParseState& state) {
    // SCR (Silicon Controlled Rectifier / Thyristor): S<name> <anode> <cathode> <gate> [model_name | parameters]
    if (is_switch_line(tokens)) {
        parse_voltage_switch_device(tokens, dev_name, state);
        return;
    }
    if (tokens.size() < 4) {
        throw ParseError("Invalid SCR syntax: S<name> <anode> <cathode> <gate> [model | parameters]", state.line_number);
    }
    std::string anode = tokens[1];
    std::string cathode = tokens[2];
    std::string gate = tokens[3];

    // Default SCR_N parameters
    Real vbf = 400.0;   // Forward breakover voltage [V] (100-1200V typical)
    Real igt = 20e-3;   // Gate trigger current [A] (5-50mA typical)
    Real ih = 10e-3;    // Holding current [A] (5-50mA typical)
    Real il = 30e-3;    // Latching current [A] (typically 2-3× IH)
    Real vgt = 1.0;     // Gate trigger voltage [V] (0.7-1.5V typical)
    Real ron = 0.1;     // On-state resistance [Ω] (0.01-1Ω typical)
    Real vtm = 1.5;     // On-state voltage drop [V] (1-2V typical)
    Real dv_dt = 10.0;  // dv/dt rating [V/μs] (optional, future use)
    Real tnom = state.default_tnom_kelvin();

    // Check if tokens[4] is a model reference
    size_t param_start = 4;
    if (tokens.size() > 4) {
        std::string potential_model = tokens[4];
        std::transform(potential_model.begin(), potential_model.end(), potential_model.begin(), util::to_upper);

        // Check if it's a parameter (contains '=')
        if (potential_model.find('=') == std::string::npos) {
            // It's a model reference
            const ModelDefinition* found_model = state.config->find_model(potential_model);
            if (found_model != nullptr) {
                const ModelDefinition& model = *found_model;

                // Verify model type
                if (model.device_type != DeviceType::SCR_N && model.device_type != DeviceType::SCR_P) {
                    throw ParseError(fmt::format("Model {} is not an SCR model", potential_model),
                                   state.line_number);
                }

                // Apply model parameters
                if (model.params.count("vbf")) vbf = model.params.at("vbf");
                if (model.params.count("igt")) igt = model.params.at("igt");
                if (model.params.count("ih")) ih = model.params.at("ih");
                if (model.params.count("il")) il = model.params.at("il");
                if (model.params.count("vgt")) vgt = model.params.at("vgt");
                if (model.params.count("ron")) ron = model.params.at("ron");
                if (model.params.count("vtm")) vtm = model.params.at("vtm");
                if (model.params.count("dv_dt")) dv_dt = model.params.at("dv_dt");
                if (model.params.count("tnom")) tnom = core::celsius_to_kelvin(model.params.at("tnom"));

                param_start = 5;  // Skip model name in parameter parsing
            }
            else {
                // As for every model name: one defined nowhere in the netlist
                // is an error, not the defaults without a message. .MODEL has
                // no SCR type, so the name is never found there.
                throw UnresolvedDefinition(
                    fmt::format("Undefined SCR model: {} (an SCR takes NAME=value parameters, "
                                "and a switch four nodes before its model)",
                                potential_model),
                    state.line_number);
            }
        }
    }

    // Parse optional parameters (can override model parameters)
    for (size_t i = param_start; i < tokens.size(); ++i) {
        std::string param = tokens[i];
        std::transform(param.begin(), param.end(), param.begin(), util::to_lower);

        size_t eq_pos = param.find('=');
        if (eq_pos != std::string::npos) {
            std::string key = param.substr(0, eq_pos);
            std::string value_str = param.substr(eq_pos + 1);

            const Real value = read_element_value(value_str, state);

            if (key == "vbf") {
                vbf = value;
            } else if (key == "igt") {
                igt = value;
            } else if (key == "ih") {
                ih = value;
            } else if (key == "il") {
                il = value;
            } else if (key == "vgt") {
                vgt = value;
            } else if (key == "ron") {
                ron = value;
            } else if (key == "vtm") {
                vtm = value;
            } else if (key == "dv_dt") {
                dv_dt = value;
            } else if (key == "tnom") {
                tnom = core::celsius_to_kelvin(value);
            } else {
                warn_unused_token(state, dev_name, tokens[i]);
            }
        } else {
            warn_unused_token(state, dev_name, tokens[i]);
        }
    }

    state.circuit->add_scr_n(dev_name, anode, cathode, gate, vbf, igt, ih, il, vgt, ron, vtm, dv_dt, tnom);
    spdlog::debug("Added SCR_N: {} A={} K={} G={} VBF={:.1f}V IGT={:.3e}A IH={:.3e}A IL={:.3e}A "
                 "VGT={:.3f}V RON={:.3f}Ω VTM={:.3f}V DV_DT={:.1f}V/μs",
                 dev_name, anode, cathode, gate, vbf, igt, ih, il, vgt, ron, vtm, dv_dt);
}

void parse_triac_device(const std::vector<std::string>& tokens, const std::string& dev_name, ParseState& state) {
    // TRIAC (Triode for Alternating Current): Y<name> <mt2> <mt1> <gate> [model_name | parameters]
    // TRIAC implementation - bidirectional thyristor
    if (tokens.size() < 4) {
        throw ParseError("Invalid TRIAC syntax: Y<name> <mt2> <mt1> <gate> [model | parameters]", state.line_number);
    }
    std::string mt2 = tokens[1];
    std::string mt1 = tokens[2];
    std::string gate = tokens[3];

    // Default TRIAC parameters
    Real vbo = 400.0;    // Breakover voltage [V] (100-800V typical, both directions)
    Real igt = 20e-3;    // Gate trigger current [A] (5-50mA typical, both directions)
    Real ih = 10e-3;     // Holding current [A] (5-50mA typical, both directions)
    Real vgt = 1.0;      // Gate trigger voltage [V] (0.7-1.5V typical)
    Real ron = 0.1;      // On-state resistance [Ω] (0.01-1Ω typical)
    Real vtm = 1.5;      // On-state voltage drop [V] (1-2V typical)
    Real dv_dt = 10.0;   // dv/dt rating [V/μs] (optional, for snubber circuit design)
    Real tnom = state.default_tnom_kelvin();

    // Check if tokens[4] is a model reference
    size_t param_start = 4;
    if (tokens.size() > 4) {
        std::string potential_model = tokens[4];
        std::transform(potential_model.begin(), potential_model.end(), potential_model.begin(), util::to_upper);

        // Check if it's a parameter (contains '=')
        if (potential_model.find('=') == std::string::npos) {
            // It's a model reference
            const ModelDefinition* found_model = state.config->find_model(potential_model);
            if (found_model != nullptr) {
                const ModelDefinition& model = *found_model;

                // Verify model type
                if (model.device_type != DeviceType::TRIAC) {
                    throw ParseError(fmt::format("Model {} is not a TRIAC model", potential_model),
                                   state.line_number);
                }

                // Apply model parameters
                if (model.params.count("vbo")) vbo = model.params.at("vbo");
                if (model.params.count("igt")) igt = model.params.at("igt");
                if (model.params.count("ih")) ih = model.params.at("ih");
                if (model.params.count("vgt")) vgt = model.params.at("vgt");
                if (model.params.count("ron")) ron = model.params.at("ron");
                if (model.params.count("vtm")) vtm = model.params.at("vtm");
                if (model.params.count("dv_dt") || model.params.count("dvdt")) {
                    dv_dt = model.params.count("dv_dt") ? model.params.at("dv_dt") : model.params.at("dvdt");
                }
                if (model.params.count("tnom")) tnom = core::celsius_to_kelvin(model.params.at("tnom"));

                param_start = 5;  // Skip model name in parameter parsing
            }
            else {
                throw UnresolvedDefinition(
                    fmt::format("Undefined TRIAC model: {} (a TRIAC takes NAME=value parameters)",
                                potential_model),
                    state.line_number);
            }
        }
    }

    // Parse optional parameters (can override model parameters)
    for (size_t i = param_start; i < tokens.size(); ++i) {
        std::string param = tokens[i];
        std::transform(param.begin(), param.end(), param.begin(), util::to_lower);

        size_t eq_pos = param.find('=');
        if (eq_pos != std::string::npos) {
            std::string key = param.substr(0, eq_pos);
            std::string value_str = param.substr(eq_pos + 1);

            const Real value = read_element_value(value_str, state);

            if (key == "vbo") {
                vbo = value;
            } else if (key == "igt") {
                igt = value;
            } else if (key == "ih") {
                ih = value;
            } else if (key == "vgt") {
                vgt = value;
            } else if (key == "ron") {
                ron = value;
            } else if (key == "vtm") {
                vtm = value;
            } else if (key == "dv_dt" || key == "dvdt") {
                dv_dt = value;
            } else if (key == "tnom") {
                tnom = core::celsius_to_kelvin(value);
            } else {
                warn_unused_token(state, dev_name, tokens[i]);
            }
        } else {
            warn_unused_token(state, dev_name, tokens[i]);
        }
    }

    state.circuit->add_triac(dev_name, mt2, mt1, gate, vbo, igt, ih, vgt, ron, vtm, dv_dt, tnom);
    spdlog::debug("Added TRIAC: {} MT2={} MT1={} G={} VBO={:.1f}V IGT={:.3e}A IH={:.3e}A "
                 "VGT={:.3f}V RON={:.3f}Ω VTM={:.3f}V DV_DT={:.1f}V/μs",
                 dev_name, mt2, mt1, gate, vbo, igt, ih, vgt, ron, vtm, dv_dt);
}

// The values of an NJF or PJF card with LEVEL=2, but RD and RS; the names that
// the model does not have go to `unused`
static devices::JfetLevel2Card read_jfet_level2_card(const ModelDefinition& model, std::vector<std::string>& unused) {
    using Card = devices::JfetLevel2Card;
    static const std::map<std::string, Real Card::*> values{
        {"beta", &Card::beta},   {"vto", &Card::vto},     {"vt0", &Card::vto},     {"lambda", &Card::lambda},
        {"vbi", &Card::vbi},     {"pb", &Card::vbi},      {"p", &Card::p},         {"q", &Card::q},
        {"xi", &Card::xi},       {"mxi", &Card::mxi},     {"z", &Card::z},         {"vst", &Card::vst},
        {"mvst", &Card::mvst},   {"lfgam", &Card::lfgam}, {"lfg1", &Card::lfg1},   {"lfg2", &Card::lfg2},
        {"hfg1", &Card::hfg1},   {"hfg2", &Card::hfg2},   {"hfeta", &Card::hfeta}, {"hfe1", &Card::hfe1},
        {"hfe2", &Card::hfe2},   {"taug", &Card::taug},   {"delta", &Card::delta}, {"taud", &Card::taud},
        {"is", &Card::is},       {"n", &Card::n},         {"ibd", &Card::ibd},     {"vbd", &Card::vbd},
        {"cgs", &Card::cgs},     {"cgd", &Card::cgd},     {"cds", &Card::cds},     {"fc", &Card::fc},
        {"xc", &Card::xc},       {"acgam", &Card::acgam}, {"kf", &Card::kf},       {"af", &Card::af}};
    Card card;
    for (const auto& [key, value] : model.params) {
        if (const auto entry = values.find(key); entry != values.end()) card.*entry->second = value;
        else if (key == "hfgam") card.hfgam = value;
        else if (key == "tnom") card.tnom = core::celsius_to_kelvin(value);
        // VER is the version of the card, for its reader
        else if (key != "level" && key != "rd" && key != "rs" && key != "ver") unused.push_back(key);
    }
    return card;
}

// A JFET, J<name> <drain> <gate> <source> <model> [<area>], with the model of an
// NJF or PJF card: ngspice's level 1 (devices::JFET), also for LEVEL=0 as
// there, or level 2 (devices::JfetLevel2). The area multiplies the currents
// and the capacitances, as in SPICE. A card parameter the device does not
// use is named in a warning (warn_unused_card_names), as are the tokens
// after the area (OFF, IC=, TEMP=), which the device does not take either.
void parse_jfet_device(const std::vector<std::string>& tokens, const std::string& dev_name,
                       ParseState& state) {
    if (tokens.size() < 5) {
        throw ParseError("Invalid JFET syntax: J<name> <drain> <gate> <source> <model> [area]",
                         state.line_number);
    }
    const std::string model_name = tokens[4];
    const ModelDefinition* model = state.config->find_model(model_name);
    if (model == nullptr) {
        throw UnresolvedDefinition(fmt::format("Undefined JFET model: {}", model_name), state.line_number);
    }
    if (model->device_type != DeviceType::JFET_N && model->device_type != DeviceType::JFET_P) {
        throw ParseError(fmt::format("Model {} is not a JFET model (NJF or PJF)", model_name),
                         state.line_number);
    }
    const auto card_value = [&](const char* key, Real otherwise) {
        const auto given = model->params.find(key);
        return given == model->params.end() ? otherwise : given->second;
    };
    const Real level = card_value("level", 1.0);
    if (level != 0.0 && level != 1.0 && level != 2.0) {
        throw ParseError(fmt::format("JFET model {}: LEVEL={} is not implemented (levels 1 and 2)", model_name, level),
                         state.line_number);
    }
    std::vector<std::string> unused;
    Real beta = 1e-4, vto = -2.0, lambda = 0.0, is = 1e-14, n = 1.0, cgs = 0.0, cgd = 0.0;
    Real pb = 1.0, fc = 0.5, tnom = 300.15, eg = 1.11;
    // RD and RS, in series with the drain and the source
    const Real rd = card_value("rd", 0.0), rs = card_value("rs", 0.0);
    // VTO moves with the temperature by VTOTC, or by -TCV when the card has no VTOTC; BETA
    // by BETATCE, or by BEX when the card has no BETATCE (a coefficient
    // given as 0 counts as given), as in ngspice-45.2 (run 2026-11-28)
    Real tcv = 0.0, bex = 0.0;
    std::optional<Real> vtotc, betatce;
    Real kf = 0.0, af = 1.0, doping_tail = 1.0;
    std::optional<devices::JfetLevel2Card> level2;
    if (level == 2.0) {
        level2 = read_jfet_level2_card(*model, unused);
    } else {
        for (const auto& [key, value] : model->params) {
            if (key == "beta") beta = value;
            else if (key == "vto") vto = value;
            else if (key == "lambda") lambda = value;
            else if (key == "kf") kf = value;
            else if (key == "af") af = value;
            else if (key == "is") is = value;
            else if (key == "n") n = value;
            else if (key == "cgs") cgs = value;
            else if (key == "cgd") cgd = value;
            else if (key == "pb") pb = value;
            else if (key == "fc") fc = value;
            else if (key == "tnom") tnom = core::celsius_to_kelvin(value);
            else if (key == "eg") eg = value;
            else if (key == "tcv")
                tcv = value;
            else if (key == "vtotc")
                vtotc = value;
            else if (key == "bex")
                bex = value;
            else if (key == "betatce")
                betatce = value;
            else if (key == "level" || key == "rd" || key == "rs") {}
            else if (key == "b") doping_tail = value;
            else unused.push_back(key);
        }
    }
    warn_unused_card_names(state, "JFET model " + model_name, unused);
    if (rd < 0.0 || rs < 0.0) {
        throw ParseError(fmt::format("JFET model {}: RD and RS must not be negative", model_name),
                         state.line_number);
    }
    Real area = 1.0;
    std::vector<std::string> ignored;
    for (std::size_t i = 5; i < tokens.size(); ++i) {
        if (util::starts_with_icase(tokens[i], "AREA=")) {
            area = read_area(tokens[i].substr(5), dev_name, state);
        } else if (i == 5 && is_positional_area(tokens[i])) {
            area = read_area(tokens[i], dev_name, state);
        } else {
            ignored.push_back(tokens[i]);
        }
    }
    const Real size = area * state.copies;
    for (Real* extensive : {&beta, &is, &cgs, &cgd}) *extensive *= size;
    // The flicker noise KF |Id|^AF of M transistors with Id / M each
    kf *= std::pow(state.copies, 1.0 - af);
    warn_unused_card_names(state, "JFET " + dev_name, ignored);
    try {
        // RD and RS, as SPICE has them and as the diode's RS is built: the
        // channel and the gate junctions sit between internal nodes, with a
        // resistor from each terminal to its node; the area and M divide them
        const auto [drain, source] = state.circuit->add_fet_contacts(dev_name, tokens[1], tokens[3],
                                                                   rd / size, rs / size);
        const bool p_channel = model->device_type == DeviceType::JFET_P;
        if (level2) {
            state.circuit->add_jfet_level2(dev_name, drain, tokens[2], source, p_channel, *level2, size);
        } else {
            state.circuit->add_jfet(dev_name, drain, tokens[2], source, p_channel, beta, vto, lambda, is, n,
                                    cgs, cgd, pb, fc, tnom, eg, vtotc ? *vtotc : -tcv, bex, betatce,
                                    kf, af, doping_tail);
        }
        state.circuit->get_device(dev_name)->set_parallel_copies(state.copies);
    } catch (const std::runtime_error& e) {
        throw ParseError(fmt::format("{}: {}", dev_name, e.what()), state.line_number);
    }
}

void parse_mesfet_device(const std::vector<std::string>& tokens, const std::string& dev_name, ParseState& state) {
    // MESFET: Z<name> <drain> <gate> <source> [model_name | NMF|PMF [parameters]]
    // MESFET (Metal-Semiconductor FET) implementation
    if (tokens.size() < 4) {
        throw ParseError("Invalid MESFET syntax: Z<name> <drain> <gate> <source> [model | NMF|PMF [parameters]]", state.line_number);
    }
    std::string drain = tokens[1];
    std::string gate = tokens[2];
    std::string source = tokens[3];

    // Default MESFET parameters
    int model = 1;           // the netlist's LEVEL: 1, Statz's model, as in ngspice
    Real beta = devices::kDefaultMesfetBeta;  // ngspice-45.2's defaults (mesfet_defaults.hpp)
    // Threshold voltage [V]: the device's default for its polarity
    // (MESFET::default_vto, -2 V for n-channel and +2 V for p-channel
    // depletion), n-channel until the polarity is known
    Real vto = devices::MESFET_N::default_vto;
    Real lambda = devices::kDefaultMesfetLambda;
    Real alpha = 2.0;        // Saturation voltage parameter [1/V] (Curtice)
    Real b = 0.3;            // Doping tail parameter (Statz)
    Real vp = 3.0;           // Pinch-off voltage [V] (Statz)
    Real is = devices::kDefaultMesfetIs;
    Real cgs = devices::kDefaultMesfetCgs;
    Real cgd = devices::kDefaultMesfetCgd;
    Real cds = devices::kDefaultMesfetCds;
    Real pb = devices::kDefaultMesfetPb;      // Built-in potential of the gate charge [V]
    Real kf = 0.0;           // Flicker noise coefficient
    Real af = 1.0;           // Flicker noise current exponent
    Real ef = 1.0;           // Flicker noise frequency exponent
    Real tnom = state.default_tnom_kelvin();
    Real area = 1.0, copies = 1.0;
    Real rd = 0.0, rs = 0.0;

    // Determine channel type: NMF (n-channel) or PMF (p-channel)
    std::string mesfet_type;  // Will be set to "NMF" or "PMF"
    bool is_p_channel = false;
    bool p_model_threshold = false;

    // Check if tokens[4] is a model reference or type specifier
    size_t param_start = 4;
    if (tokens.size() > 4) {
        std::string potential_model = tokens[4];
        std::transform(potential_model.begin(), potential_model.end(), potential_model.begin(), util::to_upper);

        // A type specifier (NMF or PMF) that names no card
        if ((potential_model == "NMF" || potential_model == "PMF") &&
            card_named_as_keyword(potential_model, state) == nullptr) {
            mesfet_type = potential_model;
            is_p_channel = (potential_model == "PMF");
            if (is_p_channel) {
                vto = devices::MESFET_P::default_vto;
            }
            param_start = 5;  // Parameters start after type
        }
        // Check if it's a parameter (contains '=')
        else if (potential_model.find('=') == std::string::npos) {
            // It's a model reference
            const ModelDefinition* found_model = state.config->find_model(potential_model);
            if (found_model != nullptr) {
                const ModelDefinition& model_def = *found_model;

                // Verify model type
                if (model_def.device_type != DeviceType::MESFET_N &&
                    model_def.device_type != DeviceType::MESFET_P) {
                    throw ParseError(fmt::format("Model {} is not a MESFET model", potential_model),
                                   state.line_number);
                }

                // Both model cards specify VTO in the N-channel frame.
                is_p_channel = (model_def.device_type == DeviceType::MESFET_P);
                mesfet_type = is_p_channel ? "PMF" : "NMF";
                p_model_threshold = is_p_channel;

                // Apply model parameters
                if (model_def.params.count("level")) model = static_cast<int>(model_def.params.at("level"));
                if (model_def.params.count("beta")) beta = model_def.params.at("beta");
                if (model_def.params.count("vto")) vto = model_def.params.at("vto");
                if (model_def.params.count("lambda")) lambda = model_def.params.at("lambda");
                if (model_def.params.count("alpha")) alpha = model_def.params.at("alpha");
                if (model_def.params.count("b")) b = model_def.params.at("b");
                if (model_def.params.count("is")) is = model_def.params.at("is");
                if (model_def.params.count("cgs")) cgs = model_def.params.at("cgs");
                if (model_def.params.count("cgd")) cgd = model_def.params.at("cgd");
                if (model_def.params.count("cds")) cds = model_def.params.at("cds");
                if (model_def.params.count("pb")) pb = model_def.params.at("pb");
                if (model_def.params.count("rd")) rd = model_def.params.at("rd");
                if (model_def.params.count("rs")) rs = model_def.params.at("rs");
                if (model_def.params.count("kf")) kf = model_def.params.at("kf");
                if (model_def.params.count("af")) af = model_def.params.at("af");
                if (model_def.params.count("ef")) ef = model_def.params.at("ef");
                if (model_def.params.count("tnom")) tnom = core::celsius_to_kelvin(model_def.params.at("tnom"));
                std::vector<std::string> unused;
                for (const auto& [key, value] : model_def.params) {
                    static const std::set<std::string> kMesfet = {
                        "level", "beta", "vto", "lambda", "alpha", "b", "is", "cgs", "cgd",
                        "cds", "pb", "rd", "rs", "kf", "af", "ef", "tnom"};
                    if (!kMesfet.count(key)) unused.push_back(key);
                }
                warn_unused_card_names(state, "MESFET model " + potential_model, unused);

                param_start = 5;  // Skip model name in parameter parsing
            } else {
                throw UnresolvedDefinition(fmt::format("Undefined MESFET model: {}", potential_model),
                                      state.line_number);
            }
        } else {
            // It's a parameter, assume default NMF
            mesfet_type = "NMF";
        }
    } else {
        // No model/type specified, assume default NMF
        mesfet_type = "NMF";
    }

    // Parse optional parameters (can override model parameters)
    for (size_t i = param_start; i < tokens.size(); ++i) {
        std::string param = tokens[i];
        std::transform(param.begin(), param.end(), param.begin(), util::to_lower);

        size_t eq_pos = param.find('=');
        if (eq_pos != std::string::npos) {
            std::string key = param.substr(0, eq_pos);
            std::string value_str = param.substr(eq_pos + 1);

            const Real value = read_element_value(value_str, state);

            if (key == "level" || key == "model") {
                model = static_cast<int>(value);
            } else if (key == "area") {
                area = value;
            } else if (key == "m") {
                copies = value;
            } else if (key == "beta") {
                beta = value;
            } else if (key == "vto") {
                vto = value;
                p_model_threshold = false;  // The instance override uses the signed device voltage.
            } else if (key == "lambda") {
                lambda = value;
            } else if (key == "alpha") {
                alpha = value;
            } else if (key == "b") {
                b = value;
            } else if (key == "cgs") {
                cgs = value;
            } else if (key == "cgd") {
                cgd = value;
            } else if (key == "cds") {
                cds = value;
            } else if (key == "pb") {
                pb = value;
            } else if (key == "kf") {
                kf = value;
            } else if (key == "af") {
                af = value;
            } else if (key == "ef") {
                ef = value;
            } else if (key == "tnom") {
                tnom = core::celsius_to_kelvin(value);
            } else {
                warn_unused_token(state, dev_name, tokens[i]);
            }
        } else if (i == 5 && param_start == 5 && is_positional_area(tokens[i])) {
            area = read_area(tokens[i], dev_name, state);
        } else {
            warn_unused_token(state, dev_name, tokens[i]);
        }
    }
    copies *= state.instance_copies;

    // LEVEL 1, the default, is Statz's model, as ngspice-47's MESFET is (its
    // LEVEL 1); ngspice's other levels are other models, not modelled here.
    // Curtice's model is the library's (CircuitGraph::add_mesfet_n with 1),
    // not a netlist's level.
    if (model != 1) {
        throw ParseError(fmt::format("MESFET LEVEL {} is not modelled: LEVEL 1, the default, is "
                                     "Statz's model, as in ngspice",
                                     model),
                         state.line_number);
    }
    if (rd < 0.0 || rs < 0.0) {
        throw ParseError(fmt::format("{}: MESFET RD and RS must not be negative", dev_name), state.line_number);
    }
    // Parallel copies and channel area both scale the contact conductances.
    // At zero scale the channel is open and needs no internal contact nodes.
    const Real scale = area * copies;
    const auto [channel_drain, channel_source] = state.circuit->add_fet_contacts(
        dev_name, drain, source, scale > 0.0 ? rd / scale : 0.0, scale > 0.0 ? rs / scale : 0.0);
    constexpr int kStatz = 2;  // CircuitGraph::add_mesfet_n's Statz
    model = kStatz;
    const std::string model_str = "Statz";
    if (is_p_channel) {
        state.circuit->add_mesfet_p(dev_name, channel_drain, gate, channel_source, model, beta, vto, lambda, alpha, b, vp,
                                    cgs, cgd, cds, kf, af, ef, tnom);
        auto fet = std::static_pointer_cast<devices::MESFET_P>(state.circuit->get_device(dev_name));
        if (p_model_threshold) fet->set_model_threshold(vto);
        fet->set_instance_scale(area, copies);
        fet->set_gate_saturation_current(is);
        fet->set_gate_potential(pb);
        spdlog::debug("Added MESFET_P: {} D={} G={} S={} model={} BETA={:.3e}A/V² VTO={:.3f}V LAMBDA={:.3f}/V",
                     dev_name, drain, gate, source, model_str, beta, vto, lambda);
    } else {
        state.circuit->add_mesfet_n(dev_name, channel_drain, gate, channel_source, model, beta, vto, lambda, alpha, b, vp,
                                    cgs, cgd, cds, kf, af, ef, tnom);
        auto fet = std::static_pointer_cast<devices::MESFET_N>(state.circuit->get_device(dev_name));
        fet->set_instance_scale(area, copies);
        fet->set_gate_saturation_current(is);
        fet->set_gate_potential(pb);
        spdlog::debug("Added MESFET_N: {} D={} G={} S={} model={} BETA={:.3e}A/V² VTO={:.3f}V LAMBDA={:.3f}/V",
                     dev_name, drain, gate, source, model_str, beta, vto, lambda);
    }
}

// The word after an element's three nodes, or after a fourth one, that names
// its model: 4 or 5. The mapping of a subcircuit's pins and the construction of
// the device take the same decision. Where neither word names a model
// (names_model), the sixth is taken for one unless it is a parameter, a number
// or OFF, so that the message for a missing card gives the card's name.
template<class NamesModel>
static std::size_t model_index(const std::vector<std::string>& tokens, const NamesModel& names_model) {
    if (tokens.size() < 6) return 4;
    const std::string word = util::to_upper_copy(tokens[5]);
    if (names_model(word)) return 5;
    const bool parameter = word.find('=') != std::string::npos || (tokens.size() > 6 && tokens[6].starts_with('='));
    const bool number = !word.empty() && std::string_view("+-.0123456789").find(word[0]) != std::string_view::npos &&
                        word.find_first_not_of("+-.0123456789E") > word.find_last_of("+-.0123456789");
    return parameter || number || word == "OFF" || names_model(util::to_upper_copy(tokens[4])) ? 4 : 5;
}

std::size_t bjt_model_index(const std::vector<std::string>& tokens, const SimulationConfig& config) {
    return model_index(tokens, [&](const std::string& word) {
        return word == "NPN" || word == "PNP" || config.find_model(word) != nullptr;
    });
}

void parse_bjt_device(const std::vector<std::string>& tokens, const std::string& dev_name, ParseState& state) {
    // BJT: Q<name> <collector> <base> <emitter> [substrate] <type_or_model> [is=<value>] [bf=<value>] [n=<value>]
    // type: NPN or PNP, or model_name (e.g., 2N3904)
    if (tokens.size() < 5) {
        throw ParseError("Invalid BJT syntax: Q<name> <collector> <base> <emitter> [substrate] <NPN|PNP|model> [parameters]", state.line_number);
    }
    std::string collector = tokens[1];
    std::string base = tokens[2];
    std::string emitter = tokens[3];
    const auto model_index = bjt_model_index(tokens, *state.config);
    const auto substrate = model_index == 5 ? std::optional(tokens[4]) : std::nullopt;
    const std::string type_or_model = util::to_upper_copy(tokens[model_index]);

    // Check if it's a model reference
    // The card's parameters, then the element line's (set_bjt_parameter)
    bool pnp = false;
    devices::BJTParams params;
    const bool keyword = type_or_model == "NPN" || type_or_model == "PNP";
    const ModelDefinition* found_model = keyword ? card_named_as_keyword(type_or_model, state)
                                                 : state.config->find_model(type_or_model);
    if (keyword && found_model == nullptr) {
        params.tnom = state.default_tnom_kelvin();
        pnp = type_or_model == "PNP";
    } else {
        if (found_model == nullptr) {
            throw UnresolvedDefinition(fmt::format("Undefined BJT model: {}", type_or_model), state.line_number);
        }
        const ModelDefinition& model = *found_model;
        if (model.device_type == DeviceType::BJT_NPN) {
            pnp = false;
        } else if (model.device_type == DeviceType::BJT_PNP) {
            pnp = true;
        } else {
            throw ParseError(fmt::format("Model {} is not a BJT model", type_or_model), state.line_number);
        }
        // As for a MOSFET, a LEVEL that no device has is an error. ngspice-47 takes 2 for 1 too
        if (const auto level = model.params.find("level");
            level != model.params.end() && level->second != 1.0 && level->second != 2.0) {
            throw ParseError(fmt::format("BJT model {}: LEVEL={} is not implemented (1 and 2, the Gummel-Poon model)",
                                         type_or_model, level->second),
                             state.line_number);
        }
        std::vector<std::string> unused;
        params = devices::bjt_params_from_model(model.params, &unused);
        std::erase(unused, "level");
        warn_unused_card_names(state, "BJT model " + type_or_model, unused);
    }

    for (size_t i = model_index + 1; i < tokens.size(); ++i) {
        std::string param = tokens[i];
        std::transform(param.begin(), param.end(), param.begin(), util::to_lower);
        const size_t eq_pos = param.find('=');
        if (param.starts_with("area=")) {
            params.area = read_area(param.substr(5), dev_name, state);
        } else if (param.starts_with("areab=")) {
            params.areab = read_area(param.substr(6), dev_name, state);
        } else if (param.starts_with("areac=")) {
            params.areac = read_area(param.substr(6), dev_name, state);
        } else if (i == model_index + 1 && is_positional_area(param)) {
            params.area = read_area(param, dev_name, state);
        } else if (eq_pos == std::string::npos ||
            !devices::set_bjt_parameter(params, param.substr(0, eq_pos),
                                        read_element_value(param.substr(eq_pos + 1), state))) {
            warn_unused_token(state, dev_name, tokens[i]);
        }
    }

    // An FC above 0.9999 is taken as 0.9999 (the device limits it), named
    // once per card, as ngspice-45.2 does
    if (params.fc > devices::kBjtMaxFc &&
        state.warned_card_names.insert("BJT " + type_or_model + ": fc limited").second) {
        spdlog::warn("BJT model {}: FC limited to {}", type_or_model, devices::kBjtMaxFc);
    }
    warn_negative_values(state, "BJT model " + type_or_model,
                                     {{"RB", params.rb}, {"RBM", params.rbm}, {"RE", params.re}, {"RC", params.rc}, {"RCO", params.rco}});
    if (found_model && !(params.rco > 0.0)) {
        std::vector<std::string> unused;
        for (const auto& [key, value] : found_model->params) {
            const auto parameter = devices::bjt_parameter(key);
            if (parameter != &devices::BJTParams::rco &&
                std::ranges::find(devices::kQuasiSaturation, parameter) != devices::kQuasiSaturation.end()) {
                unused.push_back(key + " without rco");
            }
        }
        warn_unused_card_names(state, "BJT model " + type_or_model, unused);
    }
    // The two junctions have currents of their own only together, as in ngspice-47
    if (std::isnan(params.ibe) != std::isnan(params.ibc)) {
        warn_unused_card_names(state, "BJT model " + type_or_model, {std::isnan(params.ibe) ? "ibc without ibe" : "ibe without ibc"});
        params.ibe = params.ibc = devices::BJTParams::kFromOthers;
    }
    params.copies = state.copies;
    state.circuit->add_bjt(dev_name, collector, base, emitter, pnp, params, substrate);
    spdlog::debug("Added BJT_{}: {} C={} B={} E={} Is={:.3e}A BF={:.1f} VAF={:.3g} IKF={:.3g}",
                  pnp ? "PNP" : "NPN", dev_name, collector, base, emitter, params.is,
                  params.beta_f, params.vaf, params.ikf);
}

// Gives a device the parameters of its card or element line by name
// (Device::set_parameter), so that what they do not give keeps the device's
// own default. TNOM is in degrees Celsius in the netlist and in kelvin in the
// device. A parameter the device does not have, or a value it rejects, gets a
// warning.
static void set_parameters_by_name(ParseState& state, devices::Device& device, const std::map<std::string, Real>& params,
                                   const std::string& what) {
    for (const auto& [key, written] : params) {
        if (key == "level") {
            continue;
        }
        const Real value = (key == "tnom") ? core::celsius_to_kelvin(written) : written;
        if (!device.set_parameter(key, value) && state.warned_card_names.insert(what + ": " + key).second) {
            spdlog::warn("{}: {}={} is not a parameter of this device or is out of range; ignored",
                         what, key, written);
        }
    }
}

// The index of the model token of an M line (model_index): 5 when the line has
// four terminals, M<name> <d> <g> <s> <b> <model>; 4 otherwise, the bulk then
// tied to the source. A word that starts with NMOS or PMOS stands for a model.
std::size_t mosfet_model_index(const std::vector<std::string>& tokens,
                               const SimulationConfig& config) {
    const auto names_model = [&](const std::string& word) {
        return word.starts_with("NMOS") || word.starts_with("PMOS") || !find_mosfet_cards(config, word).empty();
    };
    // M<name> <d> <g> <s> <tj> <tc> <model> THERMAL, or the same without the
    // nodes of the temperatures. A model that is not known yet stands before
    // THERMAL or the first parameter
    if (heats_itself(tokens, 4)) {
        for (const std::size_t i : {6, 5, 4}) {
            if (i < tokens.size() && names_model(util::to_upper_copy(tokens[i]))) return i;
        }
        std::size_t i = 4;
        while (!util::equals_icase(tokens[i + 1], "THERMAL") && tokens[i + 1].find('=') == std::string::npos) ++i;
        return i;
    }
    return model_index(tokens, names_model);
}

static bool is_power_mosfet(const ModelDefinition* card) {
    return card && (card->device_type == DeviceType::POWER_MOSFET_N || card->device_type == DeviceType::POWER_MOSFET_P);
}

bool is_power_mosfet_line(const std::vector<std::string>& tokens, const SimulationConfig& config) {
    if (tokens.size() < 5 || util::to_upper(tokens[0][0]) != 'M') return false;
    const std::size_t index = mosfet_model_index(tokens, config);
    return index < tokens.size() && is_power_mosfet(find_mosfet_cards(config, util::to_upper_copy(tokens[index])).named);
}

static Real mos_parameter(const std::map<std::string, Real>& params, const char* key, Real fallback) {
    const auto found = params.find(key);
    return found == params.end() ? fallback : found->second;
}

// The bulk junctions of a level-1 or level-3 MOSFET, from its card (none
// without a .MODEL card) and its element line. mjsw: the level's default.
static devices::MosBulkCard mos_bulk_card(const ModelDefinition* model, const std::map<std::string, Real>& instance,
                                          Real mjsw) {
    devices::MosBulkCard bulk;
    bulk.mjsw = mjsw;
    if (!model) return bulk;
    const auto& card = model->params;
    bulk.is = mos_parameter(card, "is", bulk.is);
    bulk.js = mos_parameter(card, "js", bulk.js);
    bulk.cbd = mos_parameter(card, "cbd", bulk.cbd);
    bulk.cbs = mos_parameter(card, "cbs", bulk.cbs);
    bulk.cbd_given = card.count("cbd") > 0;
    bulk.cbs_given = card.count("cbs") > 0;
    bulk.cj = mos_parameter(card, "cj", bulk.cj);
    bulk.cjsw = mos_parameter(card, "cjsw", bulk.cjsw);
    bulk.pb = mos_parameter(card, "pb", bulk.pb);
    bulk.mj = mos_parameter(card, "mj", bulk.mj);
    bulk.mjsw = mos_parameter(card, "mjsw", bulk.mjsw);
    bulk.fc = mos_parameter(card, "fc", bulk.fc);
    bulk.ad = mos_parameter(instance, "ad", bulk.ad);
    bulk.as = mos_parameter(instance, "as", bulk.as);
    bulk.pd = mos_parameter(instance, "pd", bulk.pd);
    bulk.ps = mos_parameter(instance, "ps", bulk.ps);
    return bulk;
}

// The explicit resistance takes precedence on each terminal separately.
static std::pair<Real, Real> level1_contact_resistances(ParseState& state, const ModelDefinition* model,
        const std::map<std::string, Real>& instance, const std::string& device, Real copies) {
    if (!model) return {0.0, 0.0};
    const auto& card = model->params;
    const Real sheet = mos_parameter(card, "rsh", 0.0);
    const Real nrd = mos_parameter(instance, "nrd", 1.0), nrs = mos_parameter(instance, "nrs", 1.0);
    const Real rd = mos_parameter(card, "rd", std::max(sheet, 0.0) * std::max(nrd, 0.0));
    const Real rs = mos_parameter(card, "rs", std::max(sheet, 0.0) * std::max(nrs, 0.0));
    warn_negative_values(state, "MOSFET model " + model->name + " (level 1)",
                                     {{"RSH", sheet}, {"RD", rd}, {"RS", rs}});
    warn_negative_values(state, device, {{"NRD", nrd}, {"NRS", nrs}});
    // set_parallel_multiplier retains the device default of one for invalid M.
    const Real scale = copies > 0.0 && std::isfinite(copies) ? copies : 1.0;
    return {rd / scale, rs / scale};
}

// M<name> <drain> <gate> <source> [<source>] <model> [M=<v>] of a card of type
// VDMOS. LTspice writes the source a second time, as the bulk. With THERMAL
// behind the model the nodes <tj> <tc> may stand before it.
static void parse_power_mosfet(const std::vector<std::string>& tokens, std::size_t model_index,
                               const std::string& dev_name, const ModelDefinition& model, ParseState& state) {
    using P = devices::PowerMosfetParams;
    P card;
    card.p_channel = model.device_type == DeviceType::POWER_MOSFET_P;
    card.tnom = state.default_tnom_kelvin();
    const std::string what = "VDMOS model " + util::to_upper_copy(model.name);
    std::vector<std::string> unused;
    for (const auto& [key, value] : model.params) {
        if (const auto parameter = P::named(key)) {
            card.*parameter = parameter == &P::tnom ? core::celsius_to_kelvin(value) : value;
        } else if (key != "rthjc" && key != "rthca" && key != "cthj") {  // of THERMAL (below)
            unused.push_back(key);
        }
    }
    // The two of the quasi-saturation act only together, and with RD, as in ngspice-47
    if (std::isnan(card.rq) != std::isnan(card.vq)) {
        unused.push_back(std::isnan(card.vq) ? "rq without vq" : "vq without rq");
        card.rq = card.vq = P::kNotGiven;
    } else if (!std::isnan(card.rq) && !(card.rd > 0.0)) {
        unused.push_back("rq without rd");
    }
    warn_unused_card_names(state, what, unused);
    const std::pair<const char*, Real P::*> not_negative[] = {
        {"RD", &P::rd}, {"RS", &P::rs}, {"RG", &P::rg}, {"RB", &P::rb}, {"RDS", &P::rds}, {"RQ", &P::rq}};
    for (const auto& [name, parameter] : not_negative) {
        warn_negative_values(state, what, {{name, card.*parameter}});
        if (card.*parameter < 0.0) card.*parameter = P{}.*parameter;
    }
    if (const char* error = card.error()) throw ParseError(fmt::format("{}: {}", what, error), state.line_number);

    if (model_index == 5 && !util::equals_icase(tokens[4], tokens[3])) {
        throw ParseError(fmt::format("{}: a VDMOS has its bulk at its source; the fourth node must be the source",
                                     dev_name), state.line_number);
    }
    const bool heated = heats_itself(tokens, model_index);
    for (std::size_t i = model_index + 1; i < tokens.size(); ++i) {
        if (util::starts_with_icase(tokens[i], "M=")) {
            card.copies = require_positive_copies(read_element_value(tokens[i].substr(2), state), dev_name, state);
        } else if (!util::equals_icase(tokens[i], "THERMAL")) {
            warn_unused_token(state, dev_name, tokens[i]);
        }
    }
    devices::HeatPathCard heat_path;
    if (heated) {
        // The RTHCA that ngspice-47 takes without one, that of a TO-220 case;
        // its manual says 1000
        const auto rthca = model.params.find("rthca");
        heat_path = read_heat_path(model, dev_name, "rthjc", "cthj", rthca == model.params.end() ? 23.0 : rthca->second,
                                   state);
        if (!(heat_path.case_resistance > 0.0)) {
            throw ParseError(fmt::format("{}: card {}: RTHCA must be positive", dev_name, model.name), state.line_number);
        }
    }
    const std::size_t first = state.circuit->get_devices().size();
    state.circuit->add_power_mosfet(dev_name, tokens[1], tokens[2], tokens[3], card);
    if (heated) {
        const bool named = model_index == 6;
        state.circuit->add_self_heating(dev_name, first, named ? tokens[4] : dev_name + "#tj",
                                        named ? tokens[5] : dev_name + "#tc", heat_path, card.copies);
    }
}

void parse_mosfet_device(const std::vector<std::string>& tokens, const std::string& dev_name, const std::string& line, ParseState& state) {
    // MOSFET: M<name> <drain> <gate> <source> [<bulk>] <type_or_model> [parameters]
    // 3-terminal: M<name> <drain> <gate> <source> <NMOS|PMOS|model> [params]
    // 4-terminal: M<name> <drain> <gate> <source> <bulk> <model> [params]

    spdlog::trace("Parsing MOSFET line: {}", line);

    if (tokens.size() < 5) {
        throw ParseError("Invalid MOSFET syntax: M<name> <drain> <gate> <source> [<bulk>] <NMOS|PMOS|model> [parameters]", state.line_number);
    }

    std::string drain = tokens[1];
    std::string gate = tokens[2];
    std::string source = tokens[3];
    std::string bulk;  // Optional (for 4-terminal devices)
    std::string type_or_model;
    size_t param_start_idx;  // Index where optional parameters start

    // The bulk is the source where the line gives none (mosfet_model_index)
    const std::size_t model_index = mosfet_model_index(tokens, *state.config);
    bulk = model_index == 5 ? tokens[4] : source;
    type_or_model = util::to_upper_copy(tokens[model_index]);
    param_start_idx = model_index + 1;

    // Check if it's a model reference
    std::string mosfet_type;
    Real kp = 2e-5;      // Default
    Real w = 10e-6;      // Default
    Real l = 1e-6;       // Default
    Real vth = 0.7;      // Will be set based on type
    Real kf = 0.0;       // Flicker noise coefficient
    Real af = 1.0;       // Flicker noise exponent (level 1: of the frequency)
    Real gamma = 2.0 / 3.0;  // Channel thermal noise coefficient (SPICE's level 1)
    Real gamma_body = 0.0;   // Level 1: GAMMA of the card, the body effect
    Real phi = 0.6;          // Level 1: PHI
    Real lambda = 0.0;       // Level 1: LAMBDA
    Real cgso = 0.0, cgdo = 0.0, cgbo = 0.0;  // Level-1 overlap capacitances per metre
    Real level1_tnom = state.default_tnom_kelvin();
    std::optional<Real> level1_tox;  // Level 1: TOX of the card
    Real mult_i = 1.0;   // BSIM4 variability multiplier for current
    Real mult_q = 1.0;   // BSIM4 variability multiplier for charge
    Real mult_fn = 1.0;  // BSIM4 variability multiplier for flicker noise

    // The SiC MOSFET, GaN HEMT, FinFET, VDMOS and IGBT take their parameters
    // by name with their own defaults (set_parameters_by_name)

    // Check if it's a model reference first (higher priority); NMOS or PMOS
    // may name a card further down the netlist (card_named_as_keyword)
    const bool keyword = type_or_model == "NMOS" || type_or_model == "PMOS";
    if (keyword) card_named_as_keyword(type_or_model, state);
    const auto cards = find_mosfet_cards(*state.config, type_or_model);
    if (cards.empty() && !keyword) {
        throw UnresolvedDefinition(fmt::format("Undefined MOSFET model: {}", type_or_model), state.line_number);
    }
    if (!cards.named && !state.resolving_deferred) {
        if (const auto all = state.cards_by_size.find(type_or_model); all != state.cards_by_size.end()) {
            for (const auto& name : all->second) {
                if (!state.config->find_model(name)) {
                    throw UnresolvedDefinition(fmt::format("The model {} is defined further down", name),
                                               state.line_number);
                }
            }
        }
    }

    if (is_power_mosfet(cards.named)) {
        parse_power_mosfet(tokens, model_index, dev_name, *cards.named, state);
        return;
    }
    if (heats_itself(tokens, model_index)) {
        throw ParseError(fmt::format("{}: THERMAL is for a card of type VDMOS; {} is of another type", dev_name,
                                     type_or_model), state.line_number);
    }

    // The parameters of the element line; they override the card's
    std::map<std::string, Real> instance_params;  // as written, for devices set by name
    for (size_t i = param_start_idx; i < tokens.size(); ++i) {
        const auto param = util::to_lower_copy(tokens[i]);
        if (const size_t eq_pos = param.find('='); eq_pos != std::string::npos) {
            instance_params[param.substr(0, eq_pos)] = read_element_value(param.substr(eq_pos + 1), state);
        }
    }
    // .OPTIONS SCALE: lengths, and areas by its square. The defaults of what
    // the line omits are in metres.
    const Real scale = state.config->size_scale;
    for (const auto& [name, factor] : {std::pair{"w", scale}, {"l", scale}, {"pd", scale}, {"ps", scale},
                                       {"ad", scale * scale}, {"as", scale * scale}}) {
        if (const auto it = instance_params.find(name); it != instance_params.end()) it->second *= factor;
    }

    const ModelDefinition* found_model = cards.named;
    if (!found_model && !cards.sizes.empty()) {
        try {
            found_model = &choose_card_of_size(cards.sizes, type_or_model, instance_params,
                                               state.config->bins_by_finger_width);
        } catch (const std::invalid_argument& e) {
            throw ParseError(fmt::format("{}: {}", dev_name, e.what()), state.line_number);
        }
        // The card is found by its own name below, and named so in warnings
        type_or_model = util::to_upper_copy(found_model->name);
    }

    if (found_model != nullptr) {
        // Model reference found
        spdlog::debug("[Parser] Found model definition for '{}'", type_or_model);

        const ModelDefinition& model = *found_model;

        // Verify model type
        if (model.device_type == DeviceType::MOSFET_N) {
            // A level-1 card takes the defaults of ngspice-47: VTO 0, KP
            // 2e-5, GAMMA 0, PHI 0.6, LAMBDA 0, W = L = 100 um
            mosfet_type = "NMOS";
            vth = 0.0;
            w = 100e-6;
            l = 100e-6;
        } else if (model.device_type == DeviceType::MOSFET_P) {
            mosfet_type = "PMOS";
            vth = 0.0;
            w = 100e-6;
            l = 100e-6;
        } else if (model.device_type == DeviceType::MOSFET_LEVEL3_N ||
                   model.device_type == DeviceType::MOSFET_LEVEL3_P) {
            // Level 3 takes SPICE's DEFW and DEFL, 100 um, as ngspice-47
            mosfet_type = (model.device_type == DeviceType::MOSFET_LEVEL3_N) ? "LEVEL3_N" : "LEVEL3_P";
            w = 100e-6;
            l = 100e-6;
        } else if (model.device_type == DeviceType::MOSFET_BSIM3_N ||
                   model.device_type == DeviceType::MOSFET_BSIM3_P ||
                   model.device_type == DeviceType::MOSFET_BSIM4_N ||
                   model.device_type == DeviceType::MOSFET_BSIM4_P) {
            // BSIM3 and BSIM4 take their instance defaults W = L = 5 um, as
            // ngspice-47
            static const std::map<DeviceType, std::string> kNames = {
                {DeviceType::MOSFET_BSIM3_N, "BSIM3_N"}, {DeviceType::MOSFET_BSIM3_P, "BSIM3_P"},
                {DeviceType::MOSFET_BSIM4_N, "BSIM4_N"}, {DeviceType::MOSFET_BSIM4_P, "BSIM4_P"}};
            mosfet_type = kNames.at(model.device_type);
            w = 5e-6;
            l = 5e-6;
        } else if (model.device_type == DeviceType::MOSFET_SIC_N) {
            mosfet_type = "SIC_N";
        } else if (model.device_type == DeviceType::MOSFET_SIC_P) {
            mosfet_type = "SIC_P";
        } else if (model.device_type == DeviceType::GAN_HEMT_N) {
            mosfet_type = "GAN_HEMT_N";
        } else if (model.device_type == DeviceType::GAN_HEMT_P) {
            mosfet_type = "GAN_HEMT_P";
        } else if (model.device_type == DeviceType::FINFET_N) {
            mosfet_type = "FINFET_N";
        } else if (model.device_type == DeviceType::FINFET_P) {
            mosfet_type = "FINFET_P";
        } else if (model.device_type == DeviceType::VDMOS_N) {
            mosfet_type = "VDMOS_N";
        } else if (model.device_type == DeviceType::VDMOS_P) {
            mosfet_type = "VDMOS_P";
        } else if (model.device_type == DeviceType::IGBT_N) {
            mosfet_type = "IGBT_N";
        } else if (model.device_type == DeviceType::IGBT_P) {
            mosfet_type = "IGBT_P";
        } else {
            throw ParseError(fmt::format("Model {} is not a MOSFET model", type_or_model), state.line_number);
        }

        // Apply model parameters
        spdlog::debug("[Parser] Applying model '{}' parameters (device_type={})", type_or_model, static_cast<int>(model.device_type));
        spdlog::debug("[Parser] Model has {} parameters", model.params.size());

        if (model.params.count("kp")) {
            kp = model.params.at("kp");
            spdlog::debug("[Parser] Found KP in model: {:.3e}", kp);
        } else {
            spdlog::debug("[Parser] KP not found in model, using default: {:.3e}", kp);
        }

        if (model.params.count("w")) w = model.params.at("w");
        if (model.params.count("l")) l = model.params.at("l");
        if (model.params.count("vth")) vth = model.params.at("vth");
        if (model.params.count("vto")) {
            vth = model.params.at("vto");
            spdlog::debug("[Parser] Found VTO in model: {:.3f}", vth);
        }
        if (model.params.count("kf")) kf = model.params.at("kf");
        if (model.params.count("af")) af = model.params.at("af");
        if (mosfet_type == "NMOS" || mosfet_type == "PMOS") {
            // SPICE's level 1: GAMMA is the body effect; the names it does
            // not use are named. TOX gives Cox = 3.9 eps0 / TOX, and a card
            // without KP takes KP = U0 Cox, U0 (or UO) 600 cm^2/Vs, as in
            // ngspice-45.2 (run 2026-11-29); Cox is also that of the flicker
            // noise and of the gate capacitances (MOSFET_Level1::set_oxide_thickness)
            static const std::set<std::string> kLevel1 = {"level", "kp", "w", "l", "vth", "vto",
                                                          "kf", "af", "gamma", "phi", "lambda", "tnom",
                                                          "tox", "u0", "uo", "cgso", "cgdo", "cgbo",
                                                          "cbd", "cbs", "cj", "cjsw", "mj", "mjsw", "pb", "fc",
                                                          "rd", "rs", "rsh", "is", "js"};
            if (model.params.count("cgso")) cgso = model.params.at("cgso");
            if (model.params.count("cgdo")) cgdo = model.params.at("cgdo");
            if (model.params.count("cgbo")) cgbo = model.params.at("cgbo");
            if (const auto it = model.params.find("tnom"); it != model.params.end()) {
                level1_tnom = core::celsius_to_kelvin(it->second);
            }
            if (model.params.count("gamma")) gamma_body = model.params.at("gamma");
            if (model.params.count("phi")) phi = model.params.at("phi");
            if (model.params.count("lambda")) lambda = model.params.at("lambda");
            if (model.params.count("tox")) {
                level1_tox = model.params.at("tox");
                if (!(*level1_tox > 0.0)) {
                    throw ParseError(fmt::format("MOSFET model {} (level 1): TOX must be above 0",
                                                 type_or_model),
                                     state.line_number);
                }
                if (!model.params.count("kp")) {
                    const Real u0 = model.params.count("u0")   ? model.params.at("u0")
                                    : model.params.count("uo") ? model.params.at("uo")
                                                               : 600.0;
                    kp = u0 * 1e-4 * core::OXIDE_PERMITTIVITY / *level1_tox;
                }
            }
            std::vector<std::string> unused;
            for (const auto& [key, value] : model.params) {
                if (!kLevel1.count(key)) {
                    unused.push_back(key);
                }
            }
            warn_unused_card_names(state, "MOSFET model " + type_or_model + " (level 1)", unused);
        }
    } else {
        // Direct type specification (no model defined): NMOS or PMOS
        spdlog::info("[Parser] Using direct type specification for '{}'", type_or_model);
        mosfet_type = type_or_model;
        vth = (mosfet_type == "NMOS") ? 0.7 : -0.7;
    }

    for (const auto& [name, target] : {std::pair{"kp", &kp}, {"w", &w}, {"l", &l}, {"vth", &vth}, {"kf", &kf},
                                       {"af", &af}, {"mult_i", &mult_i}, {"mult_q", &mult_q}, {"mult_fn", &mult_fn}}) {
        if (const auto it = instance_params.find(name); it != instance_params.end()) *target = it->second;
    }

    // The levels below that have no M: one device, not M of them, would be
    // another circuit
    auto require_one_copy = [&](const char* model) {
        if (mos_parameter(instance_params, "m", 1.0) != 1.0) {
            throw ParseError(fmt::format("{}: the {} has no parallel multiplier; write M transistors", dev_name, model),
                             state.line_number);
        }
    };

    // The tokens of the element line that a level does not take are not used,
    // and each is named in a warning (as for the diode and the BJT)
    auto warn_unread_tokens = [&](const std::set<std::string>& taken) {
        for (size_t i = param_start_idx; i < tokens.size(); ++i) {
            std::string key = tokens[i].substr(0, tokens[i].find('='));
            std::transform(key.begin(), key.end(), key.begin(), util::to_lower);
            if (tokens[i].find('=') == std::string::npos || !taken.count(key)) {
                warn_unused_token(state, dev_name, tokens[i]);
            }
        }
    };

    // Set the parameters of the element line through set(name, value), which
    // says whether the model has the name; any other token is not used, and is
    // named in a warning, as on a level-1 line
    auto set_instance_parameters = [&](const auto& set) {
        for (size_t i = param_start_idx; i < tokens.size(); ++i) {
            const size_t eq_pos = tokens[i].find('=');
            std::string key = tokens[i].substr(0, eq_pos);
            std::transform(key.begin(), key.end(), key.begin(), util::to_lower);
            if (eq_pos == std::string::npos || !set(key, instance_params.at(key))) {
                warn_unused_token(state, dev_name, tokens[i]);
            }
        }
    };

    if (mosfet_type == "LEVEL3_N" || mosfet_type == "LEVEL3_P") {
        warn_unread_tokens({"w", "l", "m", "nrd", "nrs", "ad", "as", "pd", "ps"});
        // MOSFET Level 3 model: create MOSFETLevel3Params from model parameters
        const ModelDefinition* found_model = state.config->find_model(type_or_model);
        const ModelDefinition& model = *found_model;

        devices::MOSFETLevel3Params level3_params;
        static_cast<devices::MosBulkCard&>(level3_params) =
            mos_bulk_card(&model, instance_params, level3_params.mjsw);
        // VTO, PHI and GAMMA that the card does not give follow from NSUB
        level3_params.vto_given = model.params.count("vto") > 0 || model.params.count("vth0") > 0;
        level3_params.phi_given = model.params.count("phi") > 0;
        level3_params.gamma_given = model.params.count("gamma") > 0;

        level3_params.rd_given = model.params.count("rd") > 0;
        level3_params.rs_given = model.params.count("rs") > 0;

        // Copy all model parameters to MOSFETLevel3Params
        std::vector<std::string> unused;
        for (const auto& [key, value] : model.params) {
            // Process parameters
            if (key == "tox") level3_params.tox = value;
            else if (key == "nsub") level3_params.nsub = value;
            else if (key == "nss") level3_params.nss = value;
            else if (key == "tpg") level3_params.tpg = static_cast<int>(value);
            else if (key == "xj") level3_params.xj = value;
            else if (key == "nfs") level3_params.nfs = value;
            // Threshold voltage
            else if (key == "vto" || key == "vth0") level3_params.vto = value;
            else if (key == "phi") level3_params.phi = value;
            else if (key == "gamma") level3_params.gamma = value;
            // Mobility
            else if (key == "uo" || key == "u0") level3_params.uo = value;
            else if (key == "kp") level3_params.kp = value;
            else if (key == "theta") level3_params.theta = value;
            else if (key == "vmax") level3_params.vmax = value;
            // Short-channel effects
            else if (key == "eta") level3_params.eta = value;
            else if (key == "kappa") level3_params.kappa = value;
            else if (key == "delta") level3_params.delta = value;
            // Channel length modulation
            else if (key == "lambda") level3_params.lambda = value;
            // Geometry
            else if (key == "w") level3_params.w = value;
            else if (key == "l") level3_params.l = value;
            else if (key == "ld") level3_params.ld = value;
            else if (key == "wd") level3_params.wd = value;
            // Capacitances
            else if (key == "cgso") level3_params.cgso = value;
            else if (key == "cgdo") level3_params.cgdo = value;
            else if (key == "cgbo") level3_params.cgbo = value;
            // Temperature
            else if (key == "tnom") level3_params.tnom = core::celsius_to_kelvin(value);
            // Series resistance
            else if (key == "rsh") level3_params.rsh = value;
            else if (key == "rs") level3_params.rs = value;
            else if (key == "rd") level3_params.rd = value;
            // Noise
            else if (key == "kf") level3_params.kf = value;
            else if (key == "af") level3_params.af = value;
            // LEVEL, and the bulk junctions that mos_bulk_card has read
            else if (key == "level" || key == "is" || key == "js" || key == "cbd" || key == "cbs" ||
                     key == "cj" || key == "cjsw" || key == "pb" || key == "mj" || key == "mjsw" ||
                     key == "fc") {
            }
            else unused.push_back(key);
        }

        // Dimensions, contact square counts and M are instance parameters.
        level3_params.w = w;
        level3_params.l = l;
        level3_params.nrd = mos_parameter(instance_params, "nrd", level3_params.nrd);
        level3_params.nrs = mos_parameter(instance_params, "nrs", level3_params.nrs);
        if (const Real copies = mos_parameter(instance_params, "m", 1.0); copies > 0.0 && std::isfinite(copies)) {
            level3_params.copies = copies;
        } else {
            spdlog::warn("{}: MOSFET parallel multiplier M must be positive and finite; keeping 1", dev_name);
        }
        warn_negative_values(state, "MOSFET model " + type_or_model + " (level 3)",
                                         {{"RD", level3_params.rd}, {"RS", level3_params.rs}, {"RSH", level3_params.rsh}});
        warn_negative_values(state, dev_name, {{"NRD", level3_params.nrd}, {"NRS", level3_params.nrs}});
        // LAMBDA is no parameter of SPICE's level 3, and no analysis uses it
        if (model.params.count("lambda")) unused.push_back("lambda");
        if (level3_params.kf < 0.0) unused.push_back("a negative kf");
        warn_unused_card_names(state, "MOSFET model " + type_or_model + " (level 3)", unused);

        // Level 3: use bulk node determined earlier (4-terminal or 3-terminal)
        if (mosfet_type == "LEVEL3_N") {
            state.circuit->add_mosfet_level3_n(dev_name, drain, gate, source, bulk, level3_params);
            spdlog::debug("Added MOSFET_Level3_N: {} D={} G={} S={} B={} W={:.3e}m L={:.3e}m Vto={:.3f}V",
                         dev_name, drain, gate, source, bulk, level3_params.w, level3_params.l, level3_params.vto);
        } else {
            state.circuit->add_mosfet_level3_p(dev_name, drain, gate, source, bulk, level3_params);
            spdlog::debug("Added MOSFET_Level3_P: {} D={} G={} S={} B={} W={:.3e}m L={:.3e}m Vto={:.3f}V",
                         dev_name, drain, gate, source, bulk, level3_params.w, level3_params.l, level3_params.vto);
        }
    } else if (mosfet_type == "BSIM3_N" || mosfet_type == "BSIM3_P") {
        const bool p_channel = mosfet_type == "BSIM3_P";
        std::vector<std::string> unused;
        const ModelDefinition& model = *state.config->find_model(type_or_model);
        auto params = devices::bsim3_params_from_card(model.params, p_channel, &unused);
        warn_unused_card_names(state, "BSIM3 model " + type_or_model, unused);
        // VERSION is text: 3.3, 3.30 and 3.3.0 are the version followed
        if (!model.version.empty() && !model.version.starts_with("3.3") &&
            state.warned_card_names.insert("BSIM3 version " + type_or_model).second) {
            spdlog::warn("BSIM3 model {} targets version {}; the equations are those of 3.3.0. Results may differ.",
                         type_or_model, model.version);
        }
        params.w = w;
        params.l = l;
        // W, L, M, AS, AD, PS, PD, NRD and NRS of the element line
        set_instance_parameters([&](const std::string& key, Real value) {
            return devices::set_bsim3_instance_parameter(params, key, value);
        });
        if (p_channel) {
            state.circuit->add_mosfet_bsim3_p(dev_name, drain, gate, source, bulk, params);
        } else {
            state.circuit->add_mosfet_bsim3_n(dev_name, drain, gate, source, bulk, params);
        }
    } else if (mosfet_type == "BSIM4_N" || mosfet_type == "BSIM4_P") {
        // BSIM4 model: create BSIM4Params from model parameters
        const ModelDefinition* found_model = state.config->find_model(type_or_model);
        const ModelDefinition& model = *found_model;

        std::vector<std::string> bsim4_unused;
        devices::BSIM4Params bsim4_params =
            devices::bsim4_params_from_model(model.params, type_or_model, &bsim4_unused,
                                             model.version);
        warn_unused_card_names(state, "BSIM4 model " + type_or_model, bsim4_unused);

        bsim4_params.w = w;
        bsim4_params.l = l;
        bsim4_params.mult_i = mult_i;
        bsim4_params.mult_q = mult_q;
        bsim4_params.mult_fn = mult_fn;
        // W, L, NF, M, AS, AD, PS, PD, NRD, NRS and the MULT_ multipliers of
        // the element line
        set_instance_parameters([&](const std::string& key, Real value) {
            return devices::set_bsim4_instance_parameter(bsim4_params, key, value);
        });

        // BSIM4: use bulk node determined earlier (4-terminal or 3-terminal)
        if (mosfet_type == "BSIM4_N") {
            state.circuit->add_mosfet_bsim4_n(dev_name, drain, gate, source, bulk, bsim4_params);
        } else {
            state.circuit->add_mosfet_bsim4_p(dev_name, drain, gate, source, bulk, bsim4_params);
        }
    } else if (mosfet_type == "SIC_N" || mosfet_type == "SIC_P") {
        require_one_copy("SiC MOSFET (level 10)");
        // SiC MOSFET (LEVEL=10): the device with its own defaults (those of
        // its polarity), then the card's parameters and the element line's
        if (mosfet_type == "SIC_N") {
            state.circuit->add_mosfet_sic_n(dev_name, drain, gate, source);
        } else {
            state.circuit->add_mosfet_sic_p(dev_name, drain, gate, source);
        }
        auto sic = state.circuit->get_device(dev_name);
        if (const ModelDefinition* sic_model = state.config->find_model(type_or_model)) {
            set_parameters_by_name(state, *sic, sic_model->params, "SiC MOSFET model " + type_or_model);
        }
        set_parameters_by_name(state, *sic, instance_params, "SiC MOSFET " + dev_name);
        spdlog::debug("Added {}: {} D={} G={} S={}", mosfet_type, dev_name, drain, gate, source);
    } else if (mosfet_type == "GAN_HEMT_N" || mosfet_type == "GAN_HEMT_P") {
        require_one_copy("GaN HEMT (level 11)");
        // GaN HEMT (LEVEL=11): the device with its own defaults (those of
        // its polarity), then the card's parameters and the element line's
        if (mosfet_type == "GAN_HEMT_N") {
            state.circuit->add_gan_hemt_n(dev_name, drain, gate, source);
        } else {
            state.circuit->add_gan_hemt_p(dev_name, drain, gate, source);
        }
        auto hemt = state.circuit->get_device(dev_name);
        if (const ModelDefinition* hemt_model = state.config->find_model(type_or_model)) {
            set_parameters_by_name(state, *hemt, hemt_model->params, "GaN HEMT model " + type_or_model);
        }
        set_parameters_by_name(state, *hemt, instance_params, "GaN HEMT " + dev_name);
        spdlog::debug("Added {}: {} D={} G={} S={}", mosfet_type, dev_name, drain, gate, source);
    } else if (mosfet_type == "FINFET_N" || mosfet_type == "FINFET_P") {
        require_one_copy("FinFET (level 12)");
        warn_unread_tokens({"l"});
        // FinFET (LEVEL=12): the device with its own defaults, then the
        // card's parameters and the gate length through
        // FinFET::set_parameter, so that the defaults are those of the
        // device and of its polarity
        if (mosfet_type == "FINFET_N") {
            state.circuit->add_finfet_n(dev_name, drain, gate, source);
        } else {
            state.circuit->add_finfet_p(dev_name, drain, gate, source);
        }
        auto finfet = state.circuit->get_device(dev_name);
        const ModelDefinition* finfet_model = state.config->find_model(type_or_model);
        if (finfet_model != nullptr) {
            set_parameters_by_name(state, *finfet, finfet_model->params, "FinFET model " + type_or_model);
        }
        finfet->set_parameter("l", l);
        spdlog::debug("Added {}: {} D={} G={} S={} L={:.3e}m", mosfet_type, dev_name, drain, gate,
                      source, l);
    } else if (mosfet_type == "VDMOS_N" || mosfet_type == "VDMOS_P") {
        require_one_copy("VDMOS (level 20)");
        // VDMOS (LEVEL=20): the device with its own defaults (those of its
        // polarity), then the card's parameters and the element line's
        if (mosfet_type == "VDMOS_N") {
            state.circuit->add_vdmos_n(dev_name, drain, gate, source);
        } else {
            state.circuit->add_vdmos_p(dev_name, drain, gate, source);
        }
        auto vdmos = state.circuit->get_device(dev_name);
        if (const ModelDefinition* vdmos_model = state.config->find_model(type_or_model)) {
            set_parameters_by_name(state, *vdmos, vdmos_model->params, "VDMOS model " + type_or_model);
        }
        set_parameters_by_name(state, *vdmos, instance_params, "VDMOS " + dev_name);
        spdlog::debug("Added {}: {} D={} G={} S={}", mosfet_type, dev_name, drain, gate, source);
    } else if (mosfet_type == "IGBT_N" || mosfet_type == "IGBT_P") {
        require_one_copy("IGBT (level 21)");
        // IGBT (LEVEL=21; drain is the collector, source the emitter): the
        // device with its own defaults, then the card's parameters and the
        // element line's
        if (mosfet_type == "IGBT_N") {
            state.circuit->add_igbt_n(dev_name, drain, gate, source);
        } else {
            state.circuit->add_igbt_p(dev_name, drain, gate, source);
        }
        auto igbt = state.circuit->get_device(dev_name);
        if (const ModelDefinition* igbt_model = state.config->find_model(type_or_model)) {
            set_parameters_by_name(state, *igbt, igbt_model->params, "IGBT model " + type_or_model);
        }
        set_parameters_by_name(state, *igbt, instance_params, "IGBT " + dev_name);
        spdlog::debug("Added {}: {} C={} G={} E={}", mosfet_type, dev_name, drain, gate, source);
    } else if (mosfet_type == "NMOS" || mosfet_type == "PMOS") {
        warn_unread_tokens({"kp", "w", "l", "vth", "kf", "af", "m", "ad", "as", "pd", "ps", "nrd", "nrs"});
        const Real copies = mos_parameter(instance_params, "m", 1.0);
        const auto [rd, rs] = level1_contact_resistances(state, found_model, instance_params, dev_name, copies);
        const auto [channel_drain, channel_source] = state.circuit->add_fet_contacts(dev_name, drain, source, rd, rs);
        if (mosfet_type == "NMOS") {
            state.circuit->add_mosfet_n(dev_name, channel_drain, gate, channel_source, kp, w, l, vth, cgso, cgdo, cgbo,
                                        kf, af, gamma, 0.0, 0.0, -1.5, level1_tnom);
        } else {
            state.circuit->add_mosfet_p(dev_name, channel_drain, gate, channel_source, kp, w, l, vth, cgso, cgdo, cgbo,
                                        kf, af, gamma, 0.0, 0.0, -1.5, level1_tnom);
        }
        const auto device = state.circuit->get_device(dev_name);
        const NodeId bulk_id = state.circuit->add_node(bulk);
        auto configure = [&](auto& mosfet) {
            mosfet.set_body(bulk_id, gamma_body, phi, lambda);
            mosfet.set_parallel_multiplier(copies);
            if (level1_tox) mosfet.set_oxide_thickness(*level1_tox);
            const auto junctions = mos_bulk_card(found_model, instance_params, 0.5);
            const auto [drain_is, source_is] = junctions.saturation_currents();
            mosfet.set_bulk_diode_currents(drain_is, source_is);
            mosfet.set_bulk_capacitances(junctions.capacitances());
        };
        if (auto* n = dynamic_cast<devices::MOSFET_N*>(device.get())) configure(*n);
        else if (auto* p = dynamic_cast<devices::MOSFET_P*>(device.get())) configure(*p);
        spdlog::debug("Added MOSFET_{}: {} D={} G={} S={} B={} Kp={:.3e}A/V² W={:.3e}m L={:.3e}m Vth={:.3f}V",
                      mosfet_type == "NMOS" ? "N" : "P", dev_name, drain, gate, source, bulk, kp, w,
                      l, vth);
    }
}

} // namespace kirimaspice::parser
