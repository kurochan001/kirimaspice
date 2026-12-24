// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// tests/unit/test_lte_tolerance.cpp
// Test physical quantity-based LTE and tolerance parameters (CHGTOL, TRTOL)
#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"
#include "kirimaspice/core/types.hpp"
#include "linear_transient.hpp"
#include <gtest/gtest.h>
#include <algorithm>
#include <vector>
#include <cmath>

using namespace kirimaspice;

// Test fixture for LTE tolerance tests
class LTEToleranceTest : public ::testing::Test {
protected:
    struct Run {
        solvers::TransientResult result;
        test::StepReport report;
        test::Trajectory path;
        std::size_t points() const { return result.timepoints.size(); }
    };

    /// BDF2 with steps that only the tolerance sets, from an uncharged
    /// capacitor
    static Run charge(double r, double c, double V0, double stop, double lte_reltol) {
        circuit::CircuitGraph circuit;
        const auto system = test::add_rc_ladder(circuit, {r}, {c}, V0);
        SimulationConfig config;
        config.transient.use_initial_conditions = true;
        config.transient.use_adaptive_timestep = true;
        config.transient.adaptive_order = false;
        config.transient.method = IntegrationMethod::GEAR2;
        config.transient.max_step = stop;
        config.transient.lte_reltol = lte_reltol;
        config.transient.lte_abstol = 1e-3 * lte_reltol;
        solvers::TransientSolver solver(circuit, config);
        Run run{solver.solve(0.0, stop, 1e-6), {}, {}};
        EXPECT_EQ(run.result.status, ConvergenceStatus::SUCCESS);
        run.report = test::check_steps(circuit, system, run.result, config.transient);
        run.path = test::trajectory(circuit, system, run.result);
        EXPECT_LT(run.report.worst_formula, 1e-11);
        EXPECT_LE(run.report.worst_step, config.transient.trtol);
        return run;
    }
};

// CHGTOL is the charge below which the tolerance no longer shrinks with the
// charge: LTE_RELTOL max(|Q|, CHGTOL). LTE_ABSTOL is out of the way here, so
// the charge alone sets the steps, and LTE_RELTOL is small enough for the
// error, not the bound of the growth, to do it.
TEST_F(LTEToleranceTest, CHGTOL_TighterRequiresMoreSteps) {
    const Real c = 1e-12, v0 = 5.0, lte_reltol = 1e-6;  // up to 5 pC
    std::vector<std::size_t> points;
    for (const Real chgtol : {1e-9, 1e-10, 1e-11, 1e-14, 1e-16}) {
        SCOPED_TRACE(chgtol);
        circuit::CircuitGraph circuit;
        const auto system = test::add_rc_ladder(circuit, {1e3}, {c}, v0);
        SimulationConfig config;
        config.transient.use_initial_conditions = true;
        config.transient.use_adaptive_timestep = true;
        config.transient.adaptive_order = false;
        config.transient.method = IntegrationMethod::GEAR2;
        config.transient.initial_step = 1e-12;
        config.transient.max_step = 5e-9;
        config.transient.lte_abstol = 1e3;
        config.transient.lte_reltol = lte_reltol;
        config.transient.chgtol = chgtol;
        solvers::TransientSolver solver(circuit, config);
        const auto result = solver.solve(0.0, 5e-9, 1e-12);
        ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
        points.push_back(result.timepoints.size());

        // The error of every step, from the exact solution that starts at the
        // point before; the first three steps have too few points for an estimate
        const auto path = test::trajectory(circuit, system, result);
        Real worst = 0.0;
        for (std::size_t n = 4; n < path.t.size(); ++n) {
            const Real h = path.t[n] - path.t[n - 1];
            const Real q = c * path.x[n][0], last = c * path.x[n - 1][0], before = c * path.x[n - 2][0];
            const Real current = std::max(std::abs(q - last) / h,
                                          std::abs(last - before) / (path.t[n - 1] - path.t[n - 2]));
            const Real tolerance =
                std::max(lte_reltol * std::max({std::abs(q), std::abs(last), chgtol}),
                         h * (config.transient.abstol + lte_reltol * current));
            worst = std::max(worst, std::abs(q - c * test::exact_flow(system, path.x[n - 1], h)[0]) / tolerance);
        }
        EXPECT_LE(worst, config.transient.trtol);
        EXPECT_GT(worst, 0.5);  // the tolerance is used, not only kept
    }
    EXPECT_LT(points[0] * 5 / 4, points[1]);
    EXPECT_LT(points[1] * 5 / 4, points[2]);
    EXPECT_LE(points[2], points[3]);
    // Below the charge itself CHGTOL has no more effect
    EXPECT_LE(points[4], points[3] * 11 / 10);
}

// Test TRTOL effect for inductor circuits
TEST_F(LTEToleranceTest, TRTOL_TighterRequiresMoreSteps) {
    // V0 behind 10 ohm into 1 mH: V_out = V0 exp(-t / 0.1 ms). The steps aim
    // at an estimate of 1, or of TRTOL when that is smaller, so a TRTOL above
    // 1 only decides which steps pass
    const double R = 10.0, L = 1e-3, V0 = 5.0, stop = 1e-3;
    std::vector<std::size_t> points;
    std::vector<double> errors;
    for (const double trtol : {10.0, 1.0, 0.1}) {
        circuit::CircuitGraph circuit;
        circuit.add_voltage_source("V1", "in", "0", V0);
        circuit.add_resistor("R1", "in", "out", R);
        circuit.add_inductor("L1", "out", "0", L);
        const NodeId out = circuit.get_node_id("out");
        SimulationConfig config;
        config.transient.use_initial_conditions = true;
        config.transient.use_adaptive_timestep = true;
        config.transient.adaptive_order = false;
        config.transient.method = IntegrationMethod::GEAR2;
        config.transient.max_step = stop;
        config.transient.trtol = trtol;
        solvers::TransientSolver solver(circuit, config);
        const auto result = solver.solve(0.0, stop, 1e-7);
        ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
        double worst = 0.0;
        for (const auto& point : result.timepoints) {
            worst = std::max(worst, std::abs(point.node_voltages[out - 1] - V0 * std::exp(-point.time * R / L)));
        }
        points.push_back(result.timepoints.size());
        errors.push_back(worst);
    }
    EXPECT_EQ(points[0], points[1]);
    // The error of a step of BDF2 is of order h^3: a tenth of the tolerance
    // shortens the steps to 10^(-1/3) = 0.46 of their length
    EXPECT_GT(points[2], points[1] * 3 / 2);  // 157, 83
    EXPECT_LT(errors[1], 1e-2);
    EXPECT_LT(errors[2], 2.2e-3);
}

// Test accuracy vs tolerance: Tighter tolerance should give better accuracy
TEST_F(LTEToleranceTest, TighterTolerance_BetterAccuracy) {
    const auto relaxed = charge(1e3, 1e-6, 5.0, 5e-3, 1e-2);
    const auto tight = charge(1e3, 1e-6, 5.0, 5e-3, 1e-5);
    EXPECT_GT(tight.points(), 3 * relaxed.points());  // 111, 29
    // 50 mV and 0.69 mV: the error of a step is of order h^3 and that of the
    // run of order h^2, so a thousandth of the tolerance gives about a
    // hundredth of the error
    EXPECT_LT(relaxed.report.worst_error, 5.5e-2);
    EXPECT_LT(tight.report.worst_error, 7.5e-4);
}

// Test charge conservation indirectly via energy conservation in RC circuit
TEST_F(LTEToleranceTest, EnergyConservation_RCCircuit) {
    // 10 V behind 100 ohm into 10 uF, for ten time constants of 1 ms. The
    // stored energy C v^2 / 2 follows the exact one within 0.5 % of its end
    // value C V0^2 / 2, half of what the source gives
    const double C = 10e-6, V0 = 10.0, tau = 1e-3;
    const auto run = charge(100.0, C, V0, 10.0 * tau, 1e-3);
    ASSERT_GT(run.points(), 10u);
    const double full = 0.5 * C * V0 * V0;
    for (std::size_t i = 0; i < run.points(); ++i) {
        const double v = run.path.x[i][0], exact = V0 * (1.0 - std::exp(-run.path.t[i] / tau));
        EXPECT_NEAR(0.5 * C * v * v, 0.5 * C * exact * exact, 5e-3 * full) << run.path.t[i];
    }
}

// Test flux conservation indirectly via energy conservation in RL circuit
TEST_F(LTEToleranceTest, EnergyConservation_RLCircuit) {
    double R = 10.0;     // 10 Ω
    double L = 1e-3;     // 1 mH
    double V0 = 5.0;     // 5V

    circuit::CircuitGraph circuit;
    circuit.add_voltage_source("V1", "in", "0", V0);
    circuit.add_resistor("R1", "in", "out", R);
    circuit.add_inductor("L1", "out", "0", L);
    NodeId node_out = circuit.get_node_id("out");

    SimulationConfig config;
    config.transient.use_adaptive_timestep = true;
    config.transient.method = IntegrationMethod::GEAR2;
    // Start from zero inductor current; without UIC the operating point
    // (the inductor a short, V_out = 0) is already the steady state
    config.transient.use_initial_conditions = true;

    solvers::TransientSolver solver(circuit, config);
    auto result = solver.solve(0.0, 1e-3, 10e-9); // 1ms = 10*tau

    ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);

    // At steady state, I = V0/R
    double I_theory = V0 / R;

    // Energy stored in inductor: E_L = 0.5 * L * I^2
    double E_L_theory = 0.5 * L * I_theory * I_theory;

    // We can't directly measure current in this API, but we can check voltage.
    // From zero current, V_out(t) = V0 exp(-t/tau) for t > 0, tau = L/R; the
    // point at t = 0 holds the initial state. BDF2 of step h has the global
    // error (h/tau)^2 (t/tau) V0 exp(-t/tau) / 3, at most (h/tau)^2 V0 / (3e).
    const double tau = L / R;
    double worst = 0.0, h = 0.0;
    for (size_t j = 1; j < result.timepoints.size(); ++j) {
        const auto& tp = result.timepoints[j];
        h = std::max(h, tp.time - result.timepoints[j - 1].time);
        worst = std::max(worst, std::abs(tp.node_voltages[node_out - 1] - V0 * std::exp(-tp.time / tau)));
    }
    std::cout << "  max |V_out - V0 exp(-t/tau)| = " << worst << " V, largest step " << h << " s" << std::endl;
    double v_final = result.timepoints.back().node_voltages[node_out - 1];
    double v_error_percent = std::abs(v_final) / V0 * 100.0;
    EXPECT_LE(worst, (h / tau) * (h / tau) * V0 / (3.0 * std::exp(1.0)))
        << "RL circuit should follow V0 exp(-t/tau)";

    std::cout << "Flux conservation (RL circuit):" << std::endl;
    std::cout << "  V_out_final = " << v_final << " V (error=" << v_error_percent << "%)" << std::endl;
    std::cout << "  I_theory = " << I_theory << " A" << std::endl;
    std::cout << "  E_L_theory = " << E_L_theory * 1e6 << " μJ" << std::endl;
}
