// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/parser/current_probes.cpp
#include "current_probes.hpp"

#include "elements.hpp"

#include "kirimaspice/circuit/behavioral_lines.hpp"
#include "kirimaspice/util/string_utils.hpp"

#include <cctype>
#include <set>
#include <sstream>

namespace kirimaspice::parser {

void read_current_probes(const std::string& content, SimulationConfig& config) {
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

}  // namespace kirimaspice::parser
