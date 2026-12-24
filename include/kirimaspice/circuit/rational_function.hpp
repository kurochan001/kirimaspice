// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/circuit/rational_function.hpp
#pragma once

#include "kirimaspice/core/types.hpp"

#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace kirimaspice::circuit {

/// A ratio of two polynomials of the Laplace variable s, the coefficients
/// from s^0 on. Neither ends with a zero, and not both begin with one.
struct RationalFunction {
    std::vector<Real> numerator;    ///< empty for 0
    std::vector<Real> denominator;  ///< never empty

    std::size_t order() const { return denominator.size() - 1; }
};

/// The name of s in an expression that behavioral_lines has read: no
/// parameter called s takes its place then
inline constexpr std::string_view kLaplaceVariable = "laplace_s";

/// Read an expression of kLaplaceVariable with +, -, *, /, brackets and powers
/// (^ or **) with whole exponents. `value_of` gives the value of every other
/// part, a number, a name or a call of a function.
/// @throws std::runtime_error for anything else, as exp(-s)
RationalFunction read_rational_function(const std::string& text, const std::function<Real(const std::string&)>& value_of);

} // namespace kirimaspice::circuit
