// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/solvers/output_signal.cpp
#include "kirimaspice/solvers/output_signal.hpp"

#include <cctype>

#include "kirimaspice/util/string_utils.hpp"

namespace kirimaspice::solvers {

std::optional<std::string> ac_part_of(const std::string& kind) {
    if (kind.empty()) {
        return std::nullopt;
    }
    std::string part = kind.substr(1);
    for (char& ch : part) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    if (part.empty() || part == "r" || part == "i" || part == "m" || part == "p" || part == "db") {
        return part;
    }
    return std::nullopt;
}

static std::optional<OutputSignal> resolve_signal(const circuit::CircuitGraph& circuit,
                                                  const std::string& signal, bool waveform) {
    const auto open = signal.find('(');
    if (open == std::string::npos || signal.back() != ')') {
        return std::nullopt;
    }
    const std::string kind = signal.substr(0, open);
    const std::string inside = signal.substr(open + 1, signal.size() - open - 2);
    if (util::equals_icase(kind, "i")) {
        std::string name = inside;
        util::trim_inplace(name);
        const auto branch = circuit.current_branch(name);
        if (!branch) return std::nullopt;
        OutputSignal output;
        output.current = true;
        output.branch = *branch;
        return output;
    }
    if (!util::equals_icase(kind, "v")) {
        return std::nullopt;
    }
    const auto comma = inside.find(',');
    auto node = [&](std::string name) -> std::optional<NodeId> {
        util::trim_inplace(name);
        if (name.empty() || !circuit.has_node(name)) {
            return std::nullopt;
        }
        return circuit.get_node_id(name);
    };
    const auto first = node(inside.substr(0, comma));
    if (!first) {
        return std::nullopt;
    }
    OutputSignal output;
    output.first = *first;
    if (comma == std::string::npos) {
        if (!waveform && *first == NODE_GND) {
            return std::nullopt;
        }
        return output;
    }
    const auto second = node(inside.substr(comma + 1));
    if (!second) {
        return std::nullopt;
    }
    output.second = *second;
    return output;
}

std::optional<OutputSignal> output_signal(const circuit::CircuitGraph& circuit, const std::string& signal) {
    return resolve_signal(circuit, signal, false);
}

std::optional<OutputSignal> waveform_signal(const circuit::CircuitGraph& circuit, const std::string& signal) {
    return resolve_signal(circuit, signal, true);
}

}  // namespace kirimaspice::solvers
