// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <gtest/gtest.h>
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/circuit/circuit_graph.hpp"

using namespace kirimaspice;

//==============================================================================
// .CONTROL/.ENDC Tests
//==============================================================================

TEST(ControlBlock, BasicControlBlock) {
    std::string netlist = R"(Basic Control Block Test
V1 in 0 DC 5
R1 in out 1k
.CONTROL
dc V1 0 10 1
print v(out)
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_NE(result.circuit, nullptr);
    ASSERT_TRUE(result.config.control_block.has_value());

    const auto& block = result.config.control_block.value();
    EXPECT_TRUE(block.enabled);
    EXPECT_EQ(block.commands.size(), 2);
    EXPECT_EQ(block.commands[0].raw_command, "dc V1 0 10 1");
    EXPECT_EQ(block.commands[1].raw_command, "print v(out)");
}

TEST(ControlBlock, MultipleCommands) {
    std::string netlist = R"(Multiple Commands Test
V1 in 0 DC 5
R1 in out 1k
.CONTROL
dc V1 0 10 1
ac dec 10 1 1meg
tran 1n 100n
print v(out)
echo "Analysis complete"
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.control_block.has_value());
    const auto& block = result.config.control_block.value();
    EXPECT_EQ(block.commands.size(), 5);
}

TEST(ControlBlock, EmptyControlBlock) {
    std::string netlist = R"(Empty Control Block Test
V1 in 0 DC 5
.CONTROL
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.control_block.has_value());
    const auto& block = result.config.control_block.value();
    EXPECT_TRUE(block.enabled);
    EXPECT_EQ(block.commands.size(), 0);
}

TEST(ControlBlock, NestedControlBlocks) {
    std::string netlist = R"(Nested Control Blocks Test
V1 in 0 DC 5
.CONTROL
dc V1 0 10 1
.CONTROL
ac dec 10 1 1meg
.ENDC
.ENDC
.END
)";

    parser::NetlistParser parser;
    EXPECT_THROW(parser.parse_string(netlist), parser::ParseError);
}

TEST(ControlBlock, MultipleControlBlocks) {
    std::string netlist = R"(Multiple Control Blocks Test
V1 in 0 DC 5
.CONTROL
dc V1 0 10 1
.ENDC
.CONTROL
ac dec 10 1 1meg
.ENDC
.END
)";

    parser::NetlistParser parser;
    EXPECT_THROW(parser.parse_string(netlist), parser::ParseError);
}

TEST(ControlBlock, UnclosedControlBlock) {
    std::string netlist = R"(Unclosed Control Block Test
V1 in 0 DC 5
.CONTROL
dc V1 0 10 1
print v(out)
.END
)";

    parser::NetlistParser parser;
    EXPECT_THROW(parser.parse_string(netlist), parser::ParseError);
}

TEST(ControlBlock, EndcWithoutControl) {
    std::string netlist = R"(ENDC Without CONTROL Test
V1 in 0 DC 5
.ENDC
.END
)";

    parser::NetlistParser parser;
    EXPECT_THROW(parser.parse_string(netlist), parser::ParseError);
}

TEST(ControlBlock, NoControlBlock) {
    std::string netlist = R"(No Control Block Test
V1 in 0 DC 5
R1 in out 1k
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    EXPECT_FALSE(result.config.control_block.has_value());
}

//==============================================================================
// .CONTROL/.ENDC Command Parser Tests
//==============================================================================

TEST(ControlBlockParser, DcCommand) {
    std::string netlist = R"(DC Command Test
V1 in 0 DC 5
.CONTROL
dc V1 0 10 1
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.control_block.has_value());
    const auto& block = result.config.control_block.value();
    ASSERT_EQ(block.commands.size(), 1);

    const auto& cmd = block.commands[0];
    EXPECT_EQ(cmd.type, ControlCommandType::DC);
    ASSERT_EQ(cmd.args.size(), 4);
    EXPECT_EQ(cmd.args[0], "V1");
    EXPECT_EQ(cmd.args[1], "0");
    EXPECT_EQ(cmd.args[2], "10");
    EXPECT_EQ(cmd.args[3], "1");
}

TEST(ControlBlockParser, AcCommand) {
    std::string netlist = R"(AC Command Test
V1 in 0 DC 0 AC 1
.CONTROL
ac dec 10 1 1meg
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.control_block.has_value());
    const auto& cmd = result.config.control_block->commands[0];
    EXPECT_EQ(cmd.type, ControlCommandType::AC);
    ASSERT_EQ(cmd.args.size(), 4);
    EXPECT_EQ(cmd.args[0], "dec");
    EXPECT_EQ(cmd.args[1], "10");
    EXPECT_EQ(cmd.args[2], "1");
    EXPECT_EQ(cmd.args[3], "1meg");
}

TEST(ControlBlockParser, TranCommand) {
    std::string netlist = R"(TRAN Command Test
V1 in 0 DC 5
.CONTROL
tran 1n 100n
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.control_block.has_value());
    const auto& cmd = result.config.control_block->commands[0];
    EXPECT_EQ(cmd.type, ControlCommandType::TRAN);
    ASSERT_EQ(cmd.args.size(), 2);
    EXPECT_EQ(cmd.args[0], "1n");
    EXPECT_EQ(cmd.args[1], "100n");
}

TEST(ControlBlockParser, PrintCommand) {
    std::string netlist = R"(PRINT Command Test
V1 in 0 DC 5
R1 in out 1k
.CONTROL
print v(in) v(out) i(V1)
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.control_block.has_value());
    const auto& cmd = result.config.control_block->commands[0];
    EXPECT_EQ(cmd.type, ControlCommandType::PRINT);
    ASSERT_EQ(cmd.args.size(), 3);
    EXPECT_EQ(cmd.args[0], "v(in)");
    EXPECT_EQ(cmd.args[1], "v(out)");
    EXPECT_EQ(cmd.args[2], "i(V1)");
}

TEST(ControlBlockParser, EchoCommand) {
    std::string netlist = R"(ECHO Command Test
V1 in 0 DC 5
.CONTROL
echo Simulation complete
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.control_block.has_value());
    const auto& cmd = result.config.control_block->commands[0];
    EXPECT_EQ(cmd.type, ControlCommandType::ECHO);
    ASSERT_EQ(cmd.args.size(), 1);
    EXPECT_EQ(cmd.args[0], "Simulation complete");
}

TEST(ControlBlockParser, LetCommand) {
    std::string netlist = R"(LET Command Test
V1 in 0 DC 5
.CONTROL
let x = 5
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.control_block.has_value());
    const auto& cmd = result.config.control_block->commands[0];
    EXPECT_EQ(cmd.type, ControlCommandType::LET);
    ASSERT_EQ(cmd.args.size(), 3);
    EXPECT_EQ(cmd.args[0], "x");
    EXPECT_EQ(cmd.args[1], "=");
    EXPECT_EQ(cmd.args[2], "5");
}

TEST(ControlBlockParser, MeasCommand) {
    std::string netlist = R"(MEAS Command Test
V1 in 0 DC 5
.CONTROL
meas tran vmax max v(out)
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.control_block.has_value());
    const auto& cmd = result.config.control_block->commands[0];
    EXPECT_EQ(cmd.type, ControlCommandType::MEAS);
    ASSERT_EQ(cmd.args.size(), 4);
    EXPECT_EQ(cmd.args[0], "tran");
    EXPECT_EQ(cmd.args[1], "vmax");
    EXPECT_EQ(cmd.args[2], "max");
    EXPECT_EQ(cmd.args[3], "v(out)");
}

TEST(ControlBlockParser, CaseInsensitiveCommands) {
    std::string netlist = R"(Case Insensitive Test
V1 in 0 DC 5
.CONTROL
DC V1 0 10 1
Ac DEC 10 1 1meg
TRAN 1n 100n
Print v(out)
Echo Done
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.control_block.has_value());
    const auto& commands = result.config.control_block->commands;
    EXPECT_EQ(commands.size(), 5);
    EXPECT_EQ(commands[0].type, ControlCommandType::DC);
    EXPECT_EQ(commands[1].type, ControlCommandType::AC);
    EXPECT_EQ(commands[2].type, ControlCommandType::TRAN);
    EXPECT_EQ(commands[3].type, ControlCommandType::PRINT);
    EXPECT_EQ(commands[4].type, ControlCommandType::ECHO);
}

TEST(ControlBlockParser, MixedCommands) {
    std::string netlist = R"(Mixed Commands Test
V1 in 0 DC 5
R1 in out 1k
.CONTROL
dc V1 0 10 1
print v(out)
let vmax = 10
tran 1n 100n
meas tran vpeak max v(out)
echo Analysis complete
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.control_block.has_value());
    const auto& commands = result.config.control_block->commands;
    EXPECT_EQ(commands.size(), 6);
    EXPECT_EQ(commands[0].type, ControlCommandType::DC);
    EXPECT_EQ(commands[1].type, ControlCommandType::PRINT);
    EXPECT_EQ(commands[2].type, ControlCommandType::LET);
    EXPECT_EQ(commands[3].type, ControlCommandType::TRAN);
    EXPECT_EQ(commands[4].type, ControlCommandType::MEAS);
    EXPECT_EQ(commands[5].type, ControlCommandType::ECHO);
}

//==============================================================================
// .CONTROL/.ENDC Command Execution Tests
//==============================================================================

TEST(ControlBlockExecution, EchoCommand) {
    std::string netlist = R"(ECHO Command Execution Test
V1 in 0 DC 5
.CONTROL
echo Test message
.ENDC
.END
)";

    // Capture log output by parsing (execution happens during parse)
    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.control_block.has_value());
    const auto& cmd = result.config.control_block->commands[0];
    EXPECT_EQ(cmd.type, ControlCommandType::ECHO);
    EXPECT_EQ(cmd.args[0], "Test message");
}

TEST(ControlBlockExecution, LetCommandSimple) {
    std::string netlist = R"(LET Command Execution Test
V1 in 0 DC 5
.CONTROL
let x = 10
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.control_block.has_value());
    const auto& block = result.config.control_block.value();

    // Check that variable was stored
    ASSERT_TRUE(block.variables.count("x") > 0);
    EXPECT_DOUBLE_EQ(block.variables.at("x"), 10.0);
}

TEST(ControlBlockExecution, LetCommandExpression) {
    std::string netlist = R"(LET Expression Test
V1 in 0 DC 5
.CONTROL
let x = 5 + 3
let y = x * 2
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.control_block.has_value());
    const auto& block = result.config.control_block.value();

    // Check both variables
    ASSERT_TRUE(block.variables.count("x") > 0);
    ASSERT_TRUE(block.variables.count("y") > 0);
    EXPECT_DOUBLE_EQ(block.variables.at("x"), 8.0);
    EXPECT_DOUBLE_EQ(block.variables.at("y"), 16.0);
}

TEST(ControlBlockExecution, MultipleCommands) {
    std::string netlist = R"(Multiple Command Execution Test
V1 in 0 DC 5
.CONTROL
echo Starting
let a = 5
let b = 10
let c = a + b
echo Done
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.control_block.has_value());
    const auto& block = result.config.control_block.value();

    // Check variables
    EXPECT_DOUBLE_EQ(block.variables.at("a"), 5.0);
    EXPECT_DOUBLE_EQ(block.variables.at("b"), 10.0);
    EXPECT_DOUBLE_EQ(block.variables.at("c"), 15.0);
}

TEST(ControlBlockExecution, LetCommandWithFunctions) {
    std::string netlist = R"(LET with Functions Test
V1 in 0 DC 5
.CONTROL
let x = sin(0)
let y = cos(0)
let z = sqrt(4)
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.control_block.has_value());
    const auto& block = result.config.control_block.value();

    EXPECT_NEAR(block.variables.at("x"), 0.0, 1e-10);
    EXPECT_NEAR(block.variables.at("y"), 1.0, 1e-10);
    EXPECT_NEAR(block.variables.at("z"), 2.0, 1e-10);
}

//==============================================================================
// Analysis Command Execution Tests
//==============================================================================

TEST(ControlBlockAnalysis, DcCommandExecution) {
    std::string netlist = R"(DC Command Execution Test
V1 in 0 DC 5
R1 in out 1k
.CONTROL
dc V1 0 10 1
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    // Check that DC sweep config was updated
    EXPECT_TRUE(result.config.dc_sweep_enabled);
    EXPECT_EQ(result.config.dc_sweep.source_name, "V1");
    EXPECT_DOUBLE_EQ(result.config.dc_sweep.start_value, 0.0);
    EXPECT_DOUBLE_EQ(result.config.dc_sweep.stop_value, 10.0);
    EXPECT_DOUBLE_EQ(result.config.dc_sweep.step_value, 1.0);
}

TEST(ControlBlockAnalysis, AcCommandExecution) {
    std::string netlist = R"(AC Command Execution Test
V1 in 0 DC 0 AC 1
R1 in out 1k
C1 out 0 1u
.CONTROL
ac dec 10 1 1meg
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    // Check that AC config was updated
    EXPECT_EQ(result.config.ac.sweep_type, SimulationConfig::AC::SweepType::DEC);
    EXPECT_EQ(result.config.ac.num_points, 10u);
    EXPECT_DOUBLE_EQ(result.config.ac.start_freq, 1.0);
    EXPECT_DOUBLE_EQ(result.config.ac.stop_freq, 1e6);
}

TEST(ControlBlockAnalysis, TranCommandExecution) {
    std::string netlist = R"(TRAN Command Execution Test
V1 in 0 DC 0 PULSE(0 5 0 1n 1n 50n 100n)
R1 in out 1k
C1 out 0 1u
.CONTROL
tran 1n 100n
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    // Check that transient config was updated
    EXPECT_DOUBLE_EQ(result.config.transient.initial_step, 1e-9);
    EXPECT_DOUBLE_EQ(result.config.transient.max_step, 1e-9);
    EXPECT_DOUBLE_EQ(result.config.transient.end_time, 100e-9);
    EXPECT_DOUBLE_EQ(result.config.transient.start_time, 0.0);
}

TEST(ControlBlockAnalysis, TranCommandWithOptionalArgs) {
    std::string netlist = R"(TRAN with Optional Args Test
V1 in 0 DC 0 PULSE(0 5 0 1n 1n 50n 100n)
R1 in out 1k
C1 out 0 1u
.CONTROL
tran 1n 100n 10n 0.5n
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    // Check that transient config was updated with all args
    EXPECT_DOUBLE_EQ(result.config.transient.initial_step, 1e-9);
    EXPECT_DOUBLE_EQ(result.config.transient.end_time, 100e-9);
    EXPECT_DOUBLE_EQ(result.config.transient.start_time, 10e-9);
    EXPECT_DOUBLE_EQ(result.config.transient.max_step, 0.5e-9);  // tmax overrides initial tstep
}

TEST(ControlBlockAnalysis, PrintCommandExecution) {
    std::string netlist = R"(PRINT Command Execution Test
V1 in 0 DC 5
R1 in out 1k
.CONTROL
print v(out) v(in)
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    // The signals of print are printed, as in ngspice, and the output files
    // keep every signal: with no analysis command before it, they go to the
    // .PRINT tables of every analysis the netlist runs
    EXPECT_TRUE(result.config.output.save_all);
    EXPECT_TRUE(result.config.output.save_signals.empty());
    const std::vector<std::string> signals{"v(out)", "v(in)"};
    EXPECT_EQ(result.config.output.print_dc_signals, signals);
    EXPECT_EQ(result.config.output.print_tran_signals, signals);
    EXPECT_EQ(result.config.output.print_ac_signals, signals);
}

TEST(ControlBlockAnalysis, PrintCommandWithAnalysisType) {
    std::string netlist = R"(PRINT with Analysis Type Test
V1 in 0 DC 0 AC 1
R1 in out 1k
C1 out 0 1u
.CONTROL
ac dec 10 1 1meg
print ac v(out)
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    // The analysis named first takes the signals in its .PRINT table; the
    // output files keep every signal
    EXPECT_TRUE(result.config.output.save_all);
    EXPECT_TRUE(result.config.output.save_signals.empty());
    EXPECT_EQ(result.config.output.print_ac_signals, std::vector<std::string>{"v(out)"});
    EXPECT_TRUE(result.config.output.print_tran_signals.empty());
}

TEST(ControlBlockAnalysis, MultipleCommands) {
    std::string netlist = R"(Multiple Analysis Commands Test
V1 in 0 DC 0 AC 1
R1 in out 1k
C1 out 0 1u
.CONTROL
dc V1 0 5 0.5
ac dec 10 1 1meg
tran 1n 100n
print v(out) v(in)
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    // Check DC config
    EXPECT_TRUE(result.config.dc_sweep_enabled);
    EXPECT_EQ(result.config.dc_sweep.source_name, "V1");
    EXPECT_DOUBLE_EQ(result.config.dc_sweep.step_value, 0.5);

    // Check AC config
    EXPECT_EQ(result.config.ac.sweep_type, SimulationConfig::AC::SweepType::DEC);

    // Check Transient config
    EXPECT_DOUBLE_EQ(result.config.transient.end_time, 100e-9);

    // print follows tran, so its signals are the transient's .PRINT table;
    // the output files keep every signal
    EXPECT_TRUE(result.config.output.save_signals.empty());
    EXPECT_EQ(result.config.output.print_tran_signals, (std::vector<std::string>{"v(out)", "v(in)"}));
    EXPECT_TRUE(result.config.output.print_dc_signals.empty());
}

// IF/ELSE/END Control Flow Tests

TEST(ControlBlockControlFlow, IfCommandParsing) {
    std::string netlist = R"(IF Command Parsing Test
V1 in 0 DC 5
R1 in out 1k
.CONTROL
if 1 > 0
  echo Condition is true
end
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.control_block.has_value());
    const auto& commands = result.config.control_block->commands;

    // Should have 3 commands: IF, ECHO, END
    ASSERT_EQ(commands.size(), 3u);
    EXPECT_EQ(commands[0].type, ControlCommandType::IF);
    EXPECT_EQ(commands[1].type, ControlCommandType::ECHO);
    EXPECT_EQ(commands[2].type, ControlCommandType::END);

    // Check IF args (should be "1 > 0" split into tokens)
    EXPECT_GE(commands[0].args.size(), 3u);
}

TEST(ControlBlockControlFlow, IfElseCommandParsing) {
    std::string netlist = R"(IF-ELSE Command Parsing Test
V1 in 0 DC 5
R1 in out 1k
.CONTROL
if 1 < 0
  echo Condition is true
else
  echo Condition is false
end
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.control_block.has_value());
    const auto& commands = result.config.control_block->commands;

    // Should have 5 commands: IF, ECHO, ELSE, ECHO, END
    ASSERT_EQ(commands.size(), 5u);
    EXPECT_EQ(commands[0].type, ControlCommandType::IF);
    EXPECT_EQ(commands[1].type, ControlCommandType::ECHO);
    EXPECT_EQ(commands[2].type, ControlCommandType::ELSE);
    EXPECT_EQ(commands[3].type, ControlCommandType::ECHO);
    EXPECT_EQ(commands[4].type, ControlCommandType::END);
}

TEST(ControlBlockControlFlow, IfTrueExecution) {
    std::string netlist = R"(IF True Execution Test
V1 in 0 DC 5
R1 in out 1k
.CONTROL
let x = 0
if 1 > 0
  let x = 10
end
let y = x
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.control_block.has_value());
    const auto& vars = result.config.control_block->variables;

    // Variable x should be set to 10 (IF condition true)
    ASSERT_TRUE(vars.count("x") > 0);
    EXPECT_DOUBLE_EQ(vars.at("x"), 10.0);

    // Variable y should equal x (10)
    ASSERT_TRUE(vars.count("y") > 0);
    EXPECT_DOUBLE_EQ(vars.at("y"), 10.0);
}

TEST(ControlBlockControlFlow, IfFalseExecution) {
    std::string netlist = R"(IF False Execution Test
V1 in 0 DC 5
R1 in out 1k
.CONTROL
let x = 0
if 1 < 0
  let x = 10
end
let y = x
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.control_block.has_value());
    const auto& vars = result.config.control_block->variables;

    // Variable x should remain 0 (IF condition false)
    ASSERT_TRUE(vars.count("x") > 0);
    EXPECT_DOUBLE_EQ(vars.at("x"), 0.0);

    // Variable y should equal x (0)
    ASSERT_TRUE(vars.count("y") > 0);
    EXPECT_DOUBLE_EQ(vars.at("y"), 0.0);
}

TEST(ControlBlockControlFlow, IfElseTrueBranch) {
    std::string netlist = R"(IF-ELSE True Branch Test
V1 in 0 DC 5
R1 in out 1k
.CONTROL
let result = 0
if 2 + 2 == 4
  let result = 100
else
  let result = 200
end
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.control_block.has_value());
    const auto& vars = result.config.control_block->variables;

    // Should execute IF branch (result = 100)
    ASSERT_TRUE(vars.count("result") > 0);
    EXPECT_DOUBLE_EQ(vars.at("result"), 100.0);
}

TEST(ControlBlockControlFlow, IfElseFalseBranch) {
    std::string netlist = R"(IF-ELSE False Branch Test
V1 in 0 DC 5
R1 in out 1k
.CONTROL
let result = 0
if 2 + 2 == 5
  let result = 100
else
  let result = 200
end
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.control_block.has_value());
    const auto& vars = result.config.control_block->variables;

    // Should execute ELSE branch (result = 200)
    ASSERT_TRUE(vars.count("result") > 0);
    EXPECT_DOUBLE_EQ(vars.at("result"), 200.0);
}

TEST(ControlBlockControlFlow, NestedIfStatements) {
    std::string netlist = R"(Nested IF Test
V1 in 0 DC 5
R1 in out 1k
.CONTROL
let result = 0
if 1 > 0
  if 2 > 1
    let result = 42
  end
end
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.control_block.has_value());
    const auto& vars = result.config.control_block->variables;

    // Both conditions true, should set result to 42
    ASSERT_TRUE(vars.count("result") > 0);
    EXPECT_DOUBLE_EQ(vars.at("result"), 42.0);
}

// FOREACH Loop Tests

TEST(ControlBlockControlFlow, ForeachCommandParsing) {
    std::string netlist = R"(FOREACH Command Parsing Test
V1 in 0 DC 5
R1 in out 1k
.CONTROL
foreach value 1 2 3
  echo Value is value
end
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.control_block.has_value());
    const auto& commands = result.config.control_block->commands;

    // Should have 3 commands: FOREACH, ECHO, END
    ASSERT_EQ(commands.size(), 3u);
    EXPECT_EQ(commands[0].type, ControlCommandType::FOREACH);
    EXPECT_EQ(commands[1].type, ControlCommandType::ECHO);
    EXPECT_EQ(commands[2].type, ControlCommandType::END);

    // Check FOREACH args: var name + values
    ASSERT_GE(commands[0].args.size(), 4u);  // value, 1, 2, 3
    EXPECT_EQ(commands[0].args[0], "value");
}

TEST(ControlBlockControlFlow, ForeachSimpleLoop) {
    std::string netlist = R"(FOREACH Simple Loop Test
V1 in 0 DC 5
R1 in out 1k
.CONTROL
let total = 0
foreach x 1 2 3 4 5
  let total = total + x
end
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.control_block.has_value());
    const auto& vars = result.config.control_block->variables;

    // Total should be 1 + 2 + 3 + 4 + 5 = 15
    ASSERT_TRUE(vars.count("total") > 0);
    EXPECT_DOUBLE_EQ(vars.at("total"), 15.0);

    // Loop variable x should have last value (5)
    ASSERT_TRUE(vars.count("x") > 0);
    EXPECT_DOUBLE_EQ(vars.at("x"), 5.0);
}

TEST(ControlBlockControlFlow, ForeachWithUnits) {
    std::string netlist = R"(FOREACH with Units Test
V1 in 0 DC 5
R1 in out 1k
.CONTROL
let total = 0
foreach r 1k 2k 3k
  let total = total + r
end
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.control_block.has_value());
    const auto& vars = result.config.control_block->variables;

    // Total should be 1k + 2k + 3k = 6000
    ASSERT_TRUE(vars.count("total") > 0);
    EXPECT_DOUBLE_EQ(vars.at("total"), 6000.0);
}

TEST(ControlBlockControlFlow, ForeachWithIfCondition) {
    std::string netlist = R"(FOREACH with IF Test
V1 in 0 DC 5
R1 in out 1k
.CONTROL
let count = 0
foreach x 1 2 3 4 5 6 7 8 9 10
  if x > 5
    let count = count + 1
  end
end
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.control_block.has_value());
    const auto& vars = result.config.control_block->variables;

    // Count should be 5 (values 6, 7, 8, 9, 10)
    ASSERT_TRUE(vars.count("count") > 0);
    EXPECT_DOUBLE_EQ(vars.at("count"), 5.0);
}

TEST(ControlBlockControlFlow, NestedForeachLoops) {
    std::string netlist = R"(Nested FOREACH Test
V1 in 0 DC 5
R1 in out 1k
.CONTROL
let total = 0
foreach i 1 2 3
  foreach j 10 20
    let total = total + i * j
  end
end
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.control_block.has_value());
    const auto& vars = result.config.control_block->variables;

    // Total should be:
    // i=1: 1*10 + 1*20 = 30
    // i=2: 2*10 + 2*20 = 60
    // i=3: 3*10 + 3*20 = 90
    // Grand Total: 180
    ASSERT_TRUE(vars.count("total") > 0);
    EXPECT_DOUBLE_EQ(vars.at("total"), 180.0);
}

//==============================================================================
// WHILE/REPEAT Loop Tests
//==============================================================================

TEST(ControlBlockControlFlow, WhileCommandParsing) {
    std::string netlist = R"(WHILE Command Parsing Test
V1 in 0 DC 5
R1 in out 1k
.CONTROL
while counter < 5
  echo Iteration
end
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.control_block.has_value());
    const auto& commands = result.config.control_block->commands;

    // Should have 3 commands: WHILE, ECHO, END
    ASSERT_EQ(commands.size(), 3u);
    EXPECT_EQ(commands[0].type, ControlCommandType::WHILE);
    EXPECT_EQ(commands[1].type, ControlCommandType::ECHO);
    EXPECT_EQ(commands[2].type, ControlCommandType::END);

    // Check WHILE args: condition expression
    ASSERT_GE(commands[0].args.size(), 1u);
    EXPECT_EQ(commands[0].args[0], "counter");
}

TEST(ControlBlockControlFlow, WhileSimpleLoop) {
    std::string netlist = R"(WHILE Simple Loop Test
V1 in 0 DC 5
R1 in out 1k
.CONTROL
let counter = 0
let total = 0
while counter < 5
  let total = total + counter
  let counter = counter + 1
end
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.control_block.has_value());
    const auto& vars = result.config.control_block->variables;

    // Total should be 0 + 1 + 2 + 3 + 4 = 10
    ASSERT_TRUE(vars.count("total") > 0);
    EXPECT_DOUBLE_EQ(vars.at("total"), 10.0);

    // Counter should be 5 (exit condition)
    ASSERT_TRUE(vars.count("counter") > 0);
    EXPECT_DOUBLE_EQ(vars.at("counter"), 5.0);
}

TEST(ControlBlockControlFlow, WhileWithCondition) {
    std::string netlist = R"(WHILE with Condition Test
V1 in 0 DC 5
R1 in out 1k
.CONTROL
let x = 100
let count = 0
while x > 1
  let x = x / 2
  let count = count + 1
end
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.control_block.has_value());
    const auto& vars = result.config.control_block->variables;

    // x should be halved until <= 1: 100 -> 50 -> 25 -> 12.5 -> 6.25 -> 3.125 -> 1.5625 -> 0.78125
    // Count should be 7
    ASSERT_TRUE(vars.count("count") > 0);
    EXPECT_DOUBLE_EQ(vars.at("count"), 7.0);

    // x should be <= 1
    ASSERT_TRUE(vars.count("x") > 0);
    EXPECT_LT(vars.at("x"), 1.0);
}

TEST(ControlBlockControlFlow, WhileWithIfCondition) {
    std::string netlist = R"(WHILE with IF Test
V1 in 0 DC 5
R1 in out 1k
.CONTROL
let i = 0
let even_sum = 0
while i < 10
  if i % 2 == 0
    let even_sum = even_sum + i
  end
  let i = i + 1
end
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.control_block.has_value());
    const auto& vars = result.config.control_block->variables;

    // Even sum should be 0 + 2 + 4 + 6 + 8 = 20
    ASSERT_TRUE(vars.count("even_sum") > 0);
    EXPECT_DOUBLE_EQ(vars.at("even_sum"), 20.0);
}

TEST(ControlBlockControlFlow, RepeatCommandParsing) {
    std::string netlist = R"(REPEAT Command Parsing Test
V1 in 0 DC 5
R1 in out 1k
.CONTROL
repeat 5
  echo Iteration
end
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.control_block.has_value());
    const auto& commands = result.config.control_block->commands;

    // Should have 3 commands: REPEAT, ECHO, END
    ASSERT_EQ(commands.size(), 3u);
    EXPECT_EQ(commands[0].type, ControlCommandType::REPEAT);
    EXPECT_EQ(commands[1].type, ControlCommandType::ECHO);
    EXPECT_EQ(commands[2].type, ControlCommandType::END);

    // Check REPEAT args: count
    ASSERT_EQ(commands[0].args.size(), 1u);
    EXPECT_EQ(commands[0].args[0], "5");
}

TEST(ControlBlockControlFlow, RepeatSimpleLoop) {
    std::string netlist = R"(REPEAT Simple Loop Test
V1 in 0 DC 5
R1 in out 1k
.CONTROL
let counter = 0
repeat 7
  let counter = counter + 1
end
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.control_block.has_value());
    const auto& vars = result.config.control_block->variables;

    // Counter should be 7 (repeated 7 times)
    ASSERT_TRUE(vars.count("counter") > 0);
    EXPECT_DOUBLE_EQ(vars.at("counter"), 7.0);
}

TEST(ControlBlockControlFlow, RepeatWithCalculation) {
    std::string netlist = R"(REPEAT with Calculation Test
V1 in 0 DC 5
R1 in out 1k
.CONTROL
let total = 1
repeat 5
  let total = total * 2
end
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.control_block.has_value());
    const auto& vars = result.config.control_block->variables;

    // Total should be 1 * 2^5 = 32
    ASSERT_TRUE(vars.count("total") > 0);
    EXPECT_DOUBLE_EQ(vars.at("total"), 32.0);
}

TEST(ControlBlockControlFlow, NestedWhileRepeat) {
    std::string netlist = R"(Nested WHILE and REPEAT Test
V1 in 0 DC 5
R1 in out 1k
.CONTROL
let total = 0
let i = 0
while i < 3
  repeat 2
    let total = total + 1
  end
  let i = i + 1
end
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.control_block.has_value());
    const auto& vars = result.config.control_block->variables;

    // Total should be 3 * 2 = 6 (3 while iterations, each with 2 repeat iterations)
    ASSERT_TRUE(vars.count("total") > 0);
    EXPECT_DOUBLE_EQ(vars.at("total"), 6.0);
}

TEST(ControlBlockControlFlow, NestedRepeatWhile) {
    std::string netlist = R"(Nested REPEAT and WHILE Test
V1 in 0 DC 5
R1 in out 1k
.CONTROL
let grand_total = 0
repeat 2
  let j = 0
  while j < 4
    let grand_total = grand_total + j
    let j = j + 1
  end
end
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.control_block.has_value());
    const auto& vars = result.config.control_block->variables;

    // Each WHILE adds 0 + 1 + 2 + 3 = 6
    // REPEAT does this 2 times: 6 * 2 = 12
    ASSERT_TRUE(vars.count("grand_total") > 0);
    EXPECT_DOUBLE_EQ(vars.at("grand_total"), 12.0);
}

//==============================================================================
// ALTER Command Tests
//==============================================================================

TEST(ControlBlockAlterCommand, AlterCommandParsing) {
    std::string netlist = R"(ALTER Command Parsing Test
V1 in 0 DC 5
R1 in out 1k
.CONTROL
alter R1 resistance=2k
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.control_block.has_value());
    const auto& commands = result.config.control_block->commands;

    ASSERT_EQ(commands.size(), 1);
    EXPECT_EQ(commands[0].type, ControlCommandType::ALTER);
    EXPECT_EQ(commands[0].args.size(), 2);
    EXPECT_EQ(commands[0].args[0], "R1");
    EXPECT_EQ(commands[0].args[1], "resistance=2k");
}

TEST(ControlBlockAlterCommand, AlterResistorValue) {
    std::string netlist = R"(ALTER Resistor Value Test
V1 in 0 DC 5
R1 in out 1k
R2 out 0 2k
.CONTROL
alter R1 resistance=3k
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.control_block.has_value());

    // Get R1 device and check if parameter was changed
    auto r1 = result.circuit->get_device("R1");
    ASSERT_NE(r1, nullptr);

    // After alter command execution, R1 should have resistance=3k
    auto resistance = r1->get_parameter("resistance");
    ASSERT_TRUE(resistance.has_value());
    EXPECT_DOUBLE_EQ(resistance.value(), 3000.0);
}

TEST(ControlBlockAlterCommand, AlterMultipleDevices) {
    std::string netlist = R"(ALTER Multiple Devices Test
V1 in 0 DC 5
R1 in n1 1k
R2 n1 out 2k
C1 out 0 1u
.CONTROL
alter R1 resistance=5k
alter R2 resistance=10k
alter C1 capacitance=2u
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.control_block.has_value());

    // Check R1
    auto r1 = result.circuit->get_device("R1");
    ASSERT_NE(r1, nullptr);
    auto r1_resistance = r1->get_parameter("resistance");
    ASSERT_TRUE(r1_resistance.has_value());
    EXPECT_DOUBLE_EQ(r1_resistance.value(), 5000.0);

    // Check R2
    auto r2 = result.circuit->get_device("R2");
    ASSERT_NE(r2, nullptr);
    auto r2_resistance = r2->get_parameter("resistance");
    ASSERT_TRUE(r2_resistance.has_value());
    EXPECT_DOUBLE_EQ(r2_resistance.value(), 10000.0);

    // Check C1
    auto c1 = result.circuit->get_device("C1");
    ASSERT_NE(c1, nullptr);
    auto c1_capacitance = c1->get_parameter("capacitance");
    ASSERT_TRUE(c1_capacitance.has_value());
    EXPECT_DOUBLE_EQ(c1_capacitance.value(), 2e-6);
}

TEST(ControlBlockAlterCommand, AlterInvalidDevice) {
    std::string netlist = R"(ALTER Invalid Device Test
V1 in 0 DC 5
R1 in out 1k
.CONTROL
alter R999 resistance=3k
.ENDC
.END
)";

    parser::NetlistParser parser;
    // Should not throw, but log an error
    EXPECT_NO_THROW({
        auto result = parser.parse_string(netlist);
    });
}

TEST(ControlBlockAlterCommand, AlterInvalidSyntax) {
    std::string netlist = R"(ALTER Invalid Syntax Test
V1 in 0 DC 5
R1 in out 1k
.CONTROL
alter R1 resistance 3k
.ENDC
.END
)";

    parser::NetlistParser parser;
    // Should not throw, but log an error (missing '=')
    EXPECT_NO_THROW({
        auto result = parser.parse_string(netlist);
    });
}

TEST(ControlBlockAlterCommand, AlterWithUnits) {
    std::string netlist = R"(ALTER With Units Test
V1 in 0 DC 5
R1 in out 1k
C1 out 0 1u
L1 out 0 1m
.CONTROL
alter R1 resistance=4.7k
alter C1 capacitance=100n
alter L1 inductance=10m
.ENDC
.END
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_TRUE(result.config.control_block.has_value());

    // Check R1
    auto r1 = result.circuit->get_device("R1");
    ASSERT_NE(r1, nullptr);
    auto r1_resistance = r1->get_parameter("resistance");
    ASSERT_TRUE(r1_resistance.has_value());
    EXPECT_DOUBLE_EQ(r1_resistance.value(), 4700.0);

    // Check C1
    auto c1 = result.circuit->get_device("C1");
    ASSERT_NE(c1, nullptr);
    auto c1_capacitance = c1->get_parameter("capacitance");
    ASSERT_TRUE(c1_capacitance.has_value());
    EXPECT_DOUBLE_EQ(c1_capacitance.value(), 100e-9);

    // Check L1
    auto l1 = result.circuit->get_device("L1");
    ASSERT_NE(l1, nullptr);
    auto l1_inductance = l1->get_parameter("inductance");
    ASSERT_TRUE(l1_inductance.has_value());
    EXPECT_DOUBLE_EQ(l1_inductance.value(), 10e-3);
}

// Note: Variable expansion in ALTER command (e.g., alter R1 resistance={r})
// is a complex feature that requires parser-level support for expression substitution
// in command arguments. This is beyond the scope of and will be
// addressed in a future phase when full expression substitution is implemented.
