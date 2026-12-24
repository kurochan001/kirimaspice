// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/circuit/rational_function.cpp
#include "kirimaspice/circuit/rational_function.hpp"

#include "kirimaspice/util/string_utils.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace kirimaspice::circuit {
namespace {

using Polynomial = std::vector<Real>;  // from s^0 on; empty for 0

constexpr std::size_t kMaxOrder = 100;

Polynomial without_leading_zeros(Polynomial p) {
    while (!p.empty() && p.back() == 0.0) p.pop_back();
    return p;
}

Polynomial product(const Polynomial& a, const Polynomial& b) {
    if (a.empty() || b.empty()) return {};
    if (a.size() + b.size() > kMaxOrder + 2) {
        throw std::runtime_error(fmt::format("a transfer function has at most the power {} of s", kMaxOrder));
    }
    Polynomial out(a.size() + b.size() - 1, 0.0);
    for (std::size_t i = 0; i < a.size(); ++i) {
        for (std::size_t k = 0; k < b.size(); ++k) out[i + k] += a[i] * b[k];
    }
    return without_leading_zeros(std::move(out));
}

Polynomial sum(Polynomial a, const Polynomial& b, Real sign) {
    a.resize(std::max(a.size(), b.size()), 0.0);
    for (std::size_t k = 0; k < b.size(); ++k) a[k] += sign * b[k];
    return without_leading_zeros(std::move(a));
}

struct Ratio {
    Polynomial numerator, denominator{1.0};

    bool constant() const { return numerator.size() <= 1 && denominator.size() == 1; }
    Real value() const { return numerator.empty() ? 0.0 : numerator[0] / denominator[0]; }
};

// Recursive descent; a sign before a number comes after its power, as in
// every expression
class Reader {
public:
    Reader(std::string_view text, const std::function<Real(const std::string&)>& value_of)
        : text_(text), value_of_(value_of) {}

    Ratio read() {
        Ratio out = read_sum();
        if (next() != '\0') fail(fmt::format("'{}' is not expected", text_.substr(at_)));
        return out;
    }

private:
    [[noreturn]] static void fail(const std::string& what) {
        throw std::runtime_error(what + ": a transfer function is a ratio of polynomials of s");
    }

    char next() {
        while (at_ < text_.size() && std::isspace(static_cast<unsigned char>(text_[at_]))) ++at_;
        return at_ < text_.size() ? text_[at_] : '\0';
    }

    bool take(char c) {
        if (next() != c) return false;
        ++at_;
        return true;
    }

    bool take_power() {
        if (next() == '*' && at_ + 1 < text_.size() && text_[at_ + 1] == '*') {
            at_ += 2;
            return true;
        }
        return take('^');
    }

    Ratio read_sum() {
        Ratio out = read_product();
        for (;;) {
            const bool minus = next() == '-';
            if (!take('-') && !take('+')) return out;
            const Ratio b = read_product();
            const Real sign = minus ? -1.0 : 1.0;
            // Over the common denominator where both have it
            if (out.denominator == b.denominator) {
                out.numerator = sum(std::move(out.numerator), b.numerator, sign);
            } else {
                out = {sum(product(out.numerator, b.denominator), product(b.numerator, out.denominator), sign),
                       product(out.denominator, b.denominator)};
            }
        }
    }

    Ratio read_product() {
        Ratio out = read_signed();
        for (;;) {
            if (take('*')) {
                const Ratio b = read_signed();
                out = {product(out.numerator, b.numerator), product(out.denominator, b.denominator)};
            } else if (take('/')) {
                const Ratio b = read_signed();
                if (b.numerator.empty()) fail("a division by 0");
                out = {product(out.numerator, b.denominator), product(out.denominator, b.numerator)};
            } else {
                return out;
            }
        }
    }

    Ratio read_signed() {
        if (take('+')) return read_signed();
        if (!take('-')) return read_power();
        Ratio out = read_signed();
        for (Real& c : out.numerator) c = -c;
        return out;
    }

    Ratio read_power() {
        Ratio out = read_primary();
        while (take_power()) {
            const bool sign = next() == '-' || next() == '+';
            const Ratio exponent = sign ? read_signed() : read_primary();
            if (!exponent.constant()) fail("an exponent with s");
            out = power(out, exponent.value());
        }
        return out;
    }

    static Ratio power(const Ratio& base, Real exponent) {
        if (base.constant()) {
            const Real value = std::pow(base.value(), exponent);
            if (!std::isfinite(value)) fail("a power without a value");
            return {without_leading_zeros({value})};
        }
        if (exponent != std::floor(exponent) || std::abs(exponent) > static_cast<Real>(kMaxOrder)) {
            fail(fmt::format("the power {:g} of s", exponent));
        }
        Ratio out{{1.0}};
        for (int k = 0; k < static_cast<int>(std::abs(exponent)); ++k) {
            out = {product(out.numerator, base.numerator), product(out.denominator, base.denominator)};
        }
        if (exponent < 0) std::swap(out.numerator, out.denominator);
        return out;
    }

    Ratio read_primary() {
        const char c = next();
        if (take('(')) {
            Ratio out = read_sum();
            if (!take(')')) fail("a bracket has no end");
            return out;
        }
        const std::size_t first = at_;
        const auto is_word = [&](std::size_t k) {
            return k < text_.size() && (std::isalnum(static_cast<unsigned char>(text_[k])) || text_[k] == '_');
        };
        if (std::isdigit(static_cast<unsigned char>(c)) || c == '.') {
            // The sign of an exponent, 1e-3, belongs to the number
            while (is_word(at_) || (at_ < text_.size() && text_[at_] == '.') ||
                   (at_ + 1 < text_.size() && (text_[at_] == '-' || text_[at_] == '+') &&
                    std::toupper(static_cast<unsigned char>(text_[at_ - 1])) == 'E' &&
                    std::isdigit(static_cast<unsigned char>(text_[at_ + 1])) &&
                    text_.substr(first, at_ - 1 - first).find_first_not_of("0123456789.") == std::string_view::npos)) {
                ++at_;
            }
            return number(first);
        }
        if (!is_word(at_)) fail(c == '\0' ? "the expression has no end" : fmt::format("'{}' is not expected", c));
        while (is_word(at_)) ++at_;
        if (util::equals_icase(text_.substr(first, at_ - first), kLaplaceVariable)) return {{0.0, 1.0}};
        const std::size_t end = at_;
        if (next() != '(') {
            at_ = end;
            return number(first);
        }
        int depth = 0;
        do {
            if (at_ == text_.size()) fail("a bracket has no end");
            depth += text_[at_] == '(' ? 1 : text_[at_] == ')' ? -1 : 0;
            ++at_;
        } while (depth > 0);
        const auto call = text_.substr(first, at_ - first);
        if (util::to_lower_copy(std::string(call)).find(kLaplaceVariable) != std::string::npos) {
            fail(fmt::format("'{}(...)' of s", call.substr(0, call.find('('))));
        }
        return number(first);
    }

    // The value of the text from `first` on
    Ratio number(std::size_t first) const {
        const std::string part(text_.substr(first, at_ - first));
        const Real value = value_of_(part);
        if (!std::isfinite(value)) fail(fmt::format("'{}' has no value", part));
        return {without_leading_zeros({value})};
    }

    std::string_view text_;
    const std::function<Real(const std::string&)>& value_of_;
    std::size_t at_ = 0;
};

} // namespace

RationalFunction read_rational_function(const std::string& text,
                                        const std::function<Real(const std::string&)>& value_of) {
    Ratio ratio = Reader(text, value_of).read();
    // A common factor s has no part in the function
    while (!ratio.numerator.empty() && ratio.numerator.front() == 0.0 && ratio.denominator.front() == 0.0) {
        ratio.numerator.erase(ratio.numerator.begin());
        ratio.denominator.erase(ratio.denominator.begin());
    }
    if (ratio.numerator.empty()) ratio.denominator = {1.0};
    return {std::move(ratio.numerator), std::move(ratio.denominator)};
}

} // namespace kirimaspice::circuit
