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

// As in ngspice-47 (run 2026-12-27), but for start or stop with span, which gives
// half of the span there, and for a number of points that is not whole
std::vector<Real> CommandFunctions::compose(const std::map<std::string, Real>& parameters) {
    static const std::set<std::string> kCounts = {"lin", "log", "dec", "oct", "unif", "gauss"};
    static const std::set<std::string> kOthers = {"start", "stop", "step", "center", "span", "mean", "sd"};
    std::string kind;
    for (const auto& [name, value] : parameters) {
        if (!std::isfinite(value)) throw std::runtime_error(fmt::format("{} is no finite number", name));
        if (kOthers.contains(name)) continue;
        if (!kCounts.contains(name)) {
            throw std::runtime_error(fmt::format("there is no parameter {}: it takes {} and one of {}", name, fmt::join(kOthers, ", "),
                                                 fmt::join(kCounts, ", ")));
        }
        if (!kind.empty()) throw std::runtime_error(fmt::format("{} and {} do not go together", kind, name));
        kind = name;
    }
    const auto given = [&](const char* name) { return parameters.contains(name); };
    const auto value = [&](const char* name, Real other) { return given(name) ? parameters.at(name) : other; };
    const auto only = [&](const std::set<std::string>& names) {
        for (const auto& [name, unused] : parameters) {
            if (name != kind && !names.contains(name)) throw std::runtime_error(fmt::format("{} has no place beside {}", name, kind));
        }
    };
    constexpr Real kMostPoints = 1e8;
    const auto points = [&](Real count) {
        if (!(count >= 1.0 && count <= kMostPoints)) throw std::runtime_error(fmt::format("the number of points is from 1 to {}", kMostPoints));
        return static_cast<std::size_t>(count);
    };
    std::vector<Real> values;
    if (!kind.empty() && parameters.at(kind) != std::floor(parameters.at(kind))) {
        throw std::runtime_error(fmt::format("{} is a whole number", kind));
    }

    if (kind == "gauss") {
        only({"mean", "sd"});
        values.resize(points(value("gauss", 0.0)));
        for (auto& x : values) x = value("mean", 0.0) + value("sd", 1.0) * numbers_.normal();
        return values;
    }
    if (kind == "unif" && !given("start") && !given("stop")) {
        only({"mean", "span"});
        values.resize(points(value("unif", 0.0)));
        for (auto& x : values) x = value("mean", 0.5) + value("span", 1.0) * (numbers_.uniform() - 0.5);
        return values;
    }

    // The range
    if (given("mean") || given("sd")) throw std::runtime_error("mean and sd are for unif and gauss");
    if (given("span") && !given("center")) throw std::runtime_error("span goes with center");
    Real start = value("start", 0.0), stop = value("stop", 0.0);
    const bool both = given("start") && given("stop");
    if (given("center")) {
        if (both || (given("span") && (given("start") || given("stop")))) throw std::runtime_error("two of start, stop, center and span give the range");
        const Real center = parameters.at("center");
        const Real half = given("span") ? 0.5 * parameters.at("span") : given("start") ? center - start : given("stop") ? stop - center : NAN;
        if (std::isnan(half)) throw std::runtime_error("center goes with span, start or stop");
        start = center - half;
        stop = center + half;
    }
    const bool range = both || given("center");
    if (kind == "unif") {
        if (!range) throw std::runtime_error("start and stop go together");
        if (given("step")) throw std::runtime_error("step has no place beside unif");
        values.resize(points(parameters.at("unif")));
        for (auto& x : values) x = start + (stop - start) * numbers_.uniform();
        return values;
    }
    if (kind.empty()) {
        if (!range || !given("step")) throw std::runtime_error("expected start, stop and step, or one of lin, log, dec, oct, unif and gauss");
        const Real step = std::abs(parameters.at("step"));
        if (step == 0.0) throw std::runtime_error("step is not 0");
        const Real steps = std::abs(stop - start) / step;
        values.resize(points(std::floor(steps * (1.0 + 1e-12) + 1e-9) + 1.0));
        for (std::size_t k = 0; k < values.size(); ++k) values[k] = start + std::copysign(step, stop - start) * static_cast<Real>(k);
        return values;
    }
    if (kind == "lin") {
        if (range && given("step")) throw std::runtime_error("three of start, stop, step and lin give the numbers");
        values.resize(points(parameters.at("lin")));
        const Real last = static_cast<Real>(values.size() - 1);
        const Real step = range ? (last > 0.0 ? (stop - start) / last : 0.0) : value("step", 1.0);
        if (!range && given("stop")) start = stop - step * last;
        for (std::size_t k = 0; k < values.size(); ++k) values[k] = start + step * static_cast<Real>(k);
        if (range && last > 0.0) values.back() = stop;
        return values;
    }
    if (!range || given("step")) throw std::runtime_error(fmt::format("{} takes start and stop, or center and span", kind));
    if (!(start > 0.0 && stop > 0.0)) throw std::runtime_error(fmt::format("start and stop are greater than 0 with {}", kind));
    // The points of a decade or octave are those that come nearest to a range that ends at stop
    const Real decades = std::abs(std::log(stop / start)) / std::log(kind == "oct" ? 2.0 : 10.0), count = parameters.at(kind);
    if (count < 1.0) points(count);
    values.resize(points(kind == "log" ? count : std::floor(count * decades + 0.5) + 1.0));
    const Real last = static_cast<Real>(values.size() - 1);
    for (std::size_t k = 0; k < values.size(); ++k) values[k] = last > 0.0 ? start * std::pow(stop / start, static_cast<Real>(k) / last) : start;
    if (last > 0.0) values.back() = stop;
    return values;
}

Real CommandFunctions::radian() const { return degrees ? 180.0 / std::numbers::pi : 1.0; }

}  // namespace kirimaspice::parser
