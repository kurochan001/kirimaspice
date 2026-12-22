// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The level 3 MOSFET is SPICE's level 3, written from its published
// equations (A. Vladimirescu and S. Liu, UCB/ERL M80/7, 1980). Its drain
// current against reference runs of ngspice-47 (`show m1 : id`, six digits,
// M1 d g 0 b m W=10u L=2u), and its channel-length modulation and NSUB
// defaults against those equations.
//
// The reference cards set KAPPA = 0 or give no NSUB: ngspice-47 smooths the
// channel-length modulation around VDSAT, which the published equations do
// not (KNOWN_ISSUES), and they give PHI, as ngspice-47 computes it from NSUB
// with another intrinsic density.

#include <gtest/gtest.h>

#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <sstream>
#include <string>

#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/spdlog.h>

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/devices/mosfet_level3.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/ac_solver.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/solvers/noise_solver.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"

using namespace kirimaspice;
using namespace kirimaspice::devices;

namespace {

struct Reference {
    const char* type;
    const char* card;
    Real vg, vd, vb, id;
};

// ngspice-47
const Reference kReference[] = {
    {"nmos", "vto=0.7 kp=2e-5 theta=0.1 kappa=0", 3, 0.5, 0, 8.33333e-05},
    {"nmos", "vto=0.7 kp=2e-5 theta=0.1 kappa=0", 3, 4, 0, 0.000215041},
    {"nmos", "vto=0.7 kp=2e-5 theta=0.1 kappa=0", 2, 1, -2, 7.07965e-05},
    {"nmos", "vto=0.7 kp=2e-5 theta=0.1 kappa=0", 3, -1, -1, -0.000210526},
    {"nmos", "vto=0.7 nsub=1e16 tox=2e-8 phi=0.694857 gamma=0.333698 kappa=0 xj=3e-7 ld=1e-7 "
             "vmax=1e5 theta=0.05 eta=0.5 delta=0.5", 3, 0.5, 0, 0.000465177},
    {"nmos", "vto=0.7 nsub=1e16 tox=2e-8 phi=0.694857 gamma=0.333698 kappa=0 xj=3e-7 ld=1e-7 "
             "vmax=1e5 theta=0.05 eta=0.5 delta=0.5", 3, 4, 0, 0.000896165},
    {"nmos", "vto=0.7 nsub=1e16 tox=2e-8 phi=0.694857 gamma=0.333698 kappa=0 xj=3e-7 ld=1e-7 "
             "vmax=1e5 theta=0.05 eta=0.5 delta=0.5", 2, 1, -2, 0.000263233},
    {"nmos", "vto=0.7 nsub=1e16 tox=2e-8 phi=0.694857 gamma=0.333698 kappa=0 xj=3e-7 ld=1e-7 "
             "vmax=1e5 theta=0.05 eta=0.5 delta=0.5", 1.2, 0.1, -3, 1.11741e-05},
    {"nmos", "vto=0.7 nsub=1e16 tox=2e-8 phi=0.694857 gamma=0.333698 kappa=0 xj=3e-7 ld=1e-7 "
             "vmax=1e5 theta=0.05 eta=0.5 delta=0.5", 2, 0.5, 0.3, 0.000258806},
    {"nmos", "vto=0.7 tox=2e-8 phi=0.694857 gamma=0.333698 kappa=0 nfs=1e11", 0.7, 1, 0,
     9.68614e-08},
    {"nmos", "vto=0.7 tox=2e-8 phi=0.694857 gamma=0.333698 kappa=0 nfs=1e11", 1, 1, 0,
     2.11882e-05},
    {"nmos", "vto=0.7 tox=2e-8 phi=0.694857 gamma=0.333698 kappa=0 nfs=1e11", 2, 0.5, 0,
     0.000265455},
    {"pmos", "vto=-0.7 nsub=1e16 tox=2e-8 phi=0.694857 gamma=0.333698 kappa=0 xj=3e-7 ld=1e-7 "
             "vmax=1e5 theta=0.05 eta=0.5 delta=0.5 uo=250", -3, -0.5, 0, 0.0002097},
    {"pmos", "vto=-0.7 nsub=1e16 tox=2e-8 phi=0.694857 gamma=0.333698 kappa=0 xj=3e-7 ld=1e-7 "
             "vmax=1e5 theta=0.05 eta=0.5 delta=0.5 uo=250", -3, -4, 0, 0.000477684},
    {"pmos", "vto=-0.7 nsub=1e16 tox=2e-8 phi=0.694857 gamma=0.333698 kappa=0 xj=3e-7 ld=1e-7 "
             "vmax=1e5 theta=0.05 eta=0.5 delta=0.5 uo=250", -2, -1, 2, 0.000127541},
    // VTO from NSUB, TPG and NSS
    {"nmos", "nsub=1e16 tox=2e-8 kappa=0 tpg=-1 nss=1e11 phi=0.694857", 2, 0.5, 0, 0.000164362},
    {"nmos", "nsub=1e16 tox=2e-8 kappa=0 tpg=-1 nss=1e11 phi=0.694857", 2, 0.5, -2, 9.77203e-05},
    {"pmos", "nsub=1e16 tox=2e-8 kappa=0 tpg=-1 nss=1e11 phi=0.694857", -2, -0.5, 0, 0.000116297},
    {"pmos", "nsub=1e16 tox=2e-8 kappa=0 tpg=-1 nss=1e11 phi=0.694857", -2, -0.5, 2, 5.08965e-05},
    {"nmos", "nsub=1e16 tox=2e-8 kappa=0 tpg=0 phi=0.694857", 2, 0.5, 0, 0.000442071},
};

}  // namespace

// The current from drain to source (for PMOS from source to drain, as
// ngspice reports it), including reverse mode (VD below VS, VB at VD) and
// weak inversion with NFS.
TEST(Level3AgainstNgspice, DrainCurrent) {
    for (const auto& r : kReference) {
        char netlist[512];
        std::snprintf(netlist, sizeof netlist,
                      "level3\nVD d 0 DC %g\nVG g 0 DC %g\nVB b 0 DC %g\n"
                      "M1 d g 0 b m W=10u L=2u\n.model m %s level=3 %s\n.end\n",
                      r.vd, r.vg, r.vb, r.type, r.card);
        parser::NetlistParser parser;
        auto parsed = parser.parse_string(netlist);
        ASSERT_NE(parsed.circuit, nullptr);
        solvers::DCSolver solver(*parsed.circuit, parsed.config);
        DenseVector solution;
        SolverStats stats;
        ASSERT_EQ(solver.solve(solution, stats), ConvergenceStatus::SUCCESS) << netlist;
        const Real i_vd = solver.get_branch_current("VD").value();
        const Real id = (std::string(r.type) == "nmos") ? -i_vd : i_vd;
        EXPECT_NEAR(id, r.id, 2e-5 * std::abs(r.id)) << netlist;
    }
}

// Channel-length modulation with and without VMAX. ngspice-47 computes the
// published equations with `.options badmos3` (run 2026-12-23); without it,
// it multiplies the field at VDSAT by KAPPA and smooths the start of the
// modulation (KNOWN_ISSUES).
TEST(Level3AgainstNgspice, ChannelLengthModulationWithAndWithoutVmax) {
    struct {
        Real kappa, vmax, vd, id;
    } const references[] = {
        {0.2, 0, 2.5, 5.0089983e-04},   {0.2, 0, 10, 6.1099962e-04},
        {0.2, 1e5, 2.5, 3.1056159e-04}, {0.2, 1e5, 10, 3.4515951e-04},
        {0.5, 0, 5, 6.0568029e-04},     {0.5, 1e5, 2.5, 3.1854933e-04},
        {0.5, 1e5, 5, 3.4663201e-04},   {0.5, 1e5, 10, 3.9798134e-04},
        {2, 0, 10, 1.3591524e-03},      {2, 1e5, 2.5, 3.5391382e-04},
        {2, 1e5, 10, 7.1514142e-04},
    };
    for (const auto& r : references) {
        MOSFETLevel3Params p;
        p.w = 10e-6;
        p.l = 2e-6;
        p.vto = 0.7;
        p.tox = 5e-8;
        p.gamma = 0.5;
        p.phi = 0.6;
        p.nsub = 1e16;
        p.uo = 600;
        p.kappa = r.kappa;
        p.vmax = r.vmax;
        const MOSFET_Level3_N device(1, "M1", 1, 2, 0, 0, p);
        EXPECT_NEAR(device.get_drain_current(3, r.vd, 0) / r.id, 1.0, 1e-5)
            << "KAPPA=" << r.kappa << " VMAX=" << r.vmax << " VDS=" << r.vd;
    }
}

// Above VDSAT the channel shortens by dL = Xd sqrt(KAPPA (VDS - VDSAT)),
// Xd = sqrt(2 epsSi / (q NSUB)), and the current is the one at VDSAT divided
// by 1 - dL / Leff; at and below VDSAT there is no such term.
TEST(Level3Equations, ChannelLengthModulationAboveVdsat) {
    MOSFETLevel3Params p;
    p.vto = 0.7;
    p.nsub = 1e16;
    p.phi = 0.7;
    p.gamma = 0.0;
    p.tox = 2e-8;
    p.kappa = 0.2;
    p.theta = 0.0;
    p.vmax = 0.0;
    p.w = 10e-6;
    p.l = 2e-6;
    MOSFET_Level3_N with_clm(1, "M1", 1, 2, 0, 0, p);
    p.kappa = 0.0;
    MOSFET_Level3_N without(2, "M2", 1, 2, 0, 0, p);

    const Real vgs = 3.0, vdsat = vgs - 0.7;  // no body factor: Vdsat = Vov
    const Real xd = std::sqrt(2.0 * MOSFET_Level3_N::eps_si /
                              (MOSFET_Level3_N::q_electron * 1e16 * 1e6));
    for (Real vds : {2.5, 4.0, 10.0}) {
        const Real dl = xd * std::sqrt(0.2 * (vds - vdsat));
        const Real expected = without.get_drain_current(vgs, vdsat, 0.0) / (1.0 - dl / 2e-6);
        EXPECT_NEAR(with_clm.get_drain_current(vgs, vds, 0.0), expected, 1e-12 * expected)
            << "VDS=" << vds;
    }
    for (Real vds : {0.5, vdsat}) {
        EXPECT_DOUBLE_EQ(with_clm.get_drain_current(vgs, vds, 0.0),
                         without.get_drain_current(vgs, vds, 0.0))
            << "VDS=" << vds;
    }
}

// A card without PHI and GAMMA takes PHI = 2 Vt ln(NSUB / ni), ni = 1.45e10
// cm^-3, and GAMMA = sqrt(2 q epsSi NSUB) / Cox, which set the body effect:
// Vth(VBS) - VTO = GAMMA (sqrt(PHI - VBS) - sqrt(PHI)).
TEST(Level3Equations, PhiAndGammaFollowNsub) {
    MOSFETLevel3Params p;
    p.vto = 0.7;
    p.nsub = 1e16;
    p.tox = 2e-8;
    p.phi_given = false;
    p.gamma_given = false;
    p.w = 10e-6;
    p.l = 2e-6;
    MOSFET_Level3_N m(1, "M1", 1, 2, 0, 0, p);
    const Real vt = MOSFET_Level3_N::k_boltzmann * p.tnom / MOSFET_Level3_N::q_electron;
    const Real phi = 2.0 * vt * std::log(1e16 / 1.45e10);
    const Real cox = MOSFET_Level3_N::eps_ox / 2e-8;
    const Real gamma =
        std::sqrt(2.0 * MOSFET_Level3_N::q_electron * MOSFET_Level3_N::eps_si * 1e22) / cox;
    EXPECT_NEAR(m.get_threshold_voltage(0.0), 0.7, 1e-12);
    EXPECT_NEAR(m.get_threshold_voltage(-2.0) - 0.7,
                gamma * (std::sqrt(phi + 2.0) - std::sqrt(phi)), 1e-12);
}

// RD and RS of a level-3 card are resistors in series with the drain and the
// source: when positive, the channel sits between the internal nodes
// <name>#drain and <name>#source, with the resistors <name>#rd and <name>#rs
// from the terminals to them (CircuitGraph::series_resistor_node, as RC and
// RE of a bipolar transistor). Before, the card took the two names without a
// word and left them out.

namespace {

std::map<std::string, Real> operating_point(const std::string& netlist) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string(netlist);
    parsed.circuit->expand_all_subcircuits();
    solvers::DCSolver solver(*parsed.circuit, parsed.config);
    DenseVector x;
    SolverStats stats;
    EXPECT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS) << netlist;
    std::map<std::string, Real> point;
    for (std::uint32_t i = 0; i < x.size(); ++i) {
        point[parsed.circuit->unknown_name(i)] = x[i];
    }
    return point;
}

}  // namespace

// ngspice-45.2 (run 2026-11-29), W=10u L=2u, VTO=0.7 KP=5e-5 (PMOS: W=20u,
// VTO=-0.7 KP=2e-5):
//   0.5 V on the drain, 5 V on the gate (the linear region, where RD shows):
//     i(vd) = -5.0625000e-04 A without them, -4.6208502e-04 with RD=100,
//     -4.4053803e-04 with RD=100 RS=50
//   5 V through 1 kohm to the drain, 3 V on the gate, 10 ohm under the source,
//     RD=100 RS=50: v(d) = 4.36062449 V, v(s) = 6.39375505e-03 V
//   the PMOS with its source on 5 V, 2 V on the gate, 1 kohm under the drain,
//     RD=100 RS=50: v(d) = 0.517171917 V
//   -1 V on the drain and on the bulk, 3 V on the gate, RD=100 RS=50:
//     i(vd) = 6.30256375e-04 A (7.0000000e-04 A without them)
TEST(Level3SeriesResistance, RdAndRsAgainstNgspice) {
    const std::string n = ".model mm NMOS LEVEL=3 VTO=0.7 KP=5e-5 ";
    const std::string triode = "t\nVD d 0 0.5\nVG g 0 5\nM1 d g 0 0 mm W=10u L=2u\n";
    EXPECT_NEAR(operating_point(triode + n + "\n.end\n").at("I(VD)"), -5.0625000e-04, 1e-9);
    EXPECT_NEAR(operating_point(triode + n + "RD=100\n.end\n").at("I(VD)"), -4.6208502e-04,
                2e-5 * 4.6e-4);
    EXPECT_NEAR(operating_point(triode + n + "RD=100 RS=50\n.end\n").at("I(VD)"), -4.4053803e-04,
                2e-5 * 4.4e-4);

    const auto loaded = operating_point(
        "t\nVDD vdd 0 5\nVG g 0 3\nRL vdd d 1k\nM1 d g s 0 mm W=10u "
        "L=2u\nRX s 0 10\n" +
        n + "RD=100 RS=50\n.end\n");
    EXPECT_NEAR(loaded.at("V(d)"), 4.36062449, 2e-5 * 4.4);
    EXPECT_NEAR(loaded.at("V(s)"), 6.39375505e-03, 2e-5 * 6.4e-3);
    // The drops across RD and RS, by the supply's current
    const Real id = -loaded.at("I(VDD)");
    EXPECT_NEAR(loaded.at("V(d)") - loaded.at("V(m1#drain)"), 100.0 * id, 1e-9);
    EXPECT_NEAR(loaded.at("V(m1#source)") - loaded.at("V(s)"), 50.0 * id, 1e-9);

    const auto pmos = operating_point(
        "t\nVDD vdd 0 5\nVG g 0 2\nRL d 0 1k\nM1 d g vdd vdd mp W=20u L=2u\n"
        ".model mp PMOS LEVEL=3 VTO=-0.7 KP=2e-5 RD=100 RS=50\n.end\n");
    EXPECT_NEAR(pmos.at("V(d)"), 0.517171917, 2e-5 * 0.52);

    const auto reversed =
        operating_point("t\nVD d 0 -1\nVG g 0 3\nVB b 0 -1\nM1 d g 0 b mm W=10u L=2u\n" + n +
                        "RD=100 RS=50\n.end\n");
    EXPECT_NEAR(reversed.at("I(VD)"), 6.30256375e-04, 2e-5 * 6.3e-4);
}

// An internal node only for a resistance the card gives, and its own nodes
// for each instance of a subcircuit that holds the device
TEST(Level3SeriesResistance, InternalNodes) {
    const std::string bias = "t\nVD d 0 0.5\nVG g 0 5\n";
    const std::string line = "M1 d g 0 0 mm W=10u L=2u\n";
    const auto none =
        operating_point(bias + line + ".model mm NMOS LEVEL=3 VTO=0.7 KP=5e-5\n.end\n");
    EXPECT_EQ(none.size(), 4u);  // V(d), V(g) and the two source currents
    const auto only_rd =
        operating_point(bias + line + ".model mm NMOS LEVEL=3 VTO=0.7 KP=5e-5 RD=100\n.end\n");
    EXPECT_TRUE(only_rd.count("V(m1#drain)"));
    EXPECT_FALSE(only_rd.count("V(m1#source)"));

    const auto two = operating_point(
        "t\nVD d 0 0.5\nVD2 d2 0 0.3\nVG g 0 5\n.subckt stage d g\n" + line +
        ".ends\n"
        "X1 d g stage\nX2 d2 g stage\n.model mm NMOS LEVEL=3 VTO=0.7 KP=5e-5 RD=100 RS=50\n.end\n");
    for (const char* node :
         {"V(x1.m1#drain)", "V(x1.m1#source)", "V(x2.m1#drain)", "V(x2.m1#source)"}) {
        EXPECT_TRUE(two.count(node)) << node;
    }
    EXPECT_NEAR(two.at("I(VD)"), -4.4053803e-04, 2e-5 * 4.4e-4);  // the single device's, above
    EXPECT_NE(two.at("V(x1.m1#drain)"), two.at("V(x2.m1#drain)"));
}

// The card's RD and RS are the same circuit as the card without them and two
// resistors outside, in the operating point, the AC analysis and the
// transient, for both polarities. This holds whatever the model's currents.
// The AC point has the overlap capacitances CGSO and CGDO, which the AC stamp
// puts at the internal nodes. Both circuits use those same nodes for the
// transient overlap capacitors. ngspice-45.2 has
// the same identity at 100 MHz (v(d) = -0.634546197 + 0.006792219616j for
// both NMOS circuits, run 2026-11-29), and the same value.
TEST(Level3SeriesResistance, SameAsTwoResistorsOutside) {
    const struct {
        const char* what;
        const char* type;
        const char* card;
        Real sign;
    } cases[] = {
        {"NMOS", "NMOS", "VTO=0.7 KP=5e-5 TOX=20n CGSO=3e-10 CGDO=3e-10", 1.0},
        {"PMOS", "PMOS", "VTO=-0.7 KP=2e-5 TOX=20n CGSO=3e-10 CGDO=3e-10", -1.0},
    };
    for (const auto& c : cases) {
        SCOPED_TRACE(c.what);
        const auto volts = [&](Real v) { return std::to_string(c.sign * v); };
        const std::string sources = "t\nVDD vdd 0 " + volts(5.0) + "\nVIN in 0 DC " + volts(2.0) +
                                    " AC 1 PULSE(" + volts(0.0) + " " + volts(5.0) +
                                    " 1n 1n 1n 5n 20n)\nRL vdd d 2k\n";
        const std::string model = std::string(".model mm ") + c.type + " LEVEL=3 " + c.card;
        const std::string inside =
            sources + "M1 d in 0 0 mm W=10u L=2u\n" + model + " RD=100 RS=50\n.end\n";
        const std::string outside = sources +
                                    "M1 dx in sx 0 mm W=10u L=2u\nRDX d dx 100\nRSX 0 sx 50\n" +
                                    model + "\n.end\n";

        const auto a = operating_point(inside), b = operating_point(outside);
        EXPECT_NEAR(a.at("V(d)"), b.at("V(d)"), 1e-9);
        EXPECT_NEAR(a.at("I(VDD)"), b.at("I(VDD)"), 1e-12);
        EXPECT_NEAR(a.at("V(m1#drain)"), b.at("V(dx)"), 1e-9);
        EXPECT_NEAR(a.at("V(m1#source)"), b.at("V(sx)"), 1e-9);

        Complex ac[2];
        std::vector<Real> tran[2];
        int k = 0;
        for (const std::string& netlist : {inside, outside}) {
            parser::NetlistParser parser;
            auto parsed = parser.parse_string(netlist);
            SimulationConfig config = parsed.config;
            config.ac.sweep_type = SimulationConfig::AC::SweepType::LIN;
            config.ac.num_points = 1;
            config.ac.start_freq = config.ac.stop_freq = 1e8;
            solvers::ACSolver ac_solver(*parsed.circuit, config);
            const auto ac_result = ac_solver.solve();
            ASSERT_EQ(ac_result.status, ConvergenceStatus::SUCCESS);
            const NodeId d = parsed.circuit->get_node_id("d");
            ac[k] = ac_result.frequency_points.at(0).solution.at(d - 1);
            if (c.sign > 0) {
                EXPECT_LT(std::abs(ac[k] - Complex(-0.634546197, 0.006792219616)), 1e-6);
            }

            auto again = parser::NetlistParser().parse_string(netlist);
            solvers::TransientSolver tran_solver(*again.circuit, again.config);
            const auto tran_result = tran_solver.solve(0.0, 20e-9, 0.05e-9);
            ASSERT_EQ(tran_result.status, ConvergenceStatus::SUCCESS);
            const NodeId dt = again.circuit->get_node_id("d");
            for (const auto& point : tran_result.timepoints) {
                tran[k].push_back(point.node_voltages[dt - 1]);
            }
            ++k;
        }
        EXPECT_NEAR(ac[0].real(), ac[1].real(), 1e-9);
        EXPECT_NEAR(ac[0].imag(), ac[1].imag(), 1e-9);
        ASSERT_EQ(tran[0].size(), tran[1].size());
        Real worst = 0.0, swing = 0.0;
        for (std::size_t i = 0; i < tran[0].size(); ++i) {
            worst = std::max(worst, std::abs(tran[0][i] - tran[1][i]));
            swing = std::max(swing, std::abs(tran[0][i] - tran[0][0]));
        }
        EXPECT_GT(swing, 1.0);  // the output moves
        EXPECT_LT(worst, 1e-6);
    }
}

// RD and RS have the thermal noise of resistors. ngspice-45.2 (run
// 2026-11-29): 5 V through 1 kohm to the drain, DC 3 V and AC 1 on the gate,
// 10 ohm under the source, RD=100 RS=50, at 1 kHz at v(d):
// onoise_m1_rs = 4.978516e-10 V/sqrt(Hz), onoise_m1_id = 2.417618e-09 and
// onoise_spectrum = 4.766379e-09.
TEST(Level3SeriesResistance, RdAndRsHaveThermalNoise) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string(
        "t\nVDD vdd 0 5\nVG g 0 DC 3 AC 1\nRL vdd d 1k\nM1 d g s 0 mm W=10u L=2u\nRX s 0 10\n"
        ".model mm NMOS LEVEL=3 VTO=0.7 KP=5e-5 RD=100 RS=50\n.end\n");
    SimulationConfig config = parsed.config;
    config.ac.sweep_type = SimulationConfig::AC::SweepType::LIN;
    config.ac.num_points = 1;
    config.ac.start_freq = config.ac.stop_freq = 1e3;
    solvers::NoiseSolver solver(*parsed.circuit, config);
    const auto result =
        solver.solve("VG", parsed.circuit->get_node_id("d"), parsed.circuit->get_node_id("0"));
    ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
    ASSERT_TRUE(result.contributions.count("M1#rs_thermal"));
    ASSERT_TRUE(result.contributions.count("M1#rd_thermal"));
    EXPECT_NEAR(std::sqrt(result.contributions.at("M1#rs_thermal")[0]), 4.978516e-10,
                1e-4 * 4.978516e-10);
    EXPECT_NEAR(std::sqrt(result.contributions.at("M1_thermal")[0]), 2.417618e-09,
                1e-4 * 2.417618e-09);
    EXPECT_NEAR(result.output_noise[0], 4.766379e-09, 1e-4 * 4.766379e-09);
}

// A negative RD or RS is not put in the circuit and is named in a warning,
// once for a card, as a bipolar card's RE and RC are. ngspice-45.2 takes the
// negative resistance: -5.5896072e-04 A for RD=-100 in the linear-region
// circuit above (run 2026-11-29; KNOWN_ISSUES).
TEST(Level3SeriesResistance, NegativeRdOrRsIsNamedAndNotUsed) {
    std::ostringstream captured;
    auto sink = std::make_shared<spdlog::sinks::ostream_sink_mt>(captured);
    sink->set_pattern("%v");
    auto logger = std::make_shared<spdlog::logger>("level3_rd", sink);
    logger->set_level(spdlog::level::warn);
    const auto previous = spdlog::default_logger();
    spdlog::set_default_logger(logger);
    const auto point = operating_point(
        "t\nVD d 0 0.5\nVG g 0 5\nM1 d g 0 0 mm W=10u L=2u\nM2 d g 0 0 mm W=10u L=2u\n"
        ".model mm NMOS LEVEL=3 VTO=0.7 KP=5e-5 RD=-100\n.end\n");
    spdlog::set_default_logger(previous);
    const std::string warnings = captured.str();
    const std::string expected = "MOSFET model MM (level 3): a negative RD is not used";
    const auto first = warnings.find(expected);
    ASSERT_NE(first, std::string::npos) << warnings;
    EXPECT_EQ(warnings.find(expected, first + 1), std::string::npos) << warnings;
    EXPECT_NEAR(point.at("I(VD)"), 2.0 * -5.0625000e-04, 1e-9);  // two devices without RD
    EXPECT_FALSE(point.count("V(m1#drain)"));
}

TEST(Level3Temperature, DrainCurrentUsesOperatingAndModelTemperature) {
    // ngspice-47 DC at fixed terminal voltages, with and without explicit KP.
    // VMAX exercises the temperature-dependent mobility in the saturation field.
    struct Sample {
        const char* card;
        Real vd, vg, vb, celsius, current;
    };
    const Sample samples[] = {
        {"NMOS(LEVEL=3 VTO=.6 KP=100u GAMMA=.5 PHI=.7 THETA=.04)", 5, 1.3, -.4, 50, -1.51388601765e-4},
        {"PMOS(LEVEL=3 VTO=-.6 KP=100u GAMMA=.5 PHI=.7 THETA=.04)", -5, -1.3, .4, -10, 1.54743073716e-4},
        {"NMOS(LEVEL=3 TNOM=60 VTO=.6 UO=430 GAMMA=.4 PHI=.75 THETA=.1 TOX=40n)",
         .1, 1.2, -.5, 90, -1.46716907448e-5},
        {"NMOS(LEVEL=3 VTO=.6 KP=100u UO=530 VMAX=100k THETA=.1 TOX=40n)", 3, 1.4, 0, 90, -1.98372741717e-4},
    };
    for (const auto& s : samples) {
        const auto op = operating_point("level 3 temperature\nVD d 0 " + std::to_string(s.vd) +
            "\nVg g 0 " + std::to_string(s.vg) + "\nVb b 0 " + std::to_string(s.vb) +
            "\nM1 d g 0 b qm L=1u W=10u\n.model qm " + s.card + "\n.options reltol=1e-8 temp=" +
            std::to_string(s.celsius) + "\n.end\n");
        EXPECT_NEAR(op.at("I(VD)") / s.current, 1.0, 1e-5) << s.card << " at " << s.celsius;
    }
}

TEST(Level3Temperature, ParameterEditsAndRepeatedTemperaturesMatchAFreshDevice) {
    MOSFETLevel3Params params;
    params.vto = .6;
    params.vto_given = true;
    params.kp = 70e-6;
    params.eta = .03;
    params.ld = .05e-6;
    params.l = 1e-6;
    params.w = 9e-6;
    MOSFET_Level3_N edited(1, "M1", 1, 2, 0, 0, params);
    edited.set_temperature(343.15);
    ASSERT_TRUE(edited.set_parameter("VTO", .75));
    ASSERT_TRUE(edited.set_parameter("L", 1.5e-6));
    ASSERT_TRUE(edited.set_parameter("W", 12e-6));
    ASSERT_TRUE(edited.set_parameter("UO", 450));
    params.vto = .75;
    params.l = 1.5e-6;
    params.w = 12e-6;
    params.uo = 450;
    MOSFET_Level3_N fresh(2, "M2", 1, 2, 0, 0, params);
    for (const Real temp : {273.15, 343.15, params.tnom}) {
        edited.set_temperature(temp);
        fresh.set_temperature(temp);
        EXPECT_DOUBLE_EQ(edited.transconductance_parameter(), fresh.transconductance_parameter());
        EXPECT_DOUBLE_EQ(edited.get_drain_current(1.4, 2, -.2), fresh.get_drain_current(1.4, 2, -.2));
    }
}
