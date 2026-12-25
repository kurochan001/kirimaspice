// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The charge-deficit model of BSIM4 (ACNQSMOD and TRNQSMOD; BSIM4 manual,
// section 9.1): its relaxation time by the manual's equation, and the currents
// of the terminals in AC and in the transient against ngspice-47 (runs of
// 2026-12-25). .PZ is checked against the AC analysis.

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>
#include <string>
#include <vector>

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/devices/mosfet_bsim4_params.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/ac_solver.hpp"
#include "kirimaspice/solvers/distortion_solver.hpp"
#include "kirimaspice/solvers/noise_solver.hpp"
#include "kirimaspice/solvers/pole_zero_solver.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"

using namespace kirimaspice;

namespace {

auto parse(const std::string& netlist) {
    parser::NetlistParser parser;
    return parser.parse_string("t\n" + netlist + "\n.end\n");
}

std::string transistor(const std::string& card, const std::string& instance = "", bool p_channel = false) {
    return "\nM1 d g 0 b nm L=1u W=10u " + instance + "\n.model nm " + (p_channel ? "pmos vth0=-0.4" : "nmos vth0=0.4") +
           " level=14 version=4.8.3 k1=0.5 k2=-0.02 " + card + "\n.options reltol=1e-9 abstol=1e-18 gmin=1e-15 vntol=1e-12";
}

// The currents into the gate, the drain and the bulk
struct Currents {
    Complex gate, drain, bulk;
};

Currents small_signal(const std::string& sources, const std::string& transistor, const std::string& frequency) {
    auto parsed = parse(sources + transistor + "\n.ac lin 1 " + frequency + " " + frequency);
    const auto result = solvers::ACSolver(*parsed.circuit, parsed.config).solve();
    EXPECT_EQ(result.status, ConvergenceStatus::SUCCESS);
    const auto& x = result.frequency_points.front().solution;
    const std::size_t branches = parsed.circuit->num_nodes() - 1;  // VG, VD, VB
    return {-x.at(branches), -x.at(branches + 1), -x.at(branches + 2)};
}

auto transient(const std::string& netlist, Real stop, Real step) {
    // Ahead of the sources: a PULSE without a .TRAN before it is read last
    auto parsed = parse(".tran 0.1p 1n\n" + netlist);
    auto result = solvers::TransientSolver(*parsed.circuit, parsed.config).solve(0.0, stop, step);
    EXPECT_EQ(result.status, ConvergenceStatus::SUCCESS);
    return result;
}

// Between the points of a transient, on the straight line
template <class Result>
Real current_at(const Result& result, std::size_t source, Real time) {
    std::size_t i = 1;
    while (i + 1 < result.timepoints.size() && result.timepoints[i].time < time) ++i;
    const auto &a = result.timepoints[i - 1], &b = result.timepoints[i];
    const Real share = (time - a.time) / (b.time - a.time);
    return -((1.0 - share) * a.branch_currents.at(source) + share * b.branch_currents.at(source));
}

// The relaxation time at Vds = 0 by equation 9.6 of the manual, with XRCRG2 = 0:
// 1/Rii = XRCRG1 Ids/Vdseff, the conductance of the channel, which the drain
// shows at a low frequency if DELTA is small, so that Vdseff follows Vds there;
// and tau = Rii Weff Leff Coxe
Real relaxation_time(const std::string& gate_voltage, Real xrcrg1) {
    const Currents slow = small_signal("VG g 0 " + gate_voltage + "\nVD d 0 0 AC 1\nVB b 0 0", transistor("delta=1e-7"), "1");
    const Real coxe = 3.9 * 8.85418e-12 / 3e-9;
    return 10e-6 * 1e-6 * coxe / (xrcrg1 * slow.drain.real());
}

const std::string kSimple = "delta=1e-7 xrcrg2=0 xrcrg1=8 cgso=0 cgdo=0 cgbo=0 cf=0 ";

}  // namespace

// Of the currents, those of the channel take the factor 1 / (1 + j omega tau)
TEST(Bsim4ChannelDelay, AcFactorByTheManual) {
    const Real tau = relaxation_time("1.1", 8);
    EXPECT_GT(tau, 1e-13);
    for (const char* frequency : {"1g", "30g", "1000g"}) {
        SCOPED_TRACE(frequency);
        const std::string sources = "VG g 0 1.1 AC 1\nVD d 0 0\nVB b 0 0";
        const Currents at_once = small_signal(sources, transistor(kSimple), frequency);
        const Currents delayed = small_signal(sources, transistor(kSimple + "acnqsmod=1"), frequency);
        const Real omega = 2 * std::numbers::pi * (frequency == std::string("1g") ? 1e9 : frequency == std::string("30g") ? 30e9 : 1e12);
        const Complex factor = 1.0 / Complex(1.0, omega * tau);
        EXPECT_LT(std::abs(delayed.drain / at_once.drain / factor - 1.0), 1e-5);
        EXPECT_LT(std::abs(delayed.bulk / at_once.bulk - 1.0), 1e-12);
        // At Vds = 0 the source has the drain's charge, and the gate the rest
        const Complex gate = -(2.0 * at_once.drain * factor + at_once.bulk);
        EXPECT_LT(std::abs(delayed.gate / gate - 1.0), 1e-5);
    }
}

// After a small step of the gate the current that charges the channel falls
// as exp(-t / tau), and brings the charge of the capacitance
TEST(Bsim4ChannelDelay, TransientAfterAStepByTheManual) {
    const Real tau = relaxation_time("1.1005", 8);
    const Complex c = small_signal("VG g 0 1.1005 AC 1\nVD d 0 0\nVB b 0 0", transistor(kSimple), "1").drain;
    const Real charge = -2.0 * c.imag() / (2 * std::numbers::pi) * 1e-3;  // for 1 mV, of both ends of the channel
    const std::string netlist = "VG g 0 PWL(0 1.1 1p 1.1 1.001p 1.101 1 1.101)\nVD d 0 0\nVB b 0 0" +
                                transistor(kSimple + "trnqsmod=1");
    const Real step = tau / 400;
    for (const char* options : {"\n.options method=trap", "\n.options method=gear", "\n.options method=trbdf2",
                                "\n.options adaptive_step=1 lte_reltol=1e-7 chgtol=1e-22"}) {
        SCOPED_TRACE(options);
        const auto result = transient(netlist + options, 1e-12 + 6 * tau, step);
        for (const Real times : {0.5, 1.0, 2.0, 4.0}) {
            const Real time = 1.0005e-12 + times * tau;
            const Real expected = charge / tau * std::exp(-times);
            EXPECT_NEAR(current_at(result, 0, time), expected, 2e-3 * charge / tau) << times;
            EXPECT_NEAR(current_at(result, 1, time), -0.5 * expected, 1e-3 * charge / tau) << times;
            EXPECT_NEAR(current_at(result, 2, time), 0.0, 1e-6 * charge / tau) << times;
        }
    }
}

TEST(Bsim4ChannelDelay, AcAgainstNgspice) {
    struct Reference {
        const char *card, *instance;
        bool p_channel;
        Real gate, drain;
        const char* input;
        Currents at_10_ghz;
    };
    const Reference references[] = {
        {"acnqsmod=1", "", false, 1.2, 1.0, "VG", {{1.2432243405e-03, 6.2053203725e-03}, {1.4525068021e-03, -2.9321038037e-03}, {0.0, -7.5659297618e-04}}},
        {"acnqsmod=1 xpart=1 cgso=1e-10 cgdo=2e-10", "", false, 1.0, 0.1, "VD", {{-9.6746357611e-04, -2.6298818174e-03}, {3.2241778182e-03, 6.0756532636e-03}, {0.0, -1.9876769767e-03}}},
        {"acnqsmod=1 xrcrg1=5 xrcrg2=4 capmod=0", "nf=4", true, -0.8, -0.5, "VG", {{1.5288018133e-03, 2.8025029931e-03}, {-5.5494018356e-04, -1.0954947180e-03}, {0.0, -8.1857474508e-04}}},
        {"", "acnqsmod=1 m=3", false, 1.2, -0.7, "VG", {{2.2055556319e-03, 2.2388709894e-02}, {-6.8350015202e-03, -9.9937950114e-03}, {0.0, -2.2574229876e-03}}},
        {"acnqsmod=1 capmod=1 xpart=.5", "", false, 0.45, 0.8, "VG", {{6.8087987188e-04, 2.9362287338e-03}, {-3.3160262845e-04, -8.5895410218e-04}, {0.0, -1.2711160149e-03}}},
        {"acnqsmod=1 rgatemod=2 rshg=20", "", false, 1.2, 1.0, "VG", {{2.9077763767e-03, 2.7030585722e-03}, {-5.3095264942e-04, -2.0725809318e-03}, {-2.2397706080e-04, -5.1565287483e-04}}},
    };
    for (const auto& r : references) {
        SCOPED_TRACE(std::string(r.card) + " " + r.instance);
        const std::string input = r.input;
        const Currents i = small_signal("VG g 0 " + std::to_string(r.gate) + (input == "VG" ? " AC 1" : "") + "\nVD d 0 " +
                                            std::to_string(r.drain) + (input == "VD" ? " AC 1" : "") + "\nVB b 0 0",
                                        transistor(r.card, r.instance, r.p_channel), "10g");
        EXPECT_LT(std::abs(i.gate - r.at_10_ghz.gate), 1e-7 * std::abs(r.at_10_ghz.gate));
        EXPECT_LT(std::abs(i.drain - r.at_10_ghz.drain), 1e-7 * std::abs(r.at_10_ghz.drain));
        EXPECT_LT(std::abs(i.bulk - r.at_10_ghz.bulk), 1e-7 * std::abs(r.at_10_ghz.bulk));
    }
}

// Steps of 0.1 ps here and of 0.02 ps there
TEST(Bsim4ChannelDelay, TransientAgainstNgspice) {
    struct Reference {
        const char *card, *instance;
        bool p_channel;
        const char *gate, *drain;
        std::vector<Real> gate_current, drain_current;  ///< At the times below [A]
    };
    const std::vector<Real> times = {58e-12, 75e-12, 95e-12, 150e-12, 285e-12, 340e-12};
    const Reference references[] = {
        {"trnqsmod=1", "", false, "pulse(0 1.2 50p 20p 20p 200p)", "1",
         {1.425970e-03, 1.627310e-03, 2.821470e-05, 4.052650e-10, -1.815460e-03, -1.945300e-04},
         {-7.002520e-04, 3.546340e-04, 9.949780e-04, 1.006280e-03, 8.635260e-04, 7.781220e-05}},
        {"trnqsmod=1 xpart=1", "", false, "1.1", "pwl(0 .8 50p .8 100p -.6)",
         {3.420560e-04, 1.861500e-03, 2.416820e-03, 2.054230e-12, -9.130660e-15, -9.130660e-15},
         {1.936810e-04, -9.031070e-04, -4.104230e-03, -2.234820e-03, -2.234820e-03, -2.234820e-03}},
        {"trnqsmod=1 capmod=0", "m=2 nf=2", false, "pwl(0 1 50p 1 60p -.5)", ".4",
         {-8.312220e-03, -1.128010e-03, -8.393190e-04, -3.722790e-04, -5.061410e-05, -2.244990e-05},
         {4.011090e-03, 4.512030e-04, 3.357270e-04, 1.489120e-04, 2.024570e-05, 8.979950e-06}},
        {"", "trnqsmod=1", true, "pulse(0 -1.2 50p 20p 20p 200p)", "-1",
         {-1.392290e-03, -1.851940e-03, -4.111760e-04, -6.555840e-06, 1.596170e-03, 1.640450e-04},
         {6.914530e-04, 3.323790e-04, -2.445630e-04, -4.065890e-04, -7.757540e-04, -6.561790e-05}},
    };
    for (const auto& r : references) {
        SCOPED_TRACE(std::string(r.card) + " " + r.instance);
        const auto result = transient(std::string("VG g 0 ") + r.gate + "\nVD d 0 " + r.drain + "\nVB b 0 0" +
                                          transistor(r.card, r.instance, r.p_channel) + "\n.options method=trap",
                                      350e-12, 0.1e-12);
        for (std::size_t k = 0; k < times.size(); ++k) {
            EXPECT_NEAR(current_at(result, 0, times[k]), r.gate_current[k], 1e-6) << times[k];
            EXPECT_NEAR(current_at(result, 1, times[k]), r.drain_current[k], 1e-6) << times[k];
        }
    }
}

// Each selects the delay of its own analysis only
TEST(Bsim4ChannelDelay, EachSelectorHasItsAnalysis) {
    const std::string sources = "VG g 0 PULSE(0 1.2 5p 5p 5p 20p) AC 1\nVD d 0 1\nVB b 0 0";
    const Currents plain = small_signal(sources, transistor(""), "10g");
    const Currents other = small_signal(sources, transistor("trnqsmod=1"), "10g");
    EXPECT_EQ(plain.gate, other.gate);
    EXPECT_EQ(plain.drain, other.drain);
    const auto a = transient(sources + transistor(""), 20e-12, 0.5e-12);
    const auto b = transient(sources + transistor("acnqsmod=1"), 20e-12, 0.5e-12);
    ASSERT_EQ(a.timepoints.size(), b.timepoints.size());
    for (std::size_t i = 0; i < a.timepoints.size(); ++i) {
        ASSERT_EQ(a.timepoints[i].branch_currents, b.timepoints[i].branch_currents) << i;
    }
}

namespace {

std::string amplifier(const std::string& input) {
    return "VDD dd 0 1.2\nVG in 0 0.7 " + input + "\nRS in g 200\nRD dd d 2k\nVB b 0 0\nCL d 0 1f" +
           transistor("acnqsmod=1 cgso=1e-10 cgdo=1e-10");
}

}  // namespace

TEST(Bsim4ChannelDelay, PolesAndZerosFollowAc) {
    auto parsed = parse(amplifier("AC 1") + "\n.pz in 0 d 0 vol pz\n.ac dec 1 1e7 1e12");
    const auto r = PoleZeroSolver::analyze(*parsed.circuit, parsed.config);
    ASSERT_TRUE(r.success) << r.error_message;
    // Two currents with a relaxation time beside the nodes d and g
    EXPECT_EQ(r.poles.size(), 4u);
    const auto ac = solvers::ACSolver(*parsed.circuit, parsed.config).solve();
    ASSERT_EQ(ac.frequency_points.size(), 6u);
    for (const auto& point : ac.frequency_points) {
        const Complex s(0, 2 * std::numbers::pi * point.frequency);
        Complex gain = r.dc_gain;
        for (const auto& zero : r.zeros) gain *= 1.0 - s / zero.value;
        for (const auto& pole : r.poles) gain /= 1.0 - s / pole.value;
        EXPECT_LT(std::abs(gain / point.solution.at(parsed.circuit->get_node_id("d") - 1) - 1.0), 1e-6) << point.frequency;
    }
}

// The noise at the drain with the delay of the channel, against ngspice-47
TEST(Bsim4ChannelDelay, NoiseAgainstNgspice) {
    auto parsed = parse("VDD dd 0 1.2\nVG in 0 0.7 AC 1\nRS in g 200\nRD dd d 2k\nCL d 0 1f\nM1 d g 0 0 nm L=1u W=10u\n"
                        ".model nm nmos level=14 vth0=0.4 version=4.8.3 cgso=1e-10 cgdo=1e-10 acnqsmod=1\n"
                        ".ac dec 1 1e6 1e11\n.noise v(d) VG dec 1 1e6 1e11");
    const auto noise = solvers::NoiseSolver(*parsed.circuit, parsed.config).solve("VG", parsed.circuit->get_node_id("d"));
    const std::vector<Real> expected = {1.68626e-08, 1.09405e-08, 1.01591e-08, 9.96226e-09, 5.9397e-09, 7.45451e-10};
    ASSERT_EQ(noise.output_noise.size(), expected.size());
    for (std::size_t i = 0; i < expected.size(); ++i) EXPECT_NEAR(noise.output_noise[i] / expected[i], 1.0, 1e-5) << i;
}

TEST(Bsim4ChannelDelay, WhatIsNotAccepted) {
    auto error = [](const std::string& netlist) -> std::string {
        try {
            auto parsed = parse(netlist);
            if (parsed.config.distortion.enabled) {
                return solvers::DistortionSolver(*parsed.circuit, parsed.config).solve(parsed.config.distortion).error_message;
            }
        } catch (const std::exception& e) {
            return e.what();
        }
        return "";
    };
    const std::string sources = "VG g 0 1 DISTOF1 1\nVD d 0 1\nVB b 0 0";
    EXPECT_NE(error(sources + transistor("acnqsmod=1") + "\n.disto dec 1 1meg 1meg").find("ACNQSMOD=0"), std::string::npos);
    EXPECT_EQ(error(sources + transistor("trnqsmod=1") + "\n.disto dec 1 1meg 1meg"), "");
    EXPECT_NE(error(sources + transistor("acnqsmod=1 xrcrg1=0")).find("XRCRG1"), std::string::npos);
    EXPECT_NE(error(sources + transistor("trnqsmod=1 xrcrg1=-1")).find("XRCRG1"), std::string::npos);
    EXPECT_EQ(error(sources + transistor("xrcrg1=0")), "");

    std::vector<std::string> unused;
    devices::bsim4_params_from_model({{"acnqsmod", 2}, {"trnqsmod", -1}}, "nm", &unused);
    EXPECT_EQ(unused, (std::vector<std::string>{"acnqsmod", "trnqsmod"}));
}
