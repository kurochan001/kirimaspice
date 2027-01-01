// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// core::Dual carries a value and its derivatives through a formula. The
// expected values are the rules of differentiation, written out.

#include "kirimaspice/core/dual.hpp"

#include <gtest/gtest.h>

#include <cmath>

using namespace kirimaspice;
using D = core::Dual<2>;

namespace {

void expect_dual(const D& x, Real value, Real dx, Real dy) {
    EXPECT_DOUBLE_EQ(x.value, value);
    EXPECT_DOUBLE_EQ(x.slope[0], dx);
    EXPECT_DOUBLE_EQ(x.slope[1], dy);
}

}  // namespace

TEST(Dual, ArithmeticOfTwoVariablesAndConstants) {
    const Real a = 1.75, b = -0.6;
    const D x = D::variable(a, 0), y = D::variable(b, 1);
    expect_dual(x + y, a + b, 1.0, 1.0);
    expect_dual(x - y, a - b, 1.0, -1.0);
    expect_dual(x * y, a * b, b, a);
    expect_dual(x / y, a / b, 1.0 / b, -a / b / b);
    expect_dual(-x, -a, -1.0, 0.0);
    expect_dual(x + 3.0, a + 3.0, 1.0, 0.0);
    expect_dual(3.0 + x, 3.0 + a, 1.0, 0.0);
    expect_dual(x - 3.0, a - 3.0, 1.0, 0.0);
    expect_dual(3.0 - x, 3.0 - a, -1.0, 0.0);
    expect_dual(3.0 * y, 3.0 * b, 0.0, 3.0);
    expect_dual(y * 3.0, b * 3.0, 0.0, 3.0);
    expect_dual(y / 4.0, b / 4.0, 0.0, 0.25);
    expect_dual(4.0 / y, 4.0 / b, 0.0, -4.0 / b / b);
    D z = x;
    z += y;
    z *= x;
    z -= 2.0;
    expect_dual(z, (a + b) * a - 2.0, a + (a + b), a);
}

TEST(Dual, Functions) {
    const Real a = 0.8;
    const D x = D::variable(a, 0) * 2.0;  // the chain rule doubles each slope
    expect_dual(sqrt(x), std::sqrt(1.6), 1.0 / std::sqrt(1.6), 0.0);
    expect_dual(exp(x), std::exp(1.6), 2.0 * std::exp(1.6), 0.0);
    expect_dual(log(x), std::log(1.6), 2.0 / 1.6, 0.0);
    expect_dual(log1p(x), std::log1p(1.6), 2.0 / 2.6, 0.0);
    EXPECT_DOUBLE_EQ(tan(x).value, std::tan(1.6));
    EXPECT_NEAR(tan(x).slope[0], 2.0 / (std::cos(1.6) * std::cos(1.6)), 1e-9);
    const Real t = std::tanh(1.6);
    EXPECT_DOUBLE_EQ(tanh(x).value, t);
    EXPECT_NEAR(tanh(x).slope[0], 2.0 / (std::cosh(1.6) * std::cosh(1.6)), 1e-15);
    expect_dual(abs(x), 1.6, 2.0, 0.0);
    expect_dual(abs(-x), 1.6, 2.0, 0.0);
}

// The value selects the branch, and the derivatives are those of the branch.
TEST(Dual, BranchesFollowTheValue) {
    const D x = D::variable(0.5, 0), y = D::variable(0.7, 1);
    expect_dual(max(x, y), 0.7, 0.0, 1.0);
    expect_dual(min(x, y), 0.5, 1.0, 0.0);
    expect_dual(max(x, 0.6), 0.6, 0.0, 0.0);
    expect_dual(max(x, 0.5), 0.5, 1.0, 0.0);
    expect_dual(clamp(x, 0.0, 1.0), 0.5, 1.0, 0.0);
    expect_dual(clamp(x, 0.6, 1.0), 0.6, 0.0, 0.0);
    expect_dual(clamp(x, 0.0, 0.4), 0.4, 0.0, 0.0);
    EXPECT_TRUE(x < y && y > x && x <= 0.5 && x >= 0.5);
    // Not a number, where the slope of the root is infinite
    expect_dual(sqrt(x - 0.5), 0.0, 0.0, 0.0);
}
