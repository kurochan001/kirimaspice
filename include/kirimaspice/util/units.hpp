// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include "kirimaspice/core/types.hpp"
#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstddef>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <stdexcept>
#include <system_error>
#include <vector>

namespace kirimaspice::util {

inline std::string upper_letters(std::string_view part) {
    std::string out(part);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return out;
}

// The decimal number at the start of a text. All numbers of a netlist are read
// here and written by write_number, whatever locale a host program sets with
// setlocale. strtod and printf follow it: with a decimal comma 1.5 ends at the
// point, and max(x, 1500u) is given three arguments, max(x, 0,0015).
struct LeadingNumber {
    Real value = 0.0;
    std::size_t length = 0;  // characters read, 0 if the text starts with no number
    bool in_range = true;    // false for 1e400 and 1e-400
};
inline LeadingNumber read_leading_number(std::string_view text) {
    // from_chars takes a minus sign but not a leading plus.
    const std::size_t plus = text.starts_with('+') && !text.starts_with("+-") ? 1 : 0;
    LeadingNumber number;
    const char* first = text.data() + plus;
    const auto [end, error] = std::from_chars(first, text.data() + text.size(), number.value);
    if (end != first) number.length = static_cast<std::size_t>(end - text.data());
    number.in_range = error != std::errc::result_out_of_range;
    return number;
}

// A value with a number of significant digits, as %.*g writes it in the C locale
inline std::string write_number(Real value, int digits) {
    char buffer[40];
    const auto written = std::to_chars(buffer, buffer + sizeof buffer, value, std::chars_format::general, digits);
    return {buffer, written.ptr};
}

// The scale factors, and the units that may follow a number and its scale factor
inline constexpr std::string_view kScaleFactors[] = {"T", "G", "MEG", "K", "MIL", "M", "U", "N", "P", "F", "A"};
inline bool is_unit(std::string_view text) {
    static constexpr std::string_view units[] = {"OHM", "OHMS", "F",   "FARAD", "H",    "HENRY", "V", "VOLT", "VOLTS",
                                                 "A", "AMP", "AMPS", "W",   "WATT",  "S",    "SEC",   "HZ", "M"};
    return std::find(std::begin(units), std::end(units), upper_letters(text)) != std::end(units);
}

// A number with a scale factor, or R, in the place of its decimal point, the
// code for resistances and capacitances, with the decimal point written: 4k7
// as 4.7k, 4R7 as 4.7R, 1meg5ohm as 1.5megohm. Before the letters stands a
// whole number, behind them digits and then at most a unit: other letters,
// 10u2x, are taken for a slip of the pen. Nothing for any other text, such as
// 1.2k3 or 3V3.
inline std::optional<std::string> with_decimal_point(std::string_view text) {
    const auto end_of = [&](std::size_t i, auto&& kind) {
        while (i < text.size() && kind(static_cast<unsigned char>(text[i])) != 0) ++i;
        return i;
    };
    const auto digit = [](unsigned char c) { return std::isdigit(c); };
    const auto letter = [](unsigned char c) { return std::isalpha(c); };

    const std::size_t first = !text.empty() && (text[0] == '+' || text[0] == '-') ? 1 : 0;
    const std::size_t point = end_of(first, digit);
    const std::size_t fraction = end_of(point, letter);
    const std::size_t unit = end_of(fraction, digit);
    if (point == first || unit == fraction) return std::nullopt;

    const std::string factor = upper_letters(text.substr(point, fraction - point));
    if ((factor != "R" && std::find(std::begin(kScaleFactors), std::end(kScaleFactors), factor) == std::end(kScaleFactors)) ||
        (unit < text.size() && !is_unit(text.substr(unit)))) {
        return std::nullopt;
    }

    std::string out(text.substr(0, point));
    out += '.';
    out += text.substr(fraction, unit - fraction);
    out += factor;
    out += text.substr(unit);
    return out;
}

// Labels for the values of a sweep: six digits, as the tables have them, or as many as tell
// different values apart, 1.000001 and 1.000002
inline std::map<Real, std::string> distinct_labels(const std::vector<Real>& values) {
    std::map<Real, std::string> labels;
    for (const Real value : values) labels[value];
    for (int digits = 6; digits <= 17; ++digits) {
        std::set<std::string> different;
        for (auto& [value, label] : labels) {
            label = write_number(value, digits);
            different.insert(label);
        }
        if (different.size() == labels.size()) break;
    }
    return labels;
}

// Whether the whole text is a number as a circuit has it: behind the digits at most a
// scale factor and one of the units, 500mV, 1e-3, 2megohm and 4k7, but not 2nd or 3x
inline bool is_number_with_unit(std::string_view text) {
    if (with_decimal_point(text)) return true;
    if (text.find_first_of("0123456789") == std::string_view::npos || text.find_first_of("xX") != std::string_view::npos) return false;
    const std::size_t length = read_leading_number(text).length;
    if (length == 0) return false;
    const std::string letters = upper_letters(text.substr(length));
    if (letters.empty() || is_unit(letters)) return true;
    return std::any_of(std::begin(kScaleFactors), std::end(kScaleFactors), [&](std::string_view factor) {
        return letters.starts_with(factor) && (letters.size() == factor.size() || is_unit(std::string_view(letters).substr(factor.size())));
    });
}

// Parse a numeric value with an optional scale factor
// (docs/spec/NETLIST_CONVENTIONS.md, rule 1, as in ngspice):
// - Scale factors, in any case: T 1e12, G 1e9, MEG 1e6, K 1e3, MIL 25.4e-6,
//   M 1e-3, U 1e-6, N 1e-9, P 1e-12, F 1e-15, A 1e-18. M is milli whatever
//   its case; mega is MEG.
// - Letters after the number that are not a scale factor, and letters after a
//   scale factor, are ignored: "10mA" -> 0.01, "1kHz" -> 1000, "10MHz" -> 0.01.
// - A scale factor or R may stand in the place of the decimal point: "4k7" is
//   4.7k and "4R7" 4.7 (with_decimal_point), as LTspice's help has it for the
//   scale factors and as ngspice-47 reads R and C lines in its LT mode; else
//   ngspice-47 drops the last digit, 4k (run 2026-12-26).
// - Anything else after the number is an error, not dropped: "2*1k", "1.5.3k",
//   "1.2k3" and "2k_x" are not numbers (ngspice-47 stops on the first and reads
//   the others as 1.5, 1.2k and 2k). A token that is not a number may be an
//   expression, which the caller evaluates.
// - Handles scientific notation (1e-3) and leading +/-, trims surrounding whitespace.
// - Combine powers of ten with the decimal exponent before conversion.
//   Rounding 1e-6 to double and then multiplying by 5 gives the neighbour
//   of 5e-6, so 5u would differ from the default BSIM width and length.
inline Real parse_value_with_unit(std::string_view str) {
    // Trim whitespace
    auto l = str.find_first_not_of(" \t\r\n");
    auto r = str.find_last_not_of(" \t\r\n");
    if (l == std::string_view::npos) {
        throw std::runtime_error("Invalid number format: empty");
    }
    str = str.substr(l, r - l + 1);

    std::string s(str);

    // Split numeric and suffix at the first non-number/non-exponent character
    bool in_exponent = false;
    bool at_start = true;  // Track if we're at the start of the number
    auto it = s.begin();
    for (; it != s.end(); ++it) {
        char c = *it;
        if (std::isdigit(static_cast<unsigned char>(c)) || c == '.') {
            at_start = false;
            continue;
        }
        // Allow leading +/- sign at the very start
        if (at_start && (c == '+' || c == '-')) {
            at_start = false;
            continue;
        }
        if (c == 'e' || c == 'E') {
            in_exponent = true;
            at_start = false;
            continue;
        }
        if (in_exponent && (c == '+' || c == '-')) {
            in_exponent = false; // sign consumed, keep parsing exponent digits
            continue;
        }
        // First character after the numeric/exponent part
        break;
    }

    std::string num_part(s.begin(), it);
    const auto suffix = upper_letters(str.substr(num_part.size()));

    if (num_part.empty()) {
        throw std::runtime_error("Invalid number format: '" + s + "' has no digits");
    }

    int power = 0;
    const bool mil = suffix.starts_with("MIL");
    if (suffix.starts_with("MEG")) {
        power = 6;
    } else if (!suffix.empty() && !mil) {
        switch (suffix.front()) {
            case 'T': power = 12; break;
            case 'G': power = 9; break;
            case 'K': power = 3; break;
            case 'M': power = -3; break;
            case 'U': power = -6; break;
            case 'N': power = -9; break;
            case 'P': power = -12; break;
            case 'F': power = -15; break;
            case 'A': power = -18; break;
        }
    }
    if (power != 0) {
        // Trailing E's are letters, not part of the exponent.
        while (num_part.ends_with('e') || num_part.ends_with('E')) num_part.pop_back();
        int exponent = 0;
        if (const auto e = num_part.find_first_of("eE"); e != std::string::npos) {
            // from_chars takes a minus sign but not a leading plus.
            const char* first = num_part.data() + e + 1;
            const char* last = num_part.data() + num_part.size();
            if (first != last && *first == '+') ++first;
            const auto [end, error] = std::from_chars(first, last, exponent);
            if (error != std::errc{} || end != last) {
                throw std::runtime_error("Invalid exponent in number: " + s);
            }
            num_part.resize(e);
        }
        num_part += 'e';
        num_part += std::to_string(static_cast<long long>(exponent) + power);
    }

    const auto [value, length, in_range] = read_leading_number(num_part);
    if (!in_range) {
        throw std::runtime_error("Number overflow/underflow: " + num_part);
    }
    if (length == 0) {
        throw std::runtime_error("Invalid number format: " + num_part);
    }

    // What is left of the numeric part ("1.5.3" leaves ".3"; "1e"
    // leaves "e") belongs with the suffix, and only letters may follow the
    // number: a scale factor and a unit
    const std::string rest = num_part.substr(length) + suffix;
    if (!std::all_of(rest.begin(), rest.end(),
                     [](unsigned char c) { return std::isalpha(c) != 0; })) {
        if (const auto decimal = with_decimal_point(s)) {
            return parse_value_with_unit(*decimal);
        }
        throw std::runtime_error("Invalid number format: '" + s +
                                 "' (only a scale factor and a unit, letters, may follow the number)");
    }

    // MIL is the only scale factor that is not a power of ten.
    return mil ? value * 25.4e-6 : value;
}

// The value of a .PARAM assignment: an expression in braces; a number with
// an optional scale factor (parse_value_with_unit); or else an expression
// without braces, as ngspice-47 reads ".param r = 2*1000" (r = 2000), not the
// number at its start. evaluate(expression) gives the value of an
// expression, or throws. The .PARAM lines of the top level
// (parse_param_directive) and of a subcircuit body
// (SubcircuitDefinition::substitute_parameters) read their values here.
template <typename Evaluate>
Real read_parameter_value(const std::string& text, Evaluate&& evaluate) {
    if (text.size() >= 2 && text.front() == '{' && text.back() == '}') {
        return evaluate(text.substr(1, text.size() - 2));
    }
    try {
        return parse_value_with_unit(text);
    } catch (const std::runtime_error&) {
        return evaluate(text);
    }
}

/// An expression with each number that carries a SPICE scale factor or unit
/// (2*1k, 1.5meg, 10uF, 4k7) written as its plain value, as ngspice-47 reads
/// numbers in expressions (2*1k is 2000 there, run 2026-11-21), so that
/// ExprTk, which has no scale factors, can compile it. Names, digits within
/// them (n1, x1k) included, and numbers without a suffix are kept as written.
/// Letters after a number and all that follows them without a break are one
/// word with it, read by parse_value_with_unit, which throws on 10u2x or
/// 3V3: written piece by piece they were other numbers (1k5 was 10005), or a
/// product with a name. Every expression is compiled after this
/// (the .PARAM, element value, .FUNC, subcircuit and B source evaluators).
inline std::string expand_scale_factors(std::string_view expression) {
    std::string out;
    out.reserve(expression.size());
    auto is_digit = [](char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; };
    auto is_alpha = [](char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0; };
    std::size_t i = 0;
    while (i < expression.size()) {
        const char c = expression[i];
        if (is_alpha(c) || c == '_') {
            std::size_t j = i;
            while (j < expression.size() && (is_alpha(expression[j]) || is_digit(expression[j]) || expression[j] == '_')) ++j;
            out.append(expression.substr(i, j - i));
            i = j;
            continue;
        }
        if (!(is_digit(c) || (c == '.' && i + 1 < expression.size() && is_digit(expression[i + 1])))) {
            out += c;
            ++i;
            continue;
        }
        std::size_t j = i;
        while (j < expression.size() && (is_digit(expression[j]) || expression[j] == '.')) ++j;
        if (j + 1 < expression.size() && (expression[j] == 'e' || expression[j] == 'E') &&
            (is_digit(expression[j + 1]) ||
             ((expression[j + 1] == '+' || expression[j + 1] == '-') && j + 2 < expression.size() &&
              is_digit(expression[j + 2])))) {
            j += 2;
            while (j < expression.size() && is_digit(expression[j])) ++j;
        }
        if (j < expression.size() && is_alpha(expression[j])) {
            while (j < expression.size() && (is_alpha(expression[j]) || is_digit(expression[j]) ||
                                             expression[j] == '_' || expression[j] == '.')) ++j;
            out += write_number(parse_value_with_unit(expression.substr(i, j - i)), 17);
        } else {
            out.append(expression.substr(i, j - i));
        }
        i = j;
    }
    return out;
}

} // namespace kirimaspice::util
