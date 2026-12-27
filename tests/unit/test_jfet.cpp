// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// tests/unit/test_jfet.cpp
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "kirimaspice/devices/jfet.hpp"  // Unified JFET template
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/ac_solver.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"

using namespace kirimaspice;
using namespace kirimaspice::devices;

//==============================================================================
// JFET_N - Basic Construction Tests
//==============================================================================
TEST(JFET_N, Construction) {
    JFET_N jfet(1, "J1", 1, 2, 0, 1e-4, -2.0, 0.01, 1e-14, 1.0, 1e-12, 1e-12);

    EXPECT_EQ(jfet.id(), 1);
    EXPECT_EQ(jfet.name(), "J1");
    EXPECT_EQ(jfet.type(), DeviceType::JFET_N);
    EXPECT_EQ(jfet.drain(), 1);
    EXPECT_EQ(jfet.gate(), 2);
    EXPECT_EQ(jfet.source(), 0);
    EXPECT_DOUBLE_EQ(jfet.transconductance_parameter(), 1e-4);
    EXPECT_DOUBLE_EQ(jfet.pinchoff_voltage(), -2.0);
    EXPECT_DOUBLE_EQ(jfet.channel_modulation(), 0.01);
    EXPECT_DOUBLE_EQ(jfet.gate_saturation_current(), 1e-14);
    EXPECT_FALSE(jfet.is_linear());
    EXPECT_TRUE(jfet.is_dynamic());  // Has capacitances
}

TEST(JFET_N, ConstructionWithInvalidParameters) {
    // Negative BETA should throw
    EXPECT_THROW(JFET_N(1, "J1", 1, 2, 0, -1e-4, -2.0, 0.01, 1e-14, 1.0, 1e-12, 1e-12),
                 std::runtime_error);

    // Zero BETA should throw
    EXPECT_THROW(JFET_N(1, "J1", 1, 2, 0, 0.0, -2.0, 0.01, 1e-14, 1.0, 1e-12, 1e-12),
                 std::runtime_error);

    // Negative LAMBDA should throw
    EXPECT_THROW(JFET_N(1, "J1", 1, 2, 0, 1e-4, -2.0, -0.01, 1e-14, 1.0, 1e-12, 1e-12),
                 std::runtime_error);

    // Negative IS should throw
    EXPECT_THROW(JFET_N(1, "J1", 1, 2, 0, 1e-4, -2.0, 0.01, -1e-14, 1.0, 1e-12, 1e-12),
                 std::runtime_error);

    // Zero IS should throw
    EXPECT_THROW(JFET_N(1, "J1", 1, 2, 0, 1e-4, -2.0, 0.01, 0.0, 1.0, 1e-12, 1e-12),
                 std::runtime_error);

    // Negative n should throw
    EXPECT_THROW(JFET_N(1, "J1", 1, 2, 0, 1e-4, -2.0, 0.01, 1e-14, -1.0, 1e-12, 1e-12),
                 std::runtime_error);

    // Negative capacitance should throw
    EXPECT_THROW(JFET_N(1, "J1", 1, 2, 0, 1e-4, -2.0, 0.01, 1e-14, 1.0, -1e-12, 1e-12),
                 std::runtime_error);
}

//==============================================================================
// JFET_N - I-V Characteristic Tests
//==============================================================================
TEST(JFET_N, DrainCurrentCutoffRegion) {
    // Standard N-channel JFET: BETA=1e-4, Vto=-2.0V, LAMBDA=0.01
    JFET_N jfet(1, "J1", 1, 2, 0, 1e-4, -2.0, 0.01);

    // Cutoff region: Vgs < Vto (-2.0V)
    Real vgs = -2.5;  // < -2.0V
    Real vds = 1.0;

    Real id = jfet.get_drain_current(vgs, vds);

    // Id should be zero in cutoff
    EXPECT_NEAR(id, 0.0, 1e-20);
}

TEST(JFET_N, DrainCurrentLinearRegion) {
    JFET_N jfet(1, "J1", 1, 2, 0, 1e-4, -2.0, 0.01);

    // Linear region: Vgs > Vto, Vds < Vgs - Vto
    Real vgs = -1.0;  // > Vto (-2.0V)
    Real vds = 0.5;   // < Vgs - Vto = 1.0V

    // Id = BETA × (2(Vgs - Vto) × Vds - Vds²) × (1 + LAMBDA × Vds)
    // Id = 1e-4 × (2(-1.0 - (-2.0)) × 0.5 - 0.5²) × (1 + 0.01 × 0.5)
    // Id = 1e-4 × (2 × 1.0 × 0.5 - 0.25) × 1.005
    // Id = 1e-4 × (1.0 - 0.25) × 1.005
    // Id = 1e-4 × 0.75 × 1.005 = 7.5375e-5 A

    Real id = jfet.get_drain_current(vgs, vds);

    Real vgs_eff = vgs - (-2.0);  // 1.0V
    Real beta = 1e-4;
    Real lambda = 0.01;
    Real expected_id = beta * (2.0 * vgs_eff * vds - vds * vds) * (1.0 + lambda * vds);

    EXPECT_NEAR(id, expected_id, expected_id * 0.01);  // Within 1%
}

TEST(JFET_N, DrainCurrentSaturationRegion) {
    JFET_N jfet(1, "J1", 1, 2, 0, 1e-4, -2.0, 0.01);

    // Saturation region: Vgs > Vto, Vds >= Vgs - Vto
    Real vgs = -1.0;  // > Vto (-2.0V)
    Real vds = 2.0;   // >= Vgs - Vto = 1.0V

    // Id = BETA × (Vgs - Vto)² × (1 + LAMBDA × Vds)
    // Id = 1e-4 × 1.0² × (1 + 0.01 × 2.0)
    // Id = 1e-4 × 1.0 × 1.02 = 1.02e-4 A

    Real id = jfet.get_drain_current(vgs, vds);

    Real vgs_eff = vgs - (-2.0);  // 1.0V
    Real beta = 1e-4;
    Real lambda = 0.01;
    Real expected_id = beta * vgs_eff * vgs_eff * (1.0 + lambda * vds);

    EXPECT_NEAR(id, expected_id, expected_id * 0.01);  // Within 1%
}

TEST(JFET_N, DrainCurrentZeroBias) {
    JFET_N jfet(1, "J1", 1, 2, 0, 1e-4, -2.0, 0.01);

    // Vgs = 0.0V (> Vto = -2.0V, so device is on)
    // Vds = 0.0V (linear region boundary)
    Real vgs = 0.0;
    Real vds = 0.0;

    Real id = jfet.get_drain_current(vgs, vds);

    // At Vds=0, Id should be zero (boundary condition)
    EXPECT_NEAR(id, 0.0, 1e-20);
}

//==============================================================================
// JFET_N - Conductance Tests
//==============================================================================
TEST(JFET_N, TransconductanceLinearRegion) {
    JFET_N jfet(1, "J1", 1, 2, 0, 1e-4, -2.0, 0.01);

    // Linear region
    Real vgs = -1.0;
    Real vds = 0.5;

    // gm = 2 × BETA × Vds × (1 + LAMBDA × Vds)
    Real gm = jfet.get_transconductance(vgs, vds);

    Real beta = 1e-4;
    Real lambda = 0.01;
    Real expected_gm = 2.0 * beta * vds * (1.0 + lambda * vds);

    EXPECT_NEAR(gm, expected_gm, expected_gm * 0.01);  // Within 1%
}

TEST(JFET_N, TransconductanceSaturationRegion) {
    JFET_N jfet(1, "J1", 1, 2, 0, 1e-4, -2.0, 0.01);

    // Saturation region
    Real vgs = -1.0;
    Real vds = 2.0;

    // gm = 2 × BETA × (Vgs - Vto) × (1 + LAMBDA × Vds)
    Real gm = jfet.get_transconductance(vgs, vds);

    Real vgs_eff = vgs - (-2.0);  // 1.0V
    Real beta = 1e-4;
    Real lambda = 0.01;
    Real expected_gm = 2.0 * beta * vgs_eff * (1.0 + lambda * vds);

    EXPECT_NEAR(gm, expected_gm, expected_gm * 0.01);  // Within 1%
}

TEST(JFET_N, OutputConductanceLinearRegion) {
    JFET_N jfet(1, "J1", 1, 2, 0, 1e-4, -2.0, 0.01);

    Real vgs = -1.0;
    Real vds = 0.5;

    Real gds = jfet.get_output_conductance(vgs, vds);

    // gds should be positive in linear region
    EXPECT_GT(gds, 0.0);
}

TEST(JFET_N, OutputConductanceSaturationRegion) {
    JFET_N jfet(1, "J1", 1, 2, 0, 1e-4, -2.0, 0.01);

    Real vgs = -1.0;
    Real vds = 2.0;

    Real gds = jfet.get_output_conductance(vgs, vds);

    // gds = Id_basic × LAMBDA in saturation region
    Real vgs_eff = vgs - (-2.0);
    Real beta = 1e-4;
    Real lambda = 0.01;
    Real id_basic = beta * vgs_eff * vgs_eff;
    Real expected_gds = id_basic * lambda;

    EXPECT_NEAR(gds, expected_gds, expected_gds * 0.01);
}

//==============================================================================
// JFET_N - Gate Current Tests
//==============================================================================
TEST(JFET_N, GateCurrentReverseBias) {
    JFET_N jfet(1, "J1", 1, 2, 0, 1e-4, -2.0, 0.01, 1e-14, 1.0);

    // Normal operation: Vgs ≤ 0 (reverse biased)
    Real vgs = -0.5;

    Real ig = jfet.get_gate_current(vgs);

    // Gate current should be very small (reverse saturation)
    // Ig ≈ -IS for negative Vgs
    EXPECT_LT(std::abs(ig), 1e-13);  // Less than 100fA
}

TEST(JFET_N, GateCurrentForwardBias) {
    JFET_N jfet(1, "J1", 1, 2, 0, 1e-4, -2.0, 0.01, 1e-14, 1.0);

    // Forward bias (not normal operation): Vgs > 0
    Real vgs = 0.7;

    Real ig = jfet.get_gate_current(vgs);

    // Gate current should be significant in forward bias
    EXPECT_GT(ig, 1e-12);  // Greater than 1pA
}

TEST(JFET_N, GateConductance) {
    JFET_N jfet(1, "J1", 1, 2, 0, 1e-4, -2.0, 0.01, 1e-14, 1.0);

    Real vgs = 0.0;

    Real gg = jfet.get_gate_conductance(vgs);

    // Gate conductance should be positive
    EXPECT_GT(gg, 0.0);
}

//==============================================================================
// JFET_N - Region Detection Tests
//==============================================================================
TEST(JFET_N, RegionDetectionCutoff) {
    JFET_N jfet(1, "J1", 1, 2, 0, 1e-4, -2.0, 0.01);

    Real vgs = -2.5;  // < Vto
    Real vds = 1.0;

    auto region = jfet.get_region(vgs, vds);

    EXPECT_EQ(region, JFET_N::Region::CUTOFF);
}

TEST(JFET_N, RegionDetectionLinear) {
    JFET_N jfet(1, "J1", 1, 2, 0, 1e-4, -2.0, 0.01);

    Real vgs = -1.0;  // > Vto
    Real vds = 0.5;   // < Vgs - Vto

    auto region = jfet.get_region(vgs, vds);

    EXPECT_EQ(region, JFET_N::Region::LINEAR);
}

TEST(JFET_N, RegionDetectionSaturation) {
    JFET_N jfet(1, "J1", 1, 2, 0, 1e-4, -2.0, 0.01);

    Real vgs = -1.0;  // > Vto
    Real vds = 2.0;   // >= Vgs - Vto

    auto region = jfet.get_region(vgs, vds);

    EXPECT_EQ(region, JFET_N::Region::SATURATION);
}

//==============================================================================
// JFET_P - Basic Construction Tests
//==============================================================================
TEST(JFET_P, Construction) {
    JFET_P jfet(1, "J1", 1, 2, 0, 1e-4, -2.0, 0.01, 1e-14, 1.0, 1e-12, 1e-12);

    EXPECT_EQ(jfet.id(), 1);
    EXPECT_EQ(jfet.name(), "J1");
    EXPECT_EQ(jfet.type(), DeviceType::JFET_P);
    EXPECT_EQ(jfet.drain(), 1);
    EXPECT_EQ(jfet.gate(), 2);
    EXPECT_EQ(jfet.source(), 0);
    EXPECT_DOUBLE_EQ(jfet.transconductance_parameter(), 1e-4);
    EXPECT_DOUBLE_EQ(jfet.pinchoff_voltage(), -2.0);
    EXPECT_FALSE(jfet.is_linear());
    EXPECT_TRUE(jfet.is_dynamic());
}

//==============================================================================
// JFET_P - I-V Characteristic Tests
//==============================================================================
// The P-channel device works on vgs and vds of its polarity, as SPICE's
// JFET does: v = -(Vg - Vs) = Vs - Vg and -(Vd - Vs) = Vs - Vd, with the same
// VTO = -2 V as the N-channel device, so it conducts at Vg = Vs and is cut
// off when the gate is 2 V or more above the source. ngspice-45.2 gives
// I(Vd) = 1.05 mA for a PJF of BETA = 1m, VTO = -2, LAMBDA = 0.01 with the
// gate 1 V above the source and the drain 5 V below it, BETA (1 V)^2 (1 +
// 0.01 * 5) (run 2026-11-28).
TEST(JFET_P, DrainCurrentCutoffRegion) {
    JFET_P jfet(1, "J1", 1, 2, 0, 1e-4, -2.0, 0.01);

    // The gate 2.5 V above the source: Vs - Vg = -2.5 V <= VTO
    EXPECT_NEAR(jfet.get_drain_current(-2.5, 1.0), 0.0, 1e-20);
}

TEST(JFET_P, DrainCurrentSaturationRegion) {
    JFET_P jfet(1, "J1", 1, 2, 0, 1e-4, -2.0, 0.01);

    // The gate 1 V above the source, Vs - Vg = -1 V: vgst = -1 - (-2) = 1 V,
    // and Vs - Vd = 2 V >= vgst
    const Real id = jfet.get_drain_current(-1.0, 2.0);
    const Real expected = 1e-4 * 1.0 * 1.0 * (1.0 + 0.01 * 2.0);  // 1.02e-4 A
    EXPECT_NEAR(id, expected, expected * 1e-12);
}

//==============================================================================
// JFET_P - Region Detection Tests
//==============================================================================
TEST(JFET_P, RegionDetectionSaturation) {
    JFET_P jfet(1, "J1", 1, 2, 0, 1e-4, -2.0, 0.01);

    Real vsg = -1.0;  // vgst = vsg - VTO = 1 V
    Real vsd = 2.0;   // >= vgst

    auto region = jfet.get_region(vsg, vsd);

    EXPECT_EQ(region, JFET_P::Region::SATURATION);
}

TEST(JFET_P, RegionDetectionCutoff) {
    JFET_P jfet(1, "J1", 1, 2, 0, 1e-4, -2.0, 0.01);

    Real vsg = -2.5;  // <= VTO: the gate 2.5 V above the source
    Real vsd = 1.0;

    auto region = jfet.get_region(vsg, vsd);

    EXPECT_EQ(region, JFET_P::Region::CUTOFF);
}

//==============================================================================
// J elements of a netlist (parse_jfet_device), against ngspice-45.2
//==============================================================================
namespace {

const std::string kCards =
    ".model jn NJF(BETA=1m VTO=-2 LAMBDA=0.01)\n.model jp PJF(BETA=1m VTO=-2 LAMBDA=0.01)\n";

struct OperatingPoint {
    parser::NetlistParseResult parsed;
    DenseVector x;
    Real voltage(const std::string& node) const { return x[parsed.circuit->get_node_id(node) - 1]; }
    Real current(const std::string& source) const {
        for (std::uint32_t i = 0; i < x.size(); ++i) {
            if (parsed.circuit->unknown_name(i) == "I(" + source + ")") return x[i];
        }
        throw std::runtime_error("no I(" + source + ")");
    }
};

OperatingPoint operating_point(const std::string& lines) {
    parser::NetlistParser parser;
    OperatingPoint op{parser.parse_string("t\n" + lines + kCards + ".end\n"), {}};
    op.parsed.circuit->expand_all_subcircuits();
    solvers::DCSolver solver(*op.parsed.circuit, op.parsed.config);
    SolverStats stats;
    EXPECT_EQ(solver.solve(op.x, stats), ConvergenceStatus::SUCCESS) << lines;
    return op;
}

}  // namespace

// The currents ngspice-45.2 gives (run 2026-11-28) with BETA = 1m,
// VTO = -2 V and LAMBDA = 0.01: saturation and the linear region, a
// P-channel device on and at Vg = Vs, a gate junction forward-biased, the
// inverse mode (Vds < 0), an area factor of 3, and the gate current, which
// is GMIN = 1e-12 S across each reverse-biased junction with -IS
TEST(JfetElement, MatchesNgspice) {
    const struct {
        std::string what, lines;
        Real id, ig;  // I(Vd), I(Vg)
    } cases[] = {
        {"saturation", "Vd d 0 5\nVg g 0 -1\nJ1 d g 0 jn\n", -1.05e-3, 7.02e-12},
        {"linear", "Vd d 0 0.5\nVg g 0 -1\nJ1 d g 0 jn\n", -7.5375e-4, 2.52e-12},
        {"p-channel", "Vd d 0 -5\nVg g 0 1\nJ1 d g 0 jp\n", 1.05e-3, -7.02e-12},
        {"p-channel at Vg = Vs", "Vd d 0 -5\nVg g 0 0\nJ1 d g 0 jp\n", 4.2e-3, -5.01e-12},
        {"gate forward", "Vd d 0 1\nVg g 0 0.6\nJ1 d g 0 jn\n", -4.242e-3, -1.1872e-4},
        {"inverse mode", "Vd d 0 -0.5\nVg g 0 -1\nJ1 d g 0 jn\n", 1.25625e-3, 1.52e-12},
        {"area 3", "Vd d 0 5\nVg g 0 -1\nJ1 d g 0 jn 3\n", -3.15e-3, 7.06e-12},
    };
    for (const auto& c : cases) {
        const auto op = operating_point(c.lines);
        EXPECT_NEAR(op.current("Vd"), c.id, 1e-6 * std::abs(c.id)) << c.what;
        EXPECT_NEAR(op.current("Vg"), c.ig, 1e-4 * std::abs(c.ig) + 1e-17) << c.what;
    }
    // Self-biased amplifiers: V(o) = 11.80135 V, and -11.80135 V for PJF
    EXPECT_NEAR(operating_point("Vdd dd 0 15\nRd dd o 2k\nVg g 0 0\nRs s 0 500\nJ1 o g s jn\n").voltage("o"),
                11.80135, 1e-5);
    EXPECT_NEAR(operating_point("Vdd dd 0 -15\nRd dd o 2k\nVg g 0 0\nRs s 0 500\nJ1 o g s jp\n").voltage("o"),
                -11.80135, 1e-5);
    // In a subcircuit body: the nodes of J are renamed into the instance
    EXPECT_NEAR(operating_point(".subckt cs o g\nRs s 0 500\nJ1 o g s jn\n.ends\n"
                                "Vdd dd 0 15\nRd dd o 2k\nVg g 0 0\nX1 o g cs\n").voltage("o"),
                11.80135, 1e-5);
}

// A differential pair with J1 cut off, whose operating point Newton's
// iteration finds alone, without the aids, only with SPICE's limits for the
// gate of a JFET: into reverse bias and across the threshold, neither of them
// enough by itself (core::limit_jfet_gate_step). The current I of J3 flows
// through J2 and R2: I = 0.3m (3.6 - 300 I)^2 = 5.5m (2 - V(t))^2. With P
// channels and all sources reversed the voltages change their signs.
TEST(JfetElement, DifferentialPairConvergesWithoutAids) {
    // Of 0.3m (3.6 - 300 I)^2 = I the smaller root: a I^2 - b I + c = 0
    const Real a = 0.3e-3 * 300.0 * 300.0, b = 2.0 * 0.3e-3 * 3.6 * 300.0 + 1.0, c = 0.3e-3 * 3.6 * 3.6;
    const Real current = (b - std::sqrt(b * b - 4.0 * a * c)) / (2.0 * a);
    for (const bool p_channel : {false, true}) {
        const std::string sources = p_channel ? "Vdd dd 0 -15\nVss ss 0 15\nVin a 0 3\n"
                                              : "Vdd dd 0 15\nVss ss 0 -15\nVin a 0 -3\n";
        const std::string type = p_channel ? "PJF" : "NJF";
        parser::NetlistParser parser;
        auto parsed = parser.parse_string(
            "t\n" + sources + "R1 dd x 2k\nR2 dd y 2k\nJ1 x a t j1\nJ2 y 0 t j2\nJ3 t ss w j3\nRw w ss 300\n" +
            ".model j1 " + type + "(VTO=-1.3 BETA=3.2m)\n.model j2 " + type + "(VTO=-2 BETA=5.5m)\n" +
            ".model j3 " + type + "(VTO=-3.6 BETA=0.3m)\n.options OP_FALLBACK=0 RELTOL=1e-6\n.end\n");
        DenseVector x;
        SolverStats stats;
        ASSERT_EQ(solvers::DCSolver(*parsed.circuit, parsed.config).solve(x, stats), ConvergenceStatus::SUCCESS) << type;
        const Real sign = p_channel ? -1.0 : 1.0;
        const auto v = [&](const char* node) { return sign * x[parsed.circuit->get_node_id(node) - 1]; };
        EXPECT_NEAR(v("w"), -15.0 + 300.0 * current, 1e-6) << type;
        EXPECT_NEAR(v("y"), 15.0 - 2e3 * current, 1e-6) << type;
        EXPECT_NEAR(v("t"), 2.0 - std::sqrt(current / 5.5e-3), 1e-6) << type;
        EXPECT_NEAR(v("x"), 15.0, 1e-6) << type;
    }
}

// LEVEL=0 is level 1, as in ngspice-47 (run 2026-12-27), and any other level
// but 2 is an error, as there. A card that no element uses may have one
TEST(JfetElement, LevelOfTheCard) {
    const auto current = [](const std::string& level) {
        return operating_point("Vd d 0 5\nVg g 0 -1\nJ1 d g 0 jx\n.model jx NJF(BETA=1m VTO=-2 LAMBDA=0.01 " + level +
                               ")\n").current("Vd");
    };
    EXPECT_NEAR(current("LEVEL=0"), -1.05e-3, 1e-8);
    EXPECT_EQ(current("LEVEL=0"), current(""));
    EXPECT_EQ(current("LEVEL=1"), current(""));
    for (const char* level : {"3", "1.5", "-1"}) {
        const std::string card = ".model jx NJF(LEVEL=" + std::string(level) + ")\n";
        parser::NetlistParser parser;
        try {
            parser.parse_string("t\nVd d 0 5\nJ1 d 0 0 jx\n" + card + ".end\n");
            ADD_FAILURE() << level;
        } catch (const parser::ParseError& e) {
            EXPECT_NE(std::string(e.what()).find("LEVEL=" + std::string(level) + " is not implemented (levels 1 and 2)"),
                      std::string::npos)
                << e.what();
        }
        EXPECT_NO_THROW(parser::NetlistParser().parse_string("t\nVd d 0 5\nR1 d 0 1k\n" + card + ".end\n"));
    }
}

TEST(JfetElement, DopingTailFollowsNominalPinchoffVoltage) {
    JFET_N device(1, "J1", 1, 2, 0, 1e-4, -2, 0, 1e-14, 1, 0, 0, .8, .5, 0);
    // With B = 0 the saturated channel carries BETA u³/(PB - VTO).
    EXPECT_NEAR(device.get_drain_current(-1, 3), 1e-4 / 2.8, 1e-15);
    device.set_pinchoff_voltage(-3);
    EXPECT_NEAR(device.get_drain_current(-1, 3), 8e-4 / 3.8, 1e-15);
    EXPECT_THROW(device.set_pinchoff_voltage(.8), std::runtime_error);
    EXPECT_NEAR(device.get_drain_current(-1, 3), 8e-4 / 3.8, 1e-15);
    // B = 1 does not use the denominator, including at positive VTO = PB.
    JFET_N square_law(2, "J2", 1, 2, 0);
    square_law.set_pinchoff_voltage(1);
    EXPECT_NEAR(square_law.get_drain_current(2, 2), 1e-4, 1e-15);
}

// IS follows the temperature as IS exp((T/TNOM - 1) EG/(N Vt)), with EG =
// 1.11: at 127 C the gate junctions at 0.5 V carry 1.80349 mA in
// ngspice-45.2, and I(Vd) = 0.9017438 mA (its constants differ in the
// fifth digit)
TEST(JfetElement, GateCurrentAtTemperature) {
    const auto op = operating_point(".options temp=127\nVd d 0 0\nVg g 0 0.5\nJ1 d g 0 jn\n");
    EXPECT_NEAR(op.current("Vg"), -1.80349e-3, 1e-4 * 1.80349e-3);
    EXPECT_NEAR(op.current("Vd"), 0.9017438e-3, 1e-4 * 0.9017438e-3);
}

// In AC, gm and gds at the operating point and the depletion capacitances
// C0/sqrt(1 - v/PB): with CGS = CGD = 1p at Vgs = -1 and Vgd = -6 V,
// ngspice-45.2 gives I(Vg) = -2e-12 - j 6.81770e-6 A and I(Vd) = -2.1e-3 +
// j 2.374821e-6 A at 1 MHz; forward-biased beyond FC PB, at Vgs = 0.6 V,
// the capacitance continues linearly: Im I(Vg) = -9.77434e-6 A
TEST(JfetElement, AcCapacitancesAndGain) {
    auto ac_currents = [](const std::string& lines) {
        parser::NetlistParser parser;
        auto parsed = parser.parse_string("t\n" + lines + ".ac lin 1 1Meg 1Meg\n.end\n");
        solvers::ACSolver solver(*parsed.circuit, parsed.config);
        const auto ac = solver.solve();
        EXPECT_EQ(ac.status, ConvergenceStatus::SUCCESS);
        std::map<std::string, Complex> currents;
        const auto& x = ac.frequency_points.at(0).solution;
        for (std::uint32_t i = 0; i < x.size(); ++i) currents[parsed.circuit->unknown_name(i)] = x[i];
        return currents;
    };
    auto rev = ac_currents("Vd d 0 5\nVg g 0 DC -1 AC 1\nJ1 d g 0 jn\n"
                           ".model jn NJF(BETA=1m VTO=-2 LAMBDA=0.01 CGS=1p CGD=1p)\n");
    EXPECT_NEAR(std::abs(rev.at("I(Vg)") - Complex(-2e-12, -6.81770e-6)), 0.0, 1e-11);
    EXPECT_NEAR(std::abs(rev.at("I(Vd)") - Complex(-2.1e-3, 2.374821e-6)), 0.0, 1e-9);
    auto fwd = ac_currents("Vd d 0 0\nVg g 0 DC 0.6 AC 1\nJ1 d g 0 jn\n.model jn NJF(BETA=1m VTO=-2 CGS=1p)\n");
    EXPECT_NEAR(fwd.at("I(Vg)").imag(), -9.77434e-6, 1e-11);
}

// In the transient the capacitances are integrated (CapacitorHistory): a
// gate driven through 10 kOhm from -3 V to 0 V with CGS = CGD = 1p, the drain
// at 5 V through 1 kOhm; ngspice-45.2 with RELTOL 1e-6 gives these voltages
// (run 2026-11-28), here within 2 mV
TEST(JfetElement, TransientMatchesNgspice) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string(
        "t\nVin in 0 PULSE(-3 0 1n 1n 1n 50n 100n)\nRg in g 10k\nVdd dd 0 5\nRd dd d 1k\nJ1 d g 0 jn\n"
        ".model jn NJF(BETA=1m VTO=-2 LAMBDA=0.01 CGS=1p CGD=1p)\n.end\n");
    SimulationConfig config = parsed.config;
    config.transient.use_adaptive_timestep = false;
    solvers::TransientSolver solver(*parsed.circuit, config);
    const auto result = solver.solve(0.0, 60e-9, 0.05e-9);
    ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
    const auto g = parsed.circuit->get_node_id("g") - 1, d = parsed.circuit->get_node_id("d") - 1;
    const struct {
        Real t, vg, vd;
    } reference[] = {{5e-9, -1.99925, 5.07773}, {10e-9, -1.34069, 4.62327}, {20e-9, -0.79731, 3.55555},
                     {40e-9, -0.37899, 2.33832}, {55e-9, -0.50238, 2.52202}};
    for (const auto& r : reference) {
        const auto it = std::min_element(result.timepoints.begin(), result.timepoints.end(),
                                         [&](const auto& a, const auto& b) {
                                             return std::abs(a.time - r.t) < std::abs(b.time - r.t);
                                         });
        ASSERT_NEAR(it->time, r.t, 1e-12);
        EXPECT_NEAR(it->node_voltages[g], r.vg, 2e-3) << r.t;
        EXPECT_NEAR(it->node_voltages[d], r.vd, 2e-3) << r.t;
    }
}

// RD and RS are resistors in series with the drain and the source, which
// the parser builds as it builds the diode's RS, and an area divides them.
// With the default card (BETA = 1e-4 A/V^2, VTO = -2 V) at Vgs = 0 and
// Vds = 5 V, ngspice-45.2 gives these drain currents (run 2026-11-28, with
// numdgt = 12), and this program within 5e-10 of each; at 77 C the
// resistances are the same, and the current differs by the gate's leakage.
TEST(JfetElement, SeriesResistancesMatchNgspice) {
    const struct {
        std::string what, card, area, options;
        Real id;
    } cases[] = {
        {"RD and RS", "RD=100 RS=50", "", "", 3.9219456786e-4},
        {"with LAMBDA", "RD=100 RS=50 LAMBDA=0.02", "", "", 4.3008396316e-4},
        {"area 2", "RD=100 RS=50", " 2", "", 7.8438913075e-4},
        {"RS alone", "RS=1k", "", "", 2.9179607246e-4},
        {"RD alone, in saturation", "RD=1k", "", "", 4.0000000461e-4},
        {"at 77 C", "RD=100 RS=50", "", ".options temp=77\n", 3.9219457247e-4},
    };
    for (const auto& c : cases) {
        const auto op = operating_point("Vd d 0 5\nVg g 0 0\nJ1 d g 0 jm" + c.area +
                                        "\n.model jm NJF " + c.card + "\n" + c.options);
        EXPECT_NEAR(-op.current("Vd"), c.id, 1e-8 * c.id) << c.what;
    }
    parser::NetlistParser parser;
    EXPECT_THROW(parser.parse_string("t\nVd d 0 5\nJ1 d 0 0 jm\n.model jm NJF RD=-1\n.end\n"),
                 parser::ParseError);
}

// VTO and BETA follow the temperature by the card's coefficients, from TNOM:
// VTO moves by VTOTC (T - TNOM), or by -TCV (T - TNOM) on a card without
// VTOTC; BETA is BETA 1.01^(BETATCE (T - TNOM)), or BETA (T/TNOM)^BEX on a
// card without BETATCE. A coefficient given as 0 counts as given. Without
// coefficients neither moves, and a PJF takes them as an NJF does.
// ngspice-45.2 gives these drain currents at Vds = 5 V (-5 V for the PJF;
// run 2026-11-28, with numdgt = 12), the gate's leakage in them, and this
// program within 2e-11 of each; without a temperature the analysis is at
// 27 C, also for a card of TNOM = 50.
TEST(JfetElement, ThresholdAndBetaFollowTemperature) {
    const std::string at77 = ".options temp=77\n";
    const std::string both = "TNOM=50 VTOTC=1m BETATCE=-0.5";
    const struct {
        std::string what, kind, card, options;
        Real vgs, id;
    } cases[] = {
        {"no coefficient, 127 C", "NJF", "", ".options temp=127\n", -1.0, 1.0000046070e-4},
        {"TCV", "NJF", "TCV=1m", at77, 0.0, 4.2025000959e-4},
        {"VTOTC", "NJF", "VTOTC=1m", at77, 0.0, 3.8025000959e-4},
        {"VTOTC before TCV", "NJF", "TCV=1m VTOTC=2m", at77, 0.0, 3.6100000959e-4},
        {"VTOTC = 0 before TCV", "NJF", "TCV=1m VTOTC=0", at77, 0.0, 4.0000000959e-4},
        {"BEX", "NJF", "BEX=-1.5", at77, 0.0, 3.1745803955e-4},
        {"BETATCE", "NJF", "BETATCE=-0.5", at77, 0.0, 3.1190738678e-4},
        {"BETATCE before BEX", "NJF", "BEX=-1.5 BETATCE=-0.5", at77, 0.0, 3.1190738678e-4},
        {"BETATCE = 0 before BEX", "NJF", "BEX=-1.5 BETATCE=0", at77, 0.0, 4.0000000959e-4},
        {"TNOM = 50 at 27 C", "NJF", both, ".options temp=27\n", 0.0, 4.5886778482e-4},
        {"TNOM = 50 at 27 C, Vgs = -1", "NJF", both, ".options temp=27\n", -1.0, 1.1734027133e-4},
        {"TNOM = 50, no temperature given", "NJF", both, "", 0.0, 4.5886778482e-4},
        {"PJF, VTOTC", "PJF", "VTOTC=1m", at77, 0.0, -3.8025000959e-4},
        {"PJF, TCV", "PJF", "TCV=1m", at77, 0.0, -4.2025000959e-4},
        {"PJF, BETATCE", "PJF", "BETATCE=-0.5", at77, 0.0, -3.1190738678e-4},
    };
    for (const auto& c : cases) {
        const std::string vd = c.kind == "PJF" ? "-5" : "5";
        const auto op =
            operating_point("Vd d 0 " + vd + "\nVg g 0 " + std::to_string(c.vgs) +
                            "\nJ1 d g 0 jm\n.model jm " + c.kind + " " + c.card + "\n" + c.options);
        EXPECT_NEAR(-op.current("Vd"), c.id, 1e-8 * std::abs(c.id)) << c.what;
    }
}

// PB, CGS and CGD follow SPICE's junction law, as the diode's VJ and CJO do
// with M = 0.5 (core::junction_potential_at, core::depletion_capacitance_at).
// The capacitance at the gate, -Im I(Vg) / omega with the drain at 5 V, is
// CGS(T) / sqrt(1 - Vgs/PB(T)) for a card with CGS alone, and CGD(T) at
// Vgd = -5 V for one with CGD alone; forward-biased beyond FC PB(T) it
// continues linearly. ngspice-45.2 gives these values (run 2026-11-28, with
// numdgt = 12), and this program within 1e-7 of each.
TEST(JfetElement, CapacitancesFollowTemperature) {
    const Real f = 1e3;
    auto gate_capacitance = [&](const std::string& card, const std::string& temp,
                                const std::string& vgs) {
        parser::NetlistParser parser;
        auto parsed = parser.parse_string("t\nVd d 0 DC 5\nVg g 0 DC " + vgs +
                                          " AC 1\nJ1 d g 0 jm\n.model jm NJF " + card +
                                          "\n.options temp=" + temp + "\n.ac lin 1 1k 1k\n.end\n");
        solvers::ACSolver solver(*parsed.circuit, parsed.config);
        const auto ac = solver.solve();
        EXPECT_EQ(ac.status, ConvergenceStatus::SUCCESS);
        const auto& x = ac.frequency_points.at(0).solution;
        for (std::uint32_t i = 0; i < x.size(); ++i) {
            if (parsed.circuit->unknown_name(i) == "I(Vg)")
                return -x[i].imag() / (2.0 * M_PI * f);
        }
        return 0.0;
    };
    const struct {
        std::string card, temp, vgs;
        Real c;
    } cases[] = {
        {"CGS=1p PB=0.8", "77", "0", 1.0603434223e-12},
        {"CGS=1p PB=0.8", "77", "-3", 4.6634531910e-13},
        {"CGS=1p PB=0.8 TNOM=50", "27", "0", 9.7561630695e-13},
        {"CGS=1p PB=0.8 TNOM=50", "27", "-3", 4.5502929746e-13},
        {"CGD=1p PB=0.8", "77", "0", 3.7607101426e-13},
        {"CGD=1p PB=0.8", "-23", "0", 3.6385432870e-13},
        {"CGS=1p PB=0.8 FC=0.5", "127", "0.5", 2.0427885071e-12},
    };
    for (const auto& c : cases) {
        EXPECT_NEAR(gate_capacitance(c.card, c.temp, c.vgs), c.c, 1e-7 * c.c)
            << c.card << " at " << c.temp << " C, Vgs = " << c.vgs;
    }
}

// The temperature takes every value anew from the card's value at TNOM: a
// second temperature does not build on the first, coming back to TNOM gives
// the card's values, and a new VTO is the card's, taken at the temperature
TEST(JfetElement, TemperatureIsTakenFromTheCard) {
    JFET_N jfet(1, "J1", 1, 2, 0, 1e-4, -2.0, 0.0, 1e-14, 1.0, 1e-12, 1e-12, 0.8);
    jfet.set_nominal_temperature(300.15);
    jfet.set_temperature_coefficients(1e-3, -1.5, std::nullopt);
    jfet.set_temperature(350.15);
    EXPECT_NEAR(jfet.pinchoff_voltage(), -1.95, 1e-12);
    EXPECT_NEAR(jfet.transconductance_parameter(), 1e-4 * std::pow(350.15 / 300.15, -1.5), 1e-16);
    jfet.set_temperature(400.15);
    EXPECT_NEAR(jfet.pinchoff_voltage(), -1.9, 1e-12);
    jfet.set_pinchoff_voltage(-3.0);
    EXPECT_NEAR(jfet.pinchoff_voltage(), -2.9, 1e-12);
    jfet.set_pinchoff_voltage(-2.0);
    jfet.set_temperature(300.15);
    EXPECT_DOUBLE_EQ(jfet.pinchoff_voltage(), -2.0);
    EXPECT_DOUBLE_EQ(jfet.transconductance_parameter(), 1e-4);
    EXPECT_DOUBLE_EQ(jfet.gate_saturation_current(), 1e-14);
    EXPECT_DOUBLE_EQ(jfet.get_drain_current(0.0, 5.0), 4e-4);
}

// A J line needs an NJF or PJF card, defined anywhere in the netlist
TEST(JfetElement, ModelIsNeeded) {
    parser::NetlistParser parser;
    EXPECT_NO_THROW(parser.parse_string("t\nVd d 0 5\nJ1 d 0 0 jn\n.model jn NJF(BETA=1m)\n.end\n"));
    EXPECT_THROW(parser.parse_string("t\nVd d 0 5\nJ1 d 0 0 jx\n.end\n"), parser::ParseError);
    EXPECT_THROW(parser.parse_string("t\nVd d 0 5\nJ1 d 0 0 dm\n.model dm D\n.end\n"), parser::ParseError);
}

TEST(JfetElement, AdaptiveErrorUsesThePredictedChargeOfEachGateJunction) {
    constexpr Real pb = 0.8, cgs = 2e-12, cgd = 5e-12, dt = 2e-9;
    auto check = [&](auto& j, Real sign) {
        // Invert the M=1/2 primitive below the knee. u = Q/(C0*PB)
        // in the device's polarity, so a linear u ramp is constant current.
        auto nodes = [&](Real us, Real ud) -> DenseVector {
            auto terminal = [&](Real u) { return -sign * pb * u * (1.0 - u / 4.0); };
            return {0.0, terminal(us), terminal(ud)};
        };
        MNASystem mna;
        mna.resize(2, 0);
        auto stamp = [&](const DenseVector& v, const TR_BDF2_Coefficients* stage = nullptr) {
            mna.zero();
            j.stamp_transient(mna, {v[1], v[2]}, dt, stage ? IntegrationMethod::TR_BDF2
                                                            : IntegrationMethod::BACKWARD_EULER,
                              nullptr, stage);
        };
        j.accept_solution(nodes(0, 0));
        stamp(nodes(.1, -.2));
        j.accept_solution(nodes(.1, -.2));
        j.save_state();
        auto check_endpoint = [&]() {
            // Each charge follows its own junction, before the point is accepted
            for (const auto& [us, ud] : {std::pair{.2, -.4}, {.24, -.4}, {.2, -.32}}) {
                std::vector<Real> charges;
                j.append_charges(nodes(us, ud), charges);
                ASSERT_EQ(charges.size(), 2u);
                EXPECT_NEAR(std::abs(charges[0]), std::abs(us) * cgs * pb, 1e-13 * cgs * pb);
                EXPECT_NEAR(std::abs(charges[1]), std::abs(ud) * cgd * pb, 1e-13 * cgd * pb);
                EXPECT_LT(charges[0] * charges[1], 0.0);
            }
        };
        stamp(nodes(.2, -.4));
        check_endpoint();
        j.restore_state();

        TR_BDF2_Coefficients stage{};
        stage.stage = 1;
        stage.gamma = 2.0 - std::sqrt(2.0);
        stage.stage_dt = stage.gamma * dt;
        stage.full_dt = dt;
        const auto middle = nodes(.15, -.27);
        stamp(middle, &stage);
        j.accept_solution(middle);
        stage.stage = 2;
        stage.beta0 = (1.0 - stage.gamma) / (2.0 - stage.gamma);
        stage.alpha0 = 1.0;
        stage.alpha1 = -1.0 / (stage.gamma * (2.0 - stage.gamma));
        stage.alpha2 = -stage.alpha0 - stage.alpha1;
        stamp(nodes(.2, -.4), &stage);
        check_endpoint();
    };
    JFET_N n(1, "JN", 2, 0, 1, 1e-4, -2, 0, 1e-14, 1, cgs, cgd, pb);
    JFET_P p(2, "JP", 2, 0, 1, 1e-4, -2, 0, 1e-14, 1, cgs, cgd, pb);
    check(n, 1.0);
    check(p, -1.0);
}
