// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The diode card gives IS, N, CJO (or CJ0), VJ (or PB) and M (or MJ), with
// the defaults of ngspice-47 (VJ 1 V, M 0.5); ngspice-47 takes the same
// three aliases (showmod, 2026-11-21). The junction capacitance in reverse
// bias is CJO / (1 - V/VJ)^M (the SPICE diode), so a resistor R in series
// with the diode at a reverse bias V is a low-pass of 1 / (1 + j w R C(V)).
// A name the diode does not use is named in a warning.
// The card also gives FC, where the capacitance leaves that curve for a
// straight line, and XTI, EG and TNOM of the temperature laws
// (ngspice-45.2, run 2026-11-29). KF and AF, of the flicker noise, are
// checked in test_noise_analysis.cpp.

#include <gtest/gtest.h>

#include <cmath>
#include <memory>
#include <numbers>
#include <sstream>
#include <string>

#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/spdlog.h>

#include "kirimaspice/devices/diode.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/ac_solver.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"

using namespace kirimaspice;

namespace {

// |v(a)| at frequency f of V1 (DC -2 V, AC 1) - 1 kohm - a - diode to ground
double ac_magnitude(const std::string& model, double f) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string("t\nV1 in 0 DC -2 AC 1\nR1 in a 1k\nD1 a 0 DM\n" + model +
                                      "\n.end\n");
    SimulationConfig config = parsed.config;
    config.ac.sweep_type = SimulationConfig::AC::SweepType::LIN;
    config.ac.start_freq = f;
    config.ac.stop_freq = f;
    config.ac.num_points = 1;
    solvers::ACSolver solver(*parsed.circuit, config);
    const auto result = solver.solve();
    EXPECT_EQ(result.status, ConvergenceStatus::SUCCESS);
    const NodeId a = parsed.circuit->get_node_id("a");
    return std::abs(result.frequency_points.at(0).solution.at(a - 1));
}

double expected_magnitude(double cjo, double vj, double m, double f) {
    const double c = cjo / std::pow(1.0 + 2.0 / vj, m);
    const double wrc = 2.0 * std::numbers::pi * f * 1e3 * c;
    return 1.0 / std::sqrt(1.0 + wrc * wrc);
}

}  // namespace

TEST(DiodeCard, JunctionCapacitanceFromTheCard) {
    const double f = 50e6;  // near the corner of 1 kohm and about 1 pF
    EXPECT_NEAR(ac_magnitude(".model DM D CJO=2p VJ=0.8 M=0.4", f),
                expected_magnitude(2e-12, 0.8, 0.4, f), 1e-6);
}

TEST(DiodeCard, AliasesAndDefaults) {
    const double f = 50e6;
    EXPECT_NEAR(ac_magnitude(".model DM D CJ0=2p PB=0.8 MJ=0.4", f),
                expected_magnitude(2e-12, 0.8, 0.4, f), 1e-6);
    // VJ 1 V and M 0.5 when the card does not give them
    EXPECT_NEAR(ac_magnitude(".model DM D CJO=2p", f), expected_magnitude(2e-12, 1.0, 0.5, f), 1e-6);
}

TEST(DiodeCard, UnusedNamesAreWarned) {
    std::ostringstream captured;
    auto sink = std::make_shared<spdlog::sinks::ostream_sink_mt>(captured);
    sink->set_pattern("%v");
    auto logger = std::make_shared<spdlog::logger>("diode_card", sink);
    logger->set_level(spdlog::level::warn);
    const auto previous = spdlog::default_logger();
    spdlog::set_default_logger(logger);
    parser::NetlistParser parser;
    parser.parse_string("t\nV1 a 0 1\nD1 a 0 DM AREA=2\n.model DM D IS=1e-14 FOO=3\n.end\n");
    spdlog::set_default_logger(previous);
    EXPECT_NE(captured.str().find("Diode model DM: foo is not used"), std::string::npos) << captured.str();
    EXPECT_NE(captured.str().find("D1: 'AREA=2' is not used"), std::string::npos) << captured.str();
}

TEST(DiodeCard, GminIsInParallelWithTheJunction) {
    // SPICE puts GMIN (1e-12 S) in parallel with the junction: 1 pA into a
    // node with 1 Tohm to ground and a diode (IS=1e-14) to 1 kohm gives
    // V(a) = 0.1128295 V in ngspice-47 (run 2026-11-21); without the GMIN
    // the junction alone takes 0.884 pA and V(a) is 0.116208 V
    parser::NetlistParser parser;
    auto parsed = parser.parse_string(
        "t\nI1 0 a 1p\nR1 a 0 1T\nD1 a b DM\nR2 b 0 1k\n.model DM D IS=1e-14\n.end\n");
    solvers::DCSolver solver(*parsed.circuit, parsed.config);
    DenseVector x;
    SolverStats stats;
    ASSERT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS);
    EXPECT_NEAR(x[parsed.circuit->get_node_id("a") - 1], 0.1128295, 2e-7);
}

TEST(DiodeCard, TransitTimeGivesTheDiffusionCapacitance) {
    // TT stores the charge TT I, a capacitance TT gd in parallel with the
    // junction: 0.65 V through 100 ohm into IS = 1e-14, TT = 10 ns, at 1 MHz
    // gives v(a) = 0.4805643 - 0.0156688j in ngspice-47 (run 2026-11-21)
    parser::NetlistParser parser;
    auto parsed = parser.parse_string(
        "t\nV1 in 0 DC 0.65 AC 1\nR1 in a 100\nD1 a 0 DM\n.model DM D IS=1e-14 TT=10n\n.end\n");
    SimulationConfig config = parsed.config;
    config.ac.sweep_type = SimulationConfig::AC::SweepType::LIN;
    config.ac.start_freq = 1e6;
    config.ac.stop_freq = 1e6;
    config.ac.num_points = 1;
    solvers::ACSolver solver(*parsed.circuit, config);
    const auto result = solver.solve();
    ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
    const auto v = result.frequency_points.at(0).solution.at(parsed.circuit->get_node_id("a") - 1);
    EXPECT_NEAR(v.real(), 0.4805643, 1e-5);
    EXPECT_NEAR(v.imag(), -0.0156688, 1e-6);
}

namespace {

double reverse_current(double v, const std::string& card) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string("t\nV1 a 0 " + std::to_string(v) + "\nD1 a 0 DM\n" + card + "\n.end\n");
    solvers::DCSolver solver(*parsed.circuit, parsed.config);
    DenseVector x;
    SolverStats stats;
    EXPECT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS) << v;
    return x.empty() ? 0.0 : x.back();  // I(V1), the last unknown
}

}  // namespace

TEST(DiodeCard, BreakdownFollowsBvAndIbv) {
    // BV and IBV: the diode carries IBV at -BV, and the current rises by e
    // every N Vt below it (ngspice-47's DC sweep, run 2026-11-21)
    const std::string card = ".model DM D IS=1e-14 BV=5 IBV=1e-3";
    const struct { double v, i; } points[] = {
        {-5.3, 1.089585e+02}, {-5.1, 4.776250e-02}, {-5.0, 1.000000e-03},
        {-4.9, 2.093693e-05}, {-4.7, 9.182503e-09},
    };
    for (const auto& p : points) {
        EXPECT_NEAR(reverse_current(p.v, card), p.i, 2e-4 * p.i) << p.v;
    }
    // With N = 1.5 the rise is e every 1.5 Vt: 1.316411e-02 A at -5.1 V
    EXPECT_NEAR(reverse_current(-5.1, ".model DM D IS=1e-14 BV=5 IBV=1e-3 N=1.5"), 1.316411e-02,
                2e-4 * 1.316411e-02);
}

TEST(DiodeCard, SeriesResistanceSitsBeforeTheJunction) {
    // RS between the anode and an internal node, the junction between that
    // node and the cathode, as in SPICE: 0.8 V across IS = 1e-14, RS = 10
    // ohm drives 8.84890 mA with 0.711511 V on the junction (ngspice-47,
    // run 2026-11-21); without RS the junction alone would take 0.27 A
    parser::NetlistParser parser;
    auto parsed = parser.parse_string("t\nV1 a 0 0.8\nD1 a 0 DM\n.model DM D IS=1e-14 RS=10\n.end\n");
    solvers::DCSolver solver(*parsed.circuit, parsed.config);
    DenseVector x;
    SolverStats stats;
    ASSERT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS);
    EXPECT_NEAR(-x.back(), 8.84890e-3, 1e-7);  // ngspice-47 prints 6 digits
    EXPECT_NEAR(x[parsed.circuit->get_node_id("d1#internal") - 1], 0.711511, 1e-6);
}

namespace {

// v(a) at the frequency f of the netlist's AC analysis
Complex ac_voltage_at_a(const std::string& netlist, double f) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string(netlist);
    SimulationConfig config = parsed.config;
    config.ac.sweep_type = SimulationConfig::AC::SweepType::LIN;
    config.ac.start_freq = config.ac.stop_freq = f;
    config.ac.num_points = 1;
    solvers::ACSolver solver(*parsed.circuit, config);
    const auto result = solver.solve();
    EXPECT_EQ(result.status, ConvergenceStatus::SUCCESS);
    return result.frequency_points.at(0).solution.at(parsed.circuit->get_node_id("a") - 1);
}

}  // namespace

TEST(DiodeCard, CapacitanceAboveFcVjLeavesTheCurveWithItsSlope) {
    // From FC VJ on (FC 0.5), SPICE's depletion capacitance is the straight
    // line CJO / (1 - FC)^(1 + M) (1 - FC (1 + M) + M V/VJ), which leaves
    // CJO (1 - V/VJ)^-M at FC VJ with its slope there. For CJO 1 pF, VJ 1 V
    // and M 0.5 at 0.8 V: 1 pF / 0.5^1.5 x 0.65 = 1.838478 pF, and
    // ngspice-45.2 gives @d1[cd] = 1.838478e-12 (run 2026-11-29). With the
    // slope M C(FC VJ)/VJ, half of it, the capacitance would be 1.6263 pF.
    devices::Diode d(1, "D1", 1, 0, 1e-14, 1.0, 1e-12, 1.0, 0.5);
    EXPECT_NEAR(d.get_junction_capacitance(0.8), 1.838478e-12, 1e-18);
    const double h = 1e-6;
    const double below =
        (d.get_junction_capacitance(0.5) - d.get_junction_capacitance(0.5 - h)) / h;
    const double above =
        (d.get_junction_capacitance(0.5 + h) - d.get_junction_capacitance(0.5)) / h;
    EXPECT_NEAR(below, 0.5e-12 / std::pow(0.5, 1.5), 1e-17);  // M CJO / VJ (1 - FC)^-(1 + M)
    EXPECT_NEAR(above, below, 1e-17);

    // Through the AC analysis: 0.8 V through 100 kohm at 1 MHz, with
    // IS = 1e-22 A so that the junction's conductance (1.04e-7 S) is small
    // beside w C. ngspice-45.2 gives v(a) = 4.290920e-01 - 4.90480e-01j
    // (run 2026-11-29); with 1.6263 pF it would be 0.489329 - 0.494841j.
    const Complex v = ac_voltage_at_a(
        "t\nV1 in 0 DC 0.8 AC 1\nR1 in a 100k\nD1 a 0 DM\n"
        ".model DM D IS=1e-22 CJO=1p VJ=1 M=0.5\n.end\n",
        1e6);
    EXPECT_NEAR(v.real(), 4.290920e-01, 2e-6);
    EXPECT_NEAR(v.imag(), -4.90480e-01, 2e-6);
}

namespace {

// The diode D1 of a netlist with the card of DM
std::shared_ptr<devices::Diode> diode_of(const std::string& card) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string("t\nV1 a 0 1\nD1 a 0 DM\n" + card + "\n.end\n");
    return std::dynamic_pointer_cast<devices::Diode>(parsed.circuit->get_device("D1"));
}

}  // namespace

TEST(DiodeCard, FcFromTheCard) {
    // FC is where the straight line leaves the curve, FC VJ. ngspice-45.2's
    // @d1[cd] for CJO 1 pF, VJ 1 V and M 0.5 (run 2026-11-29), which are the
    // values of CJO / (1 - FC)^1.5 (1 - 1.5 FC + 0.5 V) above FC VJ and of
    // CJO / sqrt(1 - V) below it:
    //   at 0.8 V   FC 0: 1.400000e-12, FC 0.3: 1.622096e-12,
    //              FC 0.95, the curve: 2.236068e-12, FC -0.2: 1.293234e-12
    //   at 0.97 V  FC 0.96: 5.625000e-12
    //   at 1.2 V   FC 0.99: 1.150000e-10
    const struct {
        const char* fc;
        double v, c;
    } points[] = {
        {"0", 0.8, 1.400000e-12},    {"0.3", 0.8, 1.622096e-12},   {"0.95", 0.8, 2.236068e-12},
        {"-0.2", 0.8, 1.293234e-12}, {"0.96", 0.97, 5.625000e-12}, {"0.99", 1.2, 1.150000e-10},
    };
    for (const auto& p : points) {
        const auto d = diode_of(std::string(".model DM D CJO=1p VJ=1 M=0.5 FC=") + p.fc);
        ASSERT_NE(d, nullptr);
        EXPECT_NEAR(d->get_junction_capacitance(p.v), p.c, 1e-6 * p.c) << p.fc;
    }
    // 0.5 when the card does not give it
    EXPECT_EQ(diode_of(".model DM D CJO=1p")->forward_bias_coefficient(), 0.5);
    EXPECT_EQ(diode_of(".model DM D CJO=1p FC=0.3")->get_parameter("FC").value(), 0.3);
}

TEST(DiodeCard, FcFromOneOnIsAnError) {
    // At FC = 1 the line would leave the curve at VJ, where the curve has
    // no value; ngspice-45.2 takes the card and gives NaN above VJ
    // (FC=1.5 at 1.2 V, run 2026-11-29)
    for (const char* fc : {"1", "1.5"}) {
        try {
            diode_of(std::string(".model DM D CJO=1p FC=") + fc);
            ADD_FAILURE() << "no error for FC=" << fc;
        } catch (const std::exception& e) {
            EXPECT_NE(std::string(e.what()).find("Diode model DM: FC must be below 1"),
                      std::string::npos)
                << e.what();
        }
    }
    devices::Diode d(1, "D1", 1, 0);
    EXPECT_FALSE(d.set_parameter("FC", 1.0));
    EXPECT_EQ(d.forward_bias_coefficient(), 0.5);
}

TEST(DiodeCard, XtiEgAndTnomFromTheCard) {
    // 0.5 V across a diode of IS=1e-14 N=1.2 CJO=1p VJ=0.8 M=0.4, with what
    // the card and the netlist add: ngspice-45.2's @d1[id] and @d1[cd] (run
    // 2026-11-29). TNOM is the temperature of the card's values, so with
    // TNOM=50 and no temperature given the diode is at 27 C with an IS given
    // at 50 C, and at 50 C the capacitance is the card's again. EG enters IS(T)
    // only: at 77 C the capacitance is the same with EG=0.69, since VJ(T)
    // and CJO(T) take the band gap of silicon.
    // The currents differ from ngspice-45.2's by 6e-6 at most. 5.5e-6 of
    // that is in the thermal voltage at 27 C: by hand the first current is
    // 9.912792e-08 with the 2019 values of k and q, which this program
    // takes, and 9.912846e-08 with those of 2014.
    const struct {
        const char* card;
        const char* line;
        double id, cd;
    } cases[] = {
        {"", "", 9.912846e-08, 1.451459e-12},
        {"TNOM=50", "", 6.465713e-09, 1.396625e-12},
        {"TNOM=50", ".options temp=50", 3.149583e-08, 1.451459e-12},
        {"", ".options temp=77", 2.411571e-06, 1.598959e-12},
        {"EG=0.69", ".options temp=77", 3.492341e-07, 1.598959e-12},
        {"XTI=2", ".options temp=77", 2.120981e-06, 1.598959e-12},
        {"EG=0.69 XTI=2 TNOM=50", ".options temp=77", 5.581397e-08, 1.521846e-12},
        {"EG=0.69", ".options temp=-20", 2.078340e-08, 1.335717e-12},
    };
    for (const auto& c : cases) {
        SCOPED_TRACE(std::string(c.card) + " " + c.line);
        parser::NetlistParser parser;
        auto parsed = parser.parse_string(
            std::string(
                "t\nV1 a 0 0.5\nD1 a 0 DM\n.model DM D IS=1e-14 N=1.2 CJO=1p VJ=0.8 M=0.4 ") +
            c.card + "\n" + c.line + "\n.end\n");
        solvers::DCSolver solver(*parsed.circuit, parsed.config);
        DenseVector x;
        SolverStats stats;
        ASSERT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS);
        EXPECT_NEAR(-x.back(), c.id, 2e-5 * c.id);  // I(V1), the last unknown
        const auto d = std::dynamic_pointer_cast<devices::Diode>(parsed.circuit->get_device("D1"));
        ASSERT_NE(d, nullptr);
        EXPECT_NEAR(d->get_junction_capacitance(0.5), c.cd, 1e-5 * c.cd);
    }
}

TEST(DiodeCard, NamesTheDiodeReadsAreNotWarned) {
    std::ostringstream captured;
    auto sink = std::make_shared<spdlog::sinks::ostream_sink_mt>(captured);
    sink->set_pattern("%v");
    auto logger = std::make_shared<spdlog::logger>("diode_card_read", sink);
    logger->set_level(spdlog::level::warn);
    const auto previous = spdlog::default_logger();
    spdlog::set_default_logger(logger);
    parser::NetlistParser parser;
    parser.parse_string(
        "t\nV1 a 0 1\nD1 a 0 DM\n"
        ".model DM D IS=1e-14 N=1 CJO=1p VJ=1 M=0.5 RS=1 TT=1n BV=5 IBV=1m "
        "FC=0.4 XTI=2 EG=0.69 TNOM=50 KF=1e-16 AF=1.2\n.end\n");
    spdlog::set_default_logger(previous);
    EXPECT_EQ(captured.str().find("is not used"), std::string::npos) << captured.str();
}
