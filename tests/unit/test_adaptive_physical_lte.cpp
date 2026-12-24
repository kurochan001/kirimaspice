// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <gtest/gtest.h>
#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/devices/capacitor.hpp"
#include "kirimaspice/devices/inductor.hpp"
#include "kirimaspice/devices/waveform.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"
#include "linear_transient.hpp"
#include <algorithm>
#include <cmath>
#include <complex>
#include <memory>
#include <numbers>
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

// A constant current gives a capacitor a charge I t, and a constant voltage
// gives an inductor a flux V t. The line through the last two accepted
// points meets both exactly, also when the step length changes, so nothing
// but the bound of the growth sets the steps, whatever the tolerance.
static void expect_free_growth(const CircuitGraph& circuit, const char* node, Real slope, Real offset) {
    SimulationConfig config;
    config.transient.use_initial_conditions = true;
    config.transient.use_adaptive_timestep = true;
    config.transient.adaptive_order = false;
    config.transient.method = IntegrationMethod::GEAR2;
    config.transient.initial_step = 1e-3;
    config.transient.max_step = 10.0;
    config.transient.lte_abstol = 1e6;  // leaves the decision to the charges
    config.transient.lte_reltol = 1e-9;
    config.transient.chgtol = 1e-30;
    TransientSolver solver(circuit, config);
    const auto result = solver.solve(0.0, 2.0, 1e-3);
    ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
    EXPECT_EQ(result.stats.timestep_rejects, 0u);
    const auto& p = result.timepoints;
    ASSERT_GT(p.size(), 25u);
    const auto id = circuit.get_node_id(node) - 1;
    for (std::size_t n = 1; n < p.size(); ++n) {
        EXPECT_NEAR(p[n].node_voltages[id], offset + slope * p[n].time, 1e-9);
        if (n < 2 || n + 1 >= p.size()) continue;  // the last step ends at the stop time
        const Real growth = (p[n].time - p[n - 1].time) / (p[n - 1].time - p[n - 2].time);
        EXPECT_NEAR(growth, n <= 11 ? 1.1 : 1.2, 1e-6) << n;
    }
}

TEST(TransientAdaptive, ChargePredictionUsesTheLastAcceptedPoint) {
    CircuitGraph circuit;
    circuit.add_current_source("I1", "0", "out", 0.25);
    circuit.add_capacitor("C1", "out", "0", 0.125);
    expect_free_growth(circuit, "out", 2.0, 0.0);
}

TEST(TransientAdaptive, FluxPredictionUsesTheLastAcceptedPoint) {
    CircuitGraph circuit;
    circuit.add_voltage_source("V1", "out", "0", 0.5);
    circuit.add_inductor("L1", "out", "0", 0.25);
    expect_free_growth(circuit, "out", 0.0, 0.5);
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

namespace {

SimulationConfig automatic_order(std::uint32_t max_order, Real max_step) {
    SimulationConfig config;
    config.transient.use_initial_conditions = true;
    config.transient.use_adaptive_timestep = true;
    config.transient.adaptive_order = true;
    config.transient.max_order = max_order;
    config.transient.max_step = max_step;
    return config;
}

}  // namespace

// Up to MAXORD = 2, its default, the automatic order is the one of
// METHOD = GEAR: two steps of BE, then BDF2 without returning to BE.
TEST(TransientAdaptive, AutomaticOrderUpToTwoIsBdf2) {
    for (const bool lc : {false, true}) {
        SCOPED_TRACE(lc ? "LC" : "RC");
        const Real stop = lc ? 1e-3 : 5e-3;
        std::vector<TransientResult> results;
        for (const bool automatic : {true, false}) {
            CircuitGraph circuit;
            if (lc) test::add_series_rlc(circuit, 0.0, 1e-3, 1e-6, 10.0);
            else test::add_rc_ladder(circuit, {1e3}, {1e-6}, 10.0);
            auto config = automatic_order(SimulationConfig().transient.max_order, stop);
            config.transient.adaptive_order = automatic;
            config.transient.method = IntegrationMethod::GEAR2;
            TransientSolver solver(circuit, config);
            results.push_back(solver.solve(0.0, stop, 1e-6));
            ASSERT_EQ(results.back().status, ConvergenceStatus::SUCCESS);
        }
        ASSERT_EQ(results[0].timepoints.size(), results[1].timepoints.size());
        for (std::size_t i = 0; i < results[0].timepoints.size(); ++i) {
            const auto& a = results[0].timepoints[i];
            const auto& b = results[1].timepoints[i];
            ASSERT_EQ(a.time, b.time);
            for (std::size_t k = 0; k < a.node_voltages.size(); ++k) {
                ASSERT_EQ(a.node_voltages[k], b.node_voltages[k]);
            }
        }
    }
}

// With MAXORD = 3 the longer of the steps that BDF2 and BDF3 allow decides.
// On an RC charge that is BDF3, once its history exists.
TEST(TransientAdaptive, MaxordThreeTakesLongerSteps) {
    std::size_t points[2] = {};
    for (const std::uint32_t max_order : {2u, 3u}) {
        SCOPED_TRACE(max_order);
        CircuitGraph circuit;
        const auto system = test::add_rc_ladder(circuit, {1e3}, {1e-6}, 10.0);
        auto config = automatic_order(max_order, 5e-3);
        config.transient.initial_step = 1e-6;
        TransientSolver solver(circuit, config);
        const auto result = solver.solve(0.0, 5e-3, 1e-6);
        ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
        const auto report = test::check_steps(circuit, system, result, config.transient);
        EXPECT_EQ(report.highest_order, static_cast<int>(max_order));
        EXPECT_LT(report.worst_formula, 1e-11);
        EXPECT_LE(report.worst_step, config.transient.trtol);
        EXPECT_LT(report.worst_error, 5e-3);
        points[max_order - 2] = result.timepoints.size();
    }
    EXPECT_LT(points[1], points[0] * 3 / 4);  // 51 and 88
}

namespace {

struct ResonanceRun {
    std::size_t points = 0;
    Real worst_error = 0.0;
};

/// A sine of 1 V and 1 kHz drives a series RLC circuit with the resonance f0
/// and the quality factor q for 5 ms, from rest. The exact v(out) is
/// Im(H e^(j w1 t)) and the free oscillation that v(0) = v'(0) = 0 need, of
/// about 1 kHz / f0 in amplitude.
ResonanceRun drive_resonance(Real f0, Real q, std::uint32_t max_order) {
    const Real w1 = 2 * std::numbers::pi * 1e3, w0 = 2 * std::numbers::pi * f0, zeta = 0.5 / q;
    const Real l = 1e-3, c = 1.0 / (l * w0 * w0), r = 2.0 * zeta * w0 * l;
    CircuitGraph circuit;
    circuit.add_voltage_source_with_waveform("V1", "in", "0", 0.0, false, 0.0, 0.0,
                                             std::make_shared<devices::SinWaveform>(0.0, 1.0, 1e3));
    circuit.add_resistor("R1", "in", "a", r);
    circuit.add_inductor("L1", "a", "out", l);
    circuit.add_capacitor("C1", "out", "0", c);

    auto config = automatic_order(max_order, 5e-4);
    config.transient.initial_step = 1e-6;
    TransientSolver solver(circuit, config);
    const auto result = solver.solve(0.0, 5e-3, 1e-6);
    EXPECT_EQ(result.status, ConvergenceStatus::SUCCESS);

    const std::complex<Real> h = 1.0 / std::complex<Real>(1.0 - w1 * w1 / (w0 * w0), 2.0 * zeta * w1 / w0);
    const Real wd = w0 * std::sqrt(1.0 - zeta * zeta);
    const Real c0 = -h.imag(), s0 = -(h.real() * w1 + zeta * w0 * h.imag()) / wd;
    const auto out = circuit.get_node_id("out") - 1;
    ResonanceRun run{result.timepoints.size(), 0.0};
    for (const auto& p : result.timepoints) {
        const Real t = p.time;
        const Real exact = h.real() * std::sin(w1 * t) + h.imag() * std::cos(w1 * t) +
                           std::exp(-zeta * w0 * t) * (c0 * std::cos(wd * t) + s0 * std::sin(wd * t));
        run.worst_error = std::max(run.worst_error, std::abs(p.node_voltages[out] - exact));
    }
    return run;
}

}  // namespace

// BDF3 is not A-stable: it feeds a weakly damped resonance until the
// tolerance stops the growth of the step. BDF2 damps it. The default MAXORD
// must not meet the first case.
TEST(TransientAdaptive, AutomaticOrderDoesNotFeedAFastResonance) {
    const auto run = drive_resonance(1e5, 1000.0, SimulationConfig().transient.max_order);
    EXPECT_LT(run.worst_error, 0.02);  // BDF2 loses the free oscillation of 0.01 V
    // The current of the free oscillation is as large as that of the drive, so
    // the flux of the inductor makes the steps follow its 500 periods, some ten
    // points each. BDF3 needed ten times as many.
    EXPECT_LT(run.points, 10000u);  // 5193
}

// With MAXORD = 3 the order returns to 2 where BDF3 would need short steps:
// METHOD = GEAR3 follows this resonance with its 5000 periods
TEST(TransientAdaptive, MaxordThreeReturnsToBdf2) {
    const auto run = drive_resonance(1e6, 30.0, 3);
    EXPECT_LT(run.worst_error, 2e-3);
    EXPECT_LT(run.points, 2000u);  // 1187, most of them while the oscillation dies out
}

// The flux of the inductor of an LC circuit is held to SPICE's tolerance of
// a charge: LTE_RELTOL of the flux, or what LTE_RELTOL of the voltage allows
// in the step. The error of a step is the distance of its new current from
// the exact solution that starts at the point before.
TEST(TransientAdaptive, InductorFluxIsWithinItsTolerance) {
    const Real l = 1e-3, c = 1e-6;
    for (const Real reltol : {1e-2, 1e-3, 1e-4}) {
        SCOPED_TRACE(reltol);
        CircuitGraph circuit;
        const auto system = test::add_series_rlc(circuit, 0.0, l, c, 10.0);
        auto config = automatic_order(2, 1e-3);
        config.transient.lte_reltol = reltol;
        config.transient.lte_abstol = 1e6;  // leaves the decision to the charges
        TransientSolver solver(circuit, config);
        const auto result = solver.solve(0.0, 1e-3, 1e-6);
        ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
        const auto path = test::trajectory(circuit, system, result);
        Real worst = 0.0, longest = 0.0;
        // The first three steps have too few points for an estimate
        for (std::size_t n = 4; n < path.t.size(); ++n) {
            const Real h = path.t[n] - path.t[n - 1];
            const auto exact = test::exact_flow(system, path.x[n - 1], h);
            const Real flux = l * path.x[n][0], last = l * path.x[n - 1][0], before = l * path.x[n - 2][0];
            const Real voltage = std::max(std::abs(flux - last) / h,
                                          std::abs(last - before) / (path.t[n - 1] - path.t[n - 2]));
            const Real tolerance = reltol * std::max({std::abs(flux), std::abs(last), h * voltage});
            worst = std::max(worst, std::abs(flux - l * exact[0]) / tolerance);
            longest = std::max(longest, h);
        }
        EXPECT_LE(worst, config.transient.trtol);
        // The tolerance sets the steps: BDF2's error 2/9 h^3 I''' of the
        // oscillation is LTE_RELTOL of the current's amplitude at this h
        const Real step = std::cbrt(4.5 * reltol) * std::sqrt(l * c);
        EXPECT_GT(longest, 0.7 * step);
        EXPECT_LT(longest, 5.0 * step);
    }
}
