// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include "kirimaspice/core/types.hpp"
#include "kirimaspice/util/string_utils.hpp"

#include <exprtk.hpp>
#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace kirimaspice::util {

/// The functions of ngspice's expressions that ExprTk has not (ngspice
/// manual, sections 2.11.5 and 5.1), and of PSpice's `table`, `pwrs`, `stp` and
/// `limit` (its Reference Guide, "Numeric expression conventions"). They are in the
/// symbol table under names of their own, so that a parameter u or a .FUNC
/// ln of the netlist does not clash with them (own_name).
class SpiceFunctions {
public:
    /// What an expression is for: ngspice's pwr(x, y) is |x|^y in braces, and
    /// has the sign of x in a B expression
    enum class Use { BRACES, ANALYSIS };

    explicit SpiceFunctions(Use use = Use::BRACES) {
        add("ln", [](Real x) { return std::log(x); });
        add("int", [](Real x) { return std::trunc(x); });
        add("nint", [](Real x) { return std::nearbyint(x); });  // a half to the even neighbour
        add("sqr", [](Real x) { return x * x; });
        add("arctan", [](Real x) { return std::atan(x); });
        add("u", [](Real x) { return x > 0.0 ? 1.0 : x < 0.0 ? 0.0 : 0.5; });
        add("u2", [](Real x) { return std::clamp(x, 0.0, 1.0); });
        add("uramp", [](Real x) { return std::max(x, 0.0); });
        const bool keeps_sign = use == Use::ANALYSIS;
        add("pwr", [keeps_sign](Real x, Real y) {
            const Real power = std::pow(std::abs(x), y);
            return keeps_sign && x < 0.0 ? -power : power;
        });
        add("pwrs", [](Real x, Real y) { return std::copysign(std::pow(std::abs(x), y), x); });
        add("stp", [](Real x) { return x > 0.0 ? 1.0 : 0.0; });
        // The one of the three between the others, as LTspice has it. In braces
        // limit(nom, avar) is ngspice's random number (RandomFunction).
        if (use == Use::ANALYSIS) {
            add("limit", [](Real x, Real y, Real z) { return std::max(std::min(x, y), std::min(std::max(x, y), z)); });
        }
        add("ternary_fcn", [](Real x, Real y, Real z) { return x != 0.0 ? y : z; });
        for (const bool limits : {false, true}) {
            const std::string name = limits ? "table" : "pwl";
            tables_.emplace(name, std::make_unique<Table>(name, limits));
        }
    }

    static std::string own_name(std::string_view name) { return std::string(kPrefix) + to_lower_copy(name); }

    /// A message of ExprTk with the functions named as the netlist has them:
    /// without this prefix and `more` of them
    static std::string as_written(std::string message, std::initializer_list<std::string_view> more = {}) {
        std::vector<std::string_view> prefixes(more);
        prefixes.push_back(kPrefix);
        for (const auto prefix : prefixes) {
            for (auto at = message.find(prefix); at != std::string::npos; at = message.find(prefix, at)) {
                message.erase(at, prefix.size());
            }
        }
        return message;
    }

    bool contains(const std::string& name) const {
        const std::string key = to_lower_copy(name);
        return functions_.contains(key) || tables_.contains(key);
    }

    void add_to(exprtk::symbol_table<Real>& table) const {
        for (const auto& [name, function] : functions_) table.add_function(own_name(name), *function);
        for (const auto& [name, function] : tables_) table.add_function(own_name(name), *function);
    }

    void remove_from(exprtk::symbol_table<Real>& table) const {
        for (const auto& [name, function] : functions_) table.remove_function(own_name(name));
        for (const auto& [name, function] : tables_) table.remove_vararg_function(own_name(name));
    }

private:
    static constexpr std::string_view kPrefix = "spice__";

    /// A function of one, two or three arguments
    class Function : public exprtk::ifunction<Real> {
    public:
        explicit Function(std::function<Real(Real)> f) : exprtk::ifunction<Real>(1), one_(std::move(f)) {}
        explicit Function(std::function<Real(Real, Real)> f) : exprtk::ifunction<Real>(2), two_(std::move(f)) {}
        explicit Function(std::function<Real(Real, Real, Real)> f)
            : exprtk::ifunction<Real>(3), three_(std::move(f)) {}

        Real operator()(const Real& x) override { return one_(x); }
        Real operator()(const Real& x, const Real& y) override { return two_(x, y); }
        Real operator()(const Real& x, const Real& y, const Real& z) override { return three_(x, y, z); }

    private:
        std::function<Real(Real)> one_;
        std::function<Real(Real, Real)> two_;
        std::function<Real(Real, Real, Real)> three_;
    };

    /// pwl(x, x0, y0, x1, y1, ...): the straight lines through the points,
    /// the first and the last going on beyond them. table() ends in the
    /// values of the outer points instead, as the TABLE form of E and G does.
    class Table : public exprtk::ivararg_function<Real> {
    public:
        Table(std::string name, bool limits) : name_(std::move(name)), limits_(limits) {}

        Real operator()(const std::vector<Real>& arguments) override {
            const std::size_t points = (arguments.size() - 1) / 2;
            if (arguments.size() % 2 == 0 || points < (limits_ ? 1U : 2U)) {
                throw std::runtime_error(fmt::format("{} needs x and {} or more pairs of numbers", name_,
                                                     limits_ ? "one" : "two"));
            }
            const auto px = [&](std::size_t k) { return arguments[1 + 2 * k]; };
            const auto py = [&](std::size_t k) { return arguments[2 + 2 * k]; };
            // The x values increase, or all of them decrease
            const bool rises = points < 2 || px(1) > px(0);
            const auto after = [&](Real a, Real b) { return rises ? a > b : a < b; };
            for (std::size_t k = 1; k < points; ++k) {
                if (!after(px(k), px(k - 1))) {
                    throw std::runtime_error(fmt::format("{}: the x values of the points must all increase or all "
                                                         "decrease, and {:g} follows {:g}", name_, px(k), px(k - 1)));
                }
            }
            const Real x = arguments[0];
            if (limits_ && !after(x, px(0))) return py(0);
            if (limits_ && !after(px(points - 1), x)) return py(points - 1);
            std::size_t k = 1;
            while (k + 1 < points && !after(px(k), x)) ++k;
            return py(k - 1) + (py(k) - py(k - 1)) * ((x - px(k - 1)) / (px(k) - px(k - 1)));
        }

    private:
        std::string name_;
        bool limits_;
    };

    template <typename F>
    void add(const std::string& name, F f) {
        functions_.emplace(name, std::make_unique<Function>(std::function(std::move(f))));
    }

    std::map<std::string, std::unique_ptr<Function>> functions_;
    std::map<std::string, std::unique_ptr<Table>> tables_;
};

}  // namespace kirimaspice::util
