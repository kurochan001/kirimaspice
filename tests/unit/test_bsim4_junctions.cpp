// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The junction capacitances of BSIM4 (BSIM4Core::compute_capacitances): the
// bottom junction of area A has CJ A / (1 + Vr / PB)^MJ at the reverse bias
// Vr, for N and P alike, and the drain's parameters that the card does not
// give are the source's (bsim4_params_from_model). A source fed through
// 1 kOhm, with the device off and its other capacitances 0, has
// C = Im(1 / V(s)) / (omega R). ngspice-47 gives the same capacitances for
// these netlists (run on 2026-11-15).

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <map>
#include <string>
#include <vector>

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/devices/bsim4_core.hpp"
#include "kirimaspice/devices/mosfet_bsim4_params.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/ac_solver.hpp"

using namespace kirimaspice;

namespace {

const std::string kCard =
    " level=14 version=4.8.3 toxe=3e-9 u0=0.067 vsat=8e4 cgso=0 cgdo=0 cgbo=0 cf=0";

Real capacitance_at_s(const std::string& netlist_body) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string("t\nVIN in 0 DC 0 AC 1\nR1 in s 1k\n" + netlist_body +
                                      "\n.ac lin 1 1Meg 1Meg\n.end\n");
    solvers::ACSolver solver(*parsed.circuit, parsed.config);
    const auto ac = solver.solve();
    EXPECT_EQ(ac.status, ConvergenceStatus::SUCCESS);
    const Complex v = ac.frequency_points.at(0).solution[parsed.circuit->get_node_id("s") - 1];
    return (1.0 / v).imag() / (2.0 * M_PI * 1e6 * 1e3);
}

}  // namespace

// 1e-3 F/m^2 over 1e-10 m^2, 1 V reverse, PB 0.8 V, MJ 0.5: N with its bulk
// at -1 V, P with its bulk at +1 V
TEST(Bsim4Junctions, SourceJunctionOfNAndP) {
    const Real expected = 1e-13 / std::sqrt(1.0 + 1.0 / 0.8);
    const std::string junction = " cjs=1e-3 mjs=0.5 pbs=0.8 cjsws=0 cjswgs=0";
    EXPECT_NEAR(capacitance_at_s("VB b 0 DC -1\nM1 0 0 s b m L=1u W=10u AS=1e-10\n.model m nmos" +
                                 kCard + " vth0=0.5" + junction),
                expected, 1e-6 * expected);
    EXPECT_NEAR(capacitance_at_s("VB b 0 DC 1\nM1 0 0 s b m L=1u W=10u AS=1e-10\n.model m pmos" +
                                 kCard + " vth0=-0.5" + junction),
                expected, 1e-6 * expected);
}

// The drain junction of a card that gives only the source's: MJS 0.4
TEST(Bsim4Junctions, DrainTakesTheSourceParameters) {
    const Real expected = 1e-13 / std::pow(1.0 + 1.0 / 0.8, 0.4);
    EXPECT_NEAR(capacitance_at_s("VB b 0 DC -1\nM1 s 0 0 b m L=1u W=10u AD=1e-10\n.model m nmos" +
                                 kCard + " vth0=0.5 cjs=1e-3 mjs=0.4 pbs=0.8 cjsws=0 cjswgs=0"),
                expected, 1e-6 * expected);
}

// With fixed terminal biases, changing CF adds W*CF at each of the source
// and drain terminals. Subtracting the CF=0 result isolates the fringe.
TEST(Bsim4Junctions, OuterFringeOnBothSidesOfTheGate) {
    const std::string card = "\n.model m nmos level=14 toxe=3n epsrox=3.9 vth0=0.5";
    constexpr Real width = 10e-6;
    const Real default_cf = 2.0 * 3.9 * 8.8541878128e-12 / M_PI * std::log1p(400.0 / 3.0);
    for (const std::string device : {"M1 s 0 0 0 m W=10u L=1u", "M1 0 0 s 0 m W=10u L=1u"}) {
        const Real baseline = capacitance_at_s(device + card + " cf=0");
        EXPECT_NEAR(capacitance_at_s(device + card + " cf=2e-10") - baseline,
                    width * 2e-10, 1e-20);
        EXPECT_NEAR(capacitance_at_s(device + card) - baseline, width * default_cf, 1e-20);
    }
}

// BSIM4 manual 11.2 and 12.2; ngspice-47 gives these zero-bias values
// with W=10 um and 1 nF/m on the isolation edge and (by default) gate edge.
TEST(Bsim4Junctions, GateEdgeAndIsolationPerimeters) {
    struct Example {
        std::string instance, model;
        Real source_ff, drain_ff;
    };
    for (const Example& e : std::vector<Example>{
             {"", "", 20, 20}, {"PS=0 PD=0", "", 10, 10},
             {"PS=30u PD=20u", "", 30, 20}, {"PS=30u PD=20u", "permod=0", 40, 30},
             {"NF=2", "", 20, 10}, {"NF=2 MIN=1", "", 10, 20},
             {"NF=3", "", 40.0 / 3, 40.0 / 3}}) {
        SCOPED_TRACE(e.instance + " " + e.model);
        const std::string model = " m W=10u L=1u " + e.instance +
            "\n.model m nmos level=14 vth0=0.5 cjs=0 cgso=0 cgdo=0 cf=0 cjsws=1n " + e.model;
        EXPECT_NEAR(capacitance_at_s("M1 0 0 s 0" + model), e.source_ff * 1e-15, 1e-20);
        EXPECT_NEAR(capacitance_at_s("M1 s 0 0 0" + model), e.drain_ff * 1e-15, 1e-20);
    }
}

// ngspice-47 with AS=2p, AD=5p and the two junctions at the same bias.
// The reference currents include the SPICE minimum conductance.
TEST(Bsim4Junctions, ForwardCurrentLimitAndEmissionCoefficient) {
    auto model = devices::bsim4_params_from_model(
        {{"ijthsfwd", .001}, {"ijthdfwd", .002}, {"jsd", .03}}, "ch");
    model.as = 2e-12;
    model.ad = 5e-12;
    model.jss = .08;
    auto check = [&](bool source, Real celsius, Real forward, Real current, Real slope) {
        const auto diode = model.junction_diode(source, celsius + 273.15);
        const auto [i, g] = diode.evaluate(forward);
        EXPECT_NEAR(i + 1e-12 * forward, current, 1e-8 * current);
        EXPECT_NEAR(g + 1e-12, slope, 1e-8 * slope);
    };
    check(true, 27.0, 0.8, 0.009374953326, 0.03866350079);
    check(false, 27.0, 0.8, 0.01723453525, 0.07732700157);
    model.njs = 1.2;
    model.njd = 1.6;
    check(true, 75.0, 0.6, 0.0008273546503, 0.02298177740);
    check(false, 75.0, 0.6, 2.892467889e-6, 6.025918065e-5);
}

// JSS and JSD of the card, and JSD that follows JSS when it is left out. The
// currents at 0.5 V are those of ngspice-47 (run 2026-12-25) for AS=2p, AD=3p.
TEST(Bsim4Junctions, SaturationCurrentDensitiesOfTheCard) {
    auto current = [](std::map<std::string, Real> card, bool source) {
        auto model = devices::bsim4_params_from_model(card, "ch");
        model.as = 2e-12;
        model.ad = 3e-12;
        return model.junction_diode(source, 300.15).evaluate(0.5).first;
    };
    EXPECT_NEAR(current({{"jss", 5e-3}}, true), 2.486981292688e-06, 1e-13);
    EXPECT_NEAR(current({{"jss", 5e-3}}, false), 3.730471939032e-06, 1e-13);
    EXPECT_NEAR(current({{"jss", 5e-3}, {"jsd", 2e-3}}, true), 2.486981292688e-06, 1e-13);
    EXPECT_NEAR(current({{"jss", 5e-3}, {"jsd", 2e-3}}, false), 1.492188775613e-06, 1e-13);
}

// BSIM4 4.8.3 sections 11.1.1/11.1.2 and Appendix A note 8. A zero
// breakdown factor disables breakdown in mode 0 and takes the default in
// mode 2. The reverse and forward current limits are tangents in mode 2.
TEST(Bsim4Junctions, BreakdownFactorDefaultsAndContinuousTangents) {
    auto model = devices::bsim4_params_from_model(
        {{"diomod", 2}, {"bvs", .04}, {"xjbvs", 1.0}, {"njs", 1.3},
         {"ijthsfwd", 3e-12}, {"ijthsrev", 3e-12}}, "ch");
    model.as = 2e-12;
    const auto diode = model.junction_diode(true, 348.15);
    model.xjbvs = 0.0;
    EXPECT_EQ(model.junction_diode(true, 348.15).evaluate(-1.8), diode.evaluate(-1.8));
    for (const Real boundary : {diode.reverse_voltage, diode.forward_voltage}) {
        const auto [current, slope] = diode.evaluate(boundary);
        const Real step = 1e-7;
        for (const Real offset : {-step, step}) {
            const auto [nearby_current, nearby_slope] = diode.evaluate(boundary + offset);
            EXPECT_NEAR((nearby_current - current) / offset, slope, 1e-5 * slope);
            EXPECT_NEAR(nearby_slope, slope, 1e-5 * slope);
        }
    }
    model.diomod = 0;
    const auto no_breakdown = model.junction_diode(true, 348.15);
    EXPECT_NEAR(no_breakdown.evaluate(-1.8).first, -no_breakdown.saturation_current, 1e-24);
}

// ngspice-47 at 27 C, AD=5 um², JTSD=0.21 A/m². The exponential changes
// to its tangent at argument 34. Both reverse-bias points use that branch.
TEST(Bsim4Junctions, TrapCurrentSlopeBeyondTheExponentialLimit) {
    auto model = devices::bsim4_params_from_model(
        {{"jtsd", .21}, {"njtsd", .5}, {"vtsd", 20.0}}, "ch");
    model.ad = 5e-12;
    const auto diode = model.junction_diode(false, 300.15);
    for (auto [bias, current, slope] : {std::array{-1.0, -24900.39769657, 42968.90197542},
                                        std::array{-15.0, -385839.1742901, 15468.80471115}}) {
        const auto [i, g] = diode.evaluate(bias);
        EXPECT_NEAR(i, current, 1e-8 * std::abs(current));
        EXPECT_NEAR(g, slope, 1e-8 * slope);
    }
}

// Integrating the drain and source supply currents in ngspice-47 while the
// bulk ramps from zero gives these charges [fC] at 80 C, for one device.
TEST(Bsim4Junctions, BulkChargeAndDifferentialCapacitance) {
    auto p = devices::bsim4_params_from_model(
        {{"cjs", .006}, {"cjd", .008}, {"pbs", .85}, {"pbd", .95}, {"mjs", .45},
         {"mjd", .52}, {"cjsws", 0}, {"cjswgs", 0}, {"tcj", .003}, {"tpb", .002}}, "ch");
    p.as = 2e-12;
    p.ad = 4e-12;
    p.m = 3;
    p.mult_q = 2;
    for (const Real sign : {1.0, -1.0}) {
        devices::BSIM4Core core(p, sign < 0.0);
        const auto caps = [&](Real vb) {
            return core.compute_capacitances(-sign, 0, 0, vb, sign * .5, 353.15);
        };
        // At an infinitesimal reverse bias the integral tends to C(0)*V.
        const Real small_reverse = -sign * 1e-17;
        const auto near_zero = caps(small_reverse);
        EXPECT_NEAR(near_zero.qbs, near_zero.cbs * small_reverse, 1e-45);
        for (const auto& [voltage, qd, qs] : {std::array{-.6, -19.1752, -7.23155},
                                             std::array{.15, 5.82027, 2.18084}}) {
            const Real vb = sign * voltage;
            const auto at = caps(vb);
            EXPECT_NEAR(at.qbd * 1e15, sign * 6 * qd, 0.0006);
            EXPECT_NEAR(at.qbs * 1e15, sign * 6 * qs, 0.0006);
            constexpr Real h = 1e-6;
            const auto lo = caps(vb - h);
            const auto hi = caps(vb + h);
            EXPECT_NEAR((hi.qbd - lo.qbd) / (2 * h), at.cbd, 1e-9 * at.cbd);
            EXPECT_NEAR((hi.qbs - lo.qbs) / (2 * h), at.cbs, 1e-9 * at.cbs);
        }
    }
}

TEST(Bsim4Junctions, NominalAndOperatingPotentialFloors) {
    auto p = devices::bsim4_params_from_model(
        {{"cjs", .006}, {"pbs", .05}, {"mjs", .45}, {"cjsws", 0}, {"cjswgs", 0},
         {"tpb", .002}, {"tcj", .025}}, "ch");
    p.as = 2e-12;
    devices::BSIM4Core core(p, false);
    // Nominal potential is 0.1 V. At 80 C it reaches the 0.01 V
    // operating floor. At -20 C the zero-bias capacitance reaches zero.
    auto junction = [&](Real temperature) {
        return core.compute_capacitances(-1, 0, 0, .2, .5, temperature);
    };
    EXPECT_NEAR(junction(300.15).cbs, 12e-15 * 1.9, 1e-27);
    EXPECT_NEAR(junction(353.15).cbs, 12e-15 * 2.325 * 10, 1e-27);
    EXPECT_EQ(junction(253.15).cbs, 0);
    EXPECT_EQ(junction(253.15).qbs, 0);
}

// BSIM4 1.17 and appendix A: DWJ defaults to DWC, which defaults to WINT.
// Explicit zero and negative reductions are valid and act on every finger.
TEST(Bsim4Junctions, DiffusionWidthDefaultAndExplicitOverrides) {
    auto p = devices::bsim4_params_from_model({{"wint", 30e-9}, {"xw", 20e-9}}, "ch");
    p.w = 1.8e-6;
    p.nf = 3;
    p.ps = 3.1e-6;
    EXPECT_NEAR(p.junction_width(), .56e-6, 1e-20);
    p.dwc = 80e-9;
    EXPECT_NEAR(p.junction_width(), .46e-6, 1e-20);
    p.dwj = 0.0;
    EXPECT_NEAR(p.junction_width(), .62e-6, 1e-20);
    p.dwj = -20e-9;
    const auto geom = p.junction_geometry(true);
    EXPECT_NEAR(geom.gate_edge, 3 * .66e-6, 1e-20);
    EXPECT_NEAR(geom.isolation_edge, 3.1e-6 - 3 * .66e-6, 1e-20);
    EXPECT_NEAR(p.get_weff(), .56e-6, 1e-20);
    EXPECT_NEAR(p.cv_width(), .46e-6, 1e-20);
}

// BSIM4 section 1.3. Lnew = 250 nm and Wnew = 1 um per finger. The
// three reductions are 20+3+2 nm for length and 20+5+1 nm for width.
TEST(Bsim4Junctions, FractionalExponentsAndIndependentCvDefaults) {
    const auto p = devices::bsim4_params_from_model({
        {"l", 220e-9}, {"xl", 30e-9}, {"w", 2.88e-6}, {"nf", 3}, {"xw", 40e-9},
        {"lint", 6e-9}, {"wint", 15e-9}, {"dlc", 8e-9}, {"dwc", 17e-9}, {"dwj", 30e-9},
        {"lln", .5}, {"lwn", 1.5}, {"ll", 1e-11}, {"lw", 3e-18}, {"lwl", 1e-21},
        {"wln", 1.5}, {"wwn", .5}, {"wl", 2.5e-18}, {"ww", 5e-12}, {"wwl", 1.25e-22},
        {"llc", 0}, {"wlc", 1.25e-18}, {"wwlc", 0}}, "ch");
    const auto size = p.effective_dimensions();
    EXPECT_NEAR(size.length, 188e-9, 1e-20);
    EXPECT_NEAR(size.width, 918e-9, 1e-20);
    EXPECT_NEAR(size.cv_length, 224e-9, 1e-20);
    EXPECT_NEAR(size.cv_width, 936e-9, 1e-20);
    EXPECT_NEAR(size.junction_width, 910e-9, 1e-20);
}

// BSIM4 table 12.1. Two 1 um fingers with DMCG = 120 nm, DMCGT = 20 nm,
// and DMCI inherited from DMCG: each shared half uses 100 nm, an isolated
// end uses 220 nm, and a merged end uses 150 nm.
TEST(Bsim4Junctions, LayoutEndTypesAndExplicitAreaAndPerimeter) {
    auto p = devices::bsim4_params_from_model({
        {"nf", 2}, {"w", 2e-6}, {"geomod", 1}, {"dmcg", 120e-9},
        {"dmcgt", 20e-9}, {"dmdg", 170e-9}}, "ch");
    auto check = [&](bool source, Real area_um2, Real isolation_um) {
        const auto geometry = p.junction_geometry(source);
        EXPECT_NEAR(geometry.area, area_um2 * 1e-12, 1e-26);
        EXPECT_NEAR(geometry.isolation_edge, isolation_um * 1e-6, 1e-20);
        EXPECT_NEAR(geometry.gate_edge, 2e-6, 1e-20);
    };
    check(true, .44, 2.88);
    check(false, .2, .4);
    p.min = 1;
    p.geomod = 5;
    check(true, .2, .4);
    check(false, .3, .6);
    p.geomod = 9;
    check(true, .32, 1.64);
    check(false, .2, .4);
    p.as = 0;
    p.pd = 2.1e-6;
    check(true, 0, 1.64);
    check(false, .2, .1);
}

// ngspice-47, grounded S and D, a bulk bias with unit AC excitation.
// Supplying JSS directly also checks the source bottom-area contribution.
TEST(Bsim4Junctions, LayoutJunctionCurrentsWithIndependentBottomDensities) {
    struct Case {
        int sign, nf, min, mode;
        Real bias, dmdg, dmcgt, dmci, as, pd;
        std::array<Real, 4> currents;  // Source and drain DC, then imaginary AC
    };
    const Real omitted = std::numeric_limits<Real>::quiet_NaN();
    const Case cases[] = {
        {1, 3, 0, 4, .28, 170e-9, 20e-9, 80e-9, omitted, omitted,
         {8.27582649e-8, 1.11760842e-7, 9.14609281e-8, 9.89256236e-8}},
        {-1, 4, 1, 9, -.42, 170e-9, 20e-9, 80e-9, omitted, omitted,
         {2.02052786e-12, 2.60191981e-12, 6.71849739e-8, 7.36257982e-8}},
        {-1, 3, 1, 6, .28, 180e-9, 25e-9, omitted, .025e-12, 4.15e-6,
         {-7.31867787e-8, -1.31097369e-7, 4.54864590e-8, 1.17651937e-7}},
        {1, 3, 1, 8, .28, 180e-9, 0, 0, 0, 0,
         {7.45448787e-8, 1.01609095e-7, 4.21914813e-8, 9.74605733e-8}}
    };
    for (const auto& c : cases) {
        SCOPED_TRACE(c.mode);
        auto p = devices::bsim4_params_from_model({
            {"w", 2.4e-6}, {"l", .18e-6}, {"xw", 30e-9}, {"dwj", 50e-9},
            {"dmcg", 120e-9}, {"dmdg", c.dmdg}, {"dmcgt", c.dmcgt}, {"jsd", .16},
            {"jsws", 2e-7}, {"jswd", 3e-7}, {"jswgs", 6e-7}, {"jswgd", 9e-7},
            {"cjs", .023}, {"cjd", .017}, {"cjsws", .8e-9}, {"cjswd", 1.6e-9},
            {"cjswgs", 2.5e-9}, {"cjswgd", 4e-9}, {"xpart", -1}}, "ch");
        p.nf = c.nf;
        p.min = c.min;
        p.geomod = c.mode;
        p.dmci = c.dmci;
        p.as = c.as;
        p.pd = c.pd;
        p.jss = .12;
        const devices::BSIM4Core core(p, c.sign < 0);
        const auto caps = core.compute_capacitances(-c.sign, 0, 0, c.sign * c.bias, c.sign * .5, 300.15);
        for (unsigned terminal = 0; terminal < 2; ++terminal) {
            const bool source = terminal == 0;
            const Real dc = p.junction_diode(source, 300.15).evaluate(c.bias).first + 1e-12 * c.bias;
            const Real ac = 2 * M_PI * 1e6 * (source ? caps.cbs : caps.cbd);
            EXPECT_NEAR(c.sign * dc, c.currents[terminal], 2e-5 * std::abs(c.currents[terminal]));
            EXPECT_NEAR(ac, c.currents[2 + terminal], 2e-5 * std::abs(c.currents[2 + terminal]));
        }
    }
}
