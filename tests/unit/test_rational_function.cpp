// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// tests/unit/test_rational_function.cpp
// Transfer functions of s read as a ratio of two polynomials
#include <gtest/gtest.h>

#include "kirimaspice/circuit/rational_function.hpp"

#include <cmath>
#include <complex>
#include <functional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace kirimaspice;
using circuit::RationalFunction;
using circuit::read_rational_function;

namespace {

// Numbers, the name k and the call root(2)
Real value_of(const std::string& part) {
    if (part == "k") return 3.0;
    if (part == "root(2)") return std::sqrt(2.0);
    std::size_t read = 0;
    const Real value = std::stod(part, &read);
    if (read != part.size()) throw std::runtime_error("no number: " + part);
    return value;
}

// With s for the name that behavioral_lines gives it
RationalFunction read(const std::string& text) {
    std::string named;
    for (std::size_t k = 0; k < text.size(); ++k) {
        if (text[k] == 's') named += circuit::kLaplaceVariable;
        else named += text[k];
    }
    return read_rational_function(named, value_of);
}

Complex at(const RationalFunction& h, Complex s) {
    const auto polynomial = [&](const std::vector<Real>& p) {
        Complex sum;
        for (std::size_t k = p.size(); k-- > 0;) sum = sum * s + p[k];
        return sum;
    };
    return polynomial(h.numerator) / polynomial(h.denominator);
}

}  // namespace

TEST(RationalFunction, ItsValuesAreThoseOfTheExpression) {
    using Function = std::function<Complex(Complex)>;
    const std::vector<std::pair<std::string, Function>> functions = {
        {"1/(1+s)", [](Complex s) { return 1.0 / (1.0 + s); }},
        {"5*(s/100 + 1) / (s^2/42000 + s/60 + 1)",
         [](Complex s) { return 5.0 * (s / 100.0 + 1.0) / (s * s / 42000.0 + s / 60.0 + 1.0); }},
        {"-s^2/(s**2 + root(2)*s + 1)", [](Complex s) { return -s * s / (s * s + std::sqrt(2.0) * s + 1.0); }},
        {"k/(s+k) - 2/(s+k) + 1/s", [](Complex s) { return 1.0 / (s + 3.0) + 1.0 / s; }},
        {"(1+s)^-3", [](Complex s) { return 1.0 / ((1.0 + s) * (1.0 + s) * (1.0 + s)); }},
        {"(s+2)/(s+3)/(s+4)*2e-1", [](Complex s) { return 0.2 * (s + 2.0) / (s + 3.0) / (s + 4.0); }},
        {"2^3^2*s/(s+1)", [](Complex s) { return 64.0 * s / (s + 1.0); }},
        {"((s))/(1.5E+1+s*-2)", [](Complex s) { return s / (15.0 - 2.0 * s); }},
        {"7", [](Complex) { return Complex(7.0); }},
        {"s-s", [](Complex) { return Complex(); }},
    };
    for (const auto& [text, function] : functions) {
        const auto h = read(text);
        for (const Complex s : {Complex(0.0, 1.0), Complex(-0.5, 20.0), Complex(3.0, -100.0)}) {
            EXPECT_NEAR(std::abs(at(h, s) - function(s)), 0.0, 1e-13 * (1.0 + std::abs(function(s)))) << text << s;
        }
    }
}

TEST(RationalFunction, OrderAndCommonFactors) {
    EXPECT_EQ(read("1/(1+s)^4").order(), 4u);
    EXPECT_EQ(read("s/(s*(s+1))").order(), 1u);  // the common s
    EXPECT_EQ(read("1/(s+1) + s/(s+1)").order(), 1u);  // one denominator
    EXPECT_EQ(read("(1+s-s)/2").order(), 0u);
    EXPECT_TRUE(read("0*s/(1+s)").numerator.empty());
}

TEST(RationalFunction, WhatIsNoRatioOfPolynomialsIsAnError) {
    for (const auto* text : {"", "1/(1+s", "1/0", "1/(s-s)", "s^0.5", "2^s", "root(s)", "s^101", "(1+s)^60*(1+s)^60",
                             "1+", "1,2", "1 2", "k k", "(-1)^0.5", "0^-1"}) {
        EXPECT_THROW((void)read(text), std::runtime_error) << text;
    }
}
