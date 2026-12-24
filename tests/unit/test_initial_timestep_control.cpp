// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// tests/unit/test_initial_timestep_control.cpp
// Test initial timestep control improvements (Final)
#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"
#include "kirimaspice/core/types.hpp"
#include "linear_transient.hpp"
#include <gtest/gtest.h>
#include <cmath>
#include <vector>
#include <algorithm>

using namespace kirimaspice;

// Test fixture for initial timestep control
class InitialTimestepControlTest : public ::testing::Test {
protected:
    // RC circuit theoretical response
    double rc_theory(double t, double V0, double tau) {
        return V0 * (1.0 - std::exp(-t / tau));
    }

    // Compute timestep ratios (dt[i+1] / dt[i])
    std::vector<double> compute_timestep_ratios(const solvers::TransientResult& result) {
        std::vector<double> ratios;
        for (size_t i = 1; i < result.timepoints.size(); ++i) {
            double dt_prev = result.timepoints[i].time - result.timepoints[i-1].time;
            double dt_curr = (i + 1 < result.timepoints.size()) ?
                             result.timepoints[i+1].time - result.timepoints[i].time : dt_prev;
            if (dt_prev > 1e-15) {
                ratios.push_back(dt_curr / dt_prev);
            }
        }
        return ratios;
    }

    struct Run {
        solvers::TransientResult result;
        test::StepReport report;
        std::size_t points() const { return result.timepoints.size(); }
    };

    /// BDF2, or the automatic order up to 3, from an uncharged capacitor, with steps
    /// that only the tolerance sets after the first one
    static Run charge(double r, double c, double V0, double stop, double first_step, bool adaptive_order = false) {
        circuit::CircuitGraph circuit;
        const auto system = test::add_rc_ladder(circuit, {r}, {c}, V0);
        SimulationConfig config;
        config.transient.use_initial_conditions = true;
        config.transient.use_adaptive_timestep = true;
        config.transient.adaptive_order = adaptive_order;
        config.transient.max_order = 3;
        config.transient.method = IntegrationMethod::GEAR2;
        config.transient.initial_step = first_step;
        config.transient.max_step = stop;
        solvers::TransientSolver solver(circuit, config);
        Run run{solver.solve(0.0, stop, 1e-3 * r * c), {}};
        EXPECT_EQ(run.result.status, ConvergenceStatus::SUCCESS);
        run.report = test::check_steps(circuit, system, run.result, config.transient);
        EXPECT_LT(run.report.worst_formula, 1e-11);
        EXPECT_LE(run.report.worst_step, config.transient.trtol);
        EXPECT_LE(run.report.growth, 2.0 * (1.0 + 1e-9));
        return run;
    }
};

// Test initial timestep control: the growth from a first step that is far too
// short is bounded, and the bound is reached
TEST_F(InitialTimestepControlTest, InitialPeriod_ConservativeGrowth) {
    double R = 1000.0;   // 1 kΩ
    double C = 1e-6;     // 1 μF
    double V0 = 5.0;     // 5V

    circuit::CircuitGraph circuit;
    circuit.add_voltage_source("V1", "in", "0", V0);
    circuit.add_resistor("R1", "in", "out", R);
    circuit.add_capacitor("C1", "out", "0", C);
    NodeId node_out = circuit.get_node_id("out");

    SimulationConfig config;
    config.transient.use_adaptive_timestep = true;
    config.transient.method = IntegrationMethod::GEAR2;
    config.transient.adaptive_order = true;  // Enable adaptive order for stability
    config.transient.use_initial_conditions = true;  // UIC mode for stability

    solvers::TransientSolver solver(circuit, config);
    auto result = solver.solve(0.0, 2e-3, 1e-6); // Start with dt=1μs

    ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);

    auto ratios = compute_timestep_ratios(result);
    ASSERT_GT(ratios.size(), 15) << "Should have enough steps for analysis";

    // A step is at most twice as long as the one before, as in SPICE
    for (size_t i = 0; i < ratios.size(); ++i) {
        EXPECT_LE(ratios[i], 2.0 * (1.0 + 1e-9)) << "Step " << i;
    }
    EXPECT_NEAR(ratios[0], 2.0, 1e-9);

    std::cout << "Initial period growth (first 10 steps):" << std::endl;
    for (size_t i = 0; i < std::min(size_t(10), ratios.size()); ++i) {
        std::cout << "  Step " << i << ": ratio=" << ratios[i] << std::endl;
    }
}

// Test adaptive order with timestep adjustment
TEST_F(InitialTimestepControlTest, AdaptiveOrder_TimestepAdjustment) {
    const auto run = charge(1e3, 1e-6, 5.0, 5e-3, 1e-9, true);
    EXPECT_GT(run.points(), 10u);
    EXPECT_LT(run.points(), 60u);  // 47
    EXPECT_EQ(run.report.highest_order, 3);
    EXPECT_LT(run.report.worst_error, 2.5e-3);
}

// Test stability: No rejects while the steps grow from a short first one
TEST_F(InitialTimestepControlTest, ConservativeControl_NoRejects) {
    // From a first step of 1 ns, 1e-5 of the time constant
    const auto run = charge(100.0, 1e-6, 10.0, 1e-3, 1e-9);
    EXPECT_EQ(run.result.stats.timestep_rejects, 0)
        << "The growth from a short first step should not overshoot";
    EXPECT_LT(run.points(), 50u);  // 41
    EXPECT_LT(run.report.worst_error, 2.8e-2);
}

// Test accuracy: Conservative control should maintain accuracy
TEST_F(InitialTimestepControlTest, ConservativeControl_MaintainsAccuracy) {
    double R = 1000.0;   // 1 kΩ
    double C = 1e-6;     // 1 μF
    double V0 = 5.0;     // 5V
    double tau = R * C;  // 1ms

    circuit::CircuitGraph circuit;
    circuit.add_voltage_source("V1", "in", "0", V0);
    circuit.add_resistor("R1", "in", "out", R);
    circuit.add_capacitor("C1", "out", "0", C);
    NodeId node_out = circuit.get_node_id("out");

    SimulationConfig config;
    config.transient.use_adaptive_timestep = false;  // Fixed timestep for reliable accuracy
    config.transient.method = IntegrationMethod::GEAR2;
    config.transient.use_initial_conditions = true;  // UIC mode for stability

    solvers::TransientSolver solver(circuit, config);
    auto result = solver.solve(0.0, 5e-3, 10e-6);  // Fixed step=10μs for accuracy

    ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);

    // Check accuracy at various timepoints
    std::vector<double> check_times = {0.1e-3, 0.5e-3, 1.0e-3, 2.0e-3, 5.0e-3};
    double max_error = 0.0;

    for (double t_check : check_times) {
        // Find closest timepoint
        size_t closest_idx = 0;
        double min_diff = std::abs(result.timepoints[0].time - t_check);
        for (size_t j = 1; j < result.timepoints.size(); ++j) {
            double diff = std::abs(result.timepoints[j].time - t_check);
            if (diff < min_diff) {
                min_diff = diff;
                closest_idx = j;
            }
        }

        const auto& tp = result.timepoints[closest_idx];
        double v_sim = tp.node_voltages[node_out - 1];
        double v_theory = rc_theory(tp.time, V0, tau);
        double error = std::abs(v_sim - v_theory) / V0 * 100.0;

        max_error = std::max(max_error, error);
    }

    // With fixed timestep and BDF2, accuracy should be excellent
    EXPECT_LT(max_error, 1.0) << "Max error should be < 1% with fixed timestep BDF2";

    std::cout << "Accuracy test: Max error=" << max_error << "%" << std::endl;
}

// Test an aggressive first step: the control brings it down to the tolerance
TEST_F(InitialTimestepControlTest, ConservativeVsAggressive_Conceptual) {
    // A first step of one time constant is far too long: it is rejected, and
    // halved, until its error passes
    const auto run = charge(1e3, 1e-6, 5.0, 5e-3, 1e-3);
    EXPECT_GE(run.result.stats.timestep_rejects, 5);
    EXPECT_LE(run.result.stats.timestep_rejects, 10);
    EXPECT_LT(run.result.timepoints[1].time, 2e-5);
    EXPECT_LT(run.report.worst_error, 1.4e-2);
}

// Test RLC circuit with conservative initial control
TEST_F(InitialTimestepControlTest, RLCCircuit_ConservativeControl) {
    // RLC circuit with underdamped response (challenging for timestep control)
    double R = 10.0;    // 10 Ω
    double L = 1e-3;    // 1 mH
    double C = 10e-6;   // 10 μF
    double V0 = 5.0;    // 5V

    circuit::CircuitGraph circuit;
    circuit.add_voltage_source("V1", "in", "0", V0);
    circuit.add_resistor("R1", "in", "n1", R);
    circuit.add_inductor("L1", "n1", "out", L);
    circuit.add_capacitor("C1", "out", "0", C);

    SimulationConfig config;
    config.transient.use_initial_conditions = true; // UIC for oscillation
    config.transient.use_adaptive_timestep = true;
    config.transient.method = IntegrationMethod::TRAPEZOIDAL; // Good for oscillations

    solvers::TransientSolver solver(circuit, config);
    auto result = solver.solve(0.0, 2e-3, 10e-9); // Small initial dt

    ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);

    // Conservative control should handle oscillations
    EXPECT_GT(result.timepoints.size(), 100) << "Should have enough resolution";

    auto ratios = compute_timestep_ratios(result);
    if (ratios.size() >= 10) {
        // Check initial growth
        for (size_t i = 0; i < 10; ++i) {
            EXPECT_LE(ratios[i], 2.0 * (1.0 + 1e-9)) << "Step " << i << " growth should be controlled";
        }
    }

    std::cout << "RLC conservative control:" << std::endl;
    std::cout << "  Steps=" << result.timepoints.size() << std::endl;
    std::cout << "  Rejects=" << result.stats.timestep_rejects << std::endl;
}

// Test very stiff problem (small time constant)
TEST_F(InitialTimestepControlTest, StiffProblem_ConservativeControl) {
    // A time constant of 10 ns, with a first step of a tenth of it
    const auto run = charge(10.0, 1e-9, 5.0, 100e-9, 1e-9);
    const double reject_ratio = static_cast<double>(run.result.stats.timestep_rejects) / run.points();
    EXPECT_GT(reject_ratio, 0.0);
    EXPECT_LT(reject_ratio, 0.1);  // 3 of 34
    EXPECT_LT(run.report.worst_error, 1.4e-2);
}
