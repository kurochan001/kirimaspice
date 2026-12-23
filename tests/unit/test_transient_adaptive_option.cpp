// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// .OPTIONS ADAPTIVE_STEP=1 chooses the variable step, from the local
// truncation error (TransientSolver::run_adaptive_timestepping); without it
// the step stays fixed, as a person decided on 2026-12-06.

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/transient_session.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"

using namespace kirimaspice;

namespace {

// 1 V switched onto 1 kOhm and 1 uF at rest: V(out) = 1 - exp(-t / 1 ms)
std::string rc_step(const std::string& options) {
    return "rc\nV1 in 0 DC 1\nR1 in out 1k\nC1 out 0 1u IC=0\n" + options +
           ".TRAN 10u 5m 0 1m UIC\n.end\n";
}

struct Waveform {
    std::size_t points = 0;
    Real longest_step = 0.0;
    Real shortest_step = 1.0;
    Real worst_error = 0.0;  // against the analytic solution
};

Waveform run(const std::string& netlist) {
    parser::NetlistParser parser;
    auto deck = parser.parse_string(netlist);
    EXPECT_TRUE(deck.circuit);
    const auto& tran = deck.config.transient;
    solvers::TransientSolver solver(*deck.circuit, deck.config);
    // As the program calls it (main.cpp): TSTEP, or TMAX when shorter
    const auto result =
        solver.solve(tran.start_time, tran.end_time, std::min(tran.initial_step, tran.max_step));
    EXPECT_EQ(result.status, ConvergenceStatus::SUCCESS);
    const auto out = deck.circuit->get_node_id("out") - 1;
    Waveform w;
    w.points = result.timepoints.size();
    for (std::size_t i = 0; i < result.timepoints.size(); ++i) {
        const auto& p = result.timepoints[i];
        w.worst_error = std::max(w.worst_error,
                                 std::abs(p.node_voltages[out] - (1.0 - std::exp(-p.time / 1e-3))));
        if (i > 0) {
            const Real step = p.time - result.timepoints[i - 1].time;
            w.longest_step = std::max(w.longest_step, step);
            w.shortest_step = std::min(w.shortest_step, step);
        }
    }
    return w;
}

}  // namespace

TEST(TransientAdaptiveOption, ReadFromOptions) {
    parser::NetlistParser parser;
    EXPECT_FALSE(parser.parse_string(rc_step("")).config.transient.use_adaptive_timestep);
    EXPECT_TRUE(parser.parse_string(rc_step(".OPTIONS ADAPTIVE_STEP=1\n"))
                    .config.transient.use_adaptive_timestep);
    EXPECT_FALSE(parser.parse_string(rc_step(".OPTIONS ADAPTIVE_STEP=0\n"))
                     .config.transient.use_adaptive_timestep);
}

// The default is the one of ngspice
TEST(TransientAdaptiveOption, MaxordIsTwoUnlessGiven) {
    parser::NetlistParser parser;
    EXPECT_EQ(parser.parse_string(rc_step("")).config.transient.max_order, 2u);
    EXPECT_EQ(parser.parse_string(rc_step(".OPTIONS MAXORD=3\n")).config.transient.max_order, 3u);
}

// Without the option every step is the TSTEP of 10 us; with it the step
// grows past TSTEP, up to TMAX, as the waveform flattens. The local error
// allowed in a step is TRTOL (LTE_RELTOL |V| + LTE_ABSTOL), 7 mV at 1 V
// with the defaults, and this decaying circuit does not add up the errors
// of its steps, so the waveform stays within that of the analytic one.
TEST(TransientAdaptiveOption, StepGrowsWithinTheLteTolerance) {
    const Waveform fixed = run(rc_step(""));
    EXPECT_NEAR(fixed.longest_step, 10e-6, 1e-12);
    EXPECT_NEAR(fixed.shortest_step, 10e-6, 1e-12);

    const Waveform adaptive = run(rc_step(".OPTIONS ADAPTIVE_STEP=1\n"));
    EXPECT_GT(adaptive.longest_step, 10.0 * 10e-6);
    EXPECT_LE(adaptive.longest_step, 1e-3 * (1.0 + 1e-9));
    EXPECT_LT(adaptive.points, fixed.points);
    EXPECT_LT(adaptive.worst_error, 7.0 * (1e-3 * 1.0 + 1e-6));
}

// LTE_RELTOL and TRTOL now act: a tighter tolerance takes more points and
// comes closer to the analytic waveform
TEST(TransientAdaptiveOption, TighterToleranceTakesMorePointsAndErrsLess) {
    const Waveform defaults = run(rc_step(".OPTIONS ADAPTIVE_STEP=1\n"));
    for (const char* tighter : {"LTE_RELTOL=1e-5", "TRTOL=0.1"}) {
        const Waveform tight =
            run(rc_step(std::string(".OPTIONS ADAPTIVE_STEP=1 ") + tighter + "\n"));
        EXPECT_GT(tight.points, defaults.points) << tighter;
        EXPECT_LT(tight.worst_error, defaults.worst_error) << tighter;
    }
}

// A session advances by the steps its host asks for and refuses the
// variable step, as it refuses a .STEP sweep
TEST(TransientAdaptiveOption, SessionRefusesTheVariableStep) {
    parser::NetlistParser parser;
    auto deck = parser.parse_string(rc_step(".OPTIONS ADAPTIVE_STEP=1\n"));
    EXPECT_THROW(solvers::TransientSession(std::move(deck), {}, {}), std::invalid_argument);
}
