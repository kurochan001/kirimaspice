// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/parser/control_functions.cpp
#include "control_functions.hpp"

#include "control_results.hpp"

#include "kirimaspice/util/string_utils.hpp"

#include <fmt/ranges.h>  // fmt::join

#include <algorithm>
#include <cctype>
#include <cmath>
#include <set>
#include <stdexcept>
#include <utility>

namespace kirimaspice::parser {

namespace {

/// The functions of ngspice-47 that define refuses there, and the signals: a call
/// of v() is no call of a function here
const std::set<std::string> kPredefined = {
    "abs", "atan", "avg", "ceil", "conj", "cos", "cosh", "cph", "cphase", "cvector", "db", "deriv", "exp", "exponential", "fft",
    "floor", "group_delay", "ifft", "im", "imag", "integ", "interpolate", "j", "length", "ln", "log", "log10", "mag", "magnitude",
    "maximum", "mean", "minimum", "nint", "norm", "ph", "phase", "poisson", "pos", "re", "real", "rnd", "sgauss", "sin", "sinh",
    "sortorder", "sqrt", "stddev", "sunif", "tan", "tanh", "unitvec", "unwrap", "vecd", "vecmax", "vecmin", "vector",
    "v", "vm", "vdb", "vp", "vr", "vi", "i", "idb", "ip", "ir", "ii", "par"};

bool is_name(const std::string& text) {
    return !text.empty() && !std::isdigit(static_cast<unsigned char>(text.front())) &&
           std::ranges::all_of(text, [](unsigned char c) { return std::isalnum(c) || c == '_'; });
}

}  // namespace

void CommandFunctions::define(const std::string& text) {
    const auto fail = [] { throw std::runtime_error("expected define <name>(<argument>, ...) <expression>"); };
    const auto open = text.find('('), close = text.find(')');
    if (open == std::string::npos || close == std::string::npos || close < open) fail();
    Definition made{util::trim_copy(text.substr(0, open)), {}, util::trim_copy(text.substr(close + 1))};
    // The arguments have commas or blanks between them
    std::string names = text.substr(open + 1, close - open - 1);
    std::ranges::replace(names, ',', ' ');
    made.arguments = util::split_netlist_tokens(names);
    if (made.text.starts_with('=')) made.text = util::trim_copy(made.text.substr(1));
    if (!is_name(made.name) || made.text.empty() || made.arguments.empty() || !std::ranges::all_of(made.arguments, is_name)) fail();
    if (kPredefined.contains(util::to_lower_copy(made.name))) {
        throw std::runtime_error(fmt::format("{} is a function of the program", made.name));
    }
    made.text = written_out(made.text);
    std::erase_if(definitions_, [&](const auto& known) {
        return util::equals_icase(known.name, made.name) && known.arguments.size() == made.arguments.size();
    });
    definitions_.push_back(std::move(made));
}

bool CommandFunctions::undefine(const std::string& name) {
    return std::erase_if(definitions_, [&](const auto& known) { return name == "*" || util::equals_icase(known.name, name); }) > 0;
}

std::string CommandFunctions::list(const std::string& name) const {
    std::string lines;
    for (const auto& known : definitions_) {
        if (!name.empty() && !util::equals_icase(known.name, name)) continue;
        lines += fmt::format("{}({}) = {}\n", known.name, fmt::join(known.arguments, ", "), known.text);
    }
    return lines;
}

std::string CommandFunctions::written_out(const std::string& expression) const {
    if (definitions_.empty()) return expression;
    return replace_calls_of_expression(expression, [&](const std::string& name, const std::vector<std::string>& values)
                                                       -> std::optional<std::string> {
        const auto known = std::ranges::find_if(definitions_, [&](const auto& one) {
            return util::equals_icase(one.name, name) && one.arguments.size() == values.size();
        });
        if (known == definitions_.end()) return std::nullopt;
        return "(" + replace_arguments_of_expression(known->text, known->arguments, values) + ")";
    });
}

bool CommandFunctions::is_random(const std::string& name) {
    static const std::set<std::string> kNames = {"sgauss", "sunif", "rnd", "poisson", "exponential"};
    return kNames.contains(util::to_lower_copy(name));
}

Real CommandFunctions::random(const std::string& name, Real x) {
    const auto function = util::to_lower_copy(name);
    if (function == "sgauss") return numbers_.normal();
    if (function == "sunif") return 2.0 * numbers_.uniform() - 1.0;
    if (function == "poisson") return numbers_.poisson(x);
    if (function == "exponential") return numbers_.exponential(x);
    return std::floor(numbers_.uniform() * std::floor(std::abs(x)));
}

Real CommandFunctions::radian() const { return degrees ? 180.0 / std::numbers::pi : 1.0; }

}  // namespace kirimaspice::parser
