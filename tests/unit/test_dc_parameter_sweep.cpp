// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// tests/unit/test_dc_parameter_sweep.cpp
// .DC PARAM <name>, and the forms DEC, OCT and LIST of a .DC line (PSpice
// Reference Guide, ".DC (DC analysis)"). The expected voltages are those of
// dividers; "the netlist read with that value" is what a sweep of a
// parameter means, so that the other circuits are compared with it.
#include <gtest/gtest.h>

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/parser/control_alterations.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/solvers/output_signal.hpp"

#include <cmath>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

using namespace kirimaspice;

namespace {

parser::NetlistParseResult read(const std::string& body, const std::unordered_map<std::string, Real>& given = {},
                                const RandomNumbers& random = {}) {
    auto parsed = parser::NetlistParser().parse_string("sweep\n" + body + "\n.end\n", given, random);
    parsed.circuit->set_simulation_config(&parsed.config);
    parsed.circuit->expand_all_subcircuits();
    return parsed;
}

DCSweepResult solve(const parser::NetlistParseResult& parsed,
                    ConvergenceStatus expected = ConvergenceStatus::SUCCESS) {
    DCSweepResult result;
    EXPECT_EQ(solvers::DCSolver(*parsed.circuit, parsed.config).solve_sweep(parsed.config.dc_sweep, result), expected);
    return result;
}

/// v(b) over the points of the netlist's .DC line
std::vector<Real> sweep(const std::string& body) {
    const auto parsed = read(body);
    std::vector<Real> values;
    for (const auto& point : solve(parsed).points) {
        values.push_back(point.node_voltages.at(parsed.circuit->get_node_id("b") - 1));
    }
    return values;
}

/// v(b) at the operating point of the netlist read with those parameters
Real alone(const std::string& body, const std::unordered_map<std::string, Real>& given) {
    const auto parsed = read(body, given);
    DenseVector solution;
    SolverStats stats;
    EXPECT_EQ(solvers::DCSolver(*parsed.circuit, parsed.config).solve(solution, stats), ConvergenceStatus::SUCCESS);
    return solution.at(parsed.circuit->get_node_id("b") - 1);
}

void expect_near(const std::vector<Real>& values, const std::vector<Real>& expected, const std::string& what) {
    ASSERT_EQ(values.size(), expected.size()) << what;
    for (std::size_t k = 0; k < values.size(); ++k) {
        EXPECT_NEAR(values[k], expected[k], 1e-6 * std::abs(expected[k])) << what << "\npoint " << k;
    }
}

/// The message of the error with which the netlist is not read
std::string refusal(const std::string& body) {
    try {
        (void)read(body);
    } catch (const parser::ParseError& e) {
        return e.what();
    }
    return "";
}

const std::string kDivider = ".param rl=1k vs=1\nV1 a 0 {vs}\nR1 a b 1k\nR2 b 0 {rl}\n";

Real divided(Real load, Real volts = 1.0) { return volts * load / (1e3 + load); }

}  // namespace

TEST(DCParameterSweep, FormsOfTheLine) {
    const auto values = [](const std::string& line) { return read(kDivider + line).config.dc_sweep.values(); };
    using List = std::vector<Real>;
    EXPECT_EQ(values(".dc v1 0 2 1"), (List{0, 1, 2}));
    EXPECT_EQ(values(".dc LIN v1 2 0 1"), (List{2, 1, 0}));
    EXPECT_EQ(values(".dc v1 list 1 -2 +5 .5 1"), (List{1, -2, 5, 0.5, 1}));
    EXPECT_EQ(values(".dc param rl list 2k"), (List{2e3}));
    const auto near = [&](const std::string& line, const List& expected) { expect_near(values(line), expected, line); };
    near(".dc dec r2 10 1k 2", {10, std::sqrt(1e3), 100, std::sqrt(1e5), 1e3});
    near(".dc OCT param RL 1k 4k 1", {1e3, 2e3, 4e3});
    near(".dc dec v1 100 1 1", {100, 10, 1});

    const auto nested = read(kDivider + ".dc temp list 0 20 27 param vs 7.5 15 .5").config.dc_sweep;
    EXPECT_EQ(nested.source_name, "temp");
    EXPECT_FALSE(nested.parameter);
    EXPECT_EQ(nested.values(), (List{0, 20, 27}));
    ASSERT_TRUE(nested.nested_sweep);
    EXPECT_EQ(nested.nested_sweep->source_name, "vs");
    EXPECT_TRUE(nested.nested_sweep->parameter);
    EXPECT_EQ(nested.nested_sweep->num_points(), 16u);
}

TEST(DCParameterSweep, LinesWithErrors) {
    const auto expect_refusal = [](const std::string& line, const std::string& reason) {
        EXPECT_NE(refusal(kDivider + line).find(reason), std::string::npos) << line << "\n" << refusal(kDivider + line);
    };
    expect_refusal(".dc param rx 1 2 1", "the netlist has no .PARAM rx");
    expect_refusal(".dc param temper 1 2 1", ".DC TEMP sweeps");
    expect_refusal(".dc param rl 1k 2k", "a sweep is");
    expect_refusal(".dc param rl", "a sweep is");
    expect_refusal(".dc v1 list", "a sweep is");
    expect_refusal(".dc v1 0 1 1 param rl", "a sweep is");
    expect_refusal(".dc param rl 1k 2k 0", "step value cannot be zero");
    expect_refusal(".dc dec param rl 0 2k 1", "must be positive");
    expect_refusal(".dc oct param rl 1k -2k 1", "must be positive");
    expect_refusal(".dc dec param rl 1k 2k 0", "must be >= 1");
    expect_refusal(".dc param rl 1k 2k 1k v1 0 1 1 r1 1 2 1", "'r1' follows the nested sweep");
}

TEST(DCParameterSweep, EverythingFollowsTheParameter) {
    const std::vector<std::string> circuits = {
        kDivider,
        ".param rl=1k g='2*rl+100'\nV1 a 0 1\nR1 a b 1k\nR2 b 0 g",
        ".param rl=1k\nV1 a 0 1\nR1 a b 1k\n.if (rl > 1.5k)\nR2 b 0 3k\n.else\nR2 b 0 {rl}\n.endif",
        ".param rl=1k\n.func f(x) {x*rl}\nV1 a 0 1\nR1 a b 1k\nR2 b 0 {f(3)}",
        ".param rl=1k\nV1 a 0 1\nR1 a b 1k\nX1 b s z={rl}\n.subckt s p z=1 k=2\n.param r={k*z}\nR9 p 0 {r+rl}\n.ends",
        ".param rl=1k\nV1 a 0 1\nR1 a b 1k\nD1 b 0 dm\n.model dm D(IS={rl*1e-17} N=1.2)",
        ".param rl=1k\nV1 a 0 1\nR1 a b 1k\nB1 b 0 I=V(b)*V(b)/rl",
    };
    for (const auto& circuit : circuits) {
        const std::vector<Real> expected = {alone(circuit, {{"rl", 1e3}}), alone(circuit, {{"rl", 2e3}}),
                                            alone(circuit, {{"rl", 5e3}})};
        EXPECT_GT(std::abs(expected[1] - expected[0]), 1e-3) << circuit;
        expect_near(sweep(circuit + "\n.dc param rl list 1k 2k 5k"), expected, circuit);
    }
}

// The first sweep is the inner loop, whichever of them reads the netlist
TEST(DCParameterSweep, NestedSweeps) {
    expect_near(sweep(kDivider + ".dc param rl list 1k 3k v1 1 2 1"),
                {divided(1e3), divided(3e3), divided(1e3, 2), divided(3e3, 2)}, "inside a source");
    expect_near(sweep(kDivider + ".dc v1 1 2 1 param rl list 1k 3k"),
                {divided(1e3), divided(1e3, 2), divided(3e3), divided(3e3, 2)}, "outside a source");
    expect_near(sweep(kDivider + ".dc param rl list 1k 3k param vs 1 2 1"),
                {divided(1e3), divided(3e3), divided(1e3, 2), divided(3e3, 2)}, "two parameters");

    // The temperature, by a coefficient (TNOM = 27 C) and by TEMPER
    for (const std::string value : {"{rl} tc1=0.01", "{rl*(1+0.01*(temper-27))}"}) {
        const std::string body = ".param rl=1k\nV1 a 0 1\nR1 a b 1k\nR2 b 0 " + value + "\n";
        expect_near(sweep(body + ".dc param rl list 1k 3k temp list 27 127"),
                    {divided(1e3), divided(3e3), divided(2e3), divided(6e3)}, value);
        expect_near(sweep(body + ".dc temp list 27 127 param rl list 1k 3k"),
                    {divided(1e3), divided(2e3), divided(3e3), divided(6e3)}, value);
        expect_near(sweep(body + ".options temp=127\n.dc param rl list 1k 3k"), {divided(2e3), divided(6e3)}, value);
    }
}

// Between its thresholds a switch keeps the state of the point before, in
// the circuit of another value as in the same one
TEST(DCParameterSweep, ASwitchKeepsItsState) {
    const std::string body = ".param u=0\nVc c 0 {u}\nV1 a 0 1\nR1 a b 1k\nS1 b 0 c 0 sw\n"
                             ".model sw SW(VT=1 VH=0.4 RON=1k ROFF=1g)\n.dc ";
    const Real off = 1e9 / (1e9 + 1e3);
    const std::vector<Real> expected = {off, off, 0.5, 0.5, 0.5, off};
    const std::string values = " list 0 1 1.5 1 0.8 0.5";
    expect_near(sweep(body + "param u" + values), expected, "the parameter");
    expect_near(sweep(body + "vc" + values), expected, "the source");
}

// Outputs name the parameters: they have the values of the point
TEST(DCParameterSweep, ParametersInTheOutputs) {
    const auto power = [](const std::string& body, const std::string& text) {
        const auto parsed = read(body);
        solvers::WaveformExpression expression(text, *parsed.circuit, parsed.config.global_params,
                                               parsed.config.global_funcs);
        std::vector<Real> values;
        for (const auto& point : solve(parsed).points) values.push_back(expression.value_at(point));
        return values;
    };
    const auto exact = [](Real load) { return divided(load) * divided(load) / load; };
    expect_near(power(kDivider + ".dc param rl list 1k 2k 1k 5k", "v(b)*v(b)/rl"),
                {exact(1e3), exact(2e3), exact(1e3), exact(5e3)}, "a parameter");
    expect_near(power(".param g={1/rl}\n.func p(x) {x*x*g}\n" + kDivider + ".dc param RL list 1k 2k v1 1 2 1", "p(v(b))"),
                {exact(1e3), exact(2e3), 4 * exact(1e3), 4 * exact(2e3)}, "one computed from it, in a function");
    expect_near(power(kDivider + ".dc v1 1 2 1", "v(b)/rl"), {0.5e-3, 1e-3}, "no parameter swept");
    expect_near(power(".param rt={10*temper}\nV1 a 0 1\nR1 a b 1k\nR2 b 0 {rt}\n.dc temp list 27 100", "v(b)/rt"),
                {divided(270) / 270, 0.5e-3}, "one that reads the temperature");
}

// A .CONTROL block is not run again: what `alter` has set stays, and the
// parameter of `alterparam` gives way to the sweep. The circuit is as before.
TEST(DCParameterSweep, AlterationsStay) {
    const auto parsed = read(kDivider + ".control\nalterparam rl=9k\nalterparam vs=2\nreset\nalter r1=3k\n"
                             "dc param rl list 1k 3k\nalter r1=9k\ndc param rl list 1k 3k\nop\n.endc");
    const auto& runs = parsed.config.control_sweeps;
    ASSERT_EQ(runs.order.size(), 3u);
    ASSERT_TRUE(runs.alterations);
    const auto node = parsed.circuit->get_node_id("b") - 1;
    solvers::DCSolver solver(*parsed.circuit, parsed.config);
    const std::vector<std::vector<Real>> expected = {{2 * 0.25, 2 * 0.5}, {2 * 0.1, 2 * 0.25}};
    for (std::size_t k = 0; k < 2; ++k) {
        runs.alterations->select(runs.order[k]);
        DCSweepResult result;
        ASSERT_EQ(solver.solve_sweep(runs.dc[k].sweep, result), ConvergenceStatus::SUCCESS);
        std::vector<Real> values;
        for (const auto& point : result.points) values.push_back(point.node_voltages.at(node));
        expect_near(values, expected[k], "sweep " + std::to_string(k));
    }
    DenseVector solution;
    SolverStats stats;
    ASSERT_EQ(solver.solve(solution, stats), ConvergenceStatus::SUCCESS);
    EXPECT_NEAR(solution.at(node), 1.0, 1e-6);
}

TEST(DCParameterSweep, RandomNumbersAreThoseOfTheFirstReading) {
    int drawn = 0;
    RandomNumbers random;
    random.normal = [&] { return static_cast<Real>(++drawn); };
    random.uniform = [&] { return 0.1 * ++drawn; };
    const auto parsed = read(".param rl=1k rs=agauss(1k,100,1)\n.subckt s p q\nR9 p q {agauss(rl,100,1)}\n.ends\n"
                             "V1 a 0 1\nR1 a b {rs}\nX1 b 0 s\n.dc param rl list 1k 2k 1k", {}, random);
    const auto value = [&](const std::string& name) {
        return parsed.circuit->get_device(name)->get_parameter("resistance").value();
    };
    const int numbers = drawn;
    ASSERT_GE(numbers, 2);
    const Real source = value("R1"), load = value("X1.R9");
    ASSERT_NE(source, 1e3);
    std::vector<Real> values;
    for (const auto& point : solve(parsed).points) {
        values.push_back(point.node_voltages.at(parsed.circuit->get_node_id("b") - 1));
    }
    EXPECT_EQ(drawn, numbers);
    const auto expected = [&](Real more) { return (load + more) / (source + load + more); };
    expect_near(values, {expected(0), expected(1e3), expected(0)}, "random values");
}

// A waveform without times and without a DC value has its value at time 0 in the sweep, and takes
// its times from the transient of the .CONTROL block, in every reading of the netlist
TEST(DCParameterSweep, WaveformsWithoutTimes) {
    const std::string circuit = "\nR1 a b 1k\nR2 b 0 {r}\n.param r=1k\n.control\ndc param r 1k 3k 2k\n";
    expect_near(sweep("V1 a 0 PULSE(2 5)" + circuit + ".endc"), {1.0, 1.5}, "PULSE, no transient");
    for (const std::string waveform : {"PULSE(2 5)", "EXP(2 5)"}) {
        expect_near(sweep("V1 a 0 " + waveform + circuit + "tran 1n 10n\n.endc"), {1.0, 1.5}, waveform);
        expect_near(sweep("X1 a s" + circuit + "tran 1n 10n\n.endc\n.subckt s p\nV1 p 0 " + waveform + "\n.ends"),
                    {1.0, 1.5}, waveform + " in a subcircuit");
    }
}

TEST(DCParameterSweep, SweepsThatCannotBe) {
    // A sweep has one set of nodes
    solve(read(".param rl=1k\nV1 a 0 1\nR1 a b 1k\n.if (rl > 1.5k)\nR2 b c 1k\nR3 c 0 1k\n.else\nR2 b 0 1k\n.endif\n"
               ".dc param rl list 1k 2k"), ConvergenceStatus::NUMERICAL_ERROR);
    // Without PARAM the name is that of an element
    solve(read(kDivider + ".dc rl 1k 2k 1k"), ConvergenceStatus::NUMERICAL_ERROR);
    // A temperature is above 0 K at each value of a list
    solve(read(kDivider + ".dc temp list 27 -300 50"), ConvergenceStatus::NUMERICAL_ERROR);

    // A circuit that no netlist gave
    circuit::CircuitGraph circuit;
    circuit.add_voltage_source("V1", "a", "0", 1.0);
    circuit.add_resistor("R1", "a", "0", 1e3);
    DCSweepConfig config{.source_name = "rl", .stop_value = 1.0, .parameter = true};
    DCSweepResult result;
    EXPECT_EQ(solvers::DCSolver(circuit, SimulationConfig{}).solve_sweep(config, result),
              ConvergenceStatus::NUMERICAL_ERROR);

    // A value with which the netlist cannot be read is named
    const auto parsed = read(kDivider + "R9 b 0 1k SCALE={rl}\n.dc param rl 2k -1k -1k");
    try {
        solvers::DCSolver(*parsed.circuit, parsed.config).solve_sweep(parsed.config.dc_sweep, result);
        ADD_FAILURE() << "a SCALE of 0";
    } catch (const parser::ParseError& e) {
        EXPECT_NE(std::string(e.what()).find("rl = 0"), std::string::npos) << e.what();
    }
}
