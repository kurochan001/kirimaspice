// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <gtest/gtest.h>
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/circuit/circuit_graph.hpp"

using namespace kirimaspice;

//==============================================================================
// .OPTION Directive Tests
//==============================================================================
TEST(NetlistParser, OptionIntegrationMethod) {
    std::string netlist = R"(Test .OPTION method
.option method=gear2
V1 in 0 DC 10
R1 in out 1k
C1 out 0 1u
.tran 1u 5m
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);

    // Check that integration method was set
    EXPECT_EQ(result.config.transient.method, IntegrationMethod::GEAR2);
}

TEST(NetlistParser, OptionErrorEstimation) {
    std::string netlist = R"(Test .OPTION error_est
.option error_est=predictor_corrector
V1 in 0 DC 10
R1 in out 1k
C1 out 0 1u
.tran 1u 5m
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);

    // Check that error estimation method was set
    EXPECT_EQ(result.config.transient.error_est, ErrorEstimation::PREDICTOR_CORRECTOR);
}

TEST(NetlistParser, OptionTolerances) {
    std::string netlist = R"(Test .OPTION tolerances
.option trtol=5.0 chgtol=1e-15 abstol=1e-13 reltol=1e-4 vntol=1e-7
V1 in 0 DC 10
R1 in out 1k
C1 out 0 1u
.tran 1u 5m
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);

    // Check that tolerances were set
    EXPECT_DOUBLE_EQ(result.config.transient.trtol, 5.0);
    EXPECT_DOUBLE_EQ(result.config.transient.chgtol, 1e-15);
    EXPECT_DOUBLE_EQ(result.config.transient.abstol, 1e-13);
    EXPECT_DOUBLE_EQ(result.config.dc.abstol, 1e-13);
    EXPECT_DOUBLE_EQ(result.config.transient.reltol, 1e-4);
    EXPECT_DOUBLE_EQ(result.config.dc.reltol, 1e-4);
    EXPECT_DOUBLE_EQ(result.config.transient.vntol, 1e-7);
    EXPECT_DOUBLE_EQ(result.config.dc.vntol, 1e-7);
}

TEST(NetlistParser, OptionMultipleParameters) {
    std::string netlist = R"(Test .OPTION multiple parameters
.option method=trap error_est=combined trtol=3.0
V1 in 0 DC 10
R1 in out 1k
C1 out 0 1u
.tran 1u 5m
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);

    // Check that all options were set
    EXPECT_EQ(result.config.transient.method, IntegrationMethod::TRAPEZOIDAL);
    EXPECT_EQ(result.config.transient.error_est, ErrorEstimation::COMBINED);
    EXPECT_DOUBLE_EQ(result.config.transient.trtol, 3.0);
}

TEST(NetlistParser, OptionSynonyms) {
    // Test that various synonyms work correctly
    std::string netlist1 = R"(Test method synonyms
.option method=trap
V1 in 0 1
R1 in 0 1k
.end
)";

    parser::NetlistParser parser1;
    auto result1 = parser1.parse_string(netlist1);
    EXPECT_EQ(result1.config.transient.method, IntegrationMethod::TRAPEZOIDAL);

    std::string netlist2 = R"(Test error_est synonyms
.option error_est=pc
V1 in 0 1
R1 in 0 1k
.end
)";

    parser::NetlistParser parser2;
    auto result2 = parser2.parse_string(netlist2);
    EXPECT_EQ(result2.config.transient.error_est, ErrorEstimation::PREDICTOR_CORRECTOR);

    std::string netlist3 = R"(Test .OPTIONS plural
.options method=bdf2
V1 in 0 1
R1 in 0 1k
.end
)";

    parser::NetlistParser parser3;
    auto result3 = parser3.parse_string(netlist3);
    EXPECT_EQ(result3.config.transient.method, IntegrationMethod::GEAR2);
}

TEST(NetlistParser, OptionCaseInsensitive) {
    std::string netlist = R"(Test case insensitivity
.OPTION METHOD=GEAR2 ERROR_EST=PHYSICAL
V1 in 0 DC 10
R1 in out 1k
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);

    // Check that case-insensitive parsing works
    EXPECT_EQ(result.config.transient.method, IntegrationMethod::GEAR2);
    EXPECT_EQ(result.config.transient.error_est, ErrorEstimation::PHYSICAL);
}

// New SPICE-compatible options tests

TEST(NetlistParser, OptionIterationLimits) {
    std::string netlist = R"(Test iteration limits (ITL1, ITL4)
.OPTION ITL1=200 ITL4=50
V1 in 0 DC 10
R1 in out 1k
.tran 1u 1m
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);

    // Check that iteration limits were set
    EXPECT_EQ(result.config.dc.max_iterations, 200);
    EXPECT_EQ(result.config.transient.max_iterations, 50);
}

TEST(NetlistParser, OptionTemperature) {
    std::string netlist = R"(Test temperature setting
.OPTION TEMP=50
V1 in 0 DC 10
R1 in out 1k
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);

    // Check that temperature was set (50°C = 323.15K)
    EXPECT_DOUBLE_EQ(result.config.temperature, 323.15);
}

TEST(NetlistParser, OptionGmin) {
    std::string netlist = R"(Test minimum conductance
.OPTION GMIN=1e-10
V1 in 0 DC 10
R1 in out 1k
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);

    // Check that GMIN was set
    EXPECT_DOUBLE_EQ(result.config.gmin, 1e-10);
}

// A numeric .OPTIONS value takes a scale factor, as an element value does
// (safe_stod, safe_stoi): ngspice-45.2 reads reltol=10m as 0.01, abstol=1n as
// 1e-9, gmin=1f as 1e-15 and itl1=1k as 1000 (its option command after op,
// run 2026-11-28). Before, each was ignored with a warning. A value that is
// not a number, or not a whole number for an integer option, is still ignored.
TEST(NetlistParser, OptionValuesTakeScaleFactors) {
    parser::NetlistParser parser;
    auto result = parser.parse_string(
        "t\n.options reltol=10m abstol=1n gmin=1f itl1=1k itl4=2K vntol=1U\nV1 a 0 1\nR1 a 0 1k\n.end\n");
    EXPECT_DOUBLE_EQ(result.config.dc.reltol, 0.01);
    EXPECT_DOUBLE_EQ(result.config.transient.reltol, 0.01);
    EXPECT_DOUBLE_EQ(result.config.dc.abstol, 1e-9);
    EXPECT_DOUBLE_EQ(result.config.gmin, 1e-15);
    EXPECT_EQ(result.config.dc.max_iterations, 1000);
    EXPECT_EQ(result.config.transient.max_iterations, 2000);
    EXPECT_DOUBLE_EQ(result.config.dc.vntol, 1e-6);

    const SimulationConfig defaults;
    auto ignored = parser.parse_string("t\n.options reltol=abc itl1=1.5\nV1 a 0 1\nR1 a 0 1k\n.end\n");
    EXPECT_DOUBLE_EQ(ignored.config.dc.reltol, defaults.dc.reltol);
    EXPECT_EQ(ignored.config.dc.max_iterations, defaults.dc.max_iterations);
}

TEST(NetlistParser, OptionMaxord) {
    std::string netlist = R"(Test maximum BDF order
.OPTION MAXORD=5
V1 in 0 DC 10
R1 in out 1k
.tran 1u 1m
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);

    // Check that MAXORD was set
    EXPECT_EQ(result.config.transient.max_order, 5);
}

TEST(NetlistParser, OptionAllNew) {
    std::string netlist = R"(Test all new options together
.OPTION ITL1=150 ITL4=30 TEMP=25 GMIN=1e-11 MAXORD=4
V1 in 0 DC 10
R1 in out 1k
.tran 1u 1m
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);

    // Check that all options were set correctly
    EXPECT_EQ(result.config.dc.max_iterations, 150);
    EXPECT_EQ(result.config.transient.max_iterations, 30);
    EXPECT_DOUBLE_EQ(result.config.temperature, 298.15); // 25°C in Kelvin
    EXPECT_DOUBLE_EQ(result.config.gmin, 1e-11);
    EXPECT_EQ(result.config.transient.max_order, 4);
}

//==============================================================================
// .IC/.NODESET Tests
//==============================================================================

// Test 1: .IC parsing
TEST(NetlistParser, InitialConditionIC) {
    std::string netlist = R"(Test .IC directive
.IC V(out)=2.5 V(n1)=1.2 V(n2)=0.8
V1 in 0 DC 5
R1 in out 1k
C1 out 0 1u
.tran 1u 1m
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);

    // Check IC values
    EXPECT_EQ(result.config.ic.size(), 3);
    EXPECT_DOUBLE_EQ(result.config.ic["out"], 2.5);
    EXPECT_DOUBLE_EQ(result.config.ic["n1"], 1.2);
    EXPECT_DOUBLE_EQ(result.config.ic["n2"], 0.8);
}

// Test 2: .NODESET parsing
TEST(NetlistParser, InitialConditionNODESET) {
    std::string netlist = R"(Test .NODESET directive
.NODESET V(out)=3.3 V(n1)=1.65
V1 in 0 DC 10
R1 in out 10k
R2 out 0 10k
.dc
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);

    // Check NODESET values
    EXPECT_EQ(result.config.nodeset.size(), 2);
    EXPECT_DOUBLE_EQ(result.config.nodeset["out"], 3.3);
    EXPECT_DOUBLE_EQ(result.config.nodeset["n1"], 1.65);
}

// Test 3: Both .IC and .NODESET
TEST(NetlistParser, InitialConditionBoth) {
    std::string netlist = R"(Test both .IC and .NODESET
.NODESET V(n1)=1.0
.IC V(out)=2.0
V1 in 0 DC 5
R1 in n1 1k
C1 n1 out 1u
R2 out 0 1k
.tran 1u 1m
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);

    // Check both
    EXPECT_EQ(result.config.ic.size(), 1);
    EXPECT_DOUBLE_EQ(result.config.ic["out"], 2.0);

    EXPECT_EQ(result.config.nodeset.size(), 1);
    EXPECT_DOUBLE_EQ(result.config.nodeset["n1"], 1.0);
}

// Test 4: .IC with unit suffixes
TEST(NetlistParser, InitialConditionWithUnits) {
    std::string netlist = R"(Test .IC with units
.IC V(out)=2.5k V(n1)=1.2MEG V(n2)=800m
V1 in 0 DC 5
R1 in out 1k
.tran 1u 1m
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);

    // Check IC values with unit conversion
    EXPECT_EQ(result.config.ic.size(), 3);
    EXPECT_DOUBLE_EQ(result.config.ic["out"], 2500.0);    // 2.5k = 2500
    EXPECT_DOUBLE_EQ(result.config.ic["n1"], 1.2e6);      // 1.2MEG = 1.2e6
    EXPECT_DOUBLE_EQ(result.config.ic["n2"], 0.8);        // 800m = 0.8
}

//==============================================================================
// .STEP Parameter Sweep Tests
//==============================================================================

// Test 1: .STEP LIN (Linear sweep)
TEST(NetlistParser, StepLinearSweep) {
    std::string netlist = R"(.title Linear Parameter Sweep Test
* Linear sweep: R from 1k to 10k with 1k steps
.STEP param R 1k 10k 1k
R1 1 0 1k
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);
    ASSERT_EQ(result.config.step_configs.size(), 1);

    const auto& step = result.config.step_configs[0];
    EXPECT_EQ(step.param_name, "R");
    EXPECT_EQ(step.sweep_type, StepType::LIN);
    EXPECT_DOUBLE_EQ(step.start_value, 1000.0);
    EXPECT_DOUBLE_EQ(step.stop_value, 10000.0);
    EXPECT_DOUBLE_EQ(step.step_value, 1000.0);

    // Check generated points
    auto points = step.generate_points();
    ASSERT_EQ(points.size(), 10);
    EXPECT_DOUBLE_EQ(points[0], 1000.0);
    EXPECT_DOUBLE_EQ(points[9], 10000.0);
}

// Test 2: .STEP DEC (Decade logarithmic sweep)
TEST(NetlistParser, StepDecadeSweep) {
    std::string netlist = R"(.title Decade Logarithmic Sweep Test
* Decade sweep: C from 1pF to 1uF with 10 points per decade
.STEP dec param C 1p 1u 10
C1 1 0 1p
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);
    ASSERT_EQ(result.config.step_configs.size(), 1);

    const auto& step = result.config.step_configs[0];
    EXPECT_EQ(step.param_name, "C");
    EXPECT_EQ(step.sweep_type, StepType::DEC);
    EXPECT_DOUBLE_EQ(step.start_value, 1e-12);
    EXPECT_DOUBLE_EQ(step.stop_value, 1e-6);
    EXPECT_DOUBLE_EQ(step.step_value, 10.0);

    // Check generated points (6 decades, 10 points/decade = 61 points)
    auto points = step.generate_points();
    EXPECT_EQ(points.size(), 61);
    EXPECT_NEAR(points[0], 1e-12, 1e-15);
    EXPECT_NEAR(points[60], 1e-6, 1e-9);
}

// Test 3: .STEP OCT (Octave logarithmic sweep)
TEST(NetlistParser, StepOctaveSweep) {
    std::string netlist = R"(.title Octave Logarithmic Sweep Test
* Octave sweep: L from 1nH to 1mH with 5 points per octave
.STEP oct param L 1n 1m 5
L1 1 2 1n
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);
    ASSERT_EQ(result.config.step_configs.size(), 1);

    const auto& step = result.config.step_configs[0];
    EXPECT_EQ(step.param_name, "L");
    EXPECT_EQ(step.sweep_type, StepType::OCT);
    EXPECT_DOUBLE_EQ(step.start_value, 1e-9);
    EXPECT_DOUBLE_EQ(step.stop_value, 1e-3);
    EXPECT_DOUBLE_EQ(step.step_value, 5.0);

    // Check generated points
    auto points = step.generate_points();
    EXPECT_GT(points.size(), 0);
    EXPECT_NEAR(points[0], 1e-9, 1e-12);
    EXPECT_NEAR(points.back(), 1e-3, 1e-6);
}

// Test 4: .STEP with case-insensitive keywords
TEST(NetlistParser, StepCaseInsensitive) {
    std::string netlist = R"(.title Case Insensitive STEP Test
.STEP DEC PARAM R 1k 10k 10
.STEP OCT ParaM C 1p 1u 5
R1 1 0 1k
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);
    ASSERT_EQ(result.config.step_configs.size(), 2);

    EXPECT_EQ(result.config.step_configs[0].sweep_type, StepType::DEC);
    EXPECT_EQ(result.config.step_configs[1].sweep_type, StepType::OCT);
}

// Test 5: .STEP LIST
TEST(NetlistParser, StepList) {
    std::string netlist = R"(.title LIST Sweep Test
.STEP param R list 1k 2k 5k 10k
R1 1 0 1k
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);
    ASSERT_EQ(result.config.step_configs.size(), 1);

    const auto& step = result.config.step_configs[0];
    EXPECT_EQ(step.param_name, "R");
    EXPECT_EQ(step.sweep_type, StepType::LIST);

    // Check list values
    ASSERT_EQ(step.list_values.size(), 4);
    EXPECT_DOUBLE_EQ(step.list_values[0], 1000.0);
    EXPECT_DOUBLE_EQ(step.list_values[1], 2000.0);
    EXPECT_DOUBLE_EQ(step.list_values[2], 5000.0);
    EXPECT_DOUBLE_EQ(step.list_values[3], 10000.0);

    // Check generated points
    auto points = step.generate_points();
    ASSERT_EQ(points.size(), 4);
    EXPECT_DOUBLE_EQ(points[0], 1000.0);
    EXPECT_DOUBLE_EQ(points[3], 10000.0);
}

// Test 6: .STEP error - zero step size (LIN)
TEST(NetlistParser, StepErrorZeroStep) {
    std::string netlist = R"(.title Zero Step Error Test
.STEP param R 1k 10k 0
R1 1 0 1k
.end
)";

    parser::NetlistParser parser;
    EXPECT_THROW({
        auto result = parser.parse_string(netlist);
    }, parser::ParseError);
}

// Test 7: .STEP error - wrong step direction
TEST(NetlistParser, StepErrorWrongDirection) {
    std::string netlist = R"(.title Wrong Direction Error Test
* start < stop but negative step
.STEP param R 1k 10k -1k
R1 1 0 1k
.end
)";

    parser::NetlistParser parser;
    EXPECT_THROW({
        auto result = parser.parse_string(netlist);
    }, parser::ParseError);
}

// Test 8: .STEP error - negative values for DEC
TEST(NetlistParser, StepErrorNegativeDEC) {
    std::string netlist = R"(.title Negative DEC Error Test
.STEP dec param R -1k 10k 10
R1 1 0 1k
.end
)";

    parser::NetlistParser parser;
    EXPECT_THROW({
        auto result = parser.parse_string(netlist);
    }, parser::ParseError);
}

// Test 9: .STEP error - invalid points per decade
TEST(NetlistParser, StepErrorInvalidPointsPerDecade) {
    std::string netlist = R"(.title Invalid Points Per Decade Test
.STEP dec param R 1k 10k 0
R1 1 0 1k
.end
)";

    parser::NetlistParser parser;
    EXPECT_THROW({
        auto result = parser.parse_string(netlist);
    }, parser::ParseError);
}

// Test 10: Multiple .STEP directives (preparation)
TEST(NetlistParser, MultipleStepDirectives) {
    std::string netlist = R"(.title Multiple STEP Test
.STEP param R 1k 10k 1k
.STEP dec param C 1p 1u 10
.STEP oct param L 1n 1m 5
R1 1 0 1k
C1 1 0 1p
L1 1 2 1n
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);
    ASSERT_EQ(result.config.step_configs.size(), 3);

    EXPECT_EQ(result.config.step_configs[0].param_name, "R");
    EXPECT_EQ(result.config.step_configs[0].sweep_type, StepType::LIN);

    EXPECT_EQ(result.config.step_configs[1].param_name, "C");
    EXPECT_EQ(result.config.step_configs[1].sweep_type, StepType::DEC);

    EXPECT_EQ(result.config.step_configs[2].param_name, "L");
    EXPECT_EQ(result.config.step_configs[2].sweep_type, StepType::OCT);
}

// Test 11: .STEP LIST with unit suffixes
TEST(NetlistParser, StepList_UnitSuffixes) {
    std::string netlist = R"(.title LIST with Unit Suffixes
.STEP param C list 1p 10p 100p 1n 10n
C1 1 0 1p
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);
    ASSERT_EQ(result.config.step_configs.size(), 1);

    const auto& step = result.config.step_configs[0];
    EXPECT_EQ(step.sweep_type, StepType::LIST);

    ASSERT_EQ(step.list_values.size(), 5);
    EXPECT_DOUBLE_EQ(step.list_values[0], 1e-12);
    EXPECT_DOUBLE_EQ(step.list_values[1], 10e-12);
    EXPECT_DOUBLE_EQ(step.list_values[2], 100e-12);
    EXPECT_DOUBLE_EQ(step.list_values[3], 1e-9);
    EXPECT_DOUBLE_EQ(step.list_values[4], 10e-9);
}

// Test 12: .STEP LIST error - no values provided
TEST(NetlistParser, StepList_ErrorNoValues) {
    std::string netlist = R"(.title LIST Error - No Values
.STEP param R list
R1 1 0 1k
.end
)";

    parser::NetlistParser parser;
    EXPECT_THROW({
        auto result = parser.parse_string(netlist);
    }, parser::ParseError);
}

// Test 13: Multiple .STEP with LIST
TEST(NetlistParser, MultipleStepWithList) {
    std::string netlist = R"(.title Multiple STEP with LIST
.STEP param R list 1k 2k 5k
.STEP param C list 1p 10p 100p
R1 1 0 1k
C1 1 0 1p
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);
    ASSERT_EQ(result.config.step_configs.size(), 2);

    EXPECT_EQ(result.config.step_configs[0].sweep_type, StepType::LIST);
    EXPECT_EQ(result.config.step_configs[0].list_values.size(), 3);

    EXPECT_EQ(result.config.step_configs[1].sweep_type, StepType::LIST);
    EXPECT_EQ(result.config.step_configs[1].list_values.size(), 3);
}

// ============================================================================
// Temperature Sweep (.TEMP) Parser Tests
// ============================================================================

TEST(NetlistParser, TempBasicSyntax) {
    std::string netlist = R"(.title Temperature Sweep Test
.TEMP -40 0 27 85 125
R1 1 0 1k
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);
    ASSERT_TRUE(result.config.temp_sweep.enabled);
    ASSERT_EQ(result.config.temp_sweep.temperatures.size(), 5);

    // Verify conversion from Celsius to Kelvin
    EXPECT_DOUBLE_EQ(result.config.temp_sweep.temperatures[0], -40.0 + 273.15);  // 233.15K
    EXPECT_DOUBLE_EQ(result.config.temp_sweep.temperatures[1], 0.0 + 273.15);     // 273.15K
    EXPECT_DOUBLE_EQ(result.config.temp_sweep.temperatures[2], 27.0 + 273.15);    // 300.15K
    EXPECT_DOUBLE_EQ(result.config.temp_sweep.temperatures[3], 85.0 + 273.15);    // 358.15K
    EXPECT_DOUBLE_EQ(result.config.temp_sweep.temperatures[4], 125.0 + 273.15);   // 398.15K
}

TEST(NetlistParser, TempSingleValue) {
    std::string netlist = R"(.title Temperature Sweep Single Point
.TEMP 100
R1 1 0 1k
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.temp_sweep.enabled);
    ASSERT_EQ(result.config.temp_sweep.temperatures.size(), 1);
    EXPECT_DOUBLE_EQ(result.config.temp_sweep.temperatures[0], 100.0 + 273.15);  // 373.15K
}

TEST(NetlistParser, TempWithUnitSuffix) {
    std::string netlist = R"(.title Temperature Sweep with Units
.TEMP -40 27 100
R1 1 0 1k
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.temp_sweep.enabled);
    ASSERT_EQ(result.config.temp_sweep.temperatures.size(), 3);

    // All values should be in Kelvin
    EXPECT_DOUBLE_EQ(result.config.temp_sweep.temperatures[0], 233.15);   // -40°C
    EXPECT_DOUBLE_EQ(result.config.temp_sweep.temperatures[1], 300.15);   // 27°C
    EXPECT_DOUBLE_EQ(result.config.temp_sweep.temperatures[2], 373.15);   // 100°C
}

TEST(NetlistParser, TempFractionalValues) {
    std::string netlist = R"(.title Temperature Sweep with Fractional Values
.TEMP 26.85 27.0 27.15
R1 1 0 1k
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.temp_sweep.enabled);
    ASSERT_EQ(result.config.temp_sweep.temperatures.size(), 3);

    EXPECT_NEAR(result.config.temp_sweep.temperatures[0], 26.85 + 273.15, 1e-10);
    EXPECT_NEAR(result.config.temp_sweep.temperatures[1], 27.0 + 273.15, 1e-10);
    EXPECT_NEAR(result.config.temp_sweep.temperatures[2], 27.15 + 273.15, 1e-10);
}

TEST(NetlistParser, TempCaseInsensitive) {
    std::string netlist = R"(.title Temperature Sweep Case Insensitive
.temp -40 27 125
R1 1 0 1k
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.temp_sweep.enabled);
    ASSERT_EQ(result.config.temp_sweep.temperatures.size(), 3);

    EXPECT_DOUBLE_EQ(result.config.temp_sweep.temperatures[0], 233.15);
    EXPECT_DOUBLE_EQ(result.config.temp_sweep.temperatures[1], 300.15);
    EXPECT_DOUBLE_EQ(result.config.temp_sweep.temperatures[2], 398.15);
}

TEST(NetlistParser, TempErrorNoArguments) {
    std::string netlist = R"(.title Temperature Sweep No Arguments
.TEMP
R1 1 0 1k
.end
)";

    parser::NetlistParser parser;
    EXPECT_THROW({
        parser.parse_string(netlist);
    }, parser::ParseError);
}

TEST(NetlistParser, TempErrorBelowAbsoluteZero) {
    std::string netlist = R"(.title Temperature Sweep Below Absolute Zero
.TEMP -300
R1 1 0 1k
.end
)";

    parser::NetlistParser parser;
    EXPECT_THROW({
        parser.parse_string(netlist);
    }, parser::ParseError);
}

TEST(NetlistParser, TempMultipleDirectives) {
    // Last .TEMP directive should override previous ones
    std::string netlist = R"(.title Temperature Sweep Multiple Directives
.TEMP 0 27
.TEMP 85 125 150
R1 1 0 1k
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.temp_sweep.enabled);
    ASSERT_EQ(result.config.temp_sweep.temperatures.size(), 3);  // Last directive wins

    EXPECT_DOUBLE_EQ(result.config.temp_sweep.temperatures[0], 85.0 + 273.15);
    EXPECT_DOUBLE_EQ(result.config.temp_sweep.temperatures[1], 125.0 + 273.15);
    EXPECT_DOUBLE_EQ(result.config.temp_sweep.temperatures[2], 150.0 + 273.15);
}

// ============================================================================
// .DC Directive Parser Tests
// ============================================================================

// Test: Parse 1D .DC directive
TEST(NetlistParser, DCSweep1D) {
    std::string netlist = R"(Simple DC Sweep Test
V1 in 0 DC 0
R1 in 0 1k
.DC V1 0 10 1
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    // Verify DC sweep configuration
    ASSERT_TRUE(result.config.dc_sweep_enabled);
    EXPECT_EQ(result.config.dc_sweep.source_name, "V1");
    EXPECT_DOUBLE_EQ(result.config.dc_sweep.start_value, 0.0);
    EXPECT_DOUBLE_EQ(result.config.dc_sweep.stop_value, 10.0);
    EXPECT_DOUBLE_EQ(result.config.dc_sweep.step_value, 1.0);
    EXPECT_FALSE(result.config.dc_sweep.nested_sweep);  // No nested sweep
    EXPECT_EQ(result.config.dc_sweep.num_points(), 11);  // 0, 1, ..., 10
}

// Test: Parse 2D .DC directive
TEST(NetlistParser, DCSweep2D) {
    std::string netlist = R"(2D DC Sweep Test
V1 in1 0 DC 0
V2 in2 0 DC 0
R1 in1 out 1k
R2 out in2 1k
.DC V1 0 5 0.5 V2 0 3 1
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    // Verify primary sweep
    ASSERT_TRUE(result.config.dc_sweep_enabled);
    EXPECT_EQ(result.config.dc_sweep.source_name, "V1");
    EXPECT_DOUBLE_EQ(result.config.dc_sweep.start_value, 0.0);
    EXPECT_DOUBLE_EQ(result.config.dc_sweep.stop_value, 5.0);
    EXPECT_DOUBLE_EQ(result.config.dc_sweep.step_value, 0.5);
    EXPECT_EQ(result.config.dc_sweep.num_points(), 11);  // 0, 0.5, 1, ..., 5

    // Verify nested sweep
    ASSERT_TRUE(result.config.dc_sweep.nested_sweep != nullptr);
    EXPECT_EQ(result.config.dc_sweep.nested_sweep->source_name, "V2");
    EXPECT_DOUBLE_EQ(result.config.dc_sweep.nested_sweep->start_value, 0.0);
    EXPECT_DOUBLE_EQ(result.config.dc_sweep.nested_sweep->stop_value, 3.0);
    EXPECT_DOUBLE_EQ(result.config.dc_sweep.nested_sweep->step_value, 1.0);
    EXPECT_EQ(result.config.dc_sweep.nested_sweep->num_points(), 4);  // 0, 1, 2, 3
    EXPECT_FALSE(result.config.dc_sweep.nested_sweep->nested_sweep);  // No 3D sweep
}

// Test: Parse .DC with unit suffixes
TEST(NetlistParser, DCSweepWithUnits) {
    std::string netlist = R"(DC Sweep with Units
V1 in 0 DC 0
R1 in 0 1k
.DC V1 0 10m 1m
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.dc_sweep_enabled);
    EXPECT_EQ(result.config.dc_sweep.source_name, "V1");
    EXPECT_DOUBLE_EQ(result.config.dc_sweep.start_value, 0.0);
    EXPECT_DOUBLE_EQ(result.config.dc_sweep.stop_value, 0.010);   // 10m = 0.010
    EXPECT_DOUBLE_EQ(result.config.dc_sweep.step_value, 0.001);   // 1m = 0.001
    EXPECT_EQ(result.config.dc_sweep.num_points(), 11);
}

// Test: Incomplete .DC directive is skipped (backward compatibility)
TEST(NetlistParser, DCSweepErrorTooFewArgs) {
    std::string netlist = R"(DC Sweep Incomplete Test
V1 in 0 DC 0
R1 in 0 1k
.DC V1 0 10
.DC
.END
)";

    parser::NetlistParser parser;
    // Should not throw, just log warnings and skip incomplete directives
    EXPECT_NO_THROW(parser.parse_string(netlist));

    auto result = parser.parse_string(netlist);
    // DC sweep should not be enabled (incomplete directive)
    EXPECT_FALSE(result.config.dc_sweep_enabled);
}

// Test: Error - .DC with zero step
TEST(NetlistParser, DCSweepErrorZeroStep) {
    std::string netlist = R"(DC Sweep Zero Step Error
V1 in 0 DC 0
R1 in 0 1k
.DC V1 0 10 0
.END
)";

    parser::NetlistParser parser;
    EXPECT_THROW(parser.parse_string(netlist), parser::ParseError);
}
