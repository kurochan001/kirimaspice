// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// tests/unit/test_predictor_corrector_lte.cpp
// The error estimates of adaptive steps: predictor-corrector, embedded
// (PHYSICAL) and both (COMBINED). Every circuit starts at rest with its
// source switched on (UIC). The points are compared with the exact waveform
// and with the formula of the integration method on the accepted steps. The
// limits of the waveform error are the measured errors, rounded up.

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

class PredictorCorrectorLTETest : public ::testing::Test {
protected:
    struct Run {
        TransientResult result;
        test::StepReport report;
        std::size_t points() const { return result.timepoints.size(); }
        Real final_voltage(std::size_t node) const { return result.timepoints.back().node_voltages[node]; }
    };

    /// A named method keeps its formula only without the automatic order
    static SimulationConfig adaptive(IntegrationMethod method, ErrorEstimation estimate, Real max_step,
                                     Real trtol = 7.0) {
        SimulationConfig config;
        config.transient.use_initial_conditions = true;
        config.transient.use_adaptive_timestep = true;
        config.transient.adaptive_order = false;
        config.transient.method = method;
        config.transient.error_est = estimate;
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

    /// 10 V behind r, 1 mH and 1 uF: 5.03 kHz without r
    static Run run_rlc(const SimulationConfig& config, Real r, Real stop) {
        CircuitGraph circuit;
        const auto system = test::add_series_rlc(circuit, r, 1e-3, 1e-6, 10.0);
        return run(circuit, system, config, stop);
    }

private:
    static Run run(const CircuitGraph& circuit, const test::LinearSystem& system,
                   const SimulationConfig& config, Real stop) {
        TransientSolver solver(circuit, config);
        Run r{solver.solve(0.0, stop, stop / 500.0), {}};
        EXPECT_EQ(r.result.status, ConvergenceStatus::SUCCESS);
        r.report = test::check_steps(circuit, system, r.result, config.transient);
        EXPECT_LT(r.report.worst_formula, 1e-11);
        if (config.transient.use_adaptive_timestep) {
            EXPECT_LE(r.report.worst_step, config.transient.trtol);
        }
        return r;
    }
};

// Test 1: P-C estimate with the automatic order, up to 3
TEST_F(PredictorCorrectorLTETest, BasicRCCircuitPCMode) {
    auto config = adaptive(IntegrationMethod::GEAR2, ErrorEstimation::PREDICTOR_CORRECTOR, 5e-3, 2.0);
    config.transient.adaptive_order = true;
    config.transient.max_order = 3;
    const auto run = run_rc(config);
    EXPECT_GT(run.points(), 10u);
    EXPECT_LT(run.points(), 60u);  // 47; 501 steps of 10 us
    EXPECT_EQ(run.report.highest_order, 3);
    EXPECT_LT(run.report.worst_error, 5e-3);  // 4.6e-3
    EXPECT_NEAR(run.final_voltage(1), 10.0 * (1.0 - std::exp(-5.0)), 5e-3);
}

// Test 2: The prediction replaces the reference solve and starts Newton's
// iteration, so a step takes one solve instead of two
TEST_F(PredictorCorrectorLTETest, PCReducesIterations) {
    const auto pc = run_rlc(adaptive(IntegrationMethod::GEAR2, ErrorEstimation::PREDICTOR_CORRECTOR, 1e-4),
                            1e2, 1e-4);
    const auto embedded = run_rlc(adaptive(IntegrationMethod::GEAR2, ErrorEstimation::PHYSICAL, 1e-4),
                                  1e2, 1e-4);
    EXPECT_LT(pc.report.worst_error, 6.5e-3);
    EXPECT_LT(embedded.report.worst_error, 1.2e-3);
    EXPECT_LT(4 * pc.result.stats.total_iterations, embedded.result.stats.total_iterations);  // 117, 852
}

// Test 3: COMBINED takes the larger estimate. For BDF2 that is the embedded
// one, the difference from BE. For BDF3 both estimate the error of BDF2, one
// from a solution by BDF2 and one from the distance to the parabola through
// the last points, and take equally many steps
TEST_F(PredictorCorrectorLTETest, CombinedModeUsesMax) {
    for (auto method : {IntegrationMethod::GEAR2, IntegrationMethod::GEAR3}) {
        SCOPED_TRACE(static_cast<int>(method));
        const auto pc = run_rc(adaptive(method, ErrorEstimation::PREDICTOR_CORRECTOR, 5e-3, 2.0));
        const auto embedded = run_rc(adaptive(method, ErrorEstimation::PHYSICAL, 5e-3, 2.0));
        const auto combined = run_rc(adaptive(method, ErrorEstimation::COMBINED, 5e-3, 2.0));
        if (method == IntegrationMethod::GEAR2) {
            EXPECT_GT(embedded.points(), pc.points() + 20);
        } else {
            EXPECT_NEAR(static_cast<double>(pc.points()), static_cast<double>(embedded.points()), 2.0);  // 50, 50
        }
        EXPECT_NEAR(static_cast<double>(combined.points()),
                    static_cast<double>(std::max(pc.points(), embedded.points())), 1.0);
        EXPECT_LT(combined.report.worst_error, 5e-3);
    }
}

// Test 4: P-C mode with the trapezoidal method, on an LC oscillation
TEST_F(PredictorCorrectorLTETest, PCWithTrapezoidal) {
    const auto run = run_rlc(adaptive(IntegrationMethod::TRAPEZOIDAL, ErrorEstimation::PREDICTOR_CORRECTOR, 1e-6),
                             0.0, 1e-4);
    EXPECT_GT(run.points(), 50u);
    EXPECT_LT(run.report.worst_error, 1.6e-3);
    EXPECT_NEAR(run.final_voltage(1), 10.0 * (1.0 - std::cos(1e-4 / std::sqrt(1e-9))), 1.6e-3);
}

// Test 5: A shorter longest step takes more points and errs less
TEST_F(PredictorCorrectorLTETest, PCErrorScalesWithTimestep) {
    std::vector<std::size_t> points;
    std::vector<Real> errors;
    for (Real max_step : {1e-4, 5e-5, 1e-5}) {
        const auto run = run_rc(adaptive(IntegrationMethod::GEAR2, ErrorEstimation::PREDICTOR_CORRECTOR,
                                         max_step, 2.0), 1e-3);
        points.push_back(run.points());
        errors.push_back(run.report.worst_error);
    }
    EXPECT_GT(points[2], points[1]);
    EXPECT_GT(points[1], points[0]);
    // 10 mV, 2.9 mV, 0.12 mV: BDF2 gains the square of the ratio of the
    // steps once they, and not the growth from the first step, set the error
    EXPECT_LT(errors[0], 1.2e-2);
    EXPECT_LT(errors[1], 0.5 * errors[0]);
    EXPECT_LT(errors[2], errors[1] / 15.0);
}

// Test 6: A time constant of 100 ns, a hundred times the first step
TEST_F(PredictorCorrectorLTETest, PCHandlesStiffProblem) {
    const auto run = run_rc(adaptive(IntegrationMethod::GEAR2, ErrorEstimation::PREDICTOR_CORRECTOR, 1e-6, 2.0),
                            1e-6, 1e2, 1e-9);
    EXPECT_LT(run.report.worst_error, 2.8e-2);
    EXPECT_NEAR(run.final_voltage(1), 10.0, 1.2e-3);
}

// Test 7: All three estimates follow the exact waveform
TEST_F(PredictorCorrectorLTETest, CompareErrorEstimationMethods) {
    const struct { ErrorEstimation estimate; Real limit; } cases[] = {
        {ErrorEstimation::PHYSICAL, 5e-3},
        {ErrorEstimation::PREDICTOR_CORRECTOR, 2.8e-2},
        {ErrorEstimation::COMBINED, 5e-3}};
    for (const auto& c : cases) {
        SCOPED_TRACE(static_cast<int>(c.estimate));
        EXPECT_LT(run_rc(adaptive(IntegrationMethod::GEAR2, c.estimate, 5e-3, 2.0)).report.worst_error, c.limit);
    }
}

// Test 8: For backward Euler the prediction is a line, and the estimate the
// error of the step. The steps aim at an estimate of 1, so the error stays
// below 1
TEST_F(PredictorCorrectorLTETest, PCWithBackwardEuler) {
    const auto run = run_rc(adaptive(IntegrationMethod::BACKWARD_EULER, ErrorEstimation::PREDICTOR_CORRECTOR, 5e-3));
    EXPECT_GT(run.points(), 10u);
    EXPECT_LT(run.report.worst_step, 1.0);
    EXPECT_LT(run.report.worst_error, 7.5e-2);
}

// Test 9: The automatic order reaches BDF3 on a damped oscillation
TEST_F(PredictorCorrectorLTETest, PCWithAdaptiveOrder) {
    auto config = adaptive(IntegrationMethod::GEAR2, ErrorEstimation::PREDICTOR_CORRECTOR, 2e-4);
    config.transient.adaptive_order = true;
    config.transient.max_order = 3;
    const auto run = run_rlc(config, 1e2, 2e-4);
    EXPECT_EQ(run.report.highest_order, 3);
    EXPECT_LT(run.report.worst_error, 2.1e-3);
    EXPECT_LE(run.result.stats.timestep_rejects, 5u);
}

// Test 10: Fixed steps do not estimate an error and stay equal
TEST_F(PredictorCorrectorLTETest, PCFixedTimestepConvergence) {
    auto config = adaptive(IntegrationMethod::GEAR2, ErrorEstimation::PREDICTOR_CORRECTOR, 1e-5);
    config.transient.use_adaptive_timestep = false;
    const auto run = run_rc(config);
    EXPECT_EQ(run.points(), 501u);
    EXPECT_LT(run.report.worst_error, 1.3e-3);
}
