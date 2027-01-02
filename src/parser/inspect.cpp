// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/parser/inspect.cpp
// The terminals and nets come from the lines of the netlist, not from the
// devices of the solver, which splits some elements into several devices
#include "kirimaspice/parser/inspect.hpp"

#include "binned_models.hpp"
#include "definitions.hpp"
#include "element_words.hpp"
#include "inspected_lines.hpp"
#include "netlist_text.hpp"

#include "kirimaspice/circuit/behavioral_lines.hpp"
#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/circuit/subcircuit.hpp"
#include "kirimaspice/devices/bridge.hpp"
#include "kirimaspice/devices/voltage_source.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/util/ascii.hpp"
#include "kirimaspice/util/sha256.hpp"
#include "kirimaspice/util/string_utils.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <istream>
#include <map>
#include <set>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

namespace kirimaspice::parser {

namespace {

using Json = nlohmann::ordered_json;

constexpr std::string_view kBlank = " \t\r";

/// The lines of the files as they were read
class FileLines {
public:
    explicit FileLines(const SourceLines& source) : source_(source) {
        for (const auto& file : source.files) {
            auto& lines = lines_.emplace_back();
            const std::string_view bytes = file.bytes;
            for (std::size_t start = 0; start <= bytes.size();) {
                const std::size_t end = std::min(bytes.find('\n', start), bytes.size());
                lines.push_back(bytes.substr(start, end - start));
                start = end + 1;
            }
        }
    }

    /// The number of lines of the netlist with its included files
    std::size_t count() const { return source_.lines.size(); }

    /// One of them, from 1 on
    std::string_view line(std::size_t number) const {
        const auto& at = source_.lines.at(number - 1);
        return lines_.at(at.file).at(at.number - 1);
    }

    /// Whether it stands in the netlist itself
    bool in_netlist(std::size_t number) const { return source_.lines.at(number - 1).file == 0; }

    Json location(std::size_t number) const {
        const auto& at = source_.lines.at(number - 1);
        return {{"file", at.file}, {"line", at.number}};
    }

    Json location(std::size_t number, std::size_t offset) const {
        Json place = location(number);
        place["column"] = offset + 1;
        return place;
    }

private:
    const SourceLines& source_;
    std::vector<std::vector<std::string_view>> lines_;
};

/// A line of the netlist with its continuation lines, read word by word. The
/// parentheses and commas around the nodes belong to no word, and neither do
/// the brackets around those of an A element. Elsewhere a[0] is a name.
class Statement {
public:
    Statement(const FileLines& files, std::size_t number) : files_(files) {
        for (std::size_t n = number; n <= files.count(); ++n) {
            std::string_view text = statement_of(files.line(n));
            text = text.substr(0, text.find_last_not_of(kBlank) + 1);
            std::size_t begin = std::min(text.find_first_not_of(kBlank), text.size());
            if (n > number) {
                if (begin == text.size() || text[begin] == '*') continue;  // it does not end the statement
                if (text[begin] != '+') break;
                ++begin;
            }
            parts_.push_back({n, text, begin});
        }
        offset_ = parts_.front().begin;
        const std::string_view first = parts_.front().text;
        if (offset_ < first.size() && util::to_upper(first[offset_]) == 'A') between_ = " \t\r(),[]";
    }

    /// The place of the next word that is `wanted`, behind which the reading
    /// goes on; null if none is
    Json find(std::string_view wanted) {
        std::size_t offset = offset_;
        for (std::size_t p = part_; p < parts_.size(); ++p) {
            if (p > part_) offset = parts_[p].begin;
            const std::string_view text = parts_[p].text;
            while ((offset = text.find_first_not_of(between_, offset)) != std::string_view::npos) {
                const std::size_t end = std::min(text.find_first_of(between_, offset), text.size());
                const std::string_view word = text.substr(offset, end - offset);
                // The reader changes nothing but a micro sign, as in a node 1µ
                if (word == wanted || with_letter_for_micro(word) == wanted) {
                    part_ = p;
                    offset_ = end;
                    return files_.location(parts_[p].number, offset);
                }
                // The dimension of POLY(2) is no node 2
                offset = util::equals_icase(word, "POLY") ? std::min(text.find(')', end), text.size()) : end;
            }
        }
        return nullptr;
    }

    /// The place behind its last character
    Json end() const { return files_.location(parts_.back().number, parts_.back().text.size()); }

    /// What stands behind the last word found, as it is written; null if nothing does
    Json rest() const {
        std::size_t p = part_, offset = offset_;
        while ((offset = parts_[p].text.find_first_not_of(" \t\r,)]", offset)) == std::string_view::npos) {
            if (++p == parts_.size()) return nullptr;
            offset = parts_[p].begin;
        }
        const Json start = files_.location(parts_[p].number, offset);
        std::string text(parts_[p].text.substr(offset));
        const Part* last = &parts_[p];
        while (++p < parts_.size()) {
            const std::string_view part = parts_[p].text;
            const std::size_t begin = part.find_first_not_of(kBlank, parts_[p].begin);
            if (begin == std::string_view::npos) continue;
            text.append(" ").append(part.substr(begin));
            last = &parts_[p];
        }
        return {{"text", std::move(text)}, {"location", start}, {"end", files_.location(last->number, last->text.size())}};
    }

private:
    struct Part {
        std::size_t number;     // of its line
        std::string_view text;  // without its comment
        std::size_t begin;      // behind a '+'
    };
    const FileLines& files_;
    std::vector<Part> parts_;
    std::string_view between_ = " \t\r(),";
    std::size_t part_ = 0, offset_ = 0;
};

/// A net as the results name it
std::string net_name(const std::string& written) {
    return is_ground_name(written) ? "0" : circuit::fold_node_name(written);
}

/// The card that the model of the line names, if the netlist has it
const ModelDefinition* card_of(const ElementWords& words, const SimulationConfig& config) {
    if (words.model == 0) return nullptr;
    const std::string& name = words.tokens[words.model];
    if (words.type != 'M') return config.find_model(name);
    const auto cards = find_mosfet_cards(config, util::to_upper_copy(name));
    return cards.named || cards.sizes.empty() ? cards.named : cards.sizes.front();
}

/// The model of an R, C or L line stands anywhere behind the nodes
std::size_t passive_model(const ElementWords& words, const SimulationConfig& config) {
    const DeviceType type = words.type == 'R' ? DeviceType::RESISTOR
        : words.type == 'C' ? DeviceType::CAPACITOR : DeviceType::INDUCTOR;
    for (std::size_t k = 3; k < words.tokens.size(); ++k) {
        const auto* card = config.find_model(words.tokens[k]);
        if (card && card->device_type == type) return k;
    }
    return 0;
}

/// The type of a card, by the word on its .MODEL line whatever its LEVEL
std::string_view card_kind(DeviceType type) {
    switch (type) {
        case DeviceType::MOSFET_N: case DeviceType::MOSFET_LEVEL3_N: case DeviceType::MOSFET_BSIM3_N:
        case DeviceType::MOSFET_BSIM4_N: case DeviceType::MOSFET_SIC_N: case DeviceType::GAN_HEMT_N:
        case DeviceType::FINFET_N: case DeviceType::VDMOS_N: case DeviceType::IGBT_N: return "nmos";
        case DeviceType::MOSFET_P: case DeviceType::MOSFET_LEVEL3_P: case DeviceType::MOSFET_BSIM3_P:
        case DeviceType::MOSFET_BSIM4_P: case DeviceType::MOSFET_SIC_P: case DeviceType::GAN_HEMT_P:
        case DeviceType::FINFET_P: case DeviceType::VDMOS_P: case DeviceType::IGBT_P: return "pmos";
        case DeviceType::POWER_MOSFET_N: return "power_nmos";
        case DeviceType::POWER_MOSFET_P: return "power_pmos";
        case DeviceType::BJT_NPN: return "npn";
        case DeviceType::BJT_PNP: return "pnp";
        case DeviceType::JFET_N: return "njf";
        case DeviceType::JFET_P: return "pjf";
        case DeviceType::MESFET_N: return "nmf";
        case DeviceType::MESFET_P: return "pmf";
        case DeviceType::DAC_BRIDGE: return "dac_bridge";
        case DeviceType::ADC_BRIDGE: return "adc_bridge";
        default: return "";
    }
}

/// The kind of the elements that a card is for
std::string_view kind_of_card(DeviceType type) {
    switch (type) {
        case DeviceType::RESISTOR: return "resistor";
        case DeviceType::CAPACITOR: return "capacitor";
        case DeviceType::INDUCTOR: return "inductor";
        case DeviceType::DIODE: return "diode";
        case DeviceType::VSWITCH: return "voltage_switch";
        case DeviceType::ISWITCH: return "current_switch";
        case DeviceType::TLINE_LOSSY: return "lossy_line";
        default: return card_kind(type);
    }
}

/// Whether the .MODEL line gives all limits of a range of sizes
bool has_size_limits(std::string line) {
    std::ranges::replace_if(line, [](char c) { return c == '(' || c == ')' || c == ','; }, ' ');
    const auto words = util::split_netlist_line(line);
    return std::ranges::all_of(std::array{"LMIN=", "LMAX=", "WMIN=", "WMAX="}, [&](const char* limit) {
        return std::ranges::any_of(words, [&](const auto& word) { return util::starts_with_icase(word, limit); });
    });
}

/// What the element is, for its symbol
std::string_view kind_of(const ElementWords& words, const SimulationConfig& config) {
    if (words.expression && (words.type == 'B' || words.type == 'E' || words.type == 'G')) {
        return circuit::behavioral_form(words.tokens, words.type)->kind == 'I' ? "behavioral_current" : "behavioral_voltage";
    }
    // Of a transistor or a bridge: by its card, or by the keyword of a type in
    // place of a model; else the letter alone
    const auto by_card = [&](std::string_view otherwise) {
        if (const auto* card = card_of(words, config)) {
            const auto kind = card_kind(card->device_type);
            return kind.empty() ? otherwise : kind;
        }
        const std::string word = words.model == 0 ? "" : util::to_lower_copy(words.tokens[words.model]);
        for (const std::string_view keyword : {"npn", "pnp", "nmf", "pmf"}) {
            if (word == keyword) return keyword;
        }
        for (const std::string_view keyword : {"nmos", "pmos"}) {
            if (words.type == 'M' && word.starts_with(keyword)) return keyword;
        }
        return otherwise;
    };
    switch (words.type) {
        case 'A': return by_card("bridge");
        case 'B': return "behavioral_voltage";
        case 'C': return "capacitor";
        case 'D': return "diode";
        case 'E': return "vcvs";
        case 'F': return "cccs";
        case 'G': return "vccs";
        case 'H': return "ccvs";
        case 'I': return "current_source";
        case 'J': return by_card("jfet");
        case 'K': return "coupling";
        case 'L': return "inductor";
        case 'M': return by_card("mosfet");
        case 'N': return "osdi";
        case 'O': return "lossy_line";
        case 'Q': return by_card("bjt");
        case 'R': return "resistor";
        case 'S': return words.nodes.size() == 4 ? "voltage_switch" : "scr";
        case 'T': return "transmission_line";
        case 'V': return "voltage_source";
        case 'W': return "current_switch";
        case 'X': return "subcircuit";
        case 'Y': return "triac";
        case 'Z': return by_card("mesfet");
        default: return "unknown";
    }
}

class Inspector {
public:
    Inspector(const SourceLines& source, const NetlistParseResult& netlist, const InspectedLines& lines)
        : files_(source), netlist_(netlist), registry_(netlist.circuit->subcircuits()), lines_(lines) {
        choose_circuits();
        for (const auto& line : lines.directives) {
            if (is_card(line.text)) cards_[line.subcircuit].push_back(&line);
        }
    }

    void write(Json& out) const {
        Json top = {{"name", ""}, {"ports", Json::array()}, {"models", models(0, netlist_.config)}, {"elements", Json::array()}};
        for (const auto& line : lines_.elements) {
            top["elements"].push_back(element(line.text, line.number, netlist_.config));
        }
        auto& circuits = out["circuits"] = Json::array();
        circuits.push_back(std::move(top));
        for (const auto* definition : shown_) circuits.push_back(circuit(*definition));
        out["instances"] = instances();
        out["supplies"] = supplies();
        auto& globals = out["globals"] = Json::array();
        for (const auto& node : registry_.get_global_nodes()) globals.push_back(net_name(node));
        out["analyses"] = analyses();
        auto& unused = out["unused"] = Json::array();
        for (const auto& [name, definition] : registry_.get_definitions()) {
            if (!places_.contains(name)) unused.push_back(definition.name);
        }
    }

private:
    /// A .MODEL line, and not one of a longer word that no directive has
    static bool is_card(const std::string& line) {
        return util::starts_with_icase(line, ".model") && util::split_netlist_line(line)[0].size() == std::string_view(".model").size();
    }

    static bool is_element(const std::string& body_line) {
        return !body_line.empty() && body_line[0] != '.' && body_line[0] != '*';
    }

    /// The subcircuits of the netlist itself and those that a circuit shown
    /// uses. The others are named only: a library may have thousands.
    void choose_circuits() {
        std::set<std::string> chosen;
        std::vector<std::string> waiting;
        const auto choose = [&](const std::string& name) {
            const std::string key = util::to_upper_copy(name);
            if (registry_.has_subcircuit(key) && chosen.insert(key).second) waiting.push_back(key);
        };
        const auto choose_type = [&](const std::string& line) {
            if (util::to_upper(line[0]) != 'X') return;
            choose(circuit::split_instance_line(util::split_netlist_line(line)).type);
        };
        for (const auto& [name, definition] : registry_.get_definitions()) {
            if (files_.in_netlist(definition.definition_line)) choose(name);
        }
        for (const auto& line : lines_.elements) choose_type(line.text);
        while (!waiting.empty()) {
            const auto& definition = registry_.get_subcircuit(std::exchange(waiting.back(), {}));
            waiting.pop_back();
            for (const auto& line : definition.internal_netlist_lines) {
                if (is_element(line)) choose_type(line);
            }
        }
        for (const auto& name : chosen) shown_.push_back(&registry_.get_subcircuit(name));
        std::ranges::sort(shown_, {}, &circuit::SubcircuitDefinition::definition_line);
        for (std::size_t k = 0; k < shown_.size(); ++k) places_[util::to_upper_copy(shown_[k]->name)] = k + 1;
    }

    std::vector<std::size_t> lines_by_default(const circuit::SubcircuitDefinition& definition) const {
        return definition.lines_by_default(netlist_.config.global_params, netlist_.config.global_funcs);
    }

    /// The name of a subcircuit as an X line has it: of one that is defined in
    /// the body of another, <outer>.<inner>, the last part
    std::string written_name(const std::string& name) const {
        const auto& definitions = registry_.get_definitions();
        const auto definition = definitions.find(util::to_upper_copy(name));
        if (definition == definitions.end()) return name;
        const auto outer = netlist_.config.subcircuit_around.find(definition->second.name);
        return outer == netlist_.config.subcircuit_around.end() ? name : name.substr(outer->second.size() + 1);
    }

    Json circuit(const circuit::SubcircuitDefinition& definition) const {
        // The models of the body go before those of the netlist. The values of
        // a card with parameters are those of each instance; its type is not.
        const auto& lines = definition.internal_netlist_lines;
        const auto taken = lines_by_default(definition);
        SimulationConfig own;
        // Those of the bodies around the definition are seen there too
        std::vector<const circuit::SubcircuitDefinition*> bodies{&definition};
        const auto& around = netlist_.config.subcircuit_around;
        for (auto outer = around.find(definition.name); outer != around.end(); outer = around.find(outer->second)) {
            bodies.push_back(&registry_.get_subcircuit(outer->second));
        }
        const bool has_cards = has_subcircuit_models(netlist_.config, definition.name) ||
            std::ranges::any_of(bodies, [](const auto* body) { return std::ranges::any_of(body->internal_netlist_lines, is_card); });
        if (has_cards) {
            own = netlist_.config;
            use_subcircuit_models(own, definition.name);
            std::set<std::string> known;  // the nearest body, and the first card of a name in it, count
            for (const auto* body : bodies) {
                const auto local = netlist_.config.subcircuit_models.find(body->name);
                for (const std::size_t k : body == &definition ? taken : lines_by_default(*body)) {
                    const auto tokens = util::split_netlist_line(body->internal_netlist_lines[k]);
                    if (tokens.size() < 3 || !util::equals_icase(tokens[0], ".MODEL")) continue;
                    const auto type = known_card_type(tokens);
                    if (!type) continue;  // in a body without an instance
                    ModelDefinition card;
                    card.name = tokens[1];
                    card.device_type = *type;
                    card.of_subcircuit = true;
                    if (known.insert(util::to_upper_copy(tokens[1])).second) own.models.insert_or_assign(tokens[1], std::move(card));
                }
                if (local == netlist_.config.subcircuit_models.end()) continue;
                for (const auto& [name, card] : local->second) known.insert(util::to_upper_copy(name));
            }
        }
        const SimulationConfig& config = has_cards ? own : netlist_.config;
        Json out = {{"name", definition.name}, {"location", files_.location(definition.definition_line)},
                    {"end", Statement(files_, definition.definition_line).end()}, {"ports", Json::array()},
                    {"models", models(definition.definition_line, config)}, {"elements", Json::array()}};
        for (const auto& pin : definition.pins) out["ports"].push_back(net_name(pin));
        for (const std::size_t k : taken) {
            if (is_element(lines[k])) out["elements"].push_back(element(lines[k], definition.internal_line_numbers[k], config));
        }
        return out;
    }

    /// The models that the cards of a scope define, by the names that an element
    /// line may give. Of two cards with one name the first counts, as in the
    /// simulation, and the cards for the sizes of a MOSFET are one model.
    Json models(std::size_t subcircuit, const SimulationConfig& config) const {
        Json out = Json::array();
        const auto cards = cards_.find(subcircuit);
        if (cards == cards_.end()) return out;
        std::set<std::string> known;
        for (const auto* line : cards->second) {
            const auto written = util::split_netlist_line(line->text).at(1);
            const auto* card = config.find_model(written);
            if (!card) continue;
            const auto kind = kind_of_card(card->device_type);
            const auto base = binned_model_base(written);
            const bool one_of_several = !base.empty() && (kind == "nmos" || kind == "pmos") && has_size_limits(line->text);
            const std::string name(one_of_several ? base : written);
            if (!known.insert(util::to_upper_copy(name)).second) continue;
            Statement statement(files_, line->number);
            out.push_back({{"name", name}, {"kind", kind}, {"location", statement.find(written)}, {"end", statement.end()}});
        }
        return out;
    }

    Json element(const std::string& line, std::size_t number, const SimulationConfig& config) const {
        Statement statement(files_, number);
        const auto tokens = util::split_netlist_line(line);
        Json out = {{"name", tokens[0]}, {"kind", "unknown"}, {"location", statement.find(tokens[0])},
                    {"end", statement.end()}, {"terminals", Json::array()}};
        ElementWords words;
        try {
            words = element_words(tokens, config, number);
        } catch (const ParseError&) {
            return out;  // in a body without an instance: the simulation does not read it
        }
        if (words.model == 0 && (words.type == 'R' || (!words.expression && std::string_view("CL").contains(words.type)))) {
            words.model = passive_model(words, config);
        }
        out["kind"] = kind_of(words, config);

        const auto subcircuit = words.type == 'X' && words.model != 0
            ? places_.find(util::to_upper_copy(words.tokens[words.model])) : places_.end();
        const auto* pins = subcircuit == places_.end() ? nullptr : &shown_[subcircuit->second - 1]->pins;
        for (std::size_t k = 0; k < words.nodes.size(); ++k) {
            const std::string& net = words.tokens[words.nodes[k]];
            out["terminals"].push_back({{"name", pins && k < pins->size() ? net_name((*pins)[k]) : words.terminal(k)},
                                        {"net", net_name(net)}, {"location", statement.find(net)}});
        }
        for (const std::size_t k : words.elements) {
            out["elements"].push_back({{"name", words.tokens[k]}, {"location", statement.find(words.tokens[k])}});
        }
        const std::string name = words.model == 0 ? "" : words.type == 'X' ? written_name(words.tokens[words.model])
                                                                          : words.tokens[words.model];
        const auto add_model = [&] {
            out["model"] = {{"name", name}, {"location", statement.find(name)}};
            if (subcircuit != places_.end()) out["circuit"] = subcircuit->second;
        };
        // Where the line has it, behind the nodes and names: the reader may have
        // moved its words. The brackets of an A element close there too.
        const Json behind = statement.rest();
        const bool model_first = words.model != 0 && (words.type == 'A' || (!behind.is_null() &&
                                                      Statement(statement).find(name) == behind["location"]));
        if (model_first) add_model();
        if (auto value = statement.rest(); !value.is_null()) out["value"] = std::move(value);
        if (words.model != 0 && !model_first) add_model();
        return out;
    }

    Json instances() const {
        Json out = Json::array();
        for (const auto& instance : registry_.get_instances()) {
            Json nets = Json::array(), parameters = Json::object();
            for (const auto& node : instance.connected_nodes) nets.push_back(net_name(node));
            for (const auto& [name, value] : instance.instance_params) parameters[name] = value;
            out.push_back({{"path", circuit::fold_node_name(instance.instance_name)},
                           {"circuit", places_.at(util::to_upper_copy(instance.subcircuit_type))},
                           {"nets", std::move(nets)}, {"parameters", std::move(parameters)}});
        }
        return out;
    }

    /// The nets that a voltage source holds against ground at a voltage that
    /// neither a waveform, a sweep, an AC analysis nor a digital input changes
    Json supplies() const {
        std::set<std::string> swept;
        const auto sweep = [&](const std::string& line, std::string_view directive) {
            const auto words = util::split_netlist_line(line);
            if (words.empty() || !util::equals_icase(words[0], directive)) return;
            for (std::size_t k = 1; k < words.size(); ++k) {
                // A parameter may have the name of a source
                if (!util::equals_icase(words[k - 1], "PARAM")) swept.insert(util::to_upper_copy(words[k]));
            }
        };
        for (const auto& line : lines_.directives) sweep(line.text, ".dc");
        for_each_command([&](const ControlCommand& command) { sweep(command.raw_command, "dc"); });

        Json out = Json::array();
        const auto names = netlist_.circuit->get_node_names();
        for (const auto& device : netlist_.circuit->get_devices()) {
            const auto* source = dynamic_cast<const devices::VoltageSource*>(device.get());
            if (!source || dynamic_cast<const devices::DacBridge*>(source)) continue;
            if (source->waveform() || netlist_.circuit->is_probe(source->name())) continue;
            if (source->get_parameter("ac").value_or(0.0) != 0.0 || swept.contains(util::to_upper_copy(source->name()))) continue;
            const auto& nodes = source->nodes();
            if (nodes.size() < 2 || (nodes[0] == NODE_GND) == (nodes[1] == NODE_GND)) continue;
            const bool plus = nodes[1] == NODE_GND;
            out.push_back({{"net", names.at(nodes[plus ? 0 : 1])}, {"source", source->name()},
                           {"volts", plus ? source->dc_value() : 0.0 - source->dc_value()}});
        }
        return out;
    }

    /// The lines and commands that ask for an analysis, in the order of the netlist
    Json analyses() const {
        std::map<std::size_t, std::string> found;  // by their line
        const auto add = [&](std::string word, std::size_t number, bool directive) {
            static const std::set<std::string> shared = {"ac", "dc", "disto", "noise", "op", "pz", "sens", "sp", "tf", "tran"};
            word = util::to_lower_copy(word);
            if (word == "sensitivity") word = "sens";
            // .PSS is a netlist directive only (docs/spec/PSS.md).
            if (shared.contains(word) || (directive && word == "pss")) found[number] = word;
        };
        for (const auto& line : lines_.directives) {
            add(util::split_netlist_line(line.text)[0].substr(1), line.number, true);
        }
        for_each_command([&](const ControlCommand& command) {
            add(command.raw_command.substr(0, command.raw_command.find_first_of(" \t")), command.line_number, false);
        });
        Json out = Json::array();
        for (const auto& [number, kind] : found) {
            const Json line = Statement(files_, number).rest();
            out.push_back({{"kind", kind}, {"text", line.at("text")}, {"location", line.at("location")}});
        }
        return out;
    }

    template <class F>
    void for_each_command(const F& visit) const {
        const auto all = [&](const auto& self, const std::vector<ControlCommand>& commands) -> void {
            for (const auto& command : commands) {
                visit(command);
                self(self, command.nested_commands);
            }
        };
        if (netlist_.config.control_block) all(all, netlist_.config.control_block->commands);
    }

    FileLines files_;
    const NetlistParseResult& netlist_;
    const circuit::SubcircuitRegistry& registry_;
    const InspectedLines& lines_;
    std::vector<const circuit::SubcircuitDefinition*> shown_;
    std::map<std::string, std::size_t> places_;  // in "circuits", by the name in upper case
    std::map<std::size_t, std::vector<const InspectedLines::Line*>> cards_;  // of the models, by the line of their .SUBCKT
};

} // namespace

Inspection inspect_netlist(const std::string& path, std::istream* text) {
    Json out = {{"schema", "kirimaspice.inspect/1"},
                {"tool", {{"name", "kirimaspice"}, {"version", KIRIMASPICE_VERSION}}},
                {"files", Json::array()}};
    const auto source = std::make_shared<SourceLines>();
    Inspection result;
    const auto add_files = [&] {
        out["files"] = Json::array();
        for (const auto& file : source->files) {
            out["files"].push_back({{"path", file.path.string()}, {"sha256", util::sha256(file.bytes)}});
        }
    };
    const auto fail = [&](const std::exception& e, std::optional<SourceLines::Line> at) {
        add_files();
        out["error"] = {{"message", e.what()}};
        if (at) out["error"]["location"] = {{"file", at->file}, {"line", at->number}};
        result.error = e.what();
    };
    try {
        InspectedLines lines;
        std::ifstream file;
        if (!text) file.open(path, std::ios::binary);
        if (!file) throw std::runtime_error("Cannot open file: " + path);
        const std::string whole = whole_netlist(text ? *text : file, path, true, *source);
        NetlistParser parser;
        NetlistParseResult netlist = parser.parse_for_inspection(whole, source, lines);
        netlist.circuit->set_simulation_config(&netlist.config);
        netlist.circuit->expand_all_subcircuits();
        add_files();
        Inspector(*source, netlist, lines).write(out);
    } catch (const ParseError& e) {
        const auto file = std::ranges::find(source->files, e.file(), &SourceLines::File::name);
        if (e.line() == 0 || file == source->files.end()) {
            fail(e, std::nullopt);
        } else {
            fail(e, SourceLines::Line{static_cast<std::size_t>(file - source->files.begin()), e.line()});
        }
    } catch (const std::exception& e) {
        fail(e, source->at);
    }
    // A name that is no UTF-8 text gets the replacement character for the bytes that are none
    result.json = out.dump(-1, ' ', false, Json::error_handler_t::replace);
    return result;
}

} // namespace kirimaspice::parser
