// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include "kirimaspice/core/types.hpp"

#include <algorithm>
#include <cmath>

namespace kirimaspice::util {

/// Differentiate a B expression in one voltage or current at its bias.
template<class Evaluate>
Real partial_derivative(Real& input, Real floor, Evaluate evaluate) {
    const Real bias = input;
    const Real step = 1e-6 * std::max(floor, std::abs(bias));
    struct Reset {
        Real& input;
        Real bias;
        ~Reset() { input = bias; }
    } reset{input, bias};
    input = bias + step;
    const Real upper = evaluate();
    input = bias - step;
    const Real lower = evaluate();
    return (upper - lower) / (2.0 * step);
}

} // namespace kirimaspice::util
