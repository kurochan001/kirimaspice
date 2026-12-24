// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The junction capacitance of the diode is integrated as a capacitor is
// (device_utils::capacitor_companion): the trapezoidal rule takes the
// capacitor's current at the last accepted point, i = 2C/h (v - v1) - i1.
// With M nearly 0 the capacitance is CJO at every voltage, so a 1 kohm
// resistor driving the reverse-biased diode from a ramp of 0 to -1 V over
// 1 ms (RC = 1 ms) is the RC circuit: v(t) = -(t - RC (1 - exp(-t/RC)))/T,
// which is -exp(-1) at t = T = RC, and the circuit with a capacitor in
// place of the diode gives the same for every method.

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"

using namespace kirimaspice;

namespace {

double final_voltage(const std::string& method) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string(
        "t\nV1 in 0 PWL(0 0 1m -1)\nR1 in out 1k\nD1 out 0 DM\n"
        ".model DM D IS=1e-14 CJO=1e-6 M=1e-8\n.options method=" + method + "\n.end\n");
    solvers::TransientSolver solver(*parsed.circuit, parsed.config);
    const auto result = solver.solve(0.0, 1e-3, 1e-5);
    EXPECT_EQ(result.status, ConvergenceStatus::SUCCESS) << method;
    const NodeId out = parsed.circuit->get_node_id("out");
    return result.timepoints.back().node_voltages.at(out - 1);
}

}  // namespace

TEST(DiodeCapacitanceTransient, TrapezoidalFollowsTheRcSolution) {
    // h = RC/100: the trapezoidal error is of order (h/RC)^2
    EXPECT_NEAR(final_voltage("trap"), -std::exp(-1.0), 1e-4);
}

TEST(DiodeCapacitanceTransient, EveryMethodFollowsTheRcSolution) {
    EXPECT_NEAR(final_voltage("gear"), -std::exp(-1.0), 1e-4);
    EXPECT_NEAR(final_voltage("euler"), -std::exp(-1.0), 3e-3);
}

TEST(DiodeCapacitanceTransient, IntegratesAsTheCapacitorDoesForEveryMethod) {
    // The same circuit with a 1 uF capacitor in place of the diode: the
    // companion of each method, TR-BDF2's two stages among them, is the
    // capacitor's, so the two agree to the rounding of the diode's current
    for (const std::string method : {"trap", "gear", "gear3", "euler", "tr_bdf2"}) {
        parser::NetlistParser parser;
        auto parsed = parser.parse_string("t\nV1 in 0 PWL(0 0 1m -1)\nR1 in out 1k\nC1 out 0 1u\n"
                                          ".options method=" + method + "\n.end\n");
        solvers::TransientSolver solver(*parsed.circuit, parsed.config);
        const auto result = solver.solve(0.0, 1e-3, 1e-5);
        ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS) << method;
        const NodeId out = parsed.circuit->get_node_id("out");
        const double capacitor = result.timepoints.back().node_voltages.at(out - 1);
        EXPECT_NEAR(final_voltage(method), capacitor, 1e-6) << method;
    }
}

TEST(DiodeCapacitanceTransient, TwoRunsOfOneCircuitAgree) {
    // reset_state starts each transient from no capacitor current
    parser::NetlistParser parser;
    auto parsed = parser.parse_string(
        "t\nV1 in 0 PWL(0 0 1m -1)\nR1 in out 1k\nD1 out 0 DM\n"
        ".model DM D IS=1e-14 CJO=1e-6 M=1e-8\n.end\n");
    const NodeId out = parsed.circuit->get_node_id("out");
    solvers::TransientSolver first(*parsed.circuit, parsed.config);
    const double a = first.solve(0.0, 1e-3, 1e-5).timepoints.back().node_voltages.at(out - 1);
    solvers::TransientSolver second(*parsed.circuit, parsed.config);
    const double b = second.solve(0.0, 1e-3, 1e-5).timepoints.back().node_voltages.at(out - 1);
    EXPECT_DOUBLE_EQ(a, b);
}

// The current of a stored charge is dQ/dt, not C(V) dV/dt with the C of
// another time: SPICE integrates the charge (the diode of the ngspice
// manual: CJO, VJ, M, and TT times the current). A constant current then
// moves the charge by I t exactly, with every method and at any step.
TEST(DiodeCapacitanceTransient, ConstantCurrentMovesTheDepletionChargeByIt) {
    const double c0 = 2e-12, vj = 0.8, start = -5.0, i = 1e-5;
    const auto charge = [&](double v) { return 2.0 * c0 * vj * (1.0 - std::sqrt(1.0 - v / vj)); };  // M = 1/2
    for (const std::string method : {"trap", "gear", "gear3", "ndf2", "euler", "tr_bdf2"}) {
        SCOPED_TRACE(method);
        parser::NetlistParser parser;
        auto parsed = parser.parse_string(
            "t\nI1 0 a 10u\nD1 a 0 DM\n.model DM D IS=1e-30 CJO=2p VJ=0.8 M=0.5\n.ic V(a)=-5\n"
            ".options reltol=1e-9 vntol=1e-12 gmin=1e-18 method=" + method + "\n.tran 50n 500n UIC\n.end\n");
        solvers::TransientSolver solver(*parsed.circuit, parsed.config);
        const auto result = solver.solve(0.0, 5e-7, 5e-8);
        ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
        ASSERT_GE(result.timepoints.size(), 11u);
        const NodeId a = parsed.circuit->get_node_id("a") - 1;
        // From the first step on: the start under UIC adds a short one of its own
        const auto& first = result.timepoints.at(1);
        for (std::size_t n = 2; n < result.timepoints.size(); ++n) {
            const auto& point = result.timepoints[n];
            const double moved = charge(point.node_voltages.at(a)) - charge(first.node_voltages.at(a));
            EXPECT_NEAR(moved, i * (point.time - first.time), 1e-9 * 5e-12) << point.time;
        }
        // 5 pC in all, over which the capacitance grows 2.3 times
        EXPECT_NEAR(charge(result.timepoints.back().node_voltages.at(a)), charge(start) + 5e-12, 1e-5 * 5e-12);
    }
}

namespace {

// The charge Q = TT I of a diode without a junction capacitance follows
// Q' = I1(t) - Q/TT. I1 is 1 mA, and falls to -1 mA between 10 and 11 ns.
// Returns the largest error of Q over TT * 1 mA while the diode still
// conducts (it runs out of charge TT ln 2 after the reversal).
double storage_error(const std::string& method, double step) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string(
        "t\nI1 0 a PWL(0 1m 10n 1m 11n -1m 100n -1m)\nD1 a 0 DM\n.model DM D IS=1e-14 TT=10n\n"
        ".options reltol=1e-9 vntol=1e-12 method=" + method + "\n.end\n");
    solvers::TransientSolver solver(*parsed.circuit, parsed.config);
    const auto result = solver.solve(0.0, 16e-9, step);
    EXPECT_EQ(result.status, ConvergenceStatus::SUCCESS);
    const NodeId a = parsed.circuit->get_node_id("a") - 1;
    const double tt = 10.0, ramp = 1.0;  // ns
    // With q = Q / (TT 1 mA): q' = i - q/tt, i = 1 - 2 (t - 10)/ramp on the ramp
    const auto on_ramp = [&](double u) { return 1.0 - 2.0 * (u - tt * -std::expm1(-u / tt)) / ramp; };
    double worst = 0.0;
    for (const auto& point : result.timepoints) {
        const double u = point.time * 1e9 - 10.0;
        const double exact = u <= 0.0    ? 1.0
                             : u <= ramp ? on_ramp(u)
                                         : -1.0 + (on_ramp(ramp) + 1.0) * std::exp(-(u - ramp) / tt);
        const double q = 1e-11 * std::expm1(point.node_voltages.at(a) / (1.380649e-23 * 300.15 / 1.602176634e-19));
        worst = std::max(worst, std::abs(q - exact));
    }
    return worst;
}

}  // namespace

TEST(DiodeCapacitanceTransient, StoredChargeRunsOutAsItsEquationSays) {
    for (const std::string method : {"trap", "gear", "ndf2", "tr_bdf2"}) {
        SCOPED_TRACE(method);
        const double error = storage_error(method, 1e-10);
        // The two backward Euler steps after a corner leave h^2 q'' / 2 = 1e-3
        // each, with q'' = -2 / (ramp TT) on the ramp
        EXPECT_LT(error, 3e-3);
        // Second order: half the step leaves a quarter of the error
        EXPECT_GT(error / storage_error(method, 5e-11), 3.4);
    }
    // Backward Euler leaves that error in each of the ten steps of the ramp
    const double error = storage_error("euler", 1e-10);
    EXPECT_LT(error, 1.2e-2);
    EXPECT_NEAR(error / storage_error("euler", 5e-11), 2.0, 0.3);
}
