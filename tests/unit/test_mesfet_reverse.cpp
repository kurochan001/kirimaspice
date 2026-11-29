// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The MESFET's channel is symmetric, as SPICE's is: with the drain below
// the source, the source acts as the drain. A MESFET fed through 1 ohm at
// its drain from +0.25 V, gate and source at 0 V, is the same as one fed at
// its source from +0.25 V with gate and drain at 0 V; before, the second
// carried no current. The slope at VDS = 0 is the same from both sides.

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/devices/mesfet.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/ac_solver.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"

using namespace kirimaspice;

namespace {

double fed_voltage(const std::string& netlist, const std::string& node) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string(netlist);
    solvers::DCSolver solver(*parsed.circuit, parsed.config);
    DenseVector x;
    SolverStats stats;
    EXPECT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS);
    return x.empty() ? 0.0 : x[parsed.circuit->get_node_id(node) - 1];
}

const std::string kCard = ".model ZM NMF BETA=0.1 VTO=-2 LAMBDA=0.05 ALPHA=2\n";

}  // namespace

TEST(MesfetReverse, SourceActsAsTheDrain) {
    const double forward =
        fed_voltage("t\nVDD dd 0 0.25\nR1 dd d 1\nVG g 0 0\nZ1 d g 0 ZM\n" + kCard + ".end\n", "d");
    const double reverse =
        fed_voltage("t\nVSS ss 0 0.25\nR1 ss s 1\nVG g 0 0\nZ1 0 g s ZM\n" + kCard + ".end\n", "s");
    EXPECT_LT(forward, 0.25 - 1e-3);  // the channel conducts
    EXPECT_NEAR(reverse, forward, 1e-8);
}

namespace {

double statz_drain_current(const std::string& card, double vds, double vgs) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string("t\nVD d 0 " + std::to_string(vds) + "\nVG g 0 " + std::to_string(vgs) +
                                      "\nZ1 d g 0 mm\n" + card + "\n.end\n");
    solvers::DCSolver solver(*parsed.circuit, parsed.config);
    DenseVector x;
    SolverStats stats;
    EXPECT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS);
    for (std::uint32_t i = 0; i < x.size(); ++i) {
        if (parsed.circuit->unknown_name(i) == "I(VD)") {
            return -x[i];
        }
    }
    ADD_FAILURE() << "no I(VD)";
    return 0.0;
}

}  // namespace

TEST(MesfetStatz, Level1IsStatzModel) {
    // Statz et al. (1987): beta vov^2 / (1 + B vov) (1 + lambda Vds)
    // (1 - (1 - alpha Vds / 3)^3) below Vds = 3/alpha. ngspice-47's MESFET
    // (its LEVEL 1, run 2026-11-21) gives these currents.
    const std::string card = ".model mm NMF LEVEL=1 BETA=0.1 VTO=-2 B=0.3 ALPHA=2 LAMBDA=0";
    EXPECT_NEAR(statz_drain_current(card, 1.0, 0.0), 0.240741, 1e-6);
    EXPECT_NEAR(statz_drain_current(card, 0.5, 0.0), 0.175926, 1e-6);
    EXPECT_NEAR(statz_drain_current(card, 2.0, 0.0), 0.25, 1e-9);  // above 3/alpha
    EXPECT_NEAR(statz_drain_current(".model mm NMF LEVEL=1 BETA=0.05 VTO=-1.5 B=1 ALPHA=1.5 LAMBDA=0.1",
                                    1.0, -0.5),
                2.40625e-2, 1e-7);
}

TEST(MesfetLevels, DefaultIsStatzAndOtherLevelsAreErrors) {
    // An NMF card without LEVEL is Statz's model, as ngspice-47's MESFET is
    // (its LEVEL 1, run 2026-11-21: 0.240741 A); ngspice's other levels are
    // other models, which are errors here
    EXPECT_NEAR(statz_drain_current(".model mm NMF BETA=0.1 VTO=-2 B=0.3 ALPHA=2 LAMBDA=0", 1.0, 0.0), 0.240741,
                1e-6);
    parser::NetlistParser parser;
    EXPECT_THROW(parser.parse_string("t\nVD d 0 1\nZ1 d 0 0 mm\n.model mm NMF LEVEL=2\n.end\n"),
                 parser::ParseError);
}

// A card that gives nothing takes ngspice-45.2's defaults (its showmod of an
// NMF and a PMF card, run 2026-11-29): BETA 0.0025, LAMBDA 0 and no
// capacitances; ngspice-45.2's MESFET has no CDS, whose default here is 0.
// Its currents: i(vd) = -1.9230769e-03 A for the NMF at VGS = -1 V,
// VDS = 3 V, and 1.92307693e-03 A for the PMF at the mirrored bias, which is
// 0.0025 x 1 / 1.3. Before, the defaults BETA 0.1 and LAMBDA 0.05 gave
// 0.0884615 A.
TEST(MesfetDefaults, BareCardsAreThoseOfNgspice) {
    const struct {
        const char* type;
        double sign, id;
    } cases[] = {{"NMF", 1.0, -1.9230769e-03}, {"PMF", -1.0, 1.92307693e-03}};
    for (const auto& c : cases) {
        SCOPED_TRACE(c.type);
        parser::NetlistParser parser;
        auto parsed = parser.parse_string("t\nVG g 0 DC " + std::to_string(-1.0 * c.sign) +
                                          "\nVD d 0 DC " + std::to_string(3.0 * c.sign) +
                                          "\nZ1 d g 0 zm\n.model zm " + c.type + "\n.end\n");
        solvers::DCSolver solver(*parsed.circuit, parsed.config);
        DenseVector x;
        SolverStats stats;
        ASSERT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS);
        EXPECT_NEAR(solver.get_branch_current("VD").value(), c.id, 2e-6 * std::abs(c.id));
        const auto z = parsed.circuit->get_device("Z1");
        EXPECT_EQ(z->get_parameter("BETA").value(), devices::kDefaultMesfetBeta);
        EXPECT_EQ(z->get_parameter("LAMBDA").value(), 0.0);
        for (const char* name : {"CGS", "CGD", "CDS"}) {
            EXPECT_EQ(z->get_parameter(name).value(), 0.0) << name;
        }
    }
    EXPECT_EQ(devices::kDefaultMesfetBeta, 0.0025);
}

// Without capacitances a bare card has none in AC either: at 1 GHz, 3 V
// through 1 kohm to the drain and AC 1 through 1 kohm to the gate at -1 V,
// ngspice-45.2 gives v(d) = -2.6546515 and v(gi) = 0.999999995, both real
// (run 2026-11-29). With the former 0.1 pF of CDS alone, v(d) had an
// imaginary part.
TEST(MesfetDefaults, BareCardHasNoCapacitanceInAc) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string(
        "t\nVDD vdd 0 3\nVG g 0 DC -1 AC 1\nRG g gi 1k\nRL vdd d 1k\nZ1 d gi 0 zn\n"
        ".model zn NMF\n.end\n");
    SimulationConfig config = parsed.config;
    config.ac.sweep_type = SimulationConfig::AC::SweepType::LIN;
    config.ac.num_points = 1;
    config.ac.start_freq = config.ac.stop_freq = 1e9;
    solvers::ACSolver solver(*parsed.circuit, config);
    const auto result = solver.solve();
    ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
    const auto& x = result.frequency_points.at(0).solution;
    const Complex vd = x.at(parsed.circuit->get_node_id("d") - 1);
    const Complex vg = x.at(parsed.circuit->get_node_id("gi") - 1);
    EXPECT_NEAR(vd.real(), -2.6546515, 2e-6 * 2.65);
    EXPECT_NEAR(vd.imag(), 0.0, 1e-12);
    EXPECT_NEAR(vg.real(), 0.999999995, 1e-8);
    EXPECT_NEAR(vg.imag(), 0.0, 1e-12);
}

// The library's calls take the same defaults
TEST(MesfetDefaults, LibraryCallsTakeTheSameDefaults) {
    const devices::MESFET_N direct(1, "Z1", 1, 2, 0);
    circuit::CircuitGraph circuit;
    circuit.add_mesfet_n("Z2", "d", "g", "0");
    circuit.add_mesfet_p("Z3", "d", "g", "0");
    const std::vector<const devices::Device*> devices = {&direct, circuit.get_device("Z2").get(),
                                                         circuit.get_device("Z3").get()};
    for (const devices::Device* z : devices) {
        SCOPED_TRACE(z->name());
        EXPECT_EQ(z->get_parameter("BETA").value(), devices::kDefaultMesfetBeta);
        for (const char* name : {"LAMBDA", "CGS", "CGD", "CDS"}) {
            EXPECT_EQ(z->get_parameter(name).value(), 0.0) << name;
        }
    }
}
