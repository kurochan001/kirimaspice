// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The parameters of a bipolar transistor's .MODEL card, and those of its
// element line after them, reach the device through one reader
// (bjt_params_from_model, set_bjt_parameter), for NPN and PNP alike.

#include <gtest/gtest.h>

#include <cmath>
#include <map>
#include <memory>
#include <sstream>
#include <string>

#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/spdlog.h>

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/devices/bjt_npn.hpp"
#include "kirimaspice/devices/bjt_pnp.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/solvers/noise_solver.hpp"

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

// FC of the card: the depletion capacitances of both junctions are straight
// lines from FC VJE and FC VJC on (core::depletion). ngspice-45.2's @q1[cpi]
// and @q1[cmu] (run 2026-11-29) for CJE=1p VJE=0.75 MJE=0.33 CJC=0.5p VJC=0.6
// MJC=0.4 without TF and TR, at VBE = 0.7 V and VBC = 0.5 V, NPN and PNP
// alike; they are the formula's values. With FC 0.95 both junctions are
// still on their curves.
TEST(BjtCard, FcFromTheCard) {
    const struct {
        const char* fc;
        double cpi, cmu;
    } cases[] = {
        {"", 1.616519e-12, 8.356883e-13},         {" FC=0.5", 1.616519e-12, 8.356883e-13},
        {" FC=0.3", 1.460776e-12, 7.524230e-13},  {" FC=0.8", 2.075009e-12, 1.015282e-12},
        {" FC=0", 1.308000e-12, 6.666667e-13},    {" FC=-0.2", 1.235076e-12, 6.249429e-13},
        {" FC=0.95", 2.444050e-12, 1.023836e-12},
    };
    for (const char* type : {"NPN", "PNP"}) {
        for (const auto& c : cases) {
            SCOPED_TRACE(std::string(type) + c.fc);
            parser::NetlistParser parser;
            auto parsed = parser.parse_string(
                std::string("t\nVB b 0 0\nVC c 0 0\nQ1 c b 0 qm\n.model qm ") + type +
                " IS=1e-16 CJE=1p VJE=0.75 MJE=0.33 CJC=0.5p VJC=0.6 MJC=0.4" + c.fc + "\n.end\n");
            const auto q = parsed.circuit->get_device("Q1");
            ASSERT_NE(q, nullptr);
            devices::BJT_NPN::Capacitances caps;
            if (const auto n = std::dynamic_pointer_cast<devices::BJT_NPN>(q)) {
                caps = n->capacitances(0.7, 0.5);
            } else {
                const auto p = std::dynamic_pointer_cast<devices::BJT_PNP>(q);
                ASSERT_NE(p, nullptr);
                const auto pc = p->capacitances(0.7, 0.5);
                caps.cbe = pc.cbe;
                caps.cbc = pc.cbc;
            }
            EXPECT_NEAR(caps.cbe, c.cpi, 1e-6 * c.cpi);
            EXPECT_NEAR(caps.cbc, c.cmu, 1e-6 * c.cmu);
        }
    }
}

// An FC above 0.9999 is taken as 0.9999 and named in a warning, once for a
// card, as in ngspice-45.2 ("parameter fc limited to 0.9999" for FC=0.99991,
// 1 and 1.5, and none for 0.9999; run 2026-11-29)
TEST(BjtCard, FcIsLimited) {
    std::ostringstream captured;
    auto sink = std::make_shared<spdlog::sinks::ostream_sink_mt>(captured);
    sink->set_pattern("%v");
    auto logger = std::make_shared<spdlog::logger>("bjt_fc", sink);
    logger->set_level(spdlog::level::warn);
    const auto previous = spdlog::default_logger();
    spdlog::set_default_logger(logger);
    parser::NetlistParser parser;
    auto parsed = parser.parse_string(
        "t\nVB b 0 0\nQ1 b b 0 qm\nQ2 b b 0 qm\nQ3 b b 0 qk\n"
        ".model qm NPN CJE=1p FC=1.5\n.model qk NPN CJE=1p FC=0.9999\n"
        ".end\n");
    spdlog::set_default_logger(previous);
    const std::string warnings = captured.str();
    const std::string expected = "BJT model QM: FC limited to 0.9999";
    const auto first = warnings.find(expected);
    ASSERT_NE(first, std::string::npos) << warnings;
    EXPECT_EQ(warnings.find(expected, first + 1), std::string::npos) << warnings;
    EXPECT_EQ(warnings.find("QK"), std::string::npos) << warnings;
    EXPECT_EQ(parsed.circuit->get_device("Q1")->get_parameter("FC").value_or(0.0), 0.9999);
    EXPECT_EQ(parsed.circuit->get_device("Q3")->get_parameter("FC").value_or(0.0), 0.9999);
    // At VBE = 0.7 V both 0.9999 and 0.95 leave the junction on its curve
    const auto q1 = std::dynamic_pointer_cast<devices::BJT_NPN>(parsed.circuit->get_device("Q1"));
    ASSERT_NE(q1, nullptr);
    EXPECT_NEAR(q1->capacitances(0.7, -1.0).cbe, 1e-12 * std::pow(1.0 - 0.7 / 0.75, -0.33), 1e-18);
}

namespace {

// The operating point of 5 V (NPN; -5 V for PNP) through 100 ohm to the
// collector, 0.75 V on the base and 1 ohm from the emitter to ground, by
// the names of its unknowns
std::map<std::string, double> series_resistance_point(const std::string& type,
                                                      const std::string& card) {
    const double sign = type == "PNP" ? -1.0 : 1.0;
    parser::NetlistParser parser;
    auto parsed = parser.parse_string("t\nVCC vcc 0 " + std::to_string(5.0 * sign) + "\nVB b 0 " +
                                      std::to_string(0.75 * sign) +
                                      "\nRL vcc c 100\nQ1 c b e qm\nRX e 0 1\n.model qm " + type +
                                      " IS=1e-14 BF=100 " + card + "\n.end\n");
    solvers::DCSolver solver(*parsed.circuit, parsed.config);
    DenseVector x;
    SolverStats stats;
    EXPECT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS);
    std::map<std::string, double> point;
    for (std::uint32_t i = 0; i < x.size(); ++i) {
        point[parsed.circuit->unknown_name(i)] = x[i];
    }
    return point;
}

}  // namespace

// RE and RC of the card are resistors in series with the emitter and the
// collector: the junctions sit between the internal nodes <name>#emitter and
// <name>#collector. ngspice-45.2 (run 2026-11-29) for RE=2 RC=10 in the
// circuit above: v(c) = 3.90870494 V, v(e) = 1.10220801e-02 V,
// i(vcc) = -1.0912951e-02 A, i(vb) = -1.0912950e-04 A, and the same with the
// other signs for the PNP. Before, the two names were named in a warning and
// the collector and the emitter were the junctions' own nodes.
TEST(BjtCard, ReAndRcAreSeriesResistors) {
    for (const std::string type : {"NPN", "PNP"}) {
        SCOPED_TRACE(type);
        const double sign = type == "PNP" ? -1.0 : 1.0;
        const auto point = series_resistance_point(type, "RE=2 RC=10");
        EXPECT_NEAR(sign * point.at("V(c)"), 3.90870494, 2e-5 * 3.9);
        EXPECT_NEAR(sign * point.at("V(e)"), 1.10220801e-02, 2e-5 * 1.1e-2);
        EXPECT_NEAR(sign * point.at("I(VCC)"), -1.0912951e-02, 2e-5 * 1.09e-2);
        EXPECT_NEAR(sign * point.at("I(VB)"), -1.0912950e-04, 2e-5 * 1.09e-4);
        // The drops across RC and RE, by the currents of the two sources
        const double ic = -point.at("I(VCC)"), ib = -point.at("I(VB)");
        EXPECT_NEAR(point.at("V(c)") - point.at("V(q1#collector)"), 10.0 * ic, 1e-9);
        EXPECT_NEAR(point.at("V(q1#emitter)") - point.at("V(e)"), 2.0 * (ic + ib), 1e-9);
    }
    // An internal node only for a resistance the card gives
    const auto only_rc = series_resistance_point("NPN", "RC=10");
    EXPECT_TRUE(only_rc.count("V(q1#collector)"));
    EXPECT_FALSE(only_rc.count("V(q1#emitter)"));
    const auto none = series_resistance_point("NPN", "");
    EXPECT_FALSE(none.count("V(q1#collector)"));
    EXPECT_FALSE(none.count("V(q1#emitter)"));
    EXPECT_EQ(none.size(), 6u);  // V(vcc), V(b), V(c), V(e) and the two source currents
}

// The emitter on ground, and two instances of a subcircuit that holds the
// transistor: each has its own internal nodes. ngspice-45.2 (run 2026-11-29)
// for RE=2 RC=10, 0.75 V on the bases and 5 V through 100 ohm (Q1 and X1)
// and 200 ohm (X2) to the collectors: v(c) = v(c2) = 3.64252661 V,
// v(c3) = 2.28505323 V and i(vb) = -4.0724201e-04 A for the three bases.
TEST(BjtCard, ReAndRcWithTheEmitterOnGroundAndInSubcircuits) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string(
        "t\nVCC vcc 0 5\nVB b 0 0.75\nRL vcc c 100\nQ1 c b 0 qm\n"
        ".model qm NPN IS=1e-14 BF=100 RE=2 RC=10\n"
        ".subckt stage c b\nQ1 c b 0 qm\n.ends\n"
        "RL2 vcc c2 100\nRL3 vcc c3 200\nX1 c2 b stage\nX2 c3 b stage\n.end\n");
    parsed.circuit->expand_all_subcircuits();
    solvers::DCSolver solver(*parsed.circuit, parsed.config);
    DenseVector x;
    SolverStats stats;
    ASSERT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS);
    std::map<std::string, double> point;
    for (std::uint32_t i = 0; i < x.size(); ++i) {
        point[parsed.circuit->unknown_name(i)] = x[i];
    }
    EXPECT_NEAR(point.at("V(c)"), 3.64252661, 2e-5 * 3.6);
    EXPECT_NEAR(point.at("V(c2)"), 3.64252661, 2e-5 * 3.6);
    EXPECT_NEAR(point.at("V(c3)"), 2.28505323, 2e-5 * 2.3);
    EXPECT_NEAR(point.at("I(VB)"), -4.0724201e-04, 2e-5 * 4.1e-4);
    for (const char* node : {"V(q1#collector)", "V(q1#emitter)", "V(x1.q1#collector)",
                             "V(x1.q1#emitter)", "V(x2.q1#collector)", "V(x2.q1#emitter)"}) {
        EXPECT_TRUE(point.count(node)) << node;
    }
    EXPECT_NE(point.at("V(x1.q1#collector)"), point.at("V(x2.q1#collector)"));
}

// A negative RE or RC is not put in the circuit and is named in a warning,
// once for a card (ngspice-45.2 takes the negative resistance; KNOWN_ISSUES)
TEST(BjtCard, NegativeReOrRcIsNamedAndNotUsed) {
    std::ostringstream captured;
    auto sink = std::make_shared<spdlog::sinks::ostream_sink_mt>(captured);
    sink->set_pattern("%v");
    auto logger = std::make_shared<spdlog::logger>("bjt_re", sink);
    logger->set_level(spdlog::level::warn);
    const auto previous = spdlog::default_logger();
    spdlog::set_default_logger(logger);
    parser::NetlistParser parser;
    auto parsed = parser.parse_string(
        "t\nVB b 0 0.7\nQ1 b b 0 qm\nQ2 b b 0 qm\n.model qm NPN RE=-1 RC=0\n.end\n");
    spdlog::set_default_logger(previous);
    const std::string warnings = captured.str();
    const std::string expected = "BJT model QM: a negative RE is not used";
    const auto first = warnings.find(expected);
    ASSERT_NE(first, std::string::npos) << warnings;
    EXPECT_EQ(warnings.find(expected, first + 1), std::string::npos) << warnings;
    EXPECT_EQ(warnings.find("RC"), std::string::npos) << warnings;
    EXPECT_EQ(parsed.circuit->num_nodes(), 2u);  // ground and b: no internal node
}

// RE and RC have the thermal noise of resistors. ngspice-45.2 (run
// 2026-11-29) for the circuit above with AC 1 on VB, at 1 kHz at v(c):
// onoise_q1_re = 3.371731e-09 V/sqrt(Hz), and with the shot noise of the
// base and the collector onoise_q1 = 4.287692e-09; onoise_rl = 1.287481e-09
// and onoise_rx = 2.384174e-09, together 5.07210e-09.
TEST(BjtCard, ReAndRcHaveThermalNoise) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string(
        "t\nVCC vcc 0 5\nVB b 0 DC 0.75 AC 1\nRL vcc c 100\nQ1 c b e qm\nRX e 0 1\n"
        ".model qm NPN IS=1e-14 BF=100 RE=2 RC=10\n.end\n");
    SimulationConfig config = parsed.config;
    config.ac.sweep_type = SimulationConfig::AC::SweepType::LIN;
    config.ac.num_points = 1;
    config.ac.start_freq = config.ac.stop_freq = 1e3;
    solvers::NoiseSolver solver(*parsed.circuit, config);
    const auto result =
        solver.solve("VB", parsed.circuit->get_node_id("c"), parsed.circuit->get_node_id("0"));
    ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
    ASSERT_TRUE(result.contributions.count("Q1#re_thermal"));
    ASSERT_TRUE(result.contributions.count("Q1#rc_thermal"));
    EXPECT_NEAR(std::sqrt(result.contributions.at("Q1#re_thermal")[0]), 3.371731e-09,
                1e-4 * 3.371731e-09);
    double q1 = 0.0;
    for (const auto& [name, values] : result.contributions) {
        if (name.rfind("Q1", 0) == 0) {
            q1 += values[0];
        }
    }
    EXPECT_NEAR(std::sqrt(q1), 4.287692e-09, 1e-4 * 4.287692e-09);
    EXPECT_NEAR(result.output_noise[0], 5.07210e-09, 1e-4 * 5.07210e-09);
}
