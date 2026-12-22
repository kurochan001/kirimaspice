// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The gate capacitances that TOX gives the level 1 MOSFET, in AC and in the
// transient, against ngspice-47 (run 2026-12-23) and against the charge of
// the Meyer capacitances by hand.

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>
#include <string>
#include <vector>

#include "kirimaspice/devices/mosfet_level1.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/ac_solver.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"

using namespace kirimaspice;

namespace {

const std::string kChannel = "KP=2e-5 GAMMA=0.5 PHI=0.6 LAMBDA=0.02 ";
const std::string kOverlaps = "CGSO=1e-10 CGDO=2e-10 CGBO=3e-10 ";

parser::NetlistParseResult parse(const std::string& deck) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string("level 1\n" + deck + "\n.end\n");
    EXPECT_TRUE(parsed.circuit);
    parsed.circuit->set_simulation_config(&parsed.config);
    return parsed;
}

DenseVector ac_solution(parser::NetlistParseResult& parsed, Real hz) {
    parsed.config.ac.sweep_type = SimulationConfig::AC::SweepType::LIN;
    parsed.config.ac.start_freq = parsed.config.ac.stop_freq = hz;
    parsed.config.ac.num_points = 1;
    solvers::ACSolver solver(*parsed.circuit, parsed.config);
    const auto result = solver.solve();
    EXPECT_EQ(result.status, ConvergenceStatus::SUCCESS);
    DenseVector parts;  // real and imaginary part of each unknown
    for (const auto& x : result.frequency_points.at(0).solution) {
        parts.push_back(x.real());
        parts.push_back(x.imag());
    }
    return parts;
}

struct Bias {
    double d, g, s, b;
};

// Gate-source, gate-drain and gate-bulk, from the currents of Vd, Vg, Vs and
// Vb with 1 V of AC at the gate
std::vector<Real> gate_capacitances(int sign, const std::string& card, const std::string& multiplier, const Bias& v,
                                    int temperature) {
    std::string deck;
    const std::pair<std::string, double> sources[] = {{"d", v.d}, {"g", v.g}, {"s", v.s}, {"b", v.b}};
    for (const auto& [node, dc] : sources)
        deck += "V" + node + " " + node + " 0 DC " + std::to_string(dc) + (node == "g" ? " AC 1" : "") + "\n";
    deck += "M1 d g s b m W=10u L=2u" + multiplier + "\n.model m " + (sign > 0 ? "NMOS" : "PMOS") + "(LEVEL=1 VTO=" +
            (sign > 0 ? "0.7 " : "-0.7 ") + card + ")\n.options temp=" + std::to_string(temperature);
    auto parsed = parse(deck);
    constexpr Real hz = 1e6;
    const auto x = ac_solution(parsed, hz);
    const auto current = [&](std::size_t from_end) {
        return x[x.size() - 2 * from_end + 1] / (2.0 * std::numbers::pi * hz);
    };
    return {current(2), current(4), current(1)};
}

}  // namespace

// Both polarities and modes, every region, the body effect, the temperature
// and the multiplier M, with the overlaps on top
TEST(Level1GateCapacitance, FollowsNgspice) {
    struct Reference {
        int sign, temperature;
        Bias v;
        const char* multiplier;
        double gs, gd, gb;
    };
    const Reference references[] = {
        {1, 27, {3, 2, 0, -1}, "", 1.0208383e-14, 2.0000000e-15, 6.0000000e-16},      // saturation
        {1, 27, {.5, 3, 0, 0}, "", 8.4335374e-15, 8.3105638e-15, 6.0000000e-16},      // linear region
        {1, 27, {0, 2, 0, 0}, "", 7.9062876e-15, 8.9062876e-15, 6.0000000e-16},       // VDS = 0
        {1, 27, {-1, 1.5, 0, -2}, "", 5.2066460e-15, 1.0571459e-14, 6.0000000e-16},   // reverse mode
        {1, 27, {1, .5, 0, 0}, "", 4.0694612e-15, 2.0000000e-15, 5.2041917e-15},      // depletion
        {1, 27, {1, -1, 0, 0}, "", 1.0000000e-15, 2.0000000e-15, 1.4412575e-14},      // accumulation
        {1, 27, {1, 2, 0, .3}, "", 9.7576648e-15, 5.6237826e-15, 6.0000000e-16},      // forward body
        {1, 125, {.5, 3, 0, 0}, "", 8.3934689e-15, 8.3612530e-15, 6.0000000e-16},
        {1, 125, {1, .5, 0, 0}, "", 9.2350596e-15, 2.0000000e-15, 1.3299929e-15},
        {1, -40, {1, .5, 0, 0}, "", 2.5657502e-15, 2.0000000e-15, 6.3319749e-15},
        {-1, 27, {-.5, -3, 0, 1}, "", 8.4998731e-15, 8.2243626e-15, 6.0000000e-16},
        {-1, 125, {-1, -.5, 0, 0}, "", 1.0208383e-14, 2.0000000e-15, 6.0000000e-16},
        {1, 27, {.5, 3, 0, 0}, " M=3", 2.5300612e-14, 2.4931691e-14, 1.8000000e-15},
    };
    for (const auto& r : references) {
        const auto c = gate_capacitances(r.sign, kChannel + kOverlaps + "TOX=5e-8", r.multiplier, r.v, r.temperature);
        const std::string where = "VD=" + std::to_string(r.v.d) + " VG=" + std::to_string(r.v.g) +
                                  " T=" + std::to_string(r.temperature) + r.multiplier;
        const Real tolerance = 1e-5 * (r.gs + r.gd + r.gb);
        EXPECT_NEAR(c[0], r.gs, tolerance) << where;
        EXPECT_NEAR(c[1], r.gd, tolerance) << where;
        EXPECT_NEAR(c[2], r.gb, tolerance) << where;
    }
}

// A card without TOX has the overlaps only, as in ngspice-47
TEST(Level1GateCapacitance, NoneWithoutTox) {
    for (const Bias& v : {Bias{3, 2, 0, -1}, Bias{.5, 3, 0, 0}, Bias{1, -1, 0, 0}}) {
        const auto c = gate_capacitances(1, kChannel + kOverlaps, "", v, 27);
        EXPECT_NEAR(c[0], 1e-15, 1e-21);
        EXPECT_NEAR(c[1], 2e-15, 1e-21);
        EXPECT_NEAR(c[2], 6e-16, 1e-21);
    }
    devices::MOSFET_Level1<devices::Polarity::N> device(1, "M1", 1, 2, 0);
    EXPECT_FALSE(device.is_dynamic());
    device.set_oxide_thickness(5e-8);
    EXPECT_TRUE(device.is_dynamic());
}

// The gate of a saturated device behind 1 kohm at 1 GHz: 2/3 Cox W L. The
// same value from ngspice-45.2 (run 2026-11-29) and ngspice-47.
TEST(Level1GateCapacitance, LowPassOfAGateResistor) {
    auto parsed = parse(
        "Vin in 0 DC 2 AC 1\nVd d 0 3\nR1 in gi 1k\nM1 d gi 0 0 m W=10u L=1u\n"
        ".model m NMOS(LEVEL=1 VTO=1 KP=50u TOX=20n)");
    const auto x = ac_solution(parsed, 1e9);
    const auto node = parsed.circuit->get_node_id("gi") - 1;
    EXPECT_NEAR(x.at(2 * node), 0.994796676, 1e-6);
    EXPECT_NEAR(x.at(2 * node + 1), -0.071946157, 1e-6);
}

// With the other terminals at ground the gate's capacitance is Cox W L
// outside VTO - PHI < VGS < VTO, and 3/4 of it on average inside. 10 uA for
// 2.5 ns moves the gate from -1 V, below this range, to 2.5e-14 C /
// (Cox W L) + PHI/4 above that, past VTO = 0.7 V.
TEST(Level1GateCapacitance, TheGateTakesTheMeyerChargeInTheTransient) {
    const Real oxide = 3.9 * 8.8541878128e-12 / 5e-8 * 20e-12;
    const Real expected = -1.0 + 2.5e-14 / oxide + .6 / 4.0;
    ASSERT_GT(expected, .7);
    for (const char* options : {"METHOD=euler", "METHOD=trap", "METHOD=gear", "METHOD=gear3", "METHOD=ndf2",
                                "METHOD=tr-bdf2", "METHOD=trap ADAPTIVE_STEP=1", "METHOD=tr-bdf2 ADAPTIVE_STEP=1"}) {
        const auto parsed = parse("I1 0 g 10u\n.ic V(g)=-1\nM1 0 g 0 0 m W=10u L=2u\n.model m NMOS(LEVEL=1 VTO=0.7 " +
                                  kChannel + "TOX=5e-8)\n.options " + options + "\n.tran 1p 2.5n UIC");
        solvers::TransientSolver solver(*parsed.circuit, parsed.config);
        const auto result = solver.solve(0.0, 2.5e-9, 1e-12);
        ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS) << options;
        EXPECT_NEAR(result.timepoints.back().node_voltages.at(parsed.circuit->get_node_id("g") - 1), expected, 1e-4)
            << options;
    }
}

// A step given up leaves no trace: the stamps after restore_state are those
// before the trial, and reset_state gives a new device's.
TEST(Level1GateCapacitance, AStepGivenUpRestoresTheCharges) {
    devices::MOSFET_Level1<devices::Polarity::N> device(1, "M1", 0, 1, 0);
    device.set_oxide_thickness(5e-8);
    const auto stamp = [&](Real v) {
        MNASystem mna;
        mna.resize(1, 0);
        device.stamp_transient(mna, {v}, 1e-10, IntegrationMethod::TRAPEZOIDAL);
        return mna.b[0];
    };
    // accept_solution receives node k at element k
    const auto accept = [&](Real v) { device.accept_solution({0.0, v}); };
    const Real fresh = stamp(.1);
    accept(-.3);
    stamp(.1);
    accept(.1);
    device.save_state();
    const Real before = stamp(.3), charge = device.get_charge();
    accept(.3);
    EXPECT_GT(std::abs(stamp(.35) - before), 1e-9);
    EXPECT_GT(std::abs(device.get_charge() - charge), 1e-16);
    device.restore_state();
    EXPECT_EQ(device.get_charge(), charge);
    EXPECT_EQ(stamp(.3), before);
    device.reset_state();
    EXPECT_EQ(device.get_charge(), 0.0);
    EXPECT_EQ(stamp(.1), fresh);
}

// Five CMOS stages at 5 V with both polarities, the gate and the junction
// capacitances: ngspice-47 oscillates with 4.5195 ns (trapezoidal, 2 ps;
// 4.5201 ns with gear at 10 ps).
TEST(Level1GateCapacitance, ARingOscillatorHasNgspicesPeriod) {
    std::string deck = "Vdd vdd 0 5\n.ic V(n0)=0\n";
    const std::string card = kChannel + "TOX=5e-8 CJ=1e-4 CJSW=1e-9 MJ=.4 PB=.7 CGSO=1e-10 CGDO=1e-10)\n";
    deck += ".model n NMOS(LEVEL=1 VTO=.7 " + card + ".model p PMOS(LEVEL=1 VTO=-.7 " + card;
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
        EXPECT_NEAR(period, 4.5195e-9, 5e-12) << options;
    }
}
