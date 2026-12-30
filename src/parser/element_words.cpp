// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/parser/element_words.cpp
#include "element_words.hpp"

#include "elements.hpp"
#include "kirimaspice/circuit/behavioral_lines.hpp"
#include "kirimaspice/circuit/subcircuit.hpp"
#include "semiconductors.hpp"

#include <fmt/format.h>
#include <fmt/ranges.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <utility>

namespace kirimaspice::parser {

std::span<const std::string_view> terminal_names(char letter) {
    static constexpr std::array<std::string_view, 2> two = {"+", "-"}, diode = {"a", "k"};
    static constexpr std::array<std::string_view, 3> triac = {"mt2", "mt1", "g"};
    static constexpr std::array<std::string_view, 4> controlled = {"+", "-", "c+", "c-"}, field_effect = {"d", "g", "s", "b"},
                                                     bipolar = {"c", "b", "e", "s"}, line = {"1+", "1-", "2+", "2-"};
    switch (letter) {
        case 'A': case 'K': case 'N': case 'X': return {};
        case 'D': return diode;
        case 'M': case 'J': case 'Z': return field_effect;
        case 'Q': return bipolar;
        case 'E': case 'G': case 'S': return controlled;
        case 'T': case 'O': return line;
        case 'Y': return triac;
        default: return two;
    }
}

std::string ElementWords::terminal(std::size_t k) const {
    if (type == 'A') return fmt::format("{}{}", k < nodes.size() / 2 ? "in" : "out", k % (nodes.size() / 2) + 1);
    if (poly && k > 1) return fmt::format("{}{}", k % 2 ? "c-" : "c+", k / 2);
    // A power MOSFET with the nodes of its temperatures, and an SCR
    static constexpr std::array<std::string_view, 5> heated = {"d", "g", "s", "tj", "tc"};
    static constexpr std::array<std::string_view, 3> thyristor = {"a", "k", "g"};
    const std::span<const std::string_view> names = type == 'M' && nodes.size() == 5 ? heated
        : type == 'S' && nodes.size() == 3 ? thyristor : terminal_names(type);
    if (k < names.size()) return std::string(names[k]);
    return type == 'D' ? "tj" : std::to_string(k + 1);
}

// The module is the last positional word. The remaining fields are settings.
std::size_t osdi_module_index(const std::vector<std::string>& tokens, std::size_t line_number) {
    std::size_t i = 1;
    while (i < tokens.size() && tokens[i].find('=') == std::string::npos) ++i;
    if (i < 3) throw ParseError("An OSDI element needs terminals and a module", line_number);
    for (std::size_t k = i; k < tokens.size(); ++k) {
        const auto eq = tokens[k].find('=');
        if (eq == std::string::npos || !eq || eq + 1 == tokens[k].size()) {
            throw ParseError("Expected an OSDI parameter=value", line_number);
        }
    }
    return i - 1;
}

ElementWords element_words(std::vector<std::string> tokens, const SimulationConfig& config, std::size_t line_number) {
    ElementWords words;
    const char type = static_cast<char>(std::toupper(static_cast<unsigned char>(tokens[0][0])));
    words.type = type;
    words.tokens = std::move(tokens);
    const auto add = [&](std::vector<std::size_t>& to, std::size_t first, std::size_t last) {
        for (std::size_t k = first; k <= last && k < words.tokens.size(); ++k) to.push_back(k);
    };
    const auto nodes = [&](std::size_t first, std::size_t last) { add(words.nodes, first, last); };
    const auto elements = [&](std::size_t first, std::size_t last) { add(words.elements, first, last); };
    // A model stands behind the nodes; a word with '=' there is a parameter
    const auto model = [&](std::size_t k) {
        if (k < words.tokens.size() && words.tokens[k].find('=') == std::string::npos) words.model = k;
    };
    if (circuit::behavioral_form(words.tokens, type)) {
        words.expression = true;
        nodes(1, 2);
        return words;
    }
    switch (type) {
        case 'N': {
            words.model = osdi_module_index(words.tokens, line_number);
            nodes(1, words.model - 1);
            break;
        }
        case 'A': {
            const auto pins = bridge_pins(words.tokens, line_number);
            std::string card = std::move(words.tokens.back());
            words.tokens.resize(1);
            for (const auto& group : pins) {
                words.tokens.emplace_back("[");
                for (const auto& pin : group) {
                    words.nodes.push_back(words.tokens.size());
                    words.tokens.push_back(pin);
                }
                words.tokens.emplace_back("]");
            }
            words.model = words.tokens.size();
            words.tokens.push_back(std::move(card));
            break;
        }
        case 'R': case 'C': case 'L': case 'V': case 'I': case 'B':
            nodes(1, 2);
            break;
        case 'D':
            words.model = diode_model_index(words.tokens, config);
            nodes(1, words.model - 1);
            break;
        case 'E': case 'G': case 'F': case 'H':
            if (auto form = read_poly_form(words.tokens, type, line_number)) {
                words.poly = true;
                words.tokens = std::move(form->tokens);
                nodes(1, 2);
                add(type == 'E' || type == 'G' ? words.nodes : words.elements, 4, form->first_coefficient - 1);
            } else if (type == 'E' || type == 'G') {
                nodes(1, 4);
            } else {
                nodes(1, 2);
                elements(3, 3);
            }
            break;
        case 'T':
            nodes(1, 4);
            break;
        case 'O':
            nodes(1, 4);
            model(5);
            break;
        case 'W':
            nodes(1, 2);
            elements(3, 3);
            model(4);
            break;
        case 'S': {
            const std::size_t last = is_switch_line(words.tokens) ? 4 : 3;
            nodes(1, last);
            model(last + 1);
            break;
        }
        case 'K':
            // The inductors, two or more, before the coefficient
            for (std::size_t k = 1; k < words.tokens.size() && element_letter(words.tokens[k]) == 'L'; ++k) elements(k, k);
            break;
        case 'Q':
            words.model = bjt_model_index(words.tokens, config);
            nodes(1, words.model - 1);
            break;
        case 'Z': case 'Y': case 'J':
            nodes(1, 3);
            model(4);
            break;
        case 'M':
            if (words.tokens.size() < 5) {
                throw ParseError(fmt::format("Invalid MOSFET line in a subcircuit: '{}'",
                                             fmt::join(words.tokens, " ")), line_number);
            }
            words.model = mosfet_model_index(words.tokens, config);
            nodes(1, words.model - 1);
            break;
        case 'X': {
            const auto parts = circuit::split_instance_line(words.tokens);
            nodes(1, parts.nodes.size());
            if (!parts.type.empty()) words.model = parts.nodes.size() + 1;
            break;
        }
        default:
            throw unknown_element_letter(type, words.tokens[0], line_number);
    }
    if (words.model >= words.tokens.size()) words.model = 0;
    return words;
}

} // namespace kirimaspice::parser
