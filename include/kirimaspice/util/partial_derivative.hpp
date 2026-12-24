// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include "kirimaspice/core/types.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace kirimaspice::util {

/// The derivative of an expression with respect to one voltage or current at
/// its present value, by a central difference of 1e-6 of it, or of `floor`.
/// Where that change is lost in the rounding of the expression's value, as
/// that of 1n*ddt(V(a)) beside a current of 1 mA, wider steps are tried; the
/// result of one is taken where it agrees with that of the first step within
/// what the rounding leaves open, so that none reaches over a corner or a jump.
template<class Evaluate>
Real partial_derivative(Real& input, Real floor, Evaluate evaluate) {
    const Real bias = input;
    struct Reset {
        Real& input;
        Real bias;
        ~Reset() { input = bias; }
    } reset{input, bias};

    struct Difference {
        Real slope;
        Real rounding;  ///< of the slope
    };
    const auto difference = [&](Real step) {
        input = bias + step;
        const Real above = input, upper = evaluate();
        input = bias - step;
        const Real width = above - input, lower = evaluate();
        const Real digit = std::numeric_limits<Real>::epsilon() * std::max(std::abs(upper), std::abs(lower));
        return Difference{(upper - lower) / width, 4.0 * digit / width};
    };
    Real step = 1e-6 * std::max(floor, std::abs(bias));
    const Difference first = difference(step);
    Difference best = first;
    for (int wider = 0; wider < 3 && best.rounding > 1e-8 * std::abs(best.slope); ++wider) {
        step *= 1e3;
        const Difference next = difference(step);
        if (!(std::abs(next.slope - first.slope) <= first.rounding + next.rounding)) break;
        best = next;
    }
    return best.slope;
}

} // namespace kirimaspice::util
