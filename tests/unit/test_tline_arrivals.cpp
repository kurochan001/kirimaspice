// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// A corner of a wave on a transmission line gets a time point where it
// arrives (Device::sent_corner, TransientSolver::follow_corners): the line
// reads its waves between accepted points in a straight line, so a corner that
// has none is cut, and the cut stays in every later reflection. The expected
// values are the lattice of reflections between two resistances, a sum of
// delayed copies of the source, which straight lines through its corners give
// exactly.

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <string>

#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"

using namespace kirimaspice;
using solvers::TimePoint;
using solvers::TransientResult;

namespace {

TransientResult run(const std::string& circuit, Real stop, Real step, std::uint32_t most_steps = 100000) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string("t\n" + circuit + "\n.end\n");
    parsed.config.transient.max_timesteps = most_steps;
    solvers::TransientSolver solver(*parsed.circuit, parsed.config);
    return solver.solve(0.0, stop, step);
}

// V(b) of a line of 50 ohm between the resistances source and load
Real lattice(const std::function<Real(Real)>& input, Real delay, Real source, Real load, Real t) {
    const Real near = (source - 50.0) / (source + 50.0);
    const Real far = (load - 50.0) / (load + 50.0);
    Real share = 50.0 / (50.0 + source) * (1.0 + far);
    Real sum = 0.0;
    for (Real passed = delay; passed < t; passed += 2.0 * delay) {
        sum += share * input(t - passed);
        share *= near * far;
    }
    return sum;
}

// V1 is the first element, so its node in is 1; then a 2 and b 3
constexpr std::size_t kFarEnd = 2;

Real pulse(Real t) {  // PWL(0 0 0.1n 1 3n 1 3.1n 0)
    return std::clamp(t / 0.1e-9, 0.0, 1.0) - std::clamp((t - 3e-9) / 0.1e-9, 0.0, 1.0);
}

const std::string kReflecting =
    "V1 in 0 PWL(0 0 0.1n 1 3n 1 3.1n 0)\nR1 in a 10\nT1 a 0 b 0 Z0=50 TD=1.03n\nR2 b 0 1k\n";

}  // namespace

TEST(TLineArrivals, ReflectedEdgesBetweenTheStepsAreExact) {
    // Before, points on the edges were up to 0.3 V off
    for (const std::string options : {"", ".options method=gear", ".options method=tr_bdf2"}) {
        const auto result = run(kReflecting + options, 40e-9, 0.1e-9);
        ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
        for (const auto& point : result.timepoints) {
            EXPECT_NEAR(point.node_voltages[kFarEnd], lattice(pulse, 1.03e-9, 10.0, 1000.0, point.time), 5e-9)
                << options << " " << point.time;
        }
    }
}

TEST(TLineArrivals, OnlyWhereAWaveBends) {
    // Matched ends reflect nothing: one point for each of the two corners at
    // the far end, where the 100 steps of 0.1 ns have none
    const std::string ends = "V1 in 0 PWL(0 0 0.1n 1)\nR1 in a 50\nT1 a 0 b 0 Z0=50 TD=";
    const auto off = run(ends + "1.03n\nR2 b 0 50", 10e-9, 0.1e-9);
    ASSERT_EQ(off.status, ConvergenceStatus::SUCCESS);
    EXPECT_EQ(off.timepoints.size(), 103u);
    for (const Real arrival : {1.03e-9, 1.13e-9}) {
        EXPECT_TRUE(std::ranges::any_of(off.timepoints, [&](const TimePoint& point) {
            return std::abs(point.time - arrival) < 1e-20;
        })) << arrival;
    }
    // A delay of whole steps, and no source that bends
    EXPECT_EQ(run(ends + "1n\nR2 b 0 1k", 10e-9, 0.1e-9).timepoints.size(), 101u);
    EXPECT_EQ(run("V1 in 0 1\nR1 in a 10\nT1 a 0 b 0 Z0=50 TD=1.03n\nR2 b 0 1k", 10e-9, 0.1e-9).timepoints.size(), 101u);
}

TEST(TLineArrivals, ReflectionsComeToAnEndAndAreNoStepsOfItl5) {
    // Each round trip leaves 0.6 of a wave: the points stop once a corner is
    // below the tolerance. ITL5 counts the steps without them.
    const auto result = run(kReflecting, 100e-9, 0.1e-9, 1000);
    ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
    EXPECT_GT(result.timepoints.size(), 1040u);
    const auto late = std::ranges::count_if(result.timepoints, [](const TimePoint& p) { return p.time > 80e-9; });
    EXPECT_NEAR(static_cast<Real>(late), 200.0, 1.0);
    EXPECT_NE(run(kReflecting, 100e-9, 0.1e-9, 900).status, ConvergenceStatus::SUCCESS);
}

TEST(TLineArrivals, OneLineAfterAnother) {
    // Two lines of the same impedance are one line of both delays
    const auto result = run("V1 in 0 PWL(0 0 0.1n 1 3n 1 3.1n 0)\nR1 in a 10\nR2 b 0 1k\n"
                            "T1 a 0 m 0 Z0=50 TD=0.47n\nT2 m 0 b 0 Z0=50 TD=0.56n", 40e-9, 0.1e-9);
    ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
    for (const auto& point : result.timepoints) {
        EXPECT_NEAR(point.node_voltages[kFarEnd], lattice(pulse, 1.03e-9, 10.0, 1000.0, point.time), 5e-9) << point.time;
    }
}
