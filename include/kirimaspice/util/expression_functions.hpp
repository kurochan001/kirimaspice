// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include "kirimaspice/core/types.hpp"
#include "kirimaspice/util/expression_names.hpp"
#include "kirimaspice/util/expression_operators.hpp"
#include "kirimaspice/util/spice_functions.hpp"
#include "kirimaspice/util/string_utils.hpp"
#include "kirimaspice/util/units.hpp"
#include <exprtk.hpp>
#include <fmt/format.h>
#include <spdlog/spdlog.h>
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kirimaspice::util {

/// The names of a .FUNC's arguments, from its list "a, b, c"
inline std::vector<std::string> split_function_arguments(const std::string& list) {
    std::vector<std::string> result;
    std::string current;
    auto flush = [&] {
        current.erase(0, current.find_first_not_of(" \t"));
        current.erase(current.find_last_not_of(" \t") + 1);
        if (!current.empty()) {
            result.push_back(current);
        }
        current.clear();
    };
    for (const char c : list) {
        if (c == ',') {
            flush();
        } else {
            current += c;
        }
    }
    flush();
    return result;
}

/// gauss(nom, rvar, sigma), agauss(nom, avar, sigma), unif(nom, rvar),
/// aunif(nom, avar) and limit(nom, avar) of ngspice: a random value around
/// nom. gauss and agauss have the standard deviation nom rvar / sigma and
/// avar / sigma, unif and aunif are uniform within nom (1 +- rvar) and
/// nom +- avar, and limit is nom - avar or nom + avar. They give nom without
/// a source of random numbers (SimulationConfig::random).
class RandomFunction : public exprtk::ifunction<Real> {
public:
    /// The names, by which each function knows its rule
    static constexpr std::array<std::string_view, 5> kNames{"gauss", "agauss", "unif", "aunif", "limit"};

    RandomFunction(std::string_view name, const RandomNumbers& numbers)
        : exprtk::ifunction<Real>(name.ends_with("gauss") ? 3 : 2), name_(name), numbers_(numbers) {}

    Real operator()(const Real& nominal, const Real& variation) override {
        if (!numbers_.uniform) return nominal;
        const Real u = numbers_.uniform();
        if (name_ == "limit") return u < 0.5 ? nominal - variation : nominal + variation;
        return nominal + (name_ == "unif" ? nominal * variation : variation) * (2.0 * u - 1.0);
    }
    Real operator()(const Real& nominal, const Real& variation, const Real& sigma) override {
        if (!(sigma > 0.0)) throw std::runtime_error(fmt::format("{}: sigma must be positive", name_));
        if (!numbers_.normal) return nominal;
        return nominal + (name_ == "gauss" ? nominal * variation : variation) / sigma * numbers_.normal();
    }

private:
    std::string_view name_;
    const RandomNumbers& numbers_;
};

class ExpressionFunction;

/// What the body of every .FUNC of a netlist sees beside its arguments: the
/// other functions, the parameters of the scope it is called in, the
/// functions of ngspice that ExprTk has not, and the random functions where
/// the expression may call them
struct ExpressionFunctionScope {
    std::vector<std::pair<std::string, std::unique_ptr<ExpressionFunction>>> functions;
    std::map<std::string, Real> parameters;
    std::uint64_t version = 0;  ///< of the parameters: raised when they change
    RandomNumbers random;
    std::map<std::string, std::unique_ptr<RandomFunction>> random_functions;  ///< By their names in ExprTk
    SpiceFunctions spice_functions;

    /// An expression as ExprTk reads it: SPICE's operators in ExprTk's
    /// (SpiceOperators), numbers with scale factors written out, and the
    /// random functions and those of SpiceFunctions, but for one that a
    /// .FUNC of its name replaces, by names that no parameter can have
    std::string prepare(const std::string& expression) const;
};

/// One .FUNC, from its data "args|expression" (SimulationConfig::global_funcs),
/// as a function of ExprTk with one to three arguments. Its body sees, in this
/// order, its arguments, ExprTk's constants and e, the parameters of the
/// scope and the netlist's other functions, as ngspice-45.2 reads them (run
/// 2026-11-28): an argument hides a parameter of its name, and in a
/// subcircuit the parameter is the instance's. A call nested deeper than
/// kMaxDepth, as by a function that calls itself, is an error; ngspice-45.2
/// stops with a crash there.
class ExpressionFunction : public exprtk::ifunction<Real> {
public:
    static constexpr std::size_t kMaxArguments = 3;
    static constexpr int kMaxDepth = 100;

    ExpressionFunction(std::string name, const std::string& data, const ExpressionFunctionScope& scope)
        : exprtk::ifunction<Real>(arity_of(data)), name_(std::move(name)), scope_(scope) {
        const std::size_t pipe = data.find('|');
        names_ = split_function_arguments(data.substr(0, pipe));
        body_ = data.substr(pipe + 1);
        body_.erase(0, body_.find_first_not_of(" \t"));
        body_.erase(body_.find_last_not_of(" \t") + 1);
    }

    Real operator()(const Real& a) override { return call({a, 0.0, 0.0}); }
    Real operator()(const Real& a, const Real& b) override { return call({a, b, 0.0}); }
    Real operator()(const Real& a, const Real& b, const Real& c) override {
        return call({a, b, c});
    }

    /// The number of arguments of the data "args|expression"; an error for
    /// data without the separator or with no or more than three arguments
    static std::size_t arity_of(const std::string& data) {
        const std::size_t pipe = data.find('|');
        if (pipe == std::string::npos) {
            throw std::runtime_error("Invalid .FUNC data format");
        }
        const std::size_t n = split_function_arguments(data.substr(0, pipe)).size();
        if (n == 0 || n > kMaxArguments) {
            throw std::runtime_error(
                fmt::format("unsupported argument count {} (1 to {})", n, kMaxArguments));
        }
        return n;
    }

    /// Compile the body in the scope as it stands: an error naming the
    /// function when the body names what the scope does not hold
    void check() { (void)compiled(0); }

    const std::string& body() const { return body_; }

private:
    /// The compiled body, which reads the arguments from `values`
    struct Body {
        std::uint64_t version = 0;  ///< of the scope's parameters it was compiled with
        std::array<Real, kMaxArguments> values{};
        exprtk::symbol_table<Real> table;
        exprtk::expression<Real> expression;
    };

    Real call(const std::array<Real, kMaxArguments>& values) {
        static thread_local int depth = 0;
        struct Nesting {
            Nesting() { ++depth; }
            ~Nesting() { --depth; }
        } nesting;
        if (depth > kMaxDepth) {
            throw std::runtime_error(fmt::format(
                ".FUNC {} nests more than {} calls: does it call itself?",
                name_, kMaxDepth));
        }
        Body& body = compiled(running_);
        struct Running {
            explicit Running(std::size_t& calls) : calls(calls) { ++calls; }
            ~Running() { --calls; }
            std::size_t& calls;
        } running(running_);
        body.values = values;
        return body.expression.value();
    }

    /// The body compiled for the present parameters of the scope: once, and
    /// not at every call, which a B source makes many times in a time step.
    /// A call inside a running call of the same function has a body of its
    /// own, as the outer one goes on with its values: `outer` counts those.
    Body& compiled(std::size_t outer) {
        if (outer == bodies_.size()) bodies_.push_back(nullptr);
        if (!bodies_[outer] || bodies_[outer]->version != scope_.version) {
            auto body = std::make_unique<Body>();
            body->version = scope_.version;
            compile(body->values, body->table, body->expression);
            bodies_[outer] = std::move(body);
        }
        return *bodies_[outer];
    }

    /// Fill `table` with what the body sees and compile the body into
    /// `expression`, which reads the arguments from `values`
    void compile(std::array<Real, kMaxArguments>& values, exprtk::symbol_table<Real>& table,
                 exprtk::expression<Real>& expression) {
        // A name already in the table is not added again: the arguments come
        // first, so they hide parameters and functions of their names.
        for (std::size_t i = 0; i < names_.size(); ++i) {
            table.add_variable(names_[i], values[i]);
        }
        table.add_constants();
        table.add_constant("e", 2.718281828459045);
        for (const auto& [name, value] : scope_.parameters) {
            if (!table.symbol_exists(name)) {
                table.add_constant(name, value);
            }
        }
        for (const auto& [name, function] : scope_.functions) {
            if (!table.symbol_exists(name)) {
                table.add_function(name, *function);
            }
        }
        for (const auto& [name, function] : scope_.random_functions) {
            table.add_function(name, *function);
        }
        scope_.spice_functions.add_to(table);
        expression.register_symbol_table(table);
        exprtk::parser<Real> parser;
        if (!parser.compile(scope_.prepare(body_), expression)) {
            throw std::runtime_error(fmt::format("Failed to compile .FUNC expression: {}: {}", body_,
                                                 SpiceFunctions::as_written(parser.error())));
        }
    }

    std::string name_;
    const ExpressionFunctionScope& scope_;
    std::vector<std::string> names_;
    std::string body_;
    std::vector<std::unique_ptr<Body>> bodies_;
    std::size_t running_ = 0;  ///< the calls of this function that have not ended
};

inline std::string ExpressionFunctionScope::prepare(const std::string& expression) const {
    return expand_scale_factors(rename_functions(SpiceOperators::translate(expression), [&](const std::string& name) {
        const std::string random = "random__" + to_lower_copy(name);
        if (random_functions.contains(random)) return random;
        const bool replaced = std::any_of(functions.begin(), functions.end(),
                                          [&](const auto& own) { return equals_icase(own.first, name); });
        return !replaced && spice_functions.contains(name) ? SpiceFunctions::own_name(name) : name;
    }));
}

/// The .FUNC functions of a netlist (SimulationConfig::global_funcs), for
/// every expression in braces and every B expression: the global .PARAM
/// values, element values, .IF conditions and the braces of a subcircuit
/// body. `parameters` are those of the scope the functions are called in. A
/// function that cannot be made is named in a warning and left out.
/// With `random` (SimulationConfig::random) the random functions belong to
/// them, but for one that a .FUNC of its name replaces. The expression of a
/// B source has none: it is evaluated again and again. `use` tells the two
/// apart for the functions of SpiceFunctions.
class ExpressionFunctions {
public:
    ExpressionFunctions() : scope_(std::make_shared<ExpressionFunctionScope>()) {}
    explicit ExpressionFunctions(const std::map<std::string, std::string>& definitions,
                                 std::map<std::string, Real> parameters = {},
                                 const RandomNumbers* random = nullptr,
                                 SpiceFunctions::Use use = SpiceFunctions::Use::BRACES)
        : ExpressionFunctions() {
        scope_->parameters = std::move(parameters);
        scope_->spice_functions = SpiceFunctions(use);
        for (const auto& [name, data] : definitions) {
            try {
                scope_->functions.emplace_back(name,
                                               std::make_unique<ExpressionFunction>(name, data, *scope_));
            } catch (const std::exception& e) {
                spdlog::warn("Skipping .FUNC '{}': {}", name, e.what());
            }
        }
        if (!random) return;
        scope_->random = *random;
        for (const auto name : RandomFunction::kNames) {
            if (std::none_of(definitions.begin(), definitions.end(),
                             [&](const auto& own) { return equals_icase(own.first, name); })) {
                scope_->random_functions.emplace(fmt::format("random__{}", name),
                                                 std::make_unique<RandomFunction>(name, scope_->random));
            }
        }
    }

    /// The expression as ExprTk reads it in a table with these functions. In
    /// a Monte Carlo run, a parameter that random.redrawn holds is written as
    /// its definition, so that each use of it draws a new number.
    std::string prepare(const std::string& expression) const {
        if (!scope_->random.normal || scope_->random.redrawn.empty()) return scope_->prepare(expression);
        return scope_->prepare(substitute_names(expression, [&](const std::string& name) -> std::optional<std::string> {
            const auto it = scope_->random.redrawn.find(to_upper_copy(name));
            return it == scope_->random.redrawn.end() ? std::nullopt : std::optional("(" + it->second + ")");
        }));
    }

    /// The value of an expression with the names of `table`, which holds these
    /// functions. An error, which starts with `what`, for one that cannot be
    /// compiled or has no value, as the root of a negative number.
    Real evaluate(const std::string& expression, exprtk::symbol_table<Real>& table, const std::string& what) const {
        exprtk::expression<Real> compiled;
        compiled.register_symbol_table(table);
        exprtk::parser<Real> parser;
        if (!parser.compile(prepare(expression), compiled)) {
            throw std::runtime_error(fmt::format("{}: {}", what, SpiceFunctions::as_written(parser.error())));
        }
        const Real value = compiled.value();
        if (std::isnan(value)) {
            throw std::runtime_error(fmt::format("{}: it has no value, as the root of a negative number", what));
        }
        return value;
    }

    /// The definition of a parameter for random.redrawn, if it calls a random
    /// function itself: closed, with every other name written as its value
    /// and without the braces around it
    std::optional<std::string> redrawn_definition(std::string expression) const {
        if (!scope_->random.normal ||
            std::none_of(RandomFunction::kNames.begin(), RandomFunction::kNames.end(), [&](std::string_view name) {
                return calls_function(expression, name) &&
                       scope_->random_functions.contains(fmt::format("random__{}", name));
            })) {
            return std::nullopt;
        }
        if (expression.front() == '{' && expression.back() == '}') {
            expression = expression.substr(1, expression.size() - 2);
        }
        return substitute_names(expression, [&](const std::string& name) -> std::optional<std::string> {
            const auto redrawn = scope_->random.redrawn.find(to_upper_copy(name));
            if (redrawn != scope_->random.redrawn.end()) return "(" + redrawn->second + ")";
            for (const auto& [parameter, value] : scope_->parameters) {
                if (equals_icase(parameter, name)) return fmt::format("({:.17g})", value);
            }
            return std::nullopt;
        });
    }

    /// The names that are evaluated anew at each use from now on
    std::map<std::string, std::string>& redrawn() { return scope_->random.redrawn; }

    /// The parameters that the bodies see from now on
    void set_parameters(std::map<std::string, Real> parameters) {
        scope_->parameters = std::move(parameters);
        ++scope_->version;
    }

    /// Add every function to `table`. The functions must outlive the table's use.
    void add_to(exprtk::symbol_table<Real>& table) {
        for (auto& [name, function] : scope_->functions) {
            if (!table.add_function(name, *function)) {
                spdlog::warn("Failed to add .FUNC '{}' to the expression symbols", name);
            }
        }
        for (auto& [name, function] : scope_->random_functions) {
            table.add_function(name, *function);
        }
        scope_->spice_functions.add_to(table);
    }

    /// Compile the body of every function that `expression` calls, and of
    /// the functions those bodies call, in this scope, so that a body that
    /// names what the scope does not hold is an error where the expression
    /// is read, also in a branch of `? :` that an evaluation would not take.
    /// ngspice-47 stops at the input there with "Undefined parameter" (run
    /// 2026-12-06).
    void check_calls(const std::string& expression) const {
        std::vector<ExpressionFunction*> pending;
        std::set<const ExpressionFunction*> seen;
        auto queue_calls = [&](const std::string& text) {
            for (const auto& [name, function] : scope_->functions) {
                if (calls_function(text, name) && seen.insert(function.get()).second) {
                    pending.push_back(function.get());
                }
            }
        };
        queue_calls(expression);
        while (!pending.empty()) {
            ExpressionFunction* function = pending.back();
            pending.pop_back();
            function->check();
            queue_calls(function->body());
        }
    }

    /// Remove from `table` every function that add_to added
    void remove_from(exprtk::symbol_table<Real>& table) const {
        for (const auto& [name, function] : scope_->functions) {
            table.remove_function(name);
        }
        for (const auto& [name, function] : scope_->random_functions) {
            table.remove_function(name);
        }
        scope_->spice_functions.remove_from(table);
    }

private:
    // Held where it does not move, as each function refers to it
    std::shared_ptr<ExpressionFunctionScope> scope_;
};

}  // namespace kirimaspice::util
