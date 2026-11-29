// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The parameters of a bipolar transistor's .MODEL card, and those of its
// element line after them, reach the device through one reader
// (bjt_params_from_model, set_bjt_parameter), for NPN and PNP alike.

#include <gtest/gtest.h>

#include <memory>
#include <string>

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/devices/bjt_npn.hpp"
#include "kirimaspice/devices/bjt_pnp.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"

using namespace kirimaspice;

namespace {

template <typename Bjt>
std::shared_ptr<Bjt> parse_q1(const std::string& type, const std::string& line_extra) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string(
        "t\nVC c 0 1\nVB b 0 0.7\nQ1 c b 0 qm" + line_extra + "\n.model qm " + type +
        " IS=2e-15 BF=150 NF=1.1 BR=3 NR=1.2 VAF=50 VAR=20 IKF=0.1 IKR=0.05 TNOM=50\n.op\n.end\n");
    return std::dynamic_pointer_cast<Bjt>(parsed.circuit->get_device("Q1"));
}

template <typename Bjt>
void expect_card(const std::shared_ptr<Bjt>& q) {
    ASSERT_NE(q, nullptr);
    EXPECT_DOUBLE_EQ(q->saturation_current(), 2e-15);
    EXPECT_DOUBLE_EQ(q->forward_emission_coefficient(), 1.1);
    EXPECT_DOUBLE_EQ(q->reverse_beta(), 3.0);
    EXPECT_DOUBLE_EQ(q->reverse_emission_coefficient(), 1.2);
    EXPECT_DOUBLE_EQ(q->forward_early_voltage(), 50.0);
    EXPECT_DOUBLE_EQ(q->reverse_early_voltage(), 20.0);
    EXPECT_DOUBLE_EQ(q->get_tnom(), 50.0 + 273.15);
}

}  // namespace

TEST(BjtCard, EveryParameterOfTheCardReachesTheDevice) {
    const auto n = parse_q1<devices::BJT_NPN>("npn", "");
    expect_card(n);
    EXPECT_DOUBLE_EQ(n->forward_beta(), 150.0);
    const auto p = parse_q1<devices::BJT_PNP>("pnp", "");
    expect_card(p);
    EXPECT_DOUBLE_EQ(p->forward_beta(), 150.0);
}

// The element line's parameters override the card's
TEST(BjtCard, ElementLineOverridesTheCard) {
    const auto n = parse_q1<devices::BJT_NPN>("npn", " BF=80");
    ASSERT_NE(n, nullptr);
    EXPECT_DOUBLE_EQ(n->forward_beta(), 80.0);
    EXPECT_DOUBLE_EQ(n->forward_early_voltage(), 50.0);
}

// A card that gives no IS takes 1e-16 A, as ngspice-45.2 (run 2026-11-29):
// with .model qm NPN at VBE = 0.6 V, VCE = 1 V it gives i(vc) = -1.18720e-06 A,
// and with .model qp PNP at the mirrored bias 1.187197e-06 A. With the
// 1e-14 A this program took before, the currents were 1.18719e-04 A.
TEST(BjtCard, DefaultIsOfTheCardIsThatOfNgspice) {
    const struct {
        const char* type;
        double sign, ic;
    } cases[] = {{"NPN", 1.0, 1.18720e-06}, {"PNP", -1.0, 1.187197e-06}};
    for (const auto& c : cases) {
        SCOPED_TRACE(c.type);
        parser::NetlistParser parser;
        auto parsed = parser.parse_string("t\nVB b 0 " + std::to_string(0.6 * c.sign) +
                                          "\nVC c 0 " + std::to_string(1.0 * c.sign) +
                                          "\nQ1 c b 0 qm\n.model qm " + c.type + "\n.end\n");
        solvers::DCSolver solver(*parsed.circuit, parsed.config);
        DenseVector x;
        SolverStats stats;
        ASSERT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS);
        double ic = 0.0;
        for (std::uint32_t i = 0; i < x.size(); ++i) {
            if (parsed.circuit->unknown_name(i) == "I(VC)") {
                ic = x[i];
            }
        }
        EXPECT_NEAR(-c.sign * ic, c.ic, 2e-5 * c.ic);
        const auto q = parsed.circuit->get_device("Q1");
        ASSERT_NE(q, nullptr);
        EXPECT_EQ(q->get_parameter("IS").value_or(0.0), devices::kDefaultBjtIs);
    }
    EXPECT_EQ(devices::kDefaultBjtIs, 1e-16);
    // The library's own defaults are the same one
    EXPECT_EQ(devices::BJT_NPN(1, "Q1", 1, 2, 0).saturation_current(), devices::kDefaultBjtIs);
    circuit::CircuitGraph circuit;
    circuit.add_bjt_pnp("Q2", "c", "b", "e");
    EXPECT_EQ(
        std::dynamic_pointer_cast<devices::BJT_PNP>(circuit.get_device("Q2"))->saturation_current(),
        devices::kDefaultBjtIs);
}
