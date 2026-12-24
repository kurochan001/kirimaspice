// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/devices/line_exponentials.cpp
#include "kirimaspice/devices/line_exponentials.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <utility>

namespace kirimaspice::devices {

namespace {

constexpr int kPoints = 8;           // of Gauss's rule on a part
constexpr int kHalvings = 20;        // of phi towards lo: rates down to hi 4^-20
constexpr Real kPhasePerPart = 4.0;  // of sin(T q) [rad]
constexpr Real kFaded = 30.0;        // e^(-T x) counts as 0 from T x = 30

/// The points and weights of Gauss's rule on (-1, 1): the zeros of Legendre's
/// polynomial, by Newton's method
std::array<std::pair<Real, Real>, kPoints> gauss_rule() {
    std::array<std::pair<Real, Real>, kPoints> rule;
    for (int i = 0; i < kPoints; ++i) {
        Real x = std::cos(std::numbers::pi * (i + 0.75) / (kPoints + 0.5));
        Real slope = 1.0;
        for (int iteration = 0; iteration < 20; ++iteration) {
            Real before = 1.0;
            Real value = x;
            for (int n = 2; n <= kPoints; ++n) {
                before = std::exchange(value, ((2 * n - 1) * x * value - (n - 1) * before) / n);
            }
            slope = kPoints * (x * value - before) / (x * x - 1.0);
            x -= value / slope;
        }
        rule[static_cast<std::size_t>(i)] = {x, 2.0 / ((1.0 - x * x) * slope * slope)};
    }
    return rule;
}

}  // namespace

LineExponentials::LineExponentials(Real series_rate, Real shunt_rate, Real delay)
    : at_once(std::exp(-0.5 * delay * (series_rate + shunt_rate))) {
    const Real lo = std::min(series_rate, shunt_rate);
    const Real width = std::max(series_rate, shunt_rate) - lo;
    if (!(width > 0.0)) return;

    static const auto rule = gauss_rule();
    const auto rate_at = [&](Real phi) { return lo + width * std::sin(phi) * std::sin(phi); };
    Real upper = std::numbers::pi / 2.0;
    for (int halving = 0; upper > 0.0; ++halving) {
        // The last part reaches lo: where the rates are nearly lo, or 4^-20 hi
        const bool last = halving == kHalvings || rate_at(upper) <= 1.25 * lo;
        const Real lower = last ? 0.0 : 0.5 * upper;
        const Real parts = delay * rate_at(lower) < kFaded
                               ? std::max(1.0, std::ceil(delay * width * (upper - lower) / kPhasePerPart))
                               : 1.0;
        const Real half = 0.5 * (upper - lower) / parts;
        for (Real part = 0.0; part < parts; part += 1.0) {
            for (const auto& [x, weight] : rule) {
                const Real phi = lower + (2.0 * part + 1.0 + x) * half;
                const Real sine = std::sin(phi);
                const Real cosine = std::cos(phi);
                const Real rate = lo + width * sine * sine;
                const Real share = 2.0 * width * sine * half * weight / (std::numbers::pi * rate);
                rates.push_back(rate);
                own.push_back(-share * sine);
                through.push_back(share * cosine * std::exp(-delay * rate) *
                                  std::sin(delay * width * sine * cosine));
            }
        }
        upper = lower;
    }
}

}  // namespace kirimaspice::devices
