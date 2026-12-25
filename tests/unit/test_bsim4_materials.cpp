// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The materials of BSIM4 (MTRLMOD = 1; BSIM4 manual, chapter 8): a gate
// dielectric by its EOT, a gate by its work function and permittivity, and a
// substrate other than silicon. Checked by the manual's equations, by what the
// model must share with that of silicon, and against ngspice-47 (runs of
// 2026-12-25).

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>
#include <stdexcept>
#include <string>
#include <vector>

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/devices/mosfet_bsim4_params.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/ac_solver.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"

using namespace kirimaspice;
using devices::BSIM4Params;

namespace {

/// What a transistor of W/L = 1 um / 0.1 um gives: the DC currents into the
/// drain and the bulk, and for a signal at the gate the capacitance of the
/// gate and the transconductance
struct Values {
    Real drain, bulk;
    Real capacitance, transconductance;
};

struct Bias {
    Real gate, drain, bulk = 0.0, celsius = 27.0;
};

Values run(const std::string& card, const Bias& v, bool p_channel = false) {
    auto text = [](Real x) { return std::to_string(x); };
    parser::NetlistParser parser;
    auto parsed = parser.parse_string(
        "t\nVG g 0 " + text(v.gate) + " AC 1\nVD d 0 " + text(v.drain) + "\nVB b 0 " + text(v.bulk) +
        "\nM1 d g 0 b nm L=0.1u W=1u\n.model nm " +
        (p_channel ? "pmos vth0=-0.4" : "nmos vth0=0.4") + " level=14 version=4.8.3 k1=0.4 k2=-0.01 " + card +
        "\n.options reltol=1e-9 abstol=1e-18 gmin=1e-15 vntol=1e-12\n.ac lin 1 1g 1g\n.end\n");
    parsed.config.temperature = v.celsius + 273.15;
    const std::size_t sources = parsed.circuit->num_nodes() - 1;  // VG, VD, VB
    DenseVector dc;
    SolverStats stats;
    EXPECT_EQ(solvers::DCSolver(*parsed.circuit, parsed.config).solve(dc, stats), ConvergenceStatus::SUCCESS);
    const auto ac = solvers::ACSolver(*parsed.circuit, parsed.config).solve();
    EXPECT_EQ(ac.status, ConvergenceStatus::SUCCESS);
    const auto& x = ac.frequency_points.front().solution;
    return {-dc.at(sources + 1), -dc.at(sources + 2),
            -x.at(sources).imag() / (2.0 * std::numbers::pi * 1e9), -x.at(sources + 1).real()};
}

BSIM4Params completed(const std::map<std::string, Real>& card, bool p_channel = false) {
    auto p = devices::bsim4_params_from_model(card, "nm");
    p.type = p_channel ? -1.0 : 1.0;
    p.compute_derived_params();
    return p;
}

}  // namespace

// The defaults of the substrate are those of silicon. With MTRLCOMPATMOD = 1
// and the dielectric constant of SiO2, EOT is TOXE. The model without them
// writes the permittivity of silicon as 1.03594e-10 F/m, 9e-7 more than
// 11.7 EPS0, and its carrier density has 2e-7 more: below the threshold
// voltage the current shows some ten times that.
TEST(Bsim4Materials, SiliconWithSiO2IsTheModelWithoutThem) {
    const std::string rest = " toxm=1.4n epsrox=3.9 dtox=0.2n rdsw=100 alpha0=1e-7 beta0=20 pdiblc1=0.3 cgsl=1e-10";
    for (const Bias& v : {Bias{1.2, 1.0}, Bias{0.35, 0.8, -0.5}, Bias{1.0, 0.05}, Bias{-0.8, 0.5}}) {
        SCOPED_TRACE(v.gate);
        const Values silicon = run("toxe=1.5n" + rest, v);
        const Values materials = run("mtrlmod=1 mtrlcompatmod=1 eot=1.5n" + rest, v);
        EXPECT_NEAR(materials.drain, silicon.drain, 1e-5 * std::abs(silicon.drain));
        EXPECT_NEAR(materials.capacitance, silicon.capacitance, 1e-5 * silicon.capacitance);
        EXPECT_NEAR(materials.transconductance, silicon.transconductance, 1e-5 * std::abs(silicon.transconductance));
    }
}

// Equation 8.6: EOT is TOXP and the charge layer of the substrate at VDDEOT,
// in thicknesses of SiO2. Without the effects of the size and at TEMPEOT =
// TNOM the overdrive there is VDDEOT - VTH0, and the field term is
// 4 (VTH0 - VFB - phi) = 4 K1 sqrt(phi). The iteration ends when TOXP changes
// by less than 1e-12 m, as in b4temp.c, and is 1e-13 m from its end then.
TEST(Bsim4Materials, PhysicalOxideFollowsFromEotByTheManual) {
    for (const bool p_channel : {false, true}) {
        const Real sign = p_channel ? -1.0 : 1.0;
        for (const Real epsrsub : {11.7, 16.2}) {
            const auto p = completed({{"mtrlmod", 1}, {"eot", 1.1e-9}, {"toxm", 1.1e-9}, {"vth0", sign * 0.35}, {"k1", 0.4},
                                      {"vddeot", sign * 1.2}, {"epsrsub", epsrsub}, {"dvt0", 0}, {"k3", 0}, {"lpe0", 0},
                                      {"ados", 1.2}, {"bdos", 0.9}}, p_channel);
            const Real field = (1.2 - 0.35 + 4.0 * 0.4 * std::sqrt(p.phi)) / (2.0 * p.toxp * 1e8);
            const Real layer = 1.2 * 1.9e-9 / (1.0 + std::pow(field, 0.7 * 0.9));
            EXPECT_NEAR(p.toxp + 3.9 / epsrsub * layer, 1.1e-9, 1e-13);
            EXPECT_NEAR(p.coxp, 3.9 * 8.85418e-12 / p.toxp, 1e-12 * p.coxp);
        }
    }
    // With MTRLCOMPATMOD = 1, EOT EPSROX / 3.9 = TOXP + DTOX
    const std::map<std::string, Real> compatible = {{"mtrlmod", 1}, {"mtrlcompatmod", 1}, {"epsrox", 7.8}, {"dtox", 3e-10}};
    auto card = compatible;
    card["eot"] = 1e-9;
    EXPECT_NEAR(completed(card).toxp, 1.7e-9, 1e-21);
    card = compatible;
    card["toxp"] = 1.7e-9;
    EXPECT_NEAR(completed(card).eot, 1e-9, 1e-21);
    EXPECT_NEAR(completed(card).toxm, 1e-9, 1e-21);
}

// Without VTH0 and VFB, the threshold voltage follows from the work functions
// (eq. 8.7 with the doping of the substrate)
TEST(Bsim4Materials, WorkFunctionSetsTheFlatBand) {
    const std::map<std::string, Real> card = {{"mtrlmod", 1}, {"nsub", 3e17}, {"k1", 0.4}, {"phig", 4.3}, {"easub", 4.0},
                                              {"bg0sub", 0.95}, {"tbgasub", 0.0}, {"ni0sub", 1e12}};
    const auto p = completed(card);
    const Real vt = 8.617087e-5 * 300.15;
    const Real flat_band = 4.3 - (4.0 + 0.475 + vt * std::log(3e17 / 1e12));
    EXPECT_NEAR(p.vth0, flat_band + p.phi + 0.4 * std::sqrt(p.phi), 1e-12);
    EXPECT_NEAR(p.phi, vt * std::log(1.7e17 / 1e12) + 0.4, 1e-12);
    // That of the source and the drain has their doping, at most half the gap
    EXPECT_NEAR(p.diffusion_flat_band(), 4.3 - (4.0 + 0.475 - std::min(vt * std::log(1e20 / 1e12), 0.475)), 1e-12);
    EXPECT_NEAR(completed(card, true).diffusion_flat_band(), 4.3 - (4.0 + 0.475 + 0.475), 1e-12);

    // Without PHIG or NSUB, VFB is -1 V
    auto incomplete = card;
    incomplete.erase("nsub");
    const auto q = completed(incomplete);
    EXPECT_NEAR(q.vth0, -1.0 + q.phi + 0.4 * std::sqrt(q.phi), 1e-12);
}

// A metal gate (EPSRGATE = 0) has no depleted layer, whatever NGATE says
TEST(Bsim4Materials, MetalGateDoesNotDeplete) {
    const Bias on{1.2, 1.0};
    const Values without = run("mtrlmod=1 eot=1n toxm=1n", on);
    const Values metal = run("mtrlmod=1 eot=1n toxm=1n ngate=5e19 epsrgate=0", on);
    const Values poly = run("mtrlmod=1 eot=1n toxm=1n ngate=5e19", on);
    EXPECT_DOUBLE_EQ(metal.drain, without.drain);
    EXPECT_DOUBLE_EQ(metal.capacitance, without.capacitance);
    EXPECT_LT(poly.drain, 0.97 * without.drain);
}

// Equations 8.8 and 8.9: the work function counts in the leakage as a voltage
// does, here against EGIDL
TEST(Bsim4Materials, WorkFunctionShiftsTheLeakage) {
    const std::string card = "mtrlmod=1 eot=1n toxm=1n agidl=1e-6 bgidl=1e9 epsrsub=14";
    const Bias off{-0.5, 1.2};
    const Real leakage = run(card + " phig=4.7 egidl=0.4", off).bulk;
    EXPECT_LT(leakage, -1e-6);
    EXPECT_NEAR(run(card + " phig=4.6 egidl=0.3", off).bulk, leakage, 1e-9 * std::abs(leakage));
}

TEST(Bsim4Materials, CurrentsAndCapacitancesAgainstNgspice) {
    struct Reference {
        const char* card;
        bool p_channel;
        Bias bias;
        Values values;
        // With RDSMOD = 1 ngspice-47 has 1 mohm more at the drain and the source
        Real tolerance = 1e-7;
    };
    const Reference references[] = {
        {"eot=1n toxm=1n",
         false, {1.2, 0.9, -0.3, 27}, {5.7496020937e-04, -1.5000000000e-15, 9.1916109963e-15, 1.4031376234e-03}},
        {"eot=1n toxm=1n epsrgate=0 ngate=5e19 phig=4.4",
         false, {1.0, 0.05, 0, 27}, {1.0052821086e-04, -5.0000000000e-17, 9.5690358208e-15, 2.0876946921e-04}},
        {"eot=1.2n toxm=1n ngate=5e19 epsrgate=16 phig=4.2 mobmod=1",
         false, {1.2, 1, 0, 27}, {1.4123414249e-04, -1.0000000000e-15, 6.7963528418e-15, 7.8061690505e-04}},
        {"eot=.8n toxm=.8n epsrsub=16.2 easub=4.0 ni0sub=2.4e13 bg0sub=.74 tbgasub=4.8e-4 tbgbsub=235 phin=.1 ados=1.2 bdos=.9",
         false, {1.1, 1, -0.2, 85}, {5.5829332904e-04, -1.4000000000e-15, 1.1351601338e-14, 1.6210533465e-03}},
        {"eot=1n toxm=1n leffeot=.1u weffeot=1u lpe0=5e-8 dvt0=1 dvt0w=.5 dvtp0=1e-8 dvtp1=.1 k3=2 tempeot=360 kt1=-.2 kt1l=1e-9 vddeot=-1.1",
         true, {-1.1, -0.9, 0, 85}, {-4.7175465823e-04, 9.0000000000e-16, 9.2882312819e-15, 9.3442113313e-04}},
        {"eot=1n toxm=1n phig=4.7 agidl=1e-6 bgidl=1e9 egidl=.3 capmod=1",
         false, {-0.5, 1.2, 0, 27}, {1.2266149615e-04, -1.2266149615e-04, 8.8291560778e-15, -1.4739810959e-04}},
        {"eot=1n toxm=1n igcmod=1 igbmod=1 toxref=1.2n rdsmod=1 rsw=100 rdw=120 phig=4.4 mobmod=4",
         true, {-1.2, -0.3, 0, 27}, {-2.5501095511e-04, 1.4759766006e-08, 9.2815824026e-15, 5.0241424795e-04}, 4e-6},
        {"mtrlcompatmod=1 eot=1n toxm=1n epsrox=7 dtox=.3n phig=4.6 mobmod=5",
         false, {1.2, 1, 0, 27}, {8.2340354112e-04, -1.0000000000e-15, 9.3761432241e-15, 1.6815489273e-03}},
    };
    for (const auto& r : references) {
        SCOPED_TRACE(r.card);
        const Values v = run(std::string("mtrlmod=1 ") + r.card, r.bias, r.p_channel);
        EXPECT_NEAR(v.drain, r.values.drain, r.tolerance * std::abs(r.values.drain));
        EXPECT_NEAR(v.bulk, r.values.bulk, r.tolerance * std::abs(r.values.bulk) + 2e-15);
        EXPECT_NEAR(v.capacitance, r.values.capacitance, r.tolerance * r.values.capacitance);
        EXPECT_NEAR(v.transconductance, r.values.transconductance, r.tolerance * std::abs(r.values.transconductance));
    }
}

TEST(Bsim4Materials, WhatIsNotAccepted) {
    auto error = [](std::map<std::string, Real> card) -> std::string {
        card.insert({"mtrlmod", 1});
        try {
            completed(card);
        } catch (const std::domain_error& e) {
            return e.what();
        }
        return "";
    };
    EXPECT_EQ(error({}), "");
    for (const char* name : {"eot", "tempeot", "leffeot", "epsrsub", "ni0sub"}) {
        std::string upper = name;
        for (char& c : upper) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        EXPECT_NE(error({{name, 0}}).find(upper), std::string::npos) << name;
        EXPECT_EQ(error({{name, 0}, {"mtrlmod", 0}}), "") << name;
    }
    EXPECT_NE(error({{"epsrgate", -1}}).find("EPSRGATE"), std::string::npos);
    EXPECT_NE(error({{"easub", -1}}).find("EASUB"), std::string::npos);
    EXPECT_NE(error({{"bg0sub", 0}}).find("band gap"), std::string::npos);
    EXPECT_NE(error({{"vddeot", -1.5}}).find("VDDEOT"), std::string::npos);
    EXPECT_NE(error({{"ados", 30}}).find("charge layer"), std::string::npos);

    auto unused = [](const std::map<std::string, Real>& card) {
        std::vector<std::string> names;
        devices::bsim4_params_from_model(card, "nm", &names);
        return names;
    };
    using Names = std::vector<std::string>;
    EXPECT_EQ(unused({{"mtrlmod", 2}, {"phig", 4.5}}), (Names{"mtrlmod", "phig"}));
    EXPECT_EQ(unused({{"mtrlcompatmod", 1}}), Names{"mtrlcompatmod"});
    EXPECT_EQ(unused({{"mtrlmod", 1}, {"phig", 4.5}, {"eot", 1e-9}, {"toxe", 1e-9}}), Names{});
    // The oxide is that of EOT
    EXPECT_EQ(unused({{"mtrlmod", 1}, {"toxe", 1e-9}, {"toxm", 1e-9}, {"toxp", 1e-9}, {"epsrox", 20}}),
              (Names{"toxe", "toxp", "epsrox"}));
    EXPECT_EQ(unused({{"mtrlmod", 1}, {"mtrlcompatmod", 1}, {"toxp", 1e-9}, {"epsrox", 20}}), Names{});
}
