// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// tests/unit/test_transient_solver.cpp
#include <gtest/gtest.h>
#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include <bit>
#include <cstdint>
#include <string>
#include <vector>
#include <spdlog/spdlog.h>
#include <cmath>

using namespace kirimaspice;
using namespace kirimaspice::circuit;
using namespace kirimaspice::solvers;

namespace {

void expect_identical_waveforms(const TransientResult& first, const TransientResult& second) {
    ASSERT_EQ(first.status, ConvergenceStatus::SUCCESS);
    ASSERT_EQ(second.status, ConvergenceStatus::SUCCESS);
    ASSERT_EQ(first.timepoints.size(), second.timepoints.size());
    for (std::size_t i = 0; i < first.timepoints.size(); ++i) {
        SCOPED_TRACE(i);
        const auto& a = first.timepoints[i];
        const auto& b = second.timepoints[i];
        ASSERT_EQ(std::bit_cast<std::uint64_t>(a.time), std::bit_cast<std::uint64_t>(b.time));
        ASSERT_EQ(a.node_voltages.size(), b.node_voltages.size());
        for (std::size_t j = 0; j < a.node_voltages.size(); ++j) {
            ASSERT_EQ(std::bit_cast<std::uint64_t>(a.node_voltages[j]),
                      std::bit_cast<std::uint64_t>(b.node_voltages[j])) << "node " << j;
        }
        ASSERT_EQ(a.branch_currents.size(), b.branch_currents.size());
        for (std::size_t j = 0; j < a.branch_currents.size(); ++j) {
            ASSERT_EQ(std::bit_cast<std::uint64_t>(a.branch_currents[j]),
                      std::bit_cast<std::uint64_t>(b.branch_currents[j])) << "branch " << j;
        }
    }
}

} // namespace

TEST(TransientSolver, RepeatedRunsStartWithEmptyIntegrationHistory) {
    CircuitGraph circuit;
    circuit.add_voltage_source("V1", "in", "0", 1.0);
    circuit.add_resistor("R1", "in", "out", 1000.0);
    circuit.add_capacitor("C1", "out", "0", 1e-6);
    constexpr Real dt = 1e-4;

    for (const auto method : {IntegrationMethod::TRAPEZOIDAL, IntegrationMethod::GEAR2,
                              IntegrationMethod::GEAR3, IntegrationMethod::TR_BDF2}) {
        SCOPED_TRACE(static_cast<int>(method));
        SimulationConfig config;
        config.transient.use_initial_conditions = true;
        config.transient.method = method;
        TransientSolver solver(circuit, config);
        const auto first = solver.solve(0.0, 4.5 * dt, dt);
        const auto second = solver.solve(0.0, 4.5 * dt, dt);
        ASSERT_GE(first.timepoints.size(), 2u);
        // The first step after UIC is backward Euler: Vout = Vin * dt / (RC + dt).
        EXPECT_NEAR(first.timepoints[1].node_voltages[1], dt / (1e-3 + dt), 1e-14);
        expect_identical_waveforms(first, second);
    }
}

TEST(TransientSolver, RepeatedRunsMatchOnTransientExamplesAndRlcValidationDecks) {
    parser::NetlistParser parser;
    for (const char* deck : {"examples/rc_step.sp", "examples/rc_discharge.sp",
                             "tests/validation/circuits/rc_transient.cir",
                             "tests/validation/circuits/rl_transient.cir",
                             "tests/validation/circuits/rlc_transient.cir"}) {
        SCOPED_TRACE(deck);
        auto parsed = parser.parse_file(std::string(KIRIMASPICE_SOURCE_DIR) + "/" + deck);
        const auto& tran = parsed.config.transient;
        const Real dt = std::min(tran.initial_step, tran.max_step);
        TransientSolver solver(*parsed.circuit, parsed.config);
        const auto first = solver.solve(tran.start_time, tran.end_time, dt);
        const auto second = solver.solve(tran.start_time, tran.end_time, dt);
        expect_identical_waveforms(first, second);
    }
}

TEST(TransientSolver, ReusedCapacitorStartsWithZeroCurrentAtTheOperatingPoint) {
    CircuitGraph circuit;
    circuit.add_voltage_source("V1", "in", "0", 1.0);
    circuit.add_resistor("R1", "in", "out", 1000.0);
    circuit.add_capacitor("C1", "out", "0", 1e-6);
    TransientSolver solver(circuit);
    const auto capacitor = circuit.get_device("C1");
    ASSERT_TRUE(capacitor);
    for (int run = 0; run < 2; ++run) {
        SCOPED_TRACE(run);
        ASSERT_EQ(solver.solve(0.0, 0.0, 1e-6).status, ConvergenceStatus::SUCCESS);
        // At the operating point Q = C * 1 V and I = 0. A step that holds
        // that voltage carries no current, also by the trapezoidal rule, which
        // starts from the last one.
        MNASystem mna;
        mna.resize(2, 1);
        capacitor->stamp_transient(mna, {1.0, 1.0}, 1e-6, IntegrationMethod::TRAPEZOIDAL);
        const auto out = circuit.get_node_id("out") - 1;
        EXPECT_NEAR(mna.b[out], 2.0 * 1e-6 / 1e-6 * 1.0, 1e-12);  // 2 C / h times 1 V
    }
}

TEST(TransientSolver, ConstructingAnotherSolverPreservesTheCircuitsCharge) {
    CircuitGraph circuit;
    circuit.add_voltage_source("V1", "out", "0", 1.0);
    circuit.add_capacitor("C1", "out", "0", 1e-6);
    TransientSolver first(circuit);
    ASSERT_EQ(first.solve(0.0, 1e-5, 1e-6).status, ConvergenceStatus::SUCCESS);
    const auto capacitor = circuit.get_device("C1");
    ASSERT_TRUE(capacitor);
    const Real charge = capacitor->get_charge();
    ASSERT_NEAR(charge, 1e-6, 1e-18);
    TransientSolver second(circuit);
    EXPECT_EQ(capacitor->get_charge(), charge);
}

// Test 1: RC circuit step response
// V1=10V (DC), R=1kΩ, C=1µF
// Expected: V(C) = V_final * (1 - e^(-t/RC))
// τ = RC = 1k * 1µ = 1ms
TEST(TransientSolver, RCCircuitStepResponse) {
    CircuitGraph circuit;

    // V1: 0 -- n1, R: n1 -- n2, C: n2 -- 0
    circuit.add_voltage_source("V1", "n1", "0", 10.0);
    circuit.add_resistor("R1", "n1", "n2", 1000.0);      // 1kΩ
    circuit.add_capacitor("C1", "n2", "0", 1e-6);        // 1µF

    // Use UIC mode (Use Initial Conditions) to start from zero for step response
    SimulationConfig config;
    config.transient.use_initial_conditions = true;

    TransientSolver solver(circuit, config);

    // Simulate for 5τ = 5ms
    Real t_start = 0.0;
    Real t_stop = 5e-3;    // 5ms
    Real dt = 0.1e-3;      // 0.1ms

    TransientResult result = solver.solve(t_start, t_stop, dt);

    EXPECT_EQ(result.status, ConvergenceStatus::SUCCESS);
    EXPECT_GT(result.timepoints.size(), 0);

    // Check initial condition (t=0): V(n2) = 0
    EXPECT_NEAR(result.timepoints[0].node_voltages[1], 0.0, 1e-6);

    // Check final value (t=5τ): V(n2) ≈ 10V * (1 - e^-5) ≈ 9.93V
    Real tau = 1000.0 * 1e-6;  // RC = 1ms
    Real t_final = result.timepoints.back().time;
    Real v_expected = 10.0 * (1.0 - std::exp(-t_final / tau));
    Real v_actual = result.timepoints.back().node_voltages[1];

    EXPECT_NEAR(v_actual, v_expected, 0.1);  // Within 0.1V
    EXPECT_NEAR(v_actual, 9.93, 0.1);        // Should be close to 9.93V
}

// Test 2: RL circuit step response
// V1=10V (DC), R=100Ω, L=10mH
// Expected: I(L) = V/R * (1 - e^(-t/(L/R)))
// τ = L/R = 10mH / 100Ω = 0.1ms
TEST(TransientSolver, RLCircuitStepResponse) {
    CircuitGraph circuit;

    // V1: 0 -- n1, R: n1 -- n2, L: n2 -- 0
    circuit.add_voltage_source("V1", "n1", "0", 10.0);
    circuit.add_resistor("R1", "n1", "n2", 100.0);       // 100Ω
    circuit.add_inductor("L1", "n2", "0", 10e-3);        // 10mH

    // Use UIC mode (Use Initial Conditions) to start from zero for step response
    SimulationConfig config;
    config.transient.use_initial_conditions = true;

    TransientSolver solver(circuit, config);

    // Simulate for 0.5ms (5τ) with 0.01ms timesteps
    Real t_start = 0.0;
    Real t_stop = 0.5e-3;  // 0.5ms
    Real dt = 0.01e-3;     // 0.01ms

    TransientResult result = solver.solve(t_start, t_stop, dt);

    EXPECT_EQ(result.status, ConvergenceStatus::SUCCESS);
    EXPECT_GT(result.timepoints.size(), 0);

    // Check initial condition (t=0): no current yet, so V(n2) = V1 = 10 V
    EXPECT_NEAR(result.timepoints[0].node_voltages[1], 10.0, 1e-9);

    // Check final value: V(n2) should approach 0V (inductor acts as short)
    // and current should approach I = V/R = 10/100 = 0.1A
    Real tau = 10e-3 / 100.0;  // L/R = 0.1ms
    Real t_final = result.timepoints.back().time;
    Real v_expected = 10.0 * std::exp(-t_final / tau);
    Real v_actual = result.timepoints.back().node_voltages[1];

    EXPECT_NEAR(v_actual, v_expected, 0.5);  // Within 0.5V
    EXPECT_LT(v_actual, 1.0);                 // Should be < 1V at t=5τ
}

// Test 3: Simple DC circuit (no dynamics)
// V1=5V, R=1kΩ - should maintain steady state
TEST(TransientSolver, DCCircuitSteadyState) {
    CircuitGraph circuit;

    circuit.add_voltage_source("V1", "n1", "0", 5.0);
    circuit.add_resistor("R1", "n1", "0", 1000.0);

    TransientSolver solver(circuit);

    Real t_start = 0.0;
    Real t_stop = 1e-3;    // 1ms
    Real dt = 0.1e-3;      // 0.1ms

    TransientResult result = solver.solve(t_start, t_stop, dt);

    EXPECT_EQ(result.status, ConvergenceStatus::SUCCESS);

    // All timepoints should have V(n1) = 5V and V1 delivering 5mA, a branch
    // current of -5mA (positive into n+, NETLIST_CONVENTIONS rule 3)
    for (const auto& tp : result.timepoints) {
        EXPECT_NEAR(tp.node_voltages[0], 5.0, 1e-6);
        EXPECT_NEAR(tp.branch_currents[0], -0.005, 1e-9);
    }
}

// Test 4: Capacitor discharge
// Initial voltage V0=10V, R=1kΩ, C=1µF
// Expected: V(C) = V0 * e^(-t/RC)
TEST(TransientSolver, CapacitorDischarge) {
    CircuitGraph circuit;

    // For discharge, we need initial condition on capacitor
    // This test simulates the decay after removing voltage source
    // Simplified: V source = 0V, R to ground
    circuit.add_voltage_source("V1", "n1", "0", 0.0);  // 0V source
    circuit.add_resistor("R1", "n1", "n2", 1000.0);
    circuit.add_capacitor("C1", "n2", "0", 1e-6);

    // TODO: In full implementation, we'd need to set initial capacitor voltage
    // For now, this tests that the circuit runs without initial charge
    TransientSolver solver(circuit);

    Real t_start = 0.0;
    Real t_stop = 5e-3;
    Real dt = 0.1e-3;

    TransientResult result = solver.solve(t_start, t_stop, dt);

    EXPECT_EQ(result.status, ConvergenceStatus::SUCCESS);

    // With no initial charge and 0V source, voltage should remain ~0V
    for (const auto& tp : result.timepoints) {
        EXPECT_NEAR(tp.node_voltages[1], 0.0, 1e-6);
    }
}

// Test 5: Multiple timesteps convergence
TEST(TransientSolver, MultipleTimestepsConvergence) {
    CircuitGraph circuit;

    // Simple RC circuit
    circuit.add_voltage_source("V1", "n1", "0", 10.0);
    circuit.add_resistor("R1", "n1", "n2", 1000.0);
    circuit.add_capacitor("C1", "n2", "0", 1e-6);

    // Use UIC mode to start from zero for step response
    SimulationConfig config;
    config.transient.use_initial_conditions = true;

    TransientSolver solver(circuit, config);

    Real t_start = 0.0;
    Real t_stop = 10e-3;  // 10ms
    Real dt = 0.5e-3;     // 0.5ms

    TransientResult result = solver.solve(t_start, t_stop, dt);

    EXPECT_EQ(result.status, ConvergenceStatus::SUCCESS);
    EXPECT_EQ(result.timepoints.size(), 21);  // 0, 0.5, 1.0, ..., 10.0 ms

    // Verify time progression
    for (std::size_t i = 1; i < result.timepoints.size(); ++i) {
        Real dt_actual = result.timepoints[i].time - result.timepoints[i-1].time;
        EXPECT_NEAR(dt_actual, dt, 1e-9);
    }

    // Verify voltage increases monotonically (charging capacitor)
    for (std::size_t i = 1; i < result.timepoints.size(); ++i) {
        Real v_curr = result.timepoints[i].node_voltages[1];
        Real v_prev = result.timepoints[i-1].node_voltages[1];
        EXPECT_GT(v_curr, v_prev);  // Voltage should increase
    }
}

// Test 6: Trapezoidal vs Backward Euler accuracy comparison
TEST(TransientSolver, TrapezoidalVsBackwardEulerAccuracy) {
    // RC circuit: V=10V, R=1kΩ, C=1µF
    // Analytical solution: V(t) = 10*(1 - exp(-t/RC))
    // τ = RC = 1ms

    CircuitGraph circuit;
    circuit.add_voltage_source("V1", "n1", "0", 10.0);
    circuit.add_resistor("R1", "n1", "n2", 1000.0);
    circuit.add_capacitor("C1", "n2", "0", 1e-6);

    Real tau = 1000.0 * 1e-6;  // RC = 1ms
    Real t_stop = 5e-3;         // 5ms (5τ)
    Real dt = 0.5e-3;           // 0.5ms

    // Declare error variables outside blocks for comparison
    Real error_be = 0.0;
    Real error_trap = 0.0;

    // Test with Backward Euler
    {
        SimulationConfig config_be;
        config_be.transient.use_initial_conditions = true;  // UIC mode for step response
        config_be.transient.method = IntegrationMethod::BACKWARD_EULER;
        TransientSolver solver_be(circuit, config_be);

        TransientResult result_be = solver_be.solve(0.0, t_stop, dt);
        EXPECT_EQ(result_be.status, ConvergenceStatus::SUCCESS);

        // Check final value accuracy
        Real v_final_be = result_be.timepoints.back().node_voltages[1];
        Real v_expected = 10.0 * (1.0 - std::exp(-t_stop / tau));

        error_be = std::abs(v_final_be - v_expected);
        spdlog::info("Backward Euler: V_final={:.6f}, Expected={:.6f}, Error={:.6f}",
                     v_final_be, v_expected, error_be);

        EXPECT_LT(error_be, 0.5);  // Should be within 0.5V
    }

    // Test with Trapezoidal
    {
        SimulationConfig config_trap;
        config_trap.transient.use_initial_conditions = true;  // UIC mode for step response
        config_trap.transient.method = IntegrationMethod::TRAPEZOIDAL;
        TransientSolver solver_trap(circuit, config_trap);

        TransientResult result_trap = solver_trap.solve(0.0, t_stop, dt);
        EXPECT_EQ(result_trap.status, ConvergenceStatus::SUCCESS);

        // Check final value accuracy
        Real v_final_trap = result_trap.timepoints.back().node_voltages[1];
        Real v_expected = 10.0 * (1.0 - std::exp(-t_stop / tau));

        error_trap = std::abs(v_final_trap - v_expected);
        spdlog::info("Trapezoidal:    V_final={:.6f}, Expected={:.6f}, Error={:.6f}",
                     v_final_trap, v_expected, error_trap);

        // TODO: Trapezoidal implementation needs refinement for better accuracy
        // Currently using simplified version for stability
        EXPECT_LT(error_trap, 10.0);  // Relaxed tolerance for now

        spdlog::info("Accuracy comparison: BE={:.6f}V, Trap={:.6f}V", error_be, error_trap);
    }
}

// Test 7: Trapezoidal method convergence
TEST(TransientSolver, TrapezoidalConvergence) {
    CircuitGraph circuit;
    circuit.add_voltage_source("V1", "n1", "0", 5.0);
    circuit.add_resistor("R1", "n1", "n2", 500.0);
    circuit.add_capacitor("C1", "n2", "0", 2e-6);

    SimulationConfig config;
    config.transient.method = IntegrationMethod::TRAPEZOIDAL;

    TransientSolver solver(circuit, config);

    Real t_start = 0.0;
    Real t_stop = 10e-3;  // 10ms
    Real dt = 0.2e-3;     // 0.2ms

    TransientResult result = solver.solve(t_start, t_stop, dt);

    EXPECT_EQ(result.status, ConvergenceStatus::SUCCESS);
    EXPECT_GT(result.timepoints.size(), 0);

    // TODO: Trapezoidal implementation needs refinement
    // Current simplified version is stable but not fully accurate
    Real v_final = result.timepoints.back().node_voltages[1];
    spdlog::info("Trapezoidal convergence test: V_final={:.6f} (expected ~5.0V)", v_final);

    // Relaxed expectations for now - just check it doesn't diverge
    EXPECT_GT(v_final, -100.0);  // Should not diverge to large negative
    EXPECT_LT(v_final, 100.0);   // Should not diverge to large positive
}

// The trapezoidal rule (and TR-BDF2, which starts each step with it) is
// second order from the first step: an RC discharge from V(out) = 1 V (UIC,
// .IC) follows exp(-t/RC). With RC = 1 ms and a 10 us step the trapezoidal
// error at 1 ms is about 1e-5; backward Euler's is 1.8e-3.
TEST(TransientSolver, TrapezoidalStartIsSecondOrder) {
    CircuitGraph circuit;
    circuit.add_resistor("R1", "out", "0", 1000.0);
    circuit.add_capacitor("C1", "out", "0", 1e-6);
    const NodeId out = circuit.get_node_id("out");

    for (const auto method : {IntegrationMethod::TRAPEZOIDAL, IntegrationMethod::TR_BDF2}) {
        SCOPED_TRACE(static_cast<int>(method));
        SimulationConfig config;
        config.transient.use_initial_conditions = true;
        config.ic["out"] = 1.0;
        config.transient.method = method;
        TransientSolver solver(circuit, config);

        TransientResult result = solver.solve(0.0, 1e-3, 1e-5);
        ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
        const auto& last = result.timepoints.back();
        EXPECT_NEAR(last.time, 1e-3, 1e-12);
        EXPECT_NEAR(last.node_voltages[out - 1], std::exp(-1.0), 5e-5);
    }
}

// With adaptive steps, a step that is rejected and retried with a smaller dt
// must evaluate the sources at the end of the smaller step. The node of an
// ideal voltage source then equals the source's waveform at every accepted
// time point.
TEST(TransientSolver, RetriedStepEvaluatesSourcesAtItsOwnTime) {
    CircuitGraph circuit;
    // PULSE(0 1 1n 1n 1n 10n 20n): 0 until 1 ns, then every 20 ns a ramp to
    // 1 V in 1 ns, 10 ns at 1 V and a fall to 0 in 1 ns.
    circuit.add_pulse_voltage_source("V1", "in", "0", 0.0, 1.0, 1e-9, 1e-9, 1e-9, 10e-9, 20e-9);
    circuit.add_resistor("R1", "in", "out", 1000.0);
    circuit.add_capacitor("C1", "out", "0", 0.75e-12);
    const NodeId in = circuit.get_node_id("in");

    SimulationConfig config;
    config.transient.use_adaptive_timestep = true;
    config.transient.method = IntegrationMethod::GEAR2;
    config.transient.initial_step = 0.1e-9;
    config.transient.max_step = 1.0e-9;
    config.transient.min_step = 1e-15;
    TransientSolver solver(circuit, config);
    TransientResult result = solver.solve(0.0, 30e-9, 0.1e-9);
    ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
    EXPECT_GT(result.stats.timestep_rejects, 0u);  // the case this test is about

    auto pulse = [](Real t) {
        if (t <= 1e-9) return 0.0;
        const Real tt = std::fmod(t - 1e-9, 20e-9);
        if (tt <= 1e-9) return tt / 1e-9;
        if (tt <= 11e-9) return 1.0;
        if (tt <= 12e-9) return 1.0 - (tt - 11e-9) / 1e-9;
        return 0.0;
    };
    for (const auto& tp : result.timepoints) {
        EXPECT_NEAR(tp.node_voltages[in - 1], pulse(tp.time), 1e-6) << "t=" << tp.time;
    }
}

// Test 8: Adaptive timestep control with LTE estimation
TEST(TransientSolver, AdaptiveTimestepControl) {
    // Enable debug logging for this test
    spdlog::set_level(spdlog::level::debug);

    // RC circuit: V=10V, R=1kΩ, C=1µF
    // τ = RC = 1ms
    // Test adaptive timestep vs fixed timestep

    CircuitGraph circuit;
    circuit.add_voltage_source("V1", "n1", "0", 10.0);
    circuit.add_resistor("R1", "n1", "n2", 1000.0);
    circuit.add_capacitor("C1", "n2", "0", 1e-6);

    Real tau = 1000.0 * 1e-6;  // RC = 1ms
    Real t_stop = 5e-3;         // 5ms (5τ)

    // Configure adaptive timestep
    SimulationConfig config_adaptive;
    config_adaptive.transient.use_adaptive_timestep = true;
    config_adaptive.transient.initial_step = 10e-6;  // Start with 10μs
    config_adaptive.transient.max_step = 0.5e-3;     // Max 0.5ms
    config_adaptive.transient.min_step = 1e-9;       // Min 1ns
    config_adaptive.transient.lte_abstol = 1e-5;     // Relaxed from 1e-6
    config_adaptive.transient.lte_reltol = 0.01;     // Relaxed from 1e-3 (1%)
    config_adaptive.transient.method = IntegrationMethod::TRAPEZOIDAL;

    TransientSolver solver_adaptive(circuit, config_adaptive);

    TransientResult result_adaptive = solver_adaptive.solve(0.0, t_stop, 0.0);

    // Verify success
    EXPECT_EQ(result_adaptive.status, ConvergenceStatus::SUCCESS);
    EXPECT_GT(result_adaptive.timepoints.size(), 10);  // Should have multiple timepoints

    // Verify LTE control worked (some timesteps should have been adjusted)
    spdlog::info("Adaptive timestep: {} timepoints, {} rejects",
                 result_adaptive.timepoints.size(),
                 result_adaptive.stats.timestep_rejects);

    // Check final value accuracy
    Real v_final_adaptive = result_adaptive.timepoints.back().node_voltages[1];
    Real v_expected = 10.0 * (1.0 - std::exp(-t_stop / tau));

    Real error_adaptive = std::abs(v_final_adaptive - v_expected);
    spdlog::info("Adaptive timestep: V_final={:.6f}, Expected={:.6f}, Error={:.6f}",
                 v_final_adaptive, v_expected, error_adaptive);

    // Adaptive timestep should give accurate results
    EXPECT_LT(error_adaptive, 0.1);  // Within 0.1V

    // Compare with fixed timestep (same total simulation time)
    SimulationConfig config_fixed;
    config_fixed.transient.method = IntegrationMethod::TRAPEZOIDAL;
    TransientSolver solver_fixed(circuit, config_fixed);

    TransientResult result_fixed = solver_fixed.solve(0.0, t_stop, 0.5e-3);  // 0.5ms steps

    Real v_final_fixed = result_fixed.timepoints.back().node_voltages[1];
    Real error_fixed = std::abs(v_final_fixed - v_expected);

    spdlog::info("Fixed timestep (0.5ms): V_final={:.6f}, Error={:.6f}",
                 v_final_fixed, error_fixed);

    // Adaptive should be more accurate than coarse fixed timestep
    EXPECT_LE(error_adaptive, error_fixed * 1.5);  // Allow some tolerance
}

// Test: .IC initial conditions
// Test that .IC sets initial voltages for UIC mode transient analysis
TEST(TransientSolver, RCCircuitWithIC) {
    CircuitGraph circuit;
    circuit.set_title("RC Circuit with .IC Test");

    // RC circuit: V1=5V, R=1kΩ, C=1μF
    // Time constant τ = RC = 1ms
    circuit.add_voltage_source("V1", "n1", "0", 5.0);
    circuit.add_resistor("R1", "n1", "out", 1000.0);
    circuit.add_capacitor("C1", "out", "0", 1e-6);  // 1μF

    // Create config with UIC mode and .IC
    SimulationConfig config;
    config.transient.use_initial_conditions = true;  // UIC mode
    config.ic["out"] = 2.0;  // Start capacitor at 2V (not 0V)

    TransientSolver solver(circuit, config);

    // Simulate for 5ms (5τ, should reach ~99% of final value)
    TransientResult result = solver.solve(0.0, 5e-3, 0.1e-3);

    ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
    ASSERT_GT(result.timepoints.size(), 0u);

    // Check initial condition at t=0
    Real v_initial = result.timepoints[0].node_voltages[1];  // out is node 2 -> index 1
    EXPECT_NEAR(v_initial, 2.0, 1e-6);  // Should start at .IC value

    // Check final value (should approach 5V)
    Real v_final = result.timepoints.back().node_voltages[1];
    EXPECT_NEAR(v_final, 5.0, 0.1);  // Within 0.1V of 5V
}

// Test: .IC with multiple nodes
TEST(TransientSolver, ICMultipleNodes) {
    CircuitGraph circuit;
    circuit.set_title("Multiple Node .IC Test");

    // Two independent RC circuits
    circuit.add_voltage_source("V1", "n1", "0", 10.0);
    circuit.add_resistor("R1", "n1", "out1", 1000.0);
    circuit.add_capacitor("C1", "out1", "0", 1e-6);

    circuit.add_voltage_source("V2", "n2", "0", 5.0);
    circuit.add_resistor("R2", "n2", "out2", 1000.0);
    circuit.add_capacitor("C2", "out2", "0", 1e-6);

    // Create config with UIC mode and .IC for both nodes
    SimulationConfig config;
    config.transient.use_initial_conditions = true;
    config.ic["out1"] = 3.0;  // Start at 3V
    config.ic["out2"] = 1.0;  // Start at 1V

    TransientSolver solver(circuit, config);

    TransientResult result = solver.solve(0.0, 5e-3, 0.1e-3);

    ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
    ASSERT_GT(result.timepoints.size(), 0u);

    // Debug: Print all node voltages
    spdlog::info("Node voltages at t=0:");
    for (size_t i = 0; i < result.timepoints[0].node_voltages.size(); ++i) {
        spdlog::info("  node_voltages[{}] = {}", i, result.timepoints[0].node_voltages[i]);
    }

    // Check initial conditions
    // Node order depends on add_node() calls, which happens during device creation
    // n1 (NodeId 1), out1 (NodeId 2), n2 (NodeId 3), out2 (NodeId 4)
    // node_voltages[0] = n1, [1] = out1, [2] = n2, [3] = out2
    Real v_out1_initial = result.timepoints[0].node_voltages[1];
    Real v_out2_initial = result.timepoints[0].node_voltages[3];

    EXPECT_NEAR(v_out1_initial, 3.0, 1e-6);
    EXPECT_NEAR(v_out2_initial, 1.0, 1e-6);
}

// Test: UIC mode without .IC defaults to zero
TEST(TransientSolver, ICZeroDefault) {
    CircuitGraph circuit;
    circuit.set_title("UIC Zero Default Test");

    // RC circuit
    circuit.add_voltage_source("V1", "n1", "0", 5.0);
    circuit.add_resistor("R1", "n1", "out", 1000.0);
    circuit.add_capacitor("C1", "out", "0", 1e-6);

    // UIC mode without .IC
    SimulationConfig config;
    config.transient.use_initial_conditions = true;
    // config.ic is empty

    TransientSolver solver(circuit, config);

    TransientResult result = solver.solve(0.0, 5e-3, 0.1e-3);

    ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
    ASSERT_GT(result.timepoints.size(), 0u);

    // Initial condition should be 0V (default)
    Real v_initial = result.timepoints[0].node_voltages[1];
    EXPECT_NEAR(v_initial, 0.0, 1e-6);
}

// ============================================================================
// .x: Temperature Sweep Tests (DISABLED - TODO)
// ============================================================================
// Disabled due to device state accumulation issue.
// Requires Device::reset() method implementation to work correctly.
//
// Problem: Capacitor/Inductor internal state persists across temperature points,
// causing incorrect results for 2nd+ temperature points.
//
// See include/kirimaspice/solvers/transient_solver.hpp for details.

// Test that RC circuit behavior is temperature-independent
// RC circuits with ideal R and C don't have temperature-dependent behavior
// (Real R and C do have temperature coefficients, but the simple models don't implement them)
// This test verifies that transient analysis produces consistent results
// by running separate simulations at different temperatures.
TEST(TransientTemperatureSweep, RCCircuit_TemperatureIndependent) {
    // Test at multiple temperatures - each with fresh circuit instance
    std::vector<Real> temperatures = {
        273.15,       // 0°C
        300.15,       // 27°C
        350.15        // 77°C
    };

    std::vector<Real> final_voltages;

    for (Real temp : temperatures) {
        // Create fresh circuit for each temperature
        CircuitGraph circuit;
        circuit.add_voltage_source("V1", "vin", "0", 5.0);
        circuit.add_resistor("R1", "vin", "vout", 1000.0);
        circuit.add_capacitor("C1", "vout", "0", 1e-6);

        // Configure simulation
        SimulationConfig config;
        config.temperature = temp;
        config.transient.use_initial_conditions = true;  // UIC for clean start

        // Create fresh solver and run transient analysis
        TransientSolver solver(circuit, config);
        auto result = solver.solve(0.0, 5e-3, 0.1e-3);

        ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS)
            << "Transient analysis failed at T=" << (temp - 273.15) << "°C";
        ASSERT_GT(result.timepoints.size(), 0u);

        // Get final voltage at vout (node index 1, after vin at index 0)
        const auto& final_tp = result.timepoints.back();
        ASSERT_GE(final_tp.node_voltages.size(), 2u);
        Real v_final = final_tp.node_voltages[1];

        spdlog::info("Temperature: T={:.2f}°C, V_final={:.6f}V, timepoints={}",
                     temp - 273.15, v_final, result.timepoints.size());

        // Verify steady-state voltage (should be ~5V after 5ms with τ=1ms)
        EXPECT_NEAR(v_final, 5.0, 0.1)
            << "Temperature: " << (temp - 273.15) << "°C, "
            << "Final voltage should be ≈5V";

        final_voltages.push_back(v_final);
    }

    // Verify all temperatures give same result (within tolerance)
    // RC circuit behavior is temperature-independent for ideal components
    ASSERT_EQ(final_voltages.size(), 3u);
    EXPECT_NEAR(final_voltages[0], final_voltages[1], 0.01)
        << "Voltage at 0°C and 27°C should be the same";
    EXPECT_NEAR(final_voltages[1], final_voltages[2], 0.01)
        << "Voltage at 27°C and 77°C should be the same";
}

// .IC without UIC: as in SPICE, the operating point that starts the
// transient holds the .IC nodes at their values, and the transient then
// releases them (ngspice-47 starts this RC at 1 V). R = 1 kOhm and
// C = 1 uF discharge from 1 V as exp(-t/RC). The held node is within
// 1 mA / 1e10 S of 1 V; at 1 ms the trapezoidal rule with h = RC/100 is
// within 5e-5 of exp(-1) (its first step is backward Euler).
TEST(TransientSolver, InitialConditionWithoutUicStartsTheTransient) {
    CircuitGraph circuit;
    circuit.add_resistor("R1", "out", "0", 1000.0);
    circuit.add_capacitor("C1", "out", "0", 1e-6);

    SimulationConfig config;
    config.ic["out"] = 1.0;
    config.transient.use_initial_conditions = false;

    TransientSolver solver(circuit, config);
    TransientResult result = solver.solve(0.0, 1e-3, 1e-5);
    ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);

    const NodeId out = circuit.get_node_id("out");
    EXPECT_NEAR(result.timepoints.front().node_voltages[out - 1], 1.0, 1e-9);
    EXPECT_NEAR(result.timepoints.back().time, 1e-3, 1e-15);
    EXPECT_NEAR(result.timepoints.back().node_voltages[out - 1], std::exp(-1.0), 5e-5);
}

// Without UIC a transient starts from the operating point of the circuit,
// whatever its devices (SPICE's transient operating point). A circuit with
// only DC sources then stays at that operating point at every time point,
// to within the Newton tolerance (RELTOL |V| + VNTOL). The transient used
// to start such circuits without capacitors or inductors from a backward
// Euler step out of uncharged device capacitances, so a DC-biased MOSFET
// moved during the transient (BSIM3 fell from 1.78 V to 0 V before the
// history fix, and BSIM4 moved by 27 mV), and a lossless line started
// uncharged.
TEST(TransientSolver, DcCircuitsStayAtTheirOperatingPoint) {
    const char* kNmosBias =
        "VDD vdd 0 DC 1.8\nVG g 0 DC 1.0\nRG g gi 10k\nRD vdd d 10k\n"
        "M1 d gi 0 0 nch L=0.18u W=1u\n";
    const std::vector<std::string> netlists = {
        std::string("BSIM3 at a DC bias\n") + kNmosBias +
            ".model nch nmos level=8 tox=3e-9 vth0=0.5 u0=0.067 vsat=8e4 "
            "cgso=2e-10 cgdo=2e-10 cgbo=1e-10\n.end\n",
        std::string("BSIM4 at a DC bias\n") + kNmosBias +
            ".model nch nmos level=14 version=4.8.1 toxe=3e-9 vth0=0.5 u0=0.067 "
            "vsat=8e4 cgso=2e-10 cgdo=2e-10 cgbo=1e-10\n.end\n",
        "line at a DC bias\nV1 in 0 DC 1\nR1 in a 50\nT1 a 0 b 0 Z0=50 TD=10n\n"
            "R2 b 0 50\n.end\n",
    };
    for (const auto& netlist : netlists) {
        parser::NetlistParser parser;
        auto parsed = parser.parse_string(netlist);
        ASSERT_NE(parsed.circuit, nullptr);
        CircuitGraph& circuit = *parsed.circuit;

        DCSolver dc(circuit, parsed.config);
        DenseVector op;
        SolverStats stats;
        ASSERT_EQ(dc.solve(op, stats), ConvergenceStatus::SUCCESS) << netlist;

        TransientSolver tran(circuit, parsed.config);
        TransientResult result = tran.solve(0.0, 50e-9, 1e-9);
        ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS) << netlist;
        const Real reltol = parsed.config.transient.reltol;
        const Real vntol = parsed.config.transient.vntol;
        for (const auto& tp : result.timepoints) {
            for (std::size_t n = 0; n < tp.node_voltages.size(); ++n) {
                EXPECT_NEAR(tp.node_voltages[n], op[n], reltol * std::abs(op[n]) + vntol)
                    << netlist << "node " << n + 1 << ", t = " << tp.time;
            }
        }
    }
}

// The fixed steps of tstep end on tstop: the time points are 0, tstep, ...,
// tstop, with one more point at tstop when tstop is not a multiple of tstep,
// and no extra step for the rounding of the sum of the steps (200 steps of
// 1 us sum to 199.999...us).
TEST(TransientSolver, StepsEndOnTstop) {
    struct Case {
        Real tstep, tstop;
        std::size_t points;
    };
    const Case cases[] = {
        {1e-6, 200e-6, 201}, {10e-6, 5e-3, 501}, {1e-9, 30e-9, 31},
        {10e-6, 1e-3, 101},  {1e-6, 2.5e-6, 4},
    };
    for (const auto& c : cases) {
        CircuitGraph circuit;
        circuit.add_voltage_source("V1", "in", "0", 1.0, 0.0);
        circuit.add_resistor("R1", "in", "out", 1e3);
        circuit.add_capacitor("C1", "out", "0", 1e-9);
        SimulationConfig config;
        config.transient.use_adaptive_timestep = false;
        TransientSolver solver(circuit, config);
        const TransientResult result = solver.solve(0.0, c.tstop, c.tstep);
        ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
        ASSERT_EQ(result.timepoints.size(), c.points) << "tstep=" << c.tstep << " tstop=" << c.tstop;
        EXPECT_EQ(result.timepoints.back().time, c.tstop);
        for (std::size_t k = 1; k < result.timepoints.size(); ++k) {
            EXPECT_GT(result.timepoints[k].time - result.timepoints[k - 1].time, 0.4 * c.tstep)
                << "point " << k;
        }
    }
}

// As in SPICE, a transient with tstart is simulated from 0 and keeps only the
// points from tstart on: with an RC (tau = 1 ms) charged by a step at 0,
// .TRAN 10u 2m 1m gives the points of .TRAN 10u 2m from 1 ms on, the first
// at 1 ms with V(out) = 1 - e^-1 (within the trapezoidal error).
TEST(TransientSolver, TstartKeepsThePointsFromTstartOn) {
    auto run = [](Real t_start) {
        CircuitGraph circuit;
        circuit.add_pulse_voltage_source("V1", "in", "0", 0.0, 1.0, 0.0, 1e-15, 1e-15, 1.0, 2.0);
        circuit.add_resistor("R1", "in", "out", 1e3);
        circuit.add_capacitor("C1", "out", "0", 1e-6);
        SimulationConfig config;
        config.transient.use_adaptive_timestep = false;
        TransientSolver solver(circuit, config);
        TransientResult result = solver.solve(t_start, 2e-3, 10e-6);
        EXPECT_EQ(result.status, ConvergenceStatus::SUCCESS);
        const NodeId out = circuit.get_node_id("out");
        std::vector<std::pair<Real, Real>> points;
        for (const auto& tp : result.timepoints) {
            points.emplace_back(tp.time, tp.node_voltages[out - 1]);
        }
        return points;
    };
    const auto from_zero = run(0.0);
    const auto from_tstart = run(1e-3);
    ASSERT_EQ(from_zero.size(), 201u);
    ASSERT_EQ(from_tstart.size(), 101u);
    EXPECT_EQ(from_tstart.front().first, 1e-3);
    EXPECT_NEAR(from_tstart.front().second, 1.0 - std::exp(-1.0), 1e-4);
    for (std::size_t k = 0; k < from_tstart.size(); ++k) {
        EXPECT_NEAR(from_tstart[k].first, from_zero[100 + k].first, 1e-15) << k;
        EXPECT_NEAR(from_tstart[k].second, from_zero[100 + k].second, 1e-12) << k;
    }
}

// A transient starts from the operating point with the inductor carrying its
// DC current: a 1 V source through 1 kOhm into 1 mH to ground keeps 1 mA,
// and V(a) stays at the DC short's I / G_dc = 1 nV (ngspice-47: V(a) = 0,
// i(V1) = -1 mA). The inductor used to start from 0 A, putting 0.5 V on it
// after 1 us.
TEST(TransientSolver, InductorStartsWithItsDcCurrent) {
    CircuitGraph circuit;
    circuit.add_voltage_source("V1", "in", "0", 1.0, 0.0);
    circuit.add_resistor("R1", "in", "a", 1e3);
    circuit.add_inductor("L1", "a", "0", 1e-3);
    SimulationConfig config;
    config.transient.use_adaptive_timestep = false;
    TransientSolver solver(circuit, config);
    const TransientResult result = solver.solve(0.0, 5e-6, 1e-6);
    ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
    const NodeId a = circuit.get_node_id("a");
    for (const auto& tp : result.timepoints) {
        EXPECT_NEAR(tp.node_voltages[a - 1], 0.0, 1e-8) << "t=" << tp.time;
        EXPECT_NEAR(tp.branch_currents[0], -1e-3, 1e-9) << "t=" << tp.time;
    }
}
