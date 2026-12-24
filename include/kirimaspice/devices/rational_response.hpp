// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/devices/rational_response.hpp
#pragma once
#include "kirimaspice/core/types.hpp"

#include <vector>

namespace kirimaspice::devices {

class FrequencyTable;

/// A transfer function with a response in time, from poles and a delay:
///   H(s) = e^(-s delay) (steady + sum of weight (rate / (s + rate) - 1)).
/// Each term is a low-pass filter less its input, which leaves H(0) = steady.
/// A term with a complex rate stands for itself and its conjugate.
struct RationalResponse {
    struct Term {
        Complex rate;  ///< [1/s], with a real part above 0: the pole is -rate
        Complex weight;
    };
    Real steady = 0.0;
    Real delay = 0.0;  ///< [s], at least 0
    std::vector<Term> terms;

    /// H at a frequency [Hz]
    Complex at(Real frequency) const;
};

/// The response that belongs to a table of the frequency, and how well.
/// The deviations are fractions of the table's largest magnitude.
struct FittedResponse {
    RationalResponse response;
    Real error;               ///< the largest deviation from the table
    Real error_frequency;     ///< [Hz], where it is
    Real between;             ///< the largest from FrequencyTable::at, also between entries
    Real between_frequency;
};

/// The simplest response that has the values of the table: the lowest number
/// of poles, at most half as many as entries, within 0.1 % of each value (those
/// below 1e-6 of the largest count less), or of the largest where that cannot
/// be had. Where no such response exists, the nearest one to the table with its
/// straight lines. H(0) is the real part of the table's value there, the gain
/// of the operating point.
///
/// FrequencyTable::delay, if given, is the delay of the response, unless the
/// values cannot be had with it or another delay needs fewer poles. Without
/// one a delay is taken out only where the values cannot be had with poles.
///
/// The poles come from the iteration of B. Gustavsen and A. Semlyen ("Rational
/// approximation of frequency domain responses by vector fitting", IEEE Trans.
/// Power Delivery 14, 1999, pp. 1052-1061), with the constraint of Gustavsen's
/// paper of 2006 (same journal, vol. 21, pp. 1587-1592). A pole found in the
/// right half plane is mirrored into the left one.
FittedResponse fit_response(const FrequencyTable& table);

}  // namespace kirimaspice::devices
