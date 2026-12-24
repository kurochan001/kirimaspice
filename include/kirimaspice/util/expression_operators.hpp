// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <cctype>
#include <cstddef>
#include <string>
#include <string_view>

namespace kirimaspice::util {

/// An expression with the operators of SPICE written as ExprTk reads them:
/// ** as ^, && and || as `and` and `or`, !x as not(x), and powers in a row
/// from the left, 2^3^x as (2^3)^x, where ExprTk takes them from the right.
/// ngspice-47 reads them so, both in braces and in a B expression, and
/// 2^-x^3 as 2^(-(x^3)) in the latter (run 2026-12-24). Everything else is
/// kept as written. The arguments of V( and I( must be gone, as a node's name
/// may hold any of these characters.
class SpiceOperators {
public:
    static std::string translate(std::string_view expression) {
        SpiceOperators reader(expression);
        std::string out;
        while (reader.at_ < expression.size()) {
            out += reader.pieces();
            if (reader.at_ < expression.size()) out += expression[reader.at_++];  // a closing bracket with no partner
        }
        return out;
    }

private:
    explicit SpiceOperators(std::string_view text) : text_(text) {}

    char peek(std::size_t ahead = 0) const { return at_ + ahead < text_.size() ? text_[at_ + ahead] : '\0'; }
    bool next_is(std::string_view operation) const { return text_.substr(at_).starts_with(operation); }
    static bool is_word(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.'; }
    static bool opens(char c) { return c == '(' || c == '[' || c == '{'; }
    static bool closes(char c) { return c == ')' || c == ']' || c == '}'; }

    std::string blanks() {
        const std::size_t first = at_;
        while (std::isspace(static_cast<unsigned char>(peek()))) ++at_;
        return std::string(text_.substr(first, at_ - first));
    }

    /// Everything up to the end or to the bracket that closes this level
    std::string pieces() {
        std::string out;
        while (at_ < text_.size() && !closes(peek())) {
            if (is_word(peek()) || opens(peek())) {
                out += powers();
            } else if (peek() == '!' && peek(1) != '=') {
                out += signed_operand();
            } else if (next_is("&&") || next_is("||")) {
                out += peek() == '&' ? " and " : " or ";
                at_ += 2;
            } else {
                out += text_[at_++];
            }
        }
        return out;
    }

    /// An operand with the signs and the ! before it and its powers, -x^2
    std::string signed_operand() {
        std::string out = blanks();
        if (peek() == '!' && peek(1) != '=') {
            ++at_;
            return out + "not(" + signed_operand() + ")";
        }
        if (peek() == '-' || peek() == '+') {
            out += text_[at_++];
            return out + signed_operand();
        }
        return out + powers();
    }

    /// An operand and the powers that follow it
    std::string powers() {
        std::string out = operand();
        for (int count = 0;; ++count) {
            const std::size_t end = at_;
            blanks();
            const std::size_t length = next_is("**") ? 2 : next_is("^") ? 1 : 0;
            if (length == 0) {
                at_ = end;
                return out;
            }
            at_ += length;
            if (count > 0) out = "(" + out + ")";
            const std::string space = blanks();
            const bool has_sign = peek() == '-' || peek() == '+' || peek() == '!';
            out += "^" + space + (has_sign ? "(" + signed_operand() + ")" : operand());
        }
    }

    /// A number, a name, a call or a bracket with what it holds
    std::string operand() {
        const std::size_t first = at_;
        if (std::isdigit(static_cast<unsigned char>(peek())) || peek() == '.') {
            while (is_word(peek()) ||
                   ((peek() == '+' || peek() == '-') && at_ > first && std::tolower(text_[at_ - 1]) == 'e' &&
                    std::isdigit(static_cast<unsigned char>(peek(1))) && only_digits(first, at_ - 1))) {
                ++at_;
            }
            return std::string(text_.substr(first, at_ - first));
        }
        while (is_word(peek())) ++at_;
        std::string out(text_.substr(first, at_ - first));
        const std::size_t end = at_;
        const std::string space = blanks();
        if (!opens(peek()) || (!out.empty() && peek() != '(')) {
            at_ = end;
            return out;
        }
        out += space;
        out += text_[at_++];
        out += pieces();
        if (at_ < text_.size()) out += text_[at_++];
        return out;
    }

    /// Whether text_[first, last) is the mantissa of a number
    bool only_digits(std::size_t first, std::size_t last) const {
        for (std::size_t k = first; k < last; ++k) {
            if (!std::isdigit(static_cast<unsigned char>(text_[k])) && text_[k] != '.') return false;
        }
        return last > first;
    }

    std::string_view text_;
    std::size_t at_ = 0;
};

}  // namespace kirimaspice::util
