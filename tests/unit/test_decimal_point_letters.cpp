// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// A scale factor, or R, in the place of the decimal point: 4k7 is 4.7k and
// 4R7 is 4.7 (docs/spec/NETLIST_CONVENTIONS.md, rule 1;
// util::with_decimal_point, which every number passes that is not one
// otherwise). The help of LTspice has 6K34 for 6.34K with each of its scale
// factors. ngspice-47 with ngbehavior=lt gives the same values for resistors
// and capacitors (run 2026-12-26: 4k7, 4R7, 1meg5, 1M5, 4K70, 2n2, 4u7), and
// without it drops the last digits; its expressions refuse such numbers.
// Before, they were errors on a line, and {4k7} was 40007.

#include <gtest/gtest.h>

#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "kirimaspice/devices/resistor.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/util/units.hpp"

using namespace kirimaspice;
using util::parse_value_with_unit;

namespace {

Real resistance(const parser::NetlistParseResult& parsed, const std::string& name) {
    return std::dynamic_pointer_cast<devices::Resistor>(parsed.circuit->get_device(name))->resistance();
}

}  // namespace

// The same double as the number written with its point
TEST(DecimalPointLetters, StandForThePoint) {
    const std::vector<std::pair<const char*, const char*>> pairs = {
        {"4k7", "4.7k"},     {"4K70", "4.70k"},   {"-4k7", "-4.7k"},  {"+4k7", "4.7k"},   {"4R7", "4.7"},
        {"0r47", "0.47"},    {"1M5", "1.5m"},     {"1meg5", "1.5meg"}, {"4Mil7", "4.7mil"}, {"2n2", "2.2n"},
        {"4u7", "4.7u"},     {"10p25", "10.25p"}, {"4f7", "4.7f"},    {"4a7", "4.7a"},    {"1g2", "1.2g"},
        {"1t2", "1.2t"},     {"4k7ohm", "4.7k"},  {"4k7Ohms", "4.7k"}, {"2n2F", "2.2n"},   {"3m3H", "3.3m"},
        {"1k5Hz", "1.5k"},   {" 4k7 ", "4.7k"},
    };
    for (const auto& [text, plain] : pairs) {
        EXPECT_DOUBLE_EQ(parse_value_with_unit(text), parse_value_with_unit(plain)) << text;
    }
}

// 4e7 and 4e3k keep their meaning, and what is neither stays an error
TEST(DecimalPointLetters, OtherTextIsNoSuchNumber) {
    EXPECT_DOUBLE_EQ(parse_value_with_unit("4e7"), 4e7);
    EXPECT_DOUBLE_EQ(parse_value_with_unit("4e3k"), 4e6);
    EXPECT_DOUBLE_EQ(parse_value_with_unit("100R"), 100.0);
    for (const char* text : {"1.2k3", ".5k3", "4.k7", "4e3k5", "3V3", "4kohm7", "4ma7", "10u2x", "2k2k", "1N4148x",
                             "2k2x4", "4k7.5", "4k7_a", "R47", "k7"}) {
        EXPECT_THROW(parse_value_with_unit(text), std::runtime_error) << text;
    }
}

TEST(DecimalPointLetters, ExpressionsReadThem) {
    EXPECT_EQ(util::expand_scale_factors("2*4k7+k7"), "2*4700+k7");
    EXPECT_EQ(util::expand_scale_factors("x4k7*1e3"), "x4k7*1e3");
    // One word with the number: not 0.00001 and then 2x, nor 3 and then V3
    for (const char* text : {"10u2x", "3V3", "1k.5", "4k7.5", "2x1", "0x10", "2k_x", "1.5.3k"}) {
        EXPECT_THROW(util::expand_scale_factors(text), std::runtime_error) << text;
    }
}

// On the lines of elements, .PARAM, .FUNC and .SUBCKT, in and out of braces;
// a parameter k7 is not the end of 4k7
TEST(DecimalPointLetters, NetlistsReadThem) {
    parser::NetlistParser parser;
    const auto parsed = parser.parse_string(
        "t\n.param p=4k7 q={2*4k7} k7=99\n.func f(x) {x*1k5}\nV1 a 0 4R7\n"
        "R1 a 0 4k7\nR2 a 0 {p}\nR3 a 0 {q}\nR4 a 0 {4k7}\nR5 a 0 {f(2)}\nX1 a 0 s r=2k2\n"
        "B1 b 0 V=V(a)*1k5\nR6 b 0 1k\n"
        ".subckt s x y r=1\nR1 x y {r}\nR2 x y {r+1k5}\nR3 x y 1meg5\n.ends\n.end\n");
    parsed.circuit->expand_all_subcircuits();
    const std::vector<std::pair<std::string, Real>> expected = {
        {"R1", 4700.0}, {"R2", 4700.0},    {"R3", 9400.0},    {"R4", 4700.0},
        {"R5", 3000.0}, {"X1.R1", 2200.0}, {"X1.R2", 3700.0}, {"X1.R3", 1.5e6}};
    for (const auto& [name, value] : expected) EXPECT_DOUBLE_EQ(resistance(parsed, name), value) << name;

    solvers::DCSolver solver(*parsed.circuit, parsed.config);
    DenseVector x;
    SolverStats stats;
    ASSERT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS);
    EXPECT_NEAR(x[parsed.circuit->get_node_id("b") - 1], 4.7 * 1500.0, 1e-9);
}

// Names of models, subcircuits and nodes that look like such numbers stay
// names: 1N4148, 2N3904, 4k7 and the node 1p8 of a supply of 1.8 V
TEST(DecimalPointLetters, NamesStayNames) {
    parser::NetlistParser parser;
    const auto parsed = parser.parse_string(
        "t\nV1 1p8 0 1.8\nR1 1p8 3n3 1k\nR2 3n3 0 1k\nB1 b 0 V=V(1p8,3n3)+V(1p8)\nR3 b 0 1k\n"
        "D1 0 1p8 1N4148\nQ1 1p8 0 0 2N3904\nX1 1p8 0 4k7\n"
        ".subckt 4k7 a b\nR1 a 2k2 3k\nR2 2k2 b 1k\n.ends\n"
        ".model 1N4148 D IS=1e-18\n.model 2N3904 NPN IS=1e-18\n.end\n");
    parsed.circuit->expand_all_subcircuits();
    solvers::DCSolver solver(*parsed.circuit, parsed.config);
    DenseVector x;
    SolverStats stats;
    ASSERT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS);
    const auto voltage = [&](const std::string& node) { return x[parsed.circuit->get_node_id(node) - 1]; };
    EXPECT_NEAR(voltage("3n3"), 0.9, 1e-6);
    EXPECT_NEAR(voltage("b"), 2.7, 1e-6);
    EXPECT_NEAR(voltage("x1.2k2"), 0.45, 1e-6);
}
