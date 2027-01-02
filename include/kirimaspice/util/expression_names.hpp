// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include "kirimaspice/core/types.hpp"
#include "kirimaspice/util/ascii.hpp"
#include "kirimaspice/util/string_utils.hpp"
#include <fmt/format.h>
#include <algorithm>
#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kirimaspice::util {

/// The expression in par('<expression>') or par({<expression>}), the way
/// SPICE writes an expression of signals where a line takes a signal;
/// nothing for other text
inline std::optional<std::string> par_expression(std::string_view text) {
    if (text.size() < 5 || !equals_icase(text.substr(0, 4), "par(") || text.back() != ')') return std::nullopt;
    const std::string inside = trim_copy(std::string(text.substr(4, text.size() - 5)));
    if (inside.size() < 3) return std::nullopt;
    std::size_t end = std::string::npos;  // of the quoted text that begins there
    if (inside.front() == '\'') {
        end = inside.find('\'', 1);
    } else if (inside.front() == '{') {
        int depth = 0;
        for (end = 0; end < inside.size(); ++end) {
            if (inside[end] == '{') ++depth;
            if (inside[end] == '}' && --depth == 0) break;
        }
    }
    if (end != inside.size() - 1) return std::nullopt;
    return inside.substr(1, inside.size() - 2);
}

/// Whether `name`(`inside`) is a signal: v(b), i(r1), with a part in AC vdb(b),
/// im(r1), and par('...'), also as dc1.v(b) of a command. Any other name is
/// that of a function, as f(x) or gm(x) of a .FUNC line, and so is im before
/// an expression: im(v(b)) is its imaginary part.
inline bool names_signal(std::string_view name, std::string_view inside) {
    if (const auto dot = name.rfind('.'); dot != std::string_view::npos) name.remove_prefix(dot + 1);
    if (name.empty()) return false;
    if (equals_icase(name, "par")) return true;
    if (!equals_icase(name.substr(0, 1), "v") && !equals_icase(name.substr(0, 1), "i")) return false;
    if (equals_icase(name, "im") && inside.contains('(')) return false;
    const auto part = name.substr(1);
    return part.empty() || equals_icase(part, "r") || equals_icase(part, "i") || equals_icase(part, "m") ||
           equals_icase(part, "p") || equals_icase(part, "db");
}

/// `expression` with its names replaced: a name before "(" by
/// `function_of` of it, and any other by the text that `text_of` gives, if
/// it gives one. The arguments of V( and I( and numbers with their scale
/// factors or units are kept as written.
inline std::string replace_names(
    const std::string& expression,
    const std::function<std::string(const std::string&)>& function_of,
    const std::function<std::optional<std::string>(const std::string&)>& text_of) {
    auto is_ident = [](char c) { return util::is_alnum(c) || c == '_'; };
    std::string out;
    std::size_t i = 0;
    while (i < expression.size()) {
        const char c = expression[i];
        if (util::is_digit(c) || (c == '.' && i + 1 < expression.size() &&
                                                            util::is_digit(expression[i + 1]))) {
            // A number, its exponent and its scale factor or unit
            std::size_t j = i;
            while (j < expression.size() &&
                   (util::is_digit(expression[j]) || expression[j] == '.')) ++j;
            if (j < expression.size() && (expression[j] == 'e' || expression[j] == 'E') && j + 1 < expression.size() &&
                (util::is_digit(expression[j + 1]) ||
                 ((expression[j + 1] == '+' || expression[j + 1] == '-') && j + 2 < expression.size() &&
                  util::is_digit(expression[j + 2])))) {
                j += 2;
                while (j < expression.size() && util::is_digit(expression[j])) ++j;
            }
            while (j < expression.size() && util::is_alpha(expression[j])) ++j;
            out.append(expression, i, j - i);
            i = j;
            continue;
        }
        if (!util::is_alpha(c) && c != '_') {
            out += c;
            ++i;
            continue;
        }
        std::size_t j = i;
        while (j < expression.size() && is_ident(expression[j])) ++j;
        const std::string name = expression.substr(i, j - i);
        std::size_t k = j;
        while (k < expression.size() && util::is_space(expression[k])) ++k;
        if (k < expression.size() && expression[k] == '(') {
            if (util::equals_icase(name, "V") || util::equals_icase(name, "I")) {
                // V(node[, node]) or I(source): its arguments as written
                const std::size_t close = expression.find(')', k);
                const std::size_t end = (close == std::string::npos) ? expression.size() : close + 1;
                out.append(expression, i, end - i);
                i = end;
                continue;
            }
            out += function_of(name);  // its arguments are read on
            i = j;
            continue;
        }
        out += text_of(name).value_or(name);
        i = j;
    }
    return out;
}

/// `expression` with the names of its functions replaced (replace_names)
inline std::string rename_functions(const std::string& expression,
                                    const std::function<std::string(const std::string&)>& function_of) {
    return replace_names(expression, function_of, [](const std::string&) { return std::nullopt; });
}

/// `expression` with each name that `text_of` gives a text for written as
/// that text; the names of functions are kept (replace_names)
inline std::string substitute_names(
    const std::string& expression,
    const std::function<std::optional<std::string>(const std::string&)>& text_of) {
    return replace_names(expression, [](const std::string& name) { return name; }, text_of);
}

/// `expression` with each name for which `value_of` gives a value written as
/// that value, in parentheses and with every digit of the double: the
/// parameters of a B source's expression, which is compiled later with its
/// node voltages (substitute_names)
inline std::string substitute_parameter_names(
    const std::string& expression,
    const std::function<std::optional<Real>(const std::string&)>& value_of) {
    return substitute_names(expression, [&](const std::string& name) -> std::optional<std::string> {
        const auto value = value_of(name);
        return value ? std::optional(fmt::format("({:.17g})", *value)) : std::nullopt;
    });
}

/// Substitute global .PARAM values without changing names inside V(...) or I(...).
inline std::string substitute_parameter_names(const std::string& expression,
                                              const std::map<std::string, Real>& parameters) {
    if (parameters.empty()) {
        return expression;
    }
    return util::substitute_parameter_names(expression, [&](const std::string& name) -> std::optional<Real> {
        for (const auto& [key, value] : parameters) {
            if (util::equals_icase(key, name)) {
                return value;
            }
        }
        return std::nullopt;
    });
}

/// Whether the text of a netlist line reads the value of `name`: it has the
/// name, in any case, as a whole word that is not the left side of NAME=value
inline bool reads_name(std::string_view text, std::string_view name) {
    const auto word = [](char c) { return util::is_alnum(c) || c == '_'; };
    for (std::size_t i = 0; i + name.size() <= text.size(); ++i) {
        const std::size_t end = i + name.size();
        if ((i > 0 && word(text[i - 1])) || (end < text.size() && word(text[end])) ||
            !equals_icase(text.substr(i, name.size()), name)) {
            continue;
        }
        const auto next = text.find_first_not_of(" \t", end);
        const bool assigned = next != std::string_view::npos && text[next] == '=' &&
                              (next + 1 == text.size() || text[next + 1] != '=');
        if (!assigned) return true;
    }
    return false;
}

/// Call visit(name) for each name that an expression reads the value of: every
/// name as ExprTk delimits it (a.b is one), except that of a function before
/// its parenthesis. The letters after a number belong to it, as in 10meg.
template <typename Visit>
void for_each_value_name(std::string_view expression, Visit visit) {
    const auto word = [](char c) { return is_alnum(c) || c == '_'; };
    for (std::size_t i = 0; i < expression.size();) {
        if (!word(expression[i])) {
            ++i;
            continue;
        }
        std::size_t end = i + 1;
        while (end < expression.size() && (word(expression[end]) || (expression[end] == '.' && end + 1 < expression.size() &&
                                                                     word(expression[end + 1])))) ++end;
        const auto next = expression.find_first_not_of(" \t", end);
        if (!is_digit(expression[i]) && (next == std::string_view::npos || expression[next] != '('))
            visit(expression.substr(i, end - i));
        i = end;
    }
}

/// A call in an expression: where its name begins, its opening parenthesis
/// and the closing one, npos without it
struct FunctionCall {
    std::size_t begin = 0;
    std::size_t open = 0;
    std::size_t end = std::string::npos;
};

/// The first call of `name` in `text` from `from` on: the name, in any case,
/// as a whole word followed by an opening parenthesis
inline std::optional<FunctionCall> find_function_call(const std::string& text, std::string_view name,
                                                      std::size_t from = 0) {
    auto word = [](char c) { return util::is_alnum(c) || c == '_'; };
    for (std::size_t i = from; i + name.size() <= text.size(); ++i) {
        if ((i > 0 && word(text[i - 1])) || !equals_icase(std::string_view(text).substr(i, name.size()), name)) {
            continue;
        }
        const auto open = text.find_first_not_of(" \t", i + name.size());
        if (open == std::string::npos || text[open] != '(') continue;
        FunctionCall call{i, open, std::string::npos};
        int depth = 0;
        for (std::size_t k = open; k < text.size(); ++k) {
            if (text[k] == '(') ++depth;
            if (text[k] == ')' && --depth == 0) {
                call.end = k;
                break;
            }
        }
        return call;
    }
    return std::nullopt;
}

/// The arguments of a call, the texts between its commas; none for f(). A
/// call without its closing parenthesis goes to the end of the text.
inline std::vector<std::string> call_arguments(const std::string& text, const FunctionCall& call) {
    std::vector<std::string> arguments(1);
    int depth = 0;
    for (std::size_t k = call.open + 1; k < std::min(call.end, text.size()); ++k) {
        if (text[k] == '(') ++depth;
        if (text[k] == ')') --depth;
        if (text[k] == ',' && depth == 0) arguments.emplace_back();
        else arguments.back() += text[k];
    }
    if (arguments.size() == 1 && trim_copy(arguments.front()).empty()) arguments.clear();
    return arguments;
}

/// A function that a .FUNC line defines
struct FunctionDefinition {
    std::string name;
    std::vector<std::string> arguments;
    std::string body;  ///< inside the outer braces
};

/// The definition of a line .FUNC <name>(<argument>, ...) {<body>}, the
/// keyword in any case; nothing if it is not in this form
inline std::optional<FunctionDefinition> read_function_definition(const std::string& line) {
    constexpr std::string_view kKeyword = ".FUNC";
    const std::string text = trim_copy(line);
    if (!starts_with_icase(text, kKeyword)) return std::nullopt;
    const std::size_t open = text.find('(');
    const std::size_t close = text.find(')');
    if (open == std::string::npos || close == std::string::npos || close < open) return std::nullopt;
    const std::size_t brace = text.find('{', close);
    const std::size_t last = text.rfind('}');
    if (brace == std::string::npos || last == std::string::npos || last < brace) return std::nullopt;
    FunctionDefinition out;
    out.name = trim_copy(text.substr(kKeyword.size(), open - kKeyword.size()));
    if (out.name.empty()) return std::nullopt;
    out.body = text.substr(brace + 1, last - brace - 1);
    for (const auto& argument : call_arguments(text, {0, open, close})) out.arguments.push_back(trim_copy(argument));
    return out;
}

/// Whether `text` calls `name`
inline bool calls_function(const std::string& text, std::string_view name) {
    return find_function_call(text, name).has_value();
}

}  // namespace kirimaspice::util
