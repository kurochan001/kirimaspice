// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The parameters of a bipolar card beyond those of test_bjt_card.cpp: NKF,
// IBE and IBC, the laws and coefficients of the temperature, and the areas of
// the three terminals. The equations and names are those of the ngspice
// manual (section 7.3.3). The reference values are of ngspice-47 (run
// 2026-12-25 with reltol=1e-9 abstol=1e-18 gmin=1e-18 vntol=1e-12). Where a
// parameter only multiplies another one, a transistor is compared with one
// whose card has the products.

#include <gtest/gtest.h>

#include <cmath>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/spdlog.h>

#include "kirimaspice/core/constants.hpp"
#include "kirimaspice/devices/bjt_npn.hpp"
#include "kirimaspice/devices/bjt_pnp.hpp"
#include "kirimaspice/devices/resistor.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"

using namespace kirimaspice;

namespace {

const std::string kCurrents = "IS=2e-16 BF=120 BR=3 VAF=60 VAR=12 IKF=20m IKR=5m ISE=1e-14 NE=1.6 ISC=2e-14 NC=1.8 ";

parser::NetlistParseResult parse(const std::string& type, const std::string& card, const std::string& line = "",
                                 const std::string& more = "") {
    parser::NetlistParser parser;
    return parser.parse_string("t\nV1 c 0 1\nQ1 c b 0 s QM " + line + "\n.model QM " + type + " " + card + "\n" +
                               more + ".end\n");
}

template <typename Bjt = devices::BJT_NPN>
std::shared_ptr<Bjt> transistor(const std::string& card, const std::string& line = "", double celsius = 27.0) {
    const bool npn = std::is_same_v<Bjt, devices::BJT_NPN>;
    auto found = std::dynamic_pointer_cast<Bjt>(parse(npn ? "NPN" : "PNP", card, line).circuit->get_device("Q1"));
    if (!found) throw std::runtime_error("no transistor");
    found->set_temperature(core::celsius_to_kelvin(celsius));
    found->set_junction_gmin(1e-18);
    return found;
}

std::string warnings_of(const std::string& card, const std::string& line = "") {
    std::ostringstream captured;
    auto sink = std::make_shared<spdlog::sinks::ostream_sink_mt>(captured);
    sink->set_pattern("%v");
    auto logger = std::make_shared<spdlog::logger>("bjt_parameters", sink);
    logger->set_level(spdlog::level::warn);
    const auto previous = spdlog::default_logger();
    spdlog::set_default_logger(logger);
    parse("NPN", card, line);
    spdlog::set_default_logger(previous);
    return captured.str();
}

template <typename Action>
std::string error_of(const Action& action) {
    try {
        action();
    } catch (const std::exception& e) {
        return e.what();
    }
    return "";
}

// The two transistors have the same currents, charges and base resistance
template <typename Bjt>
void expect_same(const Bjt& a, const Bjt& b) {
    const auto near = [](double x, double y, const char* what) {
        EXPECT_NEAR(x, y, 1e-11 * std::abs(y)) << what;
    };
    const double p = std::is_same_v<Bjt, devices::BJT_NPN> ? 1.0 : -1.0;
    for (const auto& [vbe, vbc] : {std::pair{0.72, -2.0}, {0.7, 0.62}, {-0.5, 0.7}, {-1.0, -3.0}}) {
        SCOPED_TRACE(std::to_string(vbe) + " " + std::to_string(vbc));
        const auto i = a.currents(vbe, vbc), j = b.currents(vbe, vbc);
        near(i.ic, j.ic, "Ic");
        near(i.ib, j.ib, "Ib");
        near(a.get_base_resistance(vbe, vbc), b.get_base_resistance(vbe, vbc), "RB");
        // Ground, then every node of the circuit: c, b and the internal ones,
        // of which only the terminals of the transistor count
        DenseVector v(12);
        const auto& nodes = a.nodes();
        for (std::size_t k = 0; k < v.size(); ++k) v[k] = 0.0;
        v[nodes[0]] = p * (vbe - vbc);
        v[nodes[1]] = p * vbe;
        v[nodes.back()] = p * 0.3;  // the substrate, forward biased at some of these points
        std::vector<double> q, r;
        a.append_charges(v, q);
        b.append_charges(v, r);
        ASSERT_EQ(q.size(), r.size());
        for (std::size_t k = 0; k < q.size(); ++k) near(q[k], r[k], "charge");
    }
}

struct Point {
    double vbe, vbc, ic, ib;
};
struct Reference {
    std::string type, card;
    double celsius;
    std::vector<Point> points;
};

}  // namespace

TEST(BjtParameters, CurrentsOfNgspice47) {
    const std::vector<Reference> references = {
        {"NPN", "", 27.0, {
            {0.7, -2, 0.0001099518, 1.16688e-06},
            {0.8, -1, 0.004212025, 4.762395e-05},
            {0.75, 0.6, 0.0006972674, 8.073246e-06},
            {-0.4, 0.7, -0.000151219, 3.787005e-05},
            {-2, -3, 2.006957e-14, -3.007311e-14}}},
        {"NPN", "NKF=0.7", 27.0, {
            {0.7, -2, 0.0001097038, 1.16688e-06},
            {0.8, -1, 0.003852218, 4.762395e-05},
            {0.75, 0.6, 0.0006866161, 8.073246e-06},
            {-0.4, 0.7, -0.0001502135, 3.787005e-05},
            {-2, -3, 2.006957e-14, -3.007311e-14}}},
        {"PNP", "NK=0.35", 27.0, {
            {0.7, -2, 0.0001101378, 1.16688e-06},
            {0.8, -1, 0.00448844, 4.762395e-05},
            {0.75, 0.6, 0.0007052636, 8.073246e-06},
            {-0.4, 0.7, -0.0001519734, 3.787005e-05},
            {-2, -3, 2.006957e-14, -3.007311e-14}}},
        {"NPN", "IBE=1e-16 IBC=5e-16 NF=1.05 NR=1.1", 85.0, {
            {0.7, -2, 0.0002867923, 4.0242e-06},
            {0.8, -1, 0.004927679, 6.608071e-05},
            {0.75, 0.6, 0.001185595, 2.301615e-05},
            {-0.4, 0.7, -0.0005194604, 0.0001351852},
            {-2, -3, 1.820383e-12, -2.498495e-12}}},
        {"NPN", "TREF=60 XTB=1.2", 85.0, {
            {0.7, -2, 2.547112e-05, 2.811682e-07},
            {0.8, -1, 0.0006147175, 5.719821e-06},
            {0.75, 0.6, 0.0001205198, 1.551367e-06},
            {-0.4, 0.7, -3.46085e-05, 8.021762e-06},
            {-2, -3, 9.378606e-14, -1.505412e-13}}},
        {"NPN", "TLEV=1 XTB=4m", 85.0, {
            {0.7, -2, 0.002199244, 1.822553e-05},
            {0.8, -1, 0.02581616, 0.0004430199},
            {0.75, 0.6, 0.008020017, 0.0001158752},
            {-0.4, 0.7, -0.00255512, 0.0006794278},
            {-2, -3, 1.131305e-12, -2.003998e-12}}},
        {"PNP", "TLEV=3 TIS1=-3m TIS2=1u TISE1=-2m TISE2=1u TISC1=-1m TISC2=-1u XTB=1.5", 85.0, {
            {0.7, -2, 0.0006383314, 6.175515e-06},
            {0.8, -1, 0.01054764, 0.000147986},
            {0.75, 0.6, 0.002718896, 3.879477e-05},
            {-0.4, 0.7, -0.0008418193, 0.0002254179},
            {-2, -3, 1.703885e-13, -5.486667e-13}}},
        {"NPN", "TLEV=3 IBE=1e-16 IBC=5e-16 TIS1=-2m", 85.0, {
            {0.7, -2, 4.944199e-05, 4.379866e-07},
            {0.8, -1, 0.00116225, 1.092743e-05},
            {0.75, 0.6, 0.0002246178, 4.934221e-06},
            {-0.4, 0.7, -0.0002773837, 7.030658e-05},
            {-2, -3, 5.74249e-14, -3.999029e-14}}},
        {"NPN", "TBF1=3m TBF2=10u TBR1=2m TBR2=20u XTB=1.2 TVAF1=2m TVAF2=10u TVAR1=-1m TVAR2=10u "
         "TIKF1=-3m TIKF2=10u TIKR1=2m TIKR2=10u TNF1=200u TNF2=0.1u TNR1=100u TNR2=0.1u TNE1=300u "
         "TNE2=0.1u TNC1=200u TNC2=0.1u", 85.0, {
            {0.7, -2, 0.001690234, 1.422591e-05},
            {0.8, -1, 0.02002371, 0.000332897},
            {0.75, 0.6, 0.006202412, 9.297759e-05},
            {-0.4, 0.7, -0.002345875, 0.0006159992},
            {-2, -3, 1.131775e-12, -2.001592e-12}}},
    };
    const auto check = [](const auto& q, const Point& p) {
        const auto i = q->currents(p.vbe, p.vbc);
        EXPECT_NEAR(i.ic, p.ic, 3e-5 * std::abs(p.ic)) << p.vbe << " " << p.vbc;
        EXPECT_NEAR(i.ib, p.ib, 3e-5 * std::abs(p.ib)) << p.vbe << " " << p.vbc;
    };
    for (const auto& r : references) {
        SCOPED_TRACE(r.type + " " + r.card);
        for (const auto& p : r.points) {
            if (r.type == "NPN") check(transistor(kCurrents + r.card, "", r.celsius), p);
            else check(transistor<devices::BJT_PNP>(kCurrents + r.card, "", r.celsius), p);
        }
    }
}

// T1 and T2 of a parameter P give P (1 + T1 dT + T2 dT^2), and with TLEVC = 1
// the capacitances and potentials follow straight lines: a transistor at 85 C
// is one whose card has these values with TNOM = 85. TLEV = 3 without
// coefficients of its own keeps IS, ISE, ISC, BF and BR as they are.
TEST(BjtParameters, CoefficientsMultiplyTheParameters) {
    const double rise = 58.0;
    const auto at = [&](const char* name, double value, double first, double second) {
        std::ostringstream out;
        out.precision(17);
        out << name << "=" << value * (1.0 + rise * (first + rise * second)) << " ";
        return out.str();
    };
    const std::string same = "IS=2e-16 ISE=1e-14 ISC=2e-14 TLEV=3 TLEVC=1 FC=0.6 XCJC=0.7 VTF=3 XTF=2 ";
    const std::string card = same +
        "BF=120 TBF1=3m TBF2=10u BR=3 TBR1=2m TBR2=20u NF=1.01 TNF1=200u TNF2=0.1u NR=1.02 TNR1=100u TNR2=0.2u "
        "NE=1.6 TNE1=300u TNE2=0.3u NC=1.8 TNC1=400u TNC2=0.4u VAF=60 TVAF1=2m TVAF2=11u VAR=12 TVAR1=-1m TVAR2=12u "
        "IKF=20m TIKF1=-3m TIKF2=13u IKR=5m TIKR1=2.5m TIKR2=14u RB=80 TRB1=3.5m TRB2=15u RBM=15 TRBM1=4m TRBM2=16u "
        "IRB=40u TIRB1=1.5m TIRB2=17u TF=200p TTF1=4.5m TTF2=18u ITF=15m TITF1=-2m TITF2=19u TR=10n TTR1=5m TTR2=21u "
        "CJE=2p CTE=1m VJE=0.8 TVJE=1.1m MJE=0.35 TMJE1=1.2m TMJE2=1u CJC=1p CTC=2m VJC=0.65 TVJC=1.3m MJC=0.4 "
        "TMJC1=-1.4m TMJC2=2u CJS=1.5p CTS=3m VJS=0.6 TVJS=0.5m MJS=0.3 TMJS1=1.6m TMJS2=3u";
    const std::string scaled = same + "TNOM=85 " + at("BF", 120, 3e-3, 10e-6) + at("BR", 3, 2e-3, 20e-6) +
        at("NF", 1.01, 200e-6, 0.1e-6) + at("NR", 1.02, 100e-6, 0.2e-6) + at("NE", 1.6, 300e-6, 0.3e-6) +
        at("NC", 1.8, 400e-6, 0.4e-6) + at("VAF", 60, 2e-3, 11e-6) + at("VAR", 12, -1e-3, 12e-6) +
        at("IKF", 20e-3, -3e-3, 13e-6) + at("IKR", 5e-3, 2.5e-3, 14e-6) + at("RB", 80, 3.5e-3, 15e-6) +
        at("RBM", 15, 4e-3, 16e-6) + at("IRB", 40e-6, 1.5e-3, 17e-6) + at("TF", 200e-12, 4.5e-3, 18e-6) +
        at("ITF", 15e-3, -2e-3, 19e-6) + at("TR", 10e-9, 5e-3, 21e-6) + at("CJE", 2e-12, 1e-3, 0) +
        at("VJE", 0.8, -1.1e-3 / 0.8, 0) + at("MJE", 0.35, 1.2e-3, 1e-6) + at("CJC", 1e-12, 2e-3, 0) +
        at("VJC", 0.65, -1.3e-3 / 0.65, 0) + at("MJC", 0.4, -1.4e-3, 2e-6) + at("CJS", 1.5e-12, 3e-3, 0) +
        at("VJS", 0.6, -0.5e-3 / 0.6, 0) + at("MJS", 0.3, 1.6e-3, 3e-6);
    expect_same(*transistor(card, "", 85.0), *transistor(scaled, "", 85.0));
    expect_same(*transistor<devices::BJT_PNP>(card, "", 85.0), *transistor<devices::BJT_PNP>(scaled, "", 85.0));
}

// The laws of SPICE for the potential and the capacitance leave no room for
// CTE and TVJE, and TLEVC = 1 none for EG: each is used in its own law only
TEST(BjtParameters, TlevcChoosesTheLawOfTheCapacitances) {
    const std::string card = "CJE=2p VJE=0.8 MJE=0.35 ";
    const auto cbe = [&](const std::string& more) { return transistor(card + more, "", 85.0)->capacitances(-1.0, -1.0).cbe; };
    EXPECT_EQ(cbe("CTE=1m TVJE=1m"), cbe(""));
    EXPECT_NEAR(cbe("TLEVC=1"), transistor(card)->capacitances(-1.0, -1.0).cbe, 1e-27);
    EXPECT_NEAR(cbe("TLEVC=1 CTE=1m"), 1.058 * transistor(card)->capacitances(-1.0, -1.0).cbe, 1e-26);
}

// RE and RC are resistors beside the transistor: TRE1, TRE2, TRC1, TRC2 with
// TNOM of the card, and the emitter's AREA and M for both
TEST(BjtParameters, EmitterAndCollectorResistances) {
    auto parsed = parse("NPN", "RE=2 RC=30 TRE1=4m TRE2=10u TRC=5m TNOM=50", "AREA=2 AREAB=7 AREAC=9 M=3");
    const auto resistance = [&](const std::string& name) {
        auto r = std::dynamic_pointer_cast<devices::Resistor>(parsed.circuit->get_device(name));
        if (!r) throw std::runtime_error("no " + name);
        r->set_temperature(core::celsius_to_kelvin(80.0));
        return r->resistance();
    };
    EXPECT_NEAR(resistance("Q1#re"), 2.0 / 6.0 * (1.0 + 4e-3 * 30.0 + 10e-6 * 900.0), 1e-12);
    EXPECT_NEAR(resistance("Q1#rc"), 30.0 / 6.0 * (1.0 + 5e-3 * 30.0), 1e-12);
}

// AREAB is the area of the base-collector junction of a vertical transistor
// and AREAC that of its substrate; a lateral transistor has them the other way
// round. IBC, ISC and CJC have the first, CJS the second, all others AREA.
TEST(BjtParameters, AreasOfTheJunctions) {
    const auto card = [](double e, double bc, double s, const std::string& more) {
        std::ostringstream out;
        out.precision(17);
        out << more << " BF=120 BR=3 VAF=60 VAR=12 NF=1.05 TF=200p TR=10n XTF=2 IS=" << 2e-16 * e << " IBE=" << 1e-16 * e
            << " IBC=" << 5e-16 * bc << " ISE=" << 1e-14 * e << " ISC=" << 2e-14 * bc << " IKF=" << 20e-3 * e
            << " IKR=" << 5e-3 * e << " ITF=" << 15e-3 * e << " RB=" << 80 / e << " RBM=" << 15 / e << " IRB=" << 40e-6 * e
            << " CJE=" << 2e-12 * e << " CJC=" << 1e-12 * bc << " CJS=" << 1.5e-12 * s;
        return out.str();
    };
    const std::string areas = "AREA=2 AREAB=3 AREAC=5 M=2";
    expect_same(*transistor(card(1, 1, 1, ""), areas), *transistor(card(4, 6, 10, "")));
    expect_same(*transistor(card(1, 1, 1, "SUBS=-1"), areas), *transistor(card(4, 10, 6, "SUBS=-1")));
    using Pnp = devices::BJT_PNP;
    expect_same(*transistor<Pnp>(card(1, 1, 1, ""), areas), *transistor<Pnp>(card(4, 10, 6, "")));
    expect_same(*transistor<Pnp>(card(1, 1, 1, "SUBS=1"), areas), *transistor<Pnp>(card(4, 6, 10, "SUBS=1")));
    // Without AREAB and AREAC all three are AREA
    expect_same(*transistor(card(1, 1, 1, ""), "AREA=2.5"), *transistor(card(2.5, 2.5, 2.5, "")));
}

// A transistor without IBC has one IS for both directions of the transport
// current, so IS has AREA in both junctions
TEST(BjtParameters, IsHasTheEmittersAreaInBothJunctions) {
    expect_same(*transistor("IS=2e-16", "AREA=3 AREAB=7"), *transistor("IS=6e-16"));
}

// ISS has AREA with IS alone, and the area of the substrate with IBE and IBC
TEST(BjtParameters, AreaOfTheSubstrateJunction) {
    const auto substrate_current = [](const std::string& card, const std::string& line) {
        parser::NetlistParser parser;
        auto parsed = parser.parse_string("t\nVs s 0 0.5\nQ1 0 0 0 s QM " + line + "\n.model QM NPN ISS=1e-15 " + card +
                                          "\n.options gmin=1e-20\n.end\n");
        parsed.config.temperature = 300.15;
        solvers::DCSolver solver(*parsed.circuit, parsed.config);
        DenseVector solution;
        SolverStats stats;
        EXPECT_EQ(solver.solve(solution, stats), ConvergenceStatus::SUCCESS);
        return -solver.get_branch_current("Vs").value_or(0.0);
    };
    const double one = 1e-15 * std::expm1(0.5 / core::compute_thermal_voltage(300.15));
    EXPECT_NEAR(substrate_current("", "AREA=2 AREAC=5"), 2.0 * one, 1e-6 * one);
    EXPECT_NEAR(substrate_current("IBE=1e-16 IBC=1e-16", "AREA=2 AREAC=5"), 5.0 * one, 1e-6 * one);
}

TEST(BjtParameters, IbeAndIbcActOnlyTogether) {
    const std::string card = kCurrents + "IBE=1e-15";
    EXPECT_NE(warnings_of(card).find("ibe without ibc is not used"), std::string::npos) << warnings_of(card);
    EXPECT_NE(warnings_of(kCurrents + "IBC=1e-15").find("ibc without ibe is not used"), std::string::npos);
    EXPECT_EQ(warnings_of(card + " IBC=1e-15"), "");
    expect_same(*transistor(card), *transistor(kCurrents));
}

TEST(BjtParameters, ValuesThatTheModelCannotTakeAreErrors) {
    const auto card_error = [](const std::string& card) { return error_of([&] { parse("NPN", card); }); };
    EXPECT_NE(card_error("NKF=0").find("NKF must be above 0"), std::string::npos) << card_error("NKF=0");
    EXPECT_NE(card_error("TLEV=2").find("TLEV must be 0, 1 or 3"), std::string::npos) << card_error("TLEV=2");
    EXPECT_NE(card_error("TLEVC=2").find("TLEVC must be 0 or 1"), std::string::npos) << card_error("TLEVC=2");
    EXPECT_NE(card_error("LEVEL=4").find("LEVEL=4 is not implemented"), std::string::npos) << card_error("LEVEL=4");
    EXPECT_EQ(warnings_of("LEVEL=1") + warnings_of("LEVEL=2"), "");
    const auto hot = [](const std::string& card) { return error_of([&] { transistor(card, "", 127.0); }); };
    EXPECT_NE(hot("IKF=1m TIKF1=-20m").find("BJT Q1: IKF is not above 0 at 400.15"), std::string::npos) << hot("IKF=1m TIKF1=-20m");
    EXPECT_NE(hot("TLEVC=1 CJC=1p TVJC=10m").find("CJC or its potential"), std::string::npos);
    EXPECT_NE(hot("TLEV=1 XTB=-10m").find("BF is not above 0"), std::string::npos);
    EXPECT_EQ(hot("TIKF1=-20m"), "");  // IKF is infinite
}

// The names of the card, for the area 1, are also those of .STEP, .SENS and
// Monte Carlo; a value that is refused leaves the transistor as it was
TEST(BjtParameters, SetAndGetByName) {
    auto q = transistor(kCurrents, "AREA=2", 85.0);
    ASSERT_TRUE(q->set_parameter("NKF", 0.7));
    ASSERT_TRUE(q->set_parameter("tikf1", -2e-3));
    ASSERT_TRUE(q->set_parameter("ISC", 3e-14));
    EXPECT_EQ(q->get_parameter("nk"), 0.7);
    EXPECT_EQ(q->get_parameter("ISC"), 3e-14);
    EXPECT_EQ(q->get_parameter("IBE"), 2e-16);  // IS
    std::string card = kCurrents + "NKF=0.7 TIKF1=-2m";
    card.replace(card.find("ISC=2e-14"), 9, "ISC=3e-14");
    expect_same(*q, *transistor(card, "AREA=2", 85.0));
    EXPECT_FALSE(q->set_parameter("TIKF1", -1.0));  // IKF would be negative at 85 C
    EXPECT_FALSE(q->set_parameter("NKF", 0.0));
    EXPECT_FALSE(q->set_parameter("RC", 5.0));  // a resistor beside the transistor
    EXPECT_FALSE(q->get_parameter("TNOM").has_value());
    expect_same(*q, *transistor(card, "AREA=2", 85.0));
}
