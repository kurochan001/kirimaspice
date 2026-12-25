// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The diode of straight lines, .MODEL D with RON, ROFF, VFWD, VREV or RREV.
// The points of the curve are those of the code model sidiode of ngspice-47
// (run 2026-12-25) up to the end of its transition. From there on ngspice's
// curve jumps, from 1.0 A to 2.0 A in the first card below, and the values follow from
// the definition: a parabola that meets both lines with their value and slope.

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>
#include <string>
#include <vector>

#include "kirimaspice/devices/piecewise_diode.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"

using namespace kirimaspice;
using namespace kirimaspice::solvers;
using devices::PiecewiseDiode;
using devices::PiecewiseDiodeParams;

namespace {

PiecewiseDiode diode(const PiecewiseDiodeParams& params) { return {0, "D1", 1, NODE_GND, params}; }

PiecewiseDiodeParams card(Real ron, Real roff, Real vfwd) {
    PiecewiseDiodeParams params;
    params.on_resistance = ron;
    params.off_resistance = roff;
    params.forward_voltage = vfwd;
    return params;
}

parser::NetlistParseResult parse(const std::string& body) {
    parser::NetlistParser parser;
    auto deck = parser.parse_string("piecewise diode\n" + body + ".end\n");
    deck.circuit->expand_all_subcircuits();
    return deck;
}

} // namespace

TEST(PiecewiseDiodeTest, StraightLinesMeetAtVfwd) {
    const auto d = diode(card(0.1, 1000.0, 1.0));
    for (const auto& [v, i] : std::vector<std::pair<Real, Real>>{{-3, -0.003}, {0, 0}, {0.5, 0.0005}, {1, 0.001}, {1.1, 1.001}, {2, 10.001}}) {
        EXPECT_NEAR(d.at(v).current, i, 1e-9) << v;
        EXPECT_NEAR(d.at(v).conductance, v > 1.0 ? 10.0 : 0.001, 1e-12) << v;
    }
}

TEST(PiecewiseDiodeTest, TheTransitionsAreParabolas) {
    auto params = card(0.1, 1000.0, 1.0);
    params.forward_transition = 0.2;
    params.breakdown_voltage = 5.0;
    params.reverse_resistance = 0.5;
    params.reverse_transition = 0.4;
    const auto d = diode(params);
    for (const auto& [v, i] : std::vector<std::pair<Real, Real>>{
             {0.95, 0.00095}, {1, 0.001}, {1.05, 0.06354375}, {1.1, 0.251075}, {1.15, 0.56359375},
             {-4.9, -0.0049}, {-5, -0.005}, {-5.1, -0.0300875}, {-5.2, -0.10515}, {-5.4, -0.4052}}) {
        EXPECT_NEAR(d.at(v).current, i, 1e-9) << v;
    }
    // The value and the slope go on at both ends of both parabolas
    for (const Real v : {1.0, 1.2, -5.0, -5.4}) {
        const auto below = d.at(v - 1e-9), above = d.at(v + 1e-9);
        EXPECT_NEAR(below.current, above.current, 1e-7) << v;
        EXPECT_NEAR(below.conductance, above.conductance, 1e-6) << v;
    }
    // and beyond them each line has its own slope
    EXPECT_NEAR(d.at(1.2).current, 1.0011, 1e-9);
    EXPECT_NEAR(d.at(2.0).current, 1.0011 + 0.8 / 0.1, 1e-9);
    EXPECT_NEAR(d.at(-7.4).current, -0.4052 - 2.0 / 0.5, 1e-9);
}

TEST(PiecewiseDiodeTest, TheConductanceIsTheSlopeOfTheCurrent) {
    auto params = card(0.1, 1000.0, 1.0);
    params.forward_transition = 0.2;
    params.forward_limit = 5.0;
    params.breakdown_voltage = 5.0;
    params.reverse_transition = 0.4;
    params.reverse_limit = 3.0;
    const auto d = diode(params);
    constexpr Real h = 1e-5;
    for (Real v = -8.03; v < 4.0; v += 0.11) {
        const Real slope = (d.at(v + h).current - d.at(v - h).current) / (2.0 * h);
        EXPECT_NEAR(d.at(v).conductance, slope, 1e-6 + 1e-6 * slope) << v;
    }
}

TEST(PiecewiseDiodeTest, TheLimitsHoldTheCurrent) {
    auto params = card(0.1, 1e9, 1.0);
    params.forward_limit = 5.0;
    params.breakdown_voltage = 5.0;
    params.reverse_limit = 3.0;
    const auto d = diode(params);
    EXPECT_NEAR(d.at(1.001).current, 0.01, 1e-7);  // the slope 1 / RON at first
    EXPECT_NEAR(d.at(1.5).current, 5.0 * std::tanh(1.0), 1e-6);
    EXPECT_NEAR(d.at(100.0).current, 5.0, 1e-6);
    EXPECT_NEAR(d.at(-100.0).current, -3.0, 1e-6);  // RREV is RON without a value
    EXPECT_NEAR(d.at(-5.3).current, -3.0 * std::tanh(1.0), 1e-6);
}

TEST(PiecewiseDiodeTest, ACardWithOneOfTheNamesMakesIt) {
    for (const char* parameters : {"Ron=1", "Roff=1e12", "Vfwd=0", "Vrev=1000", "Rrev=1", "Ron=1 Epsilon=0 mfg=Maker"}) {
        const auto deck = parse(std::string("V1 a 0 1\nD1 a 0 DM\n.model DM D(") + parameters + ")\n.op\n");
        const auto* device = dynamic_cast<const PiecewiseDiode*>(deck.circuit->get_device("D1").get());
        ASSERT_NE(device, nullptr) << parameters;
        EXPECT_NEAR(device->at(1.0).current, 1.0, 1e-9) << parameters;
        EXPECT_NEAR(device->at(-1.0).current, -1e-12, 1e-15) << parameters;  // 1 / GMIN
    }
    EXPECT_EQ(dynamic_cast<const PiecewiseDiode*>(
                  parse("V1 a 0 1\nD1 a 0 DM\n.model DM D(IS=1e-14)\n.op\n").circuit->get_device("D1").get()), nullptr);
    for (const char* parameters : {"Ron=0", "Roff=-1", "Vfwd=-1", "Ron=1 Ilimit=0", "Ron=1 Epsilon=-1"}) {
        EXPECT_THROW(parse(std::string("V1 a 0 1\nD1 a 0 DM\n.model DM D(") + parameters + ")\n.op\n"), std::runtime_error)
            << parameters;
    }
}

TEST(PiecewiseDiodeTest, CopiesInParallelCarryTheirCurrentsTogether) {
    const auto deck = parse("V1 a 0 3\nR1 a b 1\nD1 b 0 DM M=4\n.model DM D(Ron=1 Roff=1G Vfwd=1)\n.op\n");
    DCSolver solver(*deck.circuit, deck.config);
    DenseVector solution;
    SolverStats stats;
    ASSERT_EQ(solver.solve(solution, stats), ConvergenceStatus::SUCCESS);
    // 2 V over 1 ohm and four times 1 ohm in parallel
    EXPECT_NEAR(solution[deck.circuit->get_node_id("b") - 1], 1.0 + 2.0 * 0.25 / 1.25, 1e-6);
}

TEST(PiecewiseDiodeTest, ABridgeRectifiesASine) {
    // Two diodes in series carry each half wave to the load
    const auto deck = parse(
        "V1 a b SIN(0 10 50)\nD1 a p DM\nD2 b p DM\nD3 0 a DM\nD4 0 b DM\nR1 p 0 9.8\nR2 b 0 1G\n"
        ".model DM D(Ron=0.1 Roff=1G Vfwd=0.5)\n.tran 50u 40m\n");
    TransientSolver solver(*deck.circuit, deck.config);
    const auto result = solver.solve(0.0, 40e-3, 50e-6);
    ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
    ASSERT_GT(result.timepoints.size(), 700U);
    const auto p = deck.circuit->get_node_id("p") - 1;
    for (const auto& point : result.timepoints) {
        const Real input = std::abs(10.0 * std::sin(2.0 * std::numbers::pi * 50.0 * point.time));
        EXPECT_NEAR(point.node_voltages[p], std::max(input - 1.0, 0.0) * 0.98, 1e-5) << point.time;
    }
}
