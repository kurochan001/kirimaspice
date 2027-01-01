// Copyright (c) 2027 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The small-signal response of a transistor whose base resistance depends on
// the bias (RBM below RB, with and without IRB). At a frequency near 0 it is
// by definition the slope of the DC characteristic, so the expected values
// come from DC solutions beside the operating point. ngspice leaves the slope
// of the resistance out and gives other values (KNOWN_ISSUES.md).

#include <gtest/gtest.h>

#include <cmath>
#include <string>
#include <vector>

#include <fmt/format.h>

#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/solvers/distortion_solver.hpp"
#include "kirimaspice/solvers/pole_zero_solver.hpp"
#include "kirimaspice/solvers/sensitivity_analyzer.hpp"
#include "kirimaspice/solvers/transfer_function_solver.hpp"

using namespace kirimaspice;

namespace {

const std::string kCard = "IS=1e-15 BF=150 VAF=80 VAR=20 IKF=10m IKR=5m RB=200 RC=2 RE=0.5 ";

struct Stage {
    std::string type = "NPN";
    std::string resistance = "RBM=20";
    double base = 0.8;      // of the NPN-like device
    double supply = 5.0;
};

// A common-emitter stage, its base driven through 10 ohms
parser::NetlistParseResult stage(const Stage& s, double base, const std::string& lines = "") {
    const double sign = s.type == "NPN" ? 1.0 : -1.0;
    parser::NetlistParser parser;
    return parser.parse_string("t\nVCC vcc 0 " + std::to_string(sign * s.supply) + "\nVB b0 0 DC " +
                               fmt::format("{:.17g}", sign * base) + " AC 1 DISTOF1 1m\nRS b0 b 10\nRC vcc c 200\nQ1 c b 0 qn\n.model qn " +
                               s.type + "(" + kCard + s.resistance +
                               ")\n.options reltol=1e-12 abstol=1e-18 vntol=1e-15 itl1=500\n" + lines + "\n.end\n");
}

double collector(const Stage& s, double base) {
    const auto parsed = stage(s, base);
    solvers::DCSolver solver(*parsed.circuit, parsed.config);
    DenseVector x;
    SolverStats stats;
    EXPECT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS);
    return x.at(parsed.circuit->get_node_id("c") - 1);
}

// dV(c)/dVB from four DC solutions, with an error of the fourth order
double dc_slope(const Stage& s) {
    const double h = 2e-4, sign = s.type == "NPN" ? 1.0 : -1.0;
    const auto v = [&](double k) { return collector(s, s.base + k * h); };
    return sign * (8.0 * (v(1) - v(-1)) - (v(2) - v(-2))) / (12.0 * h);
}

std::vector<Stage> stages() {
    std::vector<Stage> all;
    for (const std::string type : {"NPN", "PNP"}) {
        for (const std::string resistance : {"RBM=20", "RBM=20 IRB=50u", "RBM=300 IRB=20u", ""}) {
            all.push_back({type, resistance});
            all.push_back({type, resistance, 0.95});       // saturated
            all.push_back({type, resistance, 0.75, -3.0});  // the collector junction forward biased
        }
    }
    return all;
}

std::string name_of(const Stage& s) { return s.type + " " + s.resistance + " " + std::to_string(s.base); }

}  // namespace

TEST(BJTSmallSignal, TransferFunctionAndSensitivityAreTheSlopeOfTheDCCurve) {
    for (const auto& s : stages()) {
        SCOPED_TRACE(name_of(s));
        const double slope = dc_slope(s);
        const auto parsed = stage(s, s.base, ".tf v(c) VB\n.sens v(c)\n.pz b0 0 c 0 vol pz");
        const auto tf = TransferFunctionSolver(*parsed.circuit, parsed.config).analyze();
        ASSERT_TRUE(tf.success);
        EXPECT_NEAR(tf.transfer_gain, slope, 1e-6 * std::abs(slope));
        const auto pz = PoleZeroSolver::analyze(*parsed.circuit, parsed.config);
        ASSERT_TRUE(pz.success) << pz.error_message;
        EXPECT_NEAR(pz.dc_gain, slope, 1e-6 * std::abs(slope));
        const auto sens = solvers::SensitivityAnalyzer(*parsed.circuit, parsed.config).analyze();
        ASSERT_TRUE(sens.success);
        bool found = false;
        for (const auto& entry : sens.sensitivities) {
            if (entry.device_name != "VB") continue;
            found = true;
            EXPECT_NEAR(entry.sensitivity, slope, 1e-6 * std::abs(slope));
        }
        EXPECT_TRUE(found);
    }
}

// The second harmonic of a small input A cos(wt) near frequency 0 is A^2 / 4
// times the second derivative of the DC curve: the curvature is that of the
// currents only where the small-signal matrix is their derivative
TEST(BJTSmallSignal, SecondHarmonicIsTheCurvatureOfTheDCCurve) {
    for (const auto& s : stages()) {
        SCOPED_TRACE(name_of(s));
        const double h = 5e-4, v0 = collector(s, s.base);
        const auto second = [&](double k) { return (collector(s, s.base + k * h) - 2 * v0 + collector(s, s.base - k * h)) / (k * k * h * h); };
        const double curvature = (4 * second(1) - second(2)) / 3, expected = curvature * 1e-6 / 4;
        const auto parsed = stage(s, s.base, ".disto lin 1 1m 1m");
        const auto result = solvers::DistortionSolver(*parsed.circuit, parsed.config).solve(parsed.config.distortion);
        ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS) << result.error_message;
        ASSERT_EQ(result.products.at(0).name, "2f1");
        const Complex phasor = result.products[0].phasors.at(0).at(parsed.circuit->get_node_id("c") - 1);
        EXPECT_NEAR(phasor.real(), expected, 1e-4 * std::abs(expected));
    }
}
