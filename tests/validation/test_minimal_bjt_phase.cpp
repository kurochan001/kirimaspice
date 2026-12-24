// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Common-emitter stage at the edge of saturation, against ngspice-47
#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/solvers/ac_solver.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include <gtest/gtest.h>
#include <cmath>

using namespace kirimaspice;
using namespace kirimaspice::solvers;

// Rb = 100 ohm: the collector is at 0.278 V, and the gain of 144 depends on the
// collector junction. The values are the solution of the transport equations
// with k and q of CODATA 2018, found without the simulator; with those of
// CODATA 2014 it gives the values of ngspice-47 (RELTOL=1e-9, run
// 2026-12-24), 0.69526759, 0.27795942, 7.9736372e-3 and -1.4443617.
TEST(MinimalBJTPhase, CompareWithNgspice) {
    circuit::CircuitGraph circuit;
    circuit.add_voltage_source("Vcc", "vcc", "0", 5.0, 0.0);
    circuit.add_voltage_source("Vin", "in", "0", 0.7, 0.01, 0.0);
    circuit.add_resistor("Rb", "in", "base", 100.0);
    circuit.add_resistor("Rc", "vcc", "out", 1000.0);
    circuit.add_bjt_npn("Q1", "out", "base", "0", 1e-14, 100.0, 1.0);
    const NodeId base = circuit.get_node_id("base") - 1;
    const NodeId out = circuit.get_node_id("out") - 1;

    SimulationConfig config;
    config.dc.reltol = 1e-9;
    config.dc.vntol = 1e-12;
    config.dc.abstol = 1e-15;
    config.ac.sweep_type = SimulationConfig::AC::SweepType::LIN;
    config.ac.start_freq = 1000.0;
    config.ac.stop_freq = 1001.0;
    config.ac.num_points = 2;

    DenseVector dc;
    SolverStats stats;
    ASSERT_EQ(DCSolver(circuit, config).solve(dc, stats), ConvergenceStatus::SUCCESS);
    EXPECT_NEAR(dc[base], 0.6952676421, 1e-9);
    EXPECT_NEAR(dc[out], 0.2779935104, 1e-8);

    const ACResult ac = ACSolver(circuit, config).solve();
    ASSERT_EQ(ac.frequency_points.size(), 2u);
    for (const auto& point : ac.frequency_points) {
        const Complex v_base = point.solution[base], v_out = point.solution[out];
        EXPECT_NEAR(v_base.real(), 7.974246012e-3, 1e-7 * 7.974246012e-3);
        EXPECT_NEAR(v_out.real(), -1.444475879, 1e-7 * 1.444475879);  // inverted
        EXPECT_NEAR(v_base.imag(), 0.0, 1e-12);  // the model has no charges
        EXPECT_NEAR(v_out.imag(), 0.0, 1e-12);
    }
}
