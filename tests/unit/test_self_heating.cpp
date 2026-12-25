// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// THERMAL on the line of a VDMOS or of a diode: the device has the temperature
// of a node, into which its power flows (the ngspice manual, sections 7.2.2 and
// 7.7). The expected values follow from the balance of the heat and from the
// same device without THERMAL at the temperature reached. Those named so are
// of ngspice-47 (run 2026-12-25 with reltol=1e-7 abstol=1e-13 vntol=1e-9
// gmin=1e-14).

#include <gtest/gtest.h>

#include <cmath>
#include <complex>
#include <memory>
#include <numbers>
#include <string>
#include <vector>

#include "kirimaspice/devices/self_heating.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/ac_solver.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/solvers/pole_zero_solver.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"

using namespace kirimaspice;

namespace {

parser::NetlistParseResult parse(const std::string& body, double celsius = 27.0) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string("t\n" + body +
                                      "\n.options reltol=1e-7 abstol=1e-13 vntol=1e-9 gmin=1e-14\n.end\n");
    parsed.circuit->expand_all_subcircuits();
    parsed.config.temperature = celsius + 273.15;
    return parsed;
}

std::string error_of(const std::string& body) {
    try {
        parse(body);
    } catch (const std::exception& e) {
        return e.what();
    }
    return "";
}

/// An operating point with its values by name
class Point {
public:
    explicit Point(const std::string& body, double celsius = 27.0) : parsed_(parse(body, celsius)) {
        solvers::DCSolver solver(*parsed_.circuit, parsed_.config);
        SolverStats stats;
        status = solver.solve(x_, stats);
    }
    double v(const std::string& node) const { return node == "0" ? 0.0 : x_.at(parsed_.circuit->get_node_id(node) - 1); }
    /// The current through a voltage source from its first node to its second
    double i(const std::string& source) const {
        return x_.at(parsed_.circuit->num_nodes() - 1 + *parsed_.circuit->current_branch(source));
    }
    ConvergenceStatus status;

private:
    parser::NetlistParseResult parsed_;
    DenseVector x_;
};

const std::string kPower =
    "KP=2 RS=50m RD=100m TRS1=2m TRD1=5m TRD2=1e-5 RB=30m TRB1=1m IS=1p N=1.1 CGS=1n CGDMAX=1n CGDMIN=50p CJO=1n "
    "MU=-1.3 KSUBTHRES=0.2 TKSUBTHRES1=1m ";
const std::string kThermal = "RTHJC=0.5 RTHCA=5 CTHJ=1m";
const std::string kDiode = "IS=1e-10 N=1.03 RS=20m TRS1=4m XTI=4 EG=1.2 CJO=1n TT=10n ";

}  // namespace

// Each kelvin per watt of the card carries the whole power V I of the
// terminals, and the currents are those of the device without THERMAL at the
// temperature of the junction
TEST(SelfHeating, PowerMosfetAtTheOperatingPoint) {
    for (const double sign : {1.0, -1.0}) {
        const std::string card = ".model QM VDMOS(" + std::string(sign > 0 ? "VTO=3 TCVTH=5m " : "PCHAN VTO=-3 TCVTH=-5m ") +
                                 kPower + kThermal + " RDS=100 RG=2)";
        for (const double ambient : {27.0, -40.0, 85.0}) {
            for (const auto& [vg, vd] : {std::pair{4.0, 1.0}, {5.0, 2.0}, {4.0, 5.0}, {5.0, -0.5}, {0.0, -0.6}}) {
                for (const double m : {1.0, 3.0}) {
                    const std::string sources = "VD d 0 " + std::to_string(sign * vd) + "\nVG g 0 " + std::to_string(sign * vg);
                    const std::string copies = " M=" + std::to_string(m);
                    const Point hot(sources + "\nM1 d g 0 tj tc QM THERMAL" + copies + "\n" + card, ambient);
                    ASSERT_EQ(hot.status, ConvergenceStatus::SUCCESS) << sign << ambient << " " << vg << " " << vd;
                    const double power = -hot.v("d") * hot.i("VD");
                    EXPECT_GT(power, 0.0);
                    EXPECT_NEAR(hot.v("tc") - ambient, 5.0 / m * power, 1e-6);
                    EXPECT_NEAR(hot.v("tj") - hot.v("tc"), 0.5 / m * power, 1e-6);
                    const Point still(sources + "\nM1 d g 0 QM" + copies + "\n" + card, hot.v("tj"));
                    EXPECT_NEAR(hot.i("VD"), still.i("VD"), 1e-6 * std::abs(still.i("VD"))) << vg << " " << vd;
                }
            }
        }
    }
}

TEST(SelfHeating, PowerMosfetOfNgspice) {
    const std::string card = "\n.model QM VDMOS(VTO=3 KP=2 IS=1e-12 RTHJC=0.5 RTHCA=5 RS=50m RD=100m TRS1=2m TRD1=5m TRD2=1e-5)";
    struct Reference {
        const char *vg, *vd;
        double tj, tc, current;
    };
    for (const auto& r : {Reference{"4", "1", 31.8571645, 31.41560409, 0.883120818}, {"5", "2", 58.34102307, 55.49183915, 2.84918392},
                          {"4", "5", 49.59173538, 47.53794125, 0.82151765}, {"5", "-0.5", 30.60185528, 30.27441389, -1.309765555}}) {
        const Point hot("VD d 0 " + std::string(r.vd) + "\nVG g 0 " + r.vg + "\nM1 d g 0 tj tc QM THERMAL" + card);
        EXPECT_NEAR(hot.v("tj"), r.tj, 1e-6) << r.vg << " " << r.vd;
        EXPECT_NEAR(hot.v("tc"), r.tc, 1e-6);
        EXPECT_NEAR(-hot.i("VD"), r.current, 1e-7);
    }
}

// The node of a diode has the temperature above that of the circuit. AREA is
// one larger diode on the same RTH0, M are several diodes, each with its own
TEST(SelfHeating, DiodeAtTheOperatingPoint) {
    for (const std::string& card : {kDiode, kDiode + "VP=0.2 ", kDiode + "JSW=1e-11 NS=1.1 RSW=50m BV=16 IBV=1m "}) {
        const std::string model = "\n.model DM D(" + card + "RTH0=15)";
        for (const double ambient : {27.0, 85.0}) {
            for (const std::string size : {"PJ=2", "PJ=2 AREA=3", "PJ=2 M=2"}) {
                for (const std::string current : {"0.5", "8"}) {
                    const std::string source = "I1 0 a " + current + "\nD1 a 0 ";
                    const Point hot(source + "tj DM THERMAL " + size + model, ambient);
                    ASSERT_EQ(hot.status, ConvergenceStatus::SUCCESS);
                    const double power = hot.v("a") * std::stod(current);
                    EXPECT_NEAR(hot.v("tj"), 15.0 / (size.ends_with("M=2") ? 2.0 : 1.0) * power, 1e-6) << size;
                    const Point still(source + "DM " + size + model, ambient + hot.v("tj"));
                    EXPECT_NEAR(hot.v("a"), still.v("a"), 1e-7) << size << " " << current;
                }
            }
        }
    }
    // In breakdown, and a value of ngspice
    const Point reverse("I1 a 0 0.05\nD1 a 0 tj DM THERMAL\n.model DM D(IS=1p BV=16 IBV=1m NBV=2 TCV=2m RS=.1 RTH0=20)");
    EXPECT_NEAR(reverse.v("tj"), 20.0 * 0.05 * -reverse.v("a"), 1e-7);
    const Point ngspice("I1 0 a 8\nD1 a 0 tj DM THERMAL\n.model DM D(IS=1e-10 N=1.03 RS=10m RTH0=20)");
    EXPECT_NEAR(ngspice.v("a"), 0.58392804, 5e-7);
    EXPECT_NEAR(ngspice.v("tj"), 93.428487, 1e-4);
}

// A source that holds the junction, or a cooler on the case
TEST(SelfHeating, TheNodesTakeOtherElements) {
    const std::string card = "\nVD d 0 2\nVG g 0 5\n.model QM VDMOS(VTO=3 " + kPower + kThermal + ")";
    const Point held("M1 d g 0 tj tc QM THERMAL\nVT tj 0 100" + card), still("M1 d g 0 QM" + card, 100.0);
    EXPECT_NEAR(held.i("VD"), still.i("VD"), 1e-9);
    // 0.5 K/W of a cooler at 40 C beside the 5 K/W to the ambient of 27 C
    const Point cooled("M1 d g 0 tj tc QM THERMAL\nRC tc amb 0.5\nVA amb 0 40" + card);
    const double power = -2.0 * cooled.i("VD");
    EXPECT_NEAR((cooled.v("tc") - 27.0) / 5.0 + (cooled.v("tc") - 40.0) / 0.5, power, 1e-7);
}

// At a constant power P the junction follows T0 + P R (1 - e^(-t/(R C))) with
// R = RTHJC + RTHCA: here the drain current does not depend on the temperature
TEST(SelfHeating, WarmsUpWithTheHeatCapacity) {
    const std::string card = "\n.model QM VDMOS(VTO=3 KP=2 MU=0 KSUBTHRES=0 IS=1e-20 CGS=0 CGDMAX=0 CGDMIN=0 CJO=0 " + kThermal + ")";
    for (const std::string method : {"trap", "gear2", "gear3", "euler", "tr_bdf2"}) {
        for (const std::string copies : {"", " M=2"}) {
            auto parsed = parse("VD d 0 4\nVG g 0 PWL(0 0 1u 5)\nM1 d g 0 tj tc QM THERMAL" + copies + card +
                                "\n.options method=" + method);
            solvers::TransientSolver solver(*parsed.circuit, parsed.config);
            const auto result = solver.solve(0.0, 10e-3, 10e-6);
            ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
            const auto tj = parsed.circuit->get_node_id("tj") - 1, tc = parsed.circuit->get_node_id("tc") - 1;
            const double power = 16.0, tau = 5.5e-3;
            for (std::size_t n = 100; n < result.timepoints.size(); n += 100) {
                const double t = result.timepoints[n].time, rise = 5.5 * power * (1.0 - std::exp(-t / tau));
                // The ramp of the gate is a delay of at most 1 us
                EXPECT_NEAR(result.timepoints[n].node_voltages[tj] - 27.0, rise, method == "euler" ? 0.1 : 0.02) << method << t;
                EXPECT_NEAR(result.timepoints[n].node_voltages[tc] - 27.0, rise * 5.0 / 5.5, method == "euler" ? 0.1 : 0.02);
            }
        }
    }
}

// Far below the thermal pole the small signal is the slope of the operating
// points, and far above it that of the device that keeps its temperature
TEST(SelfHeating, SmallSignal) {
    const std::string mosfet = "VD dd 0 5\nRL dd d 1\nM1 d g 0 tj tc QM THERMAL\n.model QM VDMOS(VTO=3 TCVTH=5m " + kPower + kThermal + ")\nVG g 0 ";
    const std::string diode = "R1 g d 0.2\nD1 d 0 tj DM THERMAL\n.model DM D(" + kDiode + "RTH0=15 CTH0=1m)\nVG g 0 ";
    for (const auto& [circuit, bias, ambient] : {std::tuple{mosfet, 4.0, 27.0}, {diode, 1.0, 0.0}}) {
        const auto at = [&, circuit = circuit](double vg) { return Point(circuit + std::to_string(vg)); };
        const auto gain = [&, circuit = circuit, bias = bias](const std::string& text, double frequency, const std::string& node,
                                                              double celsius) {
            auto parsed = parse(text + std::to_string(bias) + " AC 1", celsius);
            solvers::ACSolver ac(*parsed.circuit, parsed.config);
            const auto result = ac.solve_sweep({.start_freq = frequency, .stop_freq = frequency, .num_points = 1});
            return result.frequency_points.at(0).solution[parsed.circuit->get_node_id(node) - 1];
        };
        const Point below = at(bias - 1e-3), above = at(bias + 1e-3), middle = at(bias);
        for (const std::string node : {"d", "tj"}) {
            const double slope = (above.v(node) - below.v(node)) / 2e-3;
            EXPECT_NEAR(gain(circuit, 1e-3, node, 27.0).real(), slope, 1e-5 * std::abs(slope)) << node;
        }
        std::string still = circuit;
        still.replace(still.find(" THERMAL"), 8, "");
        const auto nodes = still.find(" tj");
        still.replace(nodes, still[nodes + 4] == 't' ? 6 : 3, "");
        const double celsius = middle.v("tj") + 27.0 - ambient;
        for (const double frequency : {1e6, 1e8}) {
            const auto hot = gain(circuit, frequency, "d", 27.0), same = gain(still, frequency, "d", celsius);
            EXPECT_LT(std::abs(hot - same), 1e-4 * std::abs(same)) << frequency << still;
        }
    }
}

// Between them it is that of a transient with a small sine
TEST(SelfHeating, SmallSignalOfATransient) {
    const std::string circuit = "VD dd 0 5\nRL dd d 1\nM1 d g 0 tj tc QM THERMAL\n.model QM VDMOS(VTO=3 TCVTH=5m " + kPower + kThermal + ")\n";
    auto small = parse(circuit + "VG g 0 4 AC 1");
    solvers::ACSolver ac(*small.circuit, small.config);
    const auto points = ac.solve_sweep({.start_freq = 100.0, .stop_freq = 100.0, .num_points = 1});
    auto sine = parse(circuit + "VG g 0 SIN(4 1m 100)");
    solvers::TransientSolver solver(*sine.circuit, sine.config);
    const auto result = solver.solve(0.0, 80e-3, 50e-6);
    ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
    for (const std::string node : {"d", "tj"}) {
        const auto k = sine.circuit->get_node_id(node) - 1;
        std::complex<double> sum;
        std::size_t count = 0;
        for (const auto& point : result.timepoints) {
            if (point.time < 70e-3 + 1e-9) continue;
            sum += point.node_voltages[k] * std::polar(1.0, -2.0 * std::numbers::pi * 100.0 * point.time);
            ++count;
        }
        // sin(wt) = Im e^(jwt): the phasor of V sin(wt + p) is j times this sum
        const std::complex<double> found = std::complex<double>(0.0, 2.0) * sum / static_cast<double>(count) / 1e-3;
        const auto expected = points.frequency_points.at(0).solution[small.circuit->get_node_id(node) - 1];
        EXPECT_LT(std::abs(found - expected), 2e-3 * std::abs(expected)) << node << found << expected;
    }
}

// At a constant power the only pole of the heat is that of its R and C
TEST(SelfHeating, PoleOfTheHeat) {
    const auto poles = [](const std::string& body) {
        auto parsed = parse(body);
        return PoleZeroSolver::analyze(*parsed.circuit, parsed.config).poles;
    };
    const auto found = poles("VD d 0 4\nVG g 0 5\nM1 d g 0 tj tc QM THERMAL\n.pz g 0 tj 0 vol pol\n"
                             ".model QM VDMOS(VTO=3 KP=2 MU=0 KSUBTHRES=0 IS=1e-20 CGS=0 CGDMAX=0 CGDMIN=0 CJO=0 " + kThermal + ")");
    ASSERT_EQ(found.size(), 1u);
    EXPECT_NEAR(found[0].value.real(), -1.0 / 5.5e-3, 1e-4);
}

// The sources of noise are those of the device at its temperature
TEST(SelfHeating, Noise) {
    const std::string circuit = "VD d 0 5\nVG g 0 4\n.model QM VDMOS(VTO=3 " + kPower + "KF=1e-24 " + kThermal + ")\nM1 d g 0 ";
    auto hot = parse(circuit + "tj tc QM THERMAL");
    solvers::DCSolver solver(*hot.circuit, hot.config);
    DenseVector x;
    SolverStats stats;
    ASSERT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS);
    const double tj = x[hot.circuit->get_node_id("tj") - 1];
    auto still = parse(circuit + "QM", tj);
    solvers::DCSolver still_solver(*still.circuit, still.config);
    DenseVector y;
    ASSERT_EQ(still_solver.solve(y, stats), ConvergenceStatus::SUCCESS);
    for (const std::string name : {"M1", "M1#rd", "M1#rs", "M1#body"}) {
        const auto found = hot.circuit->get_device(name)->get_noise_sources(x, 10.0);
        const auto expected = still.circuit->get_device(name)->get_noise_sources(y, 10.0);
        ASSERT_EQ(found.size(), expected.size());
        ASSERT_FALSE(found.empty());
        for (std::size_t k = 0; k < found.size(); ++k) {
            EXPECT_NEAR(found[k].spectral_density, expected[k].spectral_density, 1e-6 * expected[k].spectral_density) << name;
        }
    }
    EXPECT_TRUE(hot.circuit->get_device("M1#thermal")->get_noise_sources(x, 10.0).empty());
}

// The heat raises the current of a diode at a fixed voltage. With a small
// resistor in front it settles far above the ambient, where Newton's method
// alone does not arrive (153.72582 of ngspice); without one it never settles
TEST(SelfHeating, SettlesWhereTheDeviceArrives) {
    const std::string diode = "D1 b 0 tj DM THERMAL\n.model DM D(IS=1e-10 N=1.03 RS=10m TRS1=3m RTH0=50 CTH0=1u)\nV1 a 0 0.8\nR1 a b ";
    const Point settled(diode + "0.05");
    ASSERT_EQ(settled.status, ConvergenceStatus::SUCCESS);
    EXPECT_NEAR(settled.v("tj"), 153.72581764, 1e-3);
    const Point runaway("V1 a 0 0.8\nD1 a 0 tj DM THERMAL\n.model DM D(IS=1e-10 N=1.03 RTH0=50)");
    EXPECT_NE(runaway.status, ConvergenceStatus::SUCCESS);

    // Of two in parallel the one that warms up first takes the current: the
    // operating point is the end of the transient
    const std::string pair = "D1 b 0 tj1 DM THERMAL\nD2 b 0 tj2 DM 2 THERMAL\nR1 a b 0.05\n"
                             ".model DM D(IS=1e-10 N=1.03 RS=10m TRS1=3m RTH0=50 CTH0=1u)\nV1 a 0 ";
    const Point both(pair + "0.8");
    ASSERT_EQ(both.status, ConvergenceStatus::SUCCESS);
    auto parsed = parse(pair + "PWL(0 0 1u 0.8)");
    solvers::TransientSolver solver(*parsed.circuit, parsed.config);
    const auto result = solver.solve(0.0, 2e-3, 0.5e-6);
    ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
    for (const std::string node : {"tj1", "tj2"}) {
        EXPECT_NEAR(both.v(node), result.timepoints.back().node_voltages[parsed.circuit->get_node_id(node) - 1], 1e-2) << node;
    }
    EXPECT_GT(both.v("tj2"), 100.0 * both.v("tj1"));
}

TEST(SelfHeating, FormsOfTheElementLine) {
    const std::string sources = "VD d 0 2\nVG g 0 5\n", card = "\n.model QM VDMOS(VTO=3 KP=2 RTHJC=0.5)";
    const Point named(sources + "M1 d g 0 tj tc QM THERMAL" + card);
    // Without nodes they are the device's own; the RTHCA of ngspice-47 is 23
    const Point own(sources + "M1 d g 0 QM thermal" + card);
    EXPECT_NEAR(own.v("M1#tj"), named.v("tj"), 1e-9);
    EXPECT_NEAR(own.v("M1#tc") - 27.0, 23.0 * -2.0 * own.i("VD"), 1e-6);
    // In a subcircuit, with the card behind it, and with a node of the name of a parameter
    const Point inner(sources + ".subckt s d g t c\nM1 d g 0 t c QM M=2 THERMAL\n.ends\nX1 d g tj tc s" + card);
    EXPECT_NEAR(inner.v("tj"), named.v("tj"), 1e-6);
    const Point diode("I1 0 a 1\n.subckt s a t\nD1 a 0 t DM THERMAL\n.ends\nX1 a tj s\nD2 b 0 DM 2 THERMAL\nI2 0 b 1\n"
                      "D3 c 0 DM\nI3 0 c 1\n.model DM D(RTH0=10)");
    EXPECT_NEAR(diode.v("tj"), 10.0 * diode.v("a"), 1e-7);
    EXPECT_NEAR(diode.v("D2#tj"), 10.0 * diode.v("b"), 1e-7);
    EXPECT_GT(diode.v("c"), diode.v("a"));
    // TEMP and DTEMP of the line are the temperature without the heat
    const Point warmer(sources + "M1 d g 0 tj tc QM THERMAL DTEMP=10" + card);
    EXPECT_NEAR(warmer.v("tc") - 37.0, 23.0 * -2.0 * warmer.i("VD"), 1e-6);

    const auto has = [](const std::string& body, const char* text) { return error_of(body).find(text) != std::string::npos; };
    EXPECT_TRUE(has("M1 d g 0 tj tc QM THERMAL\n.model QM VDMOS(VTO=3)", "THERMAL needs RTHJC"));
    EXPECT_TRUE(has("D1 a 0 tj DM THERMAL\n.model DM D(IS=1p)", "THERMAL needs RTH0"));
    EXPECT_TRUE(has("M1 d g 0 QM THERMAL\n.model QM VDMOS(RTHJC=0)", "must be positive"));
    EXPECT_TRUE(has("M1 d g 0 QM THERMAL\n.model QM VDMOS(RTHJC=1 RTHCA=0)", "RTHCA must be positive"));
    EXPECT_TRUE(has("M1 d g 0 QM THERMAL\n.model QM VDMOS(RTHJC=1 CTHJ=-1)", "must not be negative"));
    EXPECT_TRUE(has("M1 d g 0 0 NM THERMAL\n.model NM NMOS VTO=1", "THERMAL is for a card of type VDMOS"));
}

TEST(SelfHeating, ParametersOfTheHeatPath) {
    auto parsed = parse("M1 d g 0 QM THERMAL\nD1 d 0 DM THERMAL\n.model QM VDMOS(RTHJC=0.5 RTHCA=5 CTHJ=1m)\n.model DM D(RTH0=20)");
    const auto mosfet = parsed.circuit->get_device("M1#thermal"), diode = parsed.circuit->get_device("D1#thermal");
    EXPECT_EQ(mosfet->get_parameter("RTHJC"), 0.5);
    EXPECT_EQ(mosfet->get_parameter("CTHJ"), 1e-3);
    EXPECT_EQ(mosfet->get_parameter("RTHCA"), 5.0);
    EXPECT_EQ(diode->get_parameter("RTH0"), 20.0);
    EXPECT_EQ(diode->get_parameter("CTH0"), 1e-5);  // ngspice's default
    EXPECT_FALSE(diode->get_parameter("RTHCA"));
    EXPECT_TRUE(mosfet->set_parameter("RTHCA", 7.0));
    EXPECT_FALSE(mosfet->set_parameter("RTHCA", 0.0));
    EXPECT_FALSE(mosfet->set_parameter("RTHJC", -1.0));
    EXPECT_EQ(mosfet->get_parameter("RTHCA"), 7.0);
    // Those of the elements stay reachable
    EXPECT_TRUE(parsed.circuit->get_device("M1")->set_parameter("KP", 5.0));
    EXPECT_EQ(parsed.circuit->get_device("M1")->get_parameter("KP"), 5.0);
}
