// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// tests/unit/test_voltage_limiting.cpp
// Unit tests for Voltage Limiting algorithm

#include <gtest/gtest.h>
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/core/device_utils.hpp"
#include "kirimaspice/devices/diode.hpp"
#include "kirimaspice/devices/jfet.hpp"
#include <spdlog/spdlog.h>
#include <cmath>

using namespace kirimaspice;

class VoltageLimitingTest : public ::testing::Test {
protected:
    void SetUp() override {
        // Set log level to info to see convergence progress
        spdlog::set_level(spdlog::level::info);
    }
};

// Test 1: Device utils - Vcrit calculation
TEST_F(VoltageLimitingTest, VcritCalculation) {
    // Typical diode: IS=1e-14A, VT=26mV at 300K
    Real vt = 0.02585;  // 300K
    Real is = 1e-14;

    Real vcrit = core::compute_vcrit(vt, is);

    // Vcrit = VT * ln(VT / (√2 * IS))
    // Vcrit = 0.02585 * ln(0.02585 / (1.414 * 1e-14))
    // Vcrit ≈ 0.730V
    EXPECT_NEAR(vcrit, 0.730, 0.01);
}

/// The voltage of a diode (IS = 1e-14 A, N = 1, 27 °C) behind a resistor:
/// (VCC - V) / R = IS (exp(V / VT) - 1) + GMIN V, by bisection
Real diode_voltage(Real vcc, Real resistance) {
    const Real vt = 1.380649e-23 * 300.15 / 1.602176634e-19;
    Real low = 0.0, high = 1.0;
    for (int i = 0; i < 100; ++i) {
        const Real v = 0.5 * (low + high);
        ((vcc - v) / resistance > 1e-14 * std::expm1(v / vt) + 1e-12 * v ? low : high) = v;
    }
    return low;
}

// Test 5: Diode circuit - Voltage limiting enabled (default behavior)
TEST_F(VoltageLimitingTest, DiodeCircuit_ConvergesSuccessfully) {
    // Simple diode circuit that converges with voltage limiting
    std::string netlist = R"(Simple Diode Circuit
Vcc 1 0 DC 5
R1 1 2 1k
D1 2 0 DIODE
.MODEL DIODE D (IS=1e-14 N=1.0)
.DC Vcc 5 5 1
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);
    ASSERT_TRUE(result.circuit) << "Failed to parse netlist";

    solvers::DCSolver solver(*result.circuit, result.config);
    DenseVector solution;
    SolverStats stats;
    auto status = solver.solve(solution, stats);

    ASSERT_EQ(status, ConvergenceStatus::SUCCESS) << "DC solve failed with voltage limiting";

    // Node 2 should be close to diode forward voltage (~0.7V)
    Real v_diode = solution[1];  // Node 2 is at index 1
    EXPECT_NEAR(v_diode, diode_voltage(5.0, 1e3), 1e-6);

    spdlog::info("Diode circuit converged in {} iterations, V_D={:.6f}V",
                 stats.total_iterations, v_diode);
}

// Test 6: BJT circuit - Voltage limiting improves convergence
TEST_F(VoltageLimitingTest, BJTCircuit_ImprovedConvergence) {
    // BJT circuit with high base resistor (can be difficult to converge)
    std::string netlist = R"(* BJT Common Emitter Circuit

* BJT model (2N3904)
.MODEL 2N3904 NPN (IS=1e-14 BF=200 NF=1.0 VAF=100 IKF=0.3
+                  ISE=3e-13 NE=2.0 BR=3.0 NR=1.0 VAR=100 IKR=0.3
+                  ISC=0 NC=2.0 RB=1 RE=0.1 RC=1)

Vcc vcc 0 DC 12
Vin in 0 DC 2
Rin in base 100k
Rbe base 0 10k
Q1 collector base emitter 2N3904
Rc vcc collector 4.7k
Re emitter 0 1k
.DC Vin 0 5 0.5
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);
    ASSERT_TRUE(result.circuit) << "Failed to parse netlist";

    solvers::DCSolver solver(*result.circuit, result.config);
    DenseVector solution;
    SolverStats stats;
    auto status = solver.solve(solution, stats);

    EXPECT_EQ(status, ConvergenceStatus::SUCCESS)
        << "DC solve with voltage limiting failed for BJT circuit";

    if (status == ConvergenceStatus::SUCCESS) {
        spdlog::info("BJT circuit converged in {} iterations", stats.total_iterations);

        // All node voltages should be between 0 and Vcc
        for (std::size_t i = 0; i < result.circuit->num_nodes() - 1; ++i) {
            Real v = solution[i];
            EXPECT_GE(v, 0.0) << "Node voltage below GND at index " << i;
            EXPECT_LE(v, 12.0) << "Node voltage above Vcc at index " << i;
        }
    }
}

// Test 7: Diode circuit - Voltage limiting with high forward voltage
TEST_F(VoltageLimitingTest, DiodeCircuit_HighForwardVoltage) {
    // Circuit with very high supply voltage
    std::string netlist = R"(* High Voltage Diode Test
Vcc 1 0 DC 100
R1 1 2 10k
D1 2 0 DIODE
.MODEL DIODE D (IS=1e-14 N=1.0)
.DC Vcc 100 100 1
.end
)";

    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);
    ASSERT_TRUE(result.circuit) << "Failed to parse netlist";

    solvers::DCSolver solver(*result.circuit, result.config);
    DenseVector solution;
    SolverStats stats;
    auto status = solver.solve(solution, stats);

    EXPECT_EQ(status, ConvergenceStatus::SUCCESS)
        << "DC solve failed for high voltage diode circuit";

    if (status == ConvergenceStatus::SUCCESS) {
        spdlog::info("High voltage circuit converged in {} iterations", stats.total_iterations);

        // Node 2 should be close to diode forward voltage (~0.7V)
        Real v_diode = solution[1];  // Node 2 is at index 1
        EXPECT_NEAR(v_diode, diode_voltage(100.0, 1e4), 1e-6);
    }
}

// ----------------------------------------------------------------------------
// Junction step limiting (core::limit_junction_step). The rule is that of
// SPICE2's junction limiting: above Vcrit, a step of more than 2·nV_T from
// the last evaluated voltage vold becomes vold + nV_T·ln(1 + Δ/nV_T); from
// zero or reverse bias it starts at nV_T·ln(vnew/nV_T). A converged iterate
// (vnew = vold) is never changed, so the solution is that of the device
// equation.
// ----------------------------------------------------------------------------

namespace {
constexpr Real kNvt = 1.380649e-23 * 300.15 / 1.602176634e-19;  // kT/q at 27 °C
constexpr Real kIs = 1e-14;

Real shockley(Real v) { return kIs * (std::exp(v / kNvt) - 1.0); }
}  // namespace

TEST_F(VoltageLimitingTest, StepBelowVcritIsNotLimited) {
    const Real vcrit = core::compute_vcrit(kNvt, kIs);
    EXPECT_DOUBLE_EQ(core::limit_junction_step(vcrit - 0.01, 0.0, kNvt, vcrit), vcrit - 0.01);
}

TEST_F(VoltageLimitingTest, SmallStepAboveVcritIsNotLimited) {
    const Real vcrit = core::compute_vcrit(kNvt, kIs);
    const Real vold = 0.8;
    const Real vnew = vold + 1.9 * kNvt;  // within 2·nV_T
    EXPECT_DOUBLE_EQ(core::limit_junction_step(vnew, vold, kNvt, vcrit), vnew);
}

TEST_F(VoltageLimitingTest, LargeStepAboveVcritIsLogarithmic) {
    const Real vcrit = core::compute_vcrit(kNvt, kIs);
    const Real vold = 0.6;
    const Real vnew = 1.0;
    EXPECT_NEAR(core::limit_junction_step(vnew, vold, kNvt, vcrit),
                vold + kNvt * std::log(1.0 + (vnew - vold) / kNvt), 1e-15);
}

TEST_F(VoltageLimitingTest, StepFromZeroStartsAtTheKnee) {
    const Real vcrit = core::compute_vcrit(kNvt, kIs);
    EXPECT_NEAR(core::limit_junction_step(5.0, 0.0, kNvt, vcrit),
                kNvt * std::log(5.0 / kNvt), 1e-15);
}

TEST_F(VoltageLimitingTest, ConvergedIterateIsNotChanged) {
    const Real vcrit = core::compute_vcrit(kNvt, kIs);
    EXPECT_DOUBLE_EQ(core::limit_junction_step(0.9, 0.9, kNvt, vcrit), 0.9);
}

// Into reverse bias a step ends at 2 vold - 1, or at -vold - 1 from a forward
// voltage (core::limit_reverse_junction_step)
TEST_F(VoltageLimitingTest, StepIntoReverseBias) {
    EXPECT_DOUBLE_EQ(core::limit_reverse_junction_step(-10.0, 0.6), -1.6);
    EXPECT_DOUBLE_EQ(core::limit_reverse_junction_step(-10.0, 0.0), -1.0);
    EXPECT_DOUBLE_EQ(core::limit_reverse_junction_step(-10.0, -2.0), -5.0);
    EXPECT_DOUBLE_EQ(core::limit_reverse_junction_step(-4.0, -2.0), -4.0);
    EXPECT_DOUBLE_EQ(core::limit_reverse_junction_step(0.3, -5.0), 0.3);
    EXPECT_DOUBLE_EQ(core::limit_reverse_junction_step(-30.0, -30.0), -30.0);
}

// A source across a diode fixes its voltage, so the source current is the
// Shockley current. Above Vcrit (0.73 V here) the result must still be the
// equation's, as ngspice-47 gives (-0.2708 A at 0.8 V).
TEST_F(VoltageLimitingTest, DiodeCurrentAboveVcritFollowsShockley) {
    for (const Real v : {0.75, 0.8, 0.9}) {
        const std::string netlist =
            "diode above Vcrit\nV1 a 0 DC " + std::to_string(v) +
            "\nD1 a 0 DM\n.MODEL DM D(IS=1e-14 N=1)\n.end\n";
        parser::NetlistParser parser;
        auto result = parser.parse_string(netlist);
        ASSERT_TRUE(result.circuit);
        solvers::DCSolver solver(*result.circuit, result.config);
        DenseVector solution;
        SolverStats stats;
        ASSERT_EQ(solver.solve(solution, stats), ConvergenceStatus::SUCCESS) << "V = " << v;
        const Real expected = -shockley(v);
        EXPECT_NEAR(solver.get_branch_current("V1").value(), expected, 1e-6 * std::abs(expected))
            << "V = " << v;
    }
}

// 5 V through 10 Ohm into the diode: V + 10·I(V) = 5 with I the Shockley
// current. The exact solution, found here by bisection on the equation, is
// V = 0.811279 V, I = 0.418872 A; the Newton iteration has to cross Vcrit.
TEST_F(VoltageLimitingTest, DiodeWithSeriesResistorAboveVcrit) {
    const std::string netlist =
        "diode and resistor\nV1 in 0 DC 5\nR1 in a 10\nD1 a 0 DM\n"
        ".MODEL DM D(IS=1e-14 N=1)\n.end\n";
    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);
    ASSERT_TRUE(result.circuit);
    solvers::DCSolver solver(*result.circuit, result.config);
    DenseVector solution;
    SolverStats stats;
    ASSERT_EQ(solver.solve(solution, stats), ConvergenceStatus::SUCCESS);

    Real lo = 0.0, hi = 5.0;
    for (int i = 0; i < 200; ++i) {
        const Real mid = 0.5 * (lo + hi);
        (mid + 10.0 * shockley(mid) - 5.0 < 0.0 ? lo : hi) = mid;
    }
    // Newton stops when the change of each node is within VNTOL (1 uV by
    // default), so the node voltage is as exact as that and the current as
    // VNTOL / 10 Ohm.
    const Real vntol = result.config.dc.vntol;
    const NodeId a = result.circuit->get_node_id("a");
    EXPECT_NEAR(solution[a - 1], lo, vntol);
    EXPECT_NEAR(solver.get_branch_current("V1").value(), -(5.0 - lo) / 10.0, vntol / 10.0);
}

// NPN with V_BE = 0.8 V and V_CE = 5 V: the base-collector junction is
// reverse biased by 4.2 V, so I_C = IS·(exp(V_BE/V_T) - 1) and
// I_B = I_C / BF to within 1e-15 relative (Ebers-Moll, no Early effect).
TEST_F(VoltageLimitingTest, NpnCurrentsAboveVcritFollowEbersMoll) {
    const std::string netlist =
        "npn above Vcrit\nVB b 0 DC 0.8\nVC c 0 DC 5\nQ1 c b 0 QM\n"
        ".MODEL QM NPN(IS=1e-14 BF=100)\n.end\n";
    parser::NetlistParser parser;
    auto result = parser.parse_string(netlist);
    ASSERT_TRUE(result.circuit);
    solvers::DCSolver solver(*result.circuit, result.config);
    DenseVector solution;
    SolverStats stats;
    ASSERT_EQ(solver.solve(solution, stats), ConvergenceStatus::SUCCESS);
    const Real ic = shockley(0.8);
    EXPECT_NEAR(solver.get_branch_current("VC").value(), -ic, 1e-6 * ic);
    EXPECT_NEAR(solver.get_branch_current("VB").value(), -ic / 100.0, 1e-6 * ic / 100.0);
}

// .OPTIONS VOLTAGE_LIMITING=0 turns the junction limiting off (Reference
// Manual, Options); without the option it stays on. Either way the diode
// behind 10 Ohm reaches the solution of V + 10 I(V) = 5.
TEST_F(VoltageLimitingTest, OptionTurnsLimitingOff) {
    for (const bool option_off : {false, true}) {
        std::string netlist =
            "limiting option\nV1 in 0 DC 5\nR1 in a 10\nD1 a 0 DM\n"
            ".MODEL DM D(IS=1e-14 N=1)\n";
        if (option_off) {
            netlist += ".OPTIONS VOLTAGE_LIMITING=0\n";
        }
        netlist += ".end\n";
        parser::NetlistParser parser;
        auto result = parser.parse_string(netlist);
        ASSERT_TRUE(result.circuit);
        solvers::DCSolver solver(*result.circuit, result.config);
        DenseVector solution;
        SolverStats stats;
        ASSERT_EQ(solver.solve(solution, stats), ConvergenceStatus::SUCCESS);

        auto* diode = dynamic_cast<devices::Diode*>(result.circuit->get_device("D1").get());
        ASSERT_NE(diode, nullptr);
        EXPECT_EQ(diode->voltage_limiting_enabled(), !option_off);
        const NodeId a = result.circuit->get_node_id("a");
        EXPECT_NEAR(solution[a - 1], 0.8112793029, result.config.dc.vntol);
    }
}

// The JFET takes the option too (Reference Manual, Options: 0 turns the
// junction limiting off in every device). Its gate behind 1 kOhm, with
// drain and source grounded, is two junctions in parallel:
// (1 - V) / 1000 = 2 IS (exp(V / Vt) - 1), the GMIN of 1e-12 S being below
// the tolerance; a drive this small converges without limiting too. After
// the solve, a stamp at a gate of 3 V is limited only with the option on.
TEST_F(VoltageLimitingTest, OptionTurnsJfetLimitingOff) {
    constexpr Real is = 1e-14;
    const Real vt = core::compute_thermal_voltage(300.15);
    Real expected = 0.6;
    for (int i = 0; i < 50; ++i) {
        const Real f = (1.0 - expected) / 1000.0 - 2.0 * is * std::expm1(expected / vt);
        const Real df = -1e-3 - 2.0 * is / vt * std::exp(expected / vt);
        expected -= f / df;
    }
    for (const bool option_off : {false, true}) {
        SCOPED_TRACE(option_off ? "VOLTAGE_LIMITING=0" : "default");
        std::string netlist =
            "jfet limiting option\nV1 in 0 DC 1\nR1 in g 1k\nJ1 0 g 0 JM\n"
            ".MODEL JM NJF(IS=1e-14 N=1)\n";
        if (option_off) {
            netlist += ".OPTIONS VOLTAGE_LIMITING=0\n";
        }
        netlist += ".end\n";
        parser::NetlistParser parser;
        auto result = parser.parse_string(netlist);
        ASSERT_TRUE(result.circuit);
        solvers::DCSolver solver(*result.circuit, result.config);
        DenseVector solution;
        SolverStats stats;
        ASSERT_EQ(solver.solve(solution, stats), ConvergenceStatus::SUCCESS);

        auto device = result.circuit->get_device("J1");
        auto* jfet = dynamic_cast<devices::JFET_N*>(device.get());
        ASSERT_NE(jfet, nullptr);
        EXPECT_EQ(jfet->voltage_limiting_enabled(), !option_off);
        const NodeId g = result.circuit->get_node_id("g");
        EXPECT_NEAR(solution[g - 1], expected, result.config.dc.vntol);

        DenseVector far = solution;
        far[g - 1] = 3.0;
        MNASystem mna;
        mna.resize(static_cast<std::uint32_t>(far.size()), 0);
        mna.zero();
        jfet->stamp_dc_nonlinear(mna, far);
        EXPECT_EQ(jfet->limited_in_last_stamp(), !option_off);
    }
}

int main(int argc, char** argv) {
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
