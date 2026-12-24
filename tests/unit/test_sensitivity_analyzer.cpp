// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// tests/unit/test_sensitivity_analyzer.cpp
// Sensitivity Analysis Engine Tests

#include <gtest/gtest.h>

#include <cmath>
#include <iomanip>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/core/device_utils.hpp"
#include "kirimaspice/devices/current_source.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/solvers/sensitivity_analyzer.hpp"
#include "kirimaspice/solvers/transfer_function_solver.hpp"

using namespace kirimaspice;
using namespace kirimaspice::circuit;
using namespace kirimaspice::solvers;
using namespace kirimaspice::parser;

// ========== Sensitivity Analysis: Resistor Divider ==========

TEST(SensitivityAnalyzer, ResistorDivider_ForwardDifference) {
    // Circuit: V1 (1V) -- R1 (1k) -- Vout -- R2 (1k) -- GND
    // Expected: Vout = 0.5V (voltage divider)
    // Sensitivity ∂Vout/∂R1 = -Vout²/R1² = -0.25 mV/Ω
    // Sensitivity ∂Vout/∂R2 = +Vout²/R2² = +0.25 mV/Ω

    std::string netlist = R"(Resistor Divider Sensitivity Analysis
V1 in 0 DC 1.0
R1 in out 1000
R2 out 0 1000
.DC
.SENS v(out)
.END
)";

    NetlistParser parser;
    auto parse_result = parser.parse_string(netlist);
    ASSERT_NE(parse_result.circuit, nullptr);
    auto& circuit = *parse_result.circuit;
    auto& config = parse_result.config;

    // Run DC analysis
    DCSolver dc_solver(circuit, config);
    DenseVector solution;
    SolverStats stats;
    auto status = dc_solver.solve(solution, stats);
    ASSERT_EQ(status, ConvergenceStatus::SUCCESS);

    // Verify DC solution: Vout = 0.5V
    NodeId out_id = circuit.get_node_id("out");
    ASSERT_NE(out_id, NODE_GND);
    Real v_out = solution[out_id - 1];
    EXPECT_NEAR(v_out, 0.5, 1e-6);

    // Run sensitivity analysis (forward difference)
    SensitivityAnalyzer sens_analyzer(circuit, config);
    sens_analyzer.set_differentiation_method(false);  // Forward difference
    auto sens_result = sens_analyzer.analyze(solution);

    ASSERT_TRUE(sens_result.success) << sens_result.error_message;
    ASSERT_EQ(sens_result.sensitivities.size(), 3);  // V1, R1, R2

    // Find R1 sensitivity
    auto it_r1 = std::find_if(sens_result.sensitivities.begin(),
                              sens_result.sensitivities.end(),
                              [](const SensitivityResult& r) {
                                  return r.device_name == "R1" && r.parameter_name == "resistance";
                              });
    ASSERT_NE(it_r1, sens_result.sensitivities.end());

    // ∂Vout/∂R1 should be negative (increasing R1 decreases Vout)
    EXPECT_LT(it_r1->sensitivity, 0.0);
    // Approximate value: -0.25e-3 V/Ω
    EXPECT_NEAR(it_r1->sensitivity, -0.25e-3, 1e-5);

    // Find R2 sensitivity
    auto it_r2 = std::find_if(sens_result.sensitivities.begin(),
                              sens_result.sensitivities.end(),
                              [](const SensitivityResult& r) {
                                  return r.device_name == "R2" && r.parameter_name == "resistance";
                              });
    ASSERT_NE(it_r2, sens_result.sensitivities.end());

    // ∂Vout/∂R2 should be positive (increasing R2 increases Vout)
    EXPECT_GT(it_r2->sensitivity, 0.0);
    // Approximate value: +0.25e-3 V/Ω
    EXPECT_NEAR(it_r2->sensitivity, 0.25e-3, 1e-5);

    // Verify normalized sensitivities
    // S_R1 = (∂Vout/∂R1) * (R1/Vout) = -0.25e-3 * (1000/0.5) = -0.5
    EXPECT_NEAR(it_r1->normalized_sensitivity, -0.5, 1e-3);

    // S_R2 = (∂Vout/∂R2) * (R2/Vout) = +0.25e-3 * (1000/0.5) = +0.5
    EXPECT_NEAR(it_r2->normalized_sensitivity, 0.5, 1e-3);

    // Verify relative importance (absolute value of normalized sensitivity)
    EXPECT_NEAR(it_r1->relative_importance, 0.5, 1e-3);
    EXPECT_NEAR(it_r2->relative_importance, 0.5, 1e-3);
}

TEST(SensitivityAnalyzer, ResistorDivider_CentralDifference) {
    // Same circuit, but using central difference (more accurate)
    std::string netlist = R"(Resistor Divider Sensitivity Analysis (Central Difference)
V1 in 0 DC 1.0
R1 in out 1000
R2 out 0 1000
.DC
.SENS v(out)
.END
)";

    NetlistParser parser;
    auto parse_result = parser.parse_string(netlist);
    ASSERT_NE(parse_result.circuit, nullptr);
    auto& circuit = *parse_result.circuit;
    auto& config = parse_result.config;

    // Run DC analysis
    DCSolver dc_solver(circuit, config);
    DenseVector solution;
    SolverStats stats;
    auto status = dc_solver.solve(solution, stats);
    ASSERT_EQ(status, ConvergenceStatus::SUCCESS);

    // Run sensitivity analysis (central difference)
    SensitivityAnalyzer sens_analyzer(circuit, config);
    sens_analyzer.set_differentiation_method(true);  // Central difference
    auto sens_result = sens_analyzer.analyze(solution);

    ASSERT_TRUE(sens_result.success);
    ASSERT_EQ(sens_result.sensitivities.size(), 3);  // V1, R1, R2

    // Central difference should give more accurate results
    auto it_r1 = std::find_if(sens_result.sensitivities.begin(),
                              sens_result.sensitivities.end(),
                              [](const SensitivityResult& r) {
                                  return r.device_name == "R1";
                              });
    ASSERT_NE(it_r1, sens_result.sensitivities.end());

    // Should be closer to exact value
    EXPECT_NEAR(it_r1->sensitivity, -0.25e-3, 1e-6);
    EXPECT_NEAR(it_r1->normalized_sensitivity, -0.5, 1e-4);
}

TEST(SensitivityAnalyzer, UnbalancedDivider_ResistorsHaveEqualImportance) {
    // Circuit with 9:1 ratio
    // V1 (1V) -- R1 (900Ω) -- Vout -- R2 (100Ω) -- GND
    // Expected: Vout = 0.1V
    // Vout = V1 R2 / (R1 + R2): the normalized sensitivity is 1 to V1,
    // -R1/(R1+R2) = -0.9 to R1 and +R1/(R1+R2) = +0.9 to R2

    std::string netlist = R"(Unbalanced Divider
V1 in 0 DC 1.0
R1 in out 900
R2 out 0 100
.DC
.SENS v(out)
.END
)";

    NetlistParser parser;
    auto parse_result = parser.parse_string(netlist);
    ASSERT_NE(parse_result.circuit, nullptr);
    auto& circuit = *parse_result.circuit;
    auto& config = parse_result.config;

    DCSolver dc_solver(circuit, config);
    DenseVector solution;
    SolverStats stats;
    auto status = dc_solver.solve(solution, stats);
    ASSERT_EQ(status, ConvergenceStatus::SUCCESS);

    // Verify Vout = 0.1V
    NodeId out_id = circuit.get_node_id("out");
    Real v_out = solution[out_id - 1];
    EXPECT_NEAR(v_out, 0.1, 1e-6);

    // Run sensitivity analysis
    SensitivityAnalyzer sens_analyzer(circuit, config);
    auto sens_result = sens_analyzer.analyze(solution);
    ASSERT_TRUE(sens_result.success);

    // Results should be sorted by relative importance (descending)
    ASSERT_EQ(sens_result.sensitivities.size(), 3);  // V1, R1, R2

    // V1 first, then the two resistors, equal in importance
    EXPECT_EQ(sens_result.sensitivities[0].device_name, "V1");
    EXPECT_NEAR(sens_result.sensitivities[0].relative_importance, 1.0, 1e-9);
    EXPECT_NEAR(sens_result.sensitivities[1].relative_importance, 0.9, 1e-9);
    EXPECT_NEAR(sens_result.sensitivities[2].relative_importance, 0.9, 1e-9);
}

// ========== Sensitivity Analysis: Get/Set Parameter ==========

TEST(SensitivityAnalyzer, GetSetParameter_Resistor) {
    std::string netlist = R"(Simple Resistor Circuit
V1 in 0 DC 1.0
R1 in out 1000
.DC
.END
)";

    NetlistParser parser;
    auto parse_result = parser.parse_string(netlist);
    ASSERT_NE(parse_result.circuit, nullptr);
    auto& circuit = *parse_result.circuit;
    auto& config = parse_result.config;

    SensitivityAnalyzer sens_analyzer(circuit, config);

    // Get initial resistance
    auto r_initial = sens_analyzer.get_parameter_value("R1", "resistance");
    ASSERT_TRUE(r_initial.has_value());
    EXPECT_DOUBLE_EQ(*r_initial, 1000.0);

    // Set new resistance
    bool success = sens_analyzer.set_parameter_value("R1", "resistance", 2000.0);
    ASSERT_TRUE(success);

    // Get updated resistance
    auto r_updated = sens_analyzer.get_parameter_value("R1", "resistance");
    ASSERT_TRUE(r_updated.has_value());
    EXPECT_DOUBLE_EQ(*r_updated, 2000.0);

    // Try invalid parameter name
    auto r_invalid = sens_analyzer.get_parameter_value("R1", "invalid_param");
    EXPECT_FALSE(r_invalid.has_value());

    // Try invalid device name
    auto r_no_device = sens_analyzer.get_parameter_value("R99", "resistance");
    EXPECT_FALSE(r_no_device.has_value());

    // Try setting invalid value (negative resistance)
    bool invalid_set = sens_analyzer.set_parameter_value("R1", "resistance", -100.0);
    EXPECT_FALSE(invalid_set);
}

TEST(SensitivityAnalyzer, GetPerturbableParameters) {
    std::string netlist = R"(Multiple Devices
V1 in 0 DC 1.0
R1 in n1 1000
R2 n1 n2 2000
R3 n2 0 3000
.DC
.END
)";

    NetlistParser parser;
    auto parse_result = parser.parse_string(netlist);
    ASSERT_NE(parse_result.circuit, nullptr);
    auto& circuit = *parse_result.circuit;
    auto& config = parse_result.config;

    SensitivityAnalyzer sens_analyzer(circuit, config);

    // Get all perturbable parameters
    auto params = sens_analyzer.get_perturbable_parameters();

    // Should have 3 parameters (R1, R2, R3 resistance)
    EXPECT_EQ(params.size(), 3);

    // Verify parameter names
    std::set<std::pair<std::string, std::string>> param_set(params.begin(), params.end());
    EXPECT_TRUE(param_set.count({"R1", "resistance"}) > 0);
    EXPECT_TRUE(param_set.count({"R2", "resistance"}) > 0);
    EXPECT_TRUE(param_set.count({"R3", "resistance"}) > 0);
}

// ========== Sensitivity Analysis: Edge Cases ==========

TEST(SensitivityAnalyzer, EmptyCircuit_NoParameters) {
    std::string netlist = R"(Empty Circuit
.DC
.SENS v(out)
.END
)";

    NetlistParser parser;
    auto parse_result = parser.parse_string(netlist);
    ASSERT_NE(parse_result.circuit, nullptr);
    auto& circuit = *parse_result.circuit;
    auto& config = parse_result.config;

    SensitivityAnalyzer sens_analyzer(circuit, config);

    // Should return empty list
    auto params = sens_analyzer.get_perturbable_parameters();
    EXPECT_EQ(params.size(), 0);
}

TEST(SensitivityAnalyzer, OutputNodeNotFound_GracefulFailure) {
    std::string netlist = R"(Simple Circuit
V1 in 0 DC 1.0
R1 in out 1000
R2 out 0 1000
.DC
.SENS v(nonexistent_node)
.END
)";

    NetlistParser parser;
    auto parse_result = parser.parse_string(netlist);
    ASSERT_NE(parse_result.circuit, nullptr);
    auto& circuit = *parse_result.circuit;
    auto& config = parse_result.config;

    DCSolver dc_solver(circuit, config);
    DenseVector solution;
    SolverStats stats;
    auto status = dc_solver.solve(solution, stats);
    ASSERT_EQ(status, ConvergenceStatus::SUCCESS);

    SensitivityAnalyzer sens_analyzer(circuit, config);
    auto sens_result = sens_analyzer.analyze(solution);

    // Should succeed but with no sensitivities computed
    EXPECT_TRUE(sens_result.success || !sens_result.error_message.empty());
}

// ========== Sensitivity Analysis: RC/RL/RLC Circuits ==========

TEST(SensitivityAnalyzer, RCCircuit_CapacitanceSensitivity) {
    // RC voltage divider in DC:
    // V1 (1V) -- R1 (1k) -- Vout -- C1 (1u) -- GND
    // In DC analysis, capacitor is open circuit, so Vout = 1V
    // Sensitivity ∂Vout/∂R1 = 0 (no current flow in DC)
    // Sensitivity ∂Vout/∂C1 = 0 (capacitor doesn't affect DC)

    std::string netlist = R"(RC Circuit Sensitivity Analysis
V1 in 0 DC 1.0
R1 in out 1000
C1 out 0 1u
.DC
.SENS v(out)
.END
)";

    NetlistParser parser;
    auto parse_result = parser.parse_string(netlist);
    ASSERT_NE(parse_result.circuit, nullptr);
    auto& circuit = *parse_result.circuit;
    auto& config = parse_result.config;

    // Run DC analysis
    DCSolver dc_solver(circuit, config);
    DenseVector solution;
    SolverStats stats;
    auto status = dc_solver.solve(solution, stats);
    ASSERT_EQ(status, ConvergenceStatus::SUCCESS);

    // Verify DC solution: Vout = 1V (capacitor is open)
    NodeId out_id = circuit.get_node_id("out");
    Real v_out = solution[out_id - 1];
    EXPECT_NEAR(v_out, 1.0, 1e-6);

    // Run sensitivity analysis
    SensitivityAnalyzer sens_analyzer(circuit, config);
    auto sens_result = sens_analyzer.analyze(solution);

    ASSERT_TRUE(sens_result.success);
    // Should have 3 rows: V1, R1 resistance, C1 capacitance
    EXPECT_EQ(sens_result.sensitivities.size(), 3);

    // Find capacitance sensitivity
    auto it_c = std::find_if(sens_result.sensitivities.begin(),
                             sens_result.sensitivities.end(),
                             [](const SensitivityResult& r) {
                                 return r.device_name == "C1" && r.parameter_name == "capacitance";
                             });
    ASSERT_NE(it_c, sens_result.sensitivities.end());

    // In DC analysis, capacitance doesn't affect output (open circuit)
    // Sensitivity should be zero or near-zero
    EXPECT_NEAR(it_c->sensitivity, 0.0, 1e-9);
}

TEST(SensitivityAnalyzer, RLCircuit_InductanceSensitivity) {
    // RL circuit in DC:
    // V1 (1V) -- R1 (1k) -- Vout -- L1 (1m) -- GND
    // In DC analysis, inductor is short circuit, so Vout ≈ 0V
    // Sensitivity ∂Vout/∂R1 should be very small
    // Sensitivity ∂Vout/∂L1 = 0 (inductor doesn't affect DC steady state)

    std::string netlist = R"(RL Circuit Sensitivity Analysis
V1 in 0 DC 1.0
R1 in out 1000
L1 out 0 1m
.DC
.SENS v(out)
.END
)";

    NetlistParser parser;
    auto parse_result = parser.parse_string(netlist);
    ASSERT_NE(parse_result.circuit, nullptr);
    auto& circuit = *parse_result.circuit;
    auto& config = parse_result.config;

    // Run DC analysis
    DCSolver dc_solver(circuit, config);
    DenseVector solution;
    SolverStats stats;
    auto status = dc_solver.solve(solution, stats);
    ASSERT_EQ(status, ConvergenceStatus::SUCCESS);

    // Verify DC solution: Vout ≈ 0V (inductor is short, modeled as 1μΩ)
    NodeId out_id = circuit.get_node_id("out");
    Real v_out = solution[out_id - 1];
    EXPECT_NEAR(v_out, 0.0, 1e-3);  // Very small (1μΩ × I)

    // Run sensitivity analysis
    SensitivityAnalyzer sens_analyzer(circuit, config);
    auto sens_result = sens_analyzer.analyze(solution);

    ASSERT_TRUE(sens_result.success);
    // Should have 3 rows: V1, R1 resistance, L1 inductance
    EXPECT_EQ(sens_result.sensitivities.size(), 3);

    // Find inductance sensitivity
    auto it_l = std::find_if(sens_result.sensitivities.begin(),
                             sens_result.sensitivities.end(),
                             [](const SensitivityResult& r) {
                                 return r.device_name == "L1" && r.parameter_name == "inductance";
                             });
    ASSERT_NE(it_l, sens_result.sensitivities.end());

    // In DC analysis, inductance doesn't affect output (short circuit)
    // Sensitivity should be zero or near-zero
    EXPECT_NEAR(it_l->sensitivity, 0.0, 1e-9);
}

TEST(SensitivityAnalyzer, RLCCircuit_MultiParameterSensitivity) {
    // RLC voltage divider in DC:
    // V1 (1V) -- R1 (1k) -- Vout -- R2 (1k) -- GND
    //                       |
    //                       C1 (1u)  (parallel to R2)
    //                       |
    //                      GND
    //
    // In DC: Capacitor is open, so Vout = 0.5V (pure resistive divider)
    // We add an inductor L1 in series with R1 (short in DC, no effect)

    std::string netlist = R"(RLC Circuit Sensitivity Analysis
V1 in 0 DC 1.0
R1 in mid 500
L1 mid out 1m
R2 out 0 1000
C1 out 0 1u
.DC
.SENS v(out)
.END
)";

    NetlistParser parser;
    auto parse_result = parser.parse_string(netlist);
    ASSERT_NE(parse_result.circuit, nullptr);
    auto& circuit = *parse_result.circuit;
    auto& config = parse_result.config;

    // Run DC analysis
    DCSolver dc_solver(circuit, config);
    DenseVector solution;
    SolverStats stats;
    auto status = dc_solver.solve(solution, stats);
    ASSERT_EQ(status, ConvergenceStatus::SUCCESS);

    // Verify DC solution: Vout ≈ 0.667V (R2/(R1+R2) with L1 short)
    NodeId out_id = circuit.get_node_id("out");
    Real v_out = solution[out_id - 1];
    EXPECT_NEAR(v_out, 1.0 * 1000.0 / (500.0 + 1000.0), 5e-3);  // ≈0.667V

    // Run sensitivity analysis
    SensitivityAnalyzer sens_analyzer(circuit, config);
    auto sens_result = sens_analyzer.analyze(solution);

    ASSERT_TRUE(sens_result.success);
    // Should have 5 rows: V1, R1, L1, R2, C1
    EXPECT_EQ(sens_result.sensitivities.size(), 5);

    // Verify R1 sensitivity is negative (increasing R1 decreases Vout)
    auto it_r1 = std::find_if(sens_result.sensitivities.begin(),
                              sens_result.sensitivities.end(),
                              [](const SensitivityResult& r) {
                                  return r.device_name == "R1" && r.parameter_name == "resistance";
                              });
    ASSERT_NE(it_r1, sens_result.sensitivities.end());
    EXPECT_LT(it_r1->sensitivity, 0.0);

    // Verify R2 sensitivity is positive (increasing R2 increases Vout)
    auto it_r2 = std::find_if(sens_result.sensitivities.begin(),
                              sens_result.sensitivities.end(),
                              [](const SensitivityResult& r) {
                                  return r.device_name == "R2" && r.parameter_name == "resistance";
                              });
    ASSERT_NE(it_r2, sens_result.sensitivities.end());
    EXPECT_GT(it_r2->sensitivity, 0.0);

    // Verify C1 and L1 have negligible sensitivity in DC
    auto it_c = std::find_if(sens_result.sensitivities.begin(),
                             sens_result.sensitivities.end(),
                             [](const SensitivityResult& r) {
                                 return r.device_name == "C1";
                             });
    ASSERT_NE(it_c, sens_result.sensitivities.end());
    EXPECT_NEAR(it_c->sensitivity, 0.0, 1e-9);

    auto it_l = std::find_if(sens_result.sensitivities.begin(),
                             sens_result.sensitivities.end(),
                             [](const SensitivityResult& r) {
                                 return r.device_name == "L1";
                             });
    ASSERT_NE(it_l, sens_result.sensitivities.end());
    EXPECT_NEAR(it_l->sensitivity, 0.0, 1e-9);
}

// ========== Sensitivity Analysis: Diode ==========

TEST(SensitivityAnalyzer, DiodeRectifier_SaturationCurrentSensitivity) {
    // Simple diode rectifier circuit:
    // V1 (0.7V) -- R1 (1k) -- Anode-D1-Cathode -- GND
    // Expected: Forward bias, diode conducts
    // Sensitivity of output voltage to diode IS parameter
    //
    // Diode equation: I = IS × (exp(V/(N×Vt)) - 1)
    // Higher IS → more current → lower voltage drop across diode

    std::string netlist = R"(Diode Rectifier Sensitivity Analysis
V1 in 0 DC 0.7
R1 in out 1000
.MODEL SIMPLE_DIODE D(IS=1e-14 N=1.0)
D1 out 0 SIMPLE_DIODE
.DC
.SENS v(out)
.END
)";

    NetlistParser parser;
    auto parse_result = parser.parse_string(netlist);
    ASSERT_NE(parse_result.circuit, nullptr);
    auto& circuit = *parse_result.circuit;
    auto& config = parse_result.config;

    // Run DC analysis
    DCSolver dc_solver(circuit, config);
    DenseVector solution;
    SolverStats stats;
    auto status = dc_solver.solve(solution, stats);
    ASSERT_EQ(status, ConvergenceStatus::SUCCESS);

    // Verify DC solution: Vout should be ~0V (diode is forward biased)
    NodeId out_id = circuit.get_node_id("out");
    ASSERT_NE(out_id, NODE_GND);
    Real v_out = solution[out_id - 1];
    EXPECT_GT(v_out, 0.0);    // Forward bias voltage
    EXPECT_LT(v_out, 0.7);    // Less than input due to diode drop

    // Run sensitivity analysis
    SensitivityAnalyzer sens_analyzer(circuit, config);
    sens_analyzer.set_differentiation_method(false);  // Forward difference
    auto sens_result = sens_analyzer.analyze(solution);

    ASSERT_TRUE(sens_result.success) << sens_result.error_message;

    // Find D1 IS sensitivity
    auto it_is = std::find_if(sens_result.sensitivities.begin(),
                              sens_result.sensitivities.end(),
                              [](const SensitivityResult& r) {
                                  return r.device_name == "D1" && r.parameter_name == "IS";
                              });
    ASSERT_NE(it_is, sens_result.sensitivities.end());

    // ∂Vout/∂IS: Increasing IS makes diode more conductive → lower diode voltage
    // For this circuit topology (V1-R1-D1-GND), Vout is the diode anode voltage
    // Higher IS → lower anode voltage → negative sensitivity
    EXPECT_LT(it_is->sensitivity, 0.0) << "IS sensitivity should be negative";

    // Verify normalized sensitivity is calculated
    EXPECT_NE(it_is->normalized_sensitivity, 0.0);
}

TEST(SensitivityAnalyzer, DiodeRectifier_EmissionCoefficientSensitivity) {
    // Same circuit, test N parameter sensitivity
    std::string netlist = R"(Diode Rectifier N Parameter Sensitivity
V1 in 0 DC 0.7
R1 in out 1000
.MODEL SIMPLE_DIODE D(IS=1e-14 N=1.0)
D1 out 0 SIMPLE_DIODE
.DC
.SENS v(out)
.END
)";

    NetlistParser parser;
    auto parse_result = parser.parse_string(netlist);
    ASSERT_NE(parse_result.circuit, nullptr);
    auto& circuit = *parse_result.circuit;
    auto& config = parse_result.config;

    // Run DC analysis
    DCSolver dc_solver(circuit, config);
    DenseVector solution;
    SolverStats stats;
    auto status = dc_solver.solve(solution, stats);
    ASSERT_EQ(status, ConvergenceStatus::SUCCESS);

    // Run sensitivity analysis (central difference for better accuracy)
    SensitivityAnalyzer sens_analyzer(circuit, config);
    sens_analyzer.set_differentiation_method(true);  // Central difference
    auto sens_result = sens_analyzer.analyze(solution);

    ASSERT_TRUE(sens_result.success) << sens_result.error_message;

    // Find D1 N sensitivity
    auto it_n = std::find_if(sens_result.sensitivities.begin(),
                             sens_result.sensitivities.end(),
                             [](const SensitivityResult& r) {
                                 return r.device_name == "D1" && r.parameter_name == "N";
                             });
    ASSERT_NE(it_n, sens_result.sensitivities.end());

    // ∂Vout/∂N: Vd = N×Vt×ln(I/IS + 1)
    // Increasing N → higher diode voltage (anode voltage) → positive sensitivity
    EXPECT_GT(it_n->sensitivity, 0.0) << "N sensitivity should be positive";

    // Verify relative importance
    EXPECT_GT(it_n->relative_importance, 0.0);
}

// ========== Sensitivity Analysis: BJT ==========

TEST(SensitivityAnalyzer, BJTAmplifier_BetaSensitivity) {
    // Common-emitter amplifier circuit:
    // VCC (5V) -- RC (1k) -- Collector
    //                         |
    //                        BJT (NPN)
    //                         |
    //                      Emitter -- RE (100) -- GND
    //
    // Base -- RB (10k) -- VB (0.7V)
    //
    // Test sensitivity of collector voltage to beta (BF parameter)

    std::string netlist = R"(BJT Amplifier Beta Sensitivity
VCC vcc 0 DC 5.0
VB vb 0 DC 0.7
RB vb b 10000
RC vcc c 1000
RE e 0 100
.MODEL SIMPLE_NPN NPN(IS=1e-14 BF=100 NF=1.0)
Q1 c b e SIMPLE_NPN
.DC
.SENS v(c)
.END
)";

    NetlistParser parser;
    auto parse_result = parser.parse_string(netlist);
    ASSERT_NE(parse_result.circuit, nullptr);
    auto& circuit = *parse_result.circuit;
    auto& config = parse_result.config;

    // Run DC analysis
    DCSolver dc_solver(circuit, config);
    DenseVector solution;
    SolverStats stats;
    auto status = dc_solver.solve(solution, stats);
    ASSERT_EQ(status, ConvergenceStatus::SUCCESS);

    // Verify DC solution: Collector voltage should be between 0 and VCC
    NodeId c_id = circuit.get_node_id("c");
    ASSERT_NE(c_id, NODE_GND);
    Real v_c = solution[c_id - 1];
    EXPECT_GT(v_c, 0.0);
    EXPECT_LT(v_c, 5.0);

    // Run sensitivity analysis
    SensitivityAnalyzer sens_analyzer(circuit, config);
    sens_analyzer.set_differentiation_method(false);  // Forward difference
    auto sens_result = sens_analyzer.analyze(solution);

    ASSERT_TRUE(sens_result.success) << sens_result.error_message;

    // Find Q1 BF sensitivity
    auto it_bf = std::find_if(sens_result.sensitivities.begin(),
                              sens_result.sensitivities.end(),
                              [](const SensitivityResult& r) {
                                  return r.device_name == "Q1" && r.parameter_name == "BF";
                              });
    ASSERT_NE(it_bf, sens_result.sensitivities.end());

    // ∂Vc/∂BF: Higher beta → more collector current → lower Vc
    // Sensitivity should be negative
    EXPECT_LT(it_bf->sensitivity, 0.0) << "BF sensitivity should be negative";

    // Verify normalized sensitivity
    EXPECT_NE(it_bf->normalized_sensitivity, 0.0);
}

TEST(SensitivityAnalyzer, BJTAmplifier_SaturationCurrentSensitivity) {
    // Same BJT amplifier, test IS parameter sensitivity
    std::string netlist = R"(BJT Amplifier IS Sensitivity
VCC vcc 0 DC 5.0
VB vb 0 DC 0.7
RB vb b 10000
RC vcc c 1000
RE e 0 100
.MODEL SIMPLE_NPN NPN(IS=1e-14 BF=100 NF=1.0)
Q1 c b e SIMPLE_NPN
.DC
.SENS v(c)
.END
)";

    NetlistParser parser;
    auto parse_result = parser.parse_string(netlist);
    ASSERT_NE(parse_result.circuit, nullptr);
    auto& circuit = *parse_result.circuit;
    auto& config = parse_result.config;

    // Run DC analysis
    DCSolver dc_solver(circuit, config);
    DenseVector solution;
    SolverStats stats;
    auto status = dc_solver.solve(solution, stats);
    ASSERT_EQ(status, ConvergenceStatus::SUCCESS);

    // Run sensitivity analysis (central difference)
    SensitivityAnalyzer sens_analyzer(circuit, config);
    sens_analyzer.set_differentiation_method(true);  // Central difference
    auto sens_result = sens_analyzer.analyze(solution);

    ASSERT_TRUE(sens_result.success) << sens_result.error_message;

    // Find Q1 IS sensitivity
    auto it_is = std::find_if(sens_result.sensitivities.begin(),
                              sens_result.sensitivities.end(),
                              [](const SensitivityResult& r) {
                                  return r.device_name == "Q1" && r.parameter_name == "IS";
                              });
    ASSERT_NE(it_is, sens_result.sensitivities.end());

    // IS sensitivity can be very small or zero depending on circuit configuration
    // Just verify it's computed (may be near-zero in well-biased circuits)
    // In this circuit, IS has minimal impact on collector voltage
    EXPECT_TRUE(std::isfinite(it_is->sensitivity)) << "IS sensitivity should be finite";

    // Verify relative importance is non-negative
    EXPECT_GE(it_is->relative_importance, 0.0);
}

// ========== Sensitivity Analysis: MOSFET ==========

TEST(SensitivityAnalyzer, MOSFETAmplifier_TransconductanceSensitivity) {
    // Common-source MOSFET amplifier:
    // VDD (5V) -- RD (1k) -- Drain
    //                         |
    //                       MOSFET (N-channel)
    //                         |
    //                      Source -- RS (100) -- GND
    //
    // Gate -- RG (10k) -- VG (2.0V)
    //
    // Test sensitivity of drain voltage to KP parameter

    std::string netlist = R"(MOSFET Amplifier KP Sensitivity
VDD vdd 0 DC 5.0
VG vg 0 DC 2.0
RG vg g 10000
RD vdd d 1000
RS s 0 100
.MODEL SIMPLE_NMOS NMOS(KP=2e-5 VTO=0.7 W=10e-6 L=1e-6)
M1 d g s SIMPLE_NMOS
.DC
.SENS v(d)
.END
)";

    NetlistParser parser;
    auto parse_result = parser.parse_string(netlist);
    ASSERT_NE(parse_result.circuit, nullptr);
    auto& circuit = *parse_result.circuit;
    auto& config = parse_result.config;

    // Run DC analysis
    DCSolver dc_solver(circuit, config);
    DenseVector solution;
    SolverStats stats;
    auto status = dc_solver.solve(solution, stats);
    ASSERT_EQ(status, ConvergenceStatus::SUCCESS);

    // Verify DC solution: Drain voltage should be between 0 and VDD
    NodeId d_id = circuit.get_node_id("d");
    ASSERT_NE(d_id, NODE_GND);
    Real v_d = solution[d_id - 1];
    EXPECT_GT(v_d, 0.0);
    EXPECT_LT(v_d, 5.0);

    // Run sensitivity analysis
    SensitivityAnalyzer sens_analyzer(circuit, config);
    sens_analyzer.set_differentiation_method(false);  // Forward difference
    auto sens_result = sens_analyzer.analyze(solution);

    ASSERT_TRUE(sens_result.success) << sens_result.error_message;

    // Find M1 KP sensitivity
    auto it_kp = std::find_if(sens_result.sensitivities.begin(),
                              sens_result.sensitivities.end(),
                              [](const SensitivityResult& r) {
                                  return r.device_name == "M1" && r.parameter_name == "KP";
                              });
    ASSERT_NE(it_kp, sens_result.sensitivities.end());

    // ∂Vd/∂KP: Higher KP → more drain current → lower Vd
    // Sensitivity should be negative
    EXPECT_LT(it_kp->sensitivity, 0.0) << "KP sensitivity should be negative";

    // Verify normalized sensitivity
    EXPECT_NE(it_kp->normalized_sensitivity, 0.0);
}

TEST(SensitivityAnalyzer, MOSFETAmplifier_ThresholdVoltageSensitivity) {
    // Same MOSFET amplifier, test VTO (threshold voltage) sensitivity
    std::string netlist = R"(MOSFET Amplifier VTO Sensitivity
VDD vdd 0 DC 5.0
VG vg 0 DC 2.0
RG vg g 10000
RD vdd d 1000
RS s 0 100
.MODEL SIMPLE_NMOS NMOS(KP=2e-5 VTO=0.7 W=10e-6 L=1e-6)
M1 d g s SIMPLE_NMOS
.DC
.SENS v(d)
.END
)";

    NetlistParser parser;
    auto parse_result = parser.parse_string(netlist);
    ASSERT_NE(parse_result.circuit, nullptr);
    auto& circuit = *parse_result.circuit;
    auto& config = parse_result.config;

    // Run DC analysis
    DCSolver dc_solver(circuit, config);
    DenseVector solution;
    SolverStats stats;
    auto status = dc_solver.solve(solution, stats);
    ASSERT_EQ(status, ConvergenceStatus::SUCCESS);

    // Run sensitivity analysis (central difference)
    SensitivityAnalyzer sens_analyzer(circuit, config);
    sens_analyzer.set_differentiation_method(true);  // Central difference
    auto sens_result = sens_analyzer.analyze(solution);

    ASSERT_TRUE(sens_result.success) << sens_result.error_message;

    // Find M1 VTO sensitivity
    auto it_vto = std::find_if(sens_result.sensitivities.begin(),
                               sens_result.sensitivities.end(),
                               [](const SensitivityResult& r) {
                                   return r.device_name == "M1" && r.parameter_name == "VTO";
                               });
    ASSERT_NE(it_vto, sens_result.sensitivities.end());

    // ∂Vd/∂VTO: Higher VTO → less drain current → higher Vd
    // Sensitivity should be positive
    EXPECT_GT(it_vto->sensitivity, 0.0) << "VTO sensitivity should be positive";

    // Verify relative importance
    EXPECT_GT(it_vto->relative_importance, 0.0);
}

// ========== The values: closed forms, and the gain of .TF ==========

namespace {

/// The result of the .SENS line of a netlist, its rows by
/// "<device>:<parameter>", with the operating point and the circuit
struct Analysis {
    bool success = false;
    std::string error;
    std::map<std::string, SensitivityResult> rows;
    std::vector<std::string> order;
    std::vector<std::string> not_computed;
    std::vector<std::string> not_stepped;
    Real output = 0.0;
};

/// `output` chooses the rows of one output where the .SENS line has several
Analysis analysis_of(const std::string& netlist, const std::string& output = "") {
    Analysis analysis;
    NetlistParser parser;
    auto parsed = parser.parse_string(netlist);
    if (!parsed.circuit) {
        analysis.error = "the netlist does not parse";
        return analysis;
    }
    DCSolver dc(*parsed.circuit, parsed.config);
    DenseVector solution;
    SolverStats stats;
    if (dc.solve(solution, stats) != ConvergenceStatus::SUCCESS) {
        analysis.error = "no operating point";
        return analysis;
    }
    SensitivityAnalyzer analyzer(*parsed.circuit, parsed.config);
    const auto result = analyzer.analyze(solution);
    analysis.success = result.success;
    analysis.error = result.error_message;
    analysis.not_computed = result.not_computed;
    analysis.not_stepped = result.not_stepped;
    for (const auto& row : result.sensitivities) {
        if (!output.empty() && row.output != output) {
            continue;
        }
        const std::string key = row.device_name + ":" + row.parameter_name;
        analysis.rows[key] = row;
        analysis.order.push_back(key);
        analysis.output = row.nominal_output;
    }
    return analysis;
}

/// |a - b| within `relative` of |b|
void expect_close(Real a, Real b, Real relative, const std::string& what) {
    EXPECT_NEAR(a, b, relative * std::abs(b)) << what;
}

}  // namespace

// V(b) = (V1 R2 + I1 R1 R2) / (R1 + R2), with V1 = 2 V, I1 = 1 mA, R1 = 1 kOhm
// and R2 = 3 kOhm: 2.25 V. Its derivatives are 0.75 by V1, 750 by I1 and
// 1.875e-4 by R1 and by R2; ngspice-45.2 gives 0.75, 750, 1.8749981e-4 and
// 1.8749981e-4 (run 2026-11-28), the last two with the error of its step.
TEST(SensitivityAnalyzer, LinearCircuitMatchesItsClosedForm) {
    const auto a = analysis_of(R"(sensitivities of a linear circuit
V1 a 0 DC 2
R1 a b 1k
R2 b 0 3k
I1 0 b 1m
.OP
.SENS v(b)
.END
)");
    ASSERT_TRUE(a.success) << a.error;
    ASSERT_EQ(a.rows.size(), 4u);
    EXPECT_NEAR(a.output, 2.25, 1e-9);
    expect_close(a.rows.at("V1:DC").sensitivity, 0.75, 1e-9, "V1");
    expect_close(a.rows.at("I1:DC").sensitivity, 750.0, 1e-9, "I1");
    expect_close(a.rows.at("R1:resistance").sensitivity, 1.875e-4, 1e-9, "R1");
    expect_close(a.rows.at("R2:resistance").sensitivity, 1.875e-4, 1e-9, "R2");
    // (dV/V) / (dP/P): 2/3, 1/3, 1/12 and 1/4, the largest first
    expect_close(a.rows.at("V1:DC").normalized_sensitivity, 2.0 / 3.0, 1e-9, "V1");
    expect_close(a.rows.at("I1:DC").normalized_sensitivity, 1.0 / 3.0, 1e-9, "I1");
    expect_close(a.rows.at("R1:resistance").normalized_sensitivity, 1.0 / 12.0, 1e-9, "R1");
    expect_close(a.rows.at("R2:resistance").normalized_sensitivity, 0.25, 1e-9, "R2");
    EXPECT_EQ(a.order,
              (std::vector<std::string>{"V1:DC", "I1:DC", "R2:resistance", "R1:resistance"}));
    EXPECT_TRUE(a.not_computed.empty());
}

// A source of 0 V has its sensitivity: V(b) = (V1 - Vm) R2 / (R1 + R2), so
// dV(b)/dVm = -0.75. Its normalized sensitivity is 0, as its value is.
TEST(SensitivityAnalyzer, SourceOfZeroVoltsHasItsSensitivity) {
    const auto a = analysis_of(R"(a source of 0 V in series
V1 a 0 DC 2
R1 a m 1k
Vm m b 0
R2 b 0 3k
.OP
.SENS v(b)
.END
)");
    ASSERT_TRUE(a.success) << a.error;
    expect_close(a.rows.at("Vm:DC").sensitivity, -0.75, 1e-9, "Vm");
    EXPECT_EQ(a.rows.at("Vm:DC").nominal_value, 0.0);
    EXPECT_EQ(a.rows.at("Vm:DC").normalized_sensitivity, 0.0);
    expect_close(a.rows.at("V1:DC").sensitivity, 0.75, 1e-9, "V1");
}

// A level-1 MOSFET in saturation with a drain resistor. With
// A = RD (KP/2) (W/L) (VG - VTO)^2 = 2.5 the drain is at
// VD = (VDD - A) / (1 + A LAMBDA) = 2.5 / 1.05, and dVD/dA =
// -(1 + LAMBDA VDD) / (1 + A LAMBDA)^2. ngspice-45.2 gives 0.95238094 by
// VDD, -4.9886621 by VG, 4.9886596 by VTO, -4.9886621e4 by KP,
// -2.4943310e5 by W, 2.4943285e6 by L and -2.4943286e-4 by RD (run
// 2026-11-28); its last digits carry the error of its step.
TEST(SensitivityAnalyzer, MosfetMatchesItsClosedForm) {
    const auto a = analysis_of(R"(sensitivities of a MOSFET stage
Vdd vdd 0 5
Vg g 0 2
Rd vdd d 10k
M1 d g 0 0 nm W=10u L=1u
.model nm NMOS LEVEL=1 VTO=1 KP=50u LAMBDA=0.02
.OP
.SENS v(d)
.END
)");
    ASSERT_TRUE(a.success) << a.error;
    const Real area = 2.5, lambda = 0.02, vdd = 5.0;
    const Real by_area = -(1.0 + lambda * vdd) / ((1.0 + area * lambda) * (1.0 + area * lambda));
    EXPECT_NEAR(a.output, 2.5 / 1.05, 1e-6);
    expect_close(a.rows.at("Vdd:DC").sensitivity, 1.0 / 1.05, 1e-6, "Vdd");
    expect_close(a.rows.at("Vg:DC").sensitivity, by_area * 2.0 * area, 1e-6, "Vg");
    expect_close(a.rows.at("M1:VTO").sensitivity, -by_area * 2.0 * area, 1e-6, "VTO");
    expect_close(a.rows.at("M1:KP").sensitivity, by_area * area / 50e-6, 1e-6, "KP");
    expect_close(a.rows.at("M1:W").sensitivity, by_area * area / 10e-6, 1e-6, "W");
    expect_close(a.rows.at("M1:L").sensitivity, -by_area * area / 1e-6, 1e-6, "L");
    expect_close(a.rows.at("Rd:resistance").sensitivity, by_area * area / 10e3, 1e-6, "Rd");
}

// A parameter as small as IS takes a step relative to its value. For
// V1 - R1 - D1 the junction current is I = IS (exp(V/(N Vt)) - 1), and
// (V - V1)/R1 + I + GMIN V = 0 gives dV/dIS = -(I/IS) / g and
// dV/dN = (I + IS) V / (N^2 Vt) / g, with g = 1/R1 + (I + IS)/(N Vt) + GMIN.
TEST(SensitivityAnalyzer, DiodeSaturationCurrentFollowsImplicitDifferentiation) {
    const auto a = analysis_of(R"(sensitivities of a diode
V1 a 0 DC 5
R1 a b 1k
D1 b 0 dm
.model dm D IS=1e-14 N=1.2
.OP
.SENS v(b)
.END
)");
    ASSERT_TRUE(a.success) << a.error;
    const Real is = 1e-14, n = 1.2, r1 = 1e3, gmin = 1e-12;
    const Real vt = core::compute_thermal_voltage(core::kSpiceReferenceTemperature);
    const Real v = a.output;
    const Real junction = (5.0 - v) / r1 - gmin * v;
    const Real g = 1.0 / r1 + (junction + is) / (n * vt) + gmin;
    expect_close(a.rows.at("D1:IS").sensitivity, -(junction / is) / g, 1e-6, "IS");
    expect_close(a.rows.at("D1:N").sensitivity, (junction + is) * v / (n * n * vt) / g, 1e-6, "N");
    expect_close(a.rows.at("R1:resistance").sensitivity, -((5.0 - v) / (r1 * r1)) / g, 1e-6, "R1");
}

// The sensitivity to a source is the gain .TF gives from it: both solve the
// circuit linearized at the operating point with 1 at the source.
TEST(SensitivityAnalyzer, SourceRowIsTheGainOfTheTransferFunction) {
    const std::string netlist = R"(a bipolar stage
Vcc vcc 0 12
R1 vcc b 100k
R2 b 0 22k
Rc vcc c 2.2k
Re e 0 1k
Q1 c b e qm
.model qm NPN IS=1e-15 BF=120 VAF=80
.OP
.TF v(c) Vcc
.SENS v(c)
.END
)";
    const auto a = analysis_of(netlist);
    ASSERT_TRUE(a.success) << a.error;
    NetlistParser parser;
    auto parsed = parser.parse_string(netlist);
    ASSERT_NE(parsed.circuit, nullptr);
    TransferFunctionSolver tf(*parsed.circuit, parsed.config);
    const auto gain = tf.analyze();
    ASSERT_TRUE(gain.success);
    expect_close(a.rows.at("Vcc:DC").sensitivity, gain.transfer_gain, 1e-9, "Vcc");
    // ngspice-45.2: vcc = 0.65748660, r1 = 3.3834672e-5, r2 = -1.3897679e-4,
    // rc = -1.2562448e-3, re = 2.3891845e-3 (run 2026-11-28; its step leaves
    // an error of about 1e-6 of each)
    expect_close(a.rows.at("Vcc:DC").sensitivity, 0.65748660, 2e-5, "Vcc");
    expect_close(a.rows.at("R1:resistance").sensitivity, 3.3834672e-5, 2e-5, "R1");
    expect_close(a.rows.at("R2:resistance").sensitivity, -1.3897679e-4, 2e-5, "R2");
    expect_close(a.rows.at("Rc:resistance").sensitivity, -1.2562448e-3, 2e-5, "Rc");
    expect_close(a.rows.at("Re:resistance").sensitivity, 2.3891845e-3, 2e-5, "Re");
}

// A parameter whose value is 0 has no step relative to its value: it is
// named, not given a sensitivity of 0. VAF is 0, for no Early effect, on a
// card that does not give it.
TEST(SensitivityAnalyzer, ParameterOfValueZeroIsNamedNotComputed) {
    const auto a = analysis_of(R"(a bipolar stage without VAF
Vcc vcc 0 12
Rb vcc b 1meg
Rc vcc c 2.2k
Q1 c b 0 qm
.model qm NPN IS=1e-15 BF=120
.OP
.SENS v(c)
.END
)");
    ASSERT_TRUE(a.success) << a.error;
    EXPECT_EQ(a.rows.count("Q1:VAF"), 0u);
    EXPECT_NE(std::find(a.not_computed.begin(), a.not_computed.end(), "Q1:VAF"),
              a.not_computed.end());
    EXPECT_EQ(a.rows.count("Q1:BF"), 1u);
}

// An output node the circuit does not have fails the analysis with a
// message that names it; it is not a row of zeros.
TEST(SensitivityAnalyzer, UnknownOutputNodeFailsWithItsName) {
    const auto a = analysis_of(R"(no such node
V1 a 0 DC 1
R1 a b 1k
R2 b 0 1k
.OP
.SENS v(nowhere)
.END
)");
    EXPECT_FALSE(a.success);
    EXPECT_NE(a.error.find("nowhere"), std::string::npos) << a.error;
    EXPECT_TRUE(a.rows.empty());
}

// The outputs are those of .TF, the letter in either case. For the divider
// V(a,b) = V1 R1 / (R1 + R2) = 0.5 V and i(V1) = -V1 / (R1 + R2) = -0.5 mA;
// ngspice-45.2 gives r1 = 3.7499963e-4, r2 = -1.2499987e-4 and v1 = 0.25 for
// v(a,b), and r1 = r2 = 1.2499988e-7 and v1 = -2.5e-4 for i(v1) (run
// 2026-11-28), with the error of its step.
TEST(SensitivityAnalyzer, OutputsAreThoseOfTheTransferFunction) {
    const std::string netlist = R"(a difference of nodes and a current
V1 a 0 DC 2
R1 a b 1k
R2 b 0 3k
.SENS V(a,b) i(V1)
.END
)";
    const auto difference = analysis_of(netlist, "V(a,b)");
    ASSERT_TRUE(difference.success) << difference.error;
    EXPECT_NEAR(difference.output, 0.5, 1e-12);
    expect_close(difference.rows.at("V1:DC").sensitivity, 0.25, 1e-9, "V1");
    expect_close(difference.rows.at("R1:resistance").sensitivity, 3.75e-4, 1e-9, "R1");
    expect_close(difference.rows.at("R2:resistance").sensitivity, -1.25e-4, 1e-9, "R2");

    const auto current = analysis_of(netlist, "i(V1)");
    ASSERT_TRUE(current.success) << current.error;
    EXPECT_NEAR(current.output, -5e-4, 1e-15);
    expect_close(current.rows.at("V1:DC").sensitivity, -2.5e-4, 1e-9, "V1");
    expect_close(current.rows.at("R1:resistance").sensitivity, 1.25e-7, 1e-9, "R1");
    expect_close(current.rows.at("R2:resistance").sensitivity, 1.25e-7, 1e-9, "R2");
}

// A frequency sweep needs a positive point count and an output signal.
TEST(SensitivityParser, RejectsInvalidAcSweepsAndOutputs) {
    for (const std::string line : {".SENS v(b) AC DEC 0 1 1k", ".SENS b", ".SENS p(R1)", ".SENS"}) {
        NetlistParser parser;
        EXPECT_THROW(parser.parse_string("t\nV1 a 0 1\nR1 a b 1k\nR2 b 0 1k\n" + line + "\n.END\n"),
                     ParseError)
            << line;
    }
}

// A parameter of which the device takes no stepped value is named, and the
// analysis goes on: the count of fins NFIN of a FinFET is an integer. Its
// other parameters and the rest of the circuit keep their rows.
TEST(SensitivityAnalyzer, ParameterThatTakesNoStepIsNamed) {
    const auto contains = [](const std::vector<std::string>& names, const std::string& name) {
        return std::find(names.begin(), names.end(), name) != names.end();
    };
    const auto finfet = analysis_of(R"(a FinFET stage
Vdd vdd 0 5
Vg g 0 3
Rd vdd d 1k
M1 d g 0 0 fm W=10u L=1u
.model fm NMOS LEVEL=12
.OP
.SENS v(d)
.END
)");
    ASSERT_TRUE(finfet.success) << finfet.error;
    EXPECT_TRUE(contains(finfet.not_stepped, "M1:NFIN"));
    EXPECT_EQ(finfet.rows.count("M1:NFIN"), 0u);
    EXPECT_EQ(finfet.rows.count("Rd:resistance"), 1u);
    EXPECT_EQ(finfet.rows.count("Vdd:DC"), 1u);
}

// BSIM3 takes a step of each parameter it lists, U0, TOX and VSAT of the card
// included: a row is the slope of V(d) between two cards.
TEST(SensitivityAnalyzer, Bsim3ParametersAreStepped) {
    const auto stage = [](const std::string& changed, Real value) {
        std::map<std::string, Real> p{{"W", 10e-6}, {"L", 1e-6}, {"VTH0", 0.7}, {"U0", 400}, {"TOX", 1e-8}, {"VSAT", 1e5}};
        if (!changed.empty()) p[changed] = value;
        std::ostringstream deck;
        deck << std::setprecision(17) << "a BSIM3 stage\nVdd vdd 0 5\nVg g 0 1.5\nRd vdd d 1k\nM1 d g 0 0 bm W=" << p["W"]
             << " L=" << p["L"] << "\n.model bm NMOS LEVEL=8 VTH0=" << p["VTH0"] << " U0=" << p["U0"] << " TOX=" << p["TOX"]
             << " VSAT=" << p["VSAT"] << "\n.OPTIONS RELTOL=1e-9 ABSTOL=1e-13 VNTOL=1e-11\n.OP\n.SENS v(d)\n.END\n";
        return analysis_of(deck.str());
    };
    const auto a = stage("", 0.0);
    ASSERT_TRUE(a.success) << a.error;
    EXPECT_TRUE(a.not_stepped.empty());
    const std::map<std::string, Real> steps{{"W", 10e-6}, {"L", 1e-6}, {"VTH0", 0.7}, {"U0", 400}, {"TOX", 1e-8}, {"VSAT", 1e5}};
    for (const auto& [name, value] : steps) {
        const Real h = 1e-4 * value;
        const Real slope = (stage(name, value + h).output - stage(name, value - h).output) / (2.0 * h);
        ASSERT_EQ(a.rows.count("M1:" + name), 1u) << name;
        EXPECT_NE(slope, 0.0) << name;
        EXPECT_NEAR(a.rows.at("M1:" + name).sensitivity, slope, 1e-4 * std::abs(slope)) << name;
    }
}

// dV(out)/dRa = -Vin Rb/(Ra+Rb)^2 for the AC voltage divider. An
// independent source with no AC magnitude still has a derivative by ACMAG.
TEST(SensitivityAnalyzer, ACPhasorDerivativesAndRestoredParameters) {
    NetlistParser parser;
    auto parsed = parser.parse_string("t\nVin in 0 AC 3 90\nRa in out 1k\nRb out 0 2k\n"
                                      "Iaux 0 out PULSE(0 1m 1n 1n 1n 2n 10n)\n.end\n");
    SimulationConfig::AC sweep;
    sweep.start_freq = sweep.stop_freq = 100.0;
    SensitivityAnalyzer analyzer(*parsed.circuit, parsed.config);
    for (bool central : {false, true}) {
        analyzer.set_differentiation_method(central);
        const auto result = analyzer.analyze_ac(sweep, {"v(out)"});
        ASSERT_TRUE(result.success) << result.error_message;
        std::map<std::string, Complex> derivatives;
        for (const auto& row : result.rows) {
            EXPECT_EQ(row.frequency, 100.0);
            EXPECT_LT(std::abs(row.nominal_output - Complex(0, 2)), 1e-10);
            derivatives[row.device + ":" + row.parameter] = row.derivative;
        }
        EXPECT_LT(std::abs(derivatives.at("Ra:resistance") - Complex(0, -2.0/3000)), 1e-9);
        EXPECT_LT(std::abs(derivatives.at("Iaux:ACMAG") - 2000.0/3), 1e-8);
        EXPECT_EQ(derivatives.at("Iaux:ACPHASE"), Complex{});
        EXPECT_EQ(derivatives.at("Vin:DC"), Complex{});
        EXPECT_EQ(analyzer.get_parameter_value("Ra", "resistance"), 1000.);
        const auto aux = std::dynamic_pointer_cast<devices::CurrentSource>(parsed.circuit->get_device("Iaux"));
        ASSERT_NE(aux, nullptr);
        EXPECT_FALSE(aux->dc_setting().given);
    }
}
