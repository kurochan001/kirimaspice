// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// .OPTIONS GMIN is the conductance in parallel with each semiconductor
// junction (Device::set_junction_gmin). Raising it by dG at fixed terminal
// voltages raises the current of each junction by dG times its voltage and
// nothing else, so the expected values below are sums of those voltages.
// ngspice-47 gives the same multiples for the N-type decks (run
// 2026-12-22, GMIN 1e-12 against 1e-9 or 1e-6), and one GMIN per parallel
// copy of a BSIM4 device.

#include <gtest/gtest.h>

#include <optional>
#include <string>
#include <vector>

#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/ac_solver.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"

using namespace kirimaspice;

namespace {

struct Case {
    std::string name;
    std::string deck;  // the first source, V1, also drives the AC analysis
    Real v1, v2;       // dI(V1)/dG and dI(V2)/dG [V]; no V2 for the diode
    Real ac;           // dI(V1)/dG for 1 V of AC at V1
};

void PrintTo(const Case& c, std::ostream* os) { *os << c.name; }

constexpr Real kLow = 1e-12, kHigh = 1e-9;

parser::NetlistParseResult parse(const Case& c, const std::string& gmin) {
    parser::NetlistParser parser;
    auto deck = parser.parse_string("gmin\n" + c.deck + ".options gmin=" + gmin +
                                    "\n.ac lin 1 1 1\n.end\n");
    EXPECT_TRUE(deck.circuit);
    deck.circuit->set_simulation_config(&deck.config);
    return deck;
}

class JunctionGmin : public testing::TestWithParam<Case> {};

}  // namespace

TEST_P(JunctionGmin, OperatingPointCarriesItAcrossEachJunction) {
    const Case& c = GetParam();
    auto currents = [&](const std::string& gmin) {
        const auto deck = parse(c, gmin);
        solvers::DCSolver solver(*deck.circuit, deck.config);
        DenseVector x;
        SolverStats stats;
        EXPECT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS);
        return std::pair{*solver.get_branch_current("V1"),
                         solver.get_branch_current("V2").value_or(0.0)};
    };
    const auto low = currents("1e-12"), high = currents("1e-9");
    EXPECT_NEAR((high.first - low.first) / (kHigh - kLow), c.v1, 1e-5);
    EXPECT_NEAR((high.second - low.second) / (kHigh - kLow), c.v2, 1e-5);
}

TEST_P(JunctionGmin, TransientCarriesItAcrossEachJunction) {
    const Case& c = GetParam();
    auto current = [&](const std::string& gmin) {
        const auto deck = parse(c, gmin);
        solvers::TransientSolver solver(*deck.circuit, deck.config);
        const auto result = solver.solve(0.0, 3e-6, 1e-6);
        EXPECT_EQ(result.status, ConvergenceStatus::SUCCESS);
        return result.timepoints.back().branch_currents.at(0);
    };
    EXPECT_NEAR((current("1e-9") - current("1e-12")) / (kHigh - kLow), c.v1, 1e-5);
}

TEST_P(JunctionGmin, AcCarriesItAcrossEachJunction) {
    const Case& c = GetParam();
    auto current = [&](const std::string& gmin) {
        const auto deck = parse(c, gmin);
        solvers::ACSolver solver(*deck.circuit, deck.config);
        const auto result = solver.solve();
        EXPECT_EQ(result.status, ConvergenceStatus::SUCCESS);
        const auto& x = result.frequency_points.at(0).solution;
        // The branch currents follow the node voltages; V1 is the first
        return x.at(x.size() - (c.v2 == 0.0 ? 1 : 2)).real();
    };
    EXPECT_NEAR((current("1e-9") - current("1e-12")) / (kHigh - kLow), c.ac, 1e-5);
}

// Every junction is reverse biased. The GMIN of a bipolar transistor's
// junctions adds GMIN (vbe + vbc) to the base current and -GMIN vbc to the
// collector's, whatever its gains, Early voltage and knee current are; that
// of its substrate junction adds GMIN vc to the collector current of an NPN,
// GMIN vb to the base current of a PNP, in DC and transient (ngspice-47,
// run 2026-12-22, gives the same shares).
INSTANTIATE_TEST_SUITE_P(
    Devices, JunctionGmin,
    testing::Values(
        Case{"Diode", "V1 a 0 -5 AC 1\nD1 a 0 DM\n.model DM D(IS=1e-14)\n", 5.0, 0.0, -1.0},
        Case{"DiodeWithRs", "V1 a 0 -5 AC 1\nD1 a 0 DM\n.model DM D(IS=1e-14 RS=1)\n", 5.0, 0.0, -1.0},
        Case{"NJF", "V1 g 0 -3 AC 1\nV2 d 0 2\nJ1 d g 0 JM\n.model JM NJF(VTO=-2)\n", 8.0, -5.0, -2.0},
        Case{"PJF", "V1 g 0 3 AC 1\nV2 d 0 -2\nJ1 d g 0 JM\n.model JM PJF(VTO=-2)\n", -8.0, 5.0, -2.0},
        Case{"NPN", "V1 b 0 -1 AC 1\nV2 c 0 0\nQ1 c b 0 QM\n.model QM NPN(BF=1 BR=1)\n", 2.0, -1.0, -2.0},
        Case{"PNP", "V1 b 0 1 AC 1\nV2 c 0 0\nQ1 c b 0 QM\n.model QM PNP(BF=1 BR=1)\n", -3.0, 1.0, -2.0},
        Case{"NPNWithGains", "V1 b 0 -1 AC 1\nV2 c 0 2\nQ1 c b 0 QM\n"
                             ".model QM NPN(BF=100 BR=2 VAF=10 IKF=1n ISE=1f)\n", 4.0, -5.0, -2.0},
        Case{"PNPWithGains", "V1 b 0 1 AC 1\nV2 c 0 -2\nQ1 c b 0 QM\n"
                             ".model QM PNP(BF=100 BR=2 VAF=10 IKF=1n ISE=1f)\n", -5.0, 3.0, -2.0},
        Case{"Level3N", "V1 d 0 1 AC 1\nV2 b 0 -1\nM1 d 0 0 b MM W=10u L=2u\n"
                        ".model MM NMOS(LEVEL=3 VTO=0.7)\n", -2.0, 3.0, -1.0},
        Case{"Level3P", "V1 d 0 -1 AC 1\nV2 b 0 1\nM1 d 0 0 b MM W=10u L=2u\n"
                        ".model MM PMOS(LEVEL=3 VTO=-0.7)\n", 2.0, -3.0, -1.0},
        Case{"BSIM4N", "V1 d 0 1 AC 1\nV2 b 0 -1\nM1 d 0 0 b MM W=1u L=0.1u M=3\n"
                       ".model MM NMOS(LEVEL=14)\n", -6.0, 9.0, -3.0},
        Case{"BSIM4P", "V1 d 0 -1 AC 1\nV2 b 0 1\nM1 d 0 0 b MM W=1u L=0.1u M=3\n"
                       ".model MM PMOS(LEVEL=14)\n", 6.0, -9.0, -3.0}),
    [](const auto& info) { return info.param.name; });

// The substrate junction of a bipolar transistor carries it too: the
// substrate of an NPN lies 5 V below its collector
TEST(JunctionGminSubstrate, ShuntsTheSubstrateJunction) {
    const Case c{"substrate", "V1 s 0 -5\nV2 c 0 0\nQ1 c 0 0 s QM\n.model QM NPN(BF=1 BR=1)\n",
                 5.0, -5.0, 0.0};
    auto currents = [&](const std::string& gmin) {
        const auto deck = parse(c, gmin);
        solvers::DCSolver solver(*deck.circuit, deck.config);
        DenseVector x;
        SolverStats stats;
        EXPECT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS);
        return std::pair{*solver.get_branch_current("V1"), *solver.get_branch_current("V2")};
    };
    const auto low = currents("1e-12"), high = currents("1e-9");
    EXPECT_NEAR((high.first - low.first) / (kHigh - kLow), c.v1, 1e-5);
    EXPECT_NEAR((high.second - low.second) / (kHigh - kLow), c.v2, 1e-5);
}

// At a small current the place of the default GMIN shows: ngspice-47 gives
// i(vb) = -1.23281176961e-10 A here (run 2026-12-22). GMIN inside the
// transport current, divided by BF and BR, would be 0.5 % off; 1e-5 of
// the tolerance is the thermal voltage's constants
// (test_bjt_gummel_poon.cpp).
TEST(JunctionGminBipolar, BaseCurrentAtTheDefaultGminAsNgspice) {
    parser::NetlistParser parser;
    auto deck = parser.parse_string("t\nVb b 0 0.5\nVc c 0 2\nQ1 c b 0 QM\n"
                                    ".model QM NPN(IS=1e-16 BF=200 BR=4)\n.op\n.end\n");
    ASSERT_TRUE(deck.circuit);
    solvers::DCSolver solver(*deck.circuit, deck.config);
    DenseVector x;
    SolverStats stats;
    ASSERT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS);
    EXPECT_NEAR(*solver.get_branch_current("Vb"), -1.23281176961e-10, 2e-5 * 1.23281176961e-10);
}

// A bipolar transistor of three terminals has its substrate at ground:
// under the collector of a vertical one (SUBS=1, the default of an NPN),
// under the base of a lateral one (SUBS=-1, the default of a PNP). The
// shares of GMIN in the currents into base, collector and emitter are
// ngspice-47's (run 2026-12-22), and sums of the junction voltages: no
// terminal is at ground, so that no two of them look alike.
TEST(JunctionGminSubstrate, IsGroundForThreeTerminals) {
    struct Point {
        const char* card;
        int sign;
        Real b, c, e;
    };
    for (const Point& p : {Point{"NPN(BF=100 BR=2)", 1, -3.0, 5.0, 1.0},
                           Point{"NPN(BF=100 BR=2 SUBS=1)", 1, -3.0, 5.0, 1.0},
                           Point{"NPN(BF=100 BR=2 SUBS=-1)", 1, -2.0, 2.0, 1.0},
                           Point{"PNP(BF=100 BR=2)", -1, 2.0, -2.0, -1.0},
                           Point{"PNP(BF=100 BR=2 SUBS=1)", -1, 3.0, -5.0, -1.0},
                           Point{"PNP(BF=100 BR=2 SUBS=-1)", -1, 2.0, -2.0, -1.0}}) {
        SCOPED_TRACE(p.card);
        auto into = [&](const std::string& gmin) {
            const Case c{"", "Vb b 0 " + std::to_string(p.sign * 1) + "\nVc c 0 " +
                                 std::to_string(p.sign * 3) + "\nVe e 0 " + std::to_string(p.sign * 2) +
                                 "\nQ1 c b e QM\n.model QM " + p.card + "\n", 0.0, 0.0, 0.0};
            const auto deck = parse(c, gmin);
            solvers::DCSolver solver(*deck.circuit, deck.config);
            DenseVector x;
            SolverStats stats;
            EXPECT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS);
            return std::vector<Real>{-*solver.get_branch_current("Vb"), -*solver.get_branch_current("Vc"),
                                     -*solver.get_branch_current("Ve")};
        };
        const auto low = into("1e-12"), high = into("1e-9");
        const Real expected[] = {p.b, p.c, p.e};
        for (int k = 0; k < 3; ++k) {
            EXPECT_NEAR((high[k] - low[k]) / (kHigh - kLow), expected[k], 1e-5) << k;
        }
    }
}
