// Copyright (c) 2027 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The .PARAM definitions of a netlist and of a subcircuit body give the same
// values in any order, and reading them takes a time in proportion to their
// number (util::solve_definitions, util::KnownParameters).

#include <gtest/gtest.h>

#include <algorithm>
#include <ctime>
#include <string>

#include "kirimaspice/parser/netlist_parser.hpp"

using namespace kirimaspice;

namespace {

Real parameter(const std::string& lines, const std::string& name) {
    parser::NetlistParser parser;
    const auto parsed = parser.parse_string("t\n" + lines + "V1 a 0 1\nR1 a 0 1k\n.op\n.end\n");
    return parsed.config.global_params.at(name);
}

std::string error_of(const std::string& lines) {
    try {
        (void)parameter(lines, "x");
    } catch (const parser::ParseError& e) {
        return std::to_string(e.line()) + ": " + e.what();
    }
    return {};
}

// p0 reads p1, p1 reads p2 and so on: the value of p0 is the number of them
std::string reversed_chain(int count) {
    std::string lines;
    for (int i = 0; i + 1 < count; ++i) lines += ".param p" + std::to_string(i) + "={p" + std::to_string(i + 1) + "+1}\n";
    return lines + ".param p" + std::to_string(count - 1) + "=1\n";
}

std::string numbers(int count) {
    std::string lines;
    for (int i = 0; i < count; ++i) lines += ".param p" + std::to_string(i) + "=" + std::to_string(i + 1) + "\n";
    return lines;
}

double seconds(const std::string& netlist) {
    double best = 1e9;
    for (int run = 0; run < 3; ++run) {
        parser::NetlistParser parser;
        const auto start = std::clock();
        (void)parser.parse_string(netlist);
        best = std::min(best, static_cast<double>(std::clock() - start) / CLOCKS_PER_SEC);
    }
    return best;
}

// Four times the lines take about four times as long. With a table of all
// names for each of them they took 16 times as long, and a reversed chain 64.
void expect_proportional(const std::string& few, const std::string& many) {
    const double one = seconds(few);
    EXPECT_LT(seconds(many), 10.0 * one + 0.2) << one;
}

std::string deck(const std::string& lines) { return "t\n" + lines + "V1 a 0 1\nR1 a 0 1k\n.op\n.end\n"; }
std::string deck_with_body(const std::string& lines) {
    return "t\n.subckt s a\n" + lines + "R1 a 0 {p0}\n.ends\nV1 a 0 1\nX1 a s\n.op\n.end\n";
}

}  // namespace

TEST(ParameterOrder, ADefinitionWaitsForThoseItReads) {
    EXPECT_DOUBLE_EQ(parameter(reversed_chain(50), "p0"), 50.0);
    EXPECT_DOUBLE_EQ(parameter(".param x={A*2}\n.param a=b+1\n.param B=3\n", "x"), 8.0);
    // The last definition of a name counts, in any case of its letters
    EXPECT_DOUBLE_EQ(parameter(".param x={a}\n.param a=1\n.param A=2\n", "x"), 2.0);
    // A number with letters behind it is no name, and a constant has its value
    EXPECT_DOUBLE_EQ(parameter(".param x={1k+pi}\n.param k=5\n.param pi=3\n", "x"), 1000.0 + 3.141592653589793);
}

TEST(ParameterOrder, AFunctionMayReadAParameterDefinedLater) {
    EXPECT_DOUBLE_EQ(parameter(".param x={f(2)}\n.func f(u) {u*gain}\n.param gain={g}\n.param g=5\n", "x"), 10.0);
    // ... which has the name of a function or of an argument
    EXPECT_DOUBLE_EQ(parameter(".param x={f(2)+f}\n.func f(u) {u+1}\n.param f={u}\n.param u=7\n", "x"), 10.0);
    // A branch that is not taken needs no value
    EXPECT_DOUBLE_EQ(parameter(".param x={f(2)}\n.func f(u) {u > 1 ? u : h(u)}\n.func h(u) {u*missing}\n", "x"), 2.0);
}

// A random parameter is drawn again wherever a definition after it reads it.
// A parameter with the name of a constant hides it only from those after it.
TEST(ParameterOrder, ADefinitionDoesNotWaitForAConstant) {
    int drawn = 0;
    RandomNumbers random;
    random.uniform = [] { return 0.5; };
    random.normal = [&drawn] { return static_cast<Real>(++drawn); };
    parser::NetlistParser parser;
    const auto parsed = parser.parse_string(
        "t\n.param x={pi}\n.param pi={agauss(1,0.1,1)}\nV1 a 0 1\nR1 a 0 1k\n.op\n.end\n", {}, random);
    EXPECT_DOUBLE_EQ(parsed.config.global_params.at("x"), 3.141592653589793);
    EXPECT_EQ(drawn, 1);
}

// A definition that fails with the numbers that it has drawn is not tried
// again with others, also where another definition waits for it.
TEST(ParameterOrder, AFailureIsNotTriedWithOtherNumbers) {
    int drawn = 0;
    RandomNumbers random;
    random.uniform = [] { return 0.5; };
    random.normal = [&drawn] { return drawn++ ? 1.0 : -1.0; };
    parser::NetlistParser parser;
    EXPECT_THROW((void)parser.parse_string("t\n.param x={sqrt(agauss(0,1,1))}\n.param y={x}\nV1 a 0 1\nR1 a 0 1k\n.op\n.end\n",
                                           {}, random),
                 parser::ParseError);
    EXPECT_EQ(drawn, 1);
}

TEST(ParameterOrder, TheErrorNamesTheDefinitionAtFault) {
    const auto undefined = error_of(".param x={y}\n.param y={z}\n.param z={missing+1}\n");
    EXPECT_NE(undefined.find("Error evaluating .PARAM z = {missing+1}"), std::string::npos) << undefined;
    EXPECT_NE(undefined.find("Undefined symbol: 'missing'"), std::string::npos) << undefined;
    EXPECT_TRUE(undefined.starts_with("4: ")) << undefined;
    const auto itself = error_of(".param a=1\n.param x={x+a}\n");
    EXPECT_NE(itself.find("Error evaluating .PARAM x = {x+a}"), std::string::npos) << itself;
    const auto circle = error_of(".param x={y}\n.param y={x}\n");
    EXPECT_NE(circle.find("Error evaluating .PARAM x = {y}"), std::string::npos) << circle;
}

TEST(ParameterOrder, TheTimeIsInProportionToTheNumber) {
    expect_proportional(deck(numbers(1000)), deck(numbers(4000)));
    expect_proportional(deck(reversed_chain(75)), deck(reversed_chain(300)));
    expect_proportional(deck_with_body(reversed_chain(75)), deck_with_body(reversed_chain(300)));
}
