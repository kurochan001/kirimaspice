// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The bulk junctions and the gate capacitances of the level 3 MOSFET, in
// DC, AC and the transient, against ngspice-47 (run 2026-12-23) and against
// the charge of the Meyer capacitances by hand.

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>
#include <string>
#include <vector>

#include "kirimaspice/devices/mosfet_level3.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/ac_solver.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"

using namespace kirimaspice;

namespace {

const std::string kSize = " W=10u L=2u";
const std::string kAreas = " AD=100p AS=200p PD=40u PS=60u";
const std::string kChannel = "KP=2e-5 TOX=5e-8 KAPPA=0 GAMMA=0.5 PHI=0.6 ";

parser::NetlistParseResult parse(const std::string& deck) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string("level 3\n" + deck + "\n.end\n");
    EXPECT_TRUE(parsed.circuit);
    parsed.circuit->set_simulation_config(&parsed.config);
    return parsed;
}

struct Bias {
    double d, g, s, b;
};

// M1 between four voltage sources, Vd, Vg, Vs and Vb in this order
std::string device(const std::string& type, const std::string& card, const std::string& element,
                   const Bias& v, int temperature, const std::string& ac_source = "") {
    std::string deck;
    const std::pair<std::string, double> sources[] = {{"d", v.d}, {"g", v.g}, {"s", v.s}, {"b", v.b}};
    for (const auto& [node, dc] : sources)
        deck += "V" + node + " " + node + " 0 DC " + std::to_string(dc) + (node == ac_source ? " AC 1" : "") + "\n";
    return deck + "M1 d g s b m" + element + "\n.model m " + type + "(LEVEL=3 " + card + ")\n.options temp=" +
           std::to_string(temperature);
}

// The currents of Vd, Vg, Vs and Vb over omega for 1 V of AC at one of them
std::vector<Real> capacitive_currents(const std::string& deck) {
    auto parsed = parse(deck);
    constexpr Real hz = 1e6;
    parsed.config.ac.sweep_type = SimulationConfig::AC::SweepType::LIN;
    parsed.config.ac.start_freq = parsed.config.ac.stop_freq = hz;
    parsed.config.ac.num_points = 1;
    solvers::ACSolver solver(*parsed.circuit, parsed.config);
    const auto result = solver.solve();
    EXPECT_EQ(result.status, ConvergenceStatus::SUCCESS);
    const auto& x = result.frequency_points.at(0).solution;
    std::vector<Real> out;
    for (std::size_t i = x.size() - 4; i < x.size(); ++i) out.push_back(x[i].imag() / (2.0 * std::numbers::pi * hz));
    return out;
}

}  // namespace

// IS or, when JS, AD and AS are all given, JS times each area; the
// saturation currents follow the temperature; GMIN lies in each junction.
TEST(Level3Junctions, CurrentsFollowNgspice) {
    struct Reference {
        int temperature;
        const char* card;
        bool areas;
        double vb, id, is;  // currents of Vd and Vs, with VD = 0.1 V, VG = VS = 0
    };
    const Reference references[] = {
        {-40, "IS=1e-13", false, .45, 7.1006579e-12, 9.7982763e-10},
        {-40, "JS=1e-3 IS=1e-10", true, .45, 7.1006579e-12, 1.9592053e-09},
        {27, "IS=1e-13", false, .45, 7.5301955e-08, 3.5965983e-06},
        {27, "IS=1e-13", false, -2, -2.1999997e-12, -2.0999997e-12},
        {27, "JS=1e-3 IS=1e-10", true, .45, 7.5301955e-08, 7.1931962e-06},
        {27, "JS=1e-3 IS=1e-10", true, -2, -2.1999997e-12, -2.1999994e-12},
        {125, "IS=1e-13", false, .45, 2.5442086e-04, 4.6921001e-03},
        {125, "JS=1e-3 IS=1e-10", true, .45, 2.5442086e-04, 9.3842001e-03},
        {125, "JS=1e-3 IS=1e-10", true, -2, -9.4485529e-09, -1.8894888e-08},
    };
    for (const auto& r : references) {
        for (const int sign : {1, -1}) {
            const auto deck = device(sign > 0 ? "NMOS" : "PMOS",
                                     (sign > 0 ? "VTO=0.7 " : "VTO=-0.7 ") + kChannel + r.card,
                                     kSize + (r.areas ? kAreas : ""),
                                     {.1 * sign, 0, 0, r.vb * sign}, r.temperature);
            const auto parsed = parse(deck);
            solvers::DCSolver solver(*parsed.circuit, parsed.config);
            DenseVector x;
            SolverStats stats;
            ASSERT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS) << deck;
            // The fixed 1e-12 S between the other terminals carries 2e-13 A
            EXPECT_NEAR(sign * *solver.get_branch_current("Vd"), r.id, 1e-4 * std::abs(r.id) + 3e-13) << deck;
            EXPECT_NEAR(sign * *solver.get_branch_current("Vs"), r.is, 1e-4 * std::abs(r.is) + 3e-13) << deck;
        }
    }
}

// Gate-source, gate-drain and gate-bulk from TOX, and bulk-drain and
// bulk-source from the card's CBD, CBS, CJ and CJSW
TEST(Level3Capacitances, FollowNgspice) {
    const std::string junctions = "CJ=1e-4 CJSW=1e-9 MJ=.4 PB=.7";
    const std::string absolute = "CBD=30f CBS=0 CJ=1e-4 CJSW=1e-9 FC=.3";
    struct Reference {
        std::string card;
        int sign, temperature;
        Bias v;
        double gs, gd, gb, bd, bs;
    };
    const Reference references[] = {
        {junctions, 1, 27, {3, 2, 0, -1}, 9.2083835e-15, 0, 0, 2.6006564e-14, 5.8794404e-14},
        {junctions, 1, 27, {.5, 3, 0, 0}, 7.5234235e-15, 6.1930493e-15, 0, 4.1542676e-14, 8.0000000e-14},
        {junctions, 1, 27, {-1, 1.5, 0, -2}, 3.7029593e-15, 8.7348086e-15, 0, 3.6858841e-14, 5.0086473e-14},
        {junctions, 1, 27, {1, .5, 0, 0}, 3.0694612e-15, 0, 4.6041917e-15, 3.6858841e-14, 8.0000000e-14},
        {junctions, 1, 27, {1, 2, 0, .4}, 9.0864237e-15, 1.9975231e-15, 0, 4.0415866e-14, 1.0687452e-13},
        {junctions, 1, 27, {0, -1, 0, 0}, 0, 0, 1.3812575e-14, 5.0000000e-14, 8.0000000e-14},
        {junctions, 1, 125, {.5, 3, 0, 0}, 7.4985444e-15, 6.2261180e-15, 0, 4.3768402e-14, 8.8777801e-14},
        {junctions, 1, 125, {-1, 1.5, 0, -2}, 4.1481904e-15, 8.5920885e-15, 0, 3.8105280e-14, 5.0965231e-14},
        {junctions, 1, 125, {1, .5, 0, 0}, 8.2350596e-15, 0, 7.2999293e-16, 3.8105280e-14, 8.8777801e-14},
        // An explicit CBS=0 takes the place of CJ AS; the sidewalls stay
        {absolute, 1, 27, {0, 2, 0, .5}, 6.9062876e-15, 6.9062876e-15, 0, 9.6071247e-14, 7.7835714e-14},
        {junctions, -1, 27, {-.5, -3, 0, 1}, 7.5619707e-15, 6.1409616e-15, 0, 3.3737275e-14, 5.8794404e-14},
    };
    for (const auto& r : references) {
        const std::string type = r.sign > 0 ? "NMOS" : "PMOS";
        const std::string card = (r.sign > 0 ? "VTO=0.7 " : "VTO=-0.7 ") + kChannel + r.card;
        const auto from_gate = capacitive_currents(device(type, card, kSize + kAreas, r.v, r.temperature, "g"));
        const auto from_bulk = capacitive_currents(device(type, card, kSize + kAreas, r.v, r.temperature, "b"));
        const Real tolerance = 1e-5 * r.bs;
        const std::string where = type + " " + r.card + " VD=" + std::to_string(r.v.d) + " VG=" +
                                  std::to_string(r.v.g) + " T=" + std::to_string(r.temperature);
        EXPECT_NEAR(from_gate[0], r.gd, tolerance) << where;
        EXPECT_NEAR(from_gate[2], r.gs, tolerance) << where;
        EXPECT_NEAR(from_gate[3], r.gb, tolerance) << where;
        EXPECT_NEAR(from_bulk[0], r.bd, tolerance) << where;
        EXPECT_NEAR(from_bulk[1], r.gb, tolerance) << where;
        EXPECT_NEAR(from_bulk[2], r.bs, tolerance) << where;
    }
}

// With the other terminals at ground the gate's capacitance is Cox W L
// outside Von - PHI < VGS < Von, and falls linearly to half of it at the
// middle of this range and rises again. Its integral there is 3/4 Cox W L
// PHI, so 10 uA for 2.5 ns moves the gate from -1 V, below this range, to
// 2.5e-14 C / (Cox W L) + PHI/4 above that, past Von = 0.7 V.
TEST(Level3Capacitances, TheGateTakesTheMeyerChargeInTheTransient) {
    constexpr Real tox = 5e-8, area = 20e-12;
    const Real oxide = 3.9 * 8.8541878128e-12 / tox * area;
    const Real expected = -1.0 + 2.5e-14 / oxide + .6 / 4.0;
    ASSERT_GT(expected, .7);
    for (const char* options : {"METHOD=euler", "METHOD=trap", "METHOD=gear", "METHOD=gear3", "METHOD=ndf2",
                                "METHOD=tr-bdf2", "METHOD=trap ADAPTIVE_STEP=1", "METHOD=tr-bdf2 ADAPTIVE_STEP=1"}) {
        const auto parsed = parse("I1 0 g 10u\n.ic V(g)=-1\nM1 0 g 0 0 m" + kSize +
                                  "\n.model m NMOS(LEVEL=3 VTO=0.7 " + kChannel + ")\n.options " + options +
                                  "\n.tran 1p 2.5n UIC");
        solvers::TransientSolver solver(*parsed.circuit, parsed.config);
        const auto result = solver.solve(0.0, 2.5e-9, 1e-12);
        ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS) << options;
        EXPECT_NEAR(result.timepoints.back().node_voltages.at(parsed.circuit->get_node_id("g") - 1), expected, 1e-4) << options;
    }
}

// A step given up leaves no trace: the stamps after restore_state are those
// before the trial. One device has its gate alone at node 1 and shows the
// gate's charge, the other its bulk and shows the junctions' charge.
TEST(Level3Capacitances, AStepGivenUpRestoresTheCharges) {
    devices::MOSFETLevel3Params p;
    p.vto = 0.7;
    p.cbd = 2e-14;
    p.cjsw = 1e-9;
    p.ps = 60e-6;
    const Real dt = 1e-10;
    auto check = [&](devices::MOSFET_Level3_N device, const char* what) {
        auto stamp = [&](Real v) {
            MNASystem mna;
            mna.resize(1, 0);
            device.stamp_transient(mna, {v}, dt, IntegrationMethod::TRAPEZOIDAL);
            return mna.b[0];
        };
        // accept_solution receives node k at element k
        auto accept = [&](Real v) { device.accept_solution({0.0, v}); };
        accept(-.3);
        stamp(.1);
        accept(.1);
        device.save_state();
        const Real before = stamp(.3), charge = device.get_charge();
        accept(.3);
        EXPECT_GT(std::abs(stamp(.35) - before), 1e-9) << what;
        EXPECT_GT(std::abs(device.get_charge() - charge), 1e-16) << what;
        device.restore_state();
        EXPECT_EQ(device.get_charge(), charge) << what;
        EXPECT_EQ(stamp(.3), before) << what;
    };
    check(devices::MOSFET_Level3_N(1, "M1", 0, 1, 0, 0, p), "gate");
    check(devices::MOSFET_Level3_N(2, "M2", 0, 0, 0, 1, p), "bulk");
}

// Five CMOS stages at 5 V with both polarities, the gate and the junction
// capacitances: ngspice-47 oscillates with 5.8394 ns (trapezoidal and gear,
// 10 ps).
TEST(Level3Capacitances, ARingOscillatorHasNgspicesPeriod) {
    std::string deck = "Vdd vdd 0 5\n.ic V(n0)=0\n";
    const std::string card = kChannel + "CJ=1e-4 CJSW=1e-9 MJ=.4 PB=.7 CGSO=1e-10 CGDO=1e-10)\n";
    deck += ".model n NMOS(LEVEL=3 VTO=.7 " + card + ".model p PMOS(LEVEL=3 VTO=-.7 " + card;
    for (int i = 0; i < 5; ++i) {
        const std::string k = std::to_string(i), in = "n" + k, out = "n" + std::to_string((i + 1) % 5);
        deck += "MN" + k + " " + out + " " + in + " 0 0 n W=4u L=2u AD=20p AS=20p PD=18u PS=18u\n";
        deck += "MP" + k + " " + out + " " + in + " vdd vdd p W=10u L=2u AD=50p AS=50p PD=30u PS=30u\n";
    }
    for (const char* options : {"METHOD=trap", "METHOD=gear", "METHOD=tr-bdf2", "METHOD=trap ADAPTIVE_STEP=1"}) {
        const auto parsed = parse(deck + ".options reltol=1e-4 " + options + "\n.tran 10p 40n");
        solvers::TransientSolver solver(*parsed.circuit, parsed.config);
        const auto result = solver.solve(0.0, 40e-9, 1e-11);
        ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS) << options;
        const auto node = parsed.circuit->get_node_id("n0") - 1;
        std::vector<Real> rising;
        for (std::size_t i = 1; i < result.timepoints.size(); ++i) {
            const auto &a = result.timepoints[i - 1], &b = result.timepoints[i];
            const Real va = a.node_voltages.at(node), vb = b.node_voltages.at(node);
            if (a.time > 1e-8 && va < 2.5 && vb >= 2.5)
                rising.push_back(a.time + (2.5 - va) / (vb - va) * (b.time - a.time));
        }
        ASSERT_GE(rising.size(), 4u) << options;
        const Real period = (rising.back() - rising.front()) / static_cast<Real>(rising.size() - 1);
        EXPECT_NEAR(period, 5.8394e-9, 5e-12) << options;
    }
}
