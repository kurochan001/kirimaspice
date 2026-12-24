// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/devices/line_exponentials.hpp
#pragma once
#include "kirimaspice/core/types.hpp"

#include <vector>

namespace kirimaspice::devices {

/// The two responses in time of a uniform line with constant R, L, C and G,
/// as sums of decaying exponentials. With a = R/L, b = G/C and the delay
/// T = length sqrt(L C), the telegrapher's equations give
///   own(s)     = sqrt((s + lo) / (s + hi)),  lo and hi the smaller and the
///                larger of a and b: the characteristic admittance over
///                sqrt(C/L) for a >= b, the impedance over sqrt(L/C) else;
///   through(s) = exp(-T sqrt((s + a)(s + b))) e^(sT): the propagation,
///                without its delay.
/// Both are analytic outside the cut -hi <= s <= -lo, so that each is its
/// value at infinity and an integral over the cut of its jump there over
/// s + x (Cauchy's formula). With x = lo + (hi - lo) sin^2(phi), and q =
/// (hi - lo) sin(phi) cos(phi), the jumps are sin(phi)/cos(phi) / pi and
/// e^(-Tx) sin(T q) / pi. Gauss's rule on parts of phi, finer towards lo,
/// makes the integrals sums:
///   own(s)     = 1       + sum own[k]     rates[k] / (s + rates[k]),
///   through(s) = at_once + sum through[k] rates[k] / (s + rates[k]),
/// within 3e-10 of the functions for hi T up to 2000. Each term is a low-pass
/// filter that passes a constant. Without distortion (a = b) there is none.
struct LineExponentials {
    LineExponentials(Real series_rate, Real shunt_rate, Real delay);

    Real at_once;  ///< e^(-T (a + b) / 2), of the wave's front
    std::vector<Real> rates;  ///< [1/s]
    std::vector<Real> own;
    std::vector<Real> through;
};

}  // namespace kirimaspice::devices
