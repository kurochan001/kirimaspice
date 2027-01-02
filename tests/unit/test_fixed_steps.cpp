// Copyright (c) 2027 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Fixed steps of a transient that are too long (docs/spec/FIXED_STEPS.md). The
// expected values are those of the circuits' own equations.

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <string>
#include <vector>

#include <fmt/format.h>

#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/step_check.hpp"
#include "kirimaspice/solvers/transient_session.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"

using namespace kirimaspice;

namespace {

/// A netlist and its transient
struct Transient {
    explicit Transient(const std::string& lines) : parsed(parser::NetlistParser().parse_string("t\n" + lines + "\n.end\n")) {
        parsed.circuit->set_simulation_config(&parsed.config);
        parsed.circuit->expand_all_subcircuits();
        const auto& tran = parsed.config.transient;
        result = solvers::TransientSolver(*parsed.circuit, parsed.config)
                     .solve(tran.start_time, tran.end_time, std::min(tran.initial_step, tran.max_step));
        EXPECT_EQ(result.status, ConvergenceStatus::SUCCESS) << lines;
    }
    std::vector<Real> wave(const std::string& node) const {
        std::vector<Real> values;
        for (const auto& point : result.timepoints) values.push_back(point.node_voltages.at(parsed.circuit->get_node_id(node) - 1));
        return values;
    }
    auto long_steps() const { return solvers::find_long_steps(*parsed.circuit, result, parsed.config.transient); }

    parser::NetlistParseResult parsed;
    solvers::TransientResult result;
};

/// A comparator whose output, 0 or 5 V, charges 10 nF through 10 kohm up to a
/// threshold that the output sets through R5 and R1
std::string comparator(const std::string& rest) {
    return "B1 o1 0 V=2.5+2.5*tanh(200*(V(p)-V(n)))\nR5 o1 out 100\nC2 out 0 100p\n"
           "R1 out p 10k\nR2 p 0 20k\nR3 p vr 20k\nV1 vr 0 5\nR4 o1 n 10k\nC1 n 0 10n\n.ic V(n)=0\n" + rest;
}

/// The times between two rises through `level`, the shortest first
std::vector<Real> periods_of(const Transient& run, const std::string& node, Real level) {
    const auto values = run.wave(node);
    std::vector<Real> rises, periods;
    for (std::size_t k = 1; k < values.size(); ++k) {
        if (values[k - 1] >= level || values[k] < level) continue;
        const Real from = run.result.timepoints[k - 1].time, to = run.result.timepoints[k].time;
        rises.push_back(from + (to - from) * (level - values[k - 1]) / (values[k] - values[k - 1]));
        if (rises.size() > 1) periods.push_back(rises.back() - rises[rises.size() - 2]);
    }
    std::ranges::sort(periods);
    return periods;
}

/// A transient of 1 us steps whose nodes n1, n2, ... follow `waves` of the step
struct Points {
    explicit Points(const std::vector<std::function<Real(std::size_t)>>& waves, std::size_t count = 60) {
        std::string lines = "t\n";
        for (std::size_t i = 1; i <= waves.size(); ++i) lines += fmt::format("R{0} n{0} 0 1\n", i);
        parsed = parser::NetlistParser().parse_string(lines + ".end\n");
        result.fixed_step = 1e-6;
        for (std::size_t k = 0; k < count; ++k) {
            DenseVector values(waves.size());
            for (std::size_t i = 0; i < waves.size(); ++i) {
                values[parsed.circuit->get_node_id(fmt::format("n{}", i + 1)) - 1] = waves[i](k);
            }
            result.timepoints.push_back({static_cast<Real>(k) * 1e-6, values, {}});
        }
    }
    auto long_steps() const { return solvers::find_long_steps(*parsed.circuit, result, parsed.config.transient); }

    parser::NetlistParseResult parsed;
    solvers::TransientResult result{};
};

/// Up and down between 0 V and `height`, each way in `steps`, from step
/// `first` on, `swings` times; at rest before and behind
std::function<Real(std::size_t)> triangles(std::size_t steps, std::size_t swings, Real height = 1.0, std::size_t first = 10) {
    return [=](std::size_t k) {
        if (k <= first) return 0.0;
        const std::size_t done = std::min((k - first) / steps, swings);
        const Real part = done == swings ? 0.0 : static_cast<Real>((k - first) % steps) / static_cast<Real>(steps);
        return height * (done % 2 == 0 ? part : 1.0 - part);
    };
}

} // namespace

TEST(FixedSteps, ComparatorKeepsItsStateForEveryMethod) {
    // V(p) is 5/20k of the whole conductance at the node, and `share` of the
    // output. The output leaves 5 V where the gain around the loop is 1:
    // 200 * 2.5 * share / cosh(x)^2 = 1 with x = 200 (V(p) - V(n))
    const Real share = (1.0 / 10.1e3) / (1.0 / 10.1e3 + 2.0 / 20e3);
    const Real x = std::acosh(std::sqrt(200.0 * 2.5 * share));
    const Real high = (1.0 - share) * 2.5 + share * (2.5 + 2.5 * std::tanh(x)) - x / 200.0;
    const Real expected = 2.0 * 100e-6 * std::log(high / (5.0 - high));
    for (const std::string method : {"trap", "be", "gear2", "gear3", "ndf2", "tr_bdf2"}) {
        for (const Real step : {1e-6, 2e-7}) {
            const Transient run(comparator(fmt::format(".options method={}\n.tran {} 2m", method, step)));
            const auto periods = periods_of(run, "n", 2.5);
            ASSERT_GE(periods.size(), 7u) << method << " " << step;
            // Each of the two changes comes up to a step late, and a single
            // period also depends on how the output settles behind them
            EXPECT_NEAR(periods[periods.size() / 2], expected, 2.0 * step + 2e-3 * expected) << method << " " << step;
            EXPECT_NEAR(periods.front(), expected, 3.0 * step + 2e-3 * expected) << method << " " << step;
            EXPECT_NEAR(periods.back(), expected, 3.0 * step + 2e-3 * expected) << method << " " << step;
            EXPECT_FALSE(run.long_steps()) << method << " " << step;
        }
    }
}

TEST(FixedSteps, RetakenStepsOfAComparatorAreTheSame) {
    const std::string netlist = "t\n" + comparator(".tran 1u 300u") + "\n.end\n";
    const auto read = [&] { return parser::NetlistParser().parse_string(netlist); };
    solvers::TransientSession once(read()), twice(read());
    while (once.point().time < once.stop_time()) {
        ASSERT_EQ(once.advance(once.stop_time()), ConvergenceStatus::SUCCESS);
        for (int take = 0; take < 2; ++take) {
            for (int step = 0; step < 3 && twice.point().time < twice.stop_time(); ++step) {
                ASSERT_EQ(twice.advance(twice.stop_time()), ConvergenceStatus::SUCCESS);
            }
            twice.rollback();
        }
        ASSERT_EQ(twice.advance(twice.stop_time()), ConvergenceStatus::SUCCESS);
        twice.commit();
        once.commit();
        ASSERT_EQ(once.point().time, twice.point().time);
        ASSERT_EQ(once.point().node_voltages, twice.point().node_voltages) << once.point().time;
    }
}

TEST(FixedSteps, SixShortSwingsInARowAreTooMany) {
    // The first swing begins with the rest before it, and the last has no turn behind it
    const auto found = Points({triangles(4, 8)}).long_steps();
    ASSERT_TRUE(found);
    EXPECT_EQ(found->node, "n1");
    EXPECT_EQ(found->others, 0u);
    EXPECT_EQ(found->step, 1e-6);
    EXPECT_NEAR(found->from, 14e-6, 1e-12);
    EXPECT_EQ(found->swings, 6u);
    EXPECT_EQ(found->message(), "the fixed step of 1 us is too long for V(n1): from 14 us on, 6 swings take fewer than "
                                "5 steps each; give a shorter TSTEP, or .OPTIONS ADAPTIVE_STEP=1");

    EXPECT_FALSE(Points({triangles(4, 7)}).long_steps());
    EXPECT_FALSE(Points({triangles(5, 9)}).long_steps());
    EXPECT_FALSE(Points({triangles(5, 9)}, 3).long_steps());
}

TEST(FixedSteps, TheWorstNodeIsNamed) {
    const auto found = Points({triangles(4, 8), triangles(5, 9), triangles(2, 15), triangles(3, 9)}).long_steps();
    ASSERT_TRUE(found);
    EXPECT_EQ(found->node, "n3");
    EXPECT_EQ(found->others, 2u);
    EXPECT_EQ(found->swings, 13u);
    EXPECT_NE(found->message().find("V(n3) and 2 other nodes: "), std::string::npos) << found->message();

    const auto two = Points({triangles(4, 8), triangles(2, 15)}).long_steps();
    ASSERT_TRUE(two);
    EXPECT_NE(two->message().find("V(n2) and 1 other node: "), std::string::npos) << two->message();
}

TEST(FixedSteps, SmallSwingsDoNotCount) {
    // 20 % and 30 % of the range, which the rise at the end sets
    const auto with_rise = [](Real height) {
        return Points({[=](std::size_t k) { return k > 50 ? 1.0 : triangles(3, 9, height)(k); }}).long_steps();
    };
    EXPECT_FALSE(with_rise(0.2));
    EXPECT_TRUE(with_rise(0.3));
    // The last digits of a node at rest, within RELTOL
    EXPECT_FALSE(Points({[](std::size_t k) { return 5.0 + (k % 2 == 0 ? 1e-3 : 0.0); }}).long_steps());
    EXPECT_TRUE(Points({[](std::size_t k) { return 5.0 + (k % 2 == 0 ? 1e-2 : 0.0); }}).long_steps());
}

TEST(FixedSteps, CornersOfSourcesBeginAnew) {
    Points points({triangles(4, 11)});
    ASSERT_TRUE(points.long_steps());
    points.result.corners = {30e-6};  // four short swings before it, five behind
    EXPECT_FALSE(points.long_steps());
}

TEST(FixedSteps, AdaptiveStepsAreNotJudged) {
    Points points({triangles(2, 15)});
    points.result.fixed_step.reset();
    EXPECT_FALSE(points.long_steps());
}

TEST(FixedSteps, RingingOfAnLcCircuit) {
    // 1 uH and 1 nF ring with a period of 199 ns behind the corner at 1 us: in
    // seven steps of 30 ns with a warning, in thirteen of 15 ns without
    const auto at = [](const std::string& step, const std::string& options = "") {
        return Transient("V1 in 0 PULSE(0 1 1u 1n 1n 1 2)\nR1 in a 1\nL1 a b 1u\nC1 b 0 1n\n" + options + ".tran " + step + " 4u");
    };
    const auto coarse = at("30n").long_steps();
    ASSERT_TRUE(coarse);
    EXPECT_EQ(coarse->node, "b");
    EXPECT_NEAR(coarse->from, 1e-6, 120e-9);
    EXPECT_FALSE(at("15n").long_steps());
    EXPECT_FALSE(at("30n", ".options adaptive_step=1\n").long_steps());
}

TEST(FixedSteps, CornersOfAClockAndOfALineAreKnown) {
    // A clock with five steps in a period, and the echoes on an open line of one step
    const Transient clock("V1 a 0 PULSE(0 1 0 10n 10n 490n 1u)\nR1 a b 1k\nC1 b 0 50p\n.tran 200n 20u");
    EXPECT_FALSE(clock.long_steps());
    EXPECT_FALSE(clock.result.corners.empty());
    const Transient line("V1 a 0 PULSE(0 1 0 1p 1p 1 2)\nR1 a b 1\nT1 b 0 c 0 Z0=50 TD=10n\nR2 c 0 1meg\n.tran 10n 1u");
    EXPECT_FALSE(line.long_steps());
    EXPECT_GT(line.result.corners.size(), 20u);
}
