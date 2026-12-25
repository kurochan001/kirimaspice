// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// tests/unit/test_measure_transient.cpp
// .MEASURE TRAN, from the netlist to the values (measure::transient_measures).
//
// The wave is piecewise linear with its corners on the time grid, so every
// measure has a closed form: V1 = PWL(0 0 1m 0 2m 4 3m 4 4m 0 5m 0) over
// two equal resistors gives v(out) = 0 until 1 ms, a ramp to 2 V at 2 ms,
// 2 V until 3 ms and a ramp back to 0 at 4 ms. ngspice-45.2 gives the same
// values for FIND, WHEN, TRIG/TARG, PP, INTEG and AVG over whole segments
// (run 2026-11-28). Over an interval that ends between or on its time
// points its MAX, MIN and AVG differ from the closed forms (MAX FROM=1m
// TO=1.5m gives 0.9 at 1.45 ms there, AVG FROM=1.25m TO=1.75m gives 0.9);
// the values here are those of the wave.

#include "kirimaspice/measure/measure.hpp"
#include "kirimaspice/measure/analysis_measures.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"

#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/spdlog.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

using namespace kirimaspice;

namespace {

const char* const kWave = "V1 in 0 PWL(0 0 1m 0 2m 4 3m 4 4m 0 5m 0)\n"
                          "R1 in out 1k\n"
                          "R2 out 0 1k\n"
                          ".tran 0.1m 5m 0 0.1m\n";

struct Run {
    std::map<std::string, MeasureResult> by_name;
    std::vector<std::string> order;
    std::string warnings;
    std::size_t measures_read = 0;
};

/// The measures of a netlist's transient, with the warnings of the parser
Run run(const std::string& lines, const std::string& circuit = kWave) {
    Run out;
    std::ostringstream captured;
    auto sink = std::make_shared<spdlog::sinks::ostream_sink_mt>(captured);
    sink->set_pattern("%v");
    auto logger = std::make_shared<spdlog::logger>("measure_transient", sink);
    logger->set_level(spdlog::level::warn);
    const auto previous = spdlog::default_logger();
    spdlog::set_default_logger(logger);
    parser::NetlistParser parser;
    auto parsed = parser.parse_string("measures\n" + circuit + lines + ".end\n");
    spdlog::set_default_logger(previous);
    out.warnings = captured.str();
    if (!parsed.circuit) {
        return out;
    }
    out.measures_read = parsed.config.measures.size();
    solvers::TransientSolver solver(*parsed.circuit, parsed.config);
    const auto& tran = parsed.config.transient;
    const auto result = solver.solve(tran.start_time, tran.end_time, std::min(tran.initial_step, tran.max_step));
    if (result.status != ConvergenceStatus::SUCCESS) {
        return out;
    }
    const measure::MeasureNames names{parsed.config.global_params, parsed.config.global_funcs};
    for (const auto& m :
         measure::transient_measures(parsed.config.measures, *parsed.circuit, result, names)) {
        out.by_name[m.name] = m;
        out.order.push_back(m.name);
    }
    return out;
}

/// The value of a measure that succeeded, NaN otherwise
Real value(const Run& r, const std::string& name) {
    const auto it = r.by_name.find(name);
    return (it != r.by_name.end() && it->second.success) ? it->second.value : std::nan("");
}

}  // namespace

TEST(MeasureTransient, FindAndWhen) {
    const auto r = run(".meas tran f1 find v(out) at=1.05m\n"
                       ".meas tran f2 find v(out) at=1.95m\n"
                       ".meas tran f3 find v(out) at=2.05m\n"
                       ".meas tran w1 when v(out)=1\n"
                       ".meas tran w2 when v(out)=1 fall=1\n"
                       ".meas tran w3 when v(out)=1 cross=2\n"
                       ".meas tran w4 when v(out)=1 rise=last\n"
                       ".meas tran w5 when v(out)=1 cross=last\n"
                       ".meas tran w6 when v(out)=1 td=2.5m\n"
                       ".meas tran w7 when v(out)=1 from=2m to=5m\n"
                       ".meas tran fw find v(in) when v(out)=1 fall=1\n");
    EXPECT_EQ(r.warnings, "");
    EXPECT_NEAR(value(r, "f1"), 0.1, 1e-9);
    EXPECT_NEAR(value(r, "f2"), 1.9, 1e-9);
    EXPECT_NEAR(value(r, "f3"), 2.0, 1e-9);
    EXPECT_NEAR(value(r, "w1"), 1.5e-3, 1e-12);
    EXPECT_NEAR(value(r, "w2"), 3.5e-3, 1e-12);
    EXPECT_NEAR(value(r, "w3"), 3.5e-3, 1e-12);
    EXPECT_NEAR(value(r, "w4"), 1.5e-3, 1e-12);
    EXPECT_NEAR(value(r, "w5"), 3.5e-3, 1e-12);
    EXPECT_NEAR(value(r, "w6"), 3.5e-3, 1e-12);
    EXPECT_NEAR(value(r, "w7"), 3.5e-3, 1e-12);
    EXPECT_NEAR(value(r, "fw"), 2.0, 1e-9);
}

// The target less the trigger: negative when the target comes first, as in
// ngspice-45.2 (-2.5 ms for `neg`)
TEST(MeasureTransient, TrigAndTarg) {
    const auto r = run(".meas tran d1 trig v(out) val=0.5 rise=1 targ v(out) val=0.5 fall=1\n"
                       ".meas tran d2 trig at=1m targ v(out) val=1.5 rise=1\n"
                       ".meas tran neg trig v(out) val=0.5 fall=1 targ v(out) val=0.5 rise=1\n"
                       ".meas tran d3 trig v(in) val=2 rise=1 targ v(out) val=1 fall=1 td=1m\n");
    EXPECT_EQ(r.warnings, "");
    EXPECT_NEAR(value(r, "d1"), 2.5e-3, 1e-12);
    EXPECT_NEAR(*r.by_name.at("d1").trig_time, 1.25e-3, 1e-12);
    EXPECT_NEAR(*r.by_name.at("d1").targ_time, 3.75e-3, 1e-12);
    EXPECT_NEAR(value(r, "d2"), 0.75e-3, 1e-12);
    EXPECT_NEAR(value(r, "neg"), -2.5e-3, 1e-12);
    // v(in) = 2 at 1.5 ms, v(out) = 1 falling at 3.5 ms
    EXPECT_NEAR(value(r, "d3"), 2.0e-3, 1e-12);
}

TEST(MeasureTransient, OverARange) {
    const auto r = run(".meas tran mx max v(out) from=1m to=1.5m\n"
                       ".meas tran mx2 max v(out) from=1.25m to=1.75m\n"
                       ".meas tran mn min v(out) from=2.5m to=3.5m\n"
                       ".meas tran top max v(out)\n"
                       ".meas tran pk pp v(out)\n"
                       ".meas tran av avg v(out) from=1m to=3m\n"
                       ".meas tran avx avg v(out) from=1.25m to=1.75m\n"
                       ".meas tran av2 avg v(out)\n"
                       ".meas tran ig integ v(out) from=1m to=4m\n"
                       ".meas tran ig2 integral v(out)\n"
                       ".meas tran flat rms v(out) from=2m to=3m\n"
                       ".meas tran rm rms v(out) from=1m to=2m\n");
    EXPECT_EQ(r.warnings, "");
    // The ends of the interval count: the ramp reaches 1 V at 1.5 ms
    EXPECT_NEAR(value(r, "mx"), 1.0, 1e-9);
    EXPECT_NEAR(*r.by_name.at("mx").at_time, 1.5e-3, 1e-12);
    EXPECT_NEAR(value(r, "mx2"), 1.5, 1e-9);
    EXPECT_NEAR(*r.by_name.at("mx2").at_time, 1.75e-3, 1e-12);
    EXPECT_NEAR(value(r, "mn"), 1.0, 1e-9);
    EXPECT_NEAR(*r.by_name.at("mn").at_time, 3.5e-3, 1e-12);
    EXPECT_NEAR(value(r, "top"), 2.0, 1e-9);
    EXPECT_NEAR(value(r, "pk"), 2.0, 1e-9);
    EXPECT_NEAR(value(r, "av"), 1.5, 1e-9);
    EXPECT_NEAR(value(r, "avx"), 1.0, 1e-9);
    EXPECT_NEAR(value(r, "av2"), 0.8, 1e-9);
    EXPECT_NEAR(value(r, "ig"), 4e-3, 1e-12);
    EXPECT_NEAR(value(r, "ig2"), 4e-3, 1e-12);
    EXPECT_NEAR(*r.by_name.at("ig").range_from, 1e-3, 1e-15);
    EXPECT_NEAR(*r.by_name.at("ig").range_to, 4e-3, 1e-15);
    EXPECT_NEAR(value(r, "flat"), 2.0, 1e-9);
    // RMS integrates y^2 by the trapezoidal rule over the time points
    // (MeasureEngine::integrate_range): for the ramp 2x in ten steps of
    // h = 0.1 the mean of y^2 is 4 (1/3 + h^2/6), where the square of the
    // straight line has 4/3
    EXPECT_NEAR(value(r, "rm"), std::sqrt(4.0 * (1.0 / 3.0 + 0.01 / 6.0)), 1e-9);
}

// Where the wave has its extreme more than once, the last x is reported:
// v(out) is 2 V from 2 to 3 ms and 0 at 0 and from 4 to 5 ms. ngspice-45.2
// prints at= 3e-03, 5e-03 and 3e-03 for these (run 2026-11-28).
TEST(MeasureTransient, ExtremeThatLastsIsReportedAtItsEnd) {
    const auto r =
        run(".meas tran last max v(out)\n"
            ".meas tran low min v(out)\n"
            ".meas tran mid max v(out) from=2.5m to=5m\n");
    EXPECT_NEAR(value(r, "last"), 2.0, 1e-9);
    EXPECT_NEAR(*r.by_name.at("last").at_x, 3e-3, 1e-12);
    EXPECT_NEAR(value(r, "low"), 0.0, 1e-9);
    EXPECT_NEAR(*r.by_name.at("low").at_x, 5e-3, 1e-12);
    EXPECT_NEAR(*r.by_name.at("mid").at_x, 3e-3, 1e-12);
}

// Signals as .TF and .SENS read them: a current of a voltage source (into
// its + terminal) and a difference of nodes; keywords in either case and
// blanks around "="
TEST(MeasureTransient, SignalsAndSpelling) {
    const auto r = run(".meas tran i1 find i(V1) at=2.5m\n"
                       ".measure tran vd find v(in,out) at=2.5m\n"
                       ".MEAS TRAN up WHEN V(out) = 1 RISE = 1\n"
                       ".MEASURE TRAN D TRIG V(out) VAL = 0.5 RISE = 1 TARG V(out) VAL = 0.5 FALL = 1\n");
    EXPECT_EQ(r.warnings, "");
    EXPECT_NEAR(value(r, "i1"), -2e-3, 1e-12);
    EXPECT_NEAR(value(r, "vd"), 2.0, 1e-9);
    EXPECT_NEAR(value(r, "up"), 1.5e-3, 1e-12);
    EXPECT_NEAR(value(r, "D"), 2.5e-3, 1e-12);
}

// A value may be a parameter or an expression of parameters, bare, in braces
// or in quotes, with blanks inside them; ngspice-45.2 gives the same values
// (1.25 ms, 2 V, 2 V, 2.25 ms and 2 V; run 2026-11-28)
TEST(MeasureTransient, ValuesByParameters) {
    const auto r =
        run(".param half=0.5 tmid=2.5m\n"
            ".meas tran a when v(out)={half}\n"
            ".meas tran b find v(out) at='tmid'\n"
            ".meas tran c find v(out) at=tmid\n"
            ".meas tran d trig v(out) val={half} rise=1 targ v(out) val='half * 2' fall=1\n"
            ".meas tran e max v(out) from={ tmid } to=5m\n"
            ".meas tran bad find v(out) at=nosuchname\n");
    EXPECT_NEAR(value(r, "a"), 1.25e-3, 1e-12);
    EXPECT_NEAR(value(r, "b"), 2.0, 1e-9);
    EXPECT_NEAR(value(r, "c"), 2.0, 1e-9);
    EXPECT_NEAR(value(r, "d"), 2.25e-3, 1e-12);
    EXPECT_NEAR(value(r, "e"), 2.0, 1e-9);
    // A name that is no parameter: the line is named, and it is no error
    EXPECT_EQ(r.by_name.count("bad"), 0u);
    EXPECT_NE(r.warnings.find(".meas tran bad find v(out) at=nosuchname is not evaluated"),
              std::string::npos)
        << r.warnings;
}

// A crossing on an end of the interval counts: at TD, at FROM, at TO, and on
// the last time point. v(out) crosses 1 V at 1.5 ms and at 3.5 ms, reaches
// 2 V at 2 ms and returns to 0 at 4 ms; a run that stops at 1.5 ms ends on
// the crossing. ngspice-45.2 leaves a crossing on TD, FROM or TO out (it
// gives 3.5 ms for TD=1.5m and "out of interval" for the two intervals; run
// 2026-11-28).
TEST(MeasureTransient, CrossingOnAnEndOfTheInterval) {
    const auto r =
        run(".meas tran e1 when v(out)=1 td=1.5m\n"
            ".meas tran e2 when v(out)=1 from=1.5m to=3m\n"
            ".meas tran e3 when v(out)=1 from=1m to=1.5m\n"
            ".meas tran e4 when v(out)=2 rise=1\n"
            ".meas tran e5 when v(out)=0 fall=1\n"
            ".meas tran e6 when v(out)=1 td=1.6m\n");
    EXPECT_NEAR(value(r, "e1"), 1.5e-3, 1e-12);
    EXPECT_NEAR(value(r, "e2"), 1.5e-3, 1e-12);
    EXPECT_NEAR(value(r, "e3"), 1.5e-3, 1e-12);
    EXPECT_NEAR(value(r, "e4"), 2.0e-3, 1e-12);
    EXPECT_NEAR(value(r, "e5"), 4.0e-3, 1e-12);
    EXPECT_NEAR(value(r, "e6"), 3.5e-3, 1e-12);

    const auto last = run(".meas tran end when v(out)=1\n",
                          "V1 in 0 PWL(0 0 1m 0 2m 4 3m 4 4m 0 5m 0)\nR1 in out 1k\nR2 out 0 1k\n"
                          ".tran 0.1m 1.5m 0 0.1m\n");
    EXPECT_NEAR(value(last, "end"), 1.5e-3, 1e-12);
}

// The meas command of a .control block is read as a .MEASURE line, as the
// block's tran is read as .TRAN
TEST(MeasureTransient, MeasCommandOfAControlBlock) {
    const auto r = run(".control\ntran 0.1m 5m 0 0.1m\nmeas tran top max v(out)\n"
                       "meas tran w when v(out)=1 fall=1\n.endc\n",
                       "V1 in 0 PWL(0 0 1m 0 2m 4 3m 4 4m 0 5m 0)\nR1 in out 1k\nR2 out 0 1k\n");
    EXPECT_EQ(r.measures_read, 2u);
    EXPECT_NEAR(value(r, "top"), 2.0, 1e-9);
    EXPECT_NEAR(value(r, "w"), 3.5e-3, 1e-12);
}

// PARAM=<expression> of the measures of the analysis, the parameters and the
// functions of the netlist, evaluated after the other measures: `early`
// names a measure that stands after it. top = 2 V and w = 1.5 ms, so
// ratio = 4000/3; ngspice-45.2 gives the same values (run 2026-11-29).
TEST(MeasureTransient, ParamOfMeasuresAndParameters) {
    const auto r =
        run(".param half=0.5 k=3\n"
            ".func dbl(x) {2*x}\n"
            ".meas tran early param='top*2'\n"
            ".meas tran top max v(out)\n"
            ".meas tran w when v(out)=1\n"
            ".meas tran ratio param='top/w'\n"
            ".meas tran twice param='top*2'\n"
            ".meas tran withp param='top*k+half'\n"
            ".meas tran onlyp param='k*half'\n"
            ".meas tran chain param='twice+1'\n"
            ".meas tran bare param=top*3\n"
            ".meas tran braces param={top*4}\n"
            ".meas tran spaced param = 'top * 2 + 1'\n"
            ".meas tran fn param='max(top,5)+sqrt(16)'\n"
            ".meas tran fd param='dbl(top)+k'\n"
            ".MEAS TRAN upper PARAM='TOP*2'\n");
    EXPECT_EQ(r.warnings, "");
    EXPECT_NEAR(value(r, "early"), 4.0, 1e-9);
    EXPECT_NEAR(value(r, "ratio"), 4000.0 / 3.0, 1e-6);
    EXPECT_NEAR(value(r, "twice"), 4.0, 1e-9);
    EXPECT_NEAR(value(r, "withp"), 6.5, 1e-9);
    EXPECT_NEAR(value(r, "onlyp"), 1.5, 1e-12);
    EXPECT_NEAR(value(r, "chain"), 5.0, 1e-9);
    EXPECT_NEAR(value(r, "bare"), 6.0, 1e-9);
    EXPECT_NEAR(value(r, "braces"), 8.0, 1e-9);
    EXPECT_NEAR(value(r, "spaced"), 5.0, 1e-9);
    EXPECT_NEAR(value(r, "fn"), 9.0, 1e-9);
    EXPECT_NEAR(value(r, "fd"), 7.0, 1e-9);
    EXPECT_NEAR(value(r, "upper"), 4.0, 1e-9);
    // No points are printed for it
    EXPECT_FALSE(r.by_name.at("ratio").at_x.has_value());
    EXPECT_FALSE(r.by_name.at("ratio").range_from.has_value());
}

// Values of measures go into the expression whatever their size and sign:
// the same wave with nanoseconds for milliseconds has d = 2.5 ns, w = 1.5 ns,
// neg = -2.5 ns and imin = -2 mA. ngspice-45.2 gives 4e+08, 1.33333e+09,
// -5e-09, 0 and 2.25e-18 (run 2026-11-29).
TEST(MeasureTransient, ParamOfSmallAndNegativeValues) {
    const auto r =
        run(".meas tran top max v(out)\n"
            ".meas tran w when v(out)=1\n"
            ".meas tran d trig v(out) val=0.5 rise=1 targ v(out) val=0.5 fall=1\n"
            ".meas tran neg trig v(out) val=0.5 fall=1 targ v(out) val=0.5 rise=1\n"
            ".meas tran imin min i(V1)\n"
            ".meas tran inv param='1/d'\n"
            ".meas tran slew param='top/w'\n"
            ".meas tran negp param='neg*2'\n"
            ".meas tran ip param='imin*1k+top'\n"
            ".meas tran tiny param='w*w'\n",
            "V1 in 0 PWL(0 0 1n 0 2n 4 3n 4 4n 0 5n 0)\nR1 in out 1k\nR2 out 0 1k\n"
            ".tran 0.1n 5n 0 0.1n\n");
    EXPECT_NEAR(value(r, "inv"), 4e8, 4e8 * 1e-9);
    EXPECT_NEAR(value(r, "slew"), 4e9 / 3.0, 4e9 / 3.0 * 1e-9);
    EXPECT_NEAR(value(r, "negp"), -5e-9, 5e-9 * 1e-9);
    EXPECT_NEAR(value(r, "ip"), 0.0, 1e-9);
    EXPECT_NEAR(value(r, "tiny"), 2.25e-18, 2.25e-18 * 1e-9);
}

// What a PARAM may not use, as in ngspice-45.2 (run 2026-11-29): a measure
// that failed, a PARAM that stands after it, and so each of two that name
// each other, and a name that is nothing. A measure hides a parameter and a
// constant of its name: k is the measure (2), not the .param (3), and e is
// the measure (1), not Euler's number.
TEST(MeasureTransient, ParamThatCannotBeEvaluatedFailsByName) {
    const auto r =
        run(".param k=3\n"
            ".meas tran top max v(out)\n"
            ".meas tran never when v(out)=3\n"
            ".meas tran usebad param='never*2'\n"
            ".meas tran p1 param='p2+1'\n"
            ".meas tran p2 param='top*2'\n"
            ".meas tran c1 param='c2+1'\n"
            ".meas tran c2 param='c1+1'\n"
            ".meas tran unknown param='nosuch*2'\n"
            ".meas tran k max v(out)\n"
            ".meas tran usek param='k*10'\n"
            ".meas tran e find v(out) at=1.5m\n"
            ".meas tran usee param='e*2'\n");
    for (const char* name : {"usebad", "p1", "c1", "c2", "unknown"}) {
        EXPECT_FALSE(r.by_name.at(name).success) << name;
    }
    EXPECT_NE(r.by_name.at("usebad").error_message.find("never"), std::string::npos);
    EXPECT_NE(r.by_name.at("p1").error_message.find("p2"), std::string::npos);
    EXPECT_NE(r.by_name.at("unknown").error_message.find("nosuch"), std::string::npos);
    EXPECT_NEAR(value(r, "p2"), 4.0, 1e-9);
    EXPECT_NEAR(value(r, "usek"), 20.0, 1e-9);
    EXPECT_NEAR(value(r, "e"), 1.0, 1e-9);
    EXPECT_NEAR(value(r, "usee"), 2.0, 1e-9);
}

// A measure that cannot be evaluated fails with its reason, and the others
// are evaluated, in the order of the netlist
TEST(MeasureTransient, FailedMeasureDoesNotStopTheOthers) {
    const auto r = run(".meas tran late trig v(out) val=0.5 rise=1 td=2m targ v(out) val=0.5 fall=1\n"
                       ".meas tran second when v(out)=1 rise=2\n"
                       ".meas tran beyond find v(out) at=6m\n"
                       ".meas tran nosig max v(nowhere)\n"
                       ".meas tran high when v(out)=3\n"
                       ".meas tran good max v(out)\n");
    EXPECT_EQ(r.order, (std::vector<std::string>{"late", "second", "beyond", "nosig", "high", "good"}));
    for (const char* name : {"late", "second", "beyond", "nosig", "high"}) {
        EXPECT_FALSE(r.by_name.at(name).success) << name;
        EXPECT_FALSE(r.by_name.at(name).error_message.empty()) << name;
    }
    EXPECT_NE(r.by_name.at("nosig").error_message.find("v(nowhere)"), std::string::npos);
    EXPECT_NEAR(value(r, "good"), 2.0, 1e-9);
}

// Lines the program does not evaluate are named with their text in a
// warning and are no error: a measure of another analysis and DERIV (which
// ngspice-45.2 rejects too)
TEST(MeasureTransient, LinesThatAreNotEvaluatedAreNamed) {
    const auto r =
        run(".meas sp dd max v(out)\n"
            ".meas noise g max v(out)\n"
            ".meas tran d deriv v(out) at=1m\n"
            ".meas tran ok max v(out)\n");
    EXPECT_EQ(r.measures_read, 1u);
    EXPECT_NEAR(value(r, "ok"), 2.0, 1e-9);
    for (const char* line :
         {".meas sp dd max v(out)", ".meas noise g max v(out)", ".meas tran d deriv v(out) at=1m"}) {
        EXPECT_NE(r.warnings.find(std::string(line) + " is not evaluated"), std::string::npos)
            << line << "\n" << r.warnings;
    }
}

// GOAL, MINVAL and WEIGHT belong to the optimizers of other simulators: the
// measure is evaluated without them, and a warning says so
TEST(MeasureTransient, TheGoalOfAnotherOptimizerIsLeftOut) {
    const auto r =
        run(".meas tran g max v(out) goal=2\n"
            ".meas tran h max v(out) from=0 to=1.5m GOAL = 1 weight=3 minval=1e-3\n"
            ".meas tran w when v(out)=1 goal='2*1m' rise=1\n"
            ".meas tran p param='g*2' goal=5\n"
            ".meas tran goal param='g*3'\n");
    EXPECT_EQ(r.measures_read, 5u);
    EXPECT_NEAR(value(r, "g"), 2.0, 1e-9);
    EXPECT_NEAR(value(r, "h"), 1.0, 1e-9);
    EXPECT_NEAR(value(r, "w"), 1.5e-3, 1e-12);
    EXPECT_NEAR(value(r, "p"), 4.0, 1e-9);
    EXPECT_NEAR(value(r, "goal"), 6.0, 1e-9);
    EXPECT_NE(r.warnings.find(".MEASURE g is evaluated without GOAL;"), std::string::npos) << r.warnings;
    EXPECT_NE(r.warnings.find(".MEASURE h is evaluated without GOAL, WEIGHT, MINVAL;"), std::string::npos)
        << r.warnings;
    EXPECT_EQ(r.warnings.find(".MEASURE goal"), std::string::npos) << r.warnings;
}

// WHEN <signal>=<signal>: where the two cross. Beside the wave, v(ref)
// falls in a straight line from 1.5 V to 0.5 V over the 5 ms. v(out) rises
// through it where 2000 (t - 1 ms) = 1.5 - 200 t, at t = 3.5/2200 s, and
// falls through it where 8 - 2000 t = 1.5 - 200 t, at t = 6.5/1800 s; the
// corners of both lie on the time grid, so the straight lines between the
// points give these to rounding. RISE and FALL are those of the left signal
// less the right one. ngspice-45.2 prints 1.59091e-03 and 3.61111e-03, and
// for v(in) at them 2.363636e+00 and 1.555556e+00 (run 2026-11-29).
TEST(MeasureTransient, WhenTwoSignalsCross) {
    const std::string circuit = std::string(kWave) + "V2 ref 0 PWL(0 1.5 5m 0.5)\nR3 ref 0 1k\n";
    const auto r =
        run(".meas tran t1 when v(out)=v(ref)\n"
            ".meas tran t2 when v(out)=v(ref) fall=1\n"
            ".meas tran t3 when v(out)=v(ref) cross=2\n"
            ".meas tran t4 when v(out)=v(ref) cross=last\n"
            ".meas tran t5 when v(ref)=v(out) rise=1\n"
            ".meas tran t6 when v(out)=v(ref) td=3m\n"
            ".meas tran t7 when v(out)=v(ref) from=3m to=5m\n"
            ".meas tran t8 when v(out)=v(ref) rise=2\n"
            ".meas tran f1 find v(in) when v(out)=v(ref)\n"
            ".meas tran f2 find v(in) when v(out)=v(ref) fall=1\n"
            ".meas tran gone when v(out)=v(nowhere)\n"
            ".meas tran sum when v(out)=v(ref)/2\n",
            circuit);
    const Real up = 3.5 / 2200.0, down = 6.5 / 1800.0;
    EXPECT_NEAR(value(r, "t1"), up, 1e-12);
    for (const char* name : {"t2", "t3", "t4", "t5", "t6", "t7"}) {
        EXPECT_NEAR(value(r, name), down, 1e-12) << name;
    }
    // v(in) is twice v(out), on its ramps 4000 V/s
    EXPECT_NEAR(value(r, "f1"), 4000.0 * (up - 1e-3), 1e-9);
    EXPECT_NEAR(value(r, "f2"), 4.0 - 4000.0 * (down - 3e-3), 1e-9);
    // v(out) rises through v(ref) once
    EXPECT_FALSE(r.by_name.at("t8").success);
    // A signal the analysis does not have fails the measure by its name
    EXPECT_FALSE(r.by_name.at("gone").success);
    EXPECT_NE(r.by_name.at("gone").error_message.find("v(nowhere)"), std::string::npos)
        << r.by_name.at("gone").error_message;
    // An expression that holds a signal is not a signal: the line is named
    // in a warning and not evaluated
    EXPECT_EQ(r.by_name.count("sum"), 0u);
    EXPECT_NE(r.warnings.find(".meas tran sum when v(out)=v(ref)/2 is not evaluated"),
              std::string::npos)
        << r.warnings;
}

// An RC step, 1 kohm and 1 uF: the output crosses half of the step
// tau ln 2 = 0.693147 ms after the input (ngspice-45.2: 6.931486e-04, run
// 2026-11-28). The fixed step of 10 us leaves 6.92693e-04 here, 6.6e-4 of
// the value away.
TEST(MeasureTransient, DelayOfAnRcStep) {
    const auto r = run(".meas tran tdelay trig v(in) val=0.5 rise=1 targ v(out) val=0.5 rise=1\n",
                       "V1 in 0 PULSE(0 1 0 1u 1u 5m 10m)\nR1 in out 1k\nC1 out 0 1u\n.tran 10u 4m 0 10u\n");
    EXPECT_NEAR(value(r, "tdelay"), 1e-3 * std::log(2.0), 1e-3 * 1e-3 * std::log(2.0));
}

// The engine on waveforms given by hand: a point on the threshold is one
// crossing, and a signal the analysis does not have fails the measure
// par('...') wherever a measure takes a signal. A sine of 2 V at 1 kHz across 1 kOhm has the
// power 4 mW sin^2, 2 mW on average and 2 uJ in a period, and is at 1 V after 1/12 of
// the period and again after 5/12
TEST(MeasureTransient, ExpressionsOfSignals) {
    const std::string circuit = "V9 a 0 SIN(0 2 1k)\nR9 a 0 {rl}\n.param rl=1k gain=2\n.func square(x) {x*x}\n.tran 1u 2m\n";
    const auto r = run(".meas tran pavg avg par('v(a)*i(R9)') from=1m to=2m\n"
                       ".meas tran energy integ par({v(a) * i(R9)}) from=1m to=2m\n"
                       ".meas tran pmax max par('square(v(a))/rl')\n"
                       ".meas tran rms rms par('gain*v(a)') from=1m to=2m\n"
                       ".meas tran span pp par('v(a)*gain') from=1m to=2m\n"
                       ".meas tran at find par('v(a)+time*1k') at=1.25m\n"
                       ".meas tran half when par('v(a)*gain')=2 rise=1\n"
                       ".meas tran half2 when par('v(a)*gain')=par('v(a)+1') rise=1\n"
                       ".meas tran is when par('v(a)>=1')=0.5 rise=1\n"
                       ".meas tran width trig par('v(a)*gain') val=2 rise=1 targ par('v(a)*gain') val=2 fall=1\n"
                       ".meas tran then find par('v(a)*3') when par('v(a)*gain')=2 rise=1\n"
                       ".meas tran none avg par('v(zz)*2')\n.meas tran broken avg par('v(a)*')\n"
                       ".meas tran start trig par('i(R7)') val=1 rise=1 targ v(a) val=1 rise=1\n", circuit);
    EXPECT_NEAR(value(r, "pavg"), 2e-3, 1e-8);
    EXPECT_NEAR(value(r, "energy"), 2e-6, 1e-11);
    EXPECT_NEAR(value(r, "pmax"), 4e-3, 1e-8);
    EXPECT_NEAR(value(r, "rms"), 4.0 / std::sqrt(2.0), 1e-4);
    EXPECT_NEAR(value(r, "span"), 8.0, 1e-4);
    EXPECT_NEAR(value(r, "at"), 2.0 + 1.25, 1e-4);
    for (const std::string name : {"half", "half2"}) EXPECT_NEAR(value(r, name), 1e-3 / 12.0, 1e-9) << name;
    EXPECT_NEAR(value(r, "is"), 1e-3 / 12.0, 1e-6);
    EXPECT_NEAR(value(r, "width"), 1e-3 / 3.0, 1e-9);
    EXPECT_NEAR(value(r, "then"), 3.0, 1e-9);
    const std::pair<std::string, std::string> failures[] = {
        {"none", "no signal v(zz)"}, {"broken", "cannot compile"}, {"start", "no branch current i(R7)"}};
    for (const auto& [name, reason] : failures) {
        ASSERT_TRUE(r.by_name.contains(name)) << name;
        EXPECT_FALSE(r.by_name.at(name).success) << name;
        EXPECT_NE(r.by_name.at(name).error_message.find(reason), std::string::npos) << r.by_name.at(name).error_message;
    }
}

TEST(MeasureEngineWaveforms, CrossingOnAPointAndMissingSignal) {
    measure::Waveforms waveforms;
    waveforms.x = {0.0, 1.0, 2.0, 3.0, 4.0};
    waveforms.y = [](const std::string& signal) -> std::optional<std::vector<Real>> {
        if (signal == "v(a)") return std::vector<Real>{0.0, 1.0, 2.0, 1.0, 0.0};
        return std::nullopt;
    };
    MeasureConfig when;
    when.name = "w";
    when.analysis_type = SimMode::TRANSIENT;
    when.type = MeasureType::WHEN;
    when.signal = when.when_signal = "v(a)";
    when.when_value = 1.0;
    when.when_edge = MeasureEdge::CROSS;
    when.when_occurrence = 1;
    auto first = measure::MeasureEngine::evaluate(when, waveforms);
    ASSERT_TRUE(first.success) << first.error_message;
    EXPECT_DOUBLE_EQ(first.value, 1.0);
    when.when_occurrence = 2;
    auto second = measure::MeasureEngine::evaluate(when, waveforms);
    ASSERT_TRUE(second.success) << second.error_message;
    EXPECT_DOUBLE_EQ(second.value, 3.0);
    when.when_occurrence = 3;
    EXPECT_FALSE(measure::MeasureEngine::evaluate(when, waveforms).success);
    when.when_occurrence = MeasureConfig::kLastOccurrence;
    EXPECT_DOUBLE_EQ(measure::MeasureEngine::evaluate(when, waveforms).value, 3.0);

    when.when_signal = "v(b)";
    const auto missing = measure::MeasureEngine::evaluate(when, waveforms);
    EXPECT_FALSE(missing.success);
    EXPECT_NE(missing.error_message.find("v(b)"), std::string::npos);
}
