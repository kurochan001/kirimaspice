// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/parser/current_probes.cpp
#include "current_probes.hpp"

#include "directives.hpp"
#include "element_words.hpp"
#include "elements.hpp"
#include "semiconductors.hpp"

#include "kirimaspice/circuit/behavioral_lines.hpp"
#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/circuit/subcircuit.hpp"
#include "kirimaspice/util/string_utils.hpp"

#include <fmt/format.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <ranges>
#include <regex>
#include <set>
#include <sstream>
#include <string_view>
#include <utility>

namespace kirimaspice::parser {

namespace {

struct Element {
    std::string name;          // as its line has it
    char letter;               // in upper case
    std::size_t terminals;     // that carry a current, at most; those of an X line are the pins of its body
    bool fourth;               // whether the line of an M or a Q seems to have the fourth
    bool own_current;          // its current is an unknown of the circuit
    std::string subcircuit;    // of an X line, in upper case
};

/// The elements of the top level or of the body of a .SUBCKT
struct Scope {
    std::map<std::string, Element> elements;  // by their names in upper case
    std::vector<std::string> pins;            // of the .SUBCKT line
    std::vector<std::string> read;            // the names in the I() of B expressions, in the order read
};

/// By the name of the .SUBCKT in upper case, "" for the top level
using Scopes = std::map<std::string, Scope>;

/// Calls line(text, number, in_control) for each line of a netlist but its
/// title, blank lines and comments; in_control: a command of a .CONTROL block
template <class Line>
void for_each_line(const std::string& content, const Line& use) {
    std::istringstream input(content);
    std::string line;
    bool in_control = false;
    for (std::size_t number = 1; std::getline(input, line); ++number) {
        if (number == 1) continue;
        util::trim_inplace(line);
        if (line.empty() || line[0] == '*') continue;
        if (util::equals_icase(line, ".CONTROL") || util::equals_icase(line, ".ENDC")) {
            in_control = util::equals_icase(line, ".CONTROL");
            continue;
        }
        use(line, number, in_control);
    }
}

/// How many the line has of an M and a Q shows when their model is known
/// (terminals_of_line)
std::size_t most_terminals(const std::vector<std::string>& tokens, char letter) {
    switch (letter) {
        case 'A': case 'K': case 'X': return 0;
        case 'J': case 'Z': case 'Y': return 3;
        case 'S': return is_switch_line(tokens) ? 2 : 3;
        case 'M': case 'Q': case 'T': case 'O': return 4;
        default: return 2;
    }
}

/// Whether four nodes stand before the model of an M or a Q line, as far as
/// its words tell while no model is known: behind the model stand numbers,
/// parameters, OFF and THERMAL, which goes with two nodes that carry no current
bool has_fourth_terminal(const std::vector<std::string>& tokens) {
    std::size_t words = 0;
    for (const auto& token : tokens) {
        if (util::equals_icase(token, "THERMAL")) return false;
        const auto first = static_cast<unsigned char>(token[0]);
        const bool number = words > 4 && (std::isdigit(first) || first == '.');
        if (number || token.find('=') != std::string::npos || util::equals_icase(token, "OFF")) break;
        ++words;
    }
    return words > 5;
}

Scopes read_scopes(const std::string& content) {
    Scopes scopes;
    std::string scope;
    const auto same = [](const std::string& name) { return name; };
    for_each_line(content, [&](const std::string& line, std::size_t, bool in_control) {
        if (in_control) return;
        const auto tokens = util::split_netlist_line(line);
        if (tokens.empty()) return;
        if (line[0] == '.') {
            if (util::equals_icase(tokens[0], ".SUBCKT") && tokens.size() > 1) {
                scope = util::to_upper_copy(tokens[1]);
                auto& pins = scopes[scope].pins;
                for (std::size_t k = 2; k < tokens.size(); ++k) {
                    if (tokens[k].find('=') != std::string::npos || util::equals_icase(tokens[k], "PARAMS:")) break;
                    pins.push_back(tokens[k]);
                }
            } else if (util::equals_icase(tokens[0], ".ENDS")) {
                scope.clear();
            }
            return;
        }
        Scope& here = scopes[scope];
        const std::string name = util::to_upper_copy(tokens[0]);
        Element& element = here.elements[name];
        element = {tokens[0], name[0], most_terminals(tokens, name[0]), has_fourth_terminal(tokens),
                   name[0] == 'V' || name[0] == 'E' || name[0] == 'H', ""};
        if (name[0] == 'X') element.subcircuit = util::to_upper_copy(circuit::split_instance_line(tokens).type);
        const auto form = circuit::behavioral_form(tokens, name[0]);
        if (!form) return;
        element.own_current = element.own_current || form->kind == 'V' || form->kind == 'L';
        (void)map_node_voltages(form->expression, same, [&](const std::string& read) {
            here.read.push_back(util::to_upper_copy(read));
            return read;
        });
    });
    return scopes;
}

/// The letters by which SPICE calls the terminals of an element, in the order
/// of its line, or "" where they have none
std::string terminal_letters(char element) {
    std::string letters;
    if (element == 'M' || element == 'J' || element == 'Z' || element == 'Q') {
        for (const auto name : terminal_names(element)) letters += name;
    }
    return letters;
}

/// One terminal of an element of the circuit
struct Terminal {
    std::string element;      // with the names of its instances, X1.R1, in upper case
    std::size_t index;        // from 1 on
    std::string label;        // what stands in i(): R1, R1:2, M1:d, X1:out
    bool own_current;         // the current is that of the element itself
};

/// The element of a path such as X1.R1, or ngspice's R.X1.R1, with the path in
/// the letters of the netlist
std::pair<const Element*, std::string> find_element(const Scopes& scopes, const std::string& path) {
    const auto walk = [&](std::string rest) -> std::pair<const Element*, std::string> {
        std::string scope, written;
        while (true) {
            const auto here = scopes.find(scope);
            if (here == scopes.end()) return {nullptr, ""};
            if (const auto found = here->second.elements.find(rest); found != here->second.elements.end()) {
                return {&found->second, written + found->second.name};
            }
            const auto dot = rest.find('.');
            if (dot == std::string::npos) return {nullptr, ""};
            const auto instance = here->second.elements.find(rest.substr(0, dot));
            if (instance == here->second.elements.end() || instance->second.letter != 'X') return {nullptr, ""};
            written += instance->second.name + ".";
            scope = instance->second.subcircuit;
            rest.erase(0, dot + 1);
        }
    };
    const std::string upper = util::to_upper_copy(path);
    const auto found = walk(upper);
    if (found.first || upper.size() < 4 || upper[1] != '.') return found;
    const auto inner = walk(upper.substr(2));
    return inner.first && inner.first->letter == upper[0] ? inner : found;
}

/// name: the terminal's number, its letter or the name of a subcircuit's pin;
/// "" is the first terminal
std::optional<Terminal> find_terminal(const Scopes& scopes, const std::string& path, const std::string& name) {
    const auto [element, written] = find_element(scopes, path);
    if (!element) return std::nullopt;
    const auto letters = terminal_letters(element->letter);
    const auto body = element->letter == 'X' ? scopes.find(element->subcircuit) : scopes.end();
    const auto* pins = body == scopes.end() ? nullptr : &body->second.pins;
    const std::size_t most = pins ? pins->size() : element->terminals;
    std::size_t index = 0;
    if (name.empty()) {
        index = 1;
    } else if (std::ranges::all_of(name, [](unsigned char c) { return std::isdigit(c); }) && name.size() < 6) {
        index = std::stoul(name);
    } else if (pins) {
        const auto pin = std::ranges::find_if(*pins, [&](const auto& p) { return util::equals_icase(p, name); });
        index = static_cast<std::size_t>(pin - pins->begin()) + 1;
    } else if (name.size() == 1) {
        index = letters.find(static_cast<char>(std::tolower(static_cast<unsigned char>(name[0])))) + 1;
    }
    if (index < 1 || index > most) return std::nullopt;
    Terminal terminal{util::to_upper_copy(written), index, written, element->own_current && index == 1};
    if (pins) terminal.label += ":" + (*pins)[index - 1];
    else if (!letters.empty()) terminal.label += fmt::format(":{}", letters[index - 1]);
    else if (index > 1 || most > 2) terminal.label += fmt::format(":{}", index);
    return terminal;
}

/// Calls use(path) for each element of a scope and of the instances in it, but
/// not for the X lines themselves. path: the names of the instances before it,
/// X1.X2.; open: the subcircuits around it, since one that holds itself, an
/// error of the expansion, has no end here.
template <class Use>
void for_each_element(const Scopes& scopes, const std::string& scope, const std::string& path,
                      std::set<std::string>& open, const Use& use) {
    const auto here = scopes.find(scope);
    if (here == scopes.end() || !open.insert(scope).second) return;
    for (const auto& [name, element] : here->second.elements) {
        if (element.letter == 'X') for_each_element(scopes, element.subcircuit, path + name + ".", open, use);
        else use(path + name);
    }
    open.erase(scope);
}

/// Puts use(terminal) in the place of each current of a terminal in the text
/// of a directive: i(<element>), i(<element>,<terminal>),
/// i(<element>:<terminal>), id(<element>) and so on, ix(<X element>:<pin>) and
/// ngspice's @<element>[id]. The letters of a part in AC, idb(R1), stay:
/// use(terminal, whole, i): `whole` when no terminal was named, and `i` the
/// text before the bracket. Another @<element>[<value>] is an operating value
/// of the element, for which value(name of the element, value) gives the text,
/// if any. What names no element stays as it is.
template <class Use, class Value>
std::string map_currents(const std::string& text, const Scopes& scopes, const Use& use, const Value& value) {
    static const std::regex current(
        R"(([iI])([A-Za-z]{0,2})\(\s*([^(),\s'"{}]+)\s*(?:,\s*([^(),\s'"{}]+)\s*)?\)|@([^@\[\]\s(),]+)\[([A-Za-z]+)\])");
    std::string out;
    auto rest = text.begin();
    for (std::sregex_iterator match(text.begin(), text.end(), current), end; match != end; ++match) {
        const auto& m = *match;
        const auto begin = text.begin() + m.position();
        const auto follows = [&] {
            if (begin == text.begin()) return false;
            const auto before = static_cast<unsigned char>(*(begin - 1));
            return std::isalnum(before) || before == '_';
        };
        std::string head = "i", element, terminal;
        if (m[5].matched) {
            const std::string parameter = util::to_upper_copy(m[6].str());
            element = m[5].str();
            if (parameter[0] != 'I' || parameter.size() > 2) {
                const auto [found, written] = find_element(scopes, element);
                const auto name = found ? value(written, m[6].str()) : std::optional<std::string>();
                if (!name) continue;
                out.append(rest, begin);
                out += util::equals_icase(*name, m[0].str()) ? m[0].str() : *name;
                rest = begin + m.length();
                continue;
            }
            // The one current of a diode has the name id
            const char type = static_cast<char>(std::toupper(static_cast<unsigned char>(element[0])));
            terminal = type == 'D' && parameter == "ID" ? "" : parameter.substr(1);
        } else {
            if (follows()) continue;
            std::string kind = util::to_upper_copy(m[2].str());
            head = m[1].str();
            element = m[3].str();
            terminal = m[4].str();
            if (kind.empty() || kind == "R" || kind == "I" || kind == "M" || kind == "P" || kind == "DB") {
                head += m[2].str();
            } else if (kind.size() == 1 && terminal.empty()) {
                if (kind != "X") terminal = kind;
            } else {
                continue;
            }
        }
        auto found = find_terminal(scopes, element, terminal);
        const auto colon = element.rfind(':');
        bool whole = terminal.empty();
        if (!found && whole && colon != std::string::npos) {
            whole = false;
            found = find_terminal(scopes, element.substr(0, colon), element.substr(colon + 1));
        }
        if (!found) continue;
        // A current that has its label already stays in the letters of its line
        if (util::equals_icase(element, found->label)) found->label = element;
        out.append(rest, begin);
        out += use(*found, whole, head);
        rest = begin + m.length();
    }
    out.append(rest, text.end());
    return out;
}

/// Writes v1#branch, ngspice's name of the current of V1, as i(v1), also behind
/// the name of a plot, tran1.v1#branch. What names no element stays as it is.
std::string branch_names_as_currents(const std::string& text, const Scopes& scopes) {
    static const std::regex branch(R"(([A-Za-z_][^\s#()\[\]{},'"=+*/^-]*)#[bB][rR][aA][nN][cC][hH]\b)");
    std::string out;
    auto rest = text.begin();
    for (std::sregex_iterator match(text.begin(), text.end(), branch), end; match != end; ++match) {
        std::string plot, name = (*match)[1].str();
        if (const auto dot = name.find('.'); !find_element(scopes, name).first && dot != std::string::npos) {
            plot = name.substr(0, dot + 1);
            name.erase(0, dot + 1);
        }
        if (!find_element(scopes, name).first) continue;
        out.append(rest, text.begin() + match->position());
        out += plot + "i(" + name + ")";
        rest = text.begin() + match->position() + match->length();
    }
    out.append(rest, text.end());
    return out;
}

bool names_outputs(const std::string& word, bool in_control) {
    static const std::set<std::string> directives = {
        ".PRINT", ".SAVE", ".MEAS", ".MEASURE", ".FOUR", ".FOURIER", ".TF", ".SENS", ".SENSITIVITY", ".WCASE",
        ".OPTIMIZE", ".MC", ".MONTECARLO"};
    static const std::set<std::string> commands = {"PRINT", "WRDATA", "WRITE", "MEAS", "MEASURE", "TF", "SENS", "LET", "IF", "WHILE",
                                                   "DOWHILE", "ALTER", "SAVE", "LINEARIZE", "FFT", "PSD", "SPEC", "FOURIER", "SETSCALE", "SETTYPE"};
    return in_control ? commands.contains(word) : directives.contains(word);
}

}  // namespace

std::string read_output_probes(const std::string& content, SimulationConfig& config) {
    const Scopes scopes = read_scopes(content);
    const auto probe = [&](const Terminal& terminal) {
        if (!terminal.own_current) config.output_probes[terminal.element].try_emplace(terminal.index, terminal.label);
    };
    const auto device_value = [&](const std::string& element, std::string value) -> std::optional<std::string> {
        std::ranges::transform(value, value.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        const std::string signal = "@" + element + "[" + value + "]";
        auto& values = config.device_values;
        if (!std::ranges::contains(values, signal, &SimulationConfig::DeviceValue::signal)) {
            values.push_back({signal, element, value});
        }
        return signal;
    };
    // Without a terminal every one of the element, as in ngspice-47
    const auto all_of = [&](const std::string& path) {
        std::string signals;
        const Element& element = *find_element(scopes, path).first;
        const bool transistor = element.letter == 'M' || element.letter == 'Q';
        const std::size_t last = element.terminals == 2 ? 1 : transistor && !element.fourth ? 3 : SIZE_MAX;
        for (std::size_t k = 1; k <= last; ++k) {
            const auto terminal = find_terminal(scopes, path, std::to_string(k));
            if (!terminal) break;
            probe(*terminal);
            signals += " i(" + terminal->label + ")";
        }
        return signals;
    };
    bool save_currents = false;
    std::vector<std::string> lines;
    std::istringstream input(content);
    for (std::string line; std::getline(input, line);) lines.push_back(line);
    for_each_line(content, [&](const std::string& line, std::size_t number, bool in_control) {
        const std::string word = util::to_upper_copy(line.substr(0, line.find_first_of(" \t")));
        if (names_outputs(word, in_control)) {
            // alter @m1[w]=2*@m1[gm][0]: the target is no output
            const auto target = word == "ALTER" ? std::min(line.find('='), line.size()) : 0;
            lines[number - 1] = line.substr(0, target) +
                map_currents(branch_names_as_currents(line.substr(target), scopes), scopes, [&](const Terminal& terminal, bool, const std::string& head) {
                    probe(terminal);
                    return head + "(" + terminal.label + ")";
                }, device_value);
        } else if (word == ".PROBE" && !in_control) {
            std::string changed = map_currents(line, scopes, [&](const Terminal& terminal, bool whole, const std::string&) {
                if (whole) return all_of(terminal.element);
                probe(terminal);
                return "i(" + terminal.label + ")";
            }, [](const std::string&, const std::string&) { return std::optional<std::string>(); });
            const auto tokens = util::split_netlist_line(changed);
            if (std::ranges::any_of(tokens, [](const auto& t) { return util::equals_icase(t, "alli"); })) {
                changed = tokens[0];
                for (const auto& token : tokens | std::views::drop(1)) {
                    if (!util::equals_icase(token, "alli")) changed += " " + token;
                }
                if (const auto top = scopes.find(""); top != scopes.end()) {
                    for (const auto& [name, element] : top->second.elements) changed += all_of(name);
                }
            }
            lines[number - 1] = changed;
        } else if ((word == ".OPTION" || word == ".OPTIONS") && !in_control) {
            for (const auto& token : util::split_netlist_line(line)) {
                const OptionText option = split_option(token);
                if (saves_currents(option.name)) save_currents = !is_off(option);
            }
        }
    });
    if (save_currents) {
        config.output.save_currents = true;
        std::set<std::string> open;
        for_each_element(scopes, "", "", open, all_of);
    }
    std::string out;
    out.reserve(content.size());
    for (const auto& line : lines) out += line + "\n";
    return out;
}

void read_current_probes(const std::string& content, SimulationConfig& config) {
    for (const auto& [scope_name, here] : read_scopes(content)) {
        std::size_t count = 0;
        for (const auto& read : here.read) {
            const auto element = here.elements.find(read);
            if (element == here.elements.end() || element->second.letter == 'K' || element->second.own_current) continue;
            auto& probes = config.current_probes[scope_name];
            if (!probes.contains(read)) probes.emplace(read, count++);
        }
    }
}

std::optional<std::vector<std::string>> apply_current_probe(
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

/// The terminals of an element line that carry a current
static std::size_t terminals_of_line(const std::vector<std::string>& tokens, const SimulationConfig& config) {
    const char letter = static_cast<char>(std::toupper(static_cast<unsigned char>(tokens[0][0])));
    switch (letter) {
        case 'Q': return tokens.size() < 5 ? 0 : std::min<std::size_t>(bjt_model_index(tokens, config) - 1, 4);
        case 'M': return tokens.size() < 5 ? 0 : std::min<std::size_t>(mosfet_model_index(tokens, config) - 1, 4);
        case 'X': return circuit::split_instance_line(tokens).nodes.size();
        default: return most_terminals(tokens, letter);
    }
}

void add_probe_signals(const circuit::CircuitGraph& circuit, SimulationConfig& config) {
    std::set<std::string> known;
    for (const auto& [element, terminals] : config.output_probes) {
        for (const auto& [index, label] : terminals) known.insert(util::to_upper_copy(label));
    }
    for (const auto& signal : config.output.probe_signals) {
        const auto open = signal.find('(');
        const std::string name = signal.substr(open + 1, signal.size() - open - 2);
        // A subcircuit's elements are not in the circuit yet
        const bool found = std::toupper(static_cast<unsigned char>(signal[0])) == 'V' ||
                           circuit.current_branch(name) || name.find('.') != std::string::npos;
        if (!found && !known.contains(util::to_upper_copy(name))) {
            spdlog::warn(".PROBE {}: no such element or terminal; left out", signal);
        } else if (found && !config.output.saved_signals.empty()) {
            config.output.saved_signals.push_back(signal);
        }
    }
}

std::vector<OutputProbe> apply_output_probes(std::vector<std::string>& tokens, const std::string& element, bool probed,
                                             const SimulationConfig& config) {
    std::vector<OutputProbe> lines;
    const auto wanted = config.output_probes.find(util::to_upper_copy(element));
    if (wanted == config.output_probes.end()) return lines;
    const auto letters = terminal_letters(static_cast<char>(std::toupper(static_cast<unsigned char>(tokens[0][0]))));
    std::size_t terminals = terminals_of_line(tokens, config);
    if (terminals == 4 && is_power_mosfet_line(tokens, config)) {
        // The fourth node is the source again (parse_power_mosfet), or a temperature
        terminals = 3;
        if (tokens[4] == tokens[3]) tokens.erase(tokens.begin() + 4);
    }
    for (const auto& [index, label] : wanted->second) {
        if (index > terminals || index >= tokens.size()) continue;
        if (index == 1 && probed) {
            lines.push_back({{"v_" + tokens[0]}, label});
            continue;
        }
        const std::string terminal = letters.empty() ? std::to_string(index) : std::string(1, letters[index - 1]);
        const std::string node = tokens[index];
        tokens[index] = tokens[0] + "#i" + terminal;
        lines.push_back({{index == 1 ? "v_" + tokens[0] : "v_" + tokens[0] + "_" + terminal, node, tokens[index], "0"}, label});
    }
    return lines;
}

}  // namespace kirimaspice::parser
