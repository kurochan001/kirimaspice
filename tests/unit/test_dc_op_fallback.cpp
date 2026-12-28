// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// When Newton's method alone does not reach the operating point, the DC
// solver tries Gmin stepping and then source stepping without being asked
// (DCSolver::solve_with_fallback), as a person decided on 2026-12-06, then
// Gmin stepping by decades and a pseudo-transient; .OPTIONS OP_FALLBACK=0
// leaves the failure.

#include <gtest/gtest.h>

#include <cmath>
#include <limits>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/spdlog.h>

#include "kirimaspice/core/device_utils.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/convergence_checker.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"

using namespace kirimaspice;

namespace {

struct GateSolve {
    ConvergenceStatus status;
    Real v_gate = 0.0;
    std::uint32_t iterations = 0;
};

// A JFET's gate driven from `volts` through `ohms`, drain and source
// grounded: two gate junctions in parallel
GateSolve solve_gate(Real volts, Real ohms, const std::string& options) {
    const std::string netlist = "gate\nV1 in 0 DC " + std::to_string(volts) + "\nR1 in g " +
                                std::to_string(ohms) +
                                "\nJ1 0 g 0 JM\n.MODEL JM NJF(IS=1e-14 N=1)\n" + options + ".end\n";
    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);
    EXPECT_TRUE(result.circuit);
    solvers::DCSolver solver(*result.circuit, result.config);
    DenseVector solution;
    SolverStats stats;
    GateSolve run{solver.solve(solution, stats)};
    if (run.status == ConvergenceStatus::SUCCESS) {
        run.v_gate = solution[result.circuit->get_node_id("g") - 1];
        run.iterations = stats.total_iterations;
    }
    return run;
}

// (volts - V) / ohms = 2 IS (exp(V / Vt) - 1) at 300.15 K; the GMIN of
// 1e-12 S across each junction is below the tolerance
Real analytic_gate(Real volts, Real ohms) {
    constexpr Real is = 1e-14;
    const Real vt = core::compute_thermal_voltage(300.15);
    Real v = 0.7;
    for (int i = 0; i < 100; ++i) {
        const Real f = (volts - v) / ohms - 2.0 * is * std::expm1(v / vt);
        const Real df = -1.0 / ohms - 2.0 * is / vt * std::exp(v / vt);
        v -= f / df;
    }
    return v;
}

}  // namespace

// Without junction limiting, Newton's method from 0 V overshoots the gate
// of 5 V through 10 Ohm and does not converge in ITL1 = 100 iterations; the
// fallback reaches the analytic operating point within the solver's own
// tolerance, RELTOL |V| + VNTOL
TEST(DCOperatingPointFallback, SteppingReachesWhatNewtonAloneDoesNot) {
    const GateSolve without = solve_gate(5.0, 10.0, ".OPTIONS VOLTAGE_LIMITING=0 OP_FALLBACK=0\n");
    EXPECT_NE(without.status, ConvergenceStatus::SUCCESS);

    const GateSolve with = solve_gate(5.0, 10.0, ".OPTIONS VOLTAGE_LIMITING=0\n");
    ASSERT_EQ(with.status, ConvergenceStatus::SUCCESS);
    const Real expected = analytic_gate(5.0, 10.0);
    EXPECT_NEAR(with.v_gate, expected, 1e-3 * std::abs(expected) + 1e-6);
}

// A circuit that Newton's method solves is solved as before: the same
// point in the same number of iterations, with or without the fallback
TEST(DCOperatingPointFallback, ConvergingCircuitIsNotAffected) {
    const GateSolve with = solve_gate(5.0, 10.0, "");
    const GateSolve without = solve_gate(5.0, 10.0, ".OPTIONS OP_FALLBACK=0\n");
    ASSERT_EQ(with.status, ConvergenceStatus::SUCCESS);
    ASSERT_EQ(without.status, ConvergenceStatus::SUCCESS);
    EXPECT_EQ(with.v_gate, without.v_gate);
    EXPECT_EQ(with.iterations, without.iterations);
    const Real expected = analytic_gate(5.0, 10.0);
    EXPECT_NEAR(with.v_gate, expected, 1e-3 * std::abs(expected) + 1e-6);
}

// A Schmitt trigger just past its upper threshold: Newton's method from 0 V
// wanders, and the default Gmin range (from 1 uS) and source stepping do not
// help. Gmin stepping by decades from 10 mS, the last stepping, finds the state
// that ngspice-42 finds with its own gmin stepping (run 2026-12-18):
// V(c2) = 5 V.
TEST(DCOperatingPointFallback, GminByDecadesIsTheLastAid) {
    const std::string trigger =
        "Schmitt trigger\nVCC vcc 0 5\nVin in 0 1.5\nRB in b1 1k\nRC1 vcc c1 10k\nRC2 vcc c2 1k\n"
        "R1 c1 b2 10k\nR2 b2 0 22k\nRE e 0 220\nQ1 c1 b1 e QN\nQ2 c2 b2 e QN\n"
        ".model QN NPN IS=1e-14 BF=100\n";
    auto solve = [](const std::string& netlist, Real& c2) {
        parser::NetlistParser parser;
        auto parsed = parser.parse_string(netlist);
        solvers::DCSolver solver(*parsed.circuit, parsed.config);
        DenseVector x;
        SolverStats stats;
        const auto status = solver.solve(x, stats);
        if (status == ConvergenceStatus::SUCCESS) c2 = x[parsed.circuit->get_node_id("c2") - 1];
        return status;
    };
    Real c2 = 0.0;
    EXPECT_NE(solve(trigger + ".options op_fallback=0\n.end\n", c2), ConvergenceStatus::SUCCESS);
    ASSERT_EQ(solve(trigger + ".end\n", c2), ConvergenceStatus::SUCCESS);
    EXPECT_NEAR(c2, 5.0, 2e-3);
}

// An amplifier of two inverting stages with positive feedback. On the way down from 10 mS
// Newton's iteration fails at a step of a decade, and goes on by half of it
// (solve_with_gmin_stepping). The voltages are those of ngspice-47 (run
// 2026-12-27, RELTOL=1e-9).
TEST(DCOperatingPointFallback, GminStepThatFailsIsHalved) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string(
        "amplifier\nVDD vcc 0 5\nVIN in 0 1\nRI in b1 10k\nRE1 e1 0 47\nRC1 b2 vcc 470\nQ1 b2 b1 e1 qn\n"
        "RE2 e2 vcc 10\nRC2 out 0 470\nQ2 out b2 e2 qp\nRF out b1 100k\n"
        ".model qn NPN(IS=1e-15 BF=200 VAF=100)\n.model qp PNP(IS=1e-15 BF=100 VAF=50)\n"
        ".options RELTOL=1e-6\n.end\n");
    DenseVector x;
    SolverStats stats;
    ASSERT_EQ(solvers::DCSolver(*parsed.circuit, parsed.config).solve(x, stats), ConvergenceStatus::SUCCESS);
    const auto v = [&](const char* node) { return x[parsed.circuit->get_node_id(node) - 1]; };
    EXPECT_NEAR(v("b1"), 1.064252, 1e-5);
    EXPECT_NEAR(v("b2"), 4.062385, 1e-5);
    EXPECT_NEAR(v("out"), 4.814282, 1e-5);
    EXPECT_NEAR(v("e1"), 0.3023239, 1e-5);
    EXPECT_NEAR(v("e2"), 4.853129, 1e-5);
}

// The same kind of amplifier with other values. The solution that Gmin
// stepping follows from a high conductance ends at about 3.8e-7 S, where only
// the one with Q2 saturated is left, so no smaller step passes that point; the
// pseudo-transient moves on to it. The voltages are those of ngspice-47 (run
// 2026-12-27, RELTOL=1e-9).
TEST(DCOperatingPointFallback, PseudoTransientPassesWhereTheSolutionEnds) {
    const std::string amplifier =
        "amplifier\nVDD vcc 0 12\nVIN in 0 1\nRI in b1 10k\nRE1 e1 0 47\nRC1 b2 vcc 470\nQ1 b2 b1 e1 qn\n"
        "RE2 e2 vcc 10\nRC2 out 0 1k\nQ2 out b2 e2 qp\nRF out b1 47k\n"
        ".model qn NPN(IS=1e-15 BF=200 VAF=100)\n.model qp PNP(IS=1e-15 BF=100 VAF=50)\n";
    parser::NetlistParser parser;
    DenseVector x;
    SolverStats stats;
    const auto without = parser.parse_string(amplifier + ".options OP_FALLBACK=0\n.end\n");
    EXPECT_NE(solvers::DCSolver(*without.circuit, without.config).solve(x, stats), ConvergenceStatus::SUCCESS);

    const auto parsed = parser.parse_string(amplifier + ".options RELTOL=1e-6\n.end\n");
    ASSERT_EQ(solvers::DCSolver(*parsed.circuit, parsed.config).solve(x, stats), ConvergenceStatus::SUCCESS);
    const auto v = [&](const char* node) { return x[parsed.circuit->get_node_id(node) - 1]; };
    EXPECT_NEAR(v("b1"), 1.9445997, 1e-5);
    EXPECT_NEAR(v("b2"), 10.844326, 1e-5);
    EXPECT_NEAR(v("out"), 11.638159, 1e-5);
    EXPECT_NEAR(v("e1"), 1.1495595, 1e-5);
    EXPECT_NEAR(v("e2"), 11.662675, 1e-5);
}

// v = 1 + v^2 has no real solution, so Newton's iteration at b goes on for
// ever, while a is settled after the first one. The warning names b, and a
// circuit that converges has no such warning.
TEST(DCOperatingPointFallback, WarningNamesTheNodeThatDoesNotSettle) {
    const auto log_of = [](const std::string& netlist, ConvergenceStatus expected) {
        parser::NetlistParser parser;
        auto parsed = parser.parse_string(netlist);
        std::ostringstream captured;
        const auto previous = spdlog::default_logger();
        spdlog::set_default_logger(std::make_shared<spdlog::logger>(
            "unsettled", std::make_shared<spdlog::sinks::ostream_sink_mt>(captured)));
        solvers::DCSolver solver(*parsed.circuit, parsed.config);
        DenseVector solution;
        SolverStats stats;
        const auto status = solver.solve(solution, stats);
        spdlog::set_default_logger(previous);
        EXPECT_EQ(status, expected);
        return captured.str();
    };
    const std::string linear = "t\nV1 in 0 1\nRa in a 1k\nRg a 0 1k\nRb b 0 1\n";
    const auto failed = log_of(linear + "B1 0 b I=1+V(b)*V(b)\n.OPTIONS OP_FALLBACK=0\n.end\n",
                               ConvergenceStatus::MAX_ITERATIONS);
    EXPECT_NE(failed.find("iterations; V(b) changed most in the last iteration"), std::string::npos) << failed;
    // v = (1 + v^2) / 4 has the solution 2 - sqrt(3)
    const auto solved = log_of(linear + "B1 0 b I=(1+V(b)*V(b))/4\n.end\n", ConvergenceStatus::SUCCESS);
    EXPECT_EQ(solved.find("changed most"), std::string::npos) << solved;
}

TEST(DCOperatingPointFallback, UnsettledNodesComeInTheOrderOfTheirChange) {
    const Real nan = std::numeric_limits<Real>::quiet_NaN();
    const DenseVector before = {1.0, 1.0, 1.0, 0.0, 1.0, 5.0}, after = {1.0005, 1.2, 0.5, 2e-6, nan, 9.0};
    // Row 0 is within RELTOL, row 3 beyond VNTOL, and row 5 is a branch
    EXPECT_EQ(solvers::unsettled_nodes(after, before, 5, 1e-3, 1e-6), (std::vector<std::uint32_t>{4, 2, 1, 3}));
    EXPECT_TRUE(solvers::unsettled_nodes(before, before, 5, 1e-3, 1e-6).empty());
}
