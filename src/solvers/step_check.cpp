// Copyright (c) 2027 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "kirimaspice/solvers/step_check.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <numeric>
#include <utility>
#include <vector>

#include <fmt/format.h>

namespace kirimaspice::solvers {

namespace {

// An LC oscillation of ten steps in a period is 3.2 % too slow with the
// trapezoidal rule, more with fewer steps
constexpr std::size_t kStepsOfASwing = 5;
constexpr std::size_t kSwingsInARow = 6;
constexpr Real kPartOfTheRange = 0.25;

/// Follows one waveform from turn to turn
class Swings {
public:
    void see(Real value) {
        low_ = std::min(low_, value);
        high_ = std::max(high_, value);
    }

    /// The range is known: a turn needs a way back of more than its part, and
    /// more than the solver's tolerance
    void begin(const SimulationConfig::Transient& tolerance) {
        const Real size = std::max(std::abs(low_), std::abs(high_));
        least_ = std::max(kPartOfTheRange * (high_ - low_), tolerance.reltol * size + tolerance.vntol);
    }

    /// The next waveform starts at this point, as at a corner of a source
    void restart(Real value, std::size_t point) {
        low_ = high_ = value;
        low_at_ = high_at_ = point;
        way_ = Way::UNKNOWN;
        turn_.reset();
        in_a_row_ = 0;
    }

    void follow(Real value, std::size_t point) {
        if (value > high_) {
            high_ = value;
            high_at_ = point;
        }
        if (value < low_) {
            low_ = value;
            low_at_ = point;
        }
        if (way_ != Way::DOWN && high_ - value > least_) {
            turned(high_at_);
            way_ = Way::DOWN;
            low_ = value;
            low_at_ = point;
        } else if (way_ != Way::UP && value - low_ > least_) {
            turned(low_at_);
            way_ = Way::UP;
            high_ = value;
            high_at_ = point;
        }
    }

    std::size_t short_ones() const { return short_ones_; }
    std::size_t first() const { return first_; }  ///< The point where the short ones begin

private:
    enum class Way : std::uint8_t { UNKNOWN, UP, DOWN };

    void turned(std::size_t point) {
        const auto before = std::exchange(turn_, point);
        if (!before) return;
        if (point - *before >= kStepsOfASwing) {
            in_a_row_ = 0;
            return;
        }
        if (in_a_row_++ == 0) row_from_ = *before;
        if (in_a_row_ == kSwingsInARow) {
            if (short_ones_ == 0) first_ = row_from_;
            short_ones_ += kSwingsInARow;
        } else if (in_a_row_ > kSwingsInARow) {
            ++short_ones_;
        }
    }

    Real low_ = std::numeric_limits<Real>::infinity();
    Real high_ = -std::numeric_limits<Real>::infinity();
    Real least_ = 0.0;
    std::size_t low_at_ = 0;
    std::size_t high_at_ = 0;
    std::optional<std::size_t> turn_;
    std::size_t in_a_row_ = 0;
    std::size_t row_from_ = 0;
    std::size_t short_ones_ = 0;
    std::size_t first_ = 0;
    Way way_ = Way::UNKNOWN;
};

/// 6.47e-08 as "64.7 ns"
std::string seconds(Real value) {
    constexpr std::array<const char*, 6> units{"s", "ms", "us", "ns", "ps", "fs"};
    std::size_t unit = 0;
    while (value != 0.0 && std::abs(value) < 0.9999995 && unit + 1 < units.size()) {
        value *= 1000.0;
        ++unit;
    }
    return fmt::format("{:.4g} {}", value, units[unit]);
}

} // namespace

std::string LongSteps::message() const {
    const std::string more = others == 0 ? "" : fmt::format(" and {} other node{}", others, others == 1 ? "" : "s");
    return fmt::format("the fixed step of {} is too long for V({}){}: from {} on, {} swings take fewer than {} steps each; "
                       "give a shorter TSTEP, or .OPTIONS ADAPTIVE_STEP=1",
                       seconds(step), node, more, seconds(from), swings, kStepsOfASwing);
}

std::optional<LongSteps> find_long_steps(const circuit::CircuitGraph& circuit, const TransientResult& result,
                                         const SimulationConfig::Transient& tolerance) {
    const auto& points = result.timepoints;
    if (!result.fixed_step || points.size() <= kSwingsInARow) return std::nullopt;

    std::vector<Swings> nodes(points.front().node_voltages.size());
    for (const auto& point : points) {
        for (std::size_t i = 0; i < nodes.size(); ++i) nodes[i].see(point.node_voltages[i]);
    }
    for (auto& node : nodes) node.begin(tolerance);

    auto corner = std::ranges::upper_bound(result.corners, points.front().time);
    for (std::size_t k = 0; k < points.size(); ++k) {
        bool restarts = k == 0;
        for (; corner != result.corners.end() && *corner <= points[k].time; ++corner) restarts = true;
        const auto& values = points[k].node_voltages;
        for (std::size_t i = 0; i < nodes.size(); ++i) {
            // A swing may end on the corner
            nodes[i].follow(values[i], k);
            if (restarts) nodes[i].restart(values[i], k);
        }
    }

    std::vector<std::uint32_t> found(nodes.size());
    std::iota(found.begin(), found.end(), 0u);
    std::erase_if(found, [&](std::uint32_t i) { return nodes[i].short_ones() == 0; });
    std::ranges::stable_sort(found, std::greater{}, [&](std::uint32_t i) { return nodes[i].short_ones(); });
    const auto names = circuit.netlist_nodes(found, found.size());
    if (names.empty()) return std::nullopt;
    const auto& worst = nodes[circuit.get_node_id(names.front()) - 1];
    return LongSteps{*result.fixed_step, names.front(), names.size() - 1, points[worst.first()].time, worst.short_ones()};
}

} // namespace kirimaspice::solvers
