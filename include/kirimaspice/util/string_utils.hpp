// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

// Efficient string utility functions using string_view
// to reduce unnecessary string copies in parsing operations.

#include "kirimaspice/util/ascii.hpp"

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace kirimaspice::util {

/// Trim leading whitespace from a string_view (no allocation)
/// @param sv Input string view
/// @return Trimmed string view (references same memory)
inline std::string_view ltrim_view(std::string_view sv) noexcept {
    auto it = std::find_if(sv.begin(), sv.end(), [](char ch) {
        return !is_space(ch);
    });
    return sv.substr(static_cast<size_t>(it - sv.begin()));
}

/// Trim trailing whitespace from a string_view (no allocation)
/// @param sv Input string view
/// @return Trimmed string view (references same memory)
inline std::string_view rtrim_view(std::string_view sv) noexcept {
    auto it = std::find_if(sv.rbegin(), sv.rend(), [](char ch) {
        return !is_space(ch);
    });
    return sv.substr(0, static_cast<size_t>(sv.rend() - it));
}

/// Trim both leading and trailing whitespace from a string_view (no allocation)
/// @param sv Input string view
/// @return Trimmed string view (references same memory)
inline std::string_view trim_view(std::string_view sv) noexcept {
    return ltrim_view(rtrim_view(sv));
}

/// Trim both leading and trailing whitespace, returns a new string
/// Use when you need to own the result
/// @param sv Input string view
/// @return Trimmed string (new allocation)
inline std::string trim_copy(std::string_view sv) {
    return std::string(trim_view(sv));
}

/// Trim a string in-place (modifies the string)
/// @param s String to trim
inline void trim_inplace(std::string& s) {
    // Trim trailing first to avoid moving characters unnecessarily
    auto r_it = std::find_if(s.rbegin(), s.rend(), [](char ch) {
        return !is_space(ch);
    });
    s.erase(r_it.base(), s.end());

    // Trim leading
    auto l_it = std::find_if(s.begin(), s.end(), [](char ch) {
        return !is_space(ch);
    });
    s.erase(s.begin(), l_it);
}

/// Check if a string starts with a prefix (case-insensitive)
/// @param str String to check
/// @param prefix Prefix to look for
/// @return true if str starts with prefix (case-insensitive)
inline bool starts_with_icase(std::string_view str, std::string_view prefix) noexcept {
    if (str.size() < prefix.size()) return false;
    for (size_t i = 0; i < prefix.size(); ++i) {
        if (to_upper(str[i]) != to_upper(prefix[i])) return false;
    }
    return true;
}

/// Compare two strings ignoring ASCII case
inline bool equals_icase(std::string_view a, std::string_view b) noexcept {
    return a.size() == b.size() && starts_with_icase(a, b);
}

/// Check if string ends with suffix (case-insensitive)
inline bool ends_with_icase(std::string_view str, std::string_view suffix) noexcept {
    return str.size() >= suffix.size() && equals_icase(str.substr(str.size() - suffix.size()), suffix);
}

/// The alphabetical order that ignores ASCII case, for tables whose keys are
/// names of a netlist. Names that begin alike stay next to each other.
struct LessIcase {
    using is_transparent = void;
    bool operator()(std::string_view a, std::string_view b) const noexcept {
        return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(), [](char x, char y) {
            // Letters beyond ASCII behind those of ASCII, whether char has a sign or not
            return static_cast<unsigned char>(to_lower(x)) < static_cast<unsigned char>(to_lower(y));
        });
    }
};

/// Convert string to uppercase in-place
/// @param s String to convert
inline void to_upper_inplace(std::string& s) {
    std::transform(s.begin(), s.end(), s.begin(), to_upper);
}

/// Convert string to uppercase, returns a new string
/// @param sv Input string view
/// @return Uppercase string (new allocation)
inline std::string to_upper_copy(std::string_view sv) {
    std::string result(sv);
    to_upper_inplace(result);
    return result;
}

/// Convert string to lowercase, returns a new string
inline std::string to_lower_copy(std::string_view sv) {
    std::string result(sv);
    std::transform(result.begin(), result.end(), result.begin(), to_lower);
    return result;
}


/// Split a netlist line at blanks, keeping a {...} expression in one token
/// even if it holds blanks. An expression that follows '=' stays in the same
/// token, so a parameter assignment such as IS={ISAT} or V={2*V(in)} is one
/// token.
inline std::vector<std::string> split_netlist_tokens(std::string_view str) {
    std::vector<std::string> tokens;
    std::string current;
    bool in_expression = false;

    for (const char c : str) {
        if (c == '{') {
            if (!current.empty() && !in_expression && current.back() != '=') {
                tokens.push_back(current);
                current.clear();
            }
            in_expression = true;
            current += c;
        } else if (c == '}') {
            current += c;
            if (in_expression) {
                tokens.push_back(current);
                current.clear();
                in_expression = false;
            }
        } else if (is_space(c) && !in_expression) {
            if (!current.empty()) {
                tokens.push_back(current);
                current.clear();
            }
        } else {
            current += c;
        }
    }

    if (!current.empty()) {
        tokens.push_back(current);
    }

    return tokens;
}

/// Split an element or directive line into tokens (split_netlist_tokens), with
/// each assignment in one token: blanks may stand on either side of its '=',
/// so "W = 10u", "W =10u" and "W= 10u" are all "W=10u", as in ngspice. The
/// first token, the name of the element or directive, takes no part.
inline std::vector<std::string> split_netlist_line(std::string_view line) {
    std::vector<std::string> tokens;
    bool joins_next = false;  // the last token ends with '='
    for (auto& token : split_netlist_tokens(line)) {
        if (tokens.size() >= 2 && (joins_next || token.front() == '=')) {
            tokens.back() += token;
        } else {
            tokens.push_back(std::move(token));
        }
        joins_next = tokens.size() >= 2 && tokens.back().back() == '=';
    }
    return tokens;
}

}  // namespace kirimaspice::util
