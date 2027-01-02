// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Numbers in expressions take SPICE's scale factors and units, as ngspice-47
// reads them (util::expand_scale_factors, which every expression passes
// before it is compiled): `.param r={2*1k}` is 2000, `{1k+1k}` on an element
// line 2000, and a B source's V(a)*1k 1000 V(a); ngspice-47 gives 1 mA and
// V(b) = 1000 V for the netlist below (run 2026-11-21). Names with digits
// (x1k) stay names. Before, the scale factors were undefined symbols.

#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/util/expression_operators.hpp"
#include "kirimaspice/util/units.hpp"

using namespace kirimaspice;

TEST(ExpressionScaleFactors, NumbersAreWrittenAsTheirValues) {
    EXPECT_EQ(util::expand_scale_factors("2*1k"), "2*1000");
    EXPECT_EQ(util::expand_scale_factors("1.5meg+x1k"), "1500000+x1k");
    EXPECT_EQ(util::expand_scale_factors("V(n1)*1e3+2.5"), "V(n1)*1e3+2.5");
    EXPECT_NEAR(std::stod(util::expand_scale_factors("10uF")), 1e-5, 1e-20);
}

TEST(ExpressionScaleFactors, NetlistExpressionsReadThem) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string(
        "t\n.param r={2*1k} x1k=3\nV1 a 0 1\nR1 a 0 {r}\nB1 b 0 V={V(a)*1k}\nR2 b 0 1meg\n"
        "R3 a 0 {1k+1k}\nR4 c 0 {x1k*1k}\n.end\n");
    EXPECT_DOUBLE_EQ(parsed.config.global_params.at("r"), 2000.0);
    solvers::DCSolver solver(*parsed.circuit, parsed.config);
    DenseVector x;
    SolverStats stats;
    ASSERT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS);
    EXPECT_NEAR(x[parsed.circuit->get_node_id("b") - 1], 1000.0, 1e-9);
    for (std::uint32_t i = 0; i < x.size(); ++i) {
        if (parsed.circuit->unknown_name(i) == "I(V1)") {
            EXPECT_NEAR(x[i], -1e-3, 1e-12);
        }
    }
}

// The operators of SPICE that ExprTk has not, or reads otherwise
TEST(SpiceOperators, AreWrittenAsExprTkReadsThem) {
    const std::vector<std::pair<std::string, std::string>> pairs = {
        {"a**2", "a^2"},
        {"2^3^x", "(2^3)^x"},
        {"2 ** 3 ** x", "(2^ 3)^ x"},
        {"-a^2", "-a^2"},
        {"2^-a^3", "2^(-a^3)"},
        {"2^-a", "2^(-a)"},
        {"2^!a", "2^(not(a))"},
        {"!a", "not(a)"},
        {"!0 + 2", "not(0) + 2"},
        {"!!a", "not(not(a))"},
        {"!(a>1)", "not((a>1))"},
        {"a&&b||c", "a and b or c"},
        {"a!=b", "a!=b"},
        {"a<>b", "a<>b"},
        {"!f(x)^2", "not(f(x)^2)"},
        {"f(a**2, b^2^3)*c", "f(a^2, (b^2)^3)*c"},
        {"1.5e-3**2", "1.5e-3^2"},
        {"1e3-2", "1e3-2"},
        {"2e-a", "2e-a"},
        {"5mV+a", "5mV+a"},
        {"(a+b)**2", "(a+b)^2"},
        {"a)", "a)"},
        {"(a", "(a"},
        {"", ""},
        {"a ? b : c", "a ? b : c"},
        {"a*-b", "a*-b"},
        {"^2", "^2"},
        {"!", "not()"},
        {"x := {a}", "x := {a}"},
        {"1.e3+2", "1.e3+2"},
    };
    for (const auto& [written, expected] : pairs) {
        EXPECT_EQ(util::SpiceOperators::translate(written), expected) << written;
    }
}

// PSpice's ~ is the same as !. ngspice-47 gives these values with
// ngbehavior=psa (run 2027-01-02); ExprTk alone takes ~(x) for x.
TEST(SpiceOperators, TildeIsNot) {
    const std::vector<std::pair<std::string, double>> values = {
        {"~(V(a)==3)", 0.0}, {"~(V(a)==3)+5", 5.0}, {"~V(n)", 1.0}, {"~V(n)+5", 6.0}, {"~V(n)*3", 3.0},
        {"~~V(a)", 1.0}, {"-~V(n)", -1.0}, {"5-~V(n)", 4.0}, {"~V(n)^2", 1.0}, {"2^~V(n)", 2.0},
        {"~ (V(a)>5)", 1.0}, {"~V(a)>1", 0.0}, {"~(V(a)>1)|(V(n)==0)", 1.0}, {"IF(~(V(a)>1)&(V(n)==0),1,2)", 2.0},
    };
    std::string netlist = "t\nV1 a 0 3\nV2 n 0 0\nR1 a n 1k\n";
    for (std::size_t k = 0; k < values.size(); ++k) {
        netlist += "E" + std::to_string(k) + " o" + std::to_string(k) + " 0 VALUE={" + values[k].first + "}\n";
    }
    parser::NetlistParser parser;
    auto parsed = parser.parse_string(netlist + ".param p={~0+2}\n.end\n");
    EXPECT_DOUBLE_EQ(parsed.config.global_params.at("p"), 3.0);
    solvers::DCSolver solver(*parsed.circuit, parsed.config);
    DenseVector x;
    SolverStats stats;
    ASSERT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS);
    for (std::size_t k = 0; k < values.size(); ++k) {
        EXPECT_NEAR(x[parsed.circuit->get_node_id("o" + std::to_string(k)) - 1], values[k].second, 1e-12)
            << values[k].first;
    }
    EXPECT_EQ(util::PowersFromTheRight::bracketed("2^~x^3"), "2^(~x^3)");
}

// In commands and bare expressions of .PRINT. Only powers in a row get
// brackets; the names of nodes and the expression of par('...') stay as they are.
TEST(PowersFromTheRight, HaveBrackets) {
    const std::vector<std::pair<std::string, std::string>> pairs = {
        {"2^3^2", "2^(3^2)"},
        {"2**3**x", "2**(3**x)"},
        {"2 ^ 3 ^ x - 1", "2 ^ (3 ^ x) - 1"},
        {"a^b^c^d", "a^(b^(c^d))"},
        {"2^-x^3", "2^(-x^3)"},
        {"2^-2^-1", "2^(-2^-1)"},
        {"-x^2", "-x^2"},
        {"2*3^2/x^2", "2*3^2/x^2"},
        {"(2^3)^2", "(2^3)^2"},
        {"1.5e-3^2^2", "1.5e-3^(2^2)"},
        {"2^1e-3^2", "2^(1e-3^2)"},
        {"f(x^2^3, y)^2", "f(x^(2^3), y)^2"},
        {"v(a^b^c)^2^3", "v(a^b^c)^(2^3)"},
        {"dc1.v(b)[1]^2^3", "dc1.v(b)[1]^(2^3)"},
        {"2^v(b)[k^2^3]^2", "2^(v(b)[k^(2^3)]^2)"},
        {"2^@m1[gm]^2", "2^(@m1[gm]^2)"},
        {"par('x^2^3')^2^3", "par('x^2^3')^(2^3)"},
        {"im(v(b)^2^3)", "im(v(b)^(2^3))"},
        {"{2^3^2}", "{2^(3^2)}"},
        {"x^2^3 gt 1", "x^(2^3) gt 1"},
        {"(2^3^2", "(2^(3^2)"},
        {"2)^3^2", "2)^3^2"},
        {"2^3^", "2^(3^)"},
        {"", ""},
    };
    for (const auto& [written, expected] : pairs) {
        EXPECT_EQ(util::PowersFromTheRight::bracketed(written), expected) << written;
        EXPECT_EQ(util::PowersFromTheRight::bracketed(expected), expected) << "again " << written;
    }
}

// Values of ngspice-47 (run 2026-12-24), but for table(), a function of this
// program: pwl() goes on beyond its points, and table() ends in their values
TEST(SpiceFunctions, InBraces) {
    const std::vector<std::pair<std::string, double>> values = {
        {"-a**2", -0.49}, {"2^3^a", 4.28709385}, {"ln(a)", -0.356674944}, {"int(-c*0.9)", -1.0},
        {"nint(2.5)", 2.0}, {"nint(3.5)", 4.0}, {"arctan(c)", 1.107148718}, {"a || 0 && 0", 1.0},
        {"!a", 0.0}, {"-a+!0", 0.3}, {"sqr(a)", 0.49}, {"pwr(-a,3)", 0.343}, {"ternary_fcn(a,1,2)", 1.0},
        {"u(a)+u(-a)+u(0)", 1.5}, {"u2(a)+u2(c)+u2(-a)", 1.7}, {"uramp(a)+uramp(-a)", 0.7},
        {"pwl(c,0,0,1,5)", 10.0}, {"table(c,0,0,1,5)", 5.0}, {"table(a,1,0,0,1)", 0.3},
    };
    std::string netlist = "t\n.param a=0.7 c=2\nV1 q 0 1\nR0 q 0 1\n";
    for (std::size_t k = 0; k < values.size(); ++k) {
        netlist += ".param p" + std::to_string(k) + "={" + values[k].first + "}\n";
    }
    parser::NetlistParser parser;
    const auto parsed = parser.parse_string(netlist + ".end\n");
    for (std::size_t k = 0; k < values.size(); ++k) {
        EXPECT_NEAR(parsed.config.global_params.at("p" + std::to_string(k)), values[k].second, 1e-8) << values[k].first;
    }
    EXPECT_THROW((void)parser::NetlistParser().parse_string("t\nR1 a 0 {(0-1)^0.5}\n.end\n"), std::exception);
}
