// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// tests/unit/test_trapezoidal_variable_step.cpp
// The trapezoidal method with adaptive steps. Every circuit starts at rest
// with its source switched on (UIC). The points are compared with the exact
// waveform and with the trapezoidal formula on the accepted steps, after the
// first step of backward Euler. The limits of the waveform error are the
// measured errors, rounded up.

#include <gtest/gtest.h>
#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"
#include "kirimaspice/core/types.hpp"
#include "linear_transient.hpp"
#include <algorithm>
#include <cmath>
#include <vector>

using namespace kirimaspice;
using namespace kirimaspice::circuit;
using namespace kirimaspice::solvers;

class TrapezoidalVariableStepTest : public ::testing::Test {
protected:
    struct Run {
        TransientResult result;
        test::StepReport report;
        test::Trajectory path;
        std::size_t points() const { return result.timepoints.size(); }
        Real final_voltage() const { return path.x.back().back(); }

        /// The largest distance of the output from 10 V after 1.7 ms
        Real late_swing() const {
            Real swing = 0.0;
            for (std::size_t i = 0; i < path.t.size(); ++i)
                if (path.t[i] > 1.7e-3) swing = std::max(swing, std::abs(path.x[i].back() - 10.0));
            return swing;
        }
    };

    /// The method acts only without the automatic order
    static SimulationConfig adaptive(Real max_step, Real trtol = 2.0,
                                     IntegrationMethod method = IntegrationMethod::TRAPEZOIDAL) {
        SimulationConfig config;
        config.transient.use_initial_conditions = true;
        config.transient.use_adaptive_timestep = true;
        config.transient.adaptive_order = false;
        config.transient.method = method;
        config.transient.error_est = ErrorEstimation::PHYSICAL;
        config.transient.max_step = max_step;
        config.transient.trtol = trtol;
        return config;
    }

    /// 10 V behind 1 kohm into 1 uF: a time constant of 1 ms
    static Run run_rc(const SimulationConfig& config, Real stop = 5e-3, Real r = 1e3, Real c = 1e-6) {
        CircuitGraph circuit;
        const auto system = test::add_rc_ladder(circuit, {r}, {c}, 10.0);
        return run(circuit, system, config, stop);
    }

    /// 10 V behind r, 1 mH and 1 uF: without r an oscillation of 0..20 V
    /// with a period of 0.2 ms
    static Run run_rlc(const SimulationConfig& config, Real r, Real stop) {
        CircuitGraph circuit;
        const auto system = test::add_series_rlc(circuit, r, 1e-3, 1e-6, 10.0);
        return run(circuit, system, config, stop);
    }

private:
    static Run run(const CircuitGraph& circuit, const test::LinearSystem& system,
                   const SimulationConfig& config, Real stop) {
        TransientSolver solver(circuit, config);
        Run r{solver.solve(0.0, stop, stop / 500.0), {}, {}};
        EXPECT_EQ(r.result.status, ConvergenceStatus::SUCCESS);
        r.report = test::check_steps(circuit, system, r.result, config.transient);
        r.path = test::trajectory(circuit, system, r.result);
        EXPECT_LT(r.report.worst_formula, 1e-11);
        EXPECT_LE(r.report.worst_step, config.transient.trtol);
        return r;
    }
};

// Test 1: Basic RC circuit with adaptive steps
TEST_F(TrapezoidalVariableStepTest, BasicRCCircuitAdaptive) {
    const auto run = run_rc(adaptive(5e-3));
    EXPECT_GT(run.points(), 10u);
    EXPECT_NEAR(run.final_voltage(), 10.0 * (1.0 - std::exp(-5.0)), 1.3e-3);
}

// Test 2: The steps grow, so the run takes fewer than the 500 of 10 us
TEST_F(TrapezoidalVariableStepTest, AdaptiveTimestepEfficiency) {
    const auto run = run_rc(adaptive(5e-3));
    EXPECT_LT(run.points(), 100u);  // 86
    EXPECT_GT(run.report.longest, 3e-4);
    EXPECT_LT(run.report.worst_error, 1.3e-3);
}

// Test 3: The trapezoidal rule keeps C (v - 10 V)^2 / 2 + L i^2 / 2 of an LC
// circuit, whatever the steps are: it maps the state by a Cayley transform
TEST_F(TrapezoidalVariableStepTest, EnergyConservationLCCircuit) {
    const auto run = run_rlc(adaptive(1e-5), 0.0, 2e-3);
    const auto energy = [&](std::size_t i) {
        const Real current = run.path.x[i][0], v = run.path.x[i][1] - 10.0;
        return 0.5 * 1e-6 * v * v + 0.5 * 1e-3 * current * current;
    };
    ASSERT_GT(run.points(), 100u);
    for (std::size_t i = 2; i < run.points(); ++i) {
        ASSERT_NEAR(energy(i), energy(1), 1e-10 * energy(1)) << run.path.t[i];
    }
    EXPECT_NEAR(run.late_swing(), 10.0, 0.01);
    EXPECT_LT(run.report.worst_error, 0.2);  // the phase, after ten periods
}

// Test 4: The steps vary, and none is more than twice as long as the one before
TEST_F(TrapezoidalVariableStepTest, TimestepSizeVariation) {
    const auto run = run_rc(adaptive(5e-3));
    ASSERT_GT(run.points(), 10u);
    EXPECT_GT(run.report.longest / run.path.t[1], 1e5);  // from 1 ns to 0.39 ms
    EXPECT_LE(run.report.growth, 2.0 * (1.0 + 1e-9));
}

// Test 5: The whole waveform, against 10 V (1 - exp(-t / 1 ms))
TEST_F(TrapezoidalVariableStepTest, AnalyticalSolutionComparison) {
    const auto run = run_rc(adaptive(5e-3));
    for (std::size_t i = 0; i < run.points(); ++i) {
        EXPECT_NEAR(run.path.x[i][0], 10.0 * (1.0 - std::exp(-run.path.t[i] / 1e-3)), 1.3e-3) << run.path.t[i];
    }
}

// Test 6: The steps aim at an estimate of 1, or of TRTOL when that is
// smaller. Above 1 it only decides which steps pass
TEST_F(TrapezoidalVariableStepTest, DifferentTRTOLValues) {
    const auto loose = run_rc(adaptive(5e-3, 10.0));
    const auto medium = run_rc(adaptive(5e-3, 2.0));
    const auto tight = run_rc(adaptive(5e-3, 0.5));
    EXPECT_EQ(loose.points(), medium.points());
    EXPECT_GT(tight.points(), medium.points() + 10);  // 116, 86
    EXPECT_LT(medium.report.worst_error, 1.3e-3);
    EXPECT_LT(tight.report.worst_error, 0.7 * medium.report.worst_error);
}

// Test 7: A time constant of 100 ns, a hundred times the first step
TEST_F(TrapezoidalVariableStepTest, StiffRCCircuit) {
    const auto run = run_rc(adaptive(1e-6), 1e-6, 1e2, 1e-9);
    EXPECT_LT(run.report.worst_error, 1.3e-3);
    EXPECT_NEAR(run.final_voltage(), 10.0, 1e-3);
}

// Test 8: A damped oscillation until it is at rest
TEST_F(TrapezoidalVariableStepTest, RLCBandpassFilter) {
    const auto run = run_rlc(adaptive(5e-3), 1e2, 5e-3);
    EXPECT_GT(run.points(), 50u);
    EXPECT_LT(run.report.worst_error, 1.2e-3);
    EXPECT_NEAR(run.final_voltage(), 10.0, 1e-3);
}

// Test 9: A first step of one time constant is rejected until it passes
TEST_F(TrapezoidalVariableStepTest, AdaptiveTimestepControl) {
    auto config = adaptive(5e-3);
    config.transient.initial_step = 1e-3;
    const auto run = run_rc(config);
    EXPECT_GT(run.result.stats.timestep_rejects, 3u);
    EXPECT_LE(run.result.stats.timestep_rejects, 10u);
    EXPECT_LT(run.path.t[1], 2e-5);
    EXPECT_LT(run.report.worst_error, 1.5e-3);
}

// Test 10: Backward Euler damps the oscillation that the trapezoidal rule keeps
TEST_F(TrapezoidalVariableStepTest, BetterOscillationPreservation) {
    const auto trapezoidal = run_rlc(adaptive(1e-5, 7.0), 0.0, 2e-3);
    const auto euler = run_rlc(adaptive(1e-5, 7.0, IntegrationMethod::BACKWARD_EULER), 0.0, 2e-3);
    EXPECT_NEAR(trapezoidal.late_swing(), 10.0, 0.01);
    EXPECT_LT(euler.late_swing(), 5.0);  // 3.3: the flux of the inductor keeps its steps short
}
