// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include "kirimaspice/core/types.hpp"
#include "kirimaspice/util/expression_constants.hpp"
#include "kirimaspice/util/expression_names.hpp"
#include "kirimaspice/util/expression_operators.hpp"
#include "kirimaspice/util/spice_functions.hpp"
#include "kirimaspice/util/string_utils.hpp"
#include "kirimaspice/util/thread_locale.hpp"
#include "kirimaspice/util/units.hpp"
#include <exprtk.hpp>
#include <fmt/format.h>
#include <spdlog/spdlog.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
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
/// a source of random numbers (SimulationConfig::random), and with a sigma of 0.
class RandomFunction : public exprtk::ifunction<Real> {
public:
    /// The names, by which each function knows its rule
    static constexpr std::array<std::string_view, 5> kNames{"gauss", "agauss", "unif", "aunif", "limit"};
    static constexpr std::string_view kPrefix = "random__";
    static std::string own_name(std::string_view name) { return std::string(kPrefix) + to_lower_copy(name); }

    RandomFunction(std::string_view name, const RandomNumbers& numbers)
        : exprtk::ifunction<Real>(name.ends_with("gauss") ? 3 : 2), name_(name), numbers_(numbers) {}

    Real operator()(const Real& nominal, const Real& variation) override {
        if (!numbers_.uniform) return nominal;
        const Real u = numbers_.uniform();
        if (name_ == "limit") return u < 0.5 ? nominal - variation : nominal + variation;
        return nominal + (name_ == "unif" ? nominal * variation : variation) * (2.0 * u - 1.0);
    }
    Real operator()(const Real& nominal, const Real& variation, const Real& sigma) override {
        // Libraries switch the variation off with a sigma of 0
        if (!(sigma >= 0.0)) throw std::runtime_error(fmt::format("{}: sigma must be positive", name_));
        if (!numbers_.normal || sigma == 0.0) return nominal;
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
/// the expression may call them. A .FUNC takes the place of a built-in
/// function of its name, as in ngspice-47 (.func sgn(x) {x+100}, run
/// 2026-12-24): in ExprTk each has a name of its own (own_name), which no
/// function of ExprTk and no parameter has.
struct ExpressionFunctionScope {
    std::vector<std::pair<std::string, std::unique_ptr<ExpressionFunction>>> functions;
    std::map<std::string, Real, LessIcase> parameters;
    std::uint64_t version = 0;  ///< of the parameters: raised when they change
    RandomNumbers random;
    std::map<std::string, std::unique_ptr<RandomFunction>> random_functions;  ///< By their names in ExprTk
    SpiceFunctions spice_functions;

    /// An expression as ExprTk reads it: SPICE's operators in ExprTk's
    /// (SpiceOperators), numbers with scale factors written out, and the
    /// functions of this scope by the names they have there
    std::string prepare(const std::string& expression) const;

    /// Add every function to `table`, or remove it
    void add_to(exprtk::symbol_table<Real>& table) const;
    void remove_from(exprtk::symbol_table<Real>& table) const;

    static std::string own_name(std::string_view name) { return std::string(kPrefix) + to_lower_copy(name); }

    /// A message of ExprTk with the functions named as the netlist has them
    static std::string as_written(const std::string& message) {
        return SpiceFunctions::as_written(message, {kPrefix, RandomFunction::kPrefix});
    }

private:
    static constexpr std::string_view kPrefix = "func__";
};

/// A function of ExprTk with any number of arguments up to kMost, which
/// calls `value` with them: ExprTk has one operator() for each number
class FunctionOfValues : public exprtk::ifunction<Real> {
public:
    static constexpr std::size_t kMost = 20;  ///< ExprTk's limit
    using exprtk::ifunction<Real>::ifunction;

protected:
    virtual Real value(std::span<const Real> arguments) = 0;
};
template<std::size_t>
using OneArgument = const Real&;
template<class Base, class Positions>
class WithArguments;
template<class Base, std::size_t... Positions>
class WithArguments<Base, std::index_sequence<Positions...>> : public Base {
public:
    using Base::Base;
    using Base::operator();
    Real operator()(OneArgument<Positions>... arguments) override {
        const std::array<Real, sizeof...(Positions)> values{arguments...};
        return this->value(values);
    }
};
template<std::size_t Count>
struct UpToArguments {
    using type = WithArguments<typename UpToArguments<Count - 1>::type, std::make_index_sequence<Count>>;
};
template<>
struct UpToArguments<0> {
    using type = WithArguments<FunctionOfValues, std::index_sequence<>>;
};

/// One .FUNC, from its data "args|expression" (SimulationConfig::global_funcs),
/// as a function of ExprTk. Its body sees, in this order, its arguments,
/// ExprTk's constants and e, the parameters of the scope and the netlist's
/// other functions, as ngspice-45.2 reads them (run 2026-11-28): an argument
/// hides a parameter of its name, and in a subcircuit the parameter is the
/// instance's. A call nested deeper than kMaxDepth, as by a function that
/// calls itself, is an error; ngspice-45.2 stops with a crash there.
class ExpressionFunction : public UpToArguments<FunctionOfValues::kMost>::type {
public:
    static constexpr int kMaxDepth = 100;

    ExpressionFunction(std::string name, const std::string& data, const ExpressionFunctionScope& scope)
        : UpToArguments<kMost>::type(arity_of(data)), name_(std::move(name)), scope_(scope) {
        const std::size_t pipe = data.find('|');
        names_ = split_function_arguments(data.substr(0, pipe));
        body_ = data.substr(pipe + 1);
        body_.erase(0, body_.find_first_not_of(" \t"));
        body_.erase(body_.find_last_not_of(" \t") + 1);
    }

    /// The number of arguments of the data "args|expression"; an error for
    /// data without the separator or with too many arguments
    static std::size_t arity_of(const std::string& data) {
        const std::size_t pipe = data.find('|');
        if (pipe == std::string::npos) {
            throw std::runtime_error("Invalid .FUNC data format");
        }
        const std::size_t n = split_function_arguments(data.substr(0, pipe)).size();
        if (n > kMost) throw std::runtime_error(fmt::format("it has {} arguments, more than {}", n, kMost));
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
        std::vector<Real> values;
        exprtk::symbol_table<Real> table;
        exprtk::expression<Real> expression;
    };

    Real value(std::span<const Real> arguments) override {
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
        std::ranges::copy(arguments, body.values.begin());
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
            body->values.resize(names_.size());
            compile(body->values, body->table, body->expression);
            bodies_[outer] = std::move(body);
        }
        return *bodies_[outer];
    }

    /// Fill `table` with what the body sees and compile the body into
    /// `expression`, which reads the arguments from `values`
    void compile(std::vector<Real>& values, exprtk::symbol_table<Real>& table,
                 exprtk::expression<Real>& expression) {
        const ThreadLocale plain;  // ExprTk folds names in the locale of the thread
        // A name already in the table is not added again: the arguments come
        // first, so they hide parameters of their names.
        for (std::size_t i = 0; i < names_.size(); ++i) {
            table.add_variable(names_[i], values[i]);
        }
        table.add_constants();
        table.add_constant("e", 2.718281828459045);
        const std::string text = scope_.prepare(body_);
        // Only the parameters that the body reads: a netlist may have thousands
        for_each_value_name(text, [&](std::string_view word) {
            const auto parameter = scope_.parameters.find(word);
            if (parameter != scope_.parameters.end() && !table.symbol_exists(parameter->first)) {
                table.add_constant(parameter->first, parameter->second);
            }
        });
        scope_.add_to(table);
        expression.register_symbol_table(table);
        exprtk::parser<Real> parser;
        if (!parser.compile(text, expression)) {
            throw std::runtime_error(fmt::format("Failed to compile .FUNC expression: {}: {}", body_,
                                                 ExpressionFunctionScope::as_written(parser.error())));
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
    const auto renamed = rename_functions(expression, [&](const std::string& name) {
        const auto own = [&](const auto& function) { return equals_icase(function.first, name); };
        if (std::ranges::any_of(functions, own)) return own_name(name);
        const std::string random = RandomFunction::own_name(name);
        if (random_functions.contains(random)) return random;
        return spice_functions.contains(name) ? SpiceFunctions::own_name(name) : name;
    });
    return expand_scale_factors(SpiceOperators::translate(renamed));
}

inline void ExpressionFunctionScope::add_to(exprtk::symbol_table<Real>& table) const {
    for (const auto& [name, function] : functions) {
        if (!table.add_function(own_name(name), *function)) {
            spdlog::warn("Failed to add .FUNC '{}' to the expression symbols", name);
        }
    }
    for (const auto& [name, function] : random_functions) table.add_function(name, *function);
    spice_functions.add_to(table);
}

inline void ExpressionFunctionScope::remove_from(exprtk::symbol_table<Real>& table) const {
    for (const auto& [name, function] : functions) table.remove_function(own_name(name));
    for (const auto& [name, function] : random_functions) table.remove_function(name);
    spice_functions.remove_from(table);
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
                                 const std::map<std::string, Real>& parameters = {},
                                 const RandomNumbers* random = nullptr,
                                 SpiceFunctions::Use use = SpiceFunctions::Use::BRACES)
        : ExpressionFunctions() {
        for (const auto& parameter : parameters) scope_->parameters.insert(scope_->parameters.end(), parameter);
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
                scope_->random_functions.emplace(RandomFunction::own_name(name),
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
        const ThreadLocale plain;  // ExprTk folds names in the locale of the thread
        exprtk::expression<Real> compiled;
        compiled.register_symbol_table(table);
        exprtk::parser<Real> parser;
        if (!parser.compile(prepare(expression), compiled)) {
            throw std::runtime_error(fmt::format("{}: {}", what, ExpressionFunctionScope::as_written(parser.error())));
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
                       scope_->random_functions.contains(RandomFunction::own_name(name));
            })) {
            return std::nullopt;
        }
        if (expression.front() == '{' && expression.back() == '}') {
            expression = expression.substr(1, expression.size() - 2);
        }
        return substitute_names(expression, [&](const std::string& name) -> std::optional<std::string> {
            const auto redrawn = scope_->random.redrawn.find(to_upper_copy(name));
            if (redrawn != scope_->random.redrawn.end()) return "(" + redrawn->second + ")";
            const auto parameter = scope_->parameters.find(name);
            return parameter == scope_->parameters.end() ? std::nullopt
                                                         : std::optional(fmt::format("({:.17g})", parameter->second));
        });
    }

    /// The names that are evaluated anew at each use from now on
    std::map<std::string, std::string>& redrawn() { return scope_->random.redrawn; }

    /// The bodies see this parameter from now on
    void set_parameter(const std::string& name, Real value) {
        scope_->parameters.insert_or_assign(name, value);
        ++scope_->version;
    }

    /// Add every function to `table`. The functions must outlive the table's use.
    void add_to(exprtk::symbol_table<Real>& table) const { scope_->add_to(table); }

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
    void remove_from(exprtk::symbol_table<Real>& table) const { scope_->remove_from(table); }

private:
    // Held where it does not move, as each function refers to it
    std::shared_ptr<ExpressionFunctionScope> scope_;
};

/// What an expression in braces sees while the parameters are being solved:
/// the constants, the .FUNC functions and the parameters known so far. They
/// stay in one table, so that a parameter costs the same however many there are.
class KnownParameters {
public:
    KnownParameters(const std::map<std::string, std::string>& functions, const RandomNumbers& random)
        : functions_(functions, {}, &random) {
        const ThreadLocale plain;  // ExprTk folds names in the locale of the thread
        for (const auto& constant : kExpressionConstants) table_.add_constant(constant.name, constant.value);
        functions_.add_to(table_);
    }

    /// Add a parameter that is not known yet. False for a name that ExprTk
    /// cannot take, or has already: the expressions do not see that one.
    bool add(const std::string& name, Real value) {
        const ThreadLocale plain;
        functions_.set_parameter(name, value);
        return table_.add_constant(name, value);
    }

    /// ExpressionFunctions::evaluate with what is known
    Real evaluate(const std::string& expression, const std::string& what) {
        return functions_.evaluate(expression, table_, what);
    }

    ExpressionFunctions& functions() { return functions_; }

private:
    ExpressionFunctions functions_;
    exprtk::symbol_table<Real> table_;
};

}  // namespace kirimaspice::util
