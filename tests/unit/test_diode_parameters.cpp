// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The parameters of the diode's card beyond those of test_diode_card.cpp:
// recombination, high injection, tunnelling, the sidewall, the breakdown and
// the temperature laws. The equations are those of the ngspice manual
// (section 7.2). The reference values are of ngspice-47 (run 2026-12-25 with
// reltol=1e-9 abstol=1e-18 gmin=1e-18 vntol=1e-12), at points where that
// program follows its manual; KNOWN_ISSUES.md names those where it does not,
// and the tests of these compare with the equations.

#include <gtest/gtest.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>
#include <numbers>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/spdlog.h>

#include "kirimaspice/core/constants.hpp"
#include "kirimaspice/core/device_utils.hpp"
#include "kirimaspice/devices/diode.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"

using namespace kirimaspice;

namespace {

parser::NetlistParseResult parse(const std::string& card, const std::string& line, const std::string& more = "") {
    parser::NetlistParser parser;
    return parser.parse_string("t\nV1 a 0 1\nD1 a 0 DM " + line + "\n.model DM D " + card + "\n" + more + ".end\n");
}

std::shared_ptr<devices::Diode> diode(const std::string& card, const std::string& line = "", double celsius = 27.0,
                                      const std::string& name = "D1") {
    auto parsed = parse(card, line);
    auto found = std::dynamic_pointer_cast<devices::Diode>(parsed.circuit->get_device(name));
    if (!found) throw std::runtime_error("no diode " + name);
    found->set_temperature(core::celsius_to_kelvin(celsius));
    return found;
}

std::string warnings_of(const std::string& card, const std::string& line = "") {
    std::ostringstream captured;
    auto sink = std::make_shared<spdlog::sinks::ostream_sink_mt>(captured);
    sink->set_pattern("%v");
    auto logger = std::make_shared<spdlog::logger>("diode_parameters", sink);
    logger->set_level(spdlog::level::warn);
    const auto previous = spdlog::default_logger();
    spdlog::set_default_logger(logger);
    parse(card, line);
    spdlog::set_default_logger(previous);
    return captured.str();
}

std::string error_of(const std::string& card, const std::string& line = "") {
    try {
        parse(card, line);
    } catch (const std::exception& e) {
        return e.what();
    }
    return "";
}

struct Point {
    double v, current, capacitance;
};
struct Reference {
    std::string card, line;
    double celsius;
    std::vector<Point> points;
};

const double kVt27 = core::compute_thermal_voltage(300.15);

}  // namespace

TEST(DiodeParameters, CurrentsAndCapacitancesOfNgspice47) {
    const std::vector<Reference> references = {
        {"IS=1e-12 IKF=10m", "AREA=2 M=3", 27,
         {{0.5, 1.288268e-03, 0}, {0.7, 3.988441e-01, 0}, {0.9, 2.151975e+01, 0}}},
        {"IS=2e-9 N=1.8 IKF=50m ISR=1e-9 NR=2 VJ=.6 M=.35", "AREA=1.5", 85,
         {{0.2, 8.007217e-06, 0}, {0.5, 1.431542e-03, 0}, {0.8, 1.143288e-01, 0}}},
        {"IS=1e-14 ISR=1e-9 NR=2.2 VJ=.7 M=.35", "", 27,
         {{0.1, 4.551141e-09, 0}, {0.4, 8.948914e-07, 0}, {0.65, 8.613747e-04, 0}}},
        {"JSW=3e-13 NS=1.4", "AREA=1.5 PJ=2", 85,
         {{-0.05, -1.073339e-10, 0}, {0.4, 1.261890e-05, 0}, {0.7, 1.896147e-01, 0}}},
        {"JSW=3e-12 NS=1.1 IKP=1m", "PJ=2 M=2", 27,
         {{0.4, 1.452134e-05, 0}, {0.6, 5.853154e-03, 0}, {0.8, 8.172228e-01, 0}}},
        {"CJO=1p CJP=.7p PHP=.6 MJSW=.25 FCS=.3 FC=.6 M=.45 VJ=.9 TT=5n", "AREA=2 PJ=3", 85,
         {{-5, -3.543951e-11, 2.07460e-12}, {-2, -3.543935e-11, 2.67446e-12}, {0.15, 4.538001e-09, 4.74781e-12},
          {0.5, 3.848917e-04, 6.86447e-11}}},
        {"JTUN=1e-6 NTUN=20 XTITUN=2 KEG=.8", "AREA=2", 85,
         {{-3, -3.441998e-04, 0}, {-0.2, -1.028650e-06, 0}, {0.2, 7.670122e-07, 0}}},
        {"JTUNSW=1e-6 NTUN=25 JSW=1e-14 NS=1", "PJ=2", 50,
         {{-3, -1.673233e-04, 0}, {-0.2, -7.588022e-07, 0}, {0.5, 5.102829e-05, 0}}},
        {"BV=10 IBV=1m NBV=2.5", "", 27,
         {{-9.8, -4.536598e-05, 0}, {-10.05, -2.166793e-03, 0}}},
        {"BV=10 IBV=1m TCV=2m", "", 85,
         {{-9.8, -6.576196e-05, 0}, {-9.95, -8.486527e-03, 0}}},
        {"BV=10 IBV=1m TCV=2e-4 TLEV=1", "", 85,
         {{-9.8, -6.576196e-05, 0}, {-9.95, -8.486527e-03, 0}}},
        {"CJO=2p TM1=1m TM2=1e-6 TT=5n TTT1=2m TTT2=1e-5", "", 85,
         {{-4, -1.771975e-11, 8.65510e-13}, {0.3, 2.950817e-07, 2.60618e-12}, {0.6, 4.914493e-03, 9.18760e-10}}},
        {"TLEV=2 XTI=2 CJO=2p", "", 85,
         {{-2, -2.617058e-11, 1.17724e-12}, {0.3, 4.358127e-07, 2.51568e-12}, {0.6, 7.258325e-03, 3.33592e-12}}},
        {"TLEV=2 EG=1.2 GAP1=5e-4 GAP2=300 JSW=1e-14 NS=1.3 JTUN=1e-8", "PJ=1", 85,
         {{-2, -1.012138e-07, 0}, {0.3, 6.834903e-07, 0}, {0.6, 1.116683e-02, 0}}},
        {"TLEVC=1 CJO=2p CTA=1m TPB=1m CJP=1p CTP=2m TPHP=2m", "PJ=1", 85,
         {{-2, -1.771967e-11, 1.95278e-12}, {0.3, 2.950817e-07, 3.84276e-12}, {0.6, 4.914493e-03, 4.97058e-12}}},
        {"TNOM=50 IS=1e-13 JSW=1e-13 NS=1.2 CJO=2p CJP=1p JTUN=1e-8 TM1=1m", "PJ=2", 27,
         {{-2, -1.090576e-07, 2.54536e-12}, {0.3, 3.492109e-09, 4.56110e-12}, {0.6, 4.809961e-05, 5.64198e-12}}},
        {"AREA=2.5 PJ=1.5 JSW=1e-13 NS=1.2 IKF=1m CJO=1p CJP=1p", "", 27,
         {{-3, -1.750028e-13, 2.19932e-12}, {0.45, 1.179354e-06, 5.19814e-12}, {0.7, 5.127396e-03, 6.37705e-12}}},
    };
    for (const auto& r : references) {
        SCOPED_TRACE(r.card + " / " + r.line);
        const auto d = diode(r.card, r.line, r.celsius);
        for (const auto& p : r.points) {
            // In reverse bias ngspice-47 takes -IS (1 + (3 N Vt / (e V))^3) for the exponential
            EXPECT_NEAR(d->get_current(p.v), p.current, 3e-5 * std::abs(p.current)) << p.v;
            EXPECT_NEAR(d->get_capacitance(p.v), p.capacitance, 1e-5 * p.capacitance) << p.v;
        }
    }
}

// The gap of the card, EG - GAP1 T^2 / (T + GAP2) with TLEV = 2, in the
// potential and the capacitance of the junction (equations 7.12 and 7.14 of
// the manual, with TNOM at 27 C)
TEST(DiodeParameters, GapOfTheCardInTheCapacitance) {
    const double tnom = 300.15, t = 358.15, vtnom = kVt27, vt = core::compute_thermal_voltage(t);
    const auto gap = [](double temp) { return 1.42 - 5.4e-4 * temp * temp / (temp + 204.0); };
    const double vj = 1.1 * t / tnom - vt * (3.0 * std::log(t / tnom) + gap(tnom) / vtnom - gap(t) / vt);
    const double cj = 2e-12 * (1.0 + 0.4 * (4e-4 * (t - tnom) - vj / 1.1 + 1.0));
    const auto d = diode("CJO=2p VJ=1.1 M=.4 TLEV=2 EG=1.42 GAP1=5.4e-4 GAP2=204", "", 85.0);
    EXPECT_NEAR(d->junction_potential(), vj, 1e-6);
    EXPECT_NEAR(d->get_junction_capacitance(-2.0), cj * std::pow(1.0 + 2.0 / vj, -0.4), 1e-6 * cj);
}

// RS and RSW, each with the junction behind it, and their TRS1 and TRS2: the
// diode from V1 to 1 ohm
TEST(DiodeParameters, SeriesResistancesOfNgspice47) {
    const std::vector<Reference> references = {
        {"RS=5 RSW=20 JSW=1e-12 NS=1.2", "PJ=2", 27,
         {{0.7, 6.085541e-03, 0}, {0.9, 3.983597e-02, 0}}},
        {"RS=5 RSW=20 TRS=2m TRS2=1e-5 JSW=1e-12 NS=1.2 IKP=1m", "AREA=2 PJ=3 M=2", 85,
         {{0.7, 4.256229e-02, 0}, {0.9, 1.209670e-01, 0}}},
        {"RS=20 TRS1=3m TRS2=1e-5 TNOM=50", "AREA=2", 85,
         {{0.7, 2.955723e-03, 0}, {0.9, 1.522935e-02, 0}}},
    };
    for (const auto& r : references) {
        SCOPED_TRACE(r.card + " / " + r.line);
        for (const auto& p : r.points) {
            parser::NetlistParser parser;
            auto parsed = parser.parse_string("t\nV1 a 0 " + std::to_string(p.v) + "\nD1 a b DM " + r.line +
                                              "\nR1 b 0 1\n.model DM D " + r.card + "\n.end\n");
            parsed.config.temperature = core::celsius_to_kelvin(r.celsius);
            solvers::DCSolver solver(*parsed.circuit, parsed.config);
            DenseVector x;
            SolverStats stats;
            ASSERT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS);
            EXPECT_NEAR(x[parsed.circuit->get_node_id("b") - 1], p.current, 1e-5 * p.current) << p.v;
        }
    }
}

// With RSW the sidewall is the diode D1#sw behind D1#rsw, and D1 the bottom;
// without PJ there is no sidewall
TEST(DiodeParameters, SeparateSidewallIsADiodeOfItsOwn) {
    const std::string card = "IS=1e-13 N=1.1 RSW=20 JSW=1e-12 NS=1.2 CJO=1p CJP=2p PHP=.7 MJSW=.3 IKP=1m";
    const auto with = parse(card, "AREA=2 PJ=3");
    EXPECT_EQ(with.circuit->get_devices().size(), 4u);  // V1, D1, D1#sw and D1#rsw
    const auto bottom = diode(card, "AREA=2 PJ=3"), side = diode(card, "AREA=2 PJ=3", 27.0, "D1#sw");
    EXPECT_NEAR(bottom->get_current(0.5), 2e-13 * std::expm1(0.5 / (1.1 * kVt27)), 1e-9 * bottom->get_current(0.5));
    const double ideal = 3e-12 * std::expm1(0.5 / (1.2 * kVt27));
    EXPECT_NEAR(side->get_current(0.5), ideal / (1.0 + std::sqrt(ideal / 3e-3)), 1e-9 * ideal);
    EXPECT_NEAR(bottom->get_capacitance(-1.0), 2e-12 * std::pow(2.0, -0.5), 1e-20);
    EXPECT_NEAR(side->get_capacitance(-1.0), 6e-12 * std::pow(1.0 + 1.0 / 0.7, -0.3), 1e-20);
    EXPECT_EQ(parse(card, "").circuit->get_devices().size(), 2u);
    // One diode without RSW carries the sum
    const auto joined = diode("IS=1e-13 N=1.1 JSW=1e-12 NS=1.2 CJO=1p CJP=2p PHP=.7 MJSW=.3 IKP=1m", "AREA=2 PJ=3");
    const double sum = bottom->get_current(0.5) + side->get_current(0.5);
    EXPECT_NEAR(joined->get_current(0.5), sum, 1e-12 * sum);
}

// The slopes that Newton's method and the AC analysis take are those of the
// current and of the charge, in every region
TEST(DiodeParameters, SlopesAreThoseOfTheCurrentAndTheCharge) {
    for (const std::string card :
         {"IS=1e-9 IKF=1m IKR=2n", "ISR=1e-9 NR=2.1 VJ=.6 M=.4", "JTUN=1e-6 JTUNSW=2e-6 JSW=1e-12 NS=1.3 IKP=1m",
          "BV=5 IBV=1m NBV=3 IBVL=1u NBVL=8 IKR=10m", "CJO=1p CJP=2p PHP=.7 FC=.4 FCS=.6 TT=3n ISR=1e-10 VJ=.8"}) {
        const auto d = diode(card, "AREA=1.5 PJ=2", 60.0);
        for (const double v : {-5.2, -4.9, -2.0, -0.3, -0.04, 0.02, 0.2, 0.37, 0.55, 0.61, 0.75}) {
            const double h = 1e-6;
            const auto slope = [&](auto&& f) { return (f(v + h) - f(v - h)) / (2.0 * h); };
            const double g = slope([&](double x) { return d->get_current(x); });
            const double c = slope([&](double x) { return d->stored_charge(x); });
            EXPECT_NEAR(d->get_small_signal_conductance(v), g, 1e-6 * std::abs(g) + 1e-15) << card << " at " << v;
            EXPECT_NEAR(d->get_capacitance(v), c, 1e-6 * std::abs(c) + 1e-20) << card << " at " << v;
        }
    }
}

// High injection: I / (1 + sqrt(I / IKF)), half the current at I = IKF, and
// the same with IKR for the reverse current, without a step at V = 0
// (equation 7.3 of the manual)
TEST(DiodeParameters, KneeCurrents) {
    const auto plain = diode("IS=1e-9"), knee = diode("IS=1e-9 IKF=2m IKR=1n");
    for (const double v : {-0.1, -0.02, 0.1, 0.4, 0.6}) {
        const double ideal = plain->get_current(v), limit = v > 0.0 ? 2e-3 : 1e-9;
        EXPECT_NEAR(knee->get_current(v), ideal / (1.0 + std::sqrt(std::abs(ideal) / limit)), 1e-12 * std::abs(ideal))
            << v;
    }
    const double at_knee = kVt27 * std::log(2e-3 / 1e-9 + 1.0);
    EXPECT_NEAR(knee->get_current(at_knee), 1e-3, 1e-12);
    // 0 is no knee, as in ngspice-47
    EXPECT_EQ(diode("IS=1e-9 IKF=0 IKR=0")->get_current(0.6), plain->get_current(0.6));
    // TIKF as in PSpice: IKF (1 + TIKF (T - TNOM))
    const auto cold = diode("IS=1e-9 IKF=2m TIKF=5m", "", 77.0), same = diode("IS=1e-9 IKF=2.5m", "", 77.0);
    EXPECT_NEAR(cold->get_current(0.5), same->get_current(0.5), 1e-12 * same->get_current(0.5));
}

// Recombination with the width of the depletion layer:
// ISR (exp(V/(NR Vt)) - 1) ((1 - V/VJ)^2 + 0.005)^(M/2). In reverse bias it is
// the generation current, which grows with the depletion layer.
TEST(DiodeParameters, RecombinationFollowsTheDepletionLayer) {
    const auto d = diode("IS=1e-16 ISR=2e-9 NR=1.8 VJ=.7 M=.4", "AREA=1.5"), ideal = diode("IS=1e-16", "AREA=1.5");
    for (const double v : {-20.0, -5.0, -0.5, 0.0, 0.3, 0.7, 0.8}) {
        const double depth = 1.0 - v / 0.7;
        const double expected =
            1.5 * 2e-9 * std::expm1(v / (1.8 * kVt27)) * std::pow(depth * depth + 0.005, 0.2) + ideal->get_current(v);
        EXPECT_NEAR(d->get_current(v), expected, 1e-10 * std::abs(expected)) << v;
    }
}

// IBV and IBVL, both by AREA, at V = -BV, and BV with the temperature: TCV
// lowers it, TBV1 and TBV2 raise it as in PSpice
TEST(DiodeParameters, Breakdown) {
    const auto d = diode("IS=1e-16 BV=6 IBV=2m NBV=1.5 IBVL=10u NBVL=9", "AREA=3");
    EXPECT_NEAR(d->get_current(-6.0), -3.0 * 2.01e-3, 1e-12);
    const double v = -5.4;
    EXPECT_NEAR(d->get_current(v), -3.0 * (2e-3 * std::exp(-0.6 / (1.5 * kVt27)) + 1e-5 * std::exp(-0.6 / (9 * kVt27))),
                1e-14);
    EXPECT_NEAR(diode("BV=6 TBV1=1m TBV2=1e-5", "", 127.0)->breakdown_voltage(), 6.0 * 1.2, 1e-12);
    EXPECT_NEAR(diode("BV=6 TCV=1m", "", 127.0)->breakdown_voltage(), 5.9, 1e-12);
    EXPECT_NEAR(diode("BV=6 TCV=1m TLEV=1", "", 127.0)->breakdown_voltage(), 5.4, 1e-12);
}

// Every other name of a parameter gives what its first name gives
TEST(DiodeParameters, OtherNames) {
    const std::vector<std::pair<std::string, std::string>> names = {
        {"IS", "JS"}, {"IKF", "IK"}, {"JSW", "ISW"}, {"BV", "VB"}, {"BV", "VRB"}, {"BV", "VAR"}, {"IBV", "IB"},
        {"NBV", "NZ"}, {"TRS1", "TRS"}, {"CJO", "CJ0"}, {"CJO", "CJ"}, {"VJ", "PB"}, {"M", "MJ"}, {"CJP", "CJSW"},
        {"PHP", "VJSW"}, {"TNOM", "TREF"}, {"CTA", "CTC"}, {"TPB", "TVJ"}};
    for (const auto& [first, other] : names) {
        const auto lower = [](std::string s) {
            std::ranges::transform(s, s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return s;
        };
        ASSERT_NE(devices::DiodeParams::named(lower(first)), nullptr) << first;
        EXPECT_EQ(devices::DiodeParams::named(lower(first)), devices::DiodeParams::named(lower(other))) << other;
        EXPECT_EQ(warnings_of(other + "=0.5"), "") << other;
    }
}

// What a card leaves out comes from another parameter: NS and NBV from N, EG
// from TLEV; the line's AREA and PJ replace the card's
TEST(DiodeParameters, DefaultsFromOtherParameters) {
    EXPECT_EQ(diode("N=1.3")->get_parameter("NS").value(), 1.3);
    EXPECT_EQ(diode("N=1.3")->get_parameter("NBV").value(), 1.3);
    EXPECT_EQ(diode("N=1.3 NS=1.1")->get_parameter("NS").value(), 1.1);
    EXPECT_EQ(diode("")->get_parameter("EG").value(), 1.11);
    EXPECT_EQ(diode("TLEV=2")->get_parameter("EG").value(), 1.16);
    // NS from N holds in the temperature law too (equation 7.10)
    const auto side = diode("IS=1e-20 JSW=1e-13 N=1.3", "PJ=1", 85.0), same = diode("IS=1e-13 N=1.3", "", 85.0);
    EXPECT_NEAR(side->get_current(0.5), same->get_current(0.5), 1e-6 * same->get_current(0.5));
    const std::string card = "AREA=2 PJ=3 JSW=1e-13";
    const double both = std::expm1(0.5 / kVt27);
    EXPECT_NEAR(diode(card)->get_current(0.5), (2e-14 + 3e-13) * both, 1e-9 * both * 1e-13);
    EXPECT_NEAR(diode(card, "4 PJ=1")->get_current(0.5), (4e-14 + 1e-13) * both, 1e-9 * both * 1e-13);
    EXPECT_NEAR(diode(card, "AREA=4 PERIM=1")->get_current(0.5), (4e-14 + 1e-13) * both, 1e-9 * both * 1e-13);
}

TEST(DiodeParameters, WhatTheModelCannotTake) {
    EXPECT_NE(error_of("TLEV=3").find("Diode model DM: TLEV must be 0, 1 or 2"), std::string::npos);
    EXPECT_NE(error_of("NR=0").find("NR must be positive"), std::string::npos);
    EXPECT_NE(error_of("CJP=1p FCS=1").find("FCS must be below 1"), std::string::npos);
    EXPECT_NE(error_of("AREA=0").find("AREA must be positive"), std::string::npos);
    EXPECT_NE(error_of("", "PJ=-1").find("PJ must not be negative"), std::string::npos);
    EXPECT_NE(warnings_of("ISR=-1n").find("Diode model DM: a negative ISR is not used"), std::string::npos);
    EXPECT_EQ(diode("ISR=-1n")->get_current(0.3), diode("")->get_current(0.3));
    // Known names of ngspice's card that this diode does not have
    EXPECT_NE(warnings_of("BV_MAX=9").find("Diode model DM: bv_max is not used"), std::string::npos);
    EXPECT_NE(warnings_of("RTH0=100").find("Diode model DM: rth0 is not used"), std::string::npos);
    EXPECT_NE(warnings_of("LEVEL=3").find("Diode model DM: level is not used"), std::string::npos);
    EXPECT_EQ(warnings_of("LEVEL=1"), "");
    // A value that set_parameter refuses leaves the diode as it was
    const auto d = diode("CJO=1p ISR=1n");
    const double before = d->get_current(0.4);
    EXPECT_FALSE(d->set_parameter("NR", 0.0));
    EXPECT_FALSE(d->set_parameter("VJ", -1.0));
    EXPECT_FALSE(d->set_parameter("RS", 1.0));  // an element of its own
    EXPECT_EQ(d->get_current(0.4), before);
    EXPECT_TRUE(d->set_parameter("isr", 2e-9));
    EXPECT_EQ(d->get_current(0.4), diode("CJO=1p ISR=2n")->get_current(0.4));
}
