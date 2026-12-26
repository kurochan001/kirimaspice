// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The commands of a .CONTROL block compute with the results of the analysis
// before them (src/parser/control_results.cpp): v(b)[3], length(v(b)), the
// measures of meas, and whole waveforms, let p=v(a)*i(V1), ranges of them,
// v(b)[2,4], and rows of numbers, vector(5). The rules, which point an index names and what outlasts an
// analysis, are those of ngspice-47 (run 2026-12-26); the values are those of
// the divider and of the RC circuit, computed here.

#include <gtest/gtest.h>

#include <cmath>
#include <complex>
#include <memory>
#include <numbers>
#include <sstream>
#include <string>
#include <vector>

#include <fmt/format.h>
#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/spdlog.h>

#include "kirimaspice/devices/device.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/requested_analysis.hpp"

using namespace kirimaspice;

namespace {

// v(b) is half of v(a) at DC
const std::string kDivider = "t\nV1 a 0 DC 1 AC 1\nR1 a b 1k\nR2 b 0 1k\nC1 b 0 1n\n";

class Commands {
public:
    explicit Commands(const std::string& commands, const std::string& circuit = kDivider,
                      const std::unordered_map<std::string, Real>& parameters = {}) {
        std::ostringstream log;
        const auto before = spdlog::default_logger();
        auto logger = std::make_shared<spdlog::logger>("test", std::make_shared<spdlog::sinks::ostream_sink_st>(log));
        logger->set_pattern("%v");
        logger->set_level(spdlog::level::warn);
        spdlog::set_default_logger(logger);
        try {
            parsed = parser::NetlistParser().parse_string(circuit + ".control\n" + commands + "\n.endc\n.end\n", parameters);
        } catch (...) {
            spdlog::set_default_logger(before);
            throw;
        }
        spdlog::set_default_logger(before);
        messages = log.str();
    }

    /// What the commands print and echo wrote, from the first to the last
    std::string text() const {
        const auto& sweeps = parsed.config.control_sweeps;
        std::string all = sweeps.first_text;
        for (const auto& reading : sweeps.before_reset) {
            for (const auto& request : reading.config->control_sweeps.order) all += request.text;
        }
        for (const auto& request : sweeps.order) all += request.text;
        return all;
    }
    const std::vector<AnalysisRequest>& order() const { return parsed.config.control_sweeps.order; }
    Real variable(const std::string& name) const { return parsed.config.control_block->variables.at(name); }
    bool has(const std::string& name) const { return parsed.config.control_block->variables.contains(name); }

    parser::NetlistParseResult parsed;
    std::string messages;
};

std::string printed(const std::string& commands) { return Commands(commands).text(); }

}  // namespace

// The points of the sweep are 0, 1, ... 10 V, and v(b) is half of them
TEST(ControlResults, PointsOfAWaveform) {
    EXPECT_EQ(printed("dc V1 0 10 1\nprint v(b)[3] v(a,b)[4] i(V1)[2]"), "v(b)[3] = 1.5\nv(a,b)[4] = 2\ni(V1)[2] = -0.001\n");
    EXPECT_EQ(printed("dc V1 0 10 1\nprint (v(a)-v(b))[4]\nprint abs(v(b)-4)[2]"), "(v(a)-v(b))[4] = 2\nabs(v(b)-4)[2] = 3\n");
    EXPECT_EQ(printed("dc V1 0 10 1\nprint v(b)[3]*2 + v(a)[2] - 1"), "v(b)[3]*2+v(a)[2]-1 = 4\n");
    EXPECT_EQ(printed("dc V1 0 10 1\nprint length(v(b)) v(b)[length(v(b))-1]"), "length(v(b)) = 11\nv(b)[length(v(b))-1] = 5\n");
    // An index of another index, and one of a number
    EXPECT_EQ(printed("dc V1 0 10 1\nprint v(b)[v(b)[4]]\nprint v(b)[3][0]"), "v(b)[v(b)[4]] = 1\nv(b)[3][0] = 1.5\n");
    // The blank before the bracket
    EXPECT_EQ(printed("dc V1 0 10 1\nprint v(b) [3]"), "v(b)[3] = 1.5\n");
}

TEST(ControlResults, TheNearestPoint) {
    const Commands commands("dc V1 0 10 1\nprint v(b)[1.4] v(b)[1.5] v(b)[2.5]");
    EXPECT_EQ(commands.text(), "v(b)[1.4] = 0.5\nv(b)[1.5] = 1\nv(b)[2.5] = 1.5\n");
    EXPECT_EQ(commands.messages, "");
    const Commands outside("dc V1 1 10 1\nprint v(b)[99] v(b)[-1]");
    EXPECT_EQ(outside.text(), "v(b)[99] = 5\nv(b)[-1] = 0.5\n");
    EXPECT_EQ(outside.messages, "v(b)[99]: there is no point 99, the last is 9\nv(b)[-1]: there is no point -1, the first is 0\n");
}

TEST(ControlResults, VariablesHoldTheNumbers) {
    const Commands commands("dc V1 0 10 1\nlet x = v(b)[3]\nlet i = 4\nlet y = v(b)[i+1] + x\nprint x y v(b)[$&i]\nprint x*2");
    EXPECT_DOUBLE_EQ(commands.variable("x"), 1.5);
    EXPECT_DOUBLE_EQ(commands.variable("y"), 4.0);
    EXPECT_EQ(commands.text(), "x = 1.5\ny = 4\nv(b)[4] = 2\nx*2 = 3\n");
    EXPECT_EQ(commands.messages, "");
}

TEST(ControlResults, ConditionsAndLoops) {
    EXPECT_EQ(printed("dc V1 0 10 1\nif v(b)[3] > 1\necho yes\nelse\necho no\nend"), "yes\n");
    EXPECT_EQ(printed("dc V1 0 10 1\nif not (v(b)[3] gt 1)\necho yes\nelse\necho no\nend"), "no\n");
    // Words beside a value: 0.5 gt 1 is not 0.5g and more
    EXPECT_EQ(printed("dc V1 0 10 1\nlet a = v(b)[1]gt 1\nlet b = v(b)[3]gt 1\nprint a b"), "a = 0\nb = 1\n");
    // The first point above 2 V
    EXPECT_EQ(printed("dc V1 0 10 1\nlet k = 0\nwhile v(b)[k] le 2\nlet k = k + 1\nend\nprint k"), "k = 5\n");
    // An analysis in each round: R2 doubles until v(b) is above 0.85 V, at 8 kOhm
    EXPECT_EQ(printed("let r = 1k\nlet b = 0\nwhile b < 0.85\nlet r = r*2\nalter R2 = r\nop\nlet b = v(b)\nend\nprint r"), "r = 8000\n");
}

// An alteration counts for the analyses behind it alone, whenever their result is read
TEST(ControlResults, AlterWithAResult) {
    const Commands commands("op\nalter R2 = 3k\nlet before = v(b)\nop\nlet after = v(b)\nalter R1 = 2k*after");
    EXPECT_NEAR(commands.variable("before"), 0.5, 1e-9);
    EXPECT_NEAR(commands.variable("after"), 0.75, 1e-9);
    EXPECT_NEAR(*commands.parsed.circuit->get_device("R1")->get_parameter("resistance"), 1500.0, 1e-5);
    EXPECT_NEAR(*commands.parsed.circuit->get_device("R2")->get_parameter("resistance"), 3000.0, 1e-9);
}

// After op a signal is a number itself
TEST(ControlResults, OneOperatingPoint) {
    const Commands commands("op\nlet d = v(a) - v(b)\nlet n = length(v(b))\nif v(b) > 0.4\necho above\nend");
    EXPECT_NEAR(commands.variable("d"), 0.5, 1e-9);
    EXPECT_EQ(commands.variable("n"), 1.0);
    EXPECT_EQ(commands.text(), "above\n");
}

// The points of the inner sweep, 0, 1 and 2 V, for V2 = 0 and then for V2 = 1 V
TEST(ControlResults, NestedSweep) {
    const Commands commands("dc V1 0 2 1 V2 0 1 1\nprint v(b)[4] length(v(b))", "t\nV1 a 0 0\nV2 c 0 0\nR1 a b 1k\nR2 b c 1k\n");
    EXPECT_EQ(commands.text(), "v(b)[4] = 1\nlength(v(b)) = 6\n");
}

// v(b) = 1/2 / (1 + j w 500 Ohm 1 nF)
TEST(ControlResults, PartsInAC) {
    const Commands commands("ac lin 3 100k 300k\nlet m = vm(b)[1]\nlet db = vdb(b)[1]\nlet p = vp(b)[1]\nlet re = vr(b)[1]\n"
                            "let im = vi(b)[1]\nlet f = frequency[1]\nlet m2 = mag(v(b)[1])\nprint v(b)[1]\nlet g = v(b)[1]");
    const Complex b = 0.5 / Complex(1.0, 2.0 * std::numbers::pi * 200e3 * 500.0 * 1e-9);
    EXPECT_NEAR(commands.variable("m"), std::abs(b), 1e-9);
    EXPECT_NEAR(commands.variable("m2"), std::abs(b), 1e-9);
    EXPECT_NEAR(commands.variable("db"), 20.0 * std::log10(std::abs(b)), 1e-7);
    EXPECT_NEAR(commands.variable("p"), std::arg(b), 1e-9);
    EXPECT_NEAR(commands.variable("re"), b.real(), 1e-9);
    EXPECT_NEAR(commands.variable("im"), b.imag(), 1e-9);
    EXPECT_DOUBLE_EQ(commands.variable("f"), 200e3);
    double re = 0, im = 0;
    ASSERT_EQ(std::sscanf(commands.text().c_str(), "v(b)[1] = %lf,%lf", &re, &im), 2) << commands.text();
    EXPECT_NEAR(re, b.real(), 1e-6);
    EXPECT_NEAR(im, b.imag(), 1e-6);
    // g is complex: it is not among the real variables, and no error
    EXPECT_FALSE(commands.has("g"));
    EXPECT_EQ(commands.messages, "");
}

namespace {

// v(b) rises to 1 V with the time constant 1 us, from the end of a step of 1 ps on
const std::string kStep = "t\nV1 a 0 PULSE(0 1 0 1p 1p 1 2)\nR1 a b 1k\nC1 b 0 1n\n.options reltol=1e-6\n";

}  // namespace

TEST(ControlResults, TransientAndItsMeasures) {
    const Commands commands("tran 2n 5u\nmeas tran t50 when v(b)=0.5\nlet f = 1/t50\nprint t50\nif t50 > 0.5u\necho slow $&t50\nend\n"
                            "let last = time[length(time)-1]\nlet at = v(b)[length(time)-1]", kStep);
    EXPECT_NEAR(commands.variable("f"), 1.0 / (std::numbers::ln2 * 1e-6), 100.0);
    EXPECT_NEAR(commands.variable("last"), 5e-6, 1e-15);
    EXPECT_NEAR(commands.variable("at"), 1.0 - std::exp(-5.0), 1e-5);
    double t50 = 0;
    ASSERT_EQ(std::sscanf(commands.text().c_str(), "t50 = %lf", &t50), 1) << commands.text();
    EXPECT_NEAR(t50, std::numbers::ln2 * 1e-6, 1e-10);
    EXPECT_NE(commands.text().find("\nslow 6.93"), std::string::npos) << commands.text();
    EXPECT_EQ(commands.messages, "");
}

// Each analysis has its own measures, and let gives one of them another value. A name
// that the analysis has no measure of is the variable, which keeps its last value.
TEST(ControlResults, MeasuresBelongToTheirAnalysis) {
    const Commands commands("let m = 7\ndc V1 0 4 1\nmeas dc m max v(b)\nlet first = m\nlet m = m + 1\nlet second = m\n"
                            "dc V1 0 8 1\nlet third = m\nmeas dc m max v(b)\nlet fourth = m\nsetplot dc1\nprint v(b)[4]\nop\nlet fifth = m");
    EXPECT_DOUBLE_EQ(commands.variable("first"), 2.0);
    EXPECT_DOUBLE_EQ(commands.variable("second"), 3.0);
    EXPECT_DOUBLE_EQ(commands.variable("third"), 3.0);
    EXPECT_DOUBLE_EQ(commands.variable("fourth"), 4.0);
    EXPECT_DOUBLE_EQ(commands.variable("fifth"), 4.0);
    EXPECT_EQ(commands.text(), "v(b)[4] = 2\n");
}

// A measure gives its value to the variable from before the first analysis that has its name
TEST(ControlResults, AMeasureOfAConstant) {
    const Commands commands("let c = 9\ndc V1 0 4 1\nmeas dc c max v(b)\nop\nlet y = c\nprint c\necho $&c\nif c < 3\necho measured\nend");
    EXPECT_EQ(commands.messages, "");
    EXPECT_DOUBLE_EQ(commands.variable("y"), 2.0);
    EXPECT_DOUBLE_EQ(commands.variable("c"), 2.0);
    EXPECT_EQ(commands.text(), "c = 2\n2\nmeasured\n");
    // From then on let changes the same variable, whatever plot reads it
    EXPECT_EQ(printed("let c = 9\ndc V1 0 4 1\nmeas dc c max v(b)\nlet c = c+1\necho $&c\ndc V1 0 8 1\necho $&c\nlet d = c\nprint d c\n"
                      "let c = 5\nsetplot dc1\nprint c dc1.c\necho $&c"),
              "3\n3\nd = 3\nc = 3\nc = 5\ndc1.c = 5\n5\n");
    // Each of a loop, a second one of the same plot, and one over a complex number
    EXPECT_EQ(printed("let c = 9\nforeach stop 4 8\ndc V1 0 $stop 1\nmeas dc c max v(b)\nend\nop\nprint c"), "c = 4\n");
    EXPECT_EQ(printed("let c = 9\ndc V1 0 4 1\nmeas dc c max v(b)\nmeas dc c min v(b)\nop\nprint c+1"), "c+1 = 1\n");
    EXPECT_EQ(printed("let c = (1,2)\ndc V1 0 4 1\nmeas dc c max v(b)\nop\nprint c"), "c = 2\n");
}

// The variable of a plot ends where a measure takes its name
TEST(ControlResults, AMeasureOverAVariable) {
    const std::string sweep = "dc V1 0 4 1\nlet x = 7\nmeas dc x max v(b)\n";
    EXPECT_EQ(printed(sweep + "print x\nop\nprint dc1.x"), "x = 2\ndc1.x = 2\n");
    const Commands behind(sweep + "op\nlet y = x\nif x > 1\necho no\nend\necho <$&x>");
    EXPECT_FALSE(behind.has("x"));
    EXPECT_FALSE(behind.has("y"));
    EXPECT_NE(behind.messages.find("LET command failed for 'y'"), std::string::npos);
    EXPECT_NE(behind.messages.find("IF condition evaluation failed"), std::string::npos);
    EXPECT_EQ(behind.text(), "<>\n");
    // That of the plot before stays there
    EXPECT_EQ(printed("dc V1 0 4 1\nlet x = 7\ndc V1 0 8 1\nlet x = 8\nmeas dc x max v(b)\nprint x\nsetplot dc1\nprint x x+1"), "x = 4\nx = 7\nx+1 = 8\n");
    // A complex one, the number of foreach, and a parameter, which has its name back
    EXPECT_FALSE(Commands("dc V1 0 4 1\nlet x = (1,2)\nmeas dc x max v(b)\nop\nlet y = x").has("y"));
    EXPECT_FALSE(Commands("dc V1 0 4 1\nforeach x 7 8\nmeas dc x max v(b)\nend\nop\nlet y = x").has("y"));
    EXPECT_DOUBLE_EQ(Commands(sweep + "op\nlet y = x", "t\n.param x=11\nV1 a 0 1\nR1 a b 1k\nR2 b 0 1k\n").variable("y"), 11.0);
}

// A measure that fails leaves the variable its value for the next analysis
TEST(ControlResults, AFailedMeasureOverAVariable) {
    const Commands commands("let c = 9\ndc V1 0 4 1\nlet x = 7\nmeas dc c when v(b)=9\nmeas dc x when v(b)=9\nprint c x\nop\nlet y = c\nlet z = x\necho $&c");
    EXPECT_EQ(commands.messages, "print c: the measure c failed; left out\nprint x: the measure x failed; left out\n");
    EXPECT_DOUBLE_EQ(commands.variable("y"), 9.0);
    EXPECT_DOUBLE_EQ(commands.variable("z"), 7.0);
    EXPECT_EQ(commands.text(), "9\n");
    EXPECT_EQ(printed("let c = 9\ndc V1 0 4 1\nmeas dc c when v(b)=9\nlet c = 3\nprint c\nop\necho $&c"), "c = 3\n3\n");
}

TEST(ControlResults, AMeasureThatFails) {
    const Commands commands("dc V1 0 4 1\nmeas dc high when v(b)=9\nlet x = high\nprint high\nprint v(b)[1]");
    EXPECT_FALSE(commands.has("x"));
    EXPECT_EQ(commands.text(), "v(b)[1] = 0.5\n");
    EXPECT_EQ(commands.messages, "LET command failed for 'x': the measure high failed\nprint high: the measure high failed; left out\n");
}

TEST(ControlResults, WhatIsNoNumber) {
    const auto message = [](const std::string& command) { return Commands("dc V1 0 4 1\n" + command).messages; };
    EXPECT_EQ(message("let w = v(b)"), "");  // a waveform
    EXPECT_EQ(message("let w = v(b)[1,3]"), "");  // three points of it
    EXPECT_EQ(message("let w[2] = 1"), "LET command failed for 'w[2]': there is no variable w: let w=vector(5) or unitvec(5) makes one with 5 points\n");
    EXPECT_EQ(message("print dc2.v(b)[1]"), "print dc2.v(b)[1]: no analysis before the command has the plot dc2 (dc1); left out\n");
    EXPECT_EQ(message("let w = v(zz)[1]"), "LET command failed for 'w': the analysis has no signal v(zz)\n");
    EXPECT_NE(message("print v(b)[zz]").find("zz"), std::string::npos);
    EXPECT_NE(message("print length(zz)").find("zz"), std::string::npos);
    EXPECT_EQ(message("let w = v(b)[1]v(b)[2]"), "LET command failed for 'w': no operator stands between v(b)[1] and v(b)[2]\n");
    EXPECT_EQ(message("let w = v(b)[1] 2"), "LET command failed for 'w': no operator stands between v(b)[1] and 2\n");
    EXPECT_EQ(Commands("let w = v(b)[1]").messages, "LET command failed for 'w': there is no analysis before the command\n");
    EXPECT_EQ(Commands("tf v(b) V1\nlet w = v(b)[1]").messages,
              "LET command failed for 'w': the commands read results of op, dc, tran and ac, not of tf1\n");
}

// Only a command that needs it runs the analysis at once, and the program has its result then
TEST(ControlResults, TheResultIsKept) {
    const Commands commands("op\nprint v(b)\ndc V1 0 4 1\nprint v(b)\nlet x = v(b)[1]\nlet y = v(b)[2]\nac lin 1 1k 1k\nprint vm(b)");
    ASSERT_EQ(commands.order().size(), 3u);
    EXPECT_EQ(commands.order()[0].result, nullptr);
    ASSERT_NE(commands.order()[1].result, nullptr);
    EXPECT_EQ(commands.order()[1].result->status, ConvergenceStatus::SUCCESS);
    EXPECT_EQ(std::get<DCSweepResult>(commands.order()[1].result->values).points.size(), 5u);
    EXPECT_EQ(commands.order()[2].result, nullptr);
    EXPECT_EQ(commands.text(), "");
    EXPECT_EQ(commands.parsed.config.output.print_dc_signals, std::vector<std::string>{"v(b)"});
}

// The commands end where an analysis fails that they need: the program ends there too
TEST(ControlResults, AnAnalysisThatFails) {
    const Commands commands("echo before\nop\nlet x = v(a)\necho behind\nop", "t\nV1 a 0 1\nV2 a 0 2\nR1 a 0 1k\n");
    ASSERT_EQ(commands.order().size(), 1u);
    ASSERT_NE(commands.order()[0].result, nullptr);
    EXPECT_NE(commands.order()[0].result->status, ConvergenceStatus::SUCCESS);
    EXPECT_EQ(commands.text(), "before\n");
}

// Each line stands behind the analysis before it, also over a reset
TEST(ControlResults, WhereTheLinesStand) {
    const Commands commands("echo first\nop\necho op\nalterparam r=3k\nreset\necho still op\ndc V1 0 2 1\nprint v(b)[2]",
                            "t\n.param r=1k\nV1 a 0 1\nR1 a b 1k\nR2 b 0 {r}\n");
    const auto& sweeps = commands.parsed.config.control_sweeps;
    EXPECT_EQ(sweeps.first_text, "first\n");
    ASSERT_EQ(sweeps.before_reset.size(), 1u);
    EXPECT_EQ(sweeps.before_reset[0].config->control_sweeps.order[0].text, "op\nstill op\n");
    EXPECT_EQ(sweeps.order[0].text, "v(b)[2] = 1.5\n");
    // The last sp takes the place of the one before it, whose lines stay
    const Commands ports("op\nsp lin 1 1k 1k\necho one\nsp lin 1 2k 2k\necho two",
                         "t\nV1 a 0 0 portnum 1 z0 50\nR1 a b 50\nV2 b 0 0 portnum 2 z0 50\n");
    ASSERT_EQ(ports.order().size(), 2u);
    EXPECT_EQ(ports.order()[0].text, "one\n");
    EXPECT_EQ(ports.order()[1].text, "two\n");
}

TEST(ControlResults, Echo) {
    const Commands commands("let x = 1/3\nlet big = 1e10\nforeach r 1k 2k\necho r is $r\nend\necho \"a  b\" c   d\necho 'x' $&x end\n"
                            "echo one $&nosuch two\necho out_{$r}.txt\necho\necho -n no\necho  end\necho $&big");
    EXPECT_EQ(commands.text(), "r is 1k\nr is 2k\na  b c d\nx 0.333333 end\none two\nout_2k.txt\n\nnoend\n1e+10\n");
    EXPECT_EQ(commands.messages, "No such control variable: $&nosuch\n");
}

// The program reads the netlist again for each value of a .STEP, and only then runs the analyses
TEST(ControlResults, Steps) {
    const std::string circuit = "t\n.param r=1k\n.step param r list 1k 3k\nV1 a 0 1\nR1 a b 1k\nR2 b 0 {r}\n";
    const Commands before("op\nlet x = v(b)\necho $&x", circuit);
    EXPECT_FALSE(before.has("x"));
    EXPECT_EQ(before.order()[0].result, nullptr);
    EXPECT_EQ(before.messages, "");
    const Commands at("op\nlet x = v(b)\necho $&x", circuit, {{"r", 3e3}});
    EXPECT_EQ(at.text(), "0.75\n");
}

// The defaults of its times are those of the transient that is read
TEST(ControlResults, WaveformsWithoutTimes) {
    const Commands commands("tran 1n 10n\nlet x = v(b)[length(time)-1]", "t\nV1 a 0 EXP(0 1)\nR1 a b 1k\nR2 b 0 1k\n");
    // TD1, TAU1 and TAU2 are TSTEP, and TD2 is 2 TSTEP: 9 time constants of rise, 8 of fall
    const Real expected = 0.5 * (std::exp(-8.0) - std::exp(-9.0));
    EXPECT_NEAR(commands.variable("x"), expected, 1e-9);
}

// Signals of elements that need a probe or a place among the values of devices
TEST(ControlResults, CurrentsAndValuesOfDevices) {
    const Commands commands("dc V1 0 4 1\nlet i = i(R2)[2]\nlet r = v(b)[2]/@r2[i][2]\nif i(X1.R3)[4] > 1.9m\necho in the instance\nend",
                            "t\nV1 a 0 1\nR1 a b 1k\nR2 b 0 1k\nX1 a s\n.subckt s p\nR3 p 0 2k\n.ends\n");
    EXPECT_NEAR(commands.variable("i"), 1e-3, 1e-12);
    EXPECT_NEAR(commands.variable("r"), 1e3, 1e-6);
    EXPECT_EQ(commands.text(), "in the instance\n");
}

// ---- Waveform variables: let p = v(a)*i(V1) ----

namespace {

/// The values of the waveforms that the table of an analysis gets from the commands
std::vector<Real> column(const Commands& commands, std::size_t analysis, std::size_t k) {
    std::vector<Real> values;
    for (const auto& value : commands.order().at(analysis).waveforms.at(k)->values) values.push_back(value.real());
    return values;
}

void expect_values(const std::vector<Real>& values, const std::vector<Real>& expected, Real tolerance = 1e-12) {
    ASSERT_EQ(values.size(), expected.size());
    for (std::size_t k = 0; k < values.size(); ++k) EXPECT_NEAR(values[k], expected[k], tolerance) << k;
}

/// The number that `print <expression>` writes, behind the commands
Real number_of(const std::string& commands, const std::string& expression) {
    const Commands all(commands + "\nlet result = " + expression);
    EXPECT_EQ(all.messages, "");
    return all.has("result") ? all.variable("result") : std::nan("");
}

}  // namespace

// v(b) is half of v(a), and the current of V1 is -v(a)/2k
TEST(ControlWaveforms, AVariableHoldsThePoints) {
    const Commands commands("dc V1 0 4 1\nlet p = -v(a)*i(V1)\nlet q = 2*p + v(b)\nprint p v(b) q p*2\nprint p[3] length(p) p[p[2]*1k]\nlet x = q[4]");
    EXPECT_EQ(commands.messages, "");
    expect_values(column(commands, 0, 0), {0.0, 0.5e-3, 2e-3, 4.5e-3, 8e-3});
    expect_values(column(commands, 0, 1), {0.0, 0.501, 1.004, 1.509, 2.016});
    expect_values(column(commands, 0, 2), {0.0, 1e-3, 4e-3, 9e-3, 16e-3});
    EXPECT_EQ(commands.order()[0].waveforms[0]->title, "p");
    EXPECT_EQ(commands.order()[0].waveforms[2]->title, "p*2");
    EXPECT_EQ(commands.text(), "p[3] = 0.0045\nlength(p) = 5\np[p[2]*1k] = 0.002\n");
    EXPECT_NEAR(commands.variable("x"), 2.016, 1e-12);
    // It is no number, which an analysis behind it could take for one
    EXPECT_FALSE(commands.has("p"));
}

// The numbers of an expression are those at its let, and a table keeps what it was given
TEST(ControlWaveforms, WhatALetKeeps) {
    const Commands commands("dc V1 0 2 1\nlet k = 3\nlet p = k*v(a)\nlet k = 5\nprint p\nlet p = p + k\nprint p\nlet p = 7\nprint p");
    EXPECT_EQ(commands.messages, "");
    expect_values(column(commands, 0, 0), {0.0, 3.0, 6.0});
    expect_values(column(commands, 0, 1), {5.0, 8.0, 11.0});
    EXPECT_EQ(commands.text(), "p = 7\n");
    // The other way round
    const Commands number("dc V1 0 2 1\nlet p = 7\nlet p = v(a) + p\nprint p[1]");
    EXPECT_EQ(number.messages, "");
    EXPECT_EQ(number.text(), "p[1] = 8\n");
    EXPECT_FALSE(number.has("p"));
    // Over a number from before the first analysis, whose name keeps the waveform behind the next one
    const Commands constant("let p = 1\ndc V1 0 2 1\nlet p = v(a)\nprint p[2]\necho $&p\nop\necho $&p");
    EXPECT_EQ(constant.text(), "p[2] = 2\n\n\n");
    const std::string waveform = "$&p is a waveform of 3 points: take one of them, let x=p[0], or its vecmax()\n";
    EXPECT_EQ(constant.messages, waveform + waveform);
    // A parameter of the netlist has its name back behind the analysis
    const std::string circuit = "t\n.param r=2k\nV1 a 0 1\nR1 a 0 {r}\n";
    EXPECT_EQ(Commands("dc V1 0 2 1\nlet r = 3\nlet r = v(a)\nop\nlet y = r\nprint y", circuit).text(), "y = 2000\n");
}

TEST(ControlWaveforms, FunctionsWithOneNumber) {
    const std::string sweep = "dc V1 0 4 1";
    EXPECT_DOUBLE_EQ(number_of(sweep, "mean(v(b))"), 1.0);
    EXPECT_DOUBLE_EQ(number_of(sweep, "vecmax(v(b)) + maximum(v(a)-1)"), 5.0);
    EXPECT_DOUBLE_EQ(number_of(sweep, "vecmin(v(b)-3) * minimum(1+v(a))"), -3.0);
    // Of 0, 0.5, 1, 1.5, 2: the sum of squares 2.5 over 4, one less than the points
    EXPECT_NEAR(number_of(sweep, "stddev(v(b))"), std::sqrt(2.5 / 4.0), 1e-12);
    EXPECT_DOUBLE_EQ(number_of(sweep, "mean(3)"), 3.0);
    // The functions of a number take a whole waveform too
    EXPECT_DOUBLE_EQ(number_of(sweep, "vecmax(abs(v(b)-1.5)) + mean(sqrt(v(a)*v(a)))"), 3.5);
    EXPECT_NEAR(number_of(sweep, "vecmax(db(1+9*v(a)/4))"), 20.0, 1e-12);
    // Where one number is needed
    EXPECT_EQ(printed(sweep + "\nif vecmax(v(b)) ge 2\necho reached\nend"), "reached\n");
    EXPECT_EQ(printed(sweep + "\nalter R2 = 1k*vecmax(v(a))-1k\nop\nprint v(b)[0]"), "v(b)[0] = 0.75\n");
}

// The mean is that of the points, whatever lies between them
TEST(ControlWaveforms, TheMeanOfPoints) {
    const Commands commands("ac dec 1 1 1k\nlet m = mean(frequency)\nlet n = length(frequency)");
    EXPECT_NEAR(commands.variable("m"), 1111.0 / 4.0, 1e-9);
    EXPECT_DOUBLE_EQ(commands.variable("n"), 4.0);
}

TEST(ControlWaveforms, IntegralsAndSlopes) {
    // By trapezoids of v(a)^2 with steps of 0.25; the slope of a parabola is exact
    const Commands commands("dc V1 0 1 0.25\nlet s = v(a)^2\nprint integ(s) deriv(s)");
    EXPECT_EQ(commands.messages, "");
    expect_values(column(commands, 0, 0), {0.0, 0.0078125, 0.046875, 0.1484375, 0.34375});
    expect_values(column(commands, 0, 1), {0.0, 0.5, 1.0, 1.5, 2.0});
    // Each sweep of V1 begins anew
    const Commands nested("dc V1 0 2 1 V2 0 1 1\nprint integ(v(a)) deriv(v(a)+10*v(c))", "t\nV1 a 0 0\nV2 c 0 0\nR1 a c 1k\n");
    EXPECT_EQ(nested.messages, "");
    expect_values(column(nested, 0, 0), {0.0, 0.5, 2.0, 0.0, 0.5, 2.0});
    expect_values(column(nested, 0, 1), {1.0, 1.0, 1.0, 1.0, 1.0, 1.0});
    // The energy that charges C1 to 1 V through R1, half of it into the heat of R1: C V^2
    const std::string rc = "t\nV1 a 0 PULSE(0 1 0 1p 1p 1 2)\nR1 a b 1k\nC1 b 0 1n\n";
    const Commands charge("tran 10n 20u\nlet e = integ(-v(a)*i(V1))\nlet w = e[length(e)-1]", rc);
    EXPECT_NEAR(charge.variable("w"), 1e-9, 2e-12);
}

// The points of a sweep over a parameter have its values
// Of two plots, behind an analysis with fewer points: over the scale of the
// first. v(b)^2 is x^2/4, and the trapezoids below it up to 5 V are 10.625.
TEST(ControlWaveforms, AnIntegralOfTwoOtherPlots) {
    const std::string sweeps = "dc V1 0 5 1\ndc V1 0 5 1\n";
    EXPECT_EQ(printed(sweeps + "op\nprint vecmax(integ(dc1.v(b)*dc2.v(b)))"), "vecmax(integ(dc1.v(b)*dc2.v(b))) = 10.625\n");
    EXPECT_EQ(printed(sweeps + "dc V1 0 1 0.5\nprint deriv(dc1.v(b)+dc2.v(b))[5]"), "deriv(dc1.v(b)+dc2.v(b))[5] = 1\n");
}

TEST(ControlWaveforms, ASweptParameter) {
    const Commands commands("dc param r 1k 3k 1k\nlet i = v(b)/r\nlet w = v(b)*r/1k\nprint i w", "t\n.param r=1k\nV1 a 0 1\nR1 a b 1k\nR2 b 0 {r}\n");
    EXPECT_EQ(commands.messages, "");
    expect_values(column(commands, 0, 0), {0.5e-3, 2.0 / 3.0 / 2e3, 0.25e-3});
    expect_values(column(commands, 0, 1), {0.5, 4.0 / 3.0, 2.25});
}

// In AC with complex numbers: v(b)/v(a) is 0.5/(1 + j w 500 1n)
TEST(ControlWaveforms, ComplexNumbers) {
    const Commands commands("ac lin 3 100k 300k\nlet h = v(b)/v(a)\nlet m = -h^2\nprint h db(h) h^2-h*h 1/h (h+1)*(h-1) m v(b) sqrt(h)\nprint h[1] mean(h)\n"
                            "print mag(h)[0] magnitude(h)[0] ph(h)[1] phase(h)[1] re(h)[2] real(h)[2] im(v(b)/v(a))[2] imag(h)[2]");
    EXPECT_EQ(commands.messages, "");
    std::vector<Complex> h;
    for (const Real f : {100e3, 200e3, 300e3}) h.push_back(0.5 / Complex(1.0, 2.0 * std::numbers::pi * f * 0.5e-6));
    const auto& waveforms = commands.order()[0].waveforms;
    ASSERT_EQ(waveforms.size(), 7u);  // v(b) is a signal of the table as before
    for (std::size_t k = 0; k < h.size(); ++k) {
        const std::vector<Complex> expected = {h[k], 20.0 * std::log10(std::abs(h[k])), 0.0, 1.0 / h[k], h[k] * h[k] - 1.0,
                                               -h[k] * h[k], std::sqrt(h[k])};
        for (std::size_t w = 0; w < expected.size(); ++w) {
            EXPECT_NEAR(std::abs(waveforms[w]->values[k] - expected[w]), 0.0, 1e-9) << waveforms[w]->title << " at " << k;
        }
    }
    EXPECT_TRUE(waveforms[0]->complex);
    EXPECT_FALSE(waveforms[1]->complex);
    const auto text = [](Real x) { return fmt::format("{:g}", x); };
    const Complex mean = (h[0] + h[1] + h[2]) / 3.0;
    EXPECT_EQ(commands.text(),
              "h[1] = " + text(h[1].real()) + "," + text(h[1].imag()) + "\nmean(h) = " + text(mean.real()) + "," + text(mean.imag()) +
              "\nmag(h)[0] = " + text(std::abs(h[0])) + "\nmagnitude(h)[0] = " + text(std::abs(h[0])) +
              "\nph(h)[1] = " + text(std::arg(h[1])) + "\nphase(h)[1] = " + text(std::arg(h[1])) +
              "\nre(h)[2] = " + text(h[2].real()) + "\nreal(h)[2] = " + text(h[2].real()) +
              "\nim(v(b)/v(a))[2] = " + text(h[2].imag()) + "\nimag(h)[2] = " + text(h[2].imag()) + "\n");
}

// Three RC sections turn the phase by up to 270 degrees: ph jumps by 2 pi, cph does not
TEST(ControlWaveforms, TheContinuousPhase) {
    const Commands commands("ac dec 20 10 1g\nlet h = v(d)/v(a)\nlet jump = vecmax(ph(h))\nlet last = cph(h)[length(h)-1]\nlet most = vecmax(cph(h))",
                            "t\nV1 a 0 0 ac 1\nR1 a b 1k\nC1 b 0 1n\nR2 b c 1k\nC2 c 0 1n\nR3 c d 1k\nC3 d 0 1n\n");
    EXPECT_EQ(commands.messages, "");
    EXPECT_GT(commands.variable("jump"), 1.5);
    EXPECT_NEAR(commands.variable("last"), -1.5 * std::numbers::pi, 2e-3);
    EXPECT_LT(commands.variable("most"), 0.0);
}

// A measure reads a variable where a signal stands
TEST(ControlWaveforms, Measures) {
    const Commands commands("dc V1 0 4 1\nlet p = v(a)*v(b)\nmeas dc top max p\nmeas dc at3 find p at=3\nmeas dc half when p=1.25\n"
                            "meas dc same when v(b)=p\nprint top at3 half");
    EXPECT_EQ(commands.messages, "");
    // Between the points 1 V (0.5) and 2 V (2) the measure takes a line
    EXPECT_EQ(commands.text(), "top = 8\nat3 = 4.5\nhalf = 1.5\n");
    // The corner of 0.5/(1 + j w 500 1n), 3 dB below its value at DC
    const Commands corner("ac dec 100 1k 10meg\nlet g = db(v(b)/v(a)) - db(v(b)/v(a))[0]\nmeas ac fc when g=-3.0103\nlet x = fc");
    EXPECT_EQ(corner.messages, "");
    EXPECT_NEAR(corner.variable("x") / (1.0 / (2.0 * std::numbers::pi * 0.5e-6)), 1.0, 1e-3);
    EXPECT_EQ(Commands("ac lin 3 1k 3k\nlet h = v(b)/v(a)\nmeas ac m max h").messages,
              "meas m: h is complex in AC, and a measure takes real numbers: let x=mag(h) or db(h) before it; left out\n");
}

TEST(ControlWaveforms, OtherPlots) {
    // The divider before and after the change of R2 from 1k to 3k
    const Commands commands("dc V1 0 4 1\nlet p = v(b)*2\nmeas dc top max v(b)\nalter R2 = 3k\ndc V1 0 4 1\nlet d = v(b) - dc1.v(b)\n"
                            "print d d[4] dc1.p[2] dc1.top vecmax(dc1.p)\nlet p = v(a)\nprint p dc1.p");
    EXPECT_EQ(commands.messages, "");
    EXPECT_EQ(commands.text(), "d[4] = 1\ndc1.p[2] = 2\ndc1.top = 2\nvecmax(dc1.p) = 4\n");
    expect_values(column(commands, 1, 0), {0.0, 0.25, 0.5, 0.75, 1.0});
    // p of this plot, then that of the other
    ASSERT_EQ(commands.order()[1].waveforms.size(), 3u);
    expect_values(column(commands, 1, 1), {0.0, 1.0, 2.0, 3.0, 4.0});
    expect_values(column(commands, 1, 2), {0.0, 1.0, 2.0, 3.0, 4.0});
    // The scale of another plot
    EXPECT_EQ(printed("tran 1u 5u\nop\nprint tran1.time[0] length(tran1.time) - length(tran1.v(b))"),
              "tran1.time[0] = 0\nlength(tran1.time)-length(tran1.v(b)) = 0\n");
}

// Behind setplot the lines go to that analysis, also when others of its kind follow it
TEST(ControlWaveforms, BehindSetplot) {
    const Commands commands("dc V1 0 4 1\nlet p = v(b)*2\nmeas dc one max v(b)\ndc V1 0 1 1\nlet q = v(b)\nprint q\nmeas dc two max v(b)\n"
                            "op\nprint v(a)\nsetplot dc1\nprint p v(a)\nmeas dc three max p\nprint three p[1]\nsetplot dc2\nprint v(b) two q[1]\nmeas dc four max q");
    EXPECT_EQ(commands.messages, "");
    const auto& config = commands.parsed.config;
    const auto& sweeps = config.control_sweeps;
    ASSERT_EQ(sweeps.dc.size(), 2u);
    EXPECT_EQ(sweeps.dc[0].first_print, 0u);
    EXPECT_EQ(sweeps.dc[1].first_print, 2u);
    ASSERT_EQ(config.output.print_dc_signals.size(), 4u);
    EXPECT_EQ(config.output.print_dc_signals[1], "v(a)");
    EXPECT_EQ(config.output.print_dc_signals[3], "v(b)");
    EXPECT_EQ(sweeps.dc[1].first_measure, 2u);
    std::vector<std::string> names;
    for (const auto& measure : config.measures) names.push_back(measure.name);
    EXPECT_EQ(names, (std::vector<std::string>{"one", "three", "two", "four"}));
    // The lines of their own stand where the commands do, behind op
    EXPECT_EQ(commands.order()[2].text, "three = 4\np[1] = 1\ntwo = 0.5\nq[1] = 0.5\n");
}

// A number has the value of the plot that setplot has chosen, in every command
TEST(ControlResults, NumbersBehindSetplot) {
    const Commands commands("dc V1 0 2 1\nlet x = 1\ndc V1 0 2 1\nlet x = 2\nlet only = 7\nsetplot dc1\nlet y = x\nlet z = x+v(a)[0]\nprint x\n"
                            "if x > 1.5\necho last\nelse\necho dc1\nend\nlet w = only\nsetplot dc2\nlet v = x");
    EXPECT_EQ(commands.messages, "");
    EXPECT_DOUBLE_EQ(commands.variable("y"), 1.0);
    EXPECT_DOUBLE_EQ(commands.variable("z"), 1.0);
    EXPECT_EQ(commands.text(), "x = 1\ndc1\n");
    // One that dc1 does not have is the last of its name
    EXPECT_DOUBLE_EQ(commands.variable("w"), 7.0);
    EXPECT_DOUBLE_EQ(commands.variable("v"), 2.0);
}

// ---- One complex number in a variable: let x = h[3] ----

namespace {

/// The complex number that `print <expression>` writes behind the commands
Complex complex_of(const std::string& commands, const std::string& expression) {
    const Commands all(commands + "\nprint " + expression);
    EXPECT_EQ(all.messages, "") << expression;
    double re = std::nan(""), im = std::nan("");
    const auto text = all.text();
    EXPECT_EQ(std::sscanf(text.c_str(), (expression + " = %lf,%lf\n").c_str(), &re, &im), 2) << text;
    return {re, im};
}

void expect_complex(const std::string& commands, const std::string& expression, const Complex& expected) {
    EXPECT_NEAR(std::abs(complex_of(commands, expression) - expected), 0.0, 2e-6 * std::max(1.0, std::abs(expected))) << expression;
}

}  // namespace

// v(b)/v(a) is 0.5/(1 + j w 500 1n)
TEST(ControlComplex, VariablesOfAC) {
    const std::string commands = "ac lin 3 100k 300k\nlet h = v(b)/v(a)\nlet x = h[1]\nlet m = mean(h)";
    std::vector<Complex> h;
    for (const Real f : {100e3, 200e3, 300e3}) h.push_back(0.5 / Complex(1.0, 2.0 * std::numbers::pi * f * 0.5e-6));
    expect_complex(commands, "x", h[1]);
    expect_complex(commands, "m", (h[0] + h[1] + h[2]) / 3.0);
    expect_complex(commands, "x*2-x^2/(1+x)", h[1] * 2.0 - h[1] * h[1] / (1.0 + h[1]));
    expect_complex(commands, "x[0]", h[1]);
    const Commands parts(commands + "\nlet a = mag(x)\nlet b = db(x)\nlet c = ph(x)\nlet d = real(x)\nlet e2 = imag(x)\nlet f = abs(x)\n"
                         "let n = length(x)\nlet w = h*x\nprint w");
    EXPECT_EQ(parts.messages, "");
    EXPECT_NEAR(parts.variable("a"), std::abs(h[1]), 1e-9);
    EXPECT_NEAR(parts.variable("b"), 20.0 * std::log10(std::abs(h[1])), 1e-7);
    EXPECT_NEAR(parts.variable("c"), std::arg(h[1]), 1e-9);
    EXPECT_NEAR(parts.variable("d"), h[1].real(), 1e-9);
    EXPECT_NEAR(parts.variable("e2"), h[1].imag(), 1e-9);
    EXPECT_NEAR(parts.variable("f"), std::abs(h[1]), 1e-9);
    EXPECT_DOUBLE_EQ(parts.variable("n"), 1.0);
    // The variables of the block's result are the real ones
    EXPECT_FALSE(parts.has("x"));
    for (std::size_t k = 0; k < 3; ++k) EXPECT_NEAR(std::abs(parts.order()[0].waveforms.at(0)->values[k] - h[k] * h[1]), 0.0, 1e-9);
}

// At one frequency a voltage is one number
TEST(ControlComplex, OneFrequency) {
    const Complex h = 0.5 / Complex(1.0, 2.0 * std::numbers::pi * 100e3 * 0.5e-6);
    expect_complex("ac lin 1 100k 100k\nlet h = v(b)/v(a)", "h", h);
    expect_complex("ac lin 1 100k 100k\nlet h = v(b)/v(a)", "1/h", 1.0 / h);
    const Commands commands("ac lin 1 100k 100k\nlet h = v(b)/v(a)\nlet g = mag(h)\nwrdata out h");
    EXPECT_EQ(commands.messages, "");
    EXPECT_NEAR(commands.variable("g"), std::abs(h), 1e-9);
    ASSERT_EQ(commands.order()[0].data_files.size(), 1u);
    EXPECT_TRUE(commands.order()[0].waveforms.at(0)->complex);
}

TEST(ControlComplex, HowTheyAreWritten) {
    expect_complex("let z = (3,4)", "z", {3.0, 4.0});
    expect_complex("let n = 3\nlet z = (n,2*n)*(1,1)", "z", Complex(3.0, 6.0) * Complex(1.0, 1.0));
    EXPECT_EQ(printed("let z = j(2)\nprint z real(z)"), "z = 0,2\nreal(z) = 0\n");
    expect_complex("let z = 50+20*i", "z", {50.0, 20.0});
    expect_complex("let z = 50+j(20)", "z", {50.0, 20.0});
    expect_complex("let z = (50,-20)", "conj(z)", {50.0, 20.0});
    expect_complex("let z = (50,-20)", "j(z)", {20.0, 50.0});
    expect_complex("let z = (50,-20)", "-z", {-50.0, 20.0});
    expect_complex("let z = 1", "sqrt((-4,0))", {0.0, 2.0});
    expect_complex("let z = 1", "exp(j(pi/2))", {0.0, 1.0});
    expect_complex("let z = 1", "(0,1)^3^2", {0.0, 1.0});  // i^9
    EXPECT_DOUBLE_EQ(number_of("let z = (3,4)", "mag(z)*conj(2)"), 10.0);
    // A pair of waveforms
    const Commands pair("ac lin 2 100k 200k\nlet d = (vr(b),vi(b))-v(b)\nlet big = vecmax(mag(d))");
    EXPECT_NEAR(pair.variable("big"), 0.0, 1e-12);
    // i is what the block or the netlist calls so, before it is the unit
    EXPECT_DOUBLE_EQ(number_of("let i = 4", "2*i"), 8.0);
    EXPECT_EQ(Commands("op\nprint i", "t\n.param i=6\nV1 a 0 1\nR1 a 0 1k\n").text().find(","), std::string::npos);
    EXPECT_DOUBLE_EQ(Commands("let y = i*i", "t\n.param i=6\nV1 a 0 1\nR1 a 0 1k\n").variable("y"), 36.0);
    // One of .FUNC comes first
    EXPECT_DOUBLE_EQ(Commands("let y = j(6)", "t\n.func j(x) {x+1}\nV1 a 0 1\nR1 a 0 1k\n").variable("y"), 7.0);
}

// It outlasts its analysis by its bare name, like a real number, and a name has one value
TEST(ControlComplex, HowLongTheyLast) {
    const std::string ac = "ac lin 3 100k 300k\nlet x = (1,2)\nop\n";
    expect_complex(ac + "let y = v(a)*x", "y", {1.0, 2.0});
    expect_complex(ac + "let x = 5", "ac1.x", {1.0, 2.0});
    EXPECT_EQ(printed(ac + "let x = 5\nprint x*1"), "x*1 = 5\n");
    EXPECT_EQ(printed("let x = 5\nlet x = (1,2)\nprint x\nlet x = 6\necho $&x"), "x = 1,2\n6\n");
    // A waveform takes its name, and a word of foreach
    const Commands waveform("dc V1 0 2 1\nlet x = (1,2)\nlet x = v(a)\nprint x[2]");
    EXPECT_EQ(waveform.messages, "");
    EXPECT_EQ(waveform.text(), "x[2] = 2\n");
    // Outside AC a waveform becomes complex with it
    const Commands sweep("dc V1 0 2 1\nlet x = (1,2)\nlet q = v(a)*x\nprint q[2]\nlet m = vecmax(mag(q))");
    EXPECT_EQ(sweep.messages, "");
    EXPECT_EQ(sweep.text(), "q[2] = 2,4\n");
    EXPECT_NEAR(sweep.variable("m"), 2.0 * std::sqrt(5.0), 1e-12);
    // A parameter of the netlist has its name back only by a new assignment
    EXPECT_EQ(Commands("let r = (1,2)\nprint r", "t\n.param r=1k\nV1 a 0 1\nR1 a 0 {r}\n").text(), "r = 1,2\n");
}

TEST(ControlComplex, WhereARealNumberIsNeeded) {
    const auto message = [](const std::string& command) { return Commands("ac lin 3 1k 3k\nlet x = (3,4)\n" + command).messages; };
    const std::string parts = "x is a complex number: name a part of it, mag(x), db(x), ph(x), real(x), imag(x)\n";
    EXPECT_EQ(message("if x > 0\necho no\nend"), "IF condition evaluation failed: " + parts);
    EXPECT_EQ(message("if x\necho no\nend"), "IF condition evaluation failed: " + parts);
    EXPECT_EQ(message("if not x\necho no\nend"), "IF condition evaluation failed: " + parts);
    EXPECT_EQ(message("alter R1 = x"), "ALTER command failed: " + parts);
    EXPECT_EQ(message("let y = v(b)[x]"), "LET command failed for 'y': " + parts);
    EXPECT_EQ(message("let y = vecmax(x)"), "LET command failed for 'y': " + parts);
    EXPECT_EQ(message("let y = v(b)[i]"), "LET command failed for 'y': i is the imaginary unit, as no variable and no parameter has this name\n");
    EXPECT_EQ(message("meas ac m max x"), "meas m: x is complex in AC, and a measure takes real numbers: let x=mag(x) or db(x) before it; left out\n");
    EXPECT_EQ(message("let y = (1,2,3)"), "LET command failed for 'y': (1,2,3): a complex number has two parts\n");
    EXPECT_NE(message("let y = sqrt(-4)").find("root of a negative number"), std::string::npos);
    // The comma of $&x would begin another word but in a message
    EXPECT_EQ(message("alter R1 = $&x"), "$&x: a complex number stands in echo only; write x without $&, or a part of it, mag(x)\n");
    EXPECT_EQ(printed("let x = (3,-0.25)\necho x is $&x now"), "x is 3,-0.25 now\n");
    EXPECT_EQ(printed("let x = (3,4)\nif mag(x) eq 5\necho five\nend\nalter R2 = 1k*mag(x)-4k\nop\nprint v(b)[0]"), "five\nv(b)[0] = 0.5\n");
}

// The files of wrdata have the variable by its name
TEST(ControlWaveforms, DataFiles) {
    const Commands commands("dc V1 0 2 1\nlet p = v(b)*2\nwrdata out p v(b) v(b)*3 mean(p)\nwrdata one p");
    EXPECT_EQ(commands.messages, "wrdata out is not written: mean(p): it is one number, which print writes\n");
    ASSERT_EQ(commands.order()[0].data_files.size(), 1u);
    EXPECT_EQ(commands.order()[0].waveforms.at(0)->title, "p");
}

// A function of the netlist comes before that of the commands
TEST(ControlWaveforms, FunctionsOfTheNetlist) {
    const std::string circuit = "t\n.func mean(x) {x+100}\n.func half(x) {x/2}\nV1 a 0 1\nR1 a 0 1k\n";
    const Commands commands("dc V1 0 2 1\nprint mean(v(a)) half(v(a))\nprint half(vecmax(v(a)))", circuit);
    EXPECT_EQ(commands.messages, "");
    expect_values(column(commands, 0, 0), {100.0, 101.0, 102.0});
    expect_values(column(commands, 0, 1), {0.0, 0.5, 1.0});
    EXPECT_EQ(commands.text(), "half(vecmax(v(a))) = 1\n");
}

// Whatever its name is: that of a signal has the letter v or i before the part
TEST(ControlResults, FunctionsWithShortNames) {
    const std::string circuit = "t\n.func f(x) {2*x}\n.func gm(x) {3*x}\n.func kp(x) {4*x}\nV1 a 0 DC 1 AC 1\nR1 a 0 1k\n";
    const Commands commands("let x = f(3)\ndc V1 0 2 1\nlet y = gm(3)\nif kp(2) > 7\necho above\nend\nac lin 2 1k 2k\nlet z = f(x)\nprint f(1)", circuit);
    EXPECT_EQ(commands.messages, "");
    EXPECT_DOUBLE_EQ(commands.variable("x"), 6.0);
    EXPECT_DOUBLE_EQ(commands.variable("y"), 9.0);
    EXPECT_DOUBLE_EQ(commands.variable("z"), 12.0);
    EXPECT_EQ(commands.text(), "above\nf(1) = 2\n");
    const Commands of_signals("dc V1 0 2 1\nprint f(v(a)) gm(v(a)[2])", circuit);
    EXPECT_EQ(of_signals.messages, "");
    expect_values(column(of_signals, 0, 0), {0.0, 2.0, 4.0});
    EXPECT_EQ(of_signals.text(), "gm(v(a)[2]) = 6\n");
}

// The commands read powers in a row from the right, and the netlist from the
// left: 2^(3^2) is 512, and (2^3)^2 is 64. The values are those of ngspice-47
// (run 2026-12-26), but for .FUNC, which its commands do not know.
TEST(ControlResults, PowersInARow) {
    const std::string circuit = "t\n.param p=2^3^2 r=1k\n.func f(x) {x^3^2}\nV1 a 0 DC 2 AC 1\nR1 a b {r}\nC1 b 0 1n\nV2 q 0 {p}\n";
    const Commands numbers("let w = 2^3^2\nop\nlet x = 2**3**2\nlet y = 2^-1^2 - 2^2\nlet z = v(a)^3^2\nlet h = 2^3^2^0.5\nlet s = 2^-v(a)^3\n"
                           "print v(q)[0] f(2) par('v(a)^3^2')[0]\nif 2^3^2 > 100\necho right\nend\n"
                           "alter V2 = 2^2^3\nop\nprint v(q)[0]\nalterparam p=2^3^2\nreset\nop\nprint v(q)[0]", circuit);
    EXPECT_EQ(numbers.messages, "");
    EXPECT_DOUBLE_EQ(numbers.variable("w"), 512.0);
    EXPECT_DOUBLE_EQ(numbers.variable("x"), 512.0);
    EXPECT_DOUBLE_EQ(numbers.variable("y"), -3.5);
    EXPECT_DOUBLE_EQ(numbers.variable("z"), 512.0);
    EXPECT_NEAR(numbers.variable("h"), std::pow(2.0, std::pow(3.0, std::sqrt(2.0))), 1e-9);
    EXPECT_DOUBLE_EQ(numbers.variable("s"), 1.0 / 256.0);
    EXPECT_EQ(numbers.text(), "v(q)[0] = 64\nf(2) = 64\npar('v(a)^3^2')[0] = 64\nright\nv(q)[0] = 256\nv(q)[0] = 64\n");
    // Waveforms, with their expression as it was written for a title
    const Commands sweep("dc V1 2 3 1\nlet p = v(a)^3^2\nprint p vecmax(p) abs(v(a))^3^2", circuit);
    EXPECT_EQ(sweep.messages, "");
    expect_values(column(sweep, 0, 0), {512.0, 19683.0});
    expect_values(column(sweep, 0, 1), {512.0, 19683.0});
    EXPECT_EQ(sweep.order()[0].waveforms[1]->title, "abs(v(a))^3^2");
    EXPECT_EQ(sweep.text(), "vecmax(p) = 19683\n");
    // Complex numbers: h^2^3 is h^8, and h^-1^2 is 1/h
    const Commands ac("ac lin 2 100k 200k\nlet h = v(b)/v(a)\nprint h^2^3 h^8 h^-1^2 1/h", circuit);
    EXPECT_EQ(ac.messages, "");
    const auto& waveforms = ac.order()[0].waveforms;
    ASSERT_EQ(waveforms.size(), 4u);
    for (std::size_t k = 0; k < 2; ++k) {
        const Complex h = 1.0 / Complex(1.0, 2.0 * std::numbers::pi * (1.0 + static_cast<Real>(k)) * 0.1);
        EXPECT_NEAR(std::abs(waveforms[0]->values[k] - std::pow(h, 8)), 0.0, 1e-9);
        EXPECT_NEAR(std::abs(waveforms[1]->values[k] - waveforms[0]->values[k]), 0.0, 1e-12);
        EXPECT_NEAR(std::abs(waveforms[2]->values[k] - 1.0 / h), 0.0, 1e-9);
        EXPECT_NEAR(std::abs(waveforms[3]->values[k] - waveforms[2]->values[k]), 0.0, 1e-12);
    }
}

// ---- Ranges: v(b)[2,4], and points of variables: let p[1] = 7 ----

namespace {

/// The values of an expression at each of its points
std::vector<Real> points_of(const std::string& commands, const std::string& expression, const std::string& circuit = kDivider) {
    const Commands all(commands + "\nlet w_ = " + expression + "\nlet n_ = length(w_)", circuit);
    EXPECT_EQ(all.messages, "");
    std::vector<Real> values;
    for (int k = 0; k < static_cast<int>(all.variable("n_")); ++k) {
        const std::string one = commands + "\nlet w_ = " + expression + fmt::format("\nlet x_ = w_[{}]", k);
        values.push_back(Commands(one, circuit).variable("x_"));
    }
    return values;
}

const std::string kSweep = "dc V1 0 5 1";  // v(b) is 0, 0.5, ... 2.5

}  // namespace

TEST(ControlRanges, FromOnePointToAnother) {
    expect_values(points_of(kSweep, "v(b)[2,4]"), {1.0, 1.5, 2.0});
    expect_values(points_of(kSweep, "v(b)[4,2]"), {2.0, 1.5, 1.0});
    expect_values(points_of(kSweep, "v(b)[0.6,2.4]"), {0.5, 1.0});  // the nearest points
    expect_values(points_of(kSweep, "(v(a)-v(b)/2)[1,2]"), {0.75, 1.5});
    expect_values(points_of(kSweep, "v(b)[1,4][1,2]"), {1.0, 1.5});
    expect_values(points_of(kSweep, "v(b)[length(v(b))-2, 1^2^3]"), {2.0, 1.5, 1.0, 0.5});
    expect_values(points_of(kSweep + "\nlet p = v(b)*2", "p[1,3]"), {1.0, 2.0, 3.0});
    // All that takes a waveform takes them
    EXPECT_EQ(printed(kSweep + "\nprint mean(v(b)[2,4]) length(v(b)[2,4]) v(b)[2,4][1] vecmax(v(b)[0,2])"),
              "mean(v(b)[2,4]) = 1.5\nlength(v(b)[2,4]) = 3\nv(b)[2,4][1] = 1.5\nvecmax(v(b)[0,2]) = 1\n");
    // One point is a number, and so is a number itself
    EXPECT_EQ(printed(kSweep + "\nlet x = 3\nprint v(b)[2,2] x[0,0]"), "v(b)[2,2] = 1\nx[0,0] = 3\n");
    const Commands outside(kSweep + "\nprint length(v(b)[4,9]) v(b)[-1,0]");
    EXPECT_EQ(outside.text(), "length(v(b)[4,9]) = 2\nv(b)[-1,0] = 0\n");
    EXPECT_EQ(outside.messages, "v(b)[4,9]: there is no point 9, the last is 5\nv(b)[-1,0]: there is no point -1, the first is 0\n");
}

TEST(ControlRanges, ByTheScale) {
    expect_values(points_of(kSweep, "v(b)[[1.5,3]]"), {1.0, 1.5});
    expect_values(points_of(kSweep, "v(b)[[3,1.5]]"), {1.5, 1.0});
    EXPECT_EQ(printed(kSweep + "\nprint v(b)[[2]] length(v(b)[1,4][[3,9]])"), "v(b)[[2]] = 1\nlength(v(b)[1,4][[3,9]]) = 2\n");
    // Points that differ from the ends by their rounding: 0.1 + 0.1 + 0.1 is above 0.3
    expect_values(points_of("dc V1 0 1 0.1", "v(a)[[0.1,0.3]]"), {0.1, 0.2, 0.3});
    expect_values(points_of("dc V1 0 1 0.1", "v(a)[[0.6,0.8]]"), {0.6, 0.7, 0.8});
    expect_values(points_of("dc V1 -1 1 0.1", "v(a)[[0,0.1]]"), {0.0, 0.1});
    // By the frequency, and by the time of a ramp of 1 V/us
    expect_values(points_of("ac dec 1 1k 1meg", "frequency[[5k,200k]]"), {1e4, 1e5}, 1e-6);
    const std::string ramp = "t\nV1 a 0 PWL(0 0 20u 20)\nR1 a 0 1k\n";
    const Commands times("tran 1u 20u\nlet w = v(a)[[5u,10u]]\nlet first = w[0]\nlet last = w[length(w)-1]\n"
                         "let below = vecmax(v(a)[0,length(v(a))-1-length(v(a)[[5u,20u]])])", ramp);
    EXPECT_EQ(times.messages, "");
    EXPECT_NEAR(times.variable("first"), 5.0, 0.5);
    EXPECT_GE(times.variable("first"), 5.0 - 1e-6);
    EXPECT_LT(times.variable("below"), 5.0 - 1e-6);  // the point before it
    EXPECT_NEAR(times.variable("last"), 10.0, 0.5);
    EXPECT_LE(times.variable("last"), 10.0 + 1e-6);
    EXPECT_EQ(Commands(kSweep + "\nprint v(b)[[7,9]]").messages,
              "print v(b)[[7,9]]: v(b)[[7,9]]: no point lies there, V1 goes from 0 to 5; left out\n");
}

// Their integrals and slopes are those of the waveform there
TEST(ControlRanges, TheyKeepTheirPlaceOnTheScale) {
    expect_values(points_of(kSweep, "integ(v(a)[1,3])"), {0.0, 1.5, 4.0});
    expect_values(points_of(kSweep, "deriv(v(a)[1,3]^2)"), {2.0, 4.0, 6.0});
    // Over the uneven steps of a sweep by decades: 1, 10, 100, 1000
    expect_values(points_of("dc dec V1 1 1000 1", "integ(v(a)[1,2])"), {0.0, 0.5 * 90.0 * 110.0});
    // Backwards the integral has the other sign
    expect_values(points_of(kSweep, "integ(v(a)[3,1])"), {0.0, -2.5, -4.0});
    // The first of two scales, and never that of a row
    expect_values(points_of(kSweep, "integ((v(a)[1,3]-v(a)[0,2])*v(a)[0,2])"), {0.0, 0.5, 2.0});
    expect_values(points_of(kSweep, "integ(vector(3)*v(a)[2,4])"), {0.0, 1.5, 7.0});
    expect_values(points_of("dc dec V1 1 100 1", "integ(unitvec(3)*v(a))"), {0.0, 49.5, 49.5 + 4950.0});
}

// Each sweep of the inner source begins anew, and the table has both values
TEST(ControlRanges, NestedSweep) {
    const std::string circuit = "t\nV1 a 0 0\nV2 c 0 0\nR1 a c 1k\n";
    const Commands commands("dc V1 0 2 1 V2 0 1 1\nprint v(a)[1,4] integ(v(a)[1,4])\nprint v(c)[[1.5,2]]", circuit);
    EXPECT_EQ(commands.messages, "");
    EXPECT_EQ(commands.text(), "\n=== Selected Points ===\nV1\tV2\tv(a)[1,4]\tinteg(v(a)[1,4])\n"
                               "1\t0\t1\t0\n2\t0\t2\t1.5\n0\t1\t0\t0\n1\t1\t1\t0.5\n"
                               "\n=== Selected Points ===\nV1\tV2\tv(c)[[1.5,2]]\n2\t0\t0\n2\t1\t1\n");
}

// A table for each scale, behind the output of the analysis
TEST(ControlRanges, Tables) {
    const Commands commands(kSweep + "\nprint v(b)[2,3] v(b) v(a)[1,2] v(a)[2,3] v(b)[1]");
    EXPECT_EQ(commands.messages, "");
    EXPECT_EQ(commands.text(), "v(b)[1] = 0.5\n"
                               "\n=== Selected Points ===\nV1\tv(b)[2,3]\tv(a)[2,3]\n2\t1\t2\n3\t1.5\t3\n"
                               "\n=== Selected Points ===\nV1\tv(a)[1,2]\n1\t1\n2\t2\n");
    ASSERT_EQ(commands.parsed.config.output.print_dc_signals.size(), 1u);  // v(b), in the table of the analysis
    // In AC a complex one has two columns
    const Commands ac("ac dec 1 1 100\nprint v(a)[0,1]*(1,2) vm(a)[[1,10]]");
    EXPECT_EQ(ac.text(), "\n=== Selected Points ===\nFrequency (Hz)\tv(a)[0,1]*(1,2)_real\tv(a)[0,1]*(1,2)_imag\tvm(a)[[1,10]]\n"
                         "1\t1\t2\t1\n10\t1\t2\t1\n");
    const std::string ramp = "t\nV1 a 0 PWL(0 0 20u 20)\nR1 a 0 1k\n";
    EXPECT_TRUE(Commands("tran 1u 20u\nprint v(a)[0,1]", ramp).text().starts_with("\n=== Selected Points ===\nTime (s)\tv(a)[0,1]\n0\t0\n"));
}

// A range stays what it is on the plot of its variable, whatever the points of that
TEST(ControlRanges, InVariables) {
    const std::string two = kSweep + "\nlet w = v(b)[2,4]\ndc V1 0 1 1\n";
    expect_values(points_of(two, "dc1.w*2"), {2.0, 3.0, 4.0});
    expect_values(points_of(two, "integ(dc1.v(a)[2,4])"), {0.0, 2.5, 6.0});
    expect_values(points_of(two + "let u = dc1.w", "integ(u)"), {0.0, 1.25, 3.0});
    EXPECT_EQ(Commands(two + "print w").messages, "print w: w is a waveform of dc1: read it as dc1.w, or behind setplot dc1; left out\n");
    EXPECT_EQ(Commands(kSweep + "\nlet w = v(b)[1,2] - v(b)").messages, "LET command failed for 'w': v(b)[1,2] has 2 points and v(b) has 6\n");
    EXPECT_EQ(Commands(kSweep + "\nlet w = v(b)[2,4]\nmeas dc m find w at=1").messages,
              "meas m: w has points of its own, and a measure takes those of dc1; left out\n");
}

TEST(ControlRanges, AssignedPoints) {
    const std::string p = kSweep + "\nlet p = v(a)\n";
    expect_values(points_of(p + "let p[1] = 7", "p"), {0.0, 7.0, 2.0, 3.0, 4.0, 5.0});
    expect_values(points_of(p + "let k = 2\nlet p [ k + 1.4 ] = v(b)[1]*4", "p"), {0.0, 1.0, 2.0, 2.0, 4.0, 5.0});
    expect_values(points_of(p + "let p[1:2] = v(b)[4,5]", "p"), {0.0, 2.0, 2.5, 3.0, 4.0, 5.0});
    expect_values(points_of(p + "foreach k 0 5\nlet p[$k] = -1\nend", "p"), {-1.0, 1.0, 2.0, 3.0, 4.0, -1.0});
    expect_values(points_of(p + "let p[p[1]+p[2]] = 9", "p"), {0.0, 1.0, 2.0, 9.0, 4.0, 5.0});
    // Another variable, and a table from before, keep theirs
    const Commands before(p + "let q = p\nprint p\nlet p[1] = 7\nprint q");
    EXPECT_EQ(before.messages, "");
    expect_values(column(before, 0, 0), {0.0, 1.0, 2.0, 3.0, 4.0, 5.0});
    expect_values(column(before, 0, 1), {0.0, 1.0, 2.0, 3.0, 4.0, 5.0});
    // A number has the point 0
    EXPECT_EQ(printed(kSweep + "\nlet x = 3\nlet x[0] = 9\nprint x"), "x = 9\n");
    // Complex numbers in a complex waveform, and real ones too
    EXPECT_EQ(printed("ac lin 3 1 3\nlet h = v(a)\nlet h[1] = (3,4)\nlet h[2] = 5\nprint h[1] h[2]"), "h[1] = 3,4\nh[2] = 5,0\n");
}

// Nothing changes then
TEST(ControlRanges, PointsThatCannotBeAssigned) {
    const auto message = [](const std::string& command) {
        const Commands all(kSweep + "\nlet p = v(a)\nlet x = 3\n" + command + "\nprint p");
        expect_values(column(all, 0, 0), {0.0, 1.0, 2.0, 3.0, 4.0, 5.0});
        const auto reason = all.messages.find("': ");
        return reason == std::string::npos ? all.messages : all.messages.substr(reason + 3);
    };
    EXPECT_EQ(message("let p[6] = 1"), "there is no point 6, p has 0 to 5\n");
    EXPECT_EQ(message("let p[-1] = 1"), "there is no point -1, p has 0 to 5\n");
    EXPECT_EQ(message("let p[1:9] = 1"), "there is no point 9, p has 0 to 5\n");
    EXPECT_EQ(message("let p[1:2] = 9"), "the value has 1 point, and p[1:2] takes 2\n");
    EXPECT_EQ(message("let p[1] = v(b)[1,2]"), "the value has 2 points, and p[1] takes 1\n");
    EXPECT_EQ(message("let p[3:1] = v(b)[0,2]"), "p[3:1] ends before it begins\n");
    EXPECT_EQ(message("let p[1,2] = 1"), "p[1] names one point, and p[1:2] several\n");
    EXPECT_EQ(message("let p[1] = (3,4)"), "p has real numbers, and the value is complex: let p=(1,0)*p makes it complex\n");
    EXPECT_EQ(message("let x[1] = 1"), "there is no point 1, x has only 0\n");
    EXPECT_EQ(message("let z[1] = 1"), "there is no variable z: let z=vector(5) or unitvec(5) makes one with 5 points\n");
    EXPECT_EQ(message("let v(b)[2] = 55"), "v(b) is a result of the analysis, which stays as it is: let p=v(b) makes a variable\n");
    EXPECT_EQ(message("let p[] = 1"), "Invalid LET command syntax: let p[] = 1\n");
    const Commands time("tran 1u 3u\nlet time[1] = 1");
    EXPECT_NE(time.messages.find("time is a result of the analysis"), std::string::npos) << time.messages;
}

TEST(ControlRanges, RowsOfNumbers) {
    expect_values(points_of("", "vector(4)"), {0.0, 1.0, 2.0, 3.0});
    expect_values(points_of("", "unitvec(3)"), {1.0, 1.0, 1.0});
    expect_values(points_of("", "vector(2.6)"), {0.0, 1.0, 2.0});
    expect_values(points_of("let n = 2", "10*(vector(n+1)+1)^2"), {10.0, 40.0, 90.0});
    expect_values(points_of("", "vector(9)[[4,5]]"), {4.0, 5.0});
    expect_values(points_of(kSweep, "vector(length(v(b)))*v(b)"), {0.0, 0.5, 2.0, 4.5, 8.0, 12.5});
    EXPECT_EQ(printed("print vector(3) unitvec(3)*2 vector(1) mean(vector(5))"),
              "vector(1) = 0\nmean(vector(5)) = 2\n\n=== Values by Index ===\nIndex\tvector(3)\tunitvec(3)*2\n0\t0\t2\n1\t1\t2\n2\t2\t2\n");
    for (const std::string count : {"0", "-3", "1e12"}) {
        EXPECT_EQ(Commands("let r = vector(" + count + ")").messages,
                  "LET command failed for 'r': vector(" + count + "): the number of points is from 1 to 100000000\n");
    }
    EXPECT_EQ(Commands("let r = vector(3)\nif r > 1\nend").messages,
              "IF condition evaluation failed: r > 1 has 3 points, and one number is needed: "
              "name the point, as in v(b)[0], or take mean(), vecmax() or vecmin()\n");
    // A function of the netlist has the name
    EXPECT_EQ(Commands("print vector(3)", "t\n.func vector(x) {x*x}\nV1 a 0 1\n").text(), "vector(3) = 9\n");
}

// Made before the first analysis, a row gathers a number of each one
TEST(ControlRanges, ARowGathersResults) {
    const Commands loop("let r = unitvec(3)\nlet k = 0\nforeach load 1k 3k 9k\nalter R2 = $load\nop\nlet r[k] = v(b)\nlet k = k+1\nend\nprint r");
    EXPECT_EQ(loop.messages, "");
    EXPECT_EQ(loop.text(), "\n=== Values by Index ===\nIndex\tr\n0\t0.5\n1\t0.75\n2\t0.9\n");
    const Commands measured("let r = vector(2)\n" + kSweep + "\nmeas dc top max v(b)\nlet r[0] = top\ndc V1 0 9 1\nmeas dc top max v(b)\nlet r[1] = top\nprint r[0] r[1]");
    EXPECT_EQ(measured.messages, "");
    EXPECT_EQ(measured.text(), "r[0] = 2.5\nr[1] = 4.5\n");
    // One from behind an analysis ends with its plot
    EXPECT_NE(Commands("op\nlet r = vector(2)\nop\nlet r[1] = 3").messages.find("there is no variable r"), std::string::npos);
    // Results of kinds that the commands do not read are no hindrance
    EXPECT_EQ(printed("noise v(b) V1 lin 1 1k 1k\nlet r = vector(3)*2\nlet r[0] = 7\nprint r[0]+r[2]"), "r[0]+r[2] = 11\n");
    // The name keeps outlasting them with another waveform, whose places stay, and with a number
    const std::string other = "let r = vector(2)\n" + kSweep + "\nlet r = v(a)\nop\n";
    expect_values(points_of(other, "integ(r)"), {0.0, 0.5, 2.0, 4.5, 8.0, 12.5});
    EXPECT_EQ(printed("let r = vector(2)\nop\nlet r = 4\nop\nprint r"), "r = 4\n");
    EXPECT_EQ(printed("let r = vector(2)\nop\nmeas dc m max v(b)\n" + kSweep + "\nmeas dc r max v(b)\nop\nprint r"), "r = 2.5\n");
    EXPECT_EQ(Commands("let r = vector(2)\necho $&r").messages, "$&r is a waveform of 2 points: take one of them, let x=r[0], or its vecmax()\n");
}

// A name from before the first analysis outlasts every one, also with a waveform
TEST(ControlWaveforms, UnderANameFromBeforeTheFirstAnalysis) {
    const std::string p = "let p = 0\n" + kSweep + "\nlet p = v(a)*2\n";
    // Behind its analysis it is one of the others: in the table, for meas and for wrdata
    const Commands there(p + "print p v(b)\nmeas dc top max p\nwrdata f p v(b)\nprint top");
    EXPECT_EQ(there.messages, "");
    EXPECT_EQ(there.text(), "top = 10\n");
    expect_values(column(there, 0, 0), {0.0, 2.0, 4.0, 6.0, 8.0, 10.0});
    EXPECT_EQ(there.parsed.config.output.print_dc_signals.size(), 2u);
    // Behind the next ones it keeps its values and its scale
    for (const std::string next : {"op\n", "dc V1 0 1 1\n", "op\ndc V1 0 9 1\n", "noise v(b) V1 lin 1 1k 1k\n"}) {
        expect_values(points_of(p + next, "p"), {0.0, 2.0, 4.0, 6.0, 8.0, 10.0});
        expect_values(points_of(p + next, "integ(p)"), {0.0, 1.0, 4.0, 9.0, 16.0, 25.0});
    }
    EXPECT_EQ(printed("let p = 0\ndc V1 0 2 2\nlet p = v(a)\nop\nprint p"), "\n=== Selected Points ===\nV1\tp\n0\t0\n2\t2\n");
    EXPECT_EQ(Commands(p + "dc V1 0 1 1\nmeas dc top max p").messages, "meas top: p has points of its own, and a measure takes those of dc2; left out\n");
    // A run compared with the first one, on the plot of the second
    const Commands compared(p + "alter R1 = 3k\n" + kSweep + "\nlet d = p - v(b)\nprint d p-v(a)\nmeas dc top max d\nprint top");
    EXPECT_EQ(compared.messages, "");
    expect_values(column(compared, 1, 0), {0.0, 1.75, 3.5, 5.25, 7.0, 8.75});
    expect_values(column(compared, 1, 1), {0.0, 1.0, 2.0, 3.0, 4.0, 5.0});
    EXPECT_EQ(compared.text(), "top = 8.75\n");
    // Points of it, another value, and a measure with its name
    expect_values(points_of(p + "op\nlet p[1] = 7\nop", "p[0,2]"), {0.0, 7.0, 4.0});
    EXPECT_EQ(printed(p + "op\nlet p = 3\nop\nprint p"), "p = 3\n");
    EXPECT_EQ(printed("let p = 0\n" + kSweep + "\nmeas dc p max v(b)\nlet p = v(a)\nprint p[5]\nop\nprint p[5]"), "p[5] = 5\np[5] = 5\n");
    EXPECT_EQ(printed("let p = 0\n" + kSweep + "\nlet p = v(a)\nop\n" + kSweep + "\nmeas dc p max v(b)\nop\nprint p"), "p = 2.5\n");
}

// The running mean of the points and the waveform over its largest magnitude, as in ngspice-47 (run 2026-12-27)
TEST(ControlWaveforms, RunningMeanAndNorm) {
    const Commands commands("dc V1 -4 2 2\nlet m = avg(v(b))\nlet n = norm(v(b))\nprint m[0] m[1] m[2] m[3]\nprint n[0] n[1] n[2] n[3]\n"
                            "print avg(v(b))[3]-mean(v(b)) avg(v(b)[1,2])[1] avg(5) norm(-5)");
    EXPECT_EQ(commands.text(), "m[0] = -2\nm[1] = -1.5\nm[2] = -1\nm[3] = -0.5\nn[0] = -1\nn[1] = -0.5\nn[2] = 0\nn[3] = 0.5\n"
                               "avg(v(b))[3]-mean(v(b)) = 0\navg(v(b)[1,2])[1] = -0.5\navg(5) = 5\nnorm(-5) = -1\n");
    EXPECT_EQ(commands.messages, "");
    // Over all points of a nested sweep; of complex numbers
    EXPECT_EQ(printed("dc V1 0 2 1 R1 1k 3k 2k\nprint avg(v(a))[5] avg(v(a))[3]"), "avg(v(a))[5] = 1\navg(v(a))[3] = 0.75\n");
    EXPECT_EQ(printed("ac lin 3 1k 3k\nlet z = (3,4)*real(v(a))\nprint norm(z)[1] avg(z)[2]"), "norm(z)[1] = 0.6,0.8\navg(z)[2] = 3,4\n");
    EXPECT_EQ(Commands("dc V1 0 2 1\nlet n = norm(0*v(a))").messages, "LET command failed for 'n': 0*v(a) is 0 at every point\n");
}

// b is v(b), as ngspice-47 names the voltages of its plots; what has a value of that
// name stands before the node
TEST(ControlResults, NamesOfNodes) {
    EXPECT_EQ(printed("dc V1 0 10 1\nprint b[3] (a-b)[4] vecmax(b) dc1.b[2]\nlet x = b[1]*2\nprint x"),
              "b[3] = 1.5\n(a-b)[4] = 2\nvecmax(b) = 5\ndc1.b[2] = 1\nx = 1\n");
    EXPECT_EQ(printed("op\nif b > 0.4\necho above\nend\nalter R2 = 2k*b\nop\nlet c = b"), "above\n");
    EXPECT_EQ(printed("dc V1 0 10 1\nlet b = 7\nprint b v(b)[2]"), "b = 7\nv(b)[2] = 1\n");
    EXPECT_EQ(printed("dc V1 0 10 1\nmeas dc a max v(b)\nprint a"), "a = 5\n");
    EXPECT_EQ(printed("dc V1 0 10 1\nprint v1#branch[2] dc1.V1#Branch[4]"), "i(v1)[2] = -0.001\ndc1.i(V1)[4] = -0.002\n");
    // The signal of a table is v(b), and b of an operating point its number
    const Commands table("tran 1u 2u\nprint b\nmeas tran top max b\nmeas tran half when b=0.4 cross=1");
    EXPECT_EQ(table.parsed.config.output.print_tran_signals, std::vector<std::string>{"v(b)"});
    EXPECT_EQ(table.parsed.config.measures.at(0).signal, "v(b)");
    // In a subcircuit, and between two of them
    const std::string nested = "t\nV1 a 0 4\nX1 a mid s\nX2 mid 0 s\n.subckt s p q\nR1 p in 1k\nR2 in q 1k\n.ends\n";
    EXPECT_EQ(Commands("op\nprint mid*2 x1.in+1 op1.x2.in\nlet m = mid\nprint m", nested).text(), "op1.x2.in = 1\nm = 2\n");
    // Without a result, and what is no node
    EXPECT_NE(Commands("let x = b").messages, "");
    EXPECT_NE(Commands("op\nlet x = zz").messages, "");
}

// ngspice does not read parameters in its commands: a name alone in print is the node
TEST(ControlResults, ANodeWithTheNameOfAParameter) {
    const std::string circuit = ".param b = 3\n";
    const Commands commands("op\nprint b\nprint b*2\nlet x = b\nprint x v(b)", kDivider + circuit);
    EXPECT_EQ(commands.text(), "x = 3\n");
    EXPECT_EQ(commands.parsed.config.output.print_op_signals, (std::vector<std::string>{"v(b)", "b*2", "v(b)"}));
    EXPECT_EQ(commands.messages, "b is a parameter and a node of the netlist: b*2 takes the parameter; write v(b) for the node\n");
}

TEST(ControlWaveforms, WhatIsRefused) {
    const auto message = [](const std::string& command) { return Commands("dc V1 0 4 1\nlet p = v(b)\n" + command).messages; };
    // Where one number is needed
    EXPECT_EQ(message("if p > 1\necho no\nend"), "IF condition evaluation failed: p > 1 has 5 points in dc1, and one number is needed: "
                                                 "name the point, as in v(b)[0], or take mean(), vecmax() or vecmin()\n");
    EXPECT_NE(message("alter R2 = p").find("one number is needed"), std::string::npos);
    EXPECT_EQ(message("echo $&p"), "$&p is a waveform of 5 points: take one of them, let x=p[0], or its vecmax()\n");
    // Waveforms of another length, and of another analysis
    EXPECT_EQ(message("dc V1 0 2 1\nlet d = v(b) - dc1.p"), "LET command failed for 'd': v(b) has 3 points and dc1.p has 5\n");
    EXPECT_EQ(message("dc V1 0 2 1\nlet d = dc1.p"), "LET command failed for 'd': the waveform has 5 points, and dc2 has 3\n");
    EXPECT_EQ(message("dc V1 0 2 1\nprint dc1.p"), "print dc1.p: it has 5 points, and dc2 has 3: write it behind setplot dc1; left out\n");
    EXPECT_EQ(message("dc V1 0 2 1\nprint p"), "print p: p is a waveform of dc1: read it as dc1.p, or behind setplot dc1; left out\n");
    EXPECT_EQ(message("print dc1.zz"), "print dc1.zz: dc1 has no variable zz; left out\n");
    // These are taken (ControlRanges), and other parts of ngspice's language are not here
    EXPECT_EQ(message("let p[1] = 7"), "");
    EXPECT_EQ(message("let w = p[2,4]"), "");
    for (const std::string name : {"unwrap", "ifft", "fft"}) {
        EXPECT_EQ(message("let w = " + name + "(5)"),
                  "LET command failed for 'w': the function " + name + "() of ngspice is not implemented here\n");
    }
    EXPECT_EQ(message("noise v(b) V1 lin 1 1k 1k\nprint db(onoise_spectrum)"),
              "print db(onoise_spectrum): the commands read results of op, dc, tran and ac, not of noise2; left out\n");
    // Functions of whole waveforms
    EXPECT_EQ(message("let w = integ(5)"), "LET command failed for 'w': integ() takes a waveform, and 5 is one number\n");
    EXPECT_EQ(message("let w = mean(p, 2)"), "LET command failed for 'w': mean() takes one argument\n");
    EXPECT_EQ(message("let w = vecmax(1/p)"), "LET command failed for 'w': vecmax(1/p) is not a finite number\n");
    // Complex numbers have no order
    const auto in_ac = [](const std::string& command) { return Commands("ac lin 3 1k 3k\nlet h = v(b)/v(a)\n" + command).messages; };
    EXPECT_EQ(in_ac("print vecmax(h)"), "print vecmax(h): h is a complex number in AC: name a part of it, mag(h), db(h), ph(h), real(h), imag(h); left out\n");
    EXPECT_EQ(in_ac("let w = h > 1"), "LET command failed for 'w': complex numbers are computed with + - * / ^ and functions, and here stands >\n");
    EXPECT_NE(in_ac("let w = h[1]\nif w > 1\nend").find("mag(w)"), std::string::npos);
}
