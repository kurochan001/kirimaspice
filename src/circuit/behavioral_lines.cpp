// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/circuit/behavioral_lines.cpp
#include "kirimaspice/circuit/behavioral_lines.hpp"

#include "kirimaspice/circuit/rational_function.hpp"
#include "kirimaspice/util/ascii.hpp"

#include "kirimaspice/util/expression_names.hpp"
#include "kirimaspice/util/string_utils.hpp"
#include "kirimaspice/util/time_functions.hpp"

#include <fmt/format.h>
#include <fmt/ranges.h>

#include <algorithm>
#include <array>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace kirimaspice::circuit {
namespace {

/// The .FUNC functions whose bodies read the solution, the time or the
/// temperature, or call a function over the time (util::kTimeFunctions),
/// themselves or in another function. Their calls are written out, so that V()
/// is a node of the place that calls and each call of ddt() has a history of
/// its own, as in ngspice-47. This
/// is not possible for a function that calls itself.
class SolutionFunctions {
public:
    SolutionFunctions() = default;
    explicit SolutionFunctions(const std::string& netlist);

    /// `expression` with these calls written out: each name of an argument in
    /// the body is the text of the argument. A name in V() or I() is that of a
    /// node or an element, also if an argument has it (ngspice-47).
    std::string written_out(std::string expression) const;

private:
    static constexpr std::size_t kMaxLength = 1'000'000;
    std::vector<util::FunctionDefinition> functions_;
    std::vector<std::string> without_end_;  ///< Those that call themselves
};

bool is_blank(char c) { return util::is_space(c); }
bool is_word(char c) { return util::is_alnum(c) || c == '_'; }

/// Reads a line from the left
class LineReader {
public:
    explicit LineReader(std::string_view text) : text_(text) { skip_blanks(); }

    bool at_end() const { return at_ >= text_.size(); }
    char next() const { return at_end() ? '\0' : text_[at_]; }
    std::string_view rest() const { return text_.substr(at_); }

    /// The next word: up to a blank
    std::string word() {
        const std::size_t first = at_;
        while (!at_end() && !is_blank(text_[at_])) ++at_;
        std::string out(text_.substr(first, at_ - first));
        skip_blanks();
        return out;
    }

    /// The next word or NAME=value, in one word: blanks may stand around its
    /// '=' and in the braces of its value
    std::string assignment() {
        const auto part = [&] {
            std::string out;
            while (!at_end() && !is_blank(text_[at_]) && text_[at_] != '=') {
                const std::size_t first = at_;
                if (const auto inside = text_[at_] == '{' ? braces() : std::nullopt) {
                    out += "{" + *inside + "}";
                    if (is_blank(text_[at_ - 1])) break;
                } else {
                    at_ = first + 1;
                    out += text_[first];
                }
            }
            skip_blanks();
            return out;
        };
        std::string out = part();
        if (!out.empty() && take('=')) out += "=" + part();
        return out;
    }

    /// Everything up to the character, which stays
    std::string word_until(char c) {
        const std::size_t first = at_;
        while (!at_end() && text_[at_] != c) ++at_;
        return std::string(text_.substr(first, at_ - first));
    }

    /// Whether the name comes next, as a whole word in either case; if so it is read
    bool take_name(std::string_view name) {
        if (!util::starts_with_icase(rest(), name)) return false;
        const std::size_t end = at_ + name.size();
        if (end < text_.size() && is_word(text_[end])) return false;
        at_ = end;
        skip_blanks();
        return true;
    }

    bool take(char c) {
        if (next() != c) return false;
        ++at_;
        skip_blanks();
        return true;
    }

    /// What the braces that open here hold, or nothing without their end
    std::optional<std::string> braces() {
        int depth = 0;
        for (std::size_t k = at_; k < text_.size(); ++k) {
            if (text_[k] == '{') ++depth;
            if (text_[k] == '}' && --depth == 0) {
                std::string out(text_.substr(at_ + 1, k - at_ - 1));
                at_ = k + 1;
                skip_blanks();
                return out;
            }
        }
        return std::nullopt;
    }

private:
    void skip_blanks() {
        while (!at_end() && is_blank(text_[at_])) ++at_;
    }

    std::string_view text_;
    std::size_t at_ = 0;
};

/// Two nodes, written <a> <b> or (<a>,<b>)
struct NodePair {
    std::string first, second;
    bool in_brackets = false;
};
NodePair read_nodes(LineReader& reader) {
    NodePair out;
    LineReader inside = reader;
    if (inside.take('(')) {
        std::string text(inside.rest().substr(0, inside.rest().find(')')));
        if (text.size() < inside.rest().size()) {
            std::replace(text.begin(), text.end(), ',', ' ');
            LineReader names(text);
            out.first = names.word();
            out.second = names.word();
            if (!out.second.empty() && names.at_end()) {
                (void)inside.word_until(')');
                (void)inside.take(')');
                reader = inside;
                out.in_brackets = true;
                return out;
            }
        }
    }
    out.first = reader.word();
    out.second = reader.word();
    return out;
}

/// The parameters that may stand beside the expression, <name>=<value>
constexpr std::array<std::string_view, 11> kParameters{
    "m", "tc1", "tc2", "temp", "dtemp", "reciproctc", "reciprocm", "noisy", "ac", "scale", "ic"};

/// The parameters at the end of `text`, each with one value, are taken from
/// it and returned as <name>=<value>, in their order. `own` is another one,
/// which the form of the line has.
std::vector<std::string> take_parameters(std::string& text, std::string_view own = {}) {
    std::vector<std::string> out;
    for (;;) {
        std::size_t end = text.size();
        while (end > 0 && is_blank(text[end - 1])) --end;
        text.resize(end);
        // The value: a brace group, or a word without brackets
        std::size_t first = end;
        if (end > 0 && text[end - 1] == '}') {
            int depth = 0;
            while (first > 0) {
                --first;
                if (text[first] == '}') ++depth;
                if (text[first] == '{' && --depth == 0) break;
            }
        } else {
            const auto ends_word = [](char c) {
                return is_blank(c) || std::string_view("=(){},").find(c) != std::string_view::npos;
            };
            while (first > 0 && !ends_word(text[first - 1])) --first;
        }
        std::size_t equals = first;
        while (equals > 0 && is_blank(text[equals - 1])) --equals;
        if (first == end || equals == 0 || text[equals - 1] != '=') return out;
        std::size_t name_end = --equals;
        while (name_end > 0 && is_blank(text[name_end - 1])) --name_end;
        std::size_t name = name_end;
        while (name > 0 && is_word(text[name - 1])) --name;
        const std::string_view written = std::string_view(text).substr(name, name_end - name);
        const auto is_written = [&](std::string_view parameter) { return util::equals_icase(parameter, written); };
        const bool known = is_written(own) || std::any_of(kParameters.begin(), kParameters.end(), is_written);
        if (!known || (name > 0 && !is_blank(text[name - 1]) && text[name - 1] != '}')) return out;
        out.insert(out.begin(), fmt::format("{}={}", written, text.substr(first, end - first)));
        text.resize(name);
    }
}

std::string without_braces(std::string text) {
    std::replace(text.begin(), text.end(), '{', '(');
    std::replace(text.begin(), text.end(), '}', ')');
    return util::trim_copy(text);
}

/// The expression at the reader's place and the parameters after it. An
/// expression in braces ends with them if only parameters follow.
struct Expression {
    std::string text;
    std::vector<std::string> parameters;
};
std::optional<Expression> read_expression(const LineReader& reader) {
    Expression out;
    std::string text(reader.rest());
    out.parameters = take_parameters(text);
    if (std::count(text.begin(), text.end(), '{') != std::count(text.begin(), text.end(), '}')) return std::nullopt;
    LineReader whole(text);
    if (whole.next() == '{') {
        LineReader inside(text);
        const auto held = inside.braces();
        if (held && inside.at_end()) text = *held;
    }
    out.text = without_braces(text);
    if (out.text.empty()) return std::nullopt;
    return out;
}

/// The numbers of a table, which may be written with any brackets and commas
std::optional<std::vector<std::string>> read_numbers(std::string points) {
    std::vector<std::string> numbers;
    std::replace_if(points.begin(), points.end(), [](char c) { return c == '(' || c == ')' || c == ','; }, ' ');
    LineReader list(points);
    while (!list.at_end()) {
        if (list.next() == '{') {
            const auto held = list.braces();
            if (!held) return std::nullopt;
            numbers.push_back("(" + without_braces(*held) + ")");
            continue;
        }
        numbers.push_back(list.word());
    }
    return numbers;
}

/// TABLE {x} = (x0, y0) (x1, y1) ...: a call of table()
std::optional<Expression> read_table(const std::string& x, LineReader reader) {
    (void)reader.take('=');
    std::string points(reader.rest());
    Expression out;
    out.parameters = take_parameters(points);
    const auto numbers = read_numbers(points);
    if (!numbers || numbers->empty() || numbers->size() % 2 != 0) return std::nullopt;
    out.text = fmt::format("table({}, {})", x, fmt::join(*numbers, ", "));
    return out;
}

/// FREQ {x} = [DB|MAG] [DEG|RAD] [R_I] (f0, m0, p0) (f1, m1, p1) ...
/// [DELAY=<t>], the sign or not: a call of kFrequencyTable
std::optional<Expression> read_frequency_table(LineReader reader) {
    const auto x = reader.braces();
    if (!x) return std::nullopt;
    (void)reader.take('=');
    int format = 0;
    for (;;) {
        if (reader.take_name("DB")) format &= ~kPlainMagnitude;
        else if (reader.take_name("DEG")) format &= ~kRadians;
        else if (reader.take_name("MAG")) format |= kPlainMagnitude;
        else if (reader.take_name("RAD")) format |= kRadians;
        else if (reader.take_name("R_I")) format |= kRealAndImaginary;
        else break;
    }
    std::string points(reader.rest());
    Expression out;
    std::string delay = "0";
    for (const auto& parameter : take_parameters(points, "delay")) {
        const std::size_t equals = parameter.find('=');
        if (util::equals_icase(parameter.substr(0, equals), "delay")) delay = without_braces(parameter.substr(equals + 1));
        else out.parameters.push_back(parameter);
    }
    const auto numbers = read_numbers(points);
    if (!numbers || numbers->empty() || numbers->size() % 3 != 0) return std::nullopt;
    out.text = fmt::format("{}(({}), {}, {}, {})", kFrequencyTable, without_braces(*x), format, delay,
                           fmt::join(*numbers, ", "));
    return out;
}

/// LAPLACE {x} = {H}, the sign or not: a call of laplace()
std::optional<Expression> read_laplace(LineReader reader) {
    const auto x = reader.braces();
    if (!x) return std::nullopt;
    (void)reader.take('=');
    auto out = read_expression(reader);
    if (out) out->text = fmt::format("laplace({}, {})", without_braces(*x), out->text);
    return out;
}

/// Call `use` with the place of the second argument of each laplace() in
/// `expression`, which `use` may change; it returns how long it is then
template <class Use>
void for_each_transfer_function(std::string& expression, Use use) {
    std::size_t from = 0;
    while (const auto call = util::find_function_call(expression, "laplace", from)) {
        from = call->open + 1;
        const auto arguments = util::call_arguments(expression, *call);
        if (call->end == std::string::npos || arguments.size() != 2) continue;  // an error where it is parsed
        const std::size_t first = call->end - arguments[1].size();
        use(first, arguments[1].size());
    }
}

/// `expression` with kLaplaceVariable for the s of its transfer functions
std::string with_laplace_variable(std::string expression) {
    for_each_transfer_function(expression, [&](std::size_t first, std::size_t length) {
        expression.replace(first, length,
                           util::substitute_names(expression.substr(first, length), [](const std::string& name) {
                               return util::equals_icase(name, "s") ? std::optional(std::string(kLaplaceVariable))
                                                                    : std::nullopt;
                           }));
    });
    return expression;
}

/// Whether an expression names `wanted`, but for the nodes in V( and I(
bool names(const std::string& expression, std::string_view wanted) {
    bool found = false;
    (void)util::substitute_names(expression, [&](const std::string& name) {
        found = found || util::equals_icase(name, wanted);
        return std::optional<std::string>();
    });
    return found;
}

/// Whether an expression reads the solution, the time or the frequency: it
/// calls V( or I(, or names TIME or HERTZ
bool reads_solution(const std::string& expression) {
    bool found = names(expression, "time") || names(expression, "hertz");
    for (std::size_t k = 0; k + 1 < expression.size() && !found; ++k) {
        const char c = util::to_upper(expression[k]);
        if ((c != 'V' && c != 'I') || (k > 0 && is_word(expression[k - 1]))) continue;
        found = expression[k + 1] == '(';
    }
    return found;
}

SolutionFunctions::SolutionFunctions(const std::string& netlist) {
    std::vector<util::FunctionDefinition> all;
    std::istringstream input(netlist);
    std::string line;
    bool inside_control = false;
    std::getline(input, line);  // the title
    while (std::getline(input, line)) {
        util::trim_inplace(line);
        if (line.empty() || line.front() != '.') continue;
        if (util::starts_with_icase(line, ".CONTROL")) inside_control = true;
        if (util::starts_with_icase(line, ".ENDC")) inside_control = false;
        if (inside_control || !util::starts_with_icase(line, ".FUNC")) continue;
        auto definition = util::read_function_definition(line);
        if (!definition) continue;  // an error where the parser reads the line
        std::erase_if(all, [&](const auto& earlier) { return util::equals_icase(earlier.name, definition->name); });
        definition->body = without_braces(definition->body);
        all.push_back(std::move(*definition));
    }

    const auto calls = [&](std::size_t caller, std::size_t called) {
        return util::calls_function(all[caller].body, all[called].name);
    };
    // The functions called by each, in it or in another
    std::vector<std::set<std::size_t>> reached(all.size());
    for (std::size_t f = 0; f < all.size(); ++f) {
        std::vector<std::size_t> open{f};
        while (!open.empty()) {
            const std::size_t caller = open.back();
            open.pop_back();
            for (std::size_t g = 0; g < all.size(); ++g) {
                if (calls(caller, g) && reached[f].insert(g).second) open.push_back(g);
            }
        }
    }
    const auto over_time = [&](const std::string& body) {
        return std::ranges::any_of(util::kTimeFunctions, [&](const auto& form) {
            return util::calls_function(body, form.name) &&
                   std::ranges::none_of(all, [&](const auto& own) { return util::equals_icase(own.name, form.name); });
        });
    };
    const auto reads = [&](std::size_t f) {
        return reads_solution(all[f].body) || names(all[f].body, "temper") || over_time(all[f].body) ||
               util::calls_function(all[f].body, "laplace");
    };
    const auto recursive = [&](std::size_t f) { return reached[f].contains(f); };
    for (std::size_t f = 0; f < all.size(); ++f) {
        if (!reads(f) && std::ranges::none_of(reached[f], reads)) continue;
        if (recursive(f)) without_end_.push_back(all[f].name);
        else functions_.push_back(all[f]);
    }
}

std::string SolutionFunctions::written_out(std::string expression) const {
    for (bool found = true; found;) {
        found = false;
        for (const auto& function : functions_) {
            std::size_t from = 0;
            while (const auto call = util::find_function_call(expression, function.name, from)) {
                from = call->open;
                if (call->end == std::string::npos) break;
                const auto arguments = util::call_arguments(expression, *call);
                if (arguments.size() != function.arguments.size()) continue;  // an error where it is compiled
                const auto body = util::substitute_names(
                    function.body, [&](const std::string& name) -> std::optional<std::string> {
                        for (std::size_t k = 0; k < arguments.size(); ++k) {
                            if (util::equals_icase(function.arguments[k], name)) {
                                return "(" + util::trim_copy(arguments[k]) + ")";
                            }
                        }
                        return std::nullopt;
                    });
                expression.replace(call->begin, call->end + 1 - call->begin, "(" + body + ")");
                if (expression.size() > kMaxLength) {
                    throw std::runtime_error(fmt::format(
                        "an expression has more than {} characters when the calls of .FUNC {} are written out",
                        kMaxLength, function.name));
                }
                from = call->begin;
                found = true;
            }
        }
    }
    for (const auto& name : without_end_) {
        if (!util::calls_function(expression, name)) continue;
        throw std::runtime_error(fmt::format(
            ".FUNC {} calls itself, and reads a voltage, a current, TIME, TEMPER, ddt(), sdt() or delay()", name));
    }
    return expression;
}

std::string behavioral_line(const std::string& line, const SolutionFunctions& functions) {
    LineReader reader(line);
    const char letter = util::to_upper(reader.next());
    if (std::string_view("BEGRCL").find(letter) == std::string_view::npos) return line;
    const std::string name = reader.word();
    const NodePair output = read_nodes(reader);
    if (reader.at_end()) return line;

    std::string form;
    std::optional<Expression> expression;
    if (letter == 'B') {
        // Parameters may stand before V= or I= too
        std::vector<std::string> before;
        for (;;) {
            const bool voltage = util::starts_with_icase(reader.rest(), "V");
            LineReader after = reader;
            if (after.take_name(voltage ? "V" : "I") && after.take('=')) {
                form = voltage ? "V" : "I";
                expression = read_expression(after);
                break;
            }
            const std::string word = reader.word();
            if (word.empty() || word.find('=') == std::string::npos) return line;
            before.push_back(word);
        }
        if (expression) expression->parameters.insert(expression->parameters.begin(), before.begin(), before.end());
    } else if (letter == 'E' || letter == 'G') {
        form = letter == 'E' ? "V" : "I";
        LineReader after = reader;
        if (after.take_name("VALUE") || after.take_name(letter == 'E' ? "VOL" : "CUR")) {
            if (after.take('=') || after.next() == '{') expression = read_expression(after);
        } else if (after.take_name("LAPLACE") && (after.take('=') || after.next() == '{')) {
            expression = read_laplace(after);
        } else if (after = reader; after.take_name("FREQ") && (after.take('=') || after.next() == '{')) {
            expression = read_frequency_table(after);
        } else if (after = reader; after.take_name("TABLE") && (after.take('=') || after.next() == '{')) {
            if (after.next() == '{') {
                if (const auto x = after.braces()) expression = read_table(without_braces(*x), after);
            }
        } else {
            after = reader;
            const NodePair control = read_nodes(after);
            if (after.take_name("TABLE") && (after.next() == '=' || after.next() == '(')) {
                expression = read_table(fmt::format("V({},{})", control.first, control.second), after);
            } else if (output.in_brackets || control.in_brackets) {
                return fmt::format("{} {} {} {} {} {}", name, output.first, output.second, control.first,
                                   control.second, after.rest());
            }
        }
    } else {
        form = std::string(1, letter);
        LineReader after = reader;
        bool named = false;
        std::vector<std::string> before;
        if (letter == 'C' && after.take_name("Q") && after.take('=')) {
            form = "Q";
            named = true;
        } else {
            after = reader;
            named = after.take_name(form) && after.take('=');
            if (!named) after = reader;
            // Its card, L and W may stand before the value of a resistor
            for (LineReader at = reader; letter == 'R' && !named && !at.at_end() && at.next() != '{';) {
                const std::string word = at.assignment();
                if (word.empty()) break;
                before.push_back(word);
                LineReader value = at;
                named = value.take_name(form) && value.take('=');
                if (named) after = value;
            }
        }
        if (letter == 'R' && named && after.next() == '{') {
            // or behind it
            LineReader at = after;
            const auto held = at.braces();
            std::vector<std::string> behind;
            while (!at.at_end()) {
                behind.push_back(at.assignment());
                if (behind.back().empty() || !is_word(behind.back().front()) || util::is_digit(behind.back().front())) break;
            }
            if (held && at.at_end()) {
                expression = Expression{without_braces(*held), std::move(behind)};
            }
        }
        if (!expression && (named || after.next() == '{')) expression = read_expression(after);
        if (expression) expression->parameters.insert(expression->parameters.begin(), before.begin(), before.end());
    }
    if (!expression) return line;
    expression->text = with_laplace_variable(functions.written_out(expression->text));
    if (std::string_view("RCL").find(form) != std::string_view::npos && !reads_solution(expression->text)) return line;
    std::string out = fmt::format("{} {} {}", name, output.first, output.second);
    for (const auto& parameter : expression->parameters) out += " " + parameter;
    return fmt::format("{} {}={{{}}}", out, form, expression->text);
}

} // namespace

std::string behavioral_line(const std::string& line) { return behavioral_line(line, {}); }

std::optional<BehavioralForm> behavioral_form(const std::vector<std::string>& tokens, char letter) {
    if (tokens.size() < 4) return std::nullopt;
    const std::string& last = tokens.back();
    if (last.size() < 5 || last[1] != '=' || last[2] != '{' || last.back() != '}') return std::nullopt;
    std::string_view kinds;
    switch (letter) {
        case 'B': kinds = "VI"; break;
        case 'E': kinds = "V"; break;
        case 'G': kinds = "I"; break;
        case 'R': kinds = "R"; break;
        case 'C': kinds = "CQ"; break;
        case 'L': kinds = "L"; break;
        default: return std::nullopt;
    }
    if (kinds.find(last[0]) == std::string_view::npos) return std::nullopt;
    BehavioralForm form{last[0], last.substr(3, last.size() - 4)};
    if (std::string_view("RCL").find(form.kind) != std::string_view::npos && !reads_solution(form.expression)) {
        return std::nullopt;
    }
    return form;
}

void set_behavioral_expression(std::vector<std::string>& tokens, const std::string& expression) {
    tokens.back() = fmt::format("{}={{{}}}", tokens.back().front(), expression);
}

bool values_read_temperature(const std::string& netlist) {
    std::istringstream input(netlist);
    std::string line;
    std::getline(input, line);  // the title
    while (std::getline(input, line)) {
        const std::size_t first = line.find_first_not_of(" \t");
        if (first == std::string::npos || line[first] == '*' || !names(line, "temper")) continue;
        const auto tokens = util::split_netlist_line(line);
        const char letter = util::to_upper(line[first]);
        auto form = behavioral_form(tokens, letter);
        if (!form) return true;
        // A transfer function is one of numbers, and so is a table of FREQ
        bool found = false;
        if (const auto call = util::find_function_call(form->expression, kFrequencyTable, 0)) {
            const auto arguments = util::call_arguments(form->expression, *call);
            for (std::size_t k = 1; k < arguments.size(); ++k) found = found || names(arguments[k], "temper");
        }
        for_each_transfer_function(form->expression, [&](std::size_t at, std::size_t length) {
            found = found || names(form->expression.substr(at, length), "temper");
        });
        if (found) return true;
        // Its other words, such as TC1={...}, are values
        for (std::size_t k = 0; k + 1 < tokens.size(); ++k) {
            if (names(tokens[k], "temper")) return true;
        }
    }
    return false;
}

std::string behavioral_lines(const std::string& netlist) {
    const SolutionFunctions functions(netlist);
    std::istringstream input(netlist);
    std::string out;
    out.reserve(netlist.size());
    std::string line;
    std::size_t number = 0;
    bool inside_control = false;
    while (std::getline(input, line)) {
        ++number;
        const std::size_t first = line.find_first_not_of(" \t");
        const bool directive = first != std::string::npos && line[first] == '.';
        const auto is = [&](std::string_view name) {
            return directive && util::starts_with_icase(std::string_view(line).substr(first), name);
        };
        if (is(".CONTROL")) inside_control = true;
        try {
            out += number == 1 || inside_control || directive ? line : behavioral_line(line, functions);
        } catch (const std::runtime_error& e) {
            throw LineError(e.what(), number);
        }
        out += '\n';
        if (is(".ENDC")) inside_control = false;
    }
    return out;
}

} // namespace kirimaspice::circuit
