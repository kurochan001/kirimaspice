// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// A step of a transient costs the same however many source corners are still
// to come: TransientSolver::run_timestepping_loop walks along the ends of its
// segments and moves none of them. A clock has four corners in every period.

#include <gtest/gtest.h>

#include <cmath>
#include <ctime>
#include <string>

#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"

using namespace kirimaspice;

namespace {

constexpr Real kStep = 1e-9;
constexpr std::size_t kSteps = 200000;

struct Run {
    solvers::TransientResult result;
    std::size_t input = 0;  // the place of V(in) among the node voltages
    double seconds = 0.0;   // processor time
};

Run run(const std::string& source) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string("RC\nV1 in 0 " + source + "\nR1 in out 1k\nC1 out 0 1p\n.tran 1n 200u\n.end\n");
    solvers::TransientSolver solver(*parsed.circuit, parsed.config);
    Run done;
    done.input = parsed.circuit->get_node_id("in") - 1;
    const auto start = std::clock();
    done.result = solver.solve(0.0, kSteps * kStep, kStep);
    done.seconds = static_cast<double>(std::clock() - start) / CLOCKS_PER_SEC;
    return done;
}

}  // namespace

TEST(TransientCornerCost, StepsBetweenCornersCostWhatOtherStepsDo) {
    const auto smooth = run("SIN(0 1 250k)");
    const auto clock = run("PULSE(0 1 0 1n 1n 1n 4n)");  // a corner at the end of every step
    for (const auto* each : {&smooth, &clock}) {
        ASSERT_EQ(each->result.status, ConvergenceStatus::SUCCESS);
        ASSERT_EQ(each->result.timepoints.size(), kSteps + 1);
    }

    // No corner is lost or taken twice: the source is 0, 1, 1, 0 at the corners of each period.
    constexpr Real levels[] = {0.0, 1.0, 1.0, 0.0};
    for (std::size_t k = 0; k <= kSteps; ++k) {
        const auto& point = clock.result.timepoints[k];
        ASSERT_NEAR(point.time, static_cast<Real>(k) * kStep, 1e-6 * kStep) << k;
        ASSERT_NEAR(point.node_voltages[clock.input], levels[k % 4], 1e-6) << k;
    }

    // Both runs take the same steps. Moving the corners that are left at each
    // of them made the clock about a hundred times as slow as the sine.
    EXPECT_LT(clock.seconds, 10.0 * smooth.seconds + 0.5);
}
