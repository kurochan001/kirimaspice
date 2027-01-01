// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/parser/given_values.cpp
#include "kirimaspice/parser/given_values.hpp"

#include "kirimaspice/parser/transient_options.hpp"
#include "kirimaspice/util/ascii_regex.hpp"
#include "kirimaspice/util/string_utils.hpp"
#include "kirimaspice/util/units.hpp"

#include <fmt/format.h>
#include <fmt/ranges.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <regex>
#include <stdexcept>

namespace kirimaspice::parser {

static Real number_in(const std::string& text, const std::string& name) {
    Real value = std::numeric_limits<Real>::quiet_NaN();
    try {
        value = util::parse_value_with_unit(text);
    } catch (const std::exception&) {
        // refused below
    }
    if (!std::isfinite(value)) throw std::invalid_argument(fmt::format("{} must be a number, not '{}'", name, text));
    return value;
}

// The value of an option as .OPTIONS reads it
static std::string put_number(SimulationConfig::Transient& settings, const TransientNumber& number, const std::string& name,
                              const std::string& text) {
    return std::visit([&](auto field) {
        using Field = decltype(field);
        using Settings = SimulationConfig::Transient;
        if constexpr (std::is_same_v<Field, bool Settings::*>) {
            if (text != "0" && text != "1") throw std::invalid_argument(fmt::format("{} must be 0 or 1, not '{}'", name, text));
            settings.*field = text == "1";
            return text;
        } else {
            const Real value = number_in(text, name);
            if constexpr (std::is_same_v<Field, Real Settings::*>) {
                settings.*field = value;
            } else {
                // The option takes a 32-bit number with its sign
                if (value < 0.0 || value > std::numeric_limits<std::int32_t>::max() || value != std::floor(value)) {
                    throw std::invalid_argument(fmt::format("{} must be an integer that is not negative, not '{}'", name, text));
                }
                settings.*field = static_cast<std::uint32_t>(value);
            }
            return fmt::format("{:.17g}", value);
        }
    }, number.field);
}

void GivenValues::add(const std::string& text) {
    const auto eq = text.find('=');
    const std::string name = util::trim_copy(text.substr(0, eq));
    const std::string value = eq == std::string::npos ? "" : util::trim_copy(text.substr(eq + 1));
    if (name.empty() || value.empty()) throw std::invalid_argument(fmt::format("'{}' is not NAME=VALUE", text));
    const std::string key = util::to_lower_copy(name), shown = util::to_upper_copy(name);
    if (!names_.insert(key).second) throw std::invalid_argument(name + " is given twice");

    const auto add_option = [&](const std::string& word) {
        options_ += fmt::format("{}{}={}", options_.empty() ? ".OPTIONS " : " ", key, word);
    };
    if (const auto word = std::ranges::find(kTransientWords, key, &TransientWord::name); word != kTransientWords.end()) {
        if (!word->set(checked_, util::to_lower_copy(value))) {
            throw std::invalid_argument(fmt::format("{} must be one of {}", shown, fmt::join(word->words(), ", ")));
        }
        add_option(util::to_lower_copy(value));
    } else if (const auto number = std::ranges::find(kTransientNumbers, key, &TransientNumber::name); number != kTransientNumbers.end()) {
        add_option(put_number(checked_, *number, shown, value));
    } else if (const auto time = std::ranges::find(kTransientTimes, key, &TransientTime::name); time != kTransientTimes.end()) {
        times_.emplace_back(time->field, number_in(value, shown));
        checked_.*time->field = times_.back().second;
    } else {
        elements_.emplace_back(name, number_in(value, name));
        return;
    }
    check_transient_settings(checked_);
}

void GivenValues::probe(const std::string& signal) {
    // One word of a line, without what would begin a comment, a text or an expression
    static const std::regex kSignal = util::ascii_regex(
        R"(([Vv]|[Ii][A-Za-z]?)\([^\s(){}'";]+\)|@[^\s@()\[\]{}'";,]+\[[A-Za-z]+\]|[Aa][Ll][Ll][Ii])");
    if (!std::regex_match(signal, kSignal)) {
        throw std::invalid_argument(fmt::format("--probe takes v(<node>), i(<element>), @<element>[<value>] or ALLI, not '{}'", signal));
    }
    probes_ += " " + signal;
}

std::string GivenValues::lines() const {
    return (options_.empty() ? "" : "\n" + options_ + "\n") + (probes_.empty() ? "" : "\n.PROBE" + probes_ + "\n");
}

}  // namespace kirimaspice::parser
