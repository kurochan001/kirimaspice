// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// tests/unit/test_measure_dc_ac.cpp
// .MEASURE DC and .MEASURE AC, from the netlist to the values
// (measure::dc_sweep_measures, measure::ac_measures).
//
// DC: two equal resistors give v(out) = V1 / 2 over the sweep, so every
// measure has a closed form. AC: an RC low-pass of 1 kohm and 1 uF has
// H(f) = 1 / (1 + j f / fc) with fc = 1 / (2 pi R C) = 159.155 Hz; between
// two frequencies of the sweep a signal is the straight line through its
// two values, so a crossing is that of the line between the two values of
// H around it. ngspice-45.2 gives the same on the same grid of
// .ac dec 10 1 100k (run 2026-11-28): when vdb(out)=-3 at 158.780 Hz,
// when vm(out)=0.5 at 277.930 Hz, find vdb(out) at=1k = -16.07224,
// vp = -1.412965, vm = 0.1571767, vr = 0.02470452, vi = -0.1552231, and
// v(out) alone the real part.

#include "kirimaspice/measure/analysis_measures.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/ac_solver.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>
#include <complex>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace kirimaspice;

namespace {

using Results = std::map<std::string, MeasureResult>;

/// The measures of a netlist's DC sweep
Results dc(const std::string& netlist) {
    Results out;
    parser::NetlistParser parser;
    auto parsed = parser.parse_string(netlist);
    if (!parsed.circuit) {
        return out;
    }
    solvers::DCSolver solver(*parsed.circuit, parsed.config);
    DCSweepResult sweep;
    if (solver.solve_sweep(parsed.config.dc_sweep, sweep) != ConvergenceStatus::SUCCESS) {
        return out;
    }
    const measure::MeasureNames names{parsed.config.global_params, parsed.config.global_funcs};
    for (const auto& m :
         measure::dc_sweep_measures(parsed.config.measures, *parsed.circuit, sweep, names)) {
        out[m.name] = m;
    }
    return out;
}

/// The measures of a netlist's DC sweep, all of them in their order
std::vector<MeasureResult> dc_all(const std::string& netlist) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string(netlist);
    if (!parsed.circuit) {
        return {};
    }
    solvers::DCSolver solver(*parsed.circuit, parsed.config);
    DCSweepResult sweep;
    if (solver.solve_sweep(parsed.config.dc_sweep, sweep) != ConvergenceStatus::SUCCESS) {
        return {};
    }
    const measure::MeasureNames names{parsed.config.global_params, parsed.config.global_funcs};
    return measure::dc_sweep_measures(parsed.config.measures, *parsed.circuit, sweep, names);
}

/// The measures of a netlist's AC analysis
Results ac(const std::string& netlist) {
    Results out;
    parser::NetlistParser parser;
    auto parsed = parser.parse_string(netlist);
    if (!parsed.circuit) {
        return out;
    }
    solvers::ACSolver solver(*parsed.circuit, parsed.config);
    const auto result = solver.solve();
    if (result.status != ConvergenceStatus::SUCCESS) {
        return out;
    }
    const measure::MeasureNames names{parsed.config.global_params, parsed.config.global_funcs};
    for (const auto& m :
         measure::ac_measures(parsed.config.measures, *parsed.circuit, result, names)) {
        out[m.name] = m;
    }
    return out;
}

Real value(const Results& r, const std::string& name) {
    const auto it = r.find(name);
    return (it != r.end() && it->second.success) ? it->second.value : std::nan("");
}

const char* const kDivider = "divider\nV1 in 0 DC 1\nR1 in out 1k\nR2 out 0 1k\n";

const Real kCorner = 1.0 / (2.0 * M_PI * 1e3 * 1e-6);
std::complex<Real> low_pass(Real f) {
    return 1.0 / std::complex<Real>(1.0, f / kCorner);
}
/// The point k of .ac dec 10 1 100k
Real grid(int k) {
    return std::pow(10.0, k / 10.0);
}
/// Where the straight line through (x0, y0) and (x1, y1) has the value y
Real line_at(Real x0, Real y0, Real x1, Real y1, Real y) {
    return x0 + (x1 - x0) * (y - y0) / (y1 - y0);
}

}  // namespace

// v(out) = V1 / 2 for V1 from 0 to 2 V; i(V1) = -V1 / 2 kohm
TEST(MeasureDc, DividerOverASweep) {
    const auto r = dc(std::string(kDivider) + ".dc V1 0 2 0.1\n"
                                              ".meas dc w when v(out)=0.6\n"
                                              ".meas dc f find v(out) at=1.05\n"
                                              ".meas dc last find v(out) at=2\n"
                                              ".meas dc mx max v(out)\n"
                                              ".meas dc mn min i(V1) from=0.5 to=1.5\n"
                                              ".meas dc d trig v(out) val=0.3 rise=1 targ v(out) val=0.6 rise=1\n"
                                              ".meas dc av avg v(out) from=0 to=1\n"
                                              ".meas dc ig integ v(out)\n"
                                              ".meas dc fw find i(V1) when v(out)=0.5\n"
                                              ".end\n");
    EXPECT_NEAR(value(r, "w"), 1.2, 1e-9);
    EXPECT_NEAR(value(r, "f"), 0.525, 1e-9);
    EXPECT_NEAR(value(r, "last"), 1.0, 1e-9);
    EXPECT_NEAR(value(r, "mx"), 1.0, 1e-9);
    EXPECT_NEAR(*r.at("mx").at_x, 2.0, 1e-9);
    EXPECT_NEAR(value(r, "mn"), -0.75e-3, 1e-12);
    EXPECT_NEAR(*r.at("mn").at_x, 1.5, 1e-9);
    EXPECT_NEAR(value(r, "d"), 0.6, 1e-9);
    EXPECT_NEAR(value(r, "av"), 0.25, 1e-9);
    EXPECT_NEAR(value(r, "ig"), 1.0, 1e-9);
    EXPECT_NEAR(value(r, "fw"), -0.5e-3, 1e-12);
}

// A sweep through negative values: v(out) = V1 / 2 crosses -0.5 V at
// V1 = -1 V, -0.8 V at -1.6 V and -0.2 V at -0.4 V. Without TD the
// crossings are counted from the first point of the sweep, not from 0;
// ngspice-45.2 gives w = -1.00000e+00, d = 1.200000e+00 with trig=
// -1.600000e+00 and targ= -4.000000e-01, and f = -1.000000e+00 (run
// 2026-11-29).
TEST(MeasureDc, CrossingsBelowZeroOfASweepThroughNegativeValues) {
    const auto r = dc(std::string(kDivider) +
                      ".dc V1 -2 2 0.1\n"
                      ".meas dc w when v(out)=-0.5\n"
                      ".meas dc d trig v(out) val=-0.8 rise=1 targ v(out) val=-0.2 rise=1\n"
                      ".meas dc f find v(in) when v(out)=-0.5\n"
                      ".meas dc late when v(out)=-0.5 td=0\n"
                      ".meas dc after when v(out)=0.5 td=0\n.end\n");
    EXPECT_NEAR(value(r, "w"), -1.0, 1e-9);
    EXPECT_NEAR(value(r, "d"), 1.2, 1e-9);
    EXPECT_NEAR(*r.at("d").trig_time, -1.6, 1e-9);
    EXPECT_NEAR(*r.at("d").targ_time, -0.4, 1e-9);
    EXPECT_NEAR(value(r, "f"), -1.0, 1e-9);
    // TD, when the line has it, is where the count starts
    EXPECT_FALSE(r.at("late").success);
    EXPECT_NEAR(value(r, "after"), 1.0, 1e-9);
}

// WHEN <signal>=<signal>, where the two cross. DC: v(out) = V1 / 2 meets
// the 0.6 V of a second source at V1 = 1.2 V. AC: beside the low-pass a
// high-pass of the same corner, f/fc times the low-pass in magnitude, so
// the two meet at fc = 159.155 Hz; between the points 22 (158.489 Hz) and
// 23 (199.526 Hz) of the sweep each signal is a straight line, which puts
// the crossing of the two lines a little above fc. In AC the right side
// takes the parts of a signal as the left side does; ngspice-45.2 reads
// v(...) and i(...) there only (it takes i(v1)=i(v2)), and stops at
// vdb(hp) with "Undefined parameter [vdb]" (run 2026-11-29). What
// evaluates is a value, also where it looks like a part of a signal: a
// call of if(...) or of a .FUNC whose name begins with v.
TEST(MeasureDcAc, WhenTwoSignalsCross) {
    const auto d = dc(std::string(kDivider) +
                      "V2 ref 0 DC 0.6\nR3 ref 0 1k\n.dc V1 0 2 0.1\n"
                      ".meas dc x when v(out)=v(ref)\n"
                      ".meas dc up when v(out)=v(ref) rise=1\n"
                      ".meas dc down when v(out)=v(ref) fall=1\n"
                      ".meas dc at find v(in) when v(out)=v(ref)\n.end\n");
    EXPECT_NEAR(value(d, "x"), 1.2, 1e-9);
    EXPECT_NEAR(value(d, "up"), 1.2, 1e-9);
    EXPECT_FALSE(d.at("down").success);
    EXPECT_NEAR(value(d, "at"), 1.2, 1e-9);

    const auto a =
        ac("two filters\nV1 in 0 DC 0 AC 1\nR1 in lp 1k\nC1 lp 0 1u\nC2 in hp 1u\n"
           "R2 hp 0 1k\n.ac dec 10 1 100k\n"
           ".meas ac fdb when vdb(lp)=vdb(hp)\n"
           ".meas ac fm when vm(lp)=vm(hp)\n"
           ".meas ac g find vdb(lp) when vm(lp)=vm(hp)\n.end\n");
    const auto lp = [](Real f) { return std::abs(low_pass(f)); };
    const auto hp = [](Real f) { return f / kCorner * std::abs(low_pass(f)); };
    const auto db = [](Real m) { return 20.0 * std::log10(m); };
    const Real f0 = grid(22), f1 = grid(23);
    // The difference of the two signals is a straight line too
    const Real fdb = line_at(f0, db(lp(f0)) - db(hp(f0)), f1, db(lp(f1)) - db(hp(f1)), 0.0);
    const Real fm = line_at(f0, lp(f0) - hp(f0), f1, lp(f1) - hp(f1), 0.0);
    EXPECT_NEAR(value(a, "fdb"), fdb, 1e-6);
    EXPECT_NEAR(value(a, "fm"), fm, 1e-6);
    EXPECT_NEAR(fdb, kCorner, 1e-3 * kCorner);
    EXPECT_NEAR(fm, kCorner, 1e-3 * kCorner);
    // vdb(lp) on its own line at that frequency
    EXPECT_NEAR(value(a, "g"), db(lp(f0)) + (db(lp(f1)) - db(lp(f0))) * (fm - f0) / (f1 - f0),
                1e-6);

    const auto f =
        ac("low-pass\n.func vlim(x) {x-3}\nV1 in 0 DC 0 AC 1\nR1 in out 1k\nC1 out 0 1u\n"
           ".ac dec 10 1 100k\n"
           ".meas ac plain when vdb(out)=-3\n"
           ".meas ac chosen when vdb(out)=if(1,-3,-6)\n"
           ".meas ac called when vdb(out)=vlim(0)\n.end\n");
    EXPECT_NEAR(value(f, "plain"), 158.780, 1e-3);
    EXPECT_NEAR(value(f, "chosen"), value(f, "plain"), 1e-12);
    EXPECT_NEAR(value(f, "called"), value(f, "plain"), 1e-12);
}

// A sweep that falls, V1 from 2 V down to 0, is measured on its points in
// their order: v(out) = V1 / 2 falls from 1 V to 0. What a measure reads
// off the waveform (FIND, MAX, MIN, PP, AVG, RMS) is what the rising sweep
// gives; RISE and FALL are those of the points as swept, so v(out) only
// falls; a delay and an integral are negative, the x going down; FROM and
// TO name the two ends of an interval in either order; and TD is where the
// count of crossings starts on the way down. ngspice-45.2 on this circuit
// and sweep: when v(out)=0.4 gives 8.00000e-01, with fall=1 the same and
// with rise=1 "out of interval"; trig v(out) val=0.8 fall=1 targ v(out)
// val=0.2 fall=1 gives -1.200000e+00 with trig= 1.600000e+00 and targ=
// 4.000000e-01; max v(out) from=1.5 to=0.5 gives 7.500000e-01 at
// 1.500000e+00; when v(out)=0.4 with from=1.5 to=0.5 or from=0.5 to=1.5
// gives 8.00000e-01 and with from=0.1 to=0.5 "out of interval" (run
// 2026-11-29). Where it differs (TD, INTEG over FROM..TO) KNOWN_ISSUES has
// its output.
TEST(MeasureDc, SweepThatFallsIsMeasuredInTheOrderOfItsPoints) {
    const std::string measures =
        ".meas dc mx max v(out)\n"
        ".meas dc mn min v(out)\n"
        ".meas dc pp pp v(out)\n"
        ".meas dc av avg v(out)\n"
        ".meas dc rm rms v(out)\n"
        ".meas dc f find v(out) at=0.75\n"
        ".meas dc ig integ v(out)\n"
        ".meas dc w when v(out)=0.4\n"
        ".meas dc wf when v(out)=0.4 fall=1\n"
        ".meas dc wr when v(out)=0.4 rise=1\n"
        ".meas dc fw find v(in) when v(out)=0.4\n"
        ".meas dc d trig v(out) val=0.8 fall=1 targ v(out) val=0.2 fall=1\n"
        ".meas dc d2 trig at=1.5 targ v(out) val=0.2 cross=1\n"
        ".meas dc td1 when v(out)=0.4 td=1.5\n"
        ".meas dc td2 when v(out)=0.4 td=0.5\n"
        ".meas dc in1 when v(out)=0.4 from=1.5 to=0.5\n"
        ".meas dc in2 when v(out)=0.4 from=0.5 to=1.5\n"
        ".meas dc in3 when v(out)=0.4 from=0.1 to=0.5\n"
        ".meas dc av2 avg v(out) from=2 to=1\n"
        ".meas dc ig2 integ v(out) from=1.5 to=0.5\n"
        ".meas dc ig3 integ v(out) from=0.5 to=1.5\n"
        ".meas dc mx2 max v(out) from=1.5 to=0.5\n"
        ".meas dc twice param='2*w'\n"
        ".meas dc area param='ig*2'\n.end\n";
    const auto r = dc(std::string(kDivider) + ".dc V1 2 0 -0.1\n" + measures);
    const auto up = dc(std::string(kDivider) + ".dc V1 0 2 0.1\n" + measures);

    // Read off the waveform: as on the rising sweep
    for (const char* name : {"mx", "mn", "pp", "av", "rm", "f"}) {
        ASSERT_TRUE(r.at(name).success) << name;
        EXPECT_NEAR(value(r, name), value(up, name), 1e-12) << name;
    }
    EXPECT_NEAR(value(r, "mx"), 1.0, 1e-12);
    EXPECT_NEAR(*r.at("mx").at_x, 2.0, 1e-12);
    EXPECT_NEAR(*r.at("mn").at_x, 0.0, 1e-9);
    EXPECT_NEAR(value(r, "f"), 0.375, 1e-12);
    EXPECT_NEAR(value(r, "av"), 0.5, 1e-12);
    // The interval is gone through from 2 V to 0
    EXPECT_NEAR(*r.at("av").range_from, 2.0, 1e-12);
    EXPECT_NEAR(*r.at("av").range_to, 0.0, 1e-9);

    // The area with the x going down: minus that of the rising sweep, 1 V^2
    EXPECT_NEAR(value(r, "ig"), -1.0, 1e-12);
    EXPECT_NEAR(value(up, "ig"), 1.0, 1e-12);

    // Crossings in the order of the points
    EXPECT_NEAR(value(r, "w"), 0.8, 1e-12);
    EXPECT_NEAR(value(r, "wf"), 0.8, 1e-12);
    EXPECT_FALSE(r.at("wr").success);
    EXPECT_NEAR(value(r, "fw"), 0.8, 1e-12);
    EXPECT_NEAR(value(r, "d"), -1.2, 1e-12);
    EXPECT_NEAR(*r.at("d").trig_time, 1.6, 1e-12);
    EXPECT_NEAR(*r.at("d").targ_time, 0.4, 1e-12);
    EXPECT_NEAR(value(r, "d2"), -1.1, 1e-12);

    // TD on the way down: 0.8 V comes after 1.5 V and before 0.5 V
    EXPECT_NEAR(value(r, "td1"), 0.8, 1e-12);
    EXPECT_FALSE(r.at("td2").success);

    // FROM and TO, in either order
    EXPECT_NEAR(value(r, "in1"), 0.8, 1e-12);
    EXPECT_NEAR(value(r, "in2"), 0.8, 1e-12);
    EXPECT_FALSE(r.at("in3").success);
    EXPECT_NEAR(value(r, "av2"), 0.75, 1e-12);
    EXPECT_NEAR(value(r, "ig2"), -0.5, 1e-12);
    EXPECT_NEAR(value(r, "ig3"), -0.5, 1e-12);
    EXPECT_NEAR(value(r, "mx2"), 0.75, 1e-12);
    EXPECT_NEAR(*r.at("mx2").at_x, 1.5, 1e-12);

    // A PARAM takes the values as they are reported
    EXPECT_NEAR(value(r, "twice"), 1.6, 1e-12);
    EXPECT_NEAR(value(r, "area"), -2.0, 1e-12);
}

TEST(MeasureAc, LowPassOverFrequency) {
    const auto r = ac("low-pass\nV1 in 0 DC 0 AC 1\nR1 in out 1k\nC1 out 0 1u\n.ac dec 10 1 100k\n"
                      ".meas ac f3 when vdb(out)=-3\n"
                      ".meas ac f3m when vm(out)=0.5\n"
                      ".meas ac gmax max vdb(out)\n"
                      ".meas ac g1k find vdb(out) at=1k\n"
                      ".meas ac p1k find vp(out) at=1k\n"
                      ".meas ac m1k find vm(out) at=1k\n"
                      ".meas ac r1k find vr(out) at=1k\n"
                      ".meas ac i1k find vi(out) at=1k\n"
                      ".meas ac v1k find v(out) at=1k\n"
                      ".meas ac end find vm(out) at=100k\n"
                      ".meas ac ic find im(V1) at=1k\n"
                      ".meas ac MX MAX VDB(out)\n"
                      ".end\n");
    const auto db = [](Real f) { return 20.0 * std::log10(std::abs(low_pass(f))); };
    const auto mag = [](Real f) { return std::abs(low_pass(f)); };
    // -3 dB lies between the points 22 (158.489 Hz) and 23 (199.526 Hz),
    // 0.5 between 24 (251.189 Hz) and 25 (316.228 Hz)
    EXPECT_NEAR(value(r, "f3"), line_at(grid(22), db(grid(22)), grid(23), db(grid(23)), -3.0), 1e-6);
    EXPECT_NEAR(value(r, "f3"), 158.780, 1e-3);
    EXPECT_NEAR(value(r, "f3m"), line_at(grid(24), mag(grid(24)), grid(25), mag(grid(25)), 0.5), 1e-6);
    EXPECT_NEAR(value(r, "f3m"), 277.930, 1e-3);
    EXPECT_NEAR(value(r, "gmax"), db(1.0), 1e-9);
    EXPECT_NEAR(*r.at("gmax").at_x, 1.0, 1e-9);
    const std::complex<Real> h = low_pass(1e3);
    EXPECT_NEAR(value(r, "g1k"), 20.0 * std::log10(std::abs(h)), 1e-7);
    EXPECT_NEAR(value(r, "p1k"), std::arg(h), 1e-9);
    EXPECT_NEAR(value(r, "m1k"), std::abs(h), 1e-9);
    EXPECT_NEAR(value(r, "r1k"), h.real(), 1e-9);
    EXPECT_NEAR(value(r, "i1k"), h.imag(), 1e-9);
    EXPECT_NEAR(value(r, "v1k"), h.real(), 1e-9);
    EXPECT_NEAR(value(r, "end"), mag(1e5), 1e-9);
    // The current of V1 (into its + terminal) is -(1 - H) / R
    EXPECT_NEAR(value(r, "ic"), std::abs((1.0 - h) / 1e3), 1e-12);
    EXPECT_NEAR(value(r, "MX"), db(1.0), 1e-9);
}

// A part the analysis does not have fails the measure with its name; the
// letters of a part are read in AC only
TEST(MeasureAc, UnknownPartFails) {
    const auto r = ac("low-pass\nV1 in 0 DC 0 AC 1\nR1 in out 1k\nC1 out 0 1u\n.ac dec 10 1 100k\n"
                      ".meas ac bad max vxx(out)\n.meas ac good max vm(out)\n.end\n");
    ASSERT_EQ(r.count("bad"), 1u);
    EXPECT_FALSE(r.at("bad").success);
    EXPECT_NE(r.at("bad").error_message.find("vxx(out)"), std::string::npos);
    EXPECT_NEAR(value(r, "good"), std::abs(low_pass(1.0)), 1e-9);

    parser::NetlistParser parser;
    const auto parsed = parser.parse_string("t\nV1 in 0 PULSE(0 1 0 1u 1u 1m 2m)\nR1 in 0 1k\n.tran 10u 1m\n"
                                            ".meas tran x max vdb(in)\n.end\n");
    EXPECT_TRUE(parsed.config.measures.empty());
}

// A PARAM names the measures of its own analysis: with a DC sweep and a
// transient in one netlist, the sweep alone gives no value to a PARAM that
// names a measure of the transient. (ngspice-47 fails such a PARAM, run
// 2026-12-24.)
TEST(MeasureDc, ParamNamesTheMeasuresOfItsAnalysis) {
    const auto r = dc(std::string(kDivider) +
                      ".param k=3\n.dc V1 0 2 0.1\n.tran 1m 2m\n"
                      ".meas dc mx max v(out)\n"
                      ".meas dc scaled param='mx*k'\n"
                      ".meas tran top max v(out)\n"
                      ".meas dc other param='top+1'\n"
                      ".end\n");
    EXPECT_NEAR(value(r, "scaled"), 3.0, 1e-9);
    EXPECT_FALSE(r.contains("other") && r.at("other").success);
    EXPECT_EQ(r.count("top"), 0u);
}

// A PARAM of several analyses, from what each of them gave. A name is that
// of a measure of the PARAM's own analysis first (same), then of another.
TEST(MeasureCombined, ParamOfSeveralAnalyses) {
    parser::NetlistParser parser;
    const auto parsed = parser.parse_string(std::string(kDivider) +
                                            ".param k=3 half=7\n.dc V1 0 2 0.1\n.tran 1m 2m\n.ac lin 1 1 1\n"
                                            ".meas dc first param='chain+BW'\n"
                                            ".meas dc half when v(out)=0.5\n"
                                            ".meas dc own param='half*k'\n"
                                            ".meas tran chain param='half+top*k'\n"
                                            ".meas tran top max v(out)\n"
                                            ".meas tran same max v(out)\n"
                                            ".meas ac same max v(out)\n"
                                            ".meas ac bw max v(out)\n"
                                            ".meas ac mine param='same+0*half'\n"
                                            ".meas dc unclear param='same'\n"
                                            ".meas dc last param='chain+bw'\n"
                                            ".meas ac loop param='pool'\n"
                                            ".meas dc pool param='loop'\n.end\n");
    const auto& measures = parsed.config.measures;
    std::map<std::string, const MeasureConfig*> line;
    for (const auto& m : measures) line[m.name] = &m;
    for (const auto& [name, m] : line) {
        EXPECT_EQ(m->combined, name != "half" && name != "own" && name != "top" && name != "same" && name != "bw") << name;
    }
    EXPECT_EQ(measure::analyses_needed(measures, *line["first"]),
              (std::set{SimMode::DC, SimMode::TRANSIENT, SimMode::AC}));
    EXPECT_EQ(measure::analyses_needed(measures, *line["chain"]), (std::set{SimMode::DC, SimMode::TRANSIENT}));

    std::map<SimMode, std::vector<MeasureResult>> measured;
    measured[SimMode::DC] = {MeasureResult::success_result("half", 1.0), MeasureResult::success_result("own", 3.0)};
    measured[SimMode::TRANSIENT] = {MeasureResult::success_result("top", 2.0),
                                    MeasureResult::success_result("same", 10.0)};
    measured[SimMode::AC] = {MeasureResult::success_result("same", 20.0), MeasureResult::success_result("bw", 100.0)};
    const measure::MeasureNames names{parsed.config.global_params, parsed.config.global_funcs};
    Results r;
    for (const auto& m : measure::combined_measures(measures, measured, names)) r[m.name] = m;
    ASSERT_EQ(r.size(), 7u);
    EXPECT_EQ(value(r, "chain"), 7.0);
    EXPECT_EQ(value(r, "mine"), 20.0);
    EXPECT_EQ(value(r, "last"), 107.0);
    // In the order of the netlist: chain stands after first
    EXPECT_EQ(r["first"].error_message, "it uses the measure chain, which has no value");
    EXPECT_EQ(r["unclear"].error_message, "it uses the measure same, which two other analyses have");
    EXPECT_FALSE(r["loop"].success);
    EXPECT_FALSE(r["pool"].success);

    // The values of an inner sweep for each value of the outer source
    measured[SimMode::DC][1] = MeasureResult::success_result("half", 1.5);
    measured[SimMode::DC][0].outer_sweep_value = 0.0;
    measured[SimMode::DC][1].outer_sweep_value = 1.0;
    r.clear();
    for (const auto& m : measure::combined_measures(measures, measured, names)) r[m.name] = m;
    EXPECT_EQ(r["chain"].error_message, "it uses the measure half, of which the nested sweep gives several values");
}

// Without the netlist's parameters a PARAM of measures alone has its value,
// and one that names a parameter fails; it is not left out
TEST(MeasureDc, ParamWithoutTheNamesOfTheNetlist) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string(std::string(kDivider) +
                                      ".param k=3\n.dc V1 0 2 0.1\n"
                                      ".meas dc mx max v(out)\n"
                                      ".meas dc twice param='mx*2'\n"
                                      ".meas dc scaled param='mx*k'\n.end\n");
    ASSERT_NE(parsed.circuit, nullptr);
    solvers::DCSolver solver(*parsed.circuit, parsed.config);
    DCSweepResult sweep;
    ASSERT_EQ(solver.solve_sweep(parsed.config.dc_sweep, sweep), ConvergenceStatus::SUCCESS);
    const auto results = measure::dc_sweep_measures(parsed.config.measures, *parsed.circuit, sweep);
    ASSERT_EQ(results.size(), 3u);
    EXPECT_TRUE(results[1].success);
    EXPECT_NEAR(results[1].value, 2.0, 1e-9);
    EXPECT_FALSE(results[2].success);
}

namespace {

// Each measure of `group` against the measure of `single` by the same
// position: what each reports, within `tolerance`
void expect_same_measures(const std::vector<MeasureResult>& group,
                          const std::vector<MeasureResult>& single, Real tolerance) {
    ASSERT_EQ(group.size(), single.size());
    for (std::size_t i = 0; i < group.size(); ++i) {
        const MeasureResult& a = group[i];
        const MeasureResult& b = single[i];
        SCOPED_TRACE(b.name);
        EXPECT_EQ(a.name, b.name);
        ASSERT_EQ(a.success, b.success) << a.error_message << " / " << b.error_message;
        if (!a.success) {
            EXPECT_EQ(a.error_message, b.error_message);
            continue;
        }
        EXPECT_NEAR(a.value, b.value, tolerance * (1.0 + std::abs(b.value)));
        for (const auto& [x, y] : {std::pair{a.at_x, b.at_x},
                                   {a.trig_time, b.trig_time},
                                   {a.targ_time, b.targ_time},
                                   {a.range_from, b.range_from},
                                   {a.range_to, b.range_to}}) {
            ASSERT_EQ(x.has_value(), y.has_value());
            if (x) {
                EXPECT_NEAR(*x, *y, tolerance * (1.0 + std::abs(*y)));
            }
        }
    }
}

// The measures of the nested sweep for the outer value `outer`
std::vector<MeasureResult> group_of(const std::vector<MeasureResult>& all, Real outer) {
    std::vector<MeasureResult> group;
    for (const auto& m : all) {
        EXPECT_TRUE(m.outer_sweep_value.has_value()) << m.name;
        if (m.outer_sweep_value && *m.outer_sweep_value == outer) {
            group.push_back(m);
        }
    }
    return group;
}

}  // namespace

// A nested sweep is measured once for each value of its outer source, on the
// inner sweep of the first source at that value: each group of measures is
// that of the single sweep with the outer source fixed there, as a person
// decided on 2026-11-29. ngspice-45.2 measures the points of all its inner
// sweeps as one row instead (KNOWN_ISSUES). With v(out) = (V1 + V2) / 2, for
// V2 = 0 v(out) runs from 0 to 1 and for V2 = 1 from 0.5 to 1.5, so a WHEN at
// 0.3 is found in the first group only; PARAM names the MAX of its own group.
TEST(MeasureDc, NestedSweepIsMeasuredForEachOuterValue) {
    const auto circuit = [](const std::string& v2) {
        return "nested\nV1 in 0 DC 1\nV2 b 0 DC " + v2 + "\nR1 in out 1k\nR2 out b 1k\n";
    };
    const std::string measures =
        ".meas dc mx max v(out)\n.meas dc mn min v(out)\n.meas dc w when v(out)=0.3\n"
        ".meas dc s integ v(out)\n.meas dc a avg v(out) from=0.5 to=1.5\n"
        ".meas dc f find v(out) at=1.2\n"
        ".meas dc up trig v(out) val=0.6 rise=1 targ v(out) val=0.9 rise=1\n"
        ".meas dc down trig v(out) val=0.9 fall=1 targ v(out) val=0.6 fall=1\n"
        ".meas dc twice param='mx*2'\n";
    const struct {
        const char* what;
        const char* inner;
        const char* outer;
        std::vector<Real> outer_values;
    } cases[] = {
        {"rising", "0 2 0.1", "0 1 1", {0.0, 1.0}},
        {"falling", "2 0 -0.1", "0 1 1", {0.0, 1.0}},
        {"one outer value", "0 2 0.1", "1 1 1", {1.0}},
    };
    for (const auto& c : cases) {
        SCOPED_TRACE(c.what);
        const auto nested = dc_all(circuit("0") + ".dc V1 " + c.inner + " V2 " + c.outer + "\n" +
                                   measures + ".end\n");
        ASSERT_EQ(nested.size(), 9 * c.outer_values.size());
        for (const Real outer : c.outer_values) {
            SCOPED_TRACE(outer);
            const auto group = group_of(nested, outer);
            const auto single = dc_all(circuit(std::to_string(outer)) + ".dc V1 " + c.inner + "\n" +
                                       measures + ".end\n");
            expect_same_measures(group, single, 1e-12);
            ASSERT_EQ(group.size(), 9u);
            EXPECT_NEAR(group[0].value, (2.0 + outer) / 2.0, 1e-12);   // mx
            EXPECT_EQ(group[2].success, outer == 0.0);                 // w
            EXPECT_NEAR(group[8].value, 2.0 * group[0].value, 1e-12);  // twice
        }
    }
}

// The same for a diode, whose inner sweeps the solver starts from the point
// before: within the tolerance of its Newton iterations
TEST(MeasureDc, NestedSweepOfADiodeIsMeasuredForEachOuterValue) {
    const auto circuit = [](const std::string& v2) {
        return "diode\nV1 in 0 DC 1\nV2 b 0 DC " + v2 +
               "\nR1 in out 1k\nD1 out b dm\n.model dm D IS=1e-14\n";
    };
    const std::string measures =
        ".meas dc mx max v(out)\n.meas dc w when v(out)=0.8\n.meas dc s integ i(V1)\n";
    const auto nested =
        dc_all(circuit("0") + ".dc V1 0 2 0.05 V2 0 0.5 0.5\n" + measures + ".end\n");
    ASSERT_EQ(nested.size(), 6u);
    for (const Real outer : {0.0, 0.5}) {
        SCOPED_TRACE(outer);
        expect_same_measures(
            group_of(nested, outer),
            dc_all(circuit(std::to_string(outer)) + ".dc V1 0 2 0.05\n" + measures + ".end\n"),
            1e-6);
    }
    EXPECT_TRUE(group_of(nested, 0.5).at(1).success);  // v(out) passes 0.8 above 0.5 V
}

// A single sweep has no outer value
TEST(MeasureDc, SingleSweepHasNoOuterValue) {
    const auto single =
        dc_all(std::string(kDivider) + ".dc V1 0 2 0.1\n.meas dc mx max v(out)\n.end\n");
    ASSERT_EQ(single.size(), 1u);
    EXPECT_FALSE(single[0].outer_sweep_value.has_value());
}

// par('...') in place of a signal. In AC it is the response of the expression at the
// operating point, V i + I v for a product, and its real part, as ngspice-47 gives
// them for this RC at 1 kHz (-2.83043e-04 and 2 of p1 and p3, run 2026-12-25)
TEST(MeasureAC, ExpressionsOfSignals) {
    const auto r = ac("t\nV1 in 0 DC 1 AC 1\nR1 in out 1k\nC1 out 0 0.1u\n.ac dec 1 100 10k\n"
                      ".meas ac p find par('v(in)*i(v1)') at=1k\n.meas ac d find par('v(in)-v(out)') at=1k\n"
                      ".meas ac s find par('v(in)*v(in)') at=1k\n.meas ac w when par('v(in)-v(out)')=0.283042508 cross=1\n.end\n");
    const Real wrc = 2.0 * std::numbers::pi * 1e3 * 1e-4, real = wrc * wrc / (1.0 + wrc * wrc);
    EXPECT_NEAR(value(r, "p"), -real / 1e3, 1e-12);
    EXPECT_NEAR(value(r, "d"), real, 1e-9);
    EXPECT_NEAR(value(r, "s"), 2.0, 1e-9);
    EXPECT_NEAR(value(r, "w"), 1e3, 1.0);
}

TEST(MeasureDC, ExpressionsOfSignals) {
    const std::string circuit = "t\nV1 in 0 1\nR1 in out 1k\nR2 out 0 1k\n.dc V1 0 2 0.5\n";
    // The power of R2 is V^2/4k
    const auto all = dc_all(circuit + ".meas dc p max par('v(out)*i(R2)')\n.meas dc x when par('v(in)+v(out)')=2.25\n.end\n");
    ASSERT_EQ(all.size(), 2u);
    EXPECT_NEAR(all[0].value, 1e-3, 1e-9);
    EXPECT_NEAR(all[1].value, 1.5, 1e-9);
}

// Ground is 0 V in every analysis, also by the name GND, and not a signal that is missing
TEST(MeasureDcAc, GroundIsZero) {
    const std::string circuit = "t\nV1 in 0 DC 1 AC 1\nR1 in out 1k\nC1 out 0 0.1u\n";
    const auto sweep = dc(circuit + ".dc V1 0 2 0.5\n.meas dc at find v(0) at=0.7\n.meas dc most max v(gnd)\n"
                                    ".meas dc never when v(0)=1\n.end\n");
    EXPECT_EQ(value(sweep, "at"), 0.0);
    EXPECT_EQ(value(sweep, "most"), 0.0);
    EXPECT_FALSE(sweep.at("never").success);
    const auto low_pass = ac(circuit + ".ac dec 1 100 10k\n.meas ac at find vm(0) at=1k\n.meas ac real find v(0) at=1k\n.end\n");
    EXPECT_EQ(value(low_pass, "at"), 0.0);
    EXPECT_EQ(value(low_pass, "real"), 0.0);
}

// MAX_AT and MIN_AT give the x of the extreme, with its value beside it, as
// ngspice-47 prints them (run 2026-12-25: "m = 1e+05 with= -3.59647e+01").
TEST(MeasureDcAc, WhereTheExtremeLies) {
    // V(x) = (V1 - 0.3)^2 has its minimum at 0.3 V, whichever way the sweep goes
    const std::string square = "t\nV1 a 0 1\nR1 a 0 1k\nB1 x 0 V=(V(a)-0.3)^2\nR2 x 0 1k\n"
                               ".meas dc low min_at v(x)\n.meas dc high max_at v(x)\n"
                               ".meas dc part max_at v(x) from=0 to=0.5\n.meas dc twice param='2*low'\n";
    for (const std::string sweep : {".dc V1 0 1 0.1\n.end\n", ".dc V1 1 0 -0.1\n.end\n"}) {
        const auto r = dc(square + sweep);
        EXPECT_NEAR(value(r, "low"), 0.3, 1e-12) << sweep;
        EXPECT_NEAR(r.at("low").with_value.value(), 0.0, 1e-12) << sweep;
        EXPECT_NEAR(value(r, "high"), 1.0, 1e-12) << sweep;
        EXPECT_NEAR(r.at("high").with_value.value(), 0.49, 1e-9) << sweep;
        EXPECT_NEAR(value(r, "part"), 0.0, 1e-12) << sweep;
        EXPECT_NEAR(value(r, "twice"), 0.6, 1e-12) << sweep;
    }
    // A series resonance of 1 mH and 1 uF: 5.0329 kHz, the point 5011.87 Hz of this sweep
    const auto r = ac("t\nV1 in 0 AC 1\nR1 in a 1\nL1 a out 1m\nC1 out 0 1u\n.ac dec 10 100 1meg\n"
                      ".meas ac peak max_at vdb(out)\n.meas ac low min_at vm(out) from=100 to=1k\n.end\n");
    EXPECT_NEAR(value(r, "peak"), std::pow(10.0, 3.7), 1e-6);
    EXPECT_EQ(r.at("peak").unit, "Hz");
    EXPECT_NEAR(value(r, "low"), 100.0, 1e-9);
}
