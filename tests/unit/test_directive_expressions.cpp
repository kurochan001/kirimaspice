// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Expressions in braces or quotes on the lines of the analyses, .OPTIONS and
// others: evaluate_directive_values writes their values into the text before
// the line is read, as ngspice-47 does (run 2026-12-25).

#include <gtest/gtest.h>

#include <string>

#include "kirimaspice/parser/netlist_parser.hpp"

using namespace kirimaspice;

namespace {

parser::NetlistParseResult read(const std::string& lines) {
    parser::NetlistParser parser;
    return parser.parse_string("t\nV1 in 0 DC 1 AC 1 DISTOF1 1m\nR1 in out {r}\nC1 out 0 1u\n" + lines +
                               "\n.func twice(x) {2*x}\n.param r=1k c=1u tau={r*c} n=5 f=1k v=2\n.end\n");
}

/// The message of the error that the lines give
std::string error_of(const std::string& lines) {
    try {
        read(lines);
    } catch (const parser::ParseError& e) {
        return std::to_string(e.line()) + ": " + e.what();
    }
    return "none";
}

}  // namespace

TEST(DirectiveExpressions, Analyses) {
    for (const std::string line : {".tran {tau/100} { 5 * tau } {tau} {tau/200}", ".tran 'tau/100' '5*tau' 'tau' 'tau/200'"}) {
        const auto config = read(line).config;
        EXPECT_DOUBLE_EQ(config.transient.initial_step, 1e-5) << line;
        EXPECT_DOUBLE_EQ(config.transient.end_time, 5e-3) << line;
        EXPECT_DOUBLE_EQ(config.transient.start_time, 1e-3) << line;
        EXPECT_DOUBLE_EQ(config.transient.max_step, 5e-6) << line;
    }
    const auto dc = read(".dc V1 {-v} {twice(v)} {v/4}").config.dc_sweep;
    EXPECT_EQ(dc.start_value, -2.0);
    EXPECT_EQ(dc.stop_value, 4.0);
    EXPECT_EQ(dc.step_value, 0.5);
    const auto ac = read(".ac dec {twice(n)} {f} {f*1k}").config.ac;
    EXPECT_EQ(ac.num_points, 10u);
    EXPECT_EQ(ac.start_freq, 1e3);
    EXPECT_EQ(ac.stop_freq, 1e6);
    const auto several = read(".noise v(out) V1 dec {n} 1 {f}\n.disto dec {n} 1 {f}\n.tran 1u 1m\n.four {f/2} v(out) par({v(out)*2})").config;
    EXPECT_EQ(several.noise.sweep.stop_freq, 1e3);
    EXPECT_EQ(several.distortion.sweep.num_points, 5u);
    EXPECT_EQ(several.fourier.fundamental_freq, 500.0);
    EXPECT_EQ(several.fourier.signals.at(1), "par({v(out)*2})");  // an expression of signals stays
}

TEST(DirectiveExpressions, OptionsTemperatureAndConditions) {
    const auto config = read(".options reltol={1/twice(1000)} tnom={20+v} itl1={n*20}\n.temp {n*10}\n.ic v(out)={v/4}\n.nodeset v(in)={v}").config;
    EXPECT_DOUBLE_EQ(config.dc.reltol, 5e-4);
    EXPECT_DOUBLE_EQ(config.nominal_temperature_celsius.value(), 22.0);
    EXPECT_DOUBLE_EQ(config.temp_sweep.temperatures.at(0), 323.15);
    EXPECT_EQ(config.ic.at("out"), 0.5);
    EXPECT_EQ(config.nodeset.at("in"), 2.0);
    EXPECT_NEAR(read(".options temp={n*10}").config.temperature, 323.15, 1e-9);
    // Of several branches only the one taken is evaluated
    EXPECT_DOUBLE_EQ(read(".if (v > 1)\n.tran 1u {tau}\n.else\n.tran 1u {unknown}\n.endif").config.transient.end_time, 1e-3);
}

TEST(DirectiveExpressions, TheParameterOfTheCallerCounts) {
    parser::NetlistParser parser;
    const std::string netlist = "t\nV1 a 0 1\nR1 a 0 1k\n.param stop=1m\n.tran 1u {stop}\n.end\n";
    EXPECT_DOUBLE_EQ(parser.parse_string(netlist, {{"stop", 2e-3}}).config.transient.end_time, 2e-3);
}

TEST(DirectiveExpressions, ErrorsNameTheLineAndTheText) {
    EXPECT_EQ(error_of(".op\n.tran 1u {tstop}").substr(0, 34), "6: .TRAN: cannot evaluate {tstop}:");
    // A name without braces is no number, as in ngspice-47
    EXPECT_EQ(error_of(".op\n.op\n.dc V1 0 v 1"), "7: Invalid number format: 'v' has no digits");
}
