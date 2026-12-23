// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <gtest/gtest.h>
#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/devices/capacitor.hpp"
#include "kirimaspice/devices/inductor.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"
#include "linear_transient.hpp"
#include <vector>

using namespace kirimaspice;
using namespace kirimaspice::circuit;
using namespace kirimaspice::solvers;

TEST(TransientAdaptive, PhysicalLteUnlocksStepGrowth) {
    CircuitGraph circuit;
    circuit.add_voltage_source("VIN", "vin", "0", 1.0);
    circuit.add_resistor("R1", "vin", "vout", 1000.0);
    circuit.add_capacitor("C1", "vout", "0", 1e-6);

    SimulationConfig config;
    config.transient.use_initial_conditions = true;
    config.transient.use_adaptive_timestep = true;
    config.transient.initial_step = 1e-7;  // an initial step that is small enough
    config.transient.max_step = 1e-3;
    config.transient.min_step = 1e-9;
    config.transient.method = IntegrationMethod::GEAR2;
    config.transient.trtol = 2.0;

    TransientSolver solver(circuit, config);

    Real t_start = 0.0;
    Real t_stop = 2e-3; // 2 ms (about 2 tau)

    auto result = solver.solve(t_start, t_stop, config.transient.initial_step);
    ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
    ASSERT_GT(result.timepoints.size(), 25u);

    std::vector<Real> timesteps;
    timesteps.reserve(result.timepoints.size() - 1);
    for (size_t i = 1; i < result.timepoints.size(); ++i) {
        Real dt = result.timepoints[i].time - result.timepoints[i - 1].time;
        timesteps.push_back(dt);
    }

    ASSERT_FALSE(timesteps.empty());

    bool observed_growth = false;
    for (size_t i = 1; i < timesteps.size(); ++i) {
        // Once history_count is large enough, a growth beyond 1.1 is allowed
        if (i >= 20 && timesteps[i - 1] > 0.0) {
            Real ratio = timesteps[i] / timesteps[i - 1];
            if (ratio > 1.11) {
                observed_growth = true;
                break;
            }
        }
    }

    EXPECT_TRUE(observed_growth);
}

// For v = 2t across C = 1/8, q = t/4. All values are exactly representable.
TEST(TransientAdaptive, ChargePredictionUsesTheLastAcceptedPoint) {
    devices::Capacitor capacitor(1, "C1", 1, 0, 0.125);
    MNASystem mna;
    mna.resize(1, 0);
    capacitor.accept_solution({0.0, 0.0});
    auto stamp = [&](Real dt) {
        mna.zero();
        capacitor.stamp_transient(mna, {}, dt, IntegrationMethod::BACKWARD_EULER);
    };

    stamp(0.25);
    capacitor.accept_solution({0.0, 0.5});
    capacitor.save_state();
    stamp(0.5);
    EXPECT_DOUBLE_EQ(capacitor.get_physical_lte(0.0, {0.0, 1.5}), 0.0);
    // Stepping off the ramp gives Q = 1/4 instead of 3/16.
    EXPECT_DOUBLE_EQ(capacitor.get_physical_lte(0.0, {0.0, 2.0}), 0.25);
    capacitor.accept_solution({0.0, 2.0});

    capacitor.restore_state();
    EXPECT_DOUBLE_EQ(capacitor.get_charge(), 0.0625);
    stamp(0.125);
    EXPECT_DOUBLE_EQ(capacitor.get_physical_lte(0.0, {0.0, 0.75}), 0.0);
}

// At constant voltage the flux changes by exactly h*V even when h changes.
TEST(TransientAdaptive, FluxPredictionUsesTheLastAcceptedPoint) {
    devices::Inductor inductor(1, "L1", 1, 0, 0.25);
    MNASystem mna;
    mna.resize(1, 0);
    inductor.accept_solution({0.0, 0.5});
    auto stamp = [&](Real dt) {
        mna.zero();
        inductor.stamp_transient(mna, {}, dt, IntegrationMethod::BACKWARD_EULER);
    };

    stamp(0.25);
    inductor.accept_solution({0.0, 0.5});
    inductor.save_state();
    stamp(0.5);
    EXPECT_DOUBLE_EQ(inductor.get_physical_lte(0.0, {0.0, 0.5}), 0.0);
    // Doubling the candidate voltage gives flux 5/8 instead of 3/8.
    EXPECT_DOUBLE_EQ(inductor.get_physical_lte(0.0, {0.0, 1.0}), 0.4);
    inductor.accept_solution({0.0, 1.0});

    inductor.restore_state();
    EXPECT_DOUBLE_EQ(inductor.get_flux(), 0.125);
    stamp(0.125);
    EXPECT_DOUBLE_EQ(inductor.get_physical_lte(0.0, {0.0, 0.5}), 0.0);
}

// The DC solution is an equilibrium of the RC differential equation.
// A multistep method must build its history without perturbing that point.
TEST(TransientAdaptive, FixedOrderBDFKeepsAnOperatingPointAtRest) {
    for (auto method : {IntegrationMethod::GEAR2, IntegrationMethod::GEAR3}) {
        SCOPED_TRACE(static_cast<int>(method));
        CircuitGraph circuit;
        circuit.add_voltage_source("V1", "in", "0", 1.0);
        circuit.add_resistor("R1", "in", "out", 1000.0);
        circuit.add_capacitor("C1", "out", "0", 1e-6);
        SimulationConfig config;
        config.transient.use_adaptive_timestep = true;
        config.transient.adaptive_order = false;
        config.transient.method = method;
        config.transient.initial_step = 1e-6;
        config.transient.max_step = 1e-5;
        TransientSolver solver(circuit, config);
        const auto result = solver.solve(0.0, 1e-4, 1e-6);
        ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
        ASSERT_GT(result.timepoints.size(), 4u);
        EXPECT_DOUBLE_EQ(result.timepoints.back().time, 1e-4);
        const auto out = circuit.get_node_id("out") - 1;
        for (const auto& point : result.timepoints) {
            EXPECT_NEAR(point.node_voltages[out], 1.0, 1e-12);
        }
    }
}

// With an initially discharged RC, backward Euler gives v(h) = h/(RC+h)
// for a 1 V step. No previous interval exists for the first derivative.
TEST(TransientAdaptive, NamedMethodsStartFromTheBackwardEulerPoint) {
    for (auto method : {IntegrationMethod::TRAPEZOIDAL, IntegrationMethod::TR_BDF2,
                        IntegrationMethod::GEAR2, IntegrationMethod::GEAR3}) {
        SCOPED_TRACE(static_cast<int>(method));
        CircuitGraph circuit;
        circuit.add_voltage_source("V1", "in", "0", 1.0);
        circuit.add_resistor("R1", "in", "out", 1000.0);
        circuit.add_capacitor("C1", "out", "0", 1e-6);
        SimulationConfig config;
        config.transient.use_initial_conditions = true;
        config.transient.use_adaptive_timestep = true;
        config.transient.adaptive_order = false;
        config.transient.method = method;
        config.transient.initial_step = 1e-5;
        config.transient.max_step = 1e-5;
        TransientSolver solver(circuit, config);
        const auto result = solver.solve(0.0, 1e-5, 1e-5);
        ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
        ASSERT_EQ(result.timepoints.size(), 2u);
        const auto& first = result.timepoints.back();
        EXPECT_DOUBLE_EQ(first.time, 1e-5);
        EXPECT_NEAR(first.node_voltages[circuit.get_node_id("out") - 1],
                    first.time / (1e-3 + first.time), 1e-14);
    }
}

// A step is accepted when its normalized estimate is at most TRTOL, and the
// next step aims at an estimate of 1, or of TRTOL when that is smaller, as
// does the order control, so that a step-size controller's rejected step
// is retried with a shorter one (Hairer, Norsett and Wanner, Solving
// Ordinary Differential Equations I, section II.4). Then each lower TRTOL
// below 1 takes more steps, and a TRTOL above 1 only lets more steps pass.
TEST(TransientAdaptive, LowerTrtolBelowOneTakesMoreSteps) {
    auto simulate = [](Real trtol) {
        CircuitGraph circuit;
        circuit.add_voltage_source("V1", "in", "0", 1.0);
        circuit.add_resistor("R1", "in", "out", 1000.0);
        circuit.add_capacitor("C1", "out", "0", 1e-6);
        SimulationConfig config;
        config.transient.use_initial_conditions = true;
        config.transient.use_adaptive_timestep = true;
        config.transient.initial_step = 1e-5;
        config.transient.max_step = 1e-3;
        config.transient.trtol = trtol;
        TransientSolver solver(circuit, config);
        auto result = solver.solve(0.0, 5e-3, 1e-5);
        EXPECT_EQ(result.status, ConvergenceStatus::SUCCESS) << trtol;
        return result;
    };
    // For tau = 1 ms and h = 10 us, one BE step gives 1 - 1/1.01 V;
    // two half steps give 1 - 1/1.005^2 V. Their normalized estimate
    // is 4.486, between the two acceptance thresholds.
    const auto loose = simulate(7.0);
    const auto unit = simulate(1.0);
    ASSERT_GT(loose.timepoints.size(), 1u);
    ASSERT_GT(unit.timepoints.size(), 1u);
    EXPECT_DOUBLE_EQ(loose.timepoints[1].time, 1e-5);
    EXPECT_LT(unit.timepoints[1].time, loose.timepoints[1].time);
    std::size_t previous = unit.timepoints.size();
    for (Real trtol : {0.5, 0.2, 0.1, 0.05, 0.01}) {
        const std::size_t taken = simulate(trtol).timepoints.size();
        EXPECT_GT(taken, previous) << trtol;
        previous = taken;
    }
}

// A step passes when its estimate is at most TRTOL, so the error that a
// step makes, measured from the exact solution through the point before it,
// must be within TRTOL times LTE_RELTOL |v| + LTE_ABSTOL. The predictor of
// ERROR_EST=pc was a parabola for backward Euler too, whose difference from
// the new point does not contain the h^2 error of that method: steps of up to
// 226 times the scale passed on the LC circuit.
TEST(TransientAdaptive, EveryAcceptedStepIsWithinTheTolerance) {
    for (const bool lc : {false, true}) {
        for (auto method : {IntegrationMethod::BACKWARD_EULER, IntegrationMethod::TRAPEZOIDAL,
                            IntegrationMethod::GEAR2, IntegrationMethod::GEAR3}) {
            for (auto estimate : {ErrorEstimation::PHYSICAL, ErrorEstimation::PREDICTOR_CORRECTOR,
                                  ErrorEstimation::COMBINED}) {
                for (const Real reltol : {1e-2, 1e-3, 1e-4}) {
                    SCOPED_TRACE(testing::Message() << (lc ? "LC" : "RC") << ", method " << static_cast<int>(method)
                                                    << ", estimate " << static_cast<int>(estimate) << ", " << reltol);
                    CircuitGraph circuit;
                    const auto system = lc ? test::add_series_rlc(circuit, 0.0, 1e-3, 1e-6, 10.0)
                                           : test::add_rc_ladder(circuit, {1e3}, {1e-6}, 10.0);
                    const Real stop = lc ? 4e-4 : 5e-3;  // two periods; five time constants
                    SimulationConfig config;
                    config.transient.use_initial_conditions = true;
                    config.transient.use_adaptive_timestep = true;
                    config.transient.adaptive_order = false;
                    config.transient.method = method;
                    config.transient.error_est = estimate;
                    config.transient.lte_reltol = reltol;
                    config.transient.lte_abstol = 1e-3 * reltol;
                    config.transient.max_step = stop;
                    TransientSolver solver(circuit, config);
                    const auto result = solver.solve(0.0, stop, 1e-6);
                    ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
                    const auto report = test::check_steps(circuit, system, result, config.transient);
                    EXPECT_LE(report.worst_step, config.transient.trtol);
                    EXPECT_LT(report.worst_formula, 1e-11);
                }
            }
        }
    }
}
