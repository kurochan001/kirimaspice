// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <gtest/gtest.h>
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/circuit/subcircuit.hpp"
#include "kirimaspice/devices/voltage_source.hpp"
#include "kirimaspice/devices/current_source.hpp"
#include "kirimaspice/devices/diode.hpp"
#include "kirimaspice/devices/bjt_npn.hpp"
#include "kirimaspice/devices/mesfet.hpp"
#include "kirimaspice/devices/mosfet_level1.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"

using namespace kirimaspice;

//==============================================================================
// .MODEL Directive Tests
//==============================================================================

// Test 1: .MODEL BJT NPN model definition
TEST(NetlistParser, ModelBJT_NPN) {
    std::string netlist = R"(* .MODEL BJT NPN test
.MODEL 2N3904 NPN(IS=1e-14 BF=200 N=1.0)
V1 in 0 DC 5
R1 in out 1k
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);

    // Check model is stored
    EXPECT_EQ(result.config.models.size(), 1);
    EXPECT_TRUE(result.config.models.find("2N3904") != result.config.models.end());

    const auto& model = result.config.models.at("2N3904");
    EXPECT_EQ(model.name, "2N3904");
    EXPECT_EQ(model.device_type, DeviceType::BJT_NPN);
    EXPECT_EQ(model.params.size(), 3);
    EXPECT_DOUBLE_EQ(model.params.at("is"), 1e-14);
    EXPECT_DOUBLE_EQ(model.params.at("bf"), 200.0);
    EXPECT_DOUBLE_EQ(model.params.at("n"), 1.0);
}

// Test 2: .MODEL with BJT device reference
TEST(NetlistParser, ModelBJT_DeviceReference) {
    std::string netlist = R"(* .MODEL with BJT reference
.MODEL Q2N2222 NPN(IS=1e-14 BF=100 N=1.0)
Vcc vcc 0 DC 12
Q1 vcc base 0 Q2N2222
R1 vcc base 10k
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);

    // Check model
    EXPECT_EQ(result.config.models.size(), 1);
    EXPECT_TRUE(result.config.models.find("Q2N2222") != result.config.models.end());

    // Check circuit has BJT with model parameters
    EXPECT_EQ(result.circuit->num_devices(), 3);  // Vcc, Q1, R1
}

// Test 3: .MODEL PNP model
TEST(NetlistParser, ModelBJT_PNP) {
    std::string netlist = R"(* .MODEL BJT PNP test
.MODEL 2N3906 PNP(IS=1e-14 BF=180 N=1.0)
V1 in 0 DC 5
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);

    const auto& model = result.config.models.at("2N3906");
    EXPECT_EQ(model.device_type, DeviceType::BJT_PNP);
    EXPECT_DOUBLE_EQ(model.params.at("bf"), 180.0);
}

// Test 4: .MODEL with parameters using expressions
TEST(NetlistParser, ModelWithExpressions) {
    std::string netlist = R"(* .MODEL with parameter expressions
.PARAM Is_base=1e-14
.PARAM beta_gain=200
.MODEL MyBJT NPN(IS={Is_base} BF={beta_gain})
V1 in 0 DC 5
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);

    const auto& model = result.config.models.at("MyBJT");
    EXPECT_DOUBLE_EQ(model.params.at("is"), 1e-14);
    EXPECT_DOUBLE_EQ(model.params.at("bf"), 200.0);
}

// Test 5: Multiple models
TEST(NetlistParser, MultipleModels) {
    std::string netlist = R"(* Multiple .MODEL definitions
.MODEL 2N3904 NPN(IS=1e-14 BF=200)
.MODEL 2N3906 PNP(IS=1e-14 BF=180)
.MODEL 1N4148 D(IS=2.52e-9 N=1.752)
V1 in 0 DC 5
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);

    EXPECT_EQ(result.config.models.size(), 3);
    EXPECT_TRUE(result.config.models.find("2N3904") != result.config.models.end());
    EXPECT_TRUE(result.config.models.find("2N3906") != result.config.models.end());
    EXPECT_TRUE(result.config.models.find("1N4148") != result.config.models.end());
}

// Test 6: .MODEL Diode model definition and reference
TEST(NetlistParser, ModelDiode_Definition) {
    std::string netlist = R"(* .MODEL Diode test
.MODEL 1N4148 D(IS=2.52e-9 N=1.752 BV=100 IBV=100e-6)
V1 in 0 DC 5
R1 in out 1k
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);

    // Check model is stored
    EXPECT_EQ(result.config.models.size(), 1);
    EXPECT_TRUE(result.config.models.find("1N4148") != result.config.models.end());

    const auto& model = result.config.models.at("1N4148");
    EXPECT_EQ(model.name, "1N4148");
    EXPECT_EQ(model.device_type, DeviceType::DIODE);
    EXPECT_DOUBLE_EQ(model.params.at("is"), 2.52e-9);
    EXPECT_DOUBLE_EQ(model.params.at("n"), 1.752);
}

// Test 7: .MODEL Diode device reference
TEST(NetlistParser, ModelDiode_DeviceReference) {
    std::string netlist = R"(* .MODEL Diode reference
.MODEL 1N4148 D(IS=2.52e-9 N=1.752)
V1 vcc 0 DC 5
D1 vcc out 1N4148
R1 out 0 1k
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);

    // Check model
    EXPECT_EQ(result.config.models.size(), 1);

    // Check circuit has diode with model parameters
    EXPECT_EQ(result.circuit->num_devices(), 3);  // V1, D1, R1
}

// Test 8: .MODEL MOSFET NMOS model definition and reference
TEST(NetlistParser, ModelMOSFET_NMOS) {
    std::string netlist = R"(* .MODEL MOSFET NMOS test
.MODEL 2N7000 NMOS(VTO=2.0 KP=0.3 LAMBDA=0.05)
V1 vdd 0 DC 12
M1 vdd gate 0 2N7000
R1 vdd gate 100k
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);

    // Check model is stored
    EXPECT_EQ(result.config.models.size(), 1);
    EXPECT_TRUE(result.config.models.find("2N7000") != result.config.models.end());

    const auto& model = result.config.models.at("2N7000");
    EXPECT_EQ(model.name, "2N7000");
    EXPECT_EQ(model.device_type, DeviceType::MOSFET_N);
    EXPECT_DOUBLE_EQ(model.params.at("vto"), 2.0);
    EXPECT_DOUBLE_EQ(model.params.at("kp"), 0.3);

    // Check circuit has MOSFET
    EXPECT_EQ(result.circuit->num_devices(), 3);  // V1, M1, R1
}

// Test 9: .MODEL MOSFET PMOS model
TEST(NetlistParser, ModelMOSFET_PMOS) {
    std::string netlist = R"(* .MODEL MOSFET PMOS test
.MODEL BS250 PMOS(VTO=-2.0 KP=0.15)
V1 vdd 0 DC 12
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);

    const auto& model = result.config.models.at("BS250");
    EXPECT_EQ(model.device_type, DeviceType::MOSFET_P);
    EXPECT_DOUBLE_EQ(model.params.at("vto"), -2.0);
}

// ============================================================================
// BSIM3 Parser Tests
// ============================================================================

// Test 1: .model BSIM3 NMOS level=8
TEST(NetlistParser, ModelBSIM3_NMOS_Level8) {
    std::string netlist = R"(.title BSIM3 NMOS Test
.model NMOS_BSIM3 NMOS level=8 tox=1.5e-8 vth0=0.7 u0=670 vsat=8e4
+ k1=0.5 pclm=1.3 kf=0 tnom=27
M1 2 1 0 0 NMOS_BSIM3 W=10u L=1u
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);

    // Check model type
    const auto& model = result.config.models.at("NMOS_BSIM3");
    EXPECT_EQ(model.device_type, DeviceType::MOSFET_BSIM3_N);

    // Check parameters
    EXPECT_DOUBLE_EQ(model.params.at("tox"), 1.5e-8);
    EXPECT_DOUBLE_EQ(model.params.at("vth0"), 0.7);
    EXPECT_DOUBLE_EQ(model.params.at("u0"), 670.0);
    EXPECT_DOUBLE_EQ(model.params.at("vsat"), 8e4);
    EXPECT_DOUBLE_EQ(model.params.at("k1"), 0.5);
    EXPECT_DOUBLE_EQ(model.params.at("pclm"), 1.3);
    EXPECT_DOUBLE_EQ(model.params.at("kf"), 0.0);
    EXPECT_DOUBLE_EQ(model.params.at("tnom"), 27.0);
}

// Test 2: .model BSIM3 PMOS level=49
TEST(NetlistParser, ModelBSIM3_PMOS_Level49) {
    std::string netlist = R"(.title BSIM3 PMOS Test
.model PMOS_BSIM3 PMOS level=49 tox=1.5e-8 vth0=-0.7 u0=250 vsat=7e4
+ k1=0.6 pclm=1.0 kf=1e-28 tnom=27
M1 2 1 3 3 PMOS_BSIM3 W=20u L=0.5u
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);

    // Check model type
    const auto& model = result.config.models.at("PMOS_BSIM3");
    EXPECT_EQ(model.device_type, DeviceType::MOSFET_BSIM3_P);

    // Check parameters
    EXPECT_DOUBLE_EQ(model.params.at("tox"), 1.5e-8);
    EXPECT_DOUBLE_EQ(model.params.at("vth0"), -0.7);
    EXPECT_DOUBLE_EQ(model.params.at("u0"), 250.0);
    EXPECT_DOUBLE_EQ(model.params.at("vsat"), 7e4);
}

// Test 3: BSIM3 with comprehensive parameters
TEST(NetlistParser, ModelBSIM3_ComprehensiveParameters) {
    std::string netlist = R"(.title BSIM3 Comprehensive Test
.model N1 NMOS level=8
+ tox=1.5e-8 toxm=1.5e-8 vth0=0.7 u0=670 vsat=8e4
+ k1=0.5 k2=0.0 k3=80 pclm=1.3
+ lint=0 wint=0 dlc=0 dwc=0
+ cgso=1e-10 cgdo=1e-10 cgbo=0
+ cj=5e-4 mj=0.5 pb=1.0
+ kf=0 af=1.0 ef=1.0
+ ute=-1.5 kt1=-0.11 kt2=0.022
+ tnom=27
M1 2 1 0 0 N1 W=10u L=1u
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);

    const auto& model = result.config.models.at("N1");
    EXPECT_EQ(model.device_type, DeviceType::MOSFET_BSIM3_N);

    // Verify key parameters
    EXPECT_DOUBLE_EQ(model.params.at("tox"), 1.5e-8);
    EXPECT_DOUBLE_EQ(model.params.at("toxm"), 1.5e-8);
    EXPECT_DOUBLE_EQ(model.params.at("vth0"), 0.7);
    EXPECT_DOUBLE_EQ(model.params.at("cgso"), 1e-10);
    EXPECT_DOUBLE_EQ(model.params.at("cgdo"), 1e-10);
    EXPECT_DOUBLE_EQ(model.params.at("cj"), 5e-4);
    EXPECT_DOUBLE_EQ(model.params.at("ute"), -1.5);
    EXPECT_DOUBLE_EQ(model.params.at("kt1"), -0.11);
}

// Test 4: Multiple BSIM3 models (NMOS and PMOS)
TEST(NetlistParser, ModelBSIM3_MultipleModels) {
    std::string netlist = R"(.title BSIM3 Multiple Models Test
.model NMOS_MODEL NMOS level=8 tox=1.5e-8 vth0=0.7 u0=670
.model PMOS_MODEL PMOS level=8 tox=1.5e-8 vth0=-0.7 u0=250
M1 2 1 0 0 NMOS_MODEL W=10u L=1u
M2 3 1 2 2 PMOS_MODEL W=20u L=1u
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);

    // Check NMOS model
    const auto& nmos = result.config.models.at("NMOS_MODEL");
    EXPECT_EQ(nmos.device_type, DeviceType::MOSFET_BSIM3_N);
    EXPECT_DOUBLE_EQ(nmos.params.at("vth0"), 0.7);
    EXPECT_DOUBLE_EQ(nmos.params.at("u0"), 670.0);

    // Check PMOS model
    const auto& pmos = result.config.models.at("PMOS_MODEL");
    EXPECT_EQ(pmos.device_type, DeviceType::MOSFET_BSIM3_P);
    EXPECT_DOUBLE_EQ(pmos.params.at("vth0"), -0.7);
    EXPECT_DOUBLE_EQ(pmos.params.at("u0"), 250.0);
}

// Test 5: BSIM3 with VTO alias for VTH0
TEST(NetlistParser, ModelBSIM3_VtoAlias) {
    std::string netlist = R"(.title BSIM3 VTO Alias Test
.model N1 NMOS level=8 tox=1.5e-8 vto=0.65 u0=670
M1 2 1 0 0 N1 W=10u L=1u
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);

    const auto& model = result.config.models.at("N1");
    EXPECT_EQ(model.device_type, DeviceType::MOSFET_BSIM3_N);
    EXPECT_DOUBLE_EQ(model.params.at("vto"), 0.65);
}

// Test 6: BSIM3 temperature parameter conversion (TNOM in Celsius)
TEST(NetlistParser, ModelBSIM3_TemperatureConversion) {
    std::string netlist = R"(.title BSIM3 Temperature Conversion Test
.model N1 NMOS level=8 tox=1.5e-8 vth0=0.7 tnom=25
M1 2 1 0 0 N1 W=10u L=1u
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);

    const auto& model = result.config.models.at("N1");
    // TNOM should be stored in Celsius (will be converted to Kelvin in BSIM3Params mapping)
    EXPECT_DOUBLE_EQ(model.params.at("tnom"), 25.0);
}

// Test 7: BSIM3 with geometry parameters
TEST(NetlistParser, ModelBSIM3_GeometryParameters) {
    std::string netlist = R"(.title BSIM3 Geometry Test
.model N1 NMOS level=8 tox=1.5e-8 vth0=0.7
+ lint=10n wint=5n
+ ll=1e-15 lw=2e-15 lwl=3e-21
+ wl=1e-15 ww=2e-15 wwl=3e-21
M1 2 1 0 0 N1 W=10u L=1u
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);

    const auto& model = result.config.models.at("N1");
    EXPECT_DOUBLE_EQ(model.params.at("lint"), 10e-9);
    EXPECT_DOUBLE_EQ(model.params.at("wint"), 5e-9);
    EXPECT_DOUBLE_EQ(model.params.at("ll"), 1e-15);
    EXPECT_DOUBLE_EQ(model.params.at("lwl"), 3e-21);
}

// Test 8: BSIM3 model reference in M element
TEST(NetlistParser, BSIM3_MElementReference) {
    std::string netlist = R"(.title BSIM3 M Element Reference
.model MYMODEL NMOS level=8 tox=1.5e-8 vth0=0.7 u0=670
M1 2 1 0 0 MYMODEL W=10u L=1u
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);

    // Verify model exists
    EXPECT_TRUE(result.config.models.find("MYMODEL") != result.config.models.end());

    // Verify device was created (check circuit graph)
    // Note: This is a parser test, detailed device verification is in integration tests
}

// Test 9: Unrecognized BSIM3 parameter warning
TEST(NetlistParser, ModelBSIM3_UnrecognizedParameter) {
    std::string netlist = R"(.title BSIM3 Unrecognized Parameter Test
.model N1 NMOS level=8 tox=1.5e-8 vth0=0.7 unknown_param=123
M1 2 1 0 0 N1 W=10u L=1u
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    // Should parse successfully despite unknown parameter
    ASSERT_NE(result.circuit, nullptr);

    const auto& model = result.config.models.at("N1");
    EXPECT_EQ(model.device_type, DeviceType::MOSFET_BSIM3_N);
    // Unknown parameter should still be in params map
    EXPECT_TRUE(model.params.find("unknown_param") != model.params.end());
}

// Test 10: BSIM3 with instance parameters on M line
TEST(NetlistParser, ModelBSIM3_InstanceParameters) {
    std::string netlist = R"(.title BSIM3 Instance Parameters Test
.model N1 NMOS level=8 tox=1.5e-8 vth0=0.7 u0=670
M1 2 1 0 0 N1 W=5u L=0.5u
M2 3 1 0 0 N1 W=20u L=2u
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);

    // Both devices should use the same model but with different W/L
    // (Detailed verification in integration tests)
}

//==============================================================================
// Behavioral Source (B-element) Tests
//==============================================================================

// Test: Basic B-element voltage source with simple expression
TEST(NetlistParser, BehavioralVoltageSourceSimple) {
    std::string netlist = R"(B-element Simple Test
V1 in 0 DC 1
R1 out 0 1k
B1 out 0 V={2*V(in)}
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);
    EXPECT_EQ(result.circuit->get_devices().size(), 3);  // V1, R1, B1
}

// Test: B-element current source with TIME expression
TEST(NetlistParser, BehavioralCurrentSourceWithTime) {
    std::string netlist = R"(B-element Current Source Test
R1 out 0 1k
B1 out 0 I={sin(2*pi*1000*TIME)}
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);
    EXPECT_EQ(result.circuit->get_devices().size(), 2);  // R1, B1
}

// Test: B-element with braces around expression
TEST(NetlistParser, BehavioralSourceWithBraces) {
    std::string netlist = R"(B-element Braces Test
V1 in 0 DC 5
R1 out 0 1k
B1 out 0 V={V(in)*0.5}
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);
    EXPECT_EQ(result.circuit->get_devices().size(), 3);  // V1, R1, B1
}

// Test: Error - B-element missing V= or I= specifier
TEST(NetlistParser, BehavioralSourceMissingSpecifier) {
    std::string netlist = R"(B-element Error Test
B1 out 0 1+2
.END
)";

    parser::NetlistParser parser;
    EXPECT_THROW(parser.parse_string(netlist), parser::ParseError);
}

// Test: Error - B-element with invalid syntax
TEST(NetlistParser, BehavioralSourceInvalidSyntax) {
    std::string netlist = R"(B-element Invalid Syntax
B1 out
.END
)";

    parser::NetlistParser parser;
    EXPECT_THROW(parser.parse_string(netlist), parser::ParseError);
}

//==============================================================================
// Behavioral Source Integration Tests
//==============================================================================

// Test: B-element voltage follower with V(node)
TEST(NetlistParser, BehavioralVoltageFollower) {
    std::string netlist = R"(B-element Voltage Follower Test
V1 in 0 DC 5
R1 in 0 1k
B1 out 0 V={V(in)}
R2 out 0 1k
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);
    EXPECT_EQ(result.circuit->get_devices().size(), 4);  // V1, R1, B1, R2

    // Check that B1 is created correctly
    auto devices = result.circuit->get_devices();
    bool found_behavioral = false;
    for (const auto& dev : devices) {
        if (dev->name() == "B1") {
            found_behavioral = true;
            EXPECT_EQ(dev->type(), DeviceType::BEHAVIORAL_SOURCE);
            break;
        }
    }
    EXPECT_TRUE(found_behavioral);
}

// Test: B-element amplifier with gain
TEST(NetlistParser, BehavioralAmplifier) {
    std::string netlist = R"(B-element Amplifier Test
V1 in 0 DC 1
R1 in 0 1k
B1 out 0 V={2*V(in)}
R2 out 0 1k
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);
    EXPECT_EQ(result.circuit->get_devices().size(), 4);  // V1, R1, B1, R2
}

// Test: B-element with TIME-dependent expression
TEST(NetlistParser, BehavioralTimeDependentSource) {
    std::string netlist = R"(B-element Time-Dependent Test
R1 out 0 1k
B1 out 0 V={sin(2*pi*1000*TIME)}
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);
    EXPECT_EQ(result.circuit->get_devices().size(), 2);  // R1, B1
}

// Test: B-element with combined V(node) and TIME
TEST(NetlistParser, BehavioralCombinedExpression) {
    std::string netlist = R"(B-element Combined Expression Test
V1 in 0 DC 1
R1 in 0 1k
B1 out 0 V={V(in)*sin(2*pi*1000*TIME)}
R2 out 0 1k
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);
    EXPECT_EQ(result.circuit->get_devices().size(), 4);  // V1, R1, B1, R2
}

// Test: B-element current source with expression
TEST(NetlistParser, BehavioralCurrentSource) {
    std::string netlist = R"(B-element Current Source Test
R1 out 0 1k
B1 out 0 I={0.001*TIME}
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);
    EXPECT_EQ(result.circuit->get_devices().size(), 2);  // R1, B1
}

// Model names are compared without regard to case, as in SPICE: an element
// finds its model whatever the case of the name in the element line and in
// the .MODEL line.
TEST(NetlistParser, ModelNamesIgnoreCase) {
    std::string netlist = R"(Model names in mixed case
.model dmod D(IS=1e-9 N=2)
.model QMod NPN(IS=2e-15 BF=150)
.model nch NMOS(LEVEL=1 VTO=0.5 KP=100u)
V1 in 0 DC 1
D1 in 0 DMOD
Q1 in in 0 qmod
M1 in in 0 0 NCH W=10u L=1u
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);
    ASSERT_NE(result.circuit, nullptr);

    auto diode = std::dynamic_pointer_cast<devices::Diode>(result.circuit->get_device("D1"));
    ASSERT_NE(diode, nullptr);
    EXPECT_DOUBLE_EQ(diode->saturation_current(), 1e-9);
    EXPECT_DOUBLE_EQ(diode->emission_coefficient(), 2.0);

    auto bjt = std::dynamic_pointer_cast<devices::BJT_NPN>(result.circuit->get_device("Q1"));
    ASSERT_NE(bjt, nullptr);
    EXPECT_DOUBLE_EQ(bjt->saturation_current(), 2e-15);
    EXPECT_DOUBLE_EQ(bjt->forward_beta(), 150.0);

    auto mosfet = std::dynamic_pointer_cast<devices::MOSFET_N>(result.circuit->get_device("M1"));
    ASSERT_NE(mosfet, nullptr);
    EXPECT_DOUBLE_EQ(mosfet->threshold_voltage(), 0.5);
    EXPECT_DOUBLE_EQ(mosfet->process_transconductance(), 100e-6);
}

// A .MODEL whose name differs from an earlier one only in case defines it
// again: the first definition is used, as in ngspice-47 (run 2026-11-21).
TEST(NetlistParser, ModelRedefinitionIgnoresCase) {
    std::string netlist = R"(Model redefined with other case
.model dm D(IS=1e-9)
.MODEL DM D(IS=3e-9)
V1 in 0 DC 1
D1 in 0 dm
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);
    ASSERT_NE(result.circuit, nullptr);

    EXPECT_EQ(result.config.models.size(), 1u);
    auto diode = std::dynamic_pointer_cast<devices::Diode>(result.circuit->get_device("D1"));
    ASSERT_NE(diode, nullptr);
    EXPECT_DOUBLE_EQ(diode->saturation_current(), 1e-9);
}

// A .MODEL line applies to the whole netlist wherever it stands, so elements
// may come before the models they use.
TEST(NetlistParser, ModelDefinedAfterElement) {
    std::string netlist = R"(Models after the elements
V1 in 0 DC 1
D1 in 0 DMOD
Q1 in in 0 QMOD
M1 in in 0 0 NCH W=10u L=1u
M2 in in 0 NCH W=10u L=1u
.MODEL DMOD D(IS=1e-9 N=2)
.MODEL QMOD NPN(IS=2e-15 BF=150)
.MODEL NCH NMOS(LEVEL=1 VTO=0.5 KP=100u)
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);
    ASSERT_NE(result.circuit, nullptr);

    auto diode = std::dynamic_pointer_cast<devices::Diode>(result.circuit->get_device("D1"));
    ASSERT_NE(diode, nullptr);
    EXPECT_DOUBLE_EQ(diode->saturation_current(), 1e-9);
    EXPECT_DOUBLE_EQ(diode->emission_coefficient(), 2.0);

    auto bjt = std::dynamic_pointer_cast<devices::BJT_NPN>(result.circuit->get_device("Q1"));
    ASSERT_NE(bjt, nullptr);
    EXPECT_DOUBLE_EQ(bjt->saturation_current(), 2e-15);
    EXPECT_DOUBLE_EQ(bjt->forward_beta(), 150.0);

    for (const char* name : {"M1", "M2"}) {
        auto mosfet = std::dynamic_pointer_cast<devices::MOSFET_N>(result.circuit->get_device(name));
        ASSERT_NE(mosfet, nullptr) << name;
        EXPECT_DOUBLE_EQ(mosfet->threshold_voltage(), 0.5) << name;
        EXPECT_DOUBLE_EQ(mosfet->process_transconductance(), 100e-6) << name;
    }
}

// A model that is never defined is an error, reported at the element's line.
TEST(NetlistParser, UndefinedDiodeModelIsAnError) {
    std::string netlist = R"(Undefined diode model
V1 in 0 DC 1
D1 in 0 NOSUCH
.end
)";

    parser::NetlistParser parser;
    try {
        parser.parse_string(netlist);
        FAIL() << "expected a ParseError";
    } catch (const parser::ParseError& e) {
        EXPECT_EQ(e.line(), 3u);
        EXPECT_NE(std::string(e.what()).find("NOSUCH"), std::string::npos) << e.what();
    }
}

// A parameter assignment whose value is a brace expression, NAME={expr},
// is one token, on element lines as on .SUBCKT lines.
TEST(NetlistParser, BraceExpressionAfterEqualsIsOneToken) {
    std::string netlist = R"(Brace expressions after name=
.PARAM ISAT=1e-9 RT=3k
.SUBCKT DIV a b RTOP={RT}
R1 a b {RTOP}
R2 b 0 1k
.ENDS
V1 in 0 DC 5
R1 in a 1k
D1 a 0 IS={ISAT} N=2
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);
    ASSERT_NE(result.circuit, nullptr);

    auto diode = std::dynamic_pointer_cast<devices::Diode>(result.circuit->get_device("D1"));
    ASSERT_NE(diode, nullptr);
    EXPECT_DOUBLE_EQ(diode->saturation_current(), 1e-9);
    EXPECT_DOUBLE_EQ(diode->emission_coefficient(), 2.0);

    const auto& div = result.circuit->subcircuits().get_subcircuit("DIV");
    EXPECT_DOUBLE_EQ(div.default_params.at("RTOP"), 3000.0);
}

// B1 0 out I={0.001*V(in)} written with braces: with V(in) = 1 V the source
// drives 1 mA into 1 kOhm, so V(out) = 1 V.
TEST(NetlistParser, BehavioralCurrentSourceWithBraces) {
    std::string netlist = R"(B current source with braces
V1 in 0 DC 1
R1 in 0 1k
B1 0 out I={0.001*V(in)}
R2 out 0 1k
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);
    ASSERT_NE(result.circuit, nullptr);

    solvers::DCSolver solver(*result.circuit, result.config);
    DenseVector solution;
    SolverStats stats;
    ASSERT_EQ(solver.solve(solution, stats), ConvergenceStatus::SUCCESS);
    const NodeId out = result.circuit->get_node_id("out");
    EXPECT_NEAR(solution[out - 1], 1.0, 1e-9);
}

// NETLIST_CONVENTIONS rule 2: a source is an AC input only if its line has
// AC; AC alone means magnitude 1; the same holds inside subcircuits.
TEST(NetlistParser, AcInputOnlyWithTheKeywordAc) {
    std::string netlist = R"(AC inputs
.SUBCKT SRC p
VS p 0 DC 3
.ENDS
.SUBCKT SRCAC p
VA p 0 DC 0 AC 0.5 90
.ENDS
V1 a 0 DC 5
V2 b 0 DC 0 AC
V3 c 0 DC 0 AC 2 45
I1 0 d DC 1m
I2 0 e DC 0 AC
X1 f SRC
X2 g SRCAC
R1 a 0 1k
R2 b 0 1k
R3 c 0 1k
R4 d 0 1k
R5 e 0 1k
R6 f 0 1k
R7 g 0 1k
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);
    ASSERT_NE(result.circuit, nullptr);
    result.circuit->expand_all_subcircuits();

    auto vsrc = [&](const std::string& name) {
        auto v = std::dynamic_pointer_cast<devices::VoltageSource>(result.circuit->get_device(name));
        EXPECT_NE(v, nullptr) << name;
        return v;
    };
    auto isrc = [&](const std::string& name) {
        auto i = std::dynamic_pointer_cast<devices::CurrentSource>(result.circuit->get_device(name));
        EXPECT_NE(i, nullptr) << name;
        return i;
    };
    EXPECT_DOUBLE_EQ(vsrc("V1")->ac_magnitude(), 0.0);
    EXPECT_DOUBLE_EQ(vsrc("V2")->ac_magnitude(), 1.0);
    EXPECT_DOUBLE_EQ(vsrc("V3")->ac_magnitude(), 2.0);
    EXPECT_DOUBLE_EQ(vsrc("V3")->ac_phase(), 45.0);
    EXPECT_DOUBLE_EQ(isrc("I1")->ac_magnitude(), 0.0);
    EXPECT_DOUBLE_EQ(isrc("I2")->ac_magnitude(), 1.0);
    EXPECT_DOUBLE_EQ(vsrc("X1.VS")->ac_magnitude(), 0.0);
    EXPECT_DOUBLE_EQ(vsrc("X2.VA")->ac_magnitude(), 0.5);
    EXPECT_DOUBLE_EQ(vsrc("X2.VA")->ac_phase(), 90.0);
}

// NETLIST_CONVENTIONS rule 5: gnd in any case is ground at the top level, as
// it is inside subcircuits.
TEST(NetlistParser, GndInAnyCaseIsGround) {
    std::string netlist = R"(gnd names
V1 a gnd DC 1
R1 a GND 1k
R2 a Gnd 1k
R3 a 0 1k
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);
    ASSERT_NE(result.circuit, nullptr);
    EXPECT_EQ(result.circuit->get_node_id("gnd"), NODE_GND);
    EXPECT_EQ(result.circuit->get_node_id("GND"), NODE_GND);
    EXPECT_TRUE(result.circuit->has_node("Gnd"));
    EXPECT_EQ(result.circuit->num_nodes(), 2u);  // 0 and a
}

// NETLIST_CONVENTIONS rule 3: the current of V, E and H sources is positive
// into n+ through the source, and F and H use that current. With V1 = 1 V
// across 1 kOhm, ngspice-47 gave i(V1) = -1 mA, v(f) = -3 V for F1 0 f V1 3,
// v(h) = -0.1 V for H1 h 0 V1 100, and i(E1) = -2 mA for E1 driving 2 V into
// 1 kOhm; these follow from the rule with Ohm's law.
TEST(NetlistParser, SourceCurrentsFollowNgspiceSign) {
    std::string netlist = R"(Source current sign
V1 in 0 DC 1
R1 in 0 1k
E1 e 0 in 0 2
Re e 0 1k
F1 0 f V1 3
Rf f 0 1k
H1 h 0 V1 100
Rh h 0 1k
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);
    ASSERT_NE(result.circuit, nullptr);

    solvers::DCSolver solver(*result.circuit, result.config);
    DenseVector solution;
    SolverStats stats;
    ASSERT_EQ(solver.solve(solution, stats), ConvergenceStatus::SUCCESS);
    auto v = [&](const std::string& node) { return solution[result.circuit->get_node_id(node) - 1]; };
    EXPECT_NEAR(v("f"), -3.0, 1e-9);
    EXPECT_NEAR(v("h"), -0.1, 1e-9);
    EXPECT_NEAR(solver.get_branch_current("V1").value(), -1e-3, 1e-12);
    EXPECT_NEAR(solver.get_branch_current("E1").value(), -2e-3, 1e-12);
    // H drives -0.1 V into 1 kOhm, so 0.1 mA flows into its n+
    EXPECT_NEAR(solver.get_branch_current("H1").value(), 1e-4, 1e-12);
}

// A MOSFET card's LEVEL selects the device; a LEVEL that no device has is an
// error at the card, as in ngspice-47 ("Error on line 4"), not level 1.
TEST(ModelLevel, UnknownLevelIsAnError) {
    for (const char* level : {"2", "99", "1.5"}) {
        parser::NetlistParser parser;
        try {
            parser.parse_string(std::string("level\nM1 d g 0 0 m\n.model m nmos level=") + level +
                                "\n.end\n");
            FAIL() << "LEVEL=" << level << " was accepted";
        } catch (const parser::ParseError& e) {
            EXPECT_EQ(e.line(), 3u) << level;
        }
    }
    parser::NetlistParser parser;
    EXPECT_NO_THROW(parser.parse_string("level\nM1 d g 0 0 m\n.model m nmos level=1\n.end\n"));
}

// A PMF card without VTO is the p-channel depletion device the PMF keyword
// gives, VTO = +2 V (MESFET::default_vto), not the n-channel default -2 V:
// parse_mesfet_device. ngspice-47 (run 2026-11-21) conducts at VGS = 0 with
// such a card: I(VD) = 2.407 mA for .model pm PMF beta=1e-3 lambda=0 b=0.3
// alpha=2 at VDS = -1 V, as an NMF card mirrored.
TEST(ModelLevel, PmfCardWithoutVtoIsDepletion) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string(
        "pmf\n.model pm PMF beta=1e-3 lambda=0\n.model nm NMF beta=1e-3 lambda=0\n"
        "VD d 0 -1\nVG g 0 0\nZ1 d g 0 pm\nVD2 d2 0 -1\nZ2 d2 g 0 PMF beta=1e-3 lambda=0\n"
        "Z3 n g 0 nm\nR3 n 0 1k\n.op\n.end\n");
    const auto z1 = std::dynamic_pointer_cast<devices::MESFET_P>(parsed.circuit->get_device("Z1"));
    const auto z2 = std::dynamic_pointer_cast<devices::MESFET_P>(parsed.circuit->get_device("Z2"));
    const auto z3 = std::dynamic_pointer_cast<devices::MESFET_N>(parsed.circuit->get_device("Z3"));
    ASSERT_NE(z1, nullptr);
    ASSERT_NE(z2, nullptr);
    ASSERT_NE(z3, nullptr);
    EXPECT_DOUBLE_EQ(z1->vto(), 2.0);
    EXPECT_DOUBLE_EQ(z2->vto(), 2.0);
    EXPECT_DOUBLE_EQ(z3->vto(), -2.0);
    solvers::DCSolver solver(*parsed.circuit, parsed.config);
    DenseVector solution;
    SolverStats stats;
    ASSERT_EQ(solver.solve(solution, stats), ConvergenceStatus::SUCCESS);
    // The card and the keyword give the same device, and it conducts
    const Real card = solver.get_branch_current("VD").value();
    const Real keyword = solver.get_branch_current("VD2").value();
    EXPECT_GT(keyword, 1e-4);
    EXPECT_NEAR(card, keyword, 1e-15);
}
