// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// tests/unit/test_line_exponentials.cpp
// The responses of a lossy line as sums of exponentials
#include <gtest/gtest.h>

#include "kirimaspice/devices/line_exponentials.hpp"

#include <algorithm>
#include <cmath>
#include <complex>

using namespace kirimaspice;
using devices::LineExponentials;

namespace {

Complex sum(const LineExponentials& line, const std::vector<Real>& shares, Real at_infinity, Complex s) {
    Complex total = at_infinity;
    for (std::size_t k = 0; k < shares.size(); ++k) total += shares[k] * line.rates[k] / (s + line.rates[k]);
    return total;
}

}  // namespace

// Against the functions of the telegrapher's equations, for s along the
// imaginary axis (AC) and the positive one, over 14 decades
TEST(LineExponentials, SumsAreTheResponsesOfTheLine) {
    const Real delay = 1e-8;
    struct Rates {
        Real series, shunt;
    };
    for (const Rates& rates : {Rates{2e6, 0.0}, Rates{2e7, 1e7}, Rates{2e7, 2e5}, Rates{0.0, 1e8}, Rates{1e8, 3e8},
                               Rates{2e9, 0.0}, Rates{2e11, 0.0}}) {
        const LineExponentials line(rates.series, rates.shunt, delay);
        ASSERT_EQ(line.own.size(), line.rates.size());
        ASSERT_EQ(line.through.size(), line.rates.size());
        const Real lo = std::min(rates.series, rates.shunt);
        const Real hi = std::max(rates.series, rates.shunt);
        for (Real decade = -10.0; decade <= 4.0; decade += 0.25) {
            for (const Complex direction : {Complex(1.0, 0.0), Complex(0.0, 1.0)}) {
                const Complex s = direction * hi * std::pow(10.0, decade);
                const Complex root_lo = std::sqrt(s + lo);
                const Complex root_hi = std::sqrt(s + hi);
                EXPECT_LE(std::abs(sum(line, line.own, 1.0, s) - root_lo / root_hi), 1e-10)
                    << rates.series << " " << rates.shunt << " " << s;
                EXPECT_LE(std::abs(sum(line, line.through, line.at_once, s) -
                                   std::exp(-delay * (root_lo * root_hi - s))),
                          1e-9)
                    << rates.series << " " << rates.shunt << " " << s;
            }
        }
    }
}

// R/L = G/C, Heaviside's condition, and the line without loss
TEST(LineExponentials, NoneWithoutDistortion) {
    EXPECT_TRUE(LineExponentials(0.0, 0.0, 1e-8).rates.empty());
    EXPECT_EQ(LineExponentials(0.0, 0.0, 1e-8).at_once, 1.0);
    const LineExponentials line(2e7, 2e7, 1e-8);
    EXPECT_TRUE(line.rates.empty());
    EXPECT_DOUBLE_EQ(line.at_once, std::exp(-0.2));
}
