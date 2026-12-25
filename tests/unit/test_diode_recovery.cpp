// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The soft reverse recovery of a diode, VP: the stored charge Q follows the
// current I(V) of the junction by Q + VP TT dQ/dt = TT I(V), and the current of
// the diode is I(V) + (1 - VP) dQ/dt (the ngspice manual, section 7.2.2).
// Both together give TT dQ/dt + Q = TT I for the current I through the diode,
// from which the expected values follow. Those of the circuit with an
// inductor are of ngspice-47 (run 2026-12-25 with reltol=1e-7 abstol=1e-10
// vntol=1e-8 and steps of 0.05 ns).

#include <gtest/gtest.h>

#include <cmath>
#include <complex>
#include <memory>
#include <numbers>
#include <string>
#include <vector>

#include "kirimaspice/core/constants.hpp"
#include "kirimaspice/devices/diode.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/ac_solver.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"

using namespace kirimaspice;

namespace {

parser::NetlistParseResult parse(const std::string& body) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string("t\n" + body + "\n.end\n");
    parsed.config.temperature = 300.15;
    return parsed;
}

DenseVector operating_point(parser::NetlistParseResult& parsed) {
    solvers::DCSolver solver(*parsed.circuit, parsed.config);
    DenseVector x;
    SolverStats stats;
    EXPECT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS);
    return x;
}

auto transient(parser::NetlistParseResult& parsed, double stop, double step) {
    solvers::TransientSolver solver(*parsed.circuit, parsed.config);
    auto result = solver.solve(0.0, stop, step);
    EXPECT_EQ(result.status, ConvergenceStatus::SUCCESS);
    return result;
}

}  // namespace

// Nothing of it is left at the operating point: the node holds the current of
// the junction, 1 V for 1 A
TEST(DiodeRecovery, OperatingPointIsThatWithoutIt) {
    const std::string circuit = ".options reltol=1e-9 vntol=1e-12\nV1 a 0 0.9\nR1 a b 10\n"
                                "D1 b 0 DM AREA=2\n.model DM D IS=1n N=1.5 TT=30n CJO=5p";
    auto plain = parse(circuit), soft = parse(circuit + " VP=0.2");
    const auto x = operating_point(plain), y = operating_point(soft);
    const auto b = plain.circuit->get_node_id("b") - 1;
    ASSERT_EQ(b, soft.circuit->get_node_id("b") - 1);
    EXPECT_NEAR(y[b], x[b], 1e-9);
    const auto diode = std::dynamic_pointer_cast<devices::Diode>(soft.circuit->get_device("D1"));
    EXPECT_NEAR(y[soft.circuit->get_node_id("D1#qp") - 1], diode->get_current(y[b]), 1e-9);
    EXPECT_FALSE(plain.circuit->has_node("D1#qp"));
}

// The admittance g + (1 - VP) j w TT g / (1 + j w VP TT) + j w Cj
TEST(DiodeRecovery, Admittance) {
    for (const double vp : {0.05, 0.3, 1.0}) {
        auto parsed = parse("V1 0 k 0.6 AC 1\nD1 0 k DM\n.model DM D IS=1n N=1.5 TT=30n CJO=20p VP=" + std::to_string(vp));
        operating_point(parsed);
        const auto diode = std::dynamic_pointer_cast<devices::Diode>(parsed.circuit->get_device("D1"));
        solvers::ACSolver ac(*parsed.circuit, parsed.config);
        for (const double frequency : {1e5, 1e7, 1e9}) {
            const auto result = ac.solve_sweep({.start_freq = frequency, .stop_freq = frequency, .num_points = 1});
            ASSERT_FALSE(result.frequency_points.empty());
            const std::complex<double> jw(0.0, 2.0 * std::numbers::pi * frequency);
            const double g = diode->get_small_signal_conductance(0.6);
            const auto expected = diode->get_conductance(0.6) + (1.0 - vp) * jw * 30e-9 * g / (1.0 + jw * vp * 30e-9) +
                                  jw * diode->get_junction_capacitance(0.6);
            const auto found = -result.frequency_points[0].solution[parsed.circuit->num_nodes() - 1];
            EXPECT_LT(std::abs(found - expected), 1e-9 * std::abs(expected)) << vp << " " << frequency;
        }
    }
}

// Switched from IF to -IR, both held by a high voltage behind a resistor, the
// charge is TT (-IR + (IF + IR) e^(-t/TT)). The junction turns off when its own
// current is 0, after TT ln((1 - VP)(IF + IR)/IR), earlier than without VP
TEST(DiodeRecovery, StorageTime) {
    for (const std::string method : {"trap", "gear"}) {
        for (const double vp : {0.0, 0.1, 0.4}) {
            auto parsed = parse("V1 a 0 PWL(0 2k 10n 2k 10.001n -1k)\nR1 a b 100k\nD1 b 0 DM\n.model DM D IS=1p TT=100n VP=" +
                                std::to_string(vp) + "\n.options method=" + method);
            const auto result = transient(parsed, 150e-9, 0.05e-9);
            const auto b = parsed.circuit->get_node_id("b") - 1;
            double off = 0.0;
            for (const auto& point : result.timepoints) {
                if (point.time > 11e-9 && point.node_voltages[b] < 0.0) {
                    off = point.time - 10e-9;
                    break;
                }
            }
            EXPECT_NEAR(off, 100e-9 * std::log((1.0 - vp) * 3.0), 0.5e-9) << method << " " << vp;
        }
    }
}

// Then the charge that is left goes with the time constant VP TT, and with it
// the current, where without VP it stops at once
TEST(DiodeRecovery, TailOfTheCurrent) {
    for (const bool body_diode : {false, true}) {
        auto parsed = parse("V1 a 0 PWL(0 1 10n 1 10.1n -5)\nR1 a b 10\n" +
                            std::string(body_diode ? "M1 0 b b QM\n.model QM VDMOS CGS=0 CGDMAX=0 CGDMIN=0 CJO=0"
                                                   : "D1 b 0 DM\n.model DM D") +
                            " IS=1p TT=20n VP=0.25");
        const auto result = transient(parsed, 60e-9, 0.02e-9);
        const auto current = [&](double time) {
            for (const auto& point : result.timepoints) {
                if (point.time >= time - 1e-13) return -point.branch_currents.at(0);
            }
            return 0.0;
        };
        EXPECT_NEAR(current(9e-9), 0.03, 0.01) << body_diode;
        EXPECT_LT(current(14e-9), -1e-2) << body_diode;
        for (const double time : {14e-9, 19e-9, 24e-9}) {
            EXPECT_NEAR(current(time + 5e-9) / current(time), std::exp(-1.0), 1e-3) << body_diode << " " << time;
        }
    }
}

TEST(DiodeRecovery, PeakOfNgspice47WithAnInductor) {
    for (const auto& [vp, peak] : {std::pair{"0.1", -2.82404}, {"0.5", -1.23891}}) {
        auto parsed = parse("V1 a 0 PWL(0 10 1u 10 1.01u -50)\nR1 a b 10\nL1 b c 100n\nD1 c 0 DM\n"
                            ".model DM D(IS=1n N=1.5 CJO=50p TT=30n VP=" + std::string(vp) + ")\n.options reltol=1e-7 abstol=1e-10 vntol=1e-8");
        double smallest = 0.0;
        for (const auto& point : transient(parsed, 1.1e-6, 0.05e-9).timepoints) {
            smallest = std::min(smallest, -point.branch_currents.at(0));
        }
        EXPECT_NEAR(smallest, peak, 2e-3 * std::abs(peak)) << vp;
    }
}

TEST(DiodeRecovery, ValuesThatTheModelCannotTake) {
    for (const std::string vp : {"-0.1", "1.1"}) {
        try {
            parse("V1 a 0 1\nD1 a 0 DM\n.model DM D TT=1n VP=" + vp);
            ADD_FAILURE() << vp;
        } catch (const std::exception& e) {
            EXPECT_NE(std::string(e.what()).find("VP must be between 0 and 1"), std::string::npos) << e.what();
        }
    }
    // The node is there from the start or not at all
    auto parsed = parse("V1 a 0 1\nD1 a 0 DM\nD2 a 0 DS\n.model DM D TT=1n\n.model DS D TT=1n VP=0.1");
    EXPECT_FALSE(parsed.circuit->get_device("D1")->set_parameter("VP", 0.1));
    EXPECT_TRUE(parsed.circuit->get_device("D1")->set_parameter("TT", 0.0));
    EXPECT_TRUE(parsed.circuit->get_device("D2")->set_parameter("VP", 0.2));
    EXPECT_FALSE(parsed.circuit->get_device("D2")->set_parameter("TT", 0.0));
}
