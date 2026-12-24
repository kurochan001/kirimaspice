// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// tests/unit/test_distortion.cpp
// .DISTO: its line, and the products of small tones against the series of the
// circuit by hand, against the harmonics of the static characteristic, and
// against values of ngspice-47
#include <gtest/gtest.h>

#include "kirimaspice/devices/current_source.hpp"
#include "kirimaspice/devices/voltage_source.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/solvers/device_curvature.hpp"
#include "kirimaspice/solvers/distortion_solver.hpp"

#include <array>
#include <cmath>
#include <numbers>
#include <string>

using namespace kirimaspice;
using solvers::DistortionResult;
using solvers::DistortionSolver;

namespace {

constexpr Real kPi = std::numbers::pi;

// A netlist, read as the program reads it, with an operating point that is
// exact but for rounding
struct Deck {
    parser::NetlistParseResult net;

    explicit Deck(const std::string& text) : net(parser::NetlistParser().parse_string("t\n" + text + "\n.end\n")) {
        net.circuit->set_simulation_config(&net.config);
        net.circuit->expand_all_subcircuits();
        net.config.dc.reltol = 1e-10;
        net.config.dc.vntol = 1e-13;
        net.config.dc.abstol = 1e-18;
    }
    DistortionResult solve() { return DistortionSolver(*net.circuit, net.config).solve(net.config.distortion); }
    std::size_t place(const std::string& node) const { return net.circuit->get_node_id(node) - 1; }
};

// The phasors at one node and the first frequency: the fundamental, then the products
std::vector<Complex> phasors(Deck& deck, const std::string& node, std::size_t point = 0) {
    const auto result = deck.solve();
    EXPECT_EQ(result.status, ConvergenceStatus::SUCCESS) << result.error_message;
    if (result.status != ConvergenceStatus::SUCCESS) return std::vector<Complex>(4);
    std::vector<Complex> values{result.fundamental[point][deck.place(node)]};
    for (const auto& product : result.products) values.push_back(product.phasors[point][deck.place(node)]);
    return values;
}
std::vector<Complex> phasors(const std::string& text, const std::string& node, std::size_t point = 0) {
    Deck deck(text);
    return phasors(deck, node, point);
}

void expect_near(Complex value, Complex expected, Real relative) {
    EXPECT_LE(std::abs(value - expected), relative * std::abs(expected)) << value << " instead of " << expected;
}

// The harmonics 1, 2 and 3 of the static characteristic from the DC value of
// V1 to v(x), for an amplitude of 1 mV: those at two larger amplitudes,
// scaled by their powers and extrapolated to 0
std::array<Real, 3> static_harmonics(const std::string& text, Real larger) {
    Deck deck(text);
    const auto source = std::dynamic_pointer_cast<devices::VoltageSource>(deck.net.circuit->get_device("V1"));
    const Real bias = source->dc_value();
    solvers::DCSolver solver(*deck.net.circuit, deck.net.config);
    const auto at_amplitude = [&](Real amplitude) {
        constexpr int n = 16;
        std::array<Real, 3> harmonics{};
        for (int k = 0; k < n; ++k) {
            source->set_dc_value(bias + amplitude * std::cos(2 * kPi * k / n));
            DenseVector x;
            SolverStats stats;
            EXPECT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS);
            for (int h = 1; h <= 3; ++h) {
                harmonics[h - 1] += 2.0 / n * x[deck.place("x")] * std::cos(2 * kPi * k * h / n) /
                                    std::pow(amplitude, h) * std::pow(1e-3, h);
            }
        }
        return harmonics;
    };
    const auto near = at_amplitude(larger), far = at_amplitude(2 * larger);
    std::array<Real, 3> result{};
    for (int h = 0; h < 3; ++h) result[h] = (4 * near[h] - far[h]) / 3;
    return result;
}

const std::string kDiode = "R1 in a 100\nD1 a 0 dm\n.model dm D(IS=1e-14)\n";

// The series v = v0 + a u + b u^2 + c u^3 of v(a) of kDiode at 0.65 V
struct DiodeSeries {
    Real a, b, c;
    DiodeSeries() {
        const Real vt = 1.380649e-23 * 300.15 / 1.602176634e-19, is = 1e-14, r = 100;
        Real v = 0.62;
        for (int k = 0; k < 100; ++k) {
            const Real slope = is / vt * std::exp(v / vt) + 1e-12;
            v += ((0.65 - v) / r - is * std::expm1(v / vt) - 1e-12 * v) / (1 / r + slope);
        }
        const Real g1 = is / vt * std::exp(v / vt), g2 = g1 / (2 * vt), g3 = g1 / (6 * vt * vt), y = 1 / r + g1 + 1e-12;
        a = 1 / (r * y);
        b = -g2 * a * a / y;
        c = -(2 * g2 * a * b + g3 * a * a * a) / y;
    }
};

}  // namespace

TEST(DistortionLine, ReadsTheSweepOfAcAndTheSecondTone) {
    Deck one("V1 1 0 1 DISTOF1\nR1 1 0 1\n.disto dec 10 1k 100meg");
    const auto& request = one.net.config.distortion;
    EXPECT_TRUE(request.enabled);
    EXPECT_EQ(request.sweep.sweep_type, SimulationConfig::AC::SweepType::DEC);
    EXPECT_EQ(request.sweep.num_points, 10u);
    EXPECT_DOUBLE_EQ(request.sweep.start_freq, 1e3);
    EXPECT_DOUBLE_EQ(request.sweep.stop_freq, 1e8);
    EXPECT_FALSE(request.f2_over_f1.has_value());
    EXPECT_FALSE(one.net.config.ac_requested);
    EXPECT_FALSE(one.net.config.asks_for_no_analysis());
    ASSERT_EQ(one.net.config.control_sweeps.order.size(), 1u);
    EXPECT_EQ(one.net.config.control_sweeps.order[0].kind, AnalysisRequest::Kind::DISTO);

    Deck two("V1 1 0 1 DISTOF1 DISTOF2\nR1 1 0 1\n.param r=0.9\n.DISTO LIN 3 1k 3k {r}");
    ASSERT_TRUE(two.net.config.distortion.f2_over_f1.has_value());
    EXPECT_DOUBLE_EQ(*two.net.config.distortion.f2_over_f1, 0.9);
}

TEST(DistortionLine, RefusesWhatIsNotItsForm) {
    // The first two are the form of SPICE2, .DISTO RLOAD INTER [SKEW]
    for (const char* line : {".DISTO 1k 0", ".DISTO 1k 2 0.9", ".DISTO", ".DISTO DEC 10 1k", ".DISTO DEC 10 1k 1meg 0.9 1",
                             ".DISTO DEC 10 1k 1meg 0", ".DISTO DEC 10 1k 1meg 1", ".DISTO DEC 10 1k 1meg 1.2",
                             ".DISTO DEC 10 1k 1meg -0.5"}) {
        try {
            Deck deck(std::string("V1 1 0 1 DISTOF1 DISTOF2\nR1 1 0 1\n") + line);
            ADD_FAILURE() << line;
        } catch (const std::exception& e) {
            const std::string message = e.what();
            EXPECT_NE(message.find("Invalid .DISTO"), std::string::npos) << message;
            if (message.find("F2OVERF1") == std::string::npos) {
                EXPECT_NE(message.find("<DEC|OCT|LIN> <points> <fstart> <fstop>"), std::string::npos) << message;
            }
        }
    }
}

TEST(DistortionLine, SourcesTakeTwoTones) {
    Deck deck("V1 1 0 DC 2 DISTOF1 AC 3 DISTOF2 2m 30\nV2 2 0 SIN 0 1 1k DISTOF1 {2*3} -90\nI1 0 1 1 distof2 4\n"
              "V3 3 0 AC 1\nR1 1 0 1\nR2 2 0 1\nR3 3 0 1");
    const auto voltage = [&](const char* name) {
        return std::dynamic_pointer_cast<devices::VoltageSource>(deck.net.circuit->get_device(name));
    };
    const auto& v1 = voltage("V1")->distortion_inputs();
    ASSERT_TRUE(v1[0] && v1[1]);
    EXPECT_EQ(v1[0]->magnitude, 1.0);  // the default
    EXPECT_EQ(v1[0]->phase, 0.0);
    EXPECT_EQ(v1[1]->magnitude, 2e-3);
    EXPECT_EQ(v1[1]->phase, 30.0);
    EXPECT_EQ(voltage("V1")->ac_magnitude(), 3.0);
    const auto& v2 = voltage("V2")->distortion_inputs();
    ASSERT_TRUE(v2[0]);
    EXPECT_FALSE(v2[1]);
    EXPECT_EQ(v2[0]->magnitude, 6.0);
    EXPECT_EQ(v2[0]->phase, -90.0);
    ASSERT_NE(voltage("V2")->waveform(), nullptr);
    const auto i1 = std::dynamic_pointer_cast<devices::CurrentSource>(deck.net.circuit->get_device("I1"));
    EXPECT_FALSE(i1->distortion_inputs()[0]);
    ASSERT_TRUE(i1->distortion_inputs()[1]);
    EXPECT_EQ(i1->distortion_inputs()[1]->magnitude, 4.0);
    EXPECT_FALSE(voltage("V3")->distortion_inputs()[0]);
}

TEST(DistortionLine, ControlCommand) {
    Deck deck("V1 1 0 1 DISTOF1 DISTOF2\nR1 1 0 1\n.control\ndisto dec 5 1k 10k\nprint v(1)\ndisto lin 1 1k 1k 0.9\n"
              "print vdb(1)\nprint disto i(V1)\n.endc");
    const auto& config = deck.net.config;
    ASSERT_EQ(config.control_sweeps.disto.size(), 2u);
    EXPECT_FALSE(config.control_sweeps.disto[0].sweep.f2_over_f1);
    EXPECT_TRUE(config.control_sweeps.disto[1].sweep.f2_over_f1);
    EXPECT_EQ(config.control_sweeps.disto[1].first_print, 1u);
    EXPECT_EQ(config.output.print_disto_signals, (std::vector<std::string>{"v(1)", "vdb(1)", "i(V1)"}));
    EXPECT_TRUE(config.output.print_ac_signals.empty());
}

TEST(Distortion, HarmonicsOfADiode) {
    // With u = A cos wt: b A^2 / 2 at 2f1 and c A^3 / 4 at 3f1
    const DiodeSeries s;
    const auto v = phasors("V1 in 0 0.65 DISTOF1 1m\n" + kDiode + ".disto lin 1 1k 1k", "a");
    ASSERT_EQ(v.size(), 3u);
    expect_near(v[0], s.a * 1e-3, 1e-8);
    expect_near(v[1], s.b * 1e-6 / 2, 1e-8);
    expect_near(v[2], s.c * 1e-9 / 4, 1e-7);
    // An amplitude of 10 mV at 40 degrees: the powers of the phasor
    const auto w = phasors("V1 in 0 0.65 DISTOF1 10m 40\n" + kDiode + ".disto lin 1 1k 1k", "a");
    const Complex u = std::polar(0.01, 40 * kPi / 180);
    expect_near(w[1], s.b * u * u / 2.0, 1e-8);
    expect_near(w[2], s.c * u * u * u / 4.0, 1e-7);
}

TEST(Distortion, ProductsOfTwoTones) {
    // u = A cos w1 t + B cos w2 t: b A B at f1 + f2, b A B* at f1 - f2 and
    // 3/4 c A^2 B* at 2f1 - f2
    const DiodeSeries s;
    const auto v = phasors("V1 in 0 0.65 DISTOF1 1m 10 DISTOF2 2m 30\n" + kDiode + ".disto lin 1 1k 1k 0.9", "a");
    ASSERT_EQ(v.size(), 4u);
    const Complex a = std::polar(1e-3, 10 * kPi / 180), b = std::polar(2e-3, 30 * kPi / 180);
    expect_near(v[0], s.a * a, 1e-8);
    expect_near(v[1], s.b * a * b, 1e-8);
    expect_near(v[2], s.b * a * std::conj(b), 1e-8);
    expect_near(v[3], 0.75 * s.c * a * a * std::conj(b), 1e-7);
}

TEST(Distortion, ADiodeBetweenTwoNodes) {
    // The 100 ohm of kDiode on both sides of it: the same voltage across it,
    // now through the mixed derivatives of its two nodes
    const DiodeSeries s;
    Deck deck("V1 in 0 0.65 DISTOF1 1m\nR1 in a 40\nD1 a k dm\nR2 k 0 60\n.model dm D(IS=1e-14)\n.disto lin 1 1k 1k");
    const auto a = phasors(deck, "a"), k = phasors(deck, "k");
    expect_near(a[1] - k[1], s.b * 1e-6 / 2, 1e-8);
    expect_near(a[2] - k[2], s.c * 1e-9 / 4, 1e-7);
}

TEST(Distortion, SecondToneStaysAtTheStartOfTheSweep) {
    Deck deck("V1 in 0 0.65 DISTOF1 1m DISTOF2 1m\n" + kDiode + ".disto dec 1 1k 100k 0.49");
    const auto result = deck.solve();
    ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
    ASSERT_EQ(result.frequencies.size(), 3u);
    EXPECT_DOUBLE_EQ(result.frequencies[2], 1e5);
    EXPECT_DOUBLE_EQ(result.second_frequency, 490.0);
}

TEST(Distortion, NonlinearCapacitance) {
    // (u - v) / R = dq/dt with q = c1 v + c2 v^2 + c3 v^3 of a junction in
    // reverse, CJO / (1 - v/VJ)^M: v1 = u / (1 + j w R c1), then
    // v2 (1 + 2j w R c1) = -2j w R c2 v1^2 / 2 and
    // v3 (1 + 3j w R c1) = -3j w R (c2 v1 v2 + c3 v1^3 / 4)
    const Real r = 1e3, cjo = 2e-12, vj = 0.8, m = 0.4, bias = -1.5, w = 2 * kPi * 1e8;
    const Real c1 = cjo * std::pow(1 - bias / vj, -m), c2 = c1 * m / (2 * (vj - bias)),
               c3 = c1 * m * (m + 1) / (6 * (vj - bias) * (vj - bias));
    const Complex j(0, 1);
    const Complex v1 = 1e-3 / (1.0 + j * w * r * c1);
    const Complex v2 = -j * w * r * c2 * v1 * v1 / (1.0 + 2.0 * j * w * r * c1);
    const Complex v3 = -3.0 * j * w * r * (c2 * v1 * v2 + c3 * v1 * v1 * v1 / 4.0) / (1.0 + 3.0 * j * w * r * c1);
    const auto v = phasors("V1 in 0 -1.5 DISTOF1 1m\nR1 in a 1k\nD1 a 0 dm\n.model dm D(IS=1e-30 CJO=2p VJ=0.8 M=0.4)\n"
                           ".disto lin 1 100meg 100meg", "a");
    expect_near(v[0], v1, 1e-7);
    expect_near(v[1], v2, 1e-6);
    expect_near(v[2], v3, 1e-6);
}

TEST(Distortion, StaticHarmonicsOfTheDevices) {
    // At a low frequency the products are the harmonics of the characteristic
    const struct { const char* name; std::string circuit; } cases[] = {
        {"bipolar", "V1 in 0 0.7 DISTOF1 1m\nR1 in b 1k\nQ1 x b 0 qm\nRc x vcc 1k\nVcc vcc 0 5\n"
                    ".model qm NPN(IS=1e-16 BF=100 VAF=50 IKF=10m RB=100 RE=1 RC=10)\n"},
        {"JFET", "V1 g 0 -0.5 DISTOF1 1m\nJ1 x g 0 jm\nRd x vdd 1k\nVdd vdd 0 10\n.model jm NJF(VTO=-2 BETA=1m LAMBDA=0.02)\n"},
        {"level 1", "V1 g 0 4 DISTOF1 1m\nM1 x g 0 0 nm W=10u L=1u\nRd x vdd 10k\nVdd vdd 0 5\n"
                    ".model nm NMOS(LEVEL=1 VTO=0.7 KP=100u LAMBDA=0.02 GAMMA=0.5)\n"},
        {"level 3", "V1 g 0 1.5 DISTOF1 1m\nM1 x g 0 0 nm W=10u L=1u\nRd x vdd 10k\nVdd vdd 0 5\n"
                    ".model nm NMOS(LEVEL=3 VTO=0.7 KP=100u TOX=20n THETA=0.1 VMAX=1e5 KAPPA=0.2 ETA=0.1)\n"},
        {"BSIM4", "V1 g 0 0.6 DISTOF1 1m\nM1 x g 0 0 n4 W=1u L=0.1u\nRd x vdd 10k\nVdd vdd 0 1.2\n"
                  ".model n4 nmos(level=14 version=4.8 toxe=2e-9 vth0=0.35 u0=0.04 vsat=1.2e5)\n"},
        {"BSIM4 follower", "V1 g 0 1 DISTOF1 1m\nM1 vdd g x 0 n4 W=10u L=0.1u\nRs x 0 10k\nVdd vdd 0 1.2\n"
                           ".model n4 nmos(level=14 version=4.8 toxe=2e-9 vth0=0.35 u0=0.04 vsat=1.2e5)\n"},
    };
    for (const auto& c : cases) {
        SCOPED_TRACE(c.name);
        const auto expected = static_harmonics(c.circuit, 4e-3);
        const auto v = phasors(c.circuit + ".disto lin 1 1 1", "x");
        for (int h = 0; h < 3; ++h) expect_near(v[h], expected[h], h == 2 ? 2e-3 : 1e-4);
    }
}

TEST(Distortion, ExpressionsOfBSources) {
    // 0.1 V^3 + V^2 at 0.5 V: slopes b = 1 + 0.3 * 0.5 and c = 0.1
    const std::string tail = "R1 x 0 1k\n.disto lin 1 1k 1k";
    auto v = phasors("V1 in 0 0.5 DISTOF1 1m\nB1 x 0 V=V(in)^2+0.1*V(in)^3\n" + tail, "x");
    expect_near(v[1], 1.15e-6 / 2, 1e-6);
    expect_near(v[2], 0.1e-9 / 4, 1e-4);
    // whose slope is 0 at the bias, and the product of two inputs there
    v = phasors("V1 in 0 0 DISTOF1 1m\nB1 x 0 V=V(in)^2\n" + tail, "x");
    EXPECT_EQ(std::abs(v[0]), 0.0);
    expect_near(v[1], 1e-6 / 2, 1e-6);
    v = phasors("V1 a 0 0 DISTOF1 1m\nV2 b 0 0 DISTOF1 2m 90\nB1 x 0 V=V(a)*V(b)\n" + tail, "x");
    expect_near(v[1], Complex(0, 1e-6), 1e-6);
    // of a current: 100 V/A^2 at 2 mA, the current -1 mA/V of the input
    v = phasors("V1 in 0 2 DISTOF1 1m\nR2 in 0 1k\nB1 x 0 V=1e4*I(V1)^2\n" + tail, "x");
    expect_near(v[1], 1e4 * 1e-12 / 2, 1e-6);
    // that is steep: exp(I / 50 uA) at 0
    v = phasors("V1 in 0 0 DISTOF1 1m\nR2 in 0 1k\nB1 x 0 V=exp(2e4*I(V1))\n" + tail, "x");
    expect_near(v[1], std::pow(0.02, 2) / 2 / 2, 1e-6);
    expect_near(v[2], -std::pow(0.02, 3) / 6 / 4, 1e-4);
    // and with a rate: I = 1u V(in) dV(in)/dt draws 1u A^2 w / 2 at 2f1, a
    // quarter turn ahead
    v = phasors("V1 in 0 0 DISTOF1 1m\nB1 0 x I=1u*V(in)*ddt(V(in))\n" + tail, "x");
    expect_near(v[1], Complex(0, 1e3 * 1e-6 * 1e-6 * 2 * kPi * 1e3 / 2), 1e-6);
}

TEST(Distortion, ARateBelongsToItsOwnTone) {
    // The tone A at f1 on one input and B at f2 on the other:
    // V(a) dV(b)/dt has j w2 A B / 2 at f1 + f2 and -j w2 A B* / 2 at f1 - f2,
    // V(a)^2 dV(b)/dt has -j w2 A^2 B* / 4 at 2f1 - f2. V(a) has no slope at
    // rest, where the ddt() is 0.
    const std::string inputs = "V1 a 0 0 DISTOF1 2m 20\nV2 b 0 0 DISTOF2 3m 50\nR1 x 0 1k\n.disto lin 1 1k 1k 0.3\n";
    const Complex a = std::polar(2e-3, 20 * kPi / 180), b = std::polar(3e-3, 50 * kPi / 180), jw2(0, 2 * kPi * 300);
    auto v = phasors(inputs + "B1 0 x I=1m*V(a)*ddt(V(b))", "x");
    expect_near(v[1], jw2 * a * b / 2.0, 1e-6);
    expect_near(v[2], -jw2 * a * std::conj(b) / 2.0, 1e-6);
    v = phasors(inputs + "B1 0 x I=1m*V(a)^2*ddt(V(b))", "x");
    expect_near(v[3], -jw2 * a * a * std::conj(b) / 4.0, 1e-6);
}

TEST(Distortion, AProductOfTwoRatesIsRefused) {
    // Its slope is 0 at rest, whatever the voltages: the stamps do not show it
    for (const char* expression : {"1u*(V(in)-0.5)*ddt(V(in))^2", "1u*ddt(V(in))^2", "1u*ddt(V(in))*ddt(V(in)^2)", "1u*abs(ddt(V(in)))",
                                   "1u*ddt(V(in)*ddt(V(in)))", "1u*ddt(V(in))^3"}) {
        Deck deck(std::string("V1 in 0 0.5 DISTOF1 1m\nR1 x 0 1k\nB1 0 x I=") + expression + "\n.disto lin 1 1k 1k");
        const auto result = deck.solve();
        EXPECT_NE(result.status, ConvergenceStatus::SUCCESS) << expression;
        EXPECT_NE(result.error_message.find("ddt()"), std::string::npos) << result.error_message;
    }
}

TEST(Distortion, LinearCircuitsHaveNone) {
    const auto v = phasors("V1 in 0 1 DISTOF1 1 DISTOF2 1\nR1 in x 1k\nC1 x 0 1n\n.disto lin 1 1meg 1meg 0.7", "x");
    EXPECT_GT(std::abs(v[0]), 0.1);
    for (std::size_t k = 1; k < 4; ++k) EXPECT_EQ(std::abs(v[k]), 0.0);
}

TEST(Distortion, SourcesInSubcircuitsAndInParallel) {
    const DiodeSeries s;
    const auto in_body = phasors(".subckt cell a\nV1 in 0 0.65 DISTOF1 1m\nR1 in a 100\nD1 a 0 dm\n"
                                 ".model dm D(IS=1e-14)\n.ends\nX1 a cell\n.disto lin 1 1k 1k", "a");
    expect_near(in_body[1], s.b * 1e-6 / 2, 1e-8);
    // The current of M = 2 equal sources: 6.5 mA in all, as from 0.65 V
    const auto parallel = phasors("I1 0 a 3.25m DISTOF1 5u M=2\nR1 a 0 100\nD1 a 0 dm\n.model dm D(IS=1e-14)\n"
                                  ".disto lin 1 1k 1k", "a");
    expect_near(parallel[1], s.b * 1e-6 / 2, 1e-8);
}

TEST(Distortion, ErrorsNameWhatIsMissing) {
    const auto message = [](const std::string& text) {
        Deck deck(text);
        const auto result = deck.solve();
        EXPECT_NE(result.status, ConvergenceStatus::SUCCESS);
        return result.error_message;
    };
    EXPECT_EQ(message("V1 in 0 0.65 AC 1 DISTOF2 1\n" + kDiode + ".disto dec 1 1k 10k"), "no source has DISTOF1");
    EXPECT_EQ(message("V1 in 0 0.65 DISTOF1\n" + kDiode + ".disto dec 1 1k 10k 0.9"),
              "F2OVERF1 is given, but no source has DISTOF2");
    EXPECT_EQ(message("V1 in 0 0.65 DISTOF1\n" + kDiode + ".disto dec 1 10k 1k"), "the frequency sweep has no points");
}

TEST(Distortion, ACornerHasNoSeries) {
    const auto settled = [](const std::string& expression) {
        Deck deck("V1 in 0 0 DISTOF1\nB1 x 0 V=" + expression + "\nR1 x 0 1k");
        solvers::DCSolver solver(*deck.net.circuit, deck.net.config);
        DenseVector x;
        SolverStats stats;
        EXPECT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS);
        const auto branches = static_cast<std::uint32_t>(deck.net.circuit->get_voltage_sources().size());
        solvers::CurvatureWorkspace workspace(x, deck.net.circuit->num_nodes() - 1, branches);
        return solvers::DeviceCurvature(*deck.net.circuit->get_device("B1"), workspace).settled();
    };
    EXPECT_FALSE(settled("abs(V(in))"));
    EXPECT_FALSE(settled("max(V(in),0)^2"));
    EXPECT_TRUE(settled("abs(V(in)-0.01)"));
    EXPECT_TRUE(settled("exp(V(in)/0.025)"));
    EXPECT_TRUE(settled("3*V(in)+1"));
}

TEST(Distortion, ValuesOfNgspice) {
    // ngspice-47, run 2026-12-25 with reltol=1e-7 abstol=1e-15 vntol=1e-10
    const std::string diode = "V1 in 0 0.65 DISTOF1 1m DISTOF2 1m\nR1 in x 100\nD1 x 0 dm\n"
                              ".model dm D(IS=1e-14 CJO=2p TT=5n RS=5)\n.disto lin 1 100meg 100meg";
    auto v = phasors(diode, "x");
    expect_near(v[1], {1.881161028331e-07, 4.321953525122e-07}, 5e-5);
    expect_near(v[2], {-1.24472849075e-09, -3.31359054439e-10}, 5e-5);
    v = phasors(diode + " 0.9", "x");
    expect_near(v[1], {3.561052447277e-07, 9.511664747065e-07}, 5e-5);
    expect_near(v[2], {-5.98077202006e-07, -5.10572948663e-08}, 5e-5);
    expect_near(v[3], {1.792553356341e-09, -1.35760120728e-09}, 5e-5);
    const std::string bipolar =
        "V1 in 0 0.7 DISTOF1 1m DISTOF2 1m\nR1 in b 1k\nQ1 x b 0 qm\nRc x vcc 1k\nVcc vcc 0 5\n"
        ".model qm NPN(IS=1e-16 BF=100 VAF=50 IKF=10m CJE=1p CJC=0.5p TF=50p RB=100 RE=1 RC=10)\n"
        ".disto lin 1 100meg 100meg";
    v = phasors(bipolar, "x");
    expect_near(v[1], {2.305888627342e-06, 2.435126864245e-06}, 5e-5);
    expect_near(v[2], {1.606115827309e-09, -1.16969301739e-09}, 5e-5);
    v = phasors(bipolar + " 0.9", "x");
    expect_near(v[1], {4.766580349249e-06, 5.513457442568e-06}, 5e-5);
    expect_near(v[2], {-1.01134475488e-05, 1.054361480327e-06}, 5e-5);
    expect_near(v[3], {-1.96670205581e-09, 2.342728480503e-08}, 5e-5);
}
