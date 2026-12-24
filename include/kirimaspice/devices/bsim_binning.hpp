// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The binning terms of a BSIM3 or BSIM4 card: a parameter P of the card may
// come with LP, WP and PP, which make it depend on the size of the transistor
// (BSIM3v3 manual, appendix D; BSIM4 manual, appendix A).

#pragma once

#include "kirimaspice/core/types.hpp"

namespace kirimaspice::devices::bsim {

/// One term: size is the first letter of its name, 'l' (over Leff), 'w'
/// (over Weff) or 'p' (over both).
template <class Params>
struct BinningTerm {
    Real Params::* parameter;
    char size;
    Real value;
};

/// Add the terms of p.binning to their parameters and drop them, so that a
/// second call changes nothing:
///   P = P + LP / Leff + WP / Weff + PP / (Leff Weff)
/// with the lengths in micrometres for BINUNIT=1 and in metres otherwise.
template <class Params>
void apply_binning(Params& p, Real leff, Real weff) {
    const Real unit = p.binunit == 1 ? 1e-6 : 1.0;
    const Real by_length = unit / leff, by_width = unit / weff;
    for (const auto& term : p.binning) {
        p.*term.parameter += term.value * (term.size == 'l'   ? by_length
                                           : term.size == 'w' ? by_width
                                                              : by_length * by_width);
    }
    p.binning.clear();
}

}  // namespace kirimaspice::devices::bsim
