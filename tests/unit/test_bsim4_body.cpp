// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The substrate resistances of BSIM4 (RBODYMOD; BSIM4 manual, section 9.3):
// their values by the manual's equations, and the currents of all terminals
// in DC and AC against ngspice-47 (runs of 2026-12-25). The noise, the
// transient analysis and .PZ are checked against the AC analysis.

#include <gtest/gtest.h>

#include <cmath>
#include <map>
#include <numbers>
#include <string>
#include <vector>

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/devices/mosfet_bsim4_params.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/ac_solver.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/solvers/noise_solver.hpp"
#include "kirimaspice/solvers/pole_zero_solver.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"

using namespace kirimaspice;

namespace {

constexpr const char* kJunctions = " cjs=1e-3 cjsws=1e-10 cjswgs=2e-10";
constexpr const char* kFiveResistances = " rbodymod=1 rbpb=800 rbps=300 rbpd=400 rbsb=1200 rbdb=900";

std::string transistor(const std::string& card, const std::string& instance = "", bool p_channel = false) {
    return "\nM1 d g 0 b nm L=0.13u W=1.4u NF=2 AS=0.5p AD=0.6p PS=2u PD=2.2u " + instance + "\n.model nm " +
           (p_channel ? "pmos vth0=-0.4" : "nmos vth0=0.4") + " level=14 version=4.8.3 k1=0.5 k2=-0.02" + kJunctions +
           " " + card + "\n.options reltol=1e-9 abstol=1e-18 gmin=1e-15 vntol=1e-12\n";
}

auto parse(const std::string& netlist) {
    parser::NetlistParser parser;
    return parser.parse_string("t\n" + netlist + ".end\n");
}

}  // namespace

TEST(Bsim4Body, ConductancesByTheManual) {
    using devices::BSIM4Params;
    // Leff = 0.2 um and Weff = 0.8 um a finger, NF = 3
    auto params = [](std::map<std::string, Real> card) {
        auto p = devices::bsim4_params_from_model(card, "nm");
        p.l = 0.2e-6;
        p.w = 2.4e-6;
        p.nf = 3;
        return p;
    };
    EXPECT_FALSE(params({{"rbpb", 80}}).body_conductances().has_value());

    auto expect = [](const BSIM4Params& p, std::vector<Real> by_hand, const char* trace) {
        const auto g = p.body_conductances();
        ASSERT_TRUE(g.has_value()) << trace;
        const std::vector<Real> values = {g->bulk, g->source, g->drain, g->source_to_bulk, g->drain_to_bulk};
        for (std::size_t i = 0; i < values.size(); ++i) {
            EXPECT_NEAR(values[i], by_hand[i], 1e-12 * by_hand[i]) << trace << ", " << i;
        }
    };
    expect(params({{"rbodymod", 1}}), {0.02 + 1e-12, 0.02 + 1e-12, 0.02 + 1e-12, 0.02 + 1e-12, 0.02 + 1e-12}, "defaults");

    // Less than 1 mohm counts as 1 mohm, without GBMIN
    auto one = params({{"rbodymod", 1}, {"rbpb", 80}, {"rbps", 0}, {"rbpd", 40}, {"rbsb", 100}, {"rbdb", 200}, {"gbmin", 1e-3}});
    expect(one, {0.0135, 1000, 0.026, 0.011, 0.006}, "as given");
    one.m = 2;
    one.mult_i = 1.5;
    expect(one, {0.0405, 3000, 0.078, 0.033, 0.018}, "for copies");

    auto size = [](Real l, Real w, Real nf) { return std::pow(0.2, l) * std::pow(0.8, w) * std::pow(3.0, nf); };
    auto parallel = [](Real x, Real y) { return 1.0 / x + 1.0 / y; };
    std::map<std::string, Real> card = {{"rbodymod", 2}, {"gbmin", 0}, {"rbpbx0", 70}, {"rbpbxl", .2}, {"rbpbxw", -.3},
                                        {"rbpbxnf", -.5}, {"rbpbyl", -.1}, {"rbpbyw", .2}, {"rbpbynf", -.4}};
    const Real bulk = parallel(70 * size(.2, -.3, -.5), 100 * size(-.1, .2, -.4));
    // Without RBPS0 or RBPD0 one resistance is left, and 1 mohm to the junctions
    expect(params(card), {bulk, 1000, 1000, 0, 0}, "one");
    card["rbps0"] = 40;
    expect(params(card), {bulk, 1000, 1000, 0, 0}, "one, with RBPS0 only");
    card.insert({{"rbpsl", .1}, {"rbpsw", -.2}, {"rbpsnf", -.3}, {"rbpd0", 60}, {"rbpdl", .3}, {"rbpdw", .4}, {"rbpdnf", -.6}});
    const Real source = 1 / (40 * size(.1, -.2, -.3)), drain = 1 / (60 * size(.3, .4, -.6));
    expect(params(card), {bulk, source, drain, 0, 0}, "three");
    card.insert({{"rbsbx0", 90}, {"rbsdbxl", .15}, {"rbsdbxw", .25}, {"rbsdbxnf", -.35}, {"rbsdbyl", -.12}, {"rbsdbyw", .22}, {"rbsdbynf", -.32}});
    expect(params(card), {bulk, source, drain, 0, 0}, "three, with RBSBX0 only");
    card["rbdby0"] = 110;
    const Real x = size(.15, .25, -.35), y = size(-.12, .22, -.32);
    expect(params(card), {bulk, source, drain, parallel(90 * x, 100 * y), parallel(100 * x, 110 * y)}, "five");
}

TEST(Bsim4Body, ValuesOutOfRange) {
    auto accepted = [](const std::string& card) {
        try {
            parse("VD d 0 1\nVG g 0 1\nVB b 0 0" + transistor(card));
            return true;
        } catch (const std::exception&) {
            return false;
        }
    };
    for (const std::string name : {"rbps0", "rbpd0", "rbpbx0", "rbpby0", "rbsbx0", "rbsby0", "rbdbx0", "rbdby0"}) {
        EXPECT_FALSE(accepted("rbodymod=2 " + name + "=0")) << name;
        EXPECT_TRUE(accepted("rbodymod=1 " + name + "=0")) << name;  // not used
    }
    EXPECT_FALSE(accepted("rbodymod=1 gbmin=-1e-12"));
    EXPECT_TRUE(accepted("gbmin=-1e-12"));

    std::vector<std::string> unused;
    devices::bsim4_params_from_model({{"rbodymod", 3}, {"rbpb", 10}, {"gbmin", 1e-9}, {"rbsdbynf", 1}}, "nm", &unused);
    EXPECT_EQ(unused, std::vector<std::string>{"rbodymod"});
}

// V(d) = 1.4 V, V(g) = 0.8 V and V(b) = -0.6 V, negative for the PMOS. The
// leakage and the impact ionization flow through the resistances.
TEST(Bsim4Body, CurrentsInDcAndAc) {
    struct Reference {
        const char* card;
        const char* instance;
        bool p_channel;
        const char* input;
        Real drain, bulk;           ///< Into the terminals in DC [A]
        Complex ac_drain, ac_bulk;  ///< and for 1 V at 10 GHz at the input
    };
    const Reference references[] = {
        {"rbodymod=1", "", false, "VB", 2.4299533387e-05, -2.9155286066e-09, {6.7696173696e-05, -4.0789477630e-05}, {1.5749786527e-07, 9.7779173446e-05}},
        {"rbodymod=1 rbpb=80 rbps=30 rbpd=40 rbsb=120 rbdb=90 gbmin=1e-3", "", false, "VG", 2.4299535237e-05, -2.9155287708e-09, {4.5216421427e-04, -1.2172743358e-04}, {-8.7268883417e-08, -1.6468161321e-05}},
        {"rbodymod=1 rbpb=5e4 rbps=2e4 rbpd=3e4 rbsb=1e5 rbdb=8e4", "", false, "VB", 2.4304808928e-05, -2.9160517356e-09, {1.7309539752e-06, -2.8792717805e-05}, {3.4634806968e-05, 1.4696943115e-05}},
        {"rbodymod=1 rbpb=5e4 rbps=2e4 rbpd=3e4 rbsb=1e5 rbdb=8e4", "m=2 mult_i=1.5", true, "VG", -2.6988504581e-05, 3.0616045870e-09, {5.4278880592e-04, -2.4070384843e-04}, {-1.3468948161e-05, -1.1867597069e-05}},
        {"", "rbodymod=1 rbpb=2e3 rbps=3e3 rbpd=4e3 rbsb=5e3 rbdb=6e3", false, "VB", 2.4299800955e-05, -2.9155551296e-09, {6.1348544903e-05, -4.6032656518e-05}, {1.2741394119e-05, 9.6053108701e-05}},
        {"rbodymod=2 rbpbx0=7e3 rbpbxl=.2 rbpbxw=-.3 rbpbxnf=-.5 rbpby0=9e3 rbpbyl=-.1 rbpbyw=.2 rbpbynf=-.4", "", false, "VB", 2.4300020696e-05, -2.9157777888e-09, {5.4611340641e-05, -5.3996654363e-05}, {2.2479370225e-05, 9.2305114002e-05}},
        {"rbodymod=2 rbps0=4e3 rbpsl=.1 rbpsw=-.2 rbpsnf=-.3 rbpd0=6e3 rbpdl=.2 rbpdw=-.1 rbpdnf=-.2 rbsbx0=10", "", false, "VB", 2.4299538327e-05, -2.9155290889e-09, {6.2564038491e-05, -4.0302182780e-05}, {1.0639708411e-05, 9.6367861806e-05}},
        {"rbodymod=2 rbps0=4e3 rbpd0=6e3 rbsbx0=3e3 rbdby0=2e3 rbsdbxl=.1 rbsdbxw=.2 rbsdbxnf=-.3 rbsdbyl=-.1 rbsdbyw=.15 rbsdbynf=-.25", "", false, "VB", 2.4299538129e-05, -2.9155290622e-09, {6.7676474614e-05, -4.0753447315e-05}, {2.6209847849e-07, 9.7778575532e-05}},
    };
    for (const auto& r : references) {
        SCOPED_TRACE(std::string(r.card) + " " + r.instance);
        const std::string sign = r.p_channel ? "-" : "", ac = " AC 1";
        const std::string input = r.input;
        auto parsed = parse("VD d 0 " + sign + "1.4\nVG g 0 " + sign + "0.8" + (input == "VG" ? ac : "") + "\nVB b 0 " +
                            (r.p_channel ? "0.6" : "-0.6") + (input == "VB" ? ac : "") +
                            transistor(std::string("agidl=1e-6 bgidl=1e9 alpha0=1e-7 beta0=12 ") + r.card, r.instance,
                                       r.p_channel) +
                            ".ac lin 1 10g 10g\n");
        solvers::DCSolver dc(*parsed.circuit, parsed.config);
        std::vector<Real> x;
        SolverStats stats;
        ASSERT_EQ(dc.solve(x, stats), ConvergenceStatus::SUCCESS);
        const std::size_t sources = parsed.circuit->num_nodes() - 1;
        EXPECT_NEAR(-x.at(sources), r.drain, 1e-8 * std::abs(r.drain));
        // Rounding of the voltage across 1 mohm lets both programs differ by 0.1 pA
        EXPECT_NEAR(-x.at(sources + 2), r.bulk, 1e-8 * std::abs(r.bulk) + 5e-13);

        const auto result = solvers::ACSolver(*parsed.circuit, parsed.config).solve();
        ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
        const auto& y = result.frequency_points.front().solution;
        EXPECT_LT(std::abs(-y.at(sources) - r.ac_drain), 1e-7 * std::abs(r.ac_drain));
        EXPECT_LT(std::abs(-y.at(sources + 2) - r.ac_bulk), 1e-7 * std::abs(r.ac_bulk));
    }
}

// A network without a source of energy has the noise 4kT Re Z at each pair
// of terminals (Nyquist). Without a channel the transistor is one: the noise
// at the drain is that of the substrate behind the junction's capacitance.
// XPART = -1 leaves out the quasi-static charge of the gate, whose
// capacitances are not reciprocal.
TEST(Bsim4Body, NoiseInEquilibrium) {
    for (const char* output : {"d", "s", "b"}) {
        auto parsed = parse(std::string("Itest 0 ") + output + " 0 AC 1\nRD d 0 5k\nRS s 0 7k\nRB b 0 300\nVG g 0 -1\n"
                            "M1 d g s b nm L=0.13u W=1.4u NF=2 AS=0.5p AD=0.6p PS=2u PD=2.2u RGATEMOD=1\n"
                            ".model nm nmos vth0=0.4 level=14 version=4.8.3 xpart=-1 rshg=20" + kJunctions + kFiveResistances +
                            "\n.options gmin=1e-15\n.ac dec 1 1g 1000g\n.noise V(" + output + ") Itest dec 1 1g 1000g\n");
        const NodeId node = parsed.circuit->get_node_id(output);
        const auto ac = solvers::ACSolver(*parsed.circuit, parsed.config).solve();
        const auto noise = solvers::NoiseSolver(*parsed.circuit, parsed.config).solve("Itest", node);
        ASSERT_EQ(noise.status, ConvergenceStatus::SUCCESS);
        ASSERT_EQ(noise.output_noise.size(), ac.frequency_points.size());
        for (std::size_t i = 0; i < noise.output_noise.size(); ++i) {
            const Real density = 4 * 1.380649e-23 * 300.15 * ac.frequency_points[i].solution.at(node - 1).real();
            EXPECT_NEAR(std::pow(noise.output_noise[i], 2) / density, 1.0, 1e-6) << output << ", " << i;
        }
    }
}

namespace {

// From the bulk to the drain, through the channel and the junction
std::string amplifier(const std::string& bulk_source) {
    return "VS s1 0 1.4\nRD s1 d 1k\nVG g 0 0.8\nVB bb 0 " + bulk_source + "\nRB bb b 50" +
           transistor(std::string("rgatemod=3 rshg=5") + kFiveResistances);
}

Complex ac_gain(Real frequency) {
    auto parsed = parse(amplifier("-0.6 AC 1") + ".ac lin 1 " + std::to_string(frequency) + " " +
                        std::to_string(frequency) + "\n");
    const auto result = solvers::ACSolver(*parsed.circuit, parsed.config).solve();
    return result.frequency_points.front().solution.at(parsed.circuit->get_node_id("d") - 1);
}

}  // namespace

// A small sine wave in the transient analysis has the gain and the phase of
// the AC analysis.
TEST(Bsim4Body, TransientFollowsAc) {
    constexpr int kSteps = 400, kPeriods = 6;  // a step of 0.05 ps at 50 GHz
    auto parsed = parse(amplifier("SIN(-0.6 1m 50g)") + ".options method=trap\n.tran 0.05p 120p\n");
    const auto result = solvers::TransientSolver(*parsed.circuit, parsed.config).solve(0.0, 120e-12, 0.05e-12);
    ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
    // The points of the last period
    const std::size_t last = result.timepoints.size() - 1;
    ASSERT_GT(last, std::size_t{kSteps * kPeriods - 1});
    ASSERT_NEAR(result.timepoints[last].time - result.timepoints[last - kSteps].time, 20e-12, 1e-17);
    const NodeId d = parsed.circuit->get_node_id("d");
    Complex fundamental = 0.0;
    for (std::size_t i = last - kSteps; i < last; ++i) {
        const Real phase = 2 * std::numbers::pi * 50e9 * result.timepoints[i].time;
        fundamental += result.timepoints[i].node_voltages[d - 1] * Complex(std::sin(phase), std::cos(phase)) * 2.0 / Real(kSteps);
    }
    EXPECT_LT(std::abs(fundamental / 1e-3 / ac_gain(50e9) - 1.0), 2e-4);
}

TEST(Bsim4Body, PolesAndZerosFollowAc) {
    auto parsed = parse(amplifier("-0.6 AC 1") + ".pz bb 0 d 0 vol pz\n");
    const auto r = PoleZeroSolver::analyze(*parsed.circuit, parsed.config);
    ASSERT_TRUE(r.success) << r.error_message;
    for (const Real frequency : {1e9, 50e9, 2e12}) {
        const Complex s(0, 2 * std::numbers::pi * frequency);
        Complex gain = r.dc_gain;
        for (const auto& zero : r.zeros) gain *= 1.0 - s / zero.value;
        for (const auto& pole : r.poles) gain /= 1.0 - s / pole.value;
        EXPECT_LT(std::abs(gain / ac_gain(frequency) - 1.0), 1e-6) << frequency;
    }
}
