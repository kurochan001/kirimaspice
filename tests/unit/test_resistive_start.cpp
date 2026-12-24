// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The start of a transient in a circuit that stores neither charge nor
// flux. It is the operating point of every other circuit, with its
// iteration limit, its convergence aids and .IC, and not a time step.

#include <gtest/gtest.h>

#include <string>

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"

using namespace kirimaspice;

TEST(ResistiveTransient, StartsFromTheOperatingPoint) {
    // Newton's method needs 23 iterations from 0 V, more than the ITL4 = 20
    // of a time step
    for (const std::string uic : {"", " UIC"}) {
        SCOPED_TRACE(uic);
        parser::NetlistParser parser;
        const auto parsed = parser.parse_string(
            "saturated\nVcc vcc 0 5\nVbase base 0 0.75\nRb base b 1k\nRc vcc coll 1k\nQ1 coll b 0 qn\n"
            ".model qn NPN(IS=1e-14 BF=100)\n.tran 1u 10u" + uic + "\n.end\n");
        solvers::DCSolver dc(*parsed.circuit);
        DenseVector expected;
        SolverStats stats;
        ASSERT_EQ(dc.solve(expected, stats), ConvergenceStatus::SUCCESS);
        EXPECT_GT(stats.total_iterations, parsed.config.transient.max_iterations);

        solvers::TransientSolver solver(*parsed.circuit, parsed.config);
        const auto result = solver.solve(0.0, 1e-5, 1e-6);
        ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
        ASSERT_EQ(result.timepoints.size(), 11u);
        for (const auto& point : result.timepoints)
            for (std::size_t i = 0; i < point.node_voltages.size(); ++i)
                EXPECT_NEAR(point.node_voltages[i], expected[i], 2e-6) << "node " << i + 1 << " at " << point.time;
    }
}

TEST(ResistiveTransient, InitialConditionsChooseTheStateOfALatch) {
    // Two inverters in a ring, without capacitances, keep either state
    for (const bool high : {false, true}) {
        SCOPED_TRACE(high);
        parser::NetlistParser parser;
        const auto parsed = parser.parse_string(
            std::string("latch\nVdd vdd 0 5\nR1 vdd a 10k\nM1 a b 0 0 n W=10u L=1u\nR2 vdd b 10k\nM2 b a 0 0 n W=10u L=1u\n"
                        ".model n NMOS(LEVEL=1 VTO=1 KP=100u)\n.ic V(a)=") + (high ? "5 V(b)=0" : "0 V(b)=5") +
            "\n.tran 1u 10u\n.end\n");
        solvers::TransientSolver solver(*parsed.circuit, parsed.config);
        const auto result = solver.solve(0.0, 1e-5, 1e-6);
        ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
        const auto& last = result.timepoints.back().node_voltages;
        const Real on = last[parsed.circuit->get_node_id(high ? "b" : "a") - 1];
        const Real off = last[parsed.circuit->get_node_id(high ? "a" : "b") - 1];
        // The transistor that conducts, with 5 V at its gate, KP W/L = 1 mS/V:
        // (5 V - v) / 10 kohm = 1 mS/V (4 V v - v^2 / 2)
        EXPECT_NEAR(off, 5.0, 1e-6);
        EXPECT_NEAR(on, 0.1238209, 1e-6);
    }
}
