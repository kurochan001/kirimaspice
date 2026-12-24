// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/devices/wave_corner.hpp
#pragma once
#include "kirimaspice/core/types.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <tuple>

namespace kirimaspice::devices {

/// A corner of a wave that a transmission line has sent out, at the accepted
/// point before the last one
struct WaveCorner {
    Real arrival;    ///< when it reaches the other end [s]
    Real bend;       ///< the jump of the wave's slope there [V/s]
    Real amplitude;  ///< of the wave there [V]
};

/// The larger corner of the waves that left a line's two ports. point(k) gives
/// the time and the two waves [V] of the accepted point k before the last,
/// of `count` points; before the first the waves were constant.
/// A smooth wave has different slopes over two steps too, so the bend is the
/// smaller of the slope's change and of its change beyond that of the step
/// before: a corner has both.
template <typename Point>
WaveCorner wave_corner(std::size_t count, Real delay, Point point) {
    WaveCorner corner{0.0, 0.0, 0.0};
    if (count < 2) return corner;
    std::array<Real, 4> time{};
    std::array<std::array<Real, 2>, 4> wave{};
    const std::size_t known = std::min<std::size_t>(count, 4);
    for (std::size_t k = 0; k < known; ++k) std::tie(time[k], wave[k]) = point(k);
    corner.arrival = time[1] + delay;
    for (std::size_t port = 0; port < 2; ++port) {
        const auto slope = [&](std::size_t k) {
            return k + 1 < known ? (wave[k][port] - wave[k + 1][port]) / (time[k] - time[k + 1]) : 0.0;
        };
        Real bend = std::abs(slope(0) - slope(1));
        if (known == 4) {
            const Real curvature = (slope(1) - slope(2)) / (time[1] - time[3]);
            bend = std::min(bend, std::abs(slope(0) - slope(1) - curvature * (time[0] - time[2])));
        }
        corner.bend = std::max(corner.bend, bend);
        corner.amplitude = std::max(corner.amplitude, std::abs(wave[1][port]));
    }
    return corner;
}

}  // namespace kirimaspice::devices
