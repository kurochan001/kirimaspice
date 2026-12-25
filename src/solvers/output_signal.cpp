// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/solvers/output_signal.cpp
#include "kirimaspice/solvers/output_signal.hpp"

#include <fmt/format.h>

#include <cctype>
#include <stdexcept>

#include "kirimaspice/util/expression_names.hpp"
#include "kirimaspice/util/partial_derivative.hpp"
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

WaveformExpression::WaveformExpression(const std::string& text, const circuit::CircuitGraph& circuit,
                                       const std::map<std::string, Real>& parameters,
                                       const std::map<std::string, std::string>& functions)
    : expression_(util::substitute_parameter_names(text, parameters), functions, parameters) {
    if (expression_.reads_temperature()) throw std::runtime_error("it cannot read TEMPER");
    if (expression_.reads_frequency()) throw std::runtime_error("it cannot read HERTZ");
    if (!expression_.rates().empty()) throw std::runtime_error("it cannot take ddt()");
    for (std::size_t i = 0; i < expression_.nodes().size(); ++i) {
        const auto& name = expression_.nodes()[i];
        if (!circuit.has_node(name)) throw std::runtime_error(fmt::format("the analysis has no signal v({})", name));
        OutputSignal voltage;
        voltage.first = circuit.get_node_id(name);
        if (voltage.first == NODE_GND) continue;  // ground is constant, including in AC
        inputs_.push_back({&expression_.voltages()[i], voltage});
    }
    for (std::size_t i = 0; i < expression_.sources().size(); ++i) {
        const auto& name = expression_.sources()[i];
        const auto branch = circuit.current_branch(name);
        if (!branch) throw std::runtime_error(fmt::format("the analysis has no branch current i({})", name));
        OutputSignal current;
        current.current = true;
        current.branch = *branch;
        inputs_.push_back({&expression_.currents()[i], current});
    }
}

Real WaveformExpression::value_of(const DenseVector& node_voltages, const DenseVector& branch_currents, Real time) {
    for (const auto& input : inputs_) *input.value = input.signal.value_of(node_voltages, branch_currents);
    return expression_.evaluate(time);
}

void WaveformExpression::linearize(const DenseVector& operating_point, std::size_t nodes) {
    if (operating_point.empty()) throw std::runtime_error("missing AC operating point");
    for (const auto& input : inputs_) *input.value = input.signal.value_in(operating_point, nodes);
    if (!std::isfinite(expression_.evaluate(0.0))) throw std::runtime_error("non-finite value at the AC operating point");
    slopes_.clear();
    for (const auto& input : inputs_) {
        const Real slope = util::partial_derivative(*input.value, input.signal.current ? 1e-3 : 1.0,
                                                    [&] { return expression_.evaluate(0.0); });
        if (!std::isfinite(slope)) throw std::runtime_error("non-finite small-signal derivative");
        slopes_.push_back(slope);
    }
}

}  // namespace kirimaspice::solvers
