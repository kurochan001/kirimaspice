// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <gtest/gtest.h>
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"

using namespace kirimaspice;

class DCConvergenceHelpersTest : public ::testing::Test {
protected:
    std::unique_ptr<circuit::CircuitGraph> make_simple_bjt_circuit() {
        std::string netlist = R"(* simple diode/resistor circuit
V1 in 0 DC 5
R1 in out 1k
D1 out 0 default
.MODEL default D
.end
)";
        parser::NetlistParser parser;
        auto result = parser.parse_string(netlist);
        return std::move(result.circuit);
    }
};

TEST_F(DCConvergenceHelpersTest, PseudoTransientRecoversFromIterationLimit) {
    auto circuit = make_simple_bjt_circuit();
    SimulationConfig config;
    config.dc.max_iterations = 0; // force immediate failure
    config.dc.enable_pseudo_transient = true;
    config.dc.pseudo_transient_steps = 5;

    solvers::DCSolver solver(*circuit, config);
    DenseVector solution;
    SolverStats stats;
    auto status = solver.solve(solution, stats);
    EXPECT_EQ(status, ConvergenceStatus::SUCCESS);
}

TEST_F(DCConvergenceHelpersTest, ContinuationMethodBehavesLikeSourceStepping) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string(R"(* voltage divider
V1 in 0 DC 10
R1 in mid 1k
R2 mid 0 1k
.end
)");
    SimulationConfig config;
    config.dc.enable_continuation_method = true;
    config.dc.continuation_steps = 4;
    config.dc.continuation_start = 0.2;

    solvers::DCSolver solver(*parsed.circuit, config);
    DenseVector solution;
    SolverStats stats;
    auto status = solver.solve(solution, stats);
    ASSERT_EQ(status, ConvergenceStatus::SUCCESS);
    ASSERT_GE(solution.size(), 1u);
    // Node "in" is V1 positive -> expected 10V; first entry corresponds to node "in"
    EXPECT_NEAR(solution[0], 10.0, 1e-3);
}

namespace {

// Two inverting stages with a resistor from the output to the input, solved
// with PSEUDO_TRANSIENT=1 as the only aid
ConvergenceStatus solve_amplifier(const std::string& options, Real& out) {
    parser::NetlistParser parser;
    const auto parsed = parser.parse_string(
        "amplifier\nVDD vcc 0 30\nVIN in 0 1\nRI in b1 10k\nRE1 e1 0 10\nRC1 b2 vcc 1k\nQ1 b2 b1 e1 qn\n"
        "RE2 e2 vcc 1k\nRC2 out 0 10k\nQ2 out b2 e2 qp\nRF out b1 47k\n"
        ".model qn NPN(IS=1e-15 BF=200 VAF=100)\n.model qp PNP(IS=1e-15 BF=100 VAF=50)\n"
        ".options RELTOL=1e-6 OP_FALLBACK=0 PSEUDO_TRANSIENT=1 " + options + "\n.end\n");
    DenseVector x;
    SolverStats stats;
    const auto status = solvers::DCSolver(*parsed.circuit, parsed.config).solve(x, stats);
    if (status == ConvergenceStatus::SUCCESS) out = x[parsed.circuit->get_node_id("out") - 1];
    return status;
}

}  // namespace

// Some steps of this circuit do not converge at ten times the length of the
// one before, and are taken again, ten times shorter. The voltage is that of
// ngspice-47 (run 2026-12-27, RELTOL=1e-9).
TEST(PseudoTransient, StepThatFailsIsTakenAgainShorter) {
    Real out = 0.0;
    ASSERT_EQ(solve_amplifier("", out), ConvergenceStatus::SUCCESS);
    EXPECT_NEAR(out, 10.468865, 1e-5);
}

// PSEUDO_STEPS limits the steps with capacitors; the last solve without them
// follows in any case. Without a step it is Newton's method again.
TEST(PseudoTransient, StepsAreLimited) {
    Real out = 0.0;
    EXPECT_NE(solve_amplifier("PSEUDO_STEPS=0", out), ConvergenceStatus::SUCCESS);
    EXPECT_NE(solve_amplifier("PSEUDO_STEPS=5", out), ConvergenceStatus::SUCCESS);
    ASSERT_EQ(solve_amplifier("PSEUDO_STEPS=60", out), ConvergenceStatus::SUCCESS);
    EXPECT_NEAR(out, 10.468865, 1e-5);
}
