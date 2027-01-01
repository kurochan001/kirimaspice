// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/solvers/output_signal.cpp
#include "kirimaspice/solvers/output_signal.hpp"
#include "kirimaspice/util/ascii.hpp"
#include "kirimaspice/util/ascii_regex.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <charconv>
#include <regex>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <utility>

#include "kirimaspice/util/expression_names.hpp"
#include "kirimaspice/util/expression_operators.hpp"
#include "kirimaspice/util/partial_derivative.hpp"
#include "kirimaspice/util/string_utils.hpp"

namespace kirimaspice::solvers {

std::optional<std::string> ac_part_of(const std::string& kind) {
    if (kind.empty()) {
        return std::nullopt;
    }
    std::string part = kind.substr(1);
    for (char& ch : part) {
        ch = util::to_lower(ch);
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
    if (const auto value = device_value_signal(circuit, signal)) return value;
    return resolve_signal(circuit, signal, true);
}

std::optional<OutputSignal> device_value_signal(const circuit::CircuitGraph& circuit, const std::string& signal) {
    // ngspice writes a voltage of a device as v(@m1[vth]) too
    const auto at = signal.find('@');
    const bool in_brackets = at == 2 && signal[1] == '(' && signal.back() == ')';
    if (at != 0 && !in_brackets) return std::nullopt;
    const auto place = circuit.device_value(in_brackets ? signal.substr(2, signal.size() - 3) : signal);
    if (!place) return std::nullopt;
    OutputSignal output;
    output.device_value = place;
    return output;
}

std::vector<std::string> every_signal(const circuit::CircuitGraph& circuit) {
    std::vector<std::string> names;
    const auto probes = circuit.probe_nodes();
    for (const auto& node : circuit.get_node_names()) {
        if (node != NODE_GND_NAME && !probes.contains(node)) names.push_back("v(" + node + ")");
    }
    for (const auto& branch : circuit.branch_names()) names.push_back("i(" + branch + ")");
    return names;
}

// No line of a netlist gives a node or a device such a name
static constexpr std::string_view kComputedNode = "@#";

std::string computed_waveform_name(std::size_t k) { return fmt::format("v({}{})", kComputedNode, k); }

// By the node in v(<node>)
static std::shared_ptr<const ComputedWaveform> computed_at_node(const ComputedWaveforms& waveforms, std::string_view node) {
    if (!node.starts_with(kComputedNode)) return nullptr;
    std::size_t k = 0;
    const auto digits = node.substr(kComputedNode.size());
    const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), k);
    return error == std::errc{} && end == digits.data() + digits.size() && k < waveforms.size() ? waveforms[k] : nullptr;
}

std::shared_ptr<const ComputedWaveform> computed_waveform(const ComputedWaveforms& waveforms, const std::string& signal) {
    if (signal.size() < 4 || (signal[0] != 'v' && signal[0] != 'V') || signal[1] != '(' || signal.back() != ')') return nullptr;
    return computed_at_node(waveforms, std::string_view(signal).substr(2, signal.size() - 3));
}

/// `text` with each @<device>[<value>] as v(@<device>[<value>]), so that the
/// expression reads it as it reads the voltage of a node
static std::string with_device_values(const std::string& text) {
    // v( and ) are taken together or not at all: in abs(@d1[gd]) the bracket is that of abs
    static const std::regex value = util::ascii_regex(R"(\b[vViI]\(\s*(@[^@\[\]\s(),]+\[[A-Za-z]+\])\s*\)|(@[^@\[\]\s(),]+\[[A-Za-z]+\]))");
    return std::regex_replace(text, value, "v($1$2)");
}

WaveformExpression::WaveformExpression(const std::string& text, const circuit::CircuitGraph& circuit,
                                       const std::map<std::string, Real>& parameters,
                                       const std::map<std::string, std::string>& functions,
                                       const ComputedWaveforms& waveforms)
    : text_(with_device_values(text)), own_(parameters), functions_(functions) {
    expression_.emplace(util::substitute_parameter_names(text_, own_), functions_, own_);
    if (expression_->reads_temperature()) throw std::runtime_error("it cannot read TEMPER");
    if (expression_->reads_frequency()) throw std::runtime_error("it cannot read HERTZ");
    if (!expression_->time_calls().empty()) throw std::runtime_error("it cannot take ddt(), sdt(), idt(), idtmod() or delay()");
    for (const auto& name : expression_->nodes()) {
        computed_.push_back(computed_at_node(waveforms, name));
        if (computed_.back()) {
            nodes_.emplace_back();
            continue;
        }
        if (name.starts_with('@')) {
            const auto value = device_value_signal(circuit, name);
            if (!value) throw std::runtime_error(fmt::format("the circuit has no value {}", name));
            nodes_.push_back(*value);
            continue;
        }
        if (!circuit.has_node(name)) throw std::runtime_error(fmt::format("the analysis has no signal v({})", name));
        nodes_.emplace_back().first = circuit.get_node_id(name);
    }
    for (const auto& name : expression_->sources()) {
        const auto branch = circuit.current_branch(name);
        if (!branch) throw std::runtime_error(fmt::format("the analysis has no branch current i({})", name));
        OutputSignal& current = sources_.emplace_back();
        current.current = true;
        current.branch = *branch;
    }
    bind();
}

void WaveformExpression::bind() {
    inputs_.clear();
    for (std::size_t i = 0; i < nodes_.size(); ++i) {
        // Ground is constant, including in AC
        const bool ground = !computed_[i] && !nodes_[i].device_value && nodes_[i].first == NODE_GND;
        if (!ground) inputs_.push_back({&expression_->voltages()[i], nodes_[i], computed_[i]});
    }
    for (std::size_t i = 0; i < sources_.size(); ++i) inputs_.push_back({&expression_->currents()[i], sources_[i]});
}

void WaveformExpression::read_parameters(const std::shared_ptr<const Parameters>& parameters) {
    if (parameters == parameters_) return;
    parameters_ = parameters;
    const Parameters& values = parameters ? *parameters : own_;
    expression_.emplace(util::substitute_parameter_names(text_, values), functions_, values);
    bind();
}

Real WaveformExpression::value_of_waveforms(std::size_t place) {
    for (const auto& input : inputs_) {
        if (!input.computed) throw std::runtime_error("it names a signal of another analysis");
        *input.value = input.computed->values.at(place).real();
    }
    return expression_->evaluate(0.0);
}

void WaveformExpression::linearize(const DenseVector& operating_point, std::size_t nodes) {
    if (operating_point.empty()) throw std::runtime_error("missing AC operating point");
    if (std::ranges::any_of(inputs_, [](const auto& input) { return input.signal.device_value.has_value(); })) {
        throw std::runtime_error("the operating values of devices have no small-signal response");
    }
    for (const auto& input : inputs_) *input.value = input.signal.value_in(operating_point, nodes);
    if (!std::isfinite(expression_->evaluate(0.0))) throw std::runtime_error("non-finite value at the AC operating point");
    slopes_.clear();
    for (const auto& input : inputs_) {
        const Real slope = util::partial_derivative(*input.value, input.signal.current ? 1e-3 : 1.0,
                                                    [&] { return expression_->evaluate(0.0); });
        if (!std::isfinite(slope)) throw std::runtime_error("non-finite small-signal derivative");
        slopes_.push_back(slope);
    }
}

AnalysisSignal read_analysis_signal(const std::string& analysis, const std::string& signal,
                                    const circuit::CircuitGraph& circuit, const SimulationConfig& config,
                                    const DenseVector* operating_point, const ComputedWaveforms& waveforms) {
    if (auto computed = computed_waveform(waveforms, signal)) {
        return {computed->title, {}, computed->complex ? "" : "r", computed->title, nullptr, std::move(computed)};
    }
    const bool small_signal = analysis == "AC" || analysis == "DISTO";
    const auto expression = [&](const std::string& text) {
        if (analysis == "DISTO") throw std::runtime_error("the distortion of an expression is not computed");
        AnalysisSignal column{signal, {}, "", signal};
        column.expression =
            std::make_shared<WaveformExpression>(text, circuit, config.global_params, config.global_funcs, waveforms);
        if (operating_point) column.expression->linearize(*operating_point, circuit.num_nodes() - 1);
        return column;
    };
    if (const auto text = util::par_expression(signal)) return expression(*text);
    const auto open = signal.find('(');
    std::string part;
    std::string base = signal;
    if (small_signal && open != std::string::npos && open > 1) {
        if (const auto named = ac_part_of(signal.substr(0, open))) {
            part = *named;
            base = signal.substr(0, 1) + signal.substr(open);
        }
    }
    const auto output = waveform_signal(circuit, base);
    if (output && output->device_value && small_signal) {
        throw std::runtime_error("an operating value has no small-signal response");
    }
    if (output) return {signal, *output, part, base};
    // v(a)-v(b), with powers in a row from the right, as ngspice-47 has them
    // here and not in par('...'). In AC ngspice computes with the complex
    // values, and par('...') is the response of the expression: they agree for
    // sums only, so that the short form is not taken there.
    if (signal.find_first_of("+-*/^") != std::string::npos) {
        if (!small_signal) return expression(util::PowersFromTheRight::bracketed(signal));
        if (analysis == "AC") throw std::runtime_error("in AC an expression of signals stands in par('...')");
    }
    throw std::runtime_error("no such node, element or value");
}

}  // namespace kirimaspice::solvers
