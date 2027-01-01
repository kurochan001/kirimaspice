// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "kirimaspice/circuit/signal_expression.hpp"
#include "kirimaspice/util/ascii.hpp"

#include "kirimaspice/util/expression_constants.hpp"
#include "kirimaspice/util/expression_functions.hpp"
#include "kirimaspice/util/string_utils.hpp"
#include "kirimaspice/util/thread_locale.hpp"

#include <exprtk.hpp>
#include <fmt/format.h>

#include <algorithm>
#include <iterator>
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

// The ExprTk variable of the value of the k-th call of a function over the time
static std::string time_value_variable(std::size_t k) {
    return "time_value_" + std::to_string(k);
}

// A call of one of util::kTimeFunctions, with the texts of its arguments
struct WrittenCall {
    const util::TimeFunctionForm& form;
    util::ByTimeArgument<std::optional<std::string>> arguments;
};

// Put the variable of its value in the place of each call of the functions in
// `forms`, and add the call to `calls`, with its arguments treated alike: one
// inside another comes before it
static std::string take_time_calls(std::string expression, const std::vector<util::TimeFunctionForm>& forms,
                                   std::vector<WrittenCall>& calls) {
    for (const auto& form : forms) {
        std::size_t at = 0;
        while (const auto call = util::find_function_call(expression, form.name, at)) {
            if (call->end == std::string::npos) {
                throw std::runtime_error(fmt::format("{}( has no closing bracket", form.name));
            }
            const auto arguments = util::call_arguments(expression, *call);
            if (arguments.size() < form.least || arguments.size() > form.most) {
                throw std::runtime_error(fmt::format(
                    "{}() takes {} argument{}, not {}", form.name,
                    form.least == form.most ? std::to_string(form.least) : fmt::format("{} to {}", form.least, form.most),
                    form.most == 1 ? "" : "s", arguments.size()));
            }
            WrittenCall written{form, {}};
            for (std::size_t k = 0; k < arguments.size(); ++k) {
                written.arguments[form.arguments[k]] = take_time_calls(arguments[k], forms, calls);
            }
            const std::string variable = time_value_variable(calls.size());
            calls.push_back(std::move(written));
            expression.replace(call->begin, call->end + 1 - call->begin, variable);
            at = call->begin + variable.size();
        }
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
            !(util::is_alnum(expression[i - 1]) || expression[i - 1] == '_');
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
    std::vector<util::ByTimeArgument<exprtk::expression<Real>>> arguments;  ///< of the time_calls_
};

SignalExpression::SignalExpression(const std::string& expression,
                                   const std::map<std::string, std::string>& functions,
                                   const std::map<std::string, Real>& parameters)
    : impl_(std::make_unique<Impl>()) {
    const util::ThreadLocale plain;  // ExprTk folds names in the locale of the thread
    const auto processed_expr = rewrite_node_voltages(expression, nodes_, sources_);
    voltages_.resize(nodes_.size());
    currents_.resize(sources_.size());
    std::vector<util::TimeFunctionForm> forms;
    std::ranges::copy_if(util::kTimeFunctions, std::back_inserter(forms), [&](const auto& form) {
        return std::ranges::none_of(functions, [&](const auto& own) { return util::equals_icase(own.first, form.name); });
    });
    std::vector<WrittenCall> calls;
    const auto without_calls = take_time_calls(processed_expr, forms, calls);
    time_values_.resize(calls.size());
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
    for (std::size_t i = 0; i < time_values_.size(); ++i) {
        impl_->symbol_table.add_variable(time_value_variable(i), time_values_[i]);
    }
    const auto compile = [&](const std::string& text, exprtk::expression<Real>& compiled) {
        compiled.register_symbol_table(impl_->symbol_table);
        exprtk::parser<Real> parser;
        if (!parser.compile(impl_->functions.prepare(text), compiled)) {
            throw std::runtime_error(fmt::format("cannot compile the expression '{}': {}", expression,
                                                 util::ExpressionFunctionScope::as_written(parser.error())));
        }
    };
    compile(without_calls, impl_->expr);
    impl_->arguments.resize(calls.size());
    for (std::size_t i = 0; i < calls.size(); ++i) {
        TimeCall& call = time_calls_.emplace_back(TimeCall{calls[i].form.function, {}, {}});
        for (std::size_t k = 0; k < calls[i].form.most; ++k) {
            const auto which = calls[i].form.arguments[k];
            const auto& text = calls[i].arguments[which];
            if (!text) continue;
            auto& compiled = impl_->arguments[i][which];
            compile(*text, compiled);
            call.given[which] = true;
            if (!exprtk::expression_helper<Real>::is_literal(compiled)) continue;
            const Real value = compiled.value();
            const auto refuse = [&](std::string_view what) {
                throw std::runtime_error(fmt::format("'{}': the {} of {}() is {:g}", expression, what,
                                                     calls[i].form.name, value));
            };
            if (which == util::TimeArgument::DELAY && !(value >= 0.0)) refuse("delay");
            if (which == util::TimeArgument::LONGEST && !(value >= 0.0)) refuse("longest delay");
            if (which == util::TimeArgument::MODULUS && !(value > 0.0)) refuse("modulus");
            call.constant[which] = value;
        }
    }
    // A .FUNC body is compiled when the function is called. The bodies of
    // the functions the expression calls are compiled here once
    // (ExpressionFunctions::check_calls), in every branch, and one
    // evaluation, at TIME 0 with every voltage and current 0, finds a
    // function that calls itself: both are errors of this line, as
    // ngspice-47 stops at the input. A failure left for a run stops it
    // (BehavioralSource::evaluate_expression).
    try {
        impl_->functions.check_calls(processed_expr);
        for (std::size_t i = 0; i < calls.size(); ++i) {
            for (std::size_t k = 0; k < calls[i].form.most; ++k) {
                const auto which = calls[i].form.arguments[k];
                if (time_calls_[i].given[which]) (void)impl_->arguments[i][which].value();
            }
        }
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

Real SignalExpression::argument(std::size_t k, util::TimeArgument which, Real time, Real temperature, Real hertz) {
    impl_->time = time;
    impl_->temperature = temperature;
    impl_->hertz = hertz;
    return impl_->arguments.at(k)[which].value();
}

} // namespace kirimaspice::circuit
