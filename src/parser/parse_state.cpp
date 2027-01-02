// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/parser/parse_state.cpp
#include "parse_state.hpp"

#include "kirimaspice/util/ascii.hpp"
#include "kirimaspice/util/string_utils.hpp"
#include "kirimaspice/util/units.hpp"

#include <fmt/format.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cmath>

namespace kirimaspice::parser {

using util::parse_value_with_unit;

// An option that needs a value, .OPTIONS RELTOL
void warn_option_without_value(const std::string& name) {
    spdlog::warn(".OPTIONS {0} needs a value, {0}=<value>, and is ignored", util::to_upper_copy(name));
}

// The number of an .OPTIONS value, with its scale factor or unit as an
// element value takes it (util::parse_value_with_unit), as ngspice-45.2 reads
// reltol=10m as 0.01 (run 2026-11-28); nothing, with a warning, for a value
// that is not a number. Every numeric option is read here or in safe_stoi.
std::optional<double> safe_stod(const std::string& str, const std::string& param_name) {
    if (str.empty()) {
        warn_option_without_value(param_name);
        return std::nullopt;
    }
    try {
        const double value = util::parse_value_with_unit(str);
        if (!std::isfinite(value)) {
            spdlog::warn("Numeric value '{}' for {} is not finite", str, param_name);
            return std::nullopt;
        }
        return value;
    } catch (const std::exception&) {
        spdlog::warn("Invalid numeric value '{}' for {}: not a number", str, param_name);
        return std::nullopt;
    }
}

// The number of points of an AC sweep, per decade, per octave or in all: a
// whole number of at least 1. .AC and the ac control command both read it
// here.
std::uint32_t read_ac_point_count(const std::string& token) {
    std::size_t end = 0;
    long value = 0;
    try {
        value = std::stol(token, &end);
    } catch (const std::exception&) {
        end = 0;
    }
    if (end != token.size() || value < 1 || value > std::numeric_limits<std::int32_t>::max()) {
        throw std::runtime_error(fmt::format(
            "the number of points of an AC sweep must be a whole number of at least 1, not '{}'",
            token));
    }
    return static_cast<std::uint32_t>(value);
}

// The whole number of an .OPTIONS value, read as safe_stod reads it
// (itl1=1k is 1000, as in ngspice-45.2); nothing, with a warning, for a value
// that is not a whole number in the range of int
std::optional<int> safe_stoi(const std::string& str, const std::string& param_name) {
    const auto value = safe_stod(str, param_name);
    if (!value) {
        return std::nullopt;
    }
    if (*value != std::trunc(*value) || *value < std::numeric_limits<int>::min() ||
        *value > std::numeric_limits<int>::max()) {
        spdlog::warn("Invalid integer value '{}' for {}: not a whole number", str, param_name);
        return std::nullopt;
    }
    return static_cast<int>(*value);
}

// The letter that gives an element's type, in upper case: the first of its
// name, or of the last part of a name in a subcircuit (X1.Vs is a V); 0 for an
// empty name
char element_letter(const std::string& name) {
    const auto dot = name.rfind('.');
    const std::size_t first = (dot == std::string::npos) ? 0 : dot + 1;
    return first < name.size() ? util::to_upper(name[first]) : '\0';
}

// The value of a token on an element line: a brace expression, evaluated with
// the parameters read so far, or a number with an optional scale factor. A
// '{' without its '}' at the end of the token is an error, as in ngspice-47
// ("Closing \"}\" not found"), not the expression without its last character.
Real read_element_value(const std::string& token, ParseState& state) {
    if (!token.empty() && token.front() == '{') {
        if (token.size() < 2 || token.back() != '}') {
            throw ParseError(fmt::format("closing '}}' not found in '{}'", token),
                             state.line_number);
        }
        return state.evaluator->evaluate(token.substr(1, token.size() - 2));
    }
    return parse_value_with_unit(token);
}

// AREA of a D, Q, J or Z line, by name or as the bare number after the model
bool is_positional_area(const std::string& token) {
    return token.find('=') == std::string::npos && !util::equals_icase(token, "OFF");
}

Real read_area(const std::string& token, const std::string& name, ParseState& state) {
    const Real area = read_element_value(token, state);
    if (!(area > 0.0) || !std::isfinite(area)) {
        throw ParseError(fmt::format("{}: the area must be positive", name), state.line_number);
    }
    return area;
}

Real require_copies(Real copies, const std::string& name, const ParseState& state) {
    if (!(copies >= 0.0) || !std::isfinite(copies)) {
        throw ParseError(fmt::format("{}: M must be positive", name), state.line_number);
    }
    return copies;
}

bool is_left_out(Real copies, const std::string& name, ParseState& state) {
    if (copies != 0.0) return false;
    // The instances of a subcircuit share the line: X1.R1 and X2.R1 are R1
    if (state.warned_card_names.insert(fmt::format("Line {}: {}: M=0", state.line_number, name.substr(name.rfind('.') + 1))).second) {
        spdlog::warn("Line {}: {}: M=0, so the circuit does not have this element", state.line_number, name);
    }
    return true;
}

// A word of an element line that its device does not use, named once however
// many instances of a subcircuit read the line
void warn_unused_token(ParseState& state, const std::string& dev_name, const std::string& token) {
    // The instances of a subcircuit share the line: X1.R1 and X2.R1 are R1
    const std::string name = dev_name.substr(dev_name.rfind('.') + 1);
    if (state.warned_card_names.insert(fmt::format("Line {}: {}: {}", state.line_number, name, token)).second) {
        spdlog::warn("Line {}: {}: '{}' is not used", state.line_number, dev_name, token);
    }
}

// The names a card gives and its device does not use, each named once per
// card: a card read for many elements warns once
void warn_unused_card_names(ParseState& state, const std::string& what,
                            const std::vector<std::string>& unused) {
    for (const auto& name : unused) {
        if (state.warned_card_names.insert(what + ": " + name).second) {
            spdlog::warn("{}: {} is not used", what, name);
        }
    }
}

} // namespace kirimaspice::parser
