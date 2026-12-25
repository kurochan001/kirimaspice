// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "kirimaspice/circuit/signal_expression.hpp"

#include "kirimaspice/util/expression_constants.hpp"
#include "kirimaspice/util/expression_functions.hpp"
#include "kirimaspice/util/string_utils.hpp"

#include <exprtk.hpp>
#include <fmt/format.h>

#include <algorithm>
#include <cctype>
#include <stdexcept>

namespace kirimaspice::circuit {
namespace {

// The ExprTk variable of the k-th node that a B source expression names. A
// number, not the node's name: node names may hold any character, where
// ExprTk names may not.
static std::string node_voltage_variable(std::size_t k) {
    return "node_voltage_" + std::to_string(k);
}

// The ExprTk variable of the k-th source whose current a B source expression
// reads, I(name)
static std::string source_current_variable(std::size_t k) {
    return "source_current_" + std::to_string(k);
}

// The ExprTk variable of the value of the k-th ddt()
static std::string rate_variable(std::size_t k) {
    return "time_derivative_" + std::to_string(k);
}

// Put the variable of its value in the place of each ddt(<x>), and add <x>,
// treated alike, to `arguments`: one inside another comes before it
static std::string take_time_derivatives(std::string expression, std::vector<std::string>& arguments) {
    std::size_t at = 0;
    while (const auto call = util::find_function_call(expression, "ddt", at)) {
        if (call->end == std::string::npos) throw std::runtime_error("ddt( has no closing bracket");
        arguments.push_back(take_time_derivatives(
            expression.substr(call->open + 1, call->end - call->open - 1), arguments));
        const std::string variable = rate_variable(arguments.size() - 1);
        expression.replace(call->begin, call->end + 1 - call->begin, variable);
        at = call->begin + variable.size();
    }
    return expression;
}

// Rewrite each V(node) of a B source expression, with V in either case, as
// the variable of its node, each V(n1,n2) as the difference of the
// variables of its two nodes, as SPICE reads it, and each I(name) as the
// variable of that source's current; list the distinct nodes and sources
// named in the order of the variables. This is the only place that reads
// node and source references in B expressions.
static std::string rewrite_node_voltages(const std::string& expression,
                                         std::vector<std::string>& nodes,
                                         std::vector<std::string>& sources) {
    std::string out;
    out.reserve(expression.size());
    std::size_t i = 0;
    while (i < expression.size()) {
        const char c = expression[i];
        const bool starts_name = i == 0 ||
            !(std::isalnum(static_cast<unsigned char>(expression[i - 1])) || expression[i - 1] == '_');
        if ((c == 'I' || c == 'i') && starts_name && i + 1 < expression.size() &&
            expression[i + 1] == '(') {
            const std::size_t close = expression.find(')', i + 2);
            std::string source = close == std::string::npos ? std::string()
                                                            : expression.substr(i + 2, close - i - 2);
            source.erase(0, source.find_first_not_of(" \t"));
            source.erase(source.find_last_not_of(" \t") + 1);
            if (!source.empty() && source.find(',') == std::string::npos) {
                // Element names are compared without case, as SPICE does
                auto it = std::find_if(sources.begin(), sources.end(), [&](const std::string& known) {
                    return util::equals_icase(known, source);
                });
                if (it == sources.end()) {
                    it = sources.insert(sources.end(), source);
                }
                out += source_current_variable(static_cast<std::size_t>(it - sources.begin()));
                i = close + 1;
                continue;
            }
        }
        if ((c == 'V' || c == 'v') && starts_name && i + 1 < expression.size() &&
            expression[i + 1] == '(') {
            const std::size_t close = expression.find(')', i + 2);
            if (close != std::string::npos) {
                auto trimmed = [](std::string name) {
                    name.erase(0, name.find_first_not_of(" \t"));
                    name.erase(name.find_last_not_of(" \t") + 1);
                    return name;
                };
                auto variable_of = [&](const std::string& node) {
                    auto it = std::find(nodes.begin(), nodes.end(), node);
                    if (it == nodes.end()) {
                        it = nodes.insert(nodes.end(), node);
                    }
                    return node_voltage_variable(static_cast<std::size_t>(it - nodes.begin()));
                };
                const std::string inside = expression.substr(i + 2, close - i - 2);
                const std::size_t comma = inside.find(',');
                if (comma == std::string::npos) {
                    const std::string node = trimmed(inside);
                    if (!node.empty()) {
                        out += variable_of(node);
                        i = close + 1;
                        continue;
                    }
                } else {
                    const std::string first = trimmed(inside.substr(0, comma));
                    const std::string second = trimmed(inside.substr(comma + 1));
                    if (!first.empty() && !second.empty()) {
                        out += "(" + variable_of(first) + " - " + variable_of(second) + ")";
                        i = close + 1;
                        continue;
                    }
                }
            }
        }
        out += c;
        ++i;
    }
    return out;
}

} // namespace

struct SignalExpression::Impl {
    Real time = 0.0;
    Real temperature = 27.0;
    Real hertz = 0.0;
    util::ExpressionFunctions functions;
    exprtk::symbol_table<Real> symbol_table;
    exprtk::expression<Real> expr;
    std::vector<exprtk::expression<Real>> differentiated;  ///< the arguments of ddt()
};

SignalExpression::SignalExpression(const std::string& expression,
                                   const std::map<std::string, std::string>& functions,
                                   const std::map<std::string, Real>& parameters)
    : impl_(std::make_unique<Impl>()) {
    const auto processed_expr = rewrite_node_voltages(expression, nodes_, sources_);
    voltages_.resize(nodes_.size());
    currents_.resize(sources_.size());
    std::vector<std::string> arguments;
    const bool own_ddt = std::any_of(functions.begin(), functions.end(),
                                     [](const auto& own) { return util::equals_icase(own.first, "ddt"); });
    const auto without_ddt = own_ddt ? processed_expr : take_time_derivatives(processed_expr, arguments);
    rates_.resize(arguments.size());
    impl_->functions = util::ExpressionFunctions(functions, parameters, nullptr, util::SpiceFunctions::Use::ANALYSIS);
    impl_->symbol_table.add_variable("TIME", impl_->time);
    impl_->symbol_table.add_variable("TEMPER", impl_->temperature);
    impl_->symbol_table.add_variable("HERTZ", impl_->hertz);
    (void)util::substitute_names(processed_expr, [&](const std::string& name) {
        reads_temperature_ = reads_temperature_ || util::equals_icase(name, "TEMPER");
        reads_frequency_ = reads_frequency_ || util::equals_icase(name, "HERTZ");
        return std::optional<std::string>();
    });
    impl_->symbol_table.add_constants();
    for (const auto& constant : util::kExpressionConstants) {
        impl_->symbol_table.add_constant(constant.name, constant.value);
    }
    impl_->functions.add_to(impl_->symbol_table);
    for (std::size_t i = 0; i < nodes_.size(); ++i) {
        impl_->symbol_table.add_variable(node_voltage_variable(i), voltages_[i]);
    }
    for (std::size_t i = 0; i < sources_.size(); ++i) {
        impl_->symbol_table.add_variable(source_current_variable(i), currents_[i]);
    }
    for (std::size_t i = 0; i < rates_.size(); ++i) {
        impl_->symbol_table.add_variable(rate_variable(i), rates_[i]);
    }
    const auto compile = [&](const std::string& text, exprtk::expression<Real>& compiled) {
        compiled.register_symbol_table(impl_->symbol_table);
        exprtk::parser<Real> parser;
        if (!parser.compile(impl_->functions.prepare(text), compiled)) {
            throw std::runtime_error(fmt::format("cannot compile the expression '{}': {}", expression,
                                                 util::ExpressionFunctionScope::as_written(parser.error())));
        }
    };
    compile(without_ddt, impl_->expr);
    impl_->differentiated.resize(arguments.size());
    for (std::size_t i = 0; i < arguments.size(); ++i) compile(arguments[i], impl_->differentiated[i]);
    // A .FUNC body is compiled when the function is called. The bodies of
    // the functions the expression calls are compiled here once
    // (ExpressionFunctions::check_calls), in every branch, and one
    // evaluation, at TIME 0 with every voltage and current 0, finds a
    // function that calls itself: both are errors of this line, as
    // ngspice-47 stops at the input. A failure left for a run stops it
    // (BehavioralSource::evaluate_expression).
    try {
        impl_->functions.check_calls(processed_expr);
        for (const auto& argument : impl_->differentiated) (void)argument.value();
        (void)impl_->expr.value();
    } catch (const std::exception& e) {
        throw std::runtime_error(fmt::format("cannot evaluate the expression '{}': {}", expression, e.what()));
    }
}

SignalExpression::~SignalExpression() = default;

Real SignalExpression::evaluate(Real time, Real temperature, Real hertz) {
    impl_->time = time;
    impl_->temperature = temperature;
    impl_->hertz = hertz;
    return impl_->expr.value();
}

Real SignalExpression::differentiated(std::size_t k, Real time, Real temperature, Real hertz) {
    impl_->time = time;
    impl_->temperature = temperature;
    impl_->hertz = hertz;
    return impl_->differentiated.at(k).value();
}

} // namespace kirimaspice::circuit
