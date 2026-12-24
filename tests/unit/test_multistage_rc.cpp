// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// tests/unit/test_multistage_rc.cpp
// Ladders of one to five RC sections with adaptive steps. The source is
// switched on at time 0 (UIC), and only the tolerance sets the steps: the
// longest step allowed is the whole run. The limits of the waveform error
// are the measured errors, rounded up.
#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"
#include "kirimaspice/core/types.hpp"
#include "linear_transient.hpp"
#include <gtest/gtest.h>
#include <cmath>
#include <string>

using namespace kirimaspice;

// Test fixture for multi-stage RC filters
class MultistageRCTest : public ::testing::Test {
protected:
    // Create N-stage RC lowpass filter
    // Each stage: R-C to ground
    // Nodes: in -> n1 -> n2 -> ... -> nN (output)
    circuit::CircuitGraph create_multistage_rc(int stages, double R, double C, double V0) {
        circuit::CircuitGraph circuit;
        test::add_rc_ladder(circuit, test::State(stages, R), test::State(stages, C), V0);
        return circuit;
    }

    // Estimate output node ID for N-stage filter
    NodeId get_output_node(const circuit::CircuitGraph& circuit, int stages) {
        std::string output_node_name = "n" + std::to_string(stages);
        return circuit.get_node_id(output_node_name);
    }

    struct Run {
        solvers::TransientResult result;
        test::StepReport report;
        double final_voltage;
        std::size_t points() const { return result.timepoints.size(); }
    };

    /// The response to V0 from time 0 to stop, checked against the exact
    /// waveform and the formulas of the integration method. The automatic
    /// order goes up to 3.
    static Run respond(const test::State& r, const test::State& c, double V0, double stop,
                       IntegrationMethod method, bool adaptive_order) {
        circuit::CircuitGraph circuit;
        const auto system = test::add_rc_ladder(circuit, r, c, V0);
        SimulationConfig config;
        config.transient.use_initial_conditions = true;
        config.transient.use_adaptive_timestep = true;
        config.transient.adaptive_order = adaptive_order;
        config.transient.max_order = 3;
        config.transient.method = method;
        config.transient.max_step = stop;
        solvers::TransientSolver solver(circuit, config);
        Run run{solver.solve(0.0, stop, 1e-6), {}, 0.0};
        EXPECT_EQ(run.result.status, ConvergenceStatus::SUCCESS);
        run.report = test::check_steps(circuit, system, run.result, config.transient);
        run.final_voltage = test::trajectory(circuit, system, run.result).x.back().back();
        EXPECT_LT(run.report.worst_formula, 1e-11);
        EXPECT_LE(run.report.worst_step, config.transient.trtol);
        return run;
    }
};

// Test single-stage RC filter (baseline)
TEST_F(MultistageRCTest, SingleStage_Baseline) {
    const auto run = respond(test::State(1, 1e3), test::State(1, 1e-6), 5.0, 5e-3, IntegrationMethod::GEAR2, false);
    EXPECT_LT(run.report.worst_error, 1.4e-2);
    EXPECT_LT(run.points(), 50u);  // 39
    EXPECT_NEAR(run.final_voltage, 5.0 * (1.0 - std::exp(-5.0)), 1.4e-2);
}

// Test 2-stage RC filter
TEST_F(MultistageRCTest, TwoStage_CascadedResponse) {
    const auto run = respond(test::State(2, 1e3), test::State(2, 1e-6), 5.0, 10e-3, IntegrationMethod::GEAR2, false);
    EXPECT_LT(run.report.worst_error, 1.4e-2);
    EXPECT_LT(run.points(), 80u);  // 63
    EXPECT_NEAR(run.final_voltage, 4.871589, 1.4e-2);
}

// Test 3-stage RC filter
TEST_F(MultistageRCTest, ThreeStage_SlowerResponse) {
    const auto run = respond(test::State(3, 1e3), test::State(3, 1e-6), 5.0, 15e-3, IntegrationMethod::GEAR2, false);
    EXPECT_LT(run.report.worst_error, 1.4e-2);
    EXPECT_LT(run.points(), 135u);  // 112
    EXPECT_NEAR(run.final_voltage, 4.687237, 1.4e-2);
}

// Test 4-stage RC filter (larger system)
TEST_F(MultistageRCTest, FourStage_LargerSystem) {
    const auto run = respond(test::State(4, 1e3), test::State(4, 1e-6), 5.0, 20e-3, IntegrationMethod::GEAR3, false);
    EXPECT_LT(run.report.worst_error, 2e-3);
    EXPECT_LT(run.points(), 170u);  // 147; the small charges of the far sections count too
    EXPECT_NEAR(run.final_voltage, 4.443912, 2e-3);
}

// Test comparison: More stages = slower response
TEST_F(MultistageRCTest, CompareStages_IncreasedDelay) {
    double R = 1000.0;   // 1 kΩ
    double C = 1e-6;     // 1 μF
    double V0 = 5.0;     // 5V
    double t_end = 10e-3; // Common simulation time
    double threshold = V0 * 0.3; // 30% of final value

    std::vector<int> stages = {1, 2, 3};
    std::vector<double> times_to_threshold;

    for (int n : stages) {
        auto circuit = create_multistage_rc(n, R, C, V0);
        NodeId node_out = get_output_node(circuit, n);

        SimulationConfig config;
        config.transient.use_adaptive_timestep = true;
        config.transient.method = IntegrationMethod::GEAR2;
        config.transient.adaptive_order = true;  // Enable adaptive order for stability
        config.transient.use_initial_conditions = true;  // UIC mode for stability

        solvers::TransientSolver solver(circuit, config);
        auto result = solver.solve(0.0, t_end, 1e-6);  // initial dt=1μs

        ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);

        // Find time when output crosses threshold
        double t_cross = -1.0;
        for (const auto& tp : result.timepoints) {
            if (tp.node_voltages[node_out - 1] >= threshold) {
                t_cross = tp.time;
                break;
            }
        }

        ASSERT_GT(t_cross, 0) << n << "-stage should cross threshold";
        times_to_threshold.push_back(t_cross);

        std::cout << n << "-stage: Time to 30% = " << t_cross * 1e3 << " ms" << std::endl;
    }

    // More stages should take longer to reach threshold
    EXPECT_LT(times_to_threshold[0], times_to_threshold[1])
        << "2-stage should be slower than 1-stage";
    EXPECT_LT(times_to_threshold[1], times_to_threshold[2])
        << "3-stage should be slower than 2-stage";
}

// Test stability with different time constants per stage
TEST_F(MultistageRCTest, MixedTimeConstants_Stable) {
    // Sections of 0.1 ms, 1 ms and 10 ms, with the automatic order
    const auto run = respond({1e2, 1e3, 1e4}, {1e-6, 1e-6, 1e-6}, 5.0, 50e-3, IntegrationMethod::GEAR2, true);
    EXPECT_LE(run.result.stats.timestep_rejects, 2)
        << "Mixed time constants should be handled almost without rejects";
    EXPECT_EQ(run.report.highest_order, 3);
    EXPECT_LT(run.report.worst_error, 2.5e-3);
    EXPECT_LT(run.points(), 145u);  // 124
    EXPECT_NEAR(run.final_voltage, 4.935833, 2.5e-3);
}

// Test 5-stage filter (stress test for larger systems)
TEST_F(MultistageRCTest, FiveStage_StressTest) {
    const auto run = respond(test::State(5, 1e2), test::State(5, 1e-6), 10.0, 5e-3, IntegrationMethod::GEAR3, true);
    EXPECT_GT(run.points(), 10u);
    EXPECT_LT(run.points(), 205u);  // 182
    EXPECT_LE(run.result.stats.timestep_rejects, 5u);
    EXPECT_EQ(run.report.highest_order, 3);
    EXPECT_LT(run.report.worst_error, 5e-3);
    EXPECT_NEAR(run.final_voltage, 9.782077, 5e-3);
}
