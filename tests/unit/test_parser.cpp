// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <gtest/gtest.h>
#include "gtest_output.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/circuit/subcircuit.hpp"
#include "kirimaspice/devices/resistor.hpp"
#include "kirimaspice/devices/capacitor.hpp"
#include "kirimaspice/devices/inductor.hpp"
#include "kirimaspice/devices/voltage_source.hpp"
#include <filesystem>
#include <fstream>
#include <fmt/format.h>

using namespace kirimaspice;

//==============================================================================
// ExpressionEvaluator Tests
//==============================================================================
TEST(ExpressionEvaluator, BasicArithmetic) {
    parser::ExpressionEvaluator eval;

    EXPECT_DOUBLE_EQ(eval.evaluate("2 + 3"), 5.0);
    EXPECT_DOUBLE_EQ(eval.evaluate("10 - 4"), 6.0);
    EXPECT_DOUBLE_EQ(eval.evaluate("5 * 6"), 30.0);
    EXPECT_DOUBLE_EQ(eval.evaluate("20 / 4"), 5.0);
}

TEST(ExpressionEvaluator, ScientificFunctions) {
    parser::ExpressionEvaluator eval;

    EXPECT_NEAR(eval.evaluate("sqrt(16)"), 4.0, 1e-10);
    EXPECT_NEAR(eval.evaluate("pow(2, 3)"), 8.0, 1e-10);
    EXPECT_NEAR(eval.evaluate("exp(0)"), 1.0, 1e-10);
    EXPECT_NEAR(eval.evaluate("log(2.718281828)"), 1.0, 1e-6);
}

TEST(ExpressionEvaluator, VariableSubstitution) {
    parser::ExpressionEvaluator eval;

    eval.set_variable("R_val", 1000.0);
    eval.set_variable("C_val", 1e-6);

    EXPECT_DOUBLE_EQ(eval.evaluate("R_val * 2"), 2000.0);
    EXPECT_DOUBLE_EQ(eval.evaluate("R_val + 500"), 1500.0);
    EXPECT_NEAR(eval.evaluate("R_val * C_val"), 1e-3, 1e-10);
}

TEST(ExpressionEvaluator, Constants) {
    parser::ExpressionEvaluator eval;

    EXPECT_NEAR(eval.evaluate("pi"), 3.14159265, 1e-6);
    EXPECT_NEAR(eval.evaluate("e"), 2.71828183, 1e-6);
}

//==============================================================================
// NetlistParser Tests
//==============================================================================
TEST(NetlistParser, SimpleResistor) {
    std::string netlist = R"(Simple Resistor Circuit
R1 in out 1k
.END
)";

    parser::NetlistParser parser;
    auto circuit = parser.parse_string_legacy(netlist);

    ASSERT_NE(circuit, nullptr);
    EXPECT_EQ(circuit->title(), "Simple Resistor Circuit");
    EXPECT_EQ(circuit->num_nodes(), 3);  // in, out, 0 (GND)
    EXPECT_TRUE(circuit->has_node("in"));
    EXPECT_TRUE(circuit->has_node("out"));
    EXPECT_TRUE(circuit->has_node("0"));  // GND
}

TEST(NetlistParser, RCCircuit) {
    std::string netlist = R"(RC Circuit Test
R1 in out 1k
C1 out 0 1u
Vin in 0 DC 5
.END
)";

    parser::NetlistParser parser;
    auto circuit = parser.parse_string_legacy(netlist);

    ASSERT_NE(circuit, nullptr);
    EXPECT_EQ(circuit->num_nodes(), 3);  // in, out, 0
    EXPECT_EQ(circuit->title(), "RC Circuit Test");
}

TEST(NetlistParser, RLCCircuit) {
    std::string netlist = R"(RLC Circuit Test
R1 in mid 100
L1 mid out 1m
C1 out 0 10n
Vin in 0 5
.END
)";

    parser::NetlistParser parser;
    auto circuit = parser.parse_string_legacy(netlist);

    ASSERT_NE(circuit, nullptr);
    EXPECT_EQ(circuit->num_nodes(), 4);  // in, mid, out, 0
}

TEST(NetlistParser, CurrentSource) {
    std::string netlist = R"(Current Source Test
Idc 0 out DC 1m
R1 out 0 1k
.END
)";

    parser::NetlistParser parser;
    auto circuit = parser.parse_string_legacy(netlist);

    ASSERT_NE(circuit, nullptr);
    EXPECT_EQ(circuit->num_nodes(), 2);  // out, 0
}

TEST(NetlistParser, UnitSuffixes) {
    std::string netlist = R"(Unit Suffix Test
R1 1 0 1k
R2 2 0 1MEG
R3 3 0 100
C1 4 0 1u
C2 5 0 10n
C3 6 0 100p
L1 7 0 1m
L2 8 0 100u
.END
)";

    parser::NetlistParser parser;
    auto circuit = parser.parse_string_legacy(netlist);

    ASSERT_NE(circuit, nullptr);
    EXPECT_EQ(circuit->num_nodes(), 9);  // 1-8, 0
}

TEST(NetlistParser, UnitSuffixesWithTrailingUnits) {
    // Ensure prefixes are applied even when physical units follow (e.g., "10mA", "1kHz").
    std::string netlist = R"(.title Trailing units should not break prefixes
.AC DEC 1 1kHz 10kHz
.STEP param I list 10mA 500uA
R1 1 0 1k
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    // AC start/stop frequencies should respect the 'k' prefix even with 'Hz' suffix
    EXPECT_DOUBLE_EQ(result.config.ac.start_freq, 1e3);
    EXPECT_DOUBLE_EQ(result.config.ac.stop_freq, 1e4);

    ASSERT_EQ(result.config.step_configs.size(), 1);
    const auto& step = result.config.step_configs[0];
    ASSERT_EQ(step.list_values.size(), 2);
    EXPECT_DOUBLE_EQ(step.list_values[0], 10e-3);   // 10 mA
    EXPECT_DOUBLE_EQ(step.list_values[1], 500e-6);  // 500 uA
}

TEST(NetlistParser, CommentHandling) {
    std::string netlist = R"(Comment Test Circuit
* This is a comment line
R1 in out 1k  ; inline comment
* Another comment
C1 out 0 1u
.END
)";

    parser::NetlistParser parser;
    auto circuit = parser.parse_string_legacy(netlist);

    ASSERT_NE(circuit, nullptr);
    EXPECT_EQ(circuit->num_nodes(), 3);  // in, out, 0
}

TEST(NetlistParser, EmptyLines) {
    std::string netlist = R"(Empty Lines Test

R1 in out 1k

C1 out 0 1u

.END
)";

    parser::NetlistParser parser;
    auto circuit = parser.parse_string_legacy(netlist);

    ASSERT_NE(circuit, nullptr);
    EXPECT_EQ(circuit->num_nodes(), 3);
}

TEST(NetlistParser, DCKeyword) {
    std::string netlist = R"(DC Keyword Test
Vin in 0 DC 5
Idc 0 out DC 1m
.END
)";

    parser::NetlistParser parser;
    auto circuit = parser.parse_string_legacy(netlist);

    ASSERT_NE(circuit, nullptr);
    EXPECT_EQ(circuit->num_nodes(), 3);  // in, out, 0
}

TEST(NetlistParser, ScientificNotation) {
    std::string netlist = R"(Scientific Notation Test
R1 1 0 1e3
R2 2 0 1.5e6
C1 3 0 1e-6
C2 4 0 2.2e-12
.END
)";

    parser::NetlistParser parser;
    auto circuit = parser.parse_string_legacy(netlist);

    ASSERT_NE(circuit, nullptr);
    EXPECT_EQ(circuit->num_nodes(), 5);  // 1-4, 0
}

TEST(NetlistParser, ExpressionEvaluation) {
    std::string netlist = R"(Expression Test
R1 in out {1000 * 2}
C1 out 0 {1e-6 / 2}
.END
)";

    parser::NetlistParser parser;
    auto circuit = parser.parse_string_legacy(netlist);

    ASSERT_NE(circuit, nullptr);
    EXPECT_EQ(circuit->num_nodes(), 3);  // in, out, 0
}

TEST(NetlistParser, CaseInsensitivity) {
    std::string netlist = R"(Case Test
r1 in out 1K
C1 OUT 0 1U
VIN In 0 dc 5
.end
)";

    parser::NetlistParser parser;
    auto circuit = parser.parse_string_legacy(netlist);

    ASSERT_NE(circuit, nullptr);
    // Note: node names are case-sensitive, but element types and keywords are not
}

//==============================================================================
// Error Handling Tests
//==============================================================================
TEST(NetlistParser, MissingEndCard) {
    std::string netlist = R"(Missing END
R1 in out 1k
)";

    parser::NetlistParser parser;

    // .END is not needed: the parser reads every line, and .END itself is
    // ignored (REFERENCE_MANUAL, "Directives")
    std::unique_ptr<circuit::CircuitGraph> circuit;
    ASSERT_NO_THROW(circuit = parser.parse_string_legacy(netlist));
    ASSERT_NE(circuit, nullptr);
    auto resistor = std::dynamic_pointer_cast<devices::Resistor>(circuit->get_device("R1"));
    ASSERT_NE(resistor, nullptr);
    EXPECT_DOUBLE_EQ(resistor->resistance(), 1000.0);
}

TEST(NetlistParser, InvalidSyntax) {
    std::string netlist = R"(Invalid Syntax
R1 in
.END
)";

    parser::NetlistParser parser;
    EXPECT_THROW(parser.parse_string_legacy(netlist), parser::ParseError);
}

TEST(NetlistParser, EmptyNetlist) {
    std::string netlist = "";

    parser::NetlistParser parser;
    EXPECT_THROW(parser.parse_string_legacy(netlist), std::exception);
}

//==============================================================================
// Node Management Tests
//==============================================================================
TEST(NetlistParser, NodeIDConsistency) {
    std::string netlist = R"(Node Test
R1 a b 1k
R2 b c 1k
R3 c a 1k
.END
)";

    parser::NetlistParser parser;
    auto circuit = parser.parse_string_legacy(netlist);

    ASSERT_NE(circuit, nullptr);

    // Same node should have same ID
    NodeId id_a1 = circuit->get_node_id("a");
    NodeId id_b = circuit->get_node_id("b");
    NodeId id_c = circuit->get_node_id("c");

    EXPECT_NE(id_a1, id_b);
    EXPECT_NE(id_b, id_c);
    EXPECT_NE(id_c, id_a1);
}

TEST(NetlistParser, GroundNode) {
    std::string netlist = R"(Ground Test
R1 in 0 1k
.END
)";

    parser::NetlistParser parser;
    auto circuit = parser.parse_string_legacy(netlist);

    ASSERT_NE(circuit, nullptr);

    // Ground node should have ID 0
    NodeId gnd_id = circuit->get_node_id("0");
    EXPECT_EQ(gnd_id, NODE_GND);
}

//==============================================================================
// .INCLUDE Tests
//==============================================================================

// Helper function to create a temporary file with content
std::filesystem::path create_temp_file(const std::string& filename, const std::string& content) {
    std::filesystem::path temp_dir = kirimaspice::test::test_output_path("x").parent_path();
    std::filesystem::create_directories(temp_dir);

    std::filesystem::path filepath = temp_dir / filename;
    std::ofstream file(filepath);
    file << content;
    file.close();

    return filepath;
}

// Test 1: Simple include (1 test)
TEST(NetlistParser, IncludeSimple) {
    // Create included file
    auto lib_file = create_temp_file("simple.lib", R"(* Library file
.SUBCKT RESISTOR_DIV in out
R1 in out 1k
R2 out 0 1k
.ENDS
)");

    // Create main netlist that includes the library
    auto main_file = create_temp_file("main_simple.cir",
        fmt::format(R"(Simple include test
.INCLUDE {}
V1 in 0 DC 10
X1 in out RESISTOR_DIV
.dc
.end
)", lib_file.string()));

    parser::NetlistParser parser;
    auto result = parser.parse_file(main_file.string());

    ASSERT_NE(result.circuit, nullptr);

    // Verify that subcircuit from included file was parsed
    const auto& registry = result.circuit->subcircuits();
    EXPECT_TRUE(registry.has_subcircuit("RESISTOR_DIV"));

    // Cleanup
    std::filesystem::remove(lib_file);
    std::filesystem::remove(main_file);
}

// .INC is the short form of .INCLUDE, in any case, as ngspice-47 reads it
// (a netlist that pulls in a resistor with .inc gives the same result as
// with .include). Without it the file was skipped without a message.
TEST(NetlistParser, IncludeShortForm) {
    auto lib_file = create_temp_file("short_form.lib", "R2 out 0 1k\n");
    auto main_file = create_temp_file("main_short_form.cir",
        fmt::format("Short form of include\nV1 in 0 DC 1\nR1 in out 1k\n.inc {}\n.end\n",
                    lib_file.string()));

    parser::NetlistParser parser;
    auto result = parser.parse_file(main_file.string());
    ASSERT_NE(result.circuit, nullptr);
    EXPECT_NO_THROW(result.circuit->get_device("R2"));

    std::filesystem::remove(lib_file);
    std::filesystem::remove(main_file);
}

// Test 2: Nested include (2 tests)
TEST(NetlistParser, IncludeNested2Levels) {
    // Create level 2 file (innermost)
    auto level2 = create_temp_file("level2.lib", R"(* Level 2 library
.SUBCKT INNERMOST n1 n2
R_inner n1 n2 100
.ENDS
)");

    // Create level 1 file (includes level 2)
    auto level1 = create_temp_file("level1.lib",
        fmt::format(R"(* Level 1 library
.INCLUDE {}
.SUBCKT MIDDLE n1 n2
X1 n1 n2 INNERMOST
.ENDS
)", level2.string()));

    // Create main file (includes level 1)
    auto main_file = create_temp_file("main_nested.cir",
        fmt::format(R"(Nested include test
.INCLUDE {}
V1 in 0 DC 5
X1 in out MIDDLE
.dc
.end
)", level1.string()));

    parser::NetlistParser parser;
    auto result = parser.parse_file(main_file.string());

    ASSERT_NE(result.circuit, nullptr);

    const auto& registry = result.circuit->subcircuits();
    EXPECT_TRUE(registry.has_subcircuit("INNERMOST"));
    EXPECT_TRUE(registry.has_subcircuit("MIDDLE"));

    // Cleanup
    std::filesystem::remove(level2);
    std::filesystem::remove(level1);
    std::filesystem::remove(main_file);
}

TEST(NetlistParser, IncludeNested3Levels) {
    // Create level 3 file
    auto level3 = create_temp_file("level3.lib", R"(.SUBCKT LEAF n1 n2
C1 n1 n2 1u
.ENDS
)");

    // Create level 2 file
    auto level2 = create_temp_file("level2b.lib",
        fmt::format(R"(.INCLUDE {}
.SUBCKT BRANCH n1 n2
X1 n1 n2 LEAF
.ENDS
)", level3.string()));

    // Create level 1 file
    auto level1 = create_temp_file("level1b.lib",
        fmt::format(R"(.INCLUDE {}
.SUBCKT TRUNK n1 n2
X1 n1 n2 BRANCH
.ENDS
)", level2.string()));

    // Create main file
    auto main_file = create_temp_file("main_nested3.cir",
        fmt::format(R"(3-level nested include test
.INCLUDE {}
V1 in 0 DC 1
X1 in out TRUNK
.dc
.end
)", level1.string()));

    parser::NetlistParser parser;
    auto result = parser.parse_file(main_file.string());

    ASSERT_NE(result.circuit, nullptr);

    const auto& registry = result.circuit->subcircuits();
    EXPECT_TRUE(registry.has_subcircuit("LEAF"));
    EXPECT_TRUE(registry.has_subcircuit("BRANCH"));
    EXPECT_TRUE(registry.has_subcircuit("TRUNK"));

    // Cleanup
    std::filesystem::remove(level3);
    std::filesystem::remove(level2);
    std::filesystem::remove(level1);
    std::filesystem::remove(main_file);
}

// Test 3: Relative path (1 test)
TEST(NetlistParser, IncludeRelativePath) {
    std::filesystem::path temp_dir = kirimaspice::test::test_output_path("x").parent_path();
    std::filesystem::path models_dir = temp_dir / "models";
    std::filesystem::create_directories(models_dir);

    // Create library in subdirectory
    auto lib_file = models_dir / "passive.lib";
    std::ofstream lib(lib_file);
    lib << R"(.SUBCKT RC_FILTER in out
R1 in out 1k
C1 out 0 1n
.ENDS
)";
    lib.close();

    // Create main file with relative path
    auto main_file = temp_dir / "main_relative.cir";
    std::ofstream main(main_file);
    main << "Relative path test\n";         // Title line (first line)
    main << ".INCLUDE models/passive.lib\n";
    main << "V1 in 0 DC 0 AC 1\n";          // AC source requires DC value
    main << "X1 in out RC_FILTER\n";
    main << ".ac dec 10 1 1k\n";
    main << ".end\n";
    main.close();

    parser::NetlistParser parser;
    auto result = parser.parse_file(main_file.string());

    ASSERT_NE(result.circuit, nullptr);

    const auto& registry = result.circuit->subcircuits();
    EXPECT_TRUE(registry.has_subcircuit("RC_FILTER"));

    // Cleanup
    std::filesystem::remove(lib_file);
    std::filesystem::remove(main_file);
    std::filesystem::remove(models_dir);
}

// Test 4: Absolute path (1 test)
TEST(NetlistParser, IncludeAbsolutePath) {
    std::filesystem::path temp_dir = kirimaspice::test::test_output_path("x").parent_path();
    std::filesystem::create_directories(temp_dir);

    // Create library with absolute path
    auto lib_file = temp_dir / "absolute.lib";
    std::ofstream lib(lib_file);
    lib << R"(.SUBCKT AMP in out
V1 in 0 DC 1
R1 out 0 10k
.ENDS
)";
    lib.close();

    // Create main file using absolute path
    auto main_file = temp_dir / "main_absolute.cir";
    std::ofstream main(main_file);
    main << "Absolute path test\n";         // Title line (first line)
    main << ".INCLUDE " << lib_file.string() << "\n";
    main << "X1 in out AMP\n";
    main << ".dc\n";
    main << ".end\n";
    main.close();

    parser::NetlistParser parser;
    auto result = parser.parse_file(main_file.string());

    ASSERT_NE(result.circuit, nullptr);

    const auto& registry = result.circuit->subcircuits();
    EXPECT_TRUE(registry.has_subcircuit("AMP"));

    // Cleanup
    std::filesystem::remove(lib_file);
    std::filesystem::remove(main_file);
}

// Test 5: Error - File not found (1 test)
TEST(NetlistParser, IncludeFileNotFound) {
    auto main_file = create_temp_file("main_notfound.cir", R"(File not found test
.INCLUDE /nonexistent/path/to/file.lib
V1 in 0 DC 1
.dc
.end
)");

    parser::NetlistParser parser;

    EXPECT_THROW({
        auto result = parser.parse_file(main_file.string());
    }, parser::ParseError);

    std::filesystem::remove(main_file);
}

// Test 6: Error - Circular include (1 test)
TEST(NetlistParser, IncludeCircular) {
    std::filesystem::path temp_dir = kirimaspice::test::test_output_path("x").parent_path();
    std::filesystem::create_directories(temp_dir);

    auto file_a = temp_dir / "circular_a.lib";
    auto file_b = temp_dir / "circular_b.lib";

    // Create file A that includes B
    std::ofstream a(file_a);
    a << ".INCLUDE " << file_b.string() << "\n";
    a << ".SUBCKT CIRC_A n1 n2\n";
    a << "R1 n1 n2 1k\n";
    a << ".ENDS\n";
    a.close();

    // Create file B that includes A (circular!)
    std::ofstream b(file_b);
    b << ".INCLUDE " << file_a.string() << "\n";
    b << ".SUBCKT CIRC_B n1 n2\n";
    b << "C1 n1 n2 1u\n";
    b << ".ENDS\n";
    b.close();

    // Main file
    auto main_file = temp_dir / "main_circular.cir";
    std::ofstream main(main_file);
    main << "Circular test\n";         // Title line (first line)
    main << ".INCLUDE " << file_a.string() << "\n";
    main << "V1 in 0 DC 1\n";
    main << ".dc\n";
    main << ".end\n";
    main.close();

    parser::NetlistParser parser;

    EXPECT_THROW({
        auto result = parser.parse_file(main_file.string());
    }, parser::ParseError);

    // Cleanup
    std::filesystem::remove(file_a);
    std::filesystem::remove(file_b);
    std::filesystem::remove(main_file);
}

// Test 7: Error - Depth limit exceeded (1 test)
TEST(NetlistParser, IncludeDepthLimit) {
    std::filesystem::path temp_dir = kirimaspice::test::test_output_path("x").parent_path();
    std::filesystem::create_directories(temp_dir);

    // Create 12 levels of includes (exceeds limit of 10)
    std::vector<std::filesystem::path> files;

    // First, create all file paths
    for (int i = 0; i <= 11; ++i) {
        files.push_back(temp_dir / fmt::format("depth{}.lib", i));
    }

    // Then create the files with correct include references
    for (int i = 0; i <= 11; ++i) {
        std::ofstream f(files[i]);
        if (i < 11) {
            f << ".INCLUDE " << files[i + 1].string() << "\n";
        }
        f << fmt::format(".SUBCKT DEPTH{} n1 n2\n", i);
        f << "R1 n1 n2 1k\n";
        f << ".ENDS\n";
        f.close();
    }

    // Main file includes depth0.lib (which triggers 12-level chain)
    auto main_file = temp_dir / "main_depth.cir";
    std::ofstream main(main_file);
    main << "Depth limit test\n";         // Title line (first line)
    main << ".INCLUDE " << files[0].string() << "\n";
    main << "V1 in 0 DC 1\n";
    main << ".dc\n";
    main << ".end\n";
    main.close();

    parser::NetlistParser parser;

    EXPECT_THROW({
        auto result = parser.parse_file(main_file.string());
    }, std::runtime_error);

    // Cleanup
    for (const auto& file : files) {
        std::filesystem::remove(file);
    }
    std::filesystem::remove(main_file);
}

// ===========================================================================
// .PARAM/.FUNC Global Parameters Tests
// ===========================================================================

// Test 1: .PARAM with literal values
TEST(NetlistParser, ParamLiteralValues) {
    std::string netlist = R"(* .PARAM literal values
.PARAM Vcc=5 R_load=1k C_filter=10u
V1 in 0 DC 5
R1 in out 1k
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);

    // Check global parameters
    EXPECT_EQ(result.config.global_params.size(), 3);
    EXPECT_DOUBLE_EQ(result.config.global_params["Vcc"], 5.0);
    EXPECT_DOUBLE_EQ(result.config.global_params["R_load"], 1000.0);
    EXPECT_DOUBLE_EQ(result.config.global_params["C_filter"], 10e-6);
}

// Test 2: .PARAM with expressions
TEST(NetlistParser, ParamExpressions) {
    std::string netlist = R"(* .PARAM expressions
.PARAM Vcc=5
.PARAM Vbias={Vcc/2}
.PARAM tau={0.01}
V1 in 0 DC 5
R1 in out 1k
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);

    // Check parameters
    EXPECT_EQ(result.config.global_params.size(), 3);
    EXPECT_DOUBLE_EQ(result.config.global_params["Vcc"], 5.0);
    EXPECT_DOUBLE_EQ(result.config.global_params["Vbias"], 2.5);  // Vcc/2
    EXPECT_DOUBLE_EQ(result.config.global_params["tau"], 0.01);
}

// Test 3: .PARAM multiple parameters in one line
TEST(NetlistParser, ParamMultipleInLine) {
    std::string netlist = R"(* .PARAM multiple in line
.PARAM Vdd=3.3 Vss=0 Vref=1.2
V1 in 0 DC 3.3
R1 in out 1k
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);

    // Check all parameters
    EXPECT_EQ(result.config.global_params.size(), 3);
    EXPECT_DOUBLE_EQ(result.config.global_params["Vdd"], 3.3);
    EXPECT_DOUBLE_EQ(result.config.global_params["Vss"], 0.0);
    EXPECT_DOUBLE_EQ(result.config.global_params["Vref"], 1.2);
}

// Test 4: .FUNC function definition
TEST(NetlistParser, FuncDefinition) {
    std::string netlist = R"(* .FUNC definition
.FUNC RC(r, c) {r*c}
.FUNC parallel(r1, r2) {(r1*r2)/(r1+r2)}
V1 in 0 DC 5
R1 in out 1k
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);

    // Check functions are stored
    EXPECT_EQ(result.config.global_funcs.size(), 2);
    EXPECT_TRUE(result.config.global_funcs.find("RC") != result.config.global_funcs.end());
    EXPECT_TRUE(result.config.global_funcs.find("parallel") != result.config.global_funcs.end());

    // Check function data format: "args|expression"
    std::string rc_data = result.config.global_funcs["RC"];
    EXPECT_NE(rc_data.find("r, c"), std::string::npos);
    EXPECT_NE(rc_data.find("r*c"), std::string::npos);
}

// Test 4b: .FUNC with .PARAM - Function calls in parameter expressions
TEST(NetlistParser, FuncWithParamCalls) {
    std::string netlist = R"(* .FUNC with .PARAM integration
.FUNC RC(r, c) {r*c}
.FUNC parallel(r1, r2) {(r1*r2)/(r1+r2)}
.PARAM R1=1000
.PARAM C1=1e-6
.PARAM tau={RC(R1, C1)}
.PARAM Rp={parallel(1000, 2000)}
V1 in 0 DC 5
R1 in out 1k
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);

    // Check functions are stored
    EXPECT_EQ(result.config.global_funcs.size(), 2);

    // Check parameters computed using functions
    EXPECT_EQ(result.config.global_params.size(), 4);
    EXPECT_DOUBLE_EQ(result.config.global_params["R1"], 1000.0);
    EXPECT_DOUBLE_EQ(result.config.global_params["C1"], 1e-6);

    // tau = RC(1000, 1e-6) = 1000 * 1e-6 = 1e-3
    EXPECT_NEAR(result.config.global_params["tau"], 1e-3, 1e-9);

    // Rp = parallel(1000, 2000) = (1000*2000)/(1000+2000) = 2000000/3000 = 666.666...
    EXPECT_NEAR(result.config.global_params["Rp"], 2000000.0/3000.0, 1e-6);
}

// Test 4c: .FUNC with single argument
TEST(NetlistParser, FuncSingleArg) {
    std::string netlist = R"(* .FUNC with single argument
.FUNC square(x) {x*x}
.PARAM val=5
.PARAM result={square(val)}
V1 in 0 DC 5
R1 in out 1k
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);

    // Check function is stored
    EXPECT_EQ(result.config.global_funcs.size(), 1);

    // Check parameter computed using function
    EXPECT_EQ(result.config.global_params.size(), 2);
    EXPECT_DOUBLE_EQ(result.config.global_params["val"], 5.0);
    EXPECT_DOUBLE_EQ(result.config.global_params["result"], 25.0);  // square(5) = 25
}

// Test 4d: .FUNC with math functions
TEST(NetlistParser, FuncWithMathFunctions) {
    std::string netlist = R"(* .FUNC with built-in math functions
.FUNC hypotenuse(a, b) {sqrt(a*a + b*b)}
.PARAM x=3
.PARAM y=4
.PARAM h={hypotenuse(x, y)}
V1 in 0 DC 5
R1 in out 1k
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);

    // Check parameter computed using function with math
    EXPECT_EQ(result.config.global_params.size(), 3);
    EXPECT_DOUBLE_EQ(result.config.global_params["x"], 3.0);
    EXPECT_DOUBLE_EQ(result.config.global_params["y"], 4.0);
    EXPECT_NEAR(result.config.global_params["h"], 5.0, 1e-9);  // hypotenuse(3, 4) = 5
}

// Test 5: .PARAM with dependent parameters
TEST(NetlistParser, ParamDependent) {
    std::string netlist = R"(* .PARAM dependent
.PARAM Ra=1k
.PARAM Rb=2k
.PARAM Rtotal={Ra+Rb}
.PARAM Rparallel={(Ra*Rb)/(Ra+Rb)}
V1 in 0 DC 5
R1 in out 1k
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);

    // Check parameters
    EXPECT_EQ(result.config.global_params.size(), 4);
    EXPECT_DOUBLE_EQ(result.config.global_params["Ra"], 1000.0);
    EXPECT_DOUBLE_EQ(result.config.global_params["Rb"], 2000.0);
    EXPECT_DOUBLE_EQ(result.config.global_params["Rtotal"], 3000.0);  // Ra+Rb
    EXPECT_NEAR(result.config.global_params["Rparallel"], 666.666, 1.0);  // (1k*2k)/(1k+2k)
}

// Test 6: .PARAM with scientific notation
TEST(NetlistParser, ParamScientific) {
    std::string netlist = R"(* .PARAM scientific
.PARAM freq=1e6
.PARAM cap=1e-12
.PARAM omega={2*3.14159265359*freq}
V1 in 0 DC 5
R1 in out 1k
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);

    // Check parameters
    EXPECT_DOUBLE_EQ(result.config.global_params["freq"], 1e6);
    EXPECT_DOUBLE_EQ(result.config.global_params["cap"], 1e-12);
    EXPECT_NEAR(result.config.global_params["omega"], 6.28318530718e6, 1e3);  // 2*pi*1MHz
}

// Test 7: .PARAM expansion in device values (resistor)
TEST(NetlistParser, ParamExpansionResistor) {
    std::string netlist = R"(* .PARAM expansion in resistor value
.PARAM R_value=1k
.PARAM R_double={R_value*2}
V1 in 0 DC 5
R1 in out {R_value}
R2 out 0 {R_double}
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);

    // Check parameters
    EXPECT_DOUBLE_EQ(result.config.global_params["R_value"], 1000.0);
    EXPECT_DOUBLE_EQ(result.config.global_params["R_double"], 2000.0);

    // Check circuit has correct number of devices
    EXPECT_EQ(result.circuit->num_devices(), 3);  // V1, R1, R2

    // Get resistor devices and check values
    auto devices = result.circuit->get_devices();

    // Find R1 and R2
    bool found_r1 = false, found_r2 = false;
    for (const auto& dev : devices) {
        if (dev->name() == "R1") {
            found_r1 = true;
            // Check R1 value is 1000 (R_value)
            auto resistor = std::dynamic_pointer_cast<devices::Resistor>(dev);
            ASSERT_NE(resistor, nullptr);
            EXPECT_DOUBLE_EQ(resistor->resistance(), 1000.0);
        } else if (dev->name() == "R2") {
            found_r2 = true;
            // Check R2 value is 2000 (R_double)
            auto resistor = std::dynamic_pointer_cast<devices::Resistor>(dev);
            ASSERT_NE(resistor, nullptr);
            EXPECT_DOUBLE_EQ(resistor->resistance(), 2000.0);
        }
    }

    EXPECT_TRUE(found_r1);
    EXPECT_TRUE(found_r2);
}

// Test 8: .PARAM expansion in device values (voltage source)
TEST(NetlistParser, ParamExpansionVoltageSource) {
    std::string netlist = R"(* .PARAM expansion in voltage source
.PARAM Vcc=5.0
.PARAM Vbias={Vcc/2}
V1 vcc 0 DC {Vcc}
V2 vbias 0 DC {Vbias}
R1 vcc 0 1k
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);

    // Check parameters
    EXPECT_DOUBLE_EQ(result.config.global_params["Vcc"], 5.0);
    EXPECT_DOUBLE_EQ(result.config.global_params["Vbias"], 2.5);

    // Get voltage source devices
    auto devices = result.circuit->get_devices();

    bool found_v1 = false, found_v2 = false;
    for (const auto& dev : devices) {
        if (dev->name() == "V1") {
            found_v1 = true;
            auto vsource = std::dynamic_pointer_cast<devices::VoltageSource>(dev);
            ASSERT_NE(vsource, nullptr);
            EXPECT_DOUBLE_EQ(vsource->dc_value(), 5.0);  // Vcc
        } else if (dev->name() == "V2") {
            found_v2 = true;
            auto vsource = std::dynamic_pointer_cast<devices::VoltageSource>(dev);
            ASSERT_NE(vsource, nullptr);
            EXPECT_DOUBLE_EQ(vsource->dc_value(), 2.5);  // Vbias
        }
    }

    EXPECT_TRUE(found_v1);
    EXPECT_TRUE(found_v2);
}

// Test 9: .PARAM expansion with expressions
TEST(NetlistParser, ParamExpansionExpressions) {
    std::string netlist = R"(* .PARAM expansion with complex expressions
.PARAM freq=1e6
.PARAM C_base=1e-12
.PARAM L_base=1e-6
.PARAM R_base=1000
V1 in 0 DC 1
R1 in n1 {R_base*2}
C1 n1 0 {C_base/2}
L1 in n2 {L_base*3}
R2 n2 0 {R_base}
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);

    // Get devices
    auto devices = result.circuit->get_devices();

    for (const auto& dev : devices) {
        if (dev->name() == "R1") {
            auto resistor = std::dynamic_pointer_cast<devices::Resistor>(dev);
            ASSERT_NE(resistor, nullptr);
            EXPECT_DOUBLE_EQ(resistor->resistance(), 2000.0);  // R_base*2
        } else if (dev->name() == "C1") {
            auto capacitor = std::dynamic_pointer_cast<devices::Capacitor>(dev);
            ASSERT_NE(capacitor, nullptr);
            EXPECT_DOUBLE_EQ(capacitor->capacitance(), 0.5e-12);  // C_base/2
        } else if (dev->name() == "L1") {
            auto inductor = std::dynamic_pointer_cast<devices::Inductor>(dev);
            ASSERT_NE(inductor, nullptr);
            EXPECT_DOUBLE_EQ(inductor->inductance(), 3e-6);  // L_base*3
        } else if (dev->name() == "R2") {
            auto resistor = std::dynamic_pointer_cast<devices::Resistor>(dev);
            ASSERT_NE(resistor, nullptr);
            EXPECT_DOUBLE_EQ(resistor->resistance(), 1000.0);  // R_base
        }
    }
}

//==============================================================================
// Conditional Directives Tests
//==============================================================================

// Note: .IF/.ELIF/.ELSE/.ENDIF preprocessing is implemented but not yet integrated
// into the main parser. These tests verify the preprocessing logic.

// Test: Basic .IF/.ENDIF with true condition
TEST(ConditionalDirectives, BasicIfTrue) {
    std::string netlist = R"(Test Circuit
.PARAM USE_R1=1
.IF USE_R1
R1 in out 1k
.ENDIF
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist, {{"USE_R1", 1.0}});

    ASSERT_NE(result.circuit, nullptr);
    // Note: Conditional preprocessing not yet integrated
    // This test documents the expected behavior
}

// Test: Basic .IF/.ENDIF with false condition
TEST(ConditionalDirectives, BasicIfFalse) {
    std::string netlist = R"(Test Circuit
.PARAM USE_R1=0
.IF USE_R1
R1 in out 1k
.ENDIF
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist, {{"USE_R1", 0.0}});

    ASSERT_NE(result.circuit, nullptr);
    // Note: Conditional preprocessing not yet integrated
    // This test documents the expected behavior
}

// Test: .IF/.ELSE/.ENDIF
TEST(ConditionalDirectives, IfElse) {
    std::string netlist = R"(Test Circuit
.PARAM FAST_MODE=1
.IF FAST_MODE
R1 in out 100
.ELSE
R1 in out 1k
.ENDIF
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist, {{"FAST_MODE", 1.0}});

    ASSERT_NE(result.circuit, nullptr);
    // Note: Conditional preprocessing not yet integrated
}

// Test: .IF/.ELIF/.ELSE/.ENDIF
TEST(ConditionalDirectives, IfElifElse) {
    std::string netlist = R"(Test Circuit
.PARAM MODE=2
.IF MODE==2
R1 in out 500
.ELIF MODE==1
R1 in out 100
.ELSE
R1 in out 1k
.ENDIF
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist, {{"MODE", 2.0}});

    ASSERT_NE(result.circuit, nullptr);
    // Note: Conditional preprocessing not yet integrated
}

//==============================================================================
// .LIB Section Selection Tests
//==============================================================================

TEST(LibSectionSelection, BasicSectionSelection) {
    namespace fs = std::filesystem;

    // Create temporary library file with multiple sections
    fs::path temp_dir = kirimaspice::test::test_output_path("x").parent_path();
    fs::path lib_file = temp_dir / "test_lib.lib";

    {
        std::ofstream lib(lib_file);
        lib << ".LIB typical\n";
        lib << "R_typical in out 1k\n";
        lib << ".ENDL\n";
        lib << "\n";
        lib << ".LIB fast\n";
        lib << "R_fast in out 500\n";
        lib << ".ENDL\n";
        lib << "\n";
        lib << ".LIB slow\n";
        lib << "R_slow in out 2k\n";
        lib << ".ENDL\n";
    }

    // Test selecting 'typical' section
    std::string netlist = fmt::format(R"(Test Circuit
V1 in 0 DC 5
.LIB {} typical
.END
)", lib_file.string());

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);
    auto devices = result.circuit->get_devices();

    // Should have V1 and R_typical (not R_fast or R_slow)
    EXPECT_EQ(devices.size(), 2);

    bool found_r_typical = false;
    for (const auto& dev : devices) {
        if (dev->name() == "R_typical") {
            found_r_typical = true;
            EXPECT_EQ(dev->type(), kirimaspice::DeviceType::RESISTOR);
        }
    }
    EXPECT_TRUE(found_r_typical);

    // Cleanup
    fs::remove(lib_file);
}

TEST(LibSectionSelection, WithoutSectionIncludesEntireFile) {
    namespace fs = std::filesystem;

    // Create temporary library file
    fs::path temp_dir = kirimaspice::test::test_output_path("x").parent_path();
    fs::path lib_file = temp_dir / "test_lib2.lib";

    {
        std::ofstream lib(lib_file);
        lib << "R1 in out 1k\n";
        lib << "C1 out 0 1u\n";
    }

    // Test without section - should include entire file
    std::string netlist = fmt::format(R"(Test Circuit
V1 in 0 DC 5
.LIB {}
.END
)", lib_file.string());

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);
    auto devices = result.circuit->get_devices();

    // Should have V1, R1, and C1
    EXPECT_EQ(devices.size(), 3);

    // Cleanup
    fs::remove(lib_file);
}

TEST(LibSectionSelection, SectionNotFoundThrows) {
    namespace fs = std::filesystem;

    // Create temporary library file
    fs::path temp_dir = kirimaspice::test::test_output_path("x").parent_path();
    fs::path lib_file = temp_dir / "test_lib3.lib";

    {
        std::ofstream lib(lib_file);
        lib << ".LIB typical\n";
        lib << "R1 in out 1k\n";
        lib << ".ENDL\n";
    }

    // Test selecting non-existent section
    std::string netlist = fmt::format(R"(Test Circuit
.LIB {} fast
.END
)", lib_file.string());

    parser::NetlistParser p;
    EXPECT_THROW(p.parse_string(netlist), parser::ParseError);

    // Cleanup
    fs::remove(lib_file);
}

TEST(LibSectionSelection, NestedLibraryFiles) {
    namespace fs = std::filesystem;

    fs::path temp_dir = kirimaspice::test::test_output_path("x").parent_path();
    fs::path lib1 = temp_dir / "lib1.lib";
    fs::path lib2 = temp_dir / "lib2.lib";

    // Create lib2 (inner library)
    {
        std::ofstream lib(lib2);
        lib << ".LIB inner\n";
        lib << "C1 out 0 1u\n";
        lib << ".ENDL\n";
    }

    // Create lib1 (outer library)
    {
        std::ofstream lib(lib1);
        lib << ".LIB outer\n";
        lib << "R1 in out 1k\n";
        lib << fmt::format(".LIB {} inner\n", lib2.string());
        lib << ".ENDL\n";
    }

    // Test nested library loading
    std::string netlist = fmt::format(R"(Test Circuit
V1 in 0 DC 5
.LIB {} outer
.END
)", lib1.string());

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);
    auto devices = result.circuit->get_devices();

    // Should have V1, R1, and C1
    EXPECT_EQ(devices.size(), 3);

    // Cleanup
    fs::remove(lib1);
    fs::remove(lib2);
}

TEST(LibSectionSelection, CaseInsensitiveSectionName) {
    namespace fs = std::filesystem;

    fs::path temp_dir = kirimaspice::test::test_output_path("x").parent_path();
    fs::path lib_file = temp_dir / "test_lib4.lib";

    {
        std::ofstream lib(lib_file);
        lib << ".LIB TyPiCaL\n";
        lib << "R1 in out 1k\n";
        lib << ".ENDL\n";
    }

    // Test with different case
    std::string netlist = fmt::format(R"(Test Circuit
V1 in 0 DC 5
.LIB {} typical
.END
)", lib_file.string());

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);
    auto devices = result.circuit->get_devices();
    EXPECT_EQ(devices.size(), 2);  // V1 and R1

    // Cleanup
    fs::remove(lib_file);
}
