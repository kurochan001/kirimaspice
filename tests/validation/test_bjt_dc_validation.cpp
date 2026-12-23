// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// tests/validation/test_bjt_dc_validation.cpp
// BJT DC Operating Point Validation against ngspice
// Verifies BJT Ebers-Moll model implementation accuracy

#include <gtest/gtest.h>
#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/core/types.hpp"

using namespace kirimaspice;
using namespace kirimaspice::circuit;
using namespace kirimaspice::solvers;

// Test fixture for BJT DC validation
class BJT_DC_Validation : public ::testing::Test {
protected:
    CircuitGraph circuit;
    DCSolver* solver = nullptr;

    void SetUp() override {
        // Will be set up in each test
    }

    void TearDown() override {
        if (solver) {
            delete solver;
            solver = nullptr;
        }
    }

    // Build circuit and solve
    ConvergenceStatus solve_circuit(DenseVector& solution, SolverStats& stats) {
        solver = new DCSolver(circuit);
        return solver->solve(solution, stats);
    }

    /// The base and the collector voltage against those of ngspice-47 (run
    /// 2026-12-24, RELTOL = 1e-9) for the same circuit. The collector differs
    /// by up to 9 uV, for two reasons: ngspice's k/q is 3.4e-7 (relative) lower,
    /// as that of CODATA 2014 is, and the solver stops at RELTOL = 1e-3.
    void expect_voltages(const DenseVector& solution, Real v_b, Real v_coll) {
        EXPECT_NEAR(solution[circuit.get_node_id("b") - 1], v_b, 1e-6);
        EXPECT_NEAR(solution[circuit.get_node_id("coll") - 1], v_coll, 2e-5);
    }
};

// Test Case 1: Standard Common-Emitter Configuration
// Circuit: VCC=5V, Vbase=0.75V, Rb=1k, Rc=1k
// ngspice reference: validation/bjt_dc_op.cir
TEST_F(BJT_DC_Validation, CommonEmitterStandard) {
    // Build circuit (matching validation/bjt_dc_op.cir)
    circuit.add_voltage_source("Vcc", "vcc", "0", 5.0);
    circuit.add_voltage_source("Vbase", "base", "0", 0.75);
    circuit.add_resistor("Rb", "base", "b", 1000.0);
    circuit.add_resistor("Rc", "vcc", "coll", 1000.0);
    circuit.add_bjt_npn("Q1", "coll", "b", "0",
                        1e-14,  // IS
                        100.0,  // BF (beta_f)
                        1.0);   // NF

    // Solve DC operating point
    DenseVector solution;
    SolverStats stats;
    ConvergenceStatus status = solve_circuit(solution, stats);

    // Verify convergence
    ASSERT_EQ(status, ConvergenceStatus::SUCCESS)
        << "DC analysis failed to converge";

    // The transistor is saturated: 4.8257 mA through Rc
    expect_voltages(solution, 0.6958898248, 0.1742518701);
}

// Test Case 2: Lower Base Voltage (Cutoff Region)
TEST_F(BJT_DC_Validation, CutoffRegion) {
    // Build circuit with lower base voltage
    circuit.add_voltage_source("Vcc", "vcc", "0", 5.0);
    circuit.add_voltage_source("Vbase", "base", "0", 0.5);  // Below turn-on voltage
    circuit.add_resistor("Rb", "base", "b", 1000.0);
    circuit.add_resistor("Rc", "vcc", "coll", 1000.0);
    circuit.add_bjt_npn("Q1", "coll", "b", "0", 1e-14, 100.0, 1.0);

    // Solve DC operating point
    DenseVector solution;
    SolverStats stats;
    ConvergenceStatus status = solve_circuit(solution, stats);

    ASSERT_EQ(status, ConvergenceStatus::SUCCESS);

    // 2.4832 uA through Rc
    expect_voltages(solution, 0.4999751716, 4.997516751);
}

// Test Case 3: Higher Base Voltage (Active Region)
TEST_F(BJT_DC_Validation, ActiveRegionHighBias) {
    // Build circuit with higher base voltage
    circuit.add_voltage_source("Vcc", "vcc", "0", 5.0);
    circuit.add_voltage_source("Vbase", "base", "0", 1.0);  // Higher bias
    circuit.add_resistor("Rb", "base", "b", 1000.0);
    circuit.add_resistor("Rc", "vcc", "coll", 100.0);  // 1 kohm would saturate it
    circuit.add_bjt_npn("Q1", "coll", "b", "0", 1e-14, 100.0, 1.0);

    // Solve DC operating point
    DenseVector solution;
    SolverStats stats;
    ConvergenceStatus status = solve_circuit(solution, stats);

    ASSERT_EQ(status, ConvergenceStatus::SUCCESS);

    // 26.056 mA through Rc; the collector is above the base
    expect_voltages(solution, 0.7394435855, 2.394435846);
}

// Test Case 4: Different BJT Parameters (BF=50)
TEST_F(BJT_DC_Validation, DifferentBeta) {
    // Build circuit with different beta
    circuit.add_voltage_source("Vcc", "vcc", "0", 5.0);
    circuit.add_voltage_source("Vbase", "base", "0", 0.75);
    circuit.add_resistor("Rb", "base", "b", 1000.0);
    circuit.add_resistor("Rc", "vcc", "coll", 1000.0);
    circuit.add_bjt_npn("Q1", "coll", "b", "0",
                        1e-14,  // IS
                        50.0,   // BF=50 (instead of 100)
                        1.0);   // NF

    // Solve DC operating point
    DenseVector solution;
    SolverStats stats;
    ConvergenceStatus status = solve_circuit(solution, stats);

    ASSERT_EQ(status, ConvergenceStatus::SUCCESS);

    // Half the current gain: 3.2284 mA through Rc, out of saturation
    expect_voltages(solution, 0.6854314527, 1.771572612);
}
