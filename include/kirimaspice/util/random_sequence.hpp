// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/util/random_sequence.hpp
#pragma once

#include "kirimaspice/core/types.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <optional>
#include <random>
#include <utility>

namespace kirimaspice::util {

/// Random numbers that one seed repeats, on every platform: the generator
/// std::mt19937_64 is the same everywhere, but the distributions of the
/// standard library are not, so the numbers are formed here
class RandomSequence {
public:
    explicit RandomSequence(std::uint64_t seed) : generator_(seed) {}

    /// In (0, 1)
    Real uniform() { return (static_cast<Real>(generator_() >> 12) + 0.5) * 0x1p-52; }

    /// Normal with the mean 0 and the standard deviation 1 (Box and Muller)
    Real normal() {
        if (spare_) return *std::exchange(spare_, std::nullopt);
        const Real radius = std::sqrt(-2.0 * std::log(uniform())), angle = 2.0 * std::numbers::pi * uniform();
        spare_ = radius * std::sin(angle);
        return radius * std::cos(angle);
    }

    Real exponential(Real mean) { return -mean * std::log(uniform()); }

    /// By the times between events, which are exponential; a large mean in
    /// parts, as the sum of two Poisson numbers is one
    Real poisson(Real mean) {
        Real count = 0.0;
        for (; mean > 0.0; mean -= 500.0) {
            const Real limit = std::exp(-std::min(mean, 500.0));
            for (Real product = uniform(); product > limit; product *= uniform()) count += 1.0;
        }
        return count;
    }

private:
    std::mt19937_64 generator_;
    std::optional<Real> spare_;
};

}  // namespace kirimaspice::util
