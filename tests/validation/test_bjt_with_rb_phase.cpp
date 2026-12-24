// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Common-emitter stage in the active region, against ngspice-47
#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/solvers/ac_solver.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include <gtest/gtest.h>
#include <cmath>

using namespace kirimaspice;
using namespace kirimaspice::solvers;

// Rb = 1 kohm: the collector is at 2.68 V. The values are the solution of the
// transport equations with k and q of CODATA 2018, found without the
// simulator; with those of CODATA 2014 it gives the values of ngspice-47
// (RELTOL=1e-9, run 2026-12-24), 0.67684016, 2.6840154, 5.2758880e-3 and
// -0.47241115.
TEST(BJTWithRbPhase, CompareWithNgspice) {
    circuit::CircuitGraph circuit;
    circuit.add_voltage_source("Vcc", "vcc", "0", 5.0, 0.0);
    circuit.add_voltage_source("Vin", "in", "0", 0.7, 0.01, 0.0);
    circuit.add_resistor("Rb", "in", "base", 1000.0);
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
    EXPECT_NEAR(dc[base], 0.6768402641, 1e-9);
    EXPECT_NEAR(dc[out], 2.6840262778, 1e-8);

    const ACResult ac = ACSolver(circuit, config).solve();
    ASSERT_EQ(ac.frequency_points.size(), 2u);
    for (const auto& point : ac.frequency_points) {
        const Complex v_base = point.solution[base], v_out = point.solution[out];
        EXPECT_NEAR(v_base.real(), 5.275900532e-3, 1e-7 * 5.275900532e-3);
        EXPECT_NEAR(v_out.real(), -0.4724098997, 1e-7 * 0.4724098997);  // inverted
        EXPECT_NEAR(v_base.imag(), 0.0, 1e-12);  // the model has no charges
        EXPECT_NEAR(v_out.imag(), 0.0, 1e-12);
    }
}
