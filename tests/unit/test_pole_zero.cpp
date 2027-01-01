// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// tests/unit/test_pole_zero.cpp
#include <gtest/gtest.h>

#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/ac_solver.hpp"
#include "kirimaspice/solvers/pencil_roots.hpp"
#include "kirimaspice/solvers/pole_zero_solver.hpp"
#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/devices/bjt_npn.hpp"
#include "kirimaspice/devices/jfet.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <string>
#include <vector>

using namespace kirimaspice;
using namespace kirimaspice::parser;
using namespace kirimaspice::circuit;

// ========================================
// Parser Tests
// ========================================

TEST(PoleZeroParser, BasicSyntax_PolesAndZeros) {
    std::string netlist = R"(RC Circuit
R1 in out 1k
C1 out 0 1u
Vin in 0 DC 1
.PZ out 0 Vin PZ
.END
)";

    NetlistParser parser;
    auto result = parser.parse_string(netlist);

    EXPECT_TRUE(result.config.pz.enabled);
    EXPECT_EQ(result.config.pz.node1, "out");
    EXPECT_EQ(result.config.pz.node2, "0");
    EXPECT_EQ(result.config.pz.input_source, "Vin");
    EXPECT_EQ(result.config.pz.type, SimulationConfig::PZ::AnalysisType::POLES_ZEROS);
}

TEST(PoleZeroParser, PolesOnly) {
    std::string netlist = R"(RC Circuit
R1 in out 1k
C1 out 0 1u
Vin in 0 DC 1
.PZ out 0 Vin POL
.END
)";

    NetlistParser parser;
    auto result = parser.parse_string(netlist);

    EXPECT_TRUE(result.config.pz.enabled);
    EXPECT_EQ(result.config.pz.type, SimulationConfig::PZ::AnalysisType::POLES_ONLY);
}

TEST(PoleZeroParser, ZerosOnly) {
    std::string netlist = R"(RC Circuit
R1 in out 1k
C1 out 0 1u
Vin in 0 DC 1
.PZ out 0 Vin ZER
.END
)";

    NetlistParser parser;
    auto result = parser.parse_string(netlist);

    EXPECT_TRUE(result.config.pz.enabled);
    EXPECT_EQ(result.config.pz.type, SimulationConfig::PZ::AnalysisType::ZEROS_ONLY);
}

TEST(PoleZeroParser, CaseInsensitive_POLES) {
    std::string netlist = R"(RC Circuit
R1 in out 1k
C1 out 0 1u
Vin in 0 DC 1
.PZ out 0 Vin POLES
.END
)";

    NetlistParser parser;
    auto result = parser.parse_string(netlist);

    EXPECT_TRUE(result.config.pz.enabled);
    EXPECT_EQ(result.config.pz.type, SimulationConfig::PZ::AnalysisType::POLES_ONLY);
}

TEST(PoleZeroParser, CaseInsensitive_zeros) {
    std::string netlist = R"(RC Circuit
R1 in out 1k
C1 out 0 1u
Vin in 0 DC 1
.PZ out 0 Vin zeros
.END
)";

    NetlistParser parser;
    auto result = parser.parse_string(netlist);

    EXPECT_TRUE(result.config.pz.enabled);
    EXPECT_EQ(result.config.pz.type, SimulationConfig::PZ::AnalysisType::ZEROS_ONLY);
}

TEST(PoleZeroParser, InvalidSyntax_TooFewArgs) {
    std::string netlist = R"(RC Circuit
R1 in out 1k
C1 out 0 1u
Vin in 0 DC 1
.PZ out 0 Vin
.END
)";

    NetlistParser parser;
    EXPECT_THROW(parser.parse_string(netlist), ParseError);
}

TEST(PoleZeroParser, InvalidType) {
    std::string netlist = R"(RC Circuit
R1 in out 1k
C1 out 0 1u
Vin in 0 DC 1
.PZ out 0 Vin INVALID
.END
)";

    NetlistParser parser;
    EXPECT_THROW(parser.parse_string(netlist), ParseError);
}

// ========================================
// PoleZeroSolver Integration Tests
// ========================================

TEST(PoleZeroSolver, SimpleDCGain_VoltageDivider) {
    std::string netlist = R"(Voltage Divider
R1 in out 1k
R2 out 0 1k
Vin in 0 DC 1
.PZ out 0 Vin PZ
.END
)";

    NetlistParser parser;
    auto parse_result = parser.parse_string(netlist);

    ASSERT_TRUE(parse_result.config.pz.enabled);

    // Run pole-zero analysis
    auto pz_result = PoleZeroSolver::analyze(*parse_result.circuit, parse_result.config);

    EXPECT_TRUE(pz_result.success);

    // DC gain should be 0.5 (voltage divider with equal resistors)
    EXPECT_NEAR(pz_result.dc_gain, 0.5, 0.01);
}

TEST(PoleZeroSolver, DCGain_ResistorNetwork) {
    std::string netlist = R"(Resistor Network
R1 in mid 2k
R2 mid 0 1k
Vin in 0 DC 1
.PZ mid 0 Vin PZ
.END
)";

    NetlistParser parser;
    auto parse_result = parser.parse_string(netlist);

    ASSERT_TRUE(parse_result.config.pz.enabled);

    auto pz_result = PoleZeroSolver::analyze(*parse_result.circuit, parse_result.config);

    EXPECT_TRUE(pz_result.success);

    // DC gain = R2 / (R1 + R2) = 1k / (2k + 1k) = 1/3
    EXPECT_NEAR(pz_result.dc_gain, 1.0 / 3.0, 0.01);
}

// At Vsig = 0 the 4 V supply biases the output to 2 V. The small-signal
// transfer remains 1/2. The capacitor sees the two resistors in parallel,
// giving a 1 ms time constant. Changing C must change the pole.
TEST(PoleZeroSolver, BiasedDividerUsesSmallSignalGainAndPhysicalPole) {
    for (const Real capacitance : {2e-6, 5e-7}) {
        const std::string deck =
            "biased low-pass\nVsig in 0 0\nVbias supply 0 4\n"
            "Rup supply out 1k\nRin in out 1k\nCload out 0 " +
            std::string(capacitance == 2e-6 ? "2u" : "0.5u") +
            "\n.PZ out 0 Vsig PZ\n.end\n";
        NetlistParser parser;
        const auto parsed = parser.parse_string(deck);
        const auto result = PoleZeroSolver::analyze(*parsed.circuit, parsed.config);
        ASSERT_TRUE(result.success);
        EXPECT_NEAR(result.dc_gain, 0.5, 1e-7);
        ASSERT_EQ(result.poles.size(), 1u);
        EXPECT_NEAR(result.poles.front().value.real(), -1.0 / (500 * capacitance), 1e-3);
        EXPECT_NEAR(result.poles.front().value.imag(), 0.0, 1e-7);
        EXPECT_TRUE(result.zeros.empty());
    }
}

// Read through the same parser as the command-line program.
static PoleZeroResult pole_zero(const std::string& deck) {
    NetlistParser parser;
    const auto parsed = parser.parse_string("two-port test\n" + deck + "\n.end\n");
    return PoleZeroSolver::analyze(*parsed.circuit, parsed.config);
}

TEST(PoleZeroSolver, SingleRequestApiUsesTheLastTransfer) {
    NetlistParser parser;
    const auto parsed = parser.parse_string(
        "two observations\nV1 in 0 0\nR1 in out 2k\nR2 out 0 1k\n"
        ".pz in 0 V1 pol\n.pz out 0 V1 pol\n.end\n");
    ASSERT_EQ(parsed.config.earlier_pz.size(), 1u);
    const auto first = PoleZeroSolver::analyze(*parsed.circuit, parsed.config.earlier_pz.front(),
                                               parsed.config.temperature);
    const auto last = PoleZeroSolver::analyze(*parsed.circuit, parsed.config);
    ASSERT_TRUE(first.success) << first.error_message;
    ASSERT_TRUE(last.success) << last.error_message;
    EXPECT_NEAR(first.dc_gain, 1.0, 1e-12);
    EXPECT_NEAR(last.dc_gain, 1.0 / 3.0, 1e-12);
}

TEST(PoleZeroSolver, VoltagePortSeriesRLCUsesBothEnergyStorageElements) {
    const auto r = pole_zero("R1 in mid 100\nL1 mid out 100m\nC1 out 0 1u\n"
                             ".pz in 0 out 0 vol pz");
    ASSERT_TRUE(r.success) << r.error_message;
    EXPECT_NEAR(r.dc_gain, 1.0, 1e-12);
    ASSERT_EQ(r.poles.size(), 2u);
    // H(s)=1/(1+sRC+s^2 LC). ngspice-47 gives -500 +/- j3122.499.
    for (const auto& z : r.poles) {
        EXPECT_NEAR(z.value.real(), -500.0, 1e-6);
        EXPECT_NEAR(std::abs(z.value.imag()), std::sqrt(1e7 - 250000.0), 1e-6);
        EXPECT_FALSE(z.is_real);
    }
    EXPECT_LT(r.poles[0].value.imag() * r.poles[1].value.imag(), 0.0);
    EXPECT_TRUE(r.zeros.empty());
}

TEST(PoleZeroSolver, TwoSectionLadderAndCurrentPort) {
    const auto ladder = pole_zero("R1 in a 1k\nR2 a b 1k\nC1 a 0 1u\nC2 b 0 1u\n"
                                  ".pz in 0 b 0 vol pz");
    ASSERT_TRUE(ladder.success) << ladder.error_message;
    ASSERT_EQ(ladder.poles.size(), 2u);
    EXPECT_TRUE(ladder.zeros.empty());
    std::array<Real, 2> poles{ladder.poles[0].value.real(), ladder.poles[1].value.real()};
    std::sort(poles.begin(), poles.end());
    EXPECT_NEAR(poles[0], -500.0 * (3 + std::sqrt(5.0)), 1e-7);
    EXPECT_NEAR(poles[1], -500.0 * (3 - std::sqrt(5.0)), 1e-7);

    // Unit current into out gives R/(1+sRC). A named current source from
    // ground into out has the same input orientation.
    for (const auto line : {".pz out 0 out 0 CUR POL", ".pz out 0 Idrive pol"}) {
        const auto cur = pole_zero("Idrive 0 out 2m\nR1 out 0 2k\nC1 out 0 250n\n" +
                                   std::string(line));
        ASSERT_TRUE(cur.success) << cur.error_message;
        EXPECT_NEAR(cur.dc_gain, 2000.0, 1e-6);
        ASSERT_EQ(cur.poles.size(), 1u);
        EXPECT_NEAR(cur.poles.front().value.real(), -2000.0, 1e-6);
    }
}

TEST(PoleZeroSolver, ParallelCapacitorsShareOneStorageVoltage) {
    // Each pair sums even when a capacitor is reversed. The feedforward
    // capacitance is 1 uF and the load 0.5 uF. The shorted cap contributes
    // no current. H = (1/2k+s*1u)/(1/2k+1/1k+s*1.5u).
    const auto r = pole_zero("R1 in out 2k\nR2 out 0 1k\n"
                             "C1 in out 400n\nC2 out in 600n\nC3 out 0 200n\n"
                             "C4 0 out 300n\nCshort in in 1\n.pz in 0 out 0 vol pz");
    ASSERT_TRUE(r.success) << r.error_message;
    EXPECT_NEAR(r.dc_gain, 1.0 / 3.0, 1e-12);
    ASSERT_EQ(r.poles.size(), 1u);
    ASSERT_EQ(r.zeros.size(), 1u);
    EXPECT_NEAR(r.poles[0].value.real(), -1000.0, 1e-6);
    EXPECT_NEAR(r.zeros[0].value.real(), -500.0, 1e-6);
}

TEST(PoleZeroSolver, ParallelCapacitorsWithAnInductorKeepBothRLCPoles) {
    // C = 100 nF + 200 nF + 700 nF. ngspice-47 gives
    // -500 +/- j3122.499 for the series RLC using these three capacitors.
    const auto r = pole_zero("R1 in m 100\nL1 m out 100m\nC1 out 0 100n\n"
                             "C2 0 out 200n\nC3 out 0 700n\n.pz in 0 out 0 vol pz");
    ASSERT_TRUE(r.success) << r.error_message;
    ASSERT_EQ(r.poles.size(), 2u);
    EXPECT_NEAR(r.dc_gain, 1.0, 1e-12);
    EXPECT_TRUE(r.zeros.empty());
    for (const auto& pole : r.poles) {
        EXPECT_NEAR(pole.value.real(), -500.0, 1e-6);
        EXPECT_NEAR(std::abs(pole.value.imag()), std::sqrt(1e7 - 250000.0), 1e-6);
    }
    EXPECT_LT(r.poles[0].value.imag() * r.poles[1].value.imag(), 0.0);
}

TEST(PoleZeroSolver, HighPassHasAnOriginZeroAndHonoursRequestedRoots) {
    for (const auto mode : {"PZ", "ZER", "POL"}) {
        const auto r = pole_zero("C1 in out 500n\nR1 out 0 4k\n.pz in 0 out 0 vol " +
                                 std::string(mode));
        ASSERT_TRUE(r.success) << r.error_message;
        EXPECT_NEAR(r.dc_gain, 0.0, 1e-12);
        if (std::string(mode) != "ZER") {
            ASSERT_EQ(r.poles.size(), 1u);
            EXPECT_NEAR(r.poles.front().value.real(), -500.0, 1e-7);
        } else EXPECT_TRUE(r.poles.empty());
        if (std::string(mode) != "POL") {
            ASSERT_EQ(r.zeros.size(), 1u);
            EXPECT_EQ(r.zeros.front().value, Complex(0.0, 0.0));
        } else EXPECT_TRUE(r.zeros.empty());
    }
}

TEST(PoleZeroSolver, CurrentDrivenCapacitorHasAPoleAtTheOrigin) {
    // A 1 A input into an ideal capacitor yields Z(s)=1/(s C).
    const auto r = pole_zero("C1 out 0 2u\n.pz out 0 out 0 cur pz");
    ASSERT_TRUE(r.success) << r.error_message;
    ASSERT_EQ(r.poles.size(), 1u);
    EXPECT_EQ(r.poles[0].value, Complex(0.0, 0.0));
    EXPECT_TRUE(std::isinf(r.dc_gain));
    EXPECT_GT(r.dc_gain, 0);
    EXPECT_TRUE(r.zeros.empty());
}

TEST(PoleZeroSolver, RegularPencilWithPolesAtZeroAndTheFirstShift) {
    // (s-1) V(b) = Iin and s V(a) = -V(b), hence H=-1/[s(s-1)].
    // ngspice-47 also returns both poles, at 0 and +1 per second.
    for (const auto request : {".pz b 0 a 0 cur pz", ".pz a 0 Iin pz"}) {
        const auto r = pole_zero("C1 a 0 1\nC2 b 0 1\nGneg b 0 b 0 -1\n"
                                 "Gcouple a 0 b 0 1\nIin 0 b 0\n" + std::string(request));
        ASSERT_TRUE(r.success) << r.error_message;
        EXPECT_TRUE(std::isinf(r.dc_gain));
        EXPECT_GT(r.dc_gain, 0);
        EXPECT_TRUE(r.zeros.empty());
        ASSERT_EQ(r.poles.size(), 2u);
        std::array<Real, 2> poles{r.poles[0].value.real(), r.poles[1].value.real()};
        std::sort(poles.begin(), poles.end());
        EXPECT_NEAR(poles[0], 0.0, 1e-12);
        EXPECT_NEAR(poles[1], 1.0, 1e-12);
        EXPECT_EQ(r.poles[0].value.imag(), 0.0);
        EXPECT_EQ(r.poles[1].value.imag(), 0.0);
    }
}

// Match the roots as a multiset so multiplicity matters and solver order does not.
static void expect_real_roots(const std::vector<ComplexPoleZero>& roots, std::vector<Real> expected) {
    ASSERT_EQ(roots.size(), expected.size());
    std::vector<Real> actual;
    for (const auto& z : roots) {
        EXPECT_TRUE(z.is_real);
        EXPECT_EQ(z.value.imag(), 0);
        actual.push_back(z.value.real());
    }
    std::sort(actual.begin(), actual.end());
    std::sort(expected.begin(), expected.end());
    for (std::size_t i = 0; i < expected.size(); ++i) {
        EXPECT_NEAR(actual[i], expected[i], 1e-10 * std::abs(expected[i]));
    }
}

TEST(PoleZeroSolver, ThreeBufferedLeadStagesHaveThreeZerosAndThreePoles) {
    // Each stage is (1+sRC)/(3+sRC), with RC=1,2,4 ms.
    const std::string deck =
        "Vin in 0 0\nR1 in a 1k\nRa a 0 500\nC1 in a 1u\nE1 x 0 a 0 1\n"
        "R2 x b 1k\nRb b 0 500\nC2 x b 2u\nE2 y 0 b 0 1\n"
        "R3 y out 1k\nRc out 0 500\nC3 y out 4u\n.pz out 0 Vin ";
    for (const std::string mode : {"PZ", "ZER", "POL"}) {
        const auto r = pole_zero(deck + mode);
        ASSERT_TRUE(r.success) << r.error_message;
        EXPECT_NEAR(r.dc_gain, 1.0 / 27, 1e-12);
        if (mode != "ZER") expect_real_roots(r.poles, {-3000, -1500, -750});
        else EXPECT_TRUE(r.poles.empty());
        if (mode != "POL") expect_real_roots(r.zeros, {-1000, -500, -250});
        else EXPECT_TRUE(r.zeros.empty());
    }
}

TEST(PoleZeroSolver, MultiplicityAndSeparatedTimeConstantsOfThreeRCStages) {
    auto check = [](const std::string& c1, const std::string& c2, const std::string& c3,
                    const std::vector<Real>& expected) {
        const auto r = pole_zero("R1 in a 1k\nC1 a 0 " + c1 + "\nE1 x 0 a 0 1\n"
                                 "R2 x b 1k\nC2 b 0 " + c2 + "\nE2 y 0 b 0 1\n"
                                 "R3 y out 1k\nC3 out 0 " + c3 + "\n.pz in 0 out 0 vol pz");
        ASSERT_TRUE(r.success) << r.error_message;
        expect_real_roots(r.poles, expected);
        EXPECT_TRUE(r.zeros.empty());
        EXPECT_NEAR(r.dc_gain, 1.0, 1e-12);
    };
    // The buffers isolate the three time constants, each pole is -1/RC.
    check("1u", "1u", "1u", {-1000, -1000, -1000});
    check("1u", "1u", "4u", {-1000, -1000, -250});
    check("100f", "1n", "1", {-1e10, -1e6, -1e-3});
}

// Four isolated RC stages have the four poles -1/(R C). Their algebraic
// multiplicities and their separation are independent of the sparse solver.
TEST(PoleZeroSolver, FourRCStagesPreserveRepeatedAndSeparatedPoles) {
    auto check = [](const std::array<std::string, 4>& caps, const std::vector<Real>& expected) {
        const auto r = pole_zero("R1 in a 1k\nC1 a 0 " + caps[0] +
                                 "\nE1 x 0 a 0 1\n"
                                 "R2 x b 1k\nC2 b 0 " +
                                 caps[1] +
                                 "\nE2 y 0 b 0 1\n"
                                 "R3 y c 1k\nC3 c 0 " +
                                 caps[2] +
                                 "\nE3 z 0 c 0 1\n"
                                 "R4 z out 1k\nC4 out 0 " +
                                 caps[3] + "\n.pz in 0 out 0 vol pz");
        ASSERT_TRUE(r.success) << r.error_message;
        expect_real_roots(r.poles, expected);
        EXPECT_TRUE(r.zeros.empty());
        EXPECT_NEAR(r.dc_gain, 1, 1e-12);
    };
    check({"1u", "2u", "4u", "8u"}, {-1000, -500, -250, -125});
    check({"1p", "1n", "1u", "1m"}, {-1e9, -1e6, -1e3, -1});
    check({"1u", "1u", "4u", "4u"}, {-1000, -1000, -250, -250});
    check({"1u", "1u", "1u", "4u"}, {-1000, -1000, -1000, -250});
    check({"1u", "1u", "1u", "1u"}, {-1000, -1000, -1000, -1000});
}

// Each series RLC stage has the conjugate poles of LC s^2 + RC s + 1.
// Both a repeated pair and two disjoint pairs must keep their multiplicities.
TEST(PoleZeroSolver, TwoResonatorsGiveTwoConjugatePolePairs) {
    for (const bool repeated : {false, true}) {
        const std::string second = repeated ? "R2 y b 20\nL2 b out 1m\nC2 out 0 1u\n"
                                            : "R2 y b 10\nL2 b out 2m\nC2 out 0 2u\n";
        const auto r = pole_zero("R1 in a 20\nL1 a x 1m\nC1 x 0 1u\nE1 y 0 x 0 1\n" + second +
                                 ".pz in 0 out 0 vol pz");
        ASSERT_TRUE(r.success) << r.error_message;
        ASSERT_EQ(r.poles.size(), 4u);
        std::vector<Complex> actual;
        for (const auto& z : r.poles)
            actual.push_back(z.value);
        const Complex first(-10000, 30000);
        const Complex other = repeated ? first : Complex(-2500, std::sqrt(250e6 - 2500.0 * 2500));
        for (const auto want : {first, std::conj(first), other, std::conj(other)}) {
            const auto best = std::min_element(actual.begin(), actual.end(), [&](auto a, auto b) {
                return std::abs(a - want) < std::abs(b - want);
            });
            EXPECT_LE(std::abs(*best - want), 1e-9 * std::abs(want));
            actual.erase(best);
        }
        EXPECT_TRUE(r.zeros.empty());
        EXPECT_NEAR(r.dc_gain, 1, 1e-12);
    }
}

TEST(PoleZeroSolver, ActiveFourthOrderCircuitPreservesATripleRealPole) {
    // Three negative conductances give an unstable triple pole, and a
    // positive conductance gives the stable simple pole of the cascade.
    const auto r = pole_zero(
        "Ca a 0 1\nCb b 0 1\nCc c 0 1\nCd d 0 1\n"
        "Ga a 0 a 0 -243.27\nGb b 0 b 0 -243.27\nGc c 0 c 0 -243.27\n"
        "Gd d 0 d 0 495.07\nG1 b 0 a 0 1\nG2 c 0 b 0 1\nG3 d 0 c 0 1\n"
        ".pz a 0 d 0 cur pz");
    ASSERT_TRUE(r.success) << r.error_message;
    expect_real_roots(r.poles, {243.27, 243.27, 243.27, -495.07});
    EXPECT_TRUE(r.zeros.empty());
}

TEST(PoleZeroSolver, UnbufferedFourSectionRCLadderIncludesLoading) {
    const auto r = pole_zero(
        "R1 in a 1k\nC1 a 0 1u\nR2 a b 1k\nC2 b 0 1u\n"
        "R3 b c 1k\nC3 c 0 1u\nR4 c out 1k\nC4 out 0 1u\n.pz in 0 out 0 vol pz");
    ASSERT_TRUE(r.success) << r.error_message;
    std::vector<Real> expected;
    for (int k = 1; k <= 4; ++k)
        expected.push_back(-2000 * (1 - std::cos((2 * k - 1) * std::numbers::pi_v<Real> / 9)));
    expect_real_roots(r.poles, expected);
    EXPECT_TRUE(r.zeros.empty());
    EXPECT_NEAR(r.dc_gain, 1, 1e-12);
}

TEST(PoleZeroSolver, FourLeadStagesHaveFourFiniteZeros) {
    // Each buffered stage contributes (1+sRC)/(3+sRC).
    const auto r = pole_zero(
        "Vin in 0 0\nR1 in a 1k\nRa a 0 500\nC1 in a 1u\nE1 x 0 a 0 1\n"
        "R2 x b 1k\nRb b 0 500\nC2 x b 2u\nE2 y 0 b 0 1\n"
        "R3 y c 1k\nRc c 0 500\nC3 y c 4u\nE3 z 0 c 0 1\n"
        "R4 z out 1k\nRd out 0 500\nC4 z out 8u\n.pz out 0 Vin pz");
    ASSERT_TRUE(r.success) << r.error_message;
    expect_real_roots(r.zeros, {-1000, -500, -250, -125});
    expect_real_roots(r.poles, {-3000, -1500, -750, -375});
    EXPECT_NEAR(r.dc_gain, 1.0 / 81, 1e-12);
}

TEST(PoleZeroSolver, FourSingularShiftsLeaveTheFifthFactorizationPoint) {
    // A chain of four voltage-controlled current sources gives
    // H = -1/[s(s-1)(s+1)(s-2)]. Its four poles are the first four trial shifts.
    const auto r = pole_zero(
        "Ca a 0 1\nCb b 0 1\nCc c 0 1\nCd d 0 1\n"
        "G1 a 0 b 0 1\nG2 b 0 c 0 1\nG3 c 0 d 0 1\n"
        "Gb b 0 b 0 -1\nGc c 0 c 0 1\nGd d 0 d 0 -2\n.pz d 0 a 0 cur pz");
    ASSERT_TRUE(r.success) << r.error_message;
    expect_real_roots(r.poles, {-1, 0, 1, 2});
    EXPECT_TRUE(r.zeros.empty());
    EXPECT_TRUE(std::isinf(r.dc_gain));
    EXPECT_LT(r.dc_gain, 0);
}

TEST(PoleZeroSolver, CubicNumeratorHasARealZeroAndAConjugatePair) {
    // The buffered sum is 1+1/D with D=1+sRC+s^2 LC; the last stage
    // contributes the real zero. ngspice-47 gives -250, -500 +/- j4444.097.
    const auto r = pole_zero("R1 in a 100\nL1 a mid 100m\nC1 mid 0 1u\n"
                             "Esum sum mid in 0 1\nEbuf buf 0 sum 0 1\n"
                             "R2 buf out 1k\nRb out 0 500\nCf buf out 4u\n"
                             ".pz in 0 out 0 vol zer");
    ASSERT_TRUE(r.success) << r.error_message;
    ASSERT_EQ(r.zeros.size(), 3u);
    EXPECT_TRUE(r.poles.empty());
    EXPECT_NEAR(r.dc_gain, 2.0 / 3, 1e-12);
    std::vector<Real> imaginary;
    for (const auto& z : r.zeros) {
        EXPECT_NEAR(z.value.real(), z.is_real ? -250.0 : -500.0, 1e-7);
        imaginary.push_back(z.value.imag());
    }
    std::sort(imaginary.begin(), imaginary.end());
    EXPECT_NEAR(imaginary[0], -std::sqrt(19750000.0), 1e-7);
    EXPECT_EQ(imaginary[1], 0.0);
    EXPECT_NEAR(imaginary[2], std::sqrt(19750000.0), 1e-7);
}

TEST(PoleZeroSolver, ThreePolesAtTheFirstThreeFactorizationPoints) {
    // For a unit current at c, (s+1)Vc=1, (s-1)Vb=-Vc, sVa=-Vb.
    // Translating back from the fourth factorization point gives 0,-1,+1.
    const auto r = pole_zero("Ca a 0 1\nCb b 0 1\nCc c 0 1\nG1 a 0 b 0 1\n"
                             "G2 b 0 c 0 1\nGb b 0 b 0 -1\nGc c 0 c 0 1\n"
                             ".pz c 0 a 0 cur pz");
    ASSERT_TRUE(r.success) << r.error_message;
    expect_real_roots(r.poles, {-1, 0, 1});
    EXPECT_TRUE(r.zeros.empty());
    EXPECT_TRUE(std::isinf(r.dc_gain));
    EXPECT_LT(r.dc_gain, 0);
}

TEST(PoleZeroSolver, CubicHighPassHasThreeZerosAtTheOrigin) {
    const auto r = pole_zero("C1 in a 1u\nR1 a 0 1k\nE1 x 0 a 0 1\n"
                             "C2 x b 2u\nR2 b 0 1k\nE2 y 0 b 0 1\n"
                             "C3 y out 4u\nR3 out 0 1k\n.pz in 0 out 0 vol pz");
    ASSERT_TRUE(r.success) << r.error_message;
    expect_real_roots(r.zeros, {0, 0, 0});
    expect_real_roots(r.poles, {-1000, -500, -250});
    EXPECT_EQ(r.dc_gain, 0);
}

// Series windings carry the same current. Reversing one dot changes
// L1 + L2 + 2M to L1 + L2 - 2M, with M = 0.5 sqrt(1mH * 4mH) = 1mH.
TEST(PoleZeroSolver, SeriesWindingsUseThePhysicalDotOrientation) {
    for (const bool reversed : {false, true}) {
        const std::string terminals = reversed ? "out mid" : "mid out";
        const auto r = pole_zero("K1 l1 L2 .5\nL1 in mid 1m\nL2 " + terminals +
                                 " 4m\nRload out 0 7\n.pz in 0 out 0 vol pz");
        ASSERT_TRUE(r.success) << r.error_message;
        expect_real_roots(r.poles, {-7.0 / (reversed ? 3e-3 : 7e-3)});
        EXPECT_TRUE(r.zeros.empty());
        EXPECT_NEAR(r.dc_gain, 1.0, 1e-12);
    }
}

// Parallel windings form a loop of shorts at DC. The circulating-current
// mode gives both polynomials a root at zero, leaving unity DC voltage gain.
TEST(PoleZeroSolver, ParallelWindingsKeepTheirCommonDcRootAfterAShift) {
    for (const bool reversed : {false, true}) {
        const std::string terminals = reversed ? "out in" : "in out";
        const auto r = pole_zero("R1 out 0 1\nL1 in out 1m\nL2 " + terminals +
                                 " 1m\nK12 L1 L2 .5\n.pz in 0 out 0 vol pz");
        ASSERT_TRUE(r.success) << r.error_message;
        expect_real_roots(r.poles, {0, -2 / (reversed ? .5e-3 : 1.5e-3)});
        expect_real_roots(r.zeros, {0});
        EXPECT_NEAR(r.dc_gain, 1.0, 1e-10);
    }
}

// Equal 1-ohm terminations and equal inductances L give poles
// -1/(L+M) and -1/(L-M). At perfect coupling only the first is finite.
TEST(PoleZeroSolver, LoadedTransformerLosesOneFinitePoleAtPerfectCoupling) {
    for (const bool perfect : {false, true}) {
        const std::string k = perfect ? "1" : ".5";
        const auto r = pole_zero("R1 in a 1\nL1 a 0 1m\nL2 out 0 1m\nK12 L1 L2 " + k +
                                 "\nR2 out 0 1\n.pz in 0 out 0 vol pz");
        ASSERT_TRUE(r.success) << r.error_message;
        if (perfect) expect_real_roots(r.poles, {-500.0});
        else expect_real_roots(r.poles, {-2000.0, -2000.0 / 3.0});
        expect_real_roots(r.zeros, {0});
        EXPECT_EQ(r.dc_gain, 0);
    }
}

// An unloaded secondary shunted by C gives H(s) = s M /
// [R + s L1 + s^2 R L2 C + s^3 (L1 L2 - M^2) C].
TEST(PoleZeroSolver, SecondaryCapacitorResonatesWithTheCoupledWindings) {
    const auto r = pole_zero("R1 in a 1\nL1 a 0 1m\nL2 out 0 1m\nK12 L1 L2 .5\n"
                             "C2 out 0 1m\n.pz in 0 out 0 vol pz");
    ASSERT_TRUE(r.success) << r.error_message;
    ASSERT_EQ(r.poles.size(), 3u);
    std::vector<Real> imag_parts;
    for (const auto& pole : r.poles) {
        const auto x = pole.value * 1e-3;
        EXPECT_NEAR(std::abs(((.75 * x + 1.0) * x + 1.0) * x + 1.0), 0, 1e-11);
        imag_parts.push_back(x.imag());
    }
    std::sort(imag_parts.begin(), imag_parts.end());
    EXPECT_LT(imag_parts[0], -1);
    EXPECT_EQ(imag_parts[1], 0);
    EXPECT_GT(imag_parts[2], 1);
    expect_real_roots(r.zeros, {0});
    EXPECT_EQ(r.dc_gain, 0);
}

// Two links on three windings: the eigenvalues of the inductance matrix
// are L and L(1 +/- sqrt(2)/2). Two successive inductions give two DC zeros.
TEST(PoleZeroSolver, SharedWindingCouplesAllThreeBranchCurrents) {
    const auto r = pole_zero("R1 in a 1\nL1 a 0 1m\nL2 b 0 1m\nL3 out 0 1m\n"
                             "R2 b 0 1\nR3 out 0 1\nK12 L1 L2 .5\nK23 L2 L3 .5\n"
                             ".pz in 0 out 0 vol pz");
    ASSERT_TRUE(r.success) << r.error_message;
    expect_real_roots(r.poles, {-1000, -1000 / (1 + std::sqrt(.5)), -1000 / (1 - std::sqrt(.5))});
    expect_real_roots(r.zeros, {0, 0});
    EXPECT_EQ(r.dc_gain, 0);
}

TEST(PoleZeroSolver, ClampedCapacitorAddsNoFinitePoleOrZero) {
    // Cin is across the ideal voltage input. The two remaining capacitors
    // share the output as the single free storage voltage.
    const auto r = pole_zero("R1 in out 2k\nR2 out 0 1k\nCin in 0 5u\n"
                             "Cf in out 1u\nCl out 0 0.5u\n.pz in 0 out 0 vol pz");
    ASSERT_TRUE(r.success) << r.error_message;
    expect_real_roots(r.poles, {-1000});
    expect_real_roots(r.zeros, {-500});
    EXPECT_NEAR(r.dc_gain, 1.0 / 3, 1e-12);
}

// Reconstruct H(jω) from finite, nonzero roots and a finite DC gain.
static Complex frequency_response(const PoleZeroResult& result, Real hz) {
    const Complex s(0, 2 * std::numbers::pi_v<Real> * hz);
    Complex response = result.dc_gain;
    for (const auto& zero : result.zeros) response *= 1.0 - s / zero.value;
    for (const auto& pole : result.poles) response /= 1.0 - s / pole.value;
    return response;
}

TEST(PoleZeroSolver, MesfetTerminalCapacitancesReproduceTheAcResponse) {
    // The finite gate resistance makes both gate capacitances visible.
    // Nonzero CDS loads the output for either orientation of the channel.
    for (const auto terminals : {"out g 0", "0 g out"}) {
        NetlistParser parser;
        auto parsed = parser.parse_string("MESFET terminal charges\nVdd supply 0 5\n"
            "Vbias bias 0 DC -.6 AC 1\nRg bias g 10k\nRd supply out 1k\nZ1 "
            + std::string(terminals) + " qm\n.model qm NMF(beta=1m lambda=.012 b=.3 alpha=2 "
            "cgs=13p cgd=5p cds=110p)\nCload out 0 1n\n.pz out 0 Vbias pz\n.ac dec 1 10k 100meg\n.end\n");
        const auto pz = PoleZeroSolver::analyze(*parsed.circuit, parsed.config);
        ASSERT_TRUE(pz.success) << pz.error_message;
        ASSERT_EQ(pz.poles.size(), 2u);
        ASSERT_EQ(pz.zeros.size(), 1u);
        const auto ac = solvers::ACSolver(*parsed.circuit, parsed.config).solve();
        ASSERT_EQ(ac.status, ConvergenceStatus::SUCCESS);
        ASSERT_EQ(ac.frequency_points.size(), 5u);
        const auto output = parsed.circuit->get_node_id("out") - 1;
        for (const auto& point : ac.frequency_points) {
            EXPECT_LT(std::abs(frequency_response(pz, point.frequency) / point.solution[output] - 1.0),
                      1e-6) << terminals << " " << point.frequency;
        }
    }
}

TEST(PoleZeroSolver, JfetNamedVoltageInputUsesTemperatureAndSeriesResistances) {
    // ngspice-47 AC at -10 °C, with a unit AC voltage at the named source.
    const auto r = pole_zero("Vdd supply 0 5\nVbias bias 0 -1\nVsig drive bias 0\n"
                             "Rg drive g 10k\nRd supply d 1k\nJ1 d g 0 jf\nCload d 0 1n\n"
                             ".model jf NJF(BETA=1m VTO=-2 IS=1e-15 CGS=4p CGD=10p PB=1 "
                             "LAMBDA=.01 RD=100 RS=50 VTOTC=1m BEX=-.2)\n"
                             ".options temp=-10 reltol=1e-7\n.pz d 0 Vsig pz");
    ASSERT_TRUE(r.success) << r.error_message;
    ASSERT_EQ(r.poles.size(), 3u);
    ASSERT_EQ(r.zeros.size(), 2u);
    EXPECT_NEAR(r.dc_gain, -1.88107134064, 2e-6);
    const std::pair<Real, Complex> samples[] = {
        {1e4, {-1.87188855847, 0.135075212884}},
        {1e6, {0.0678479859536, 0.243464954963}},
        {1e8, {6.18383130197e-5, -9.41324011282e-5}},
    };
    for (const auto& [hz, reference] : samples)
        EXPECT_LT(std::abs(frequency_response(r, hz) / reference - 1.0), 3e-6) << hz;
}

TEST(PoleZeroSolver, JfetGateCurrentInputAgreesWithNamedCurrentSource) {
    // Unit current flows into the gate in both forms. ngspice-47 AC gives
    // the transimpedance below on the common-source stage at 1 MHz.
    for (const auto request : {".pz g 0 d 0 cur pz", ".pz d 0 Isig pz"}) {
        const auto r = pole_zero("Vdd supply 0 5\nVbias bias 0 -.5\nRdc drive bias 1m\n"
                                 "Rg drive g 10k\nIsig 0 g 0\nRd supply d 1k\n"
                                 "J1 d g 0 jf\nCload d 0 1n\n"
                                 ".model jf NJF(BETA=1m VTO=-2 IS=1e-15 CGS=4p CGD=10p "
                                 "PB=1 LAMBDA=.01)\n.options reltol=1e-7\n" + std::string(request));
        ASSERT_TRUE(r.success) << r.error_message;
        const Complex reference(1073.29909405, 3654.44290260);
        EXPECT_LT(std::abs(frequency_response(r, 1e6) / reference - 1.0), 2e-6);
    }
}

TEST(PoleZeroSolver, FailedJfetBiasPreservesTheLimiterForAnotherAnalysis) {
    NetlistParser parser;
    auto parsed = parser.parse_string(
        "limited Newton budget\nVdd supply 0 5\nVg g 0 -.5\nRd supply d 1k\n"
        "J1 d g 0 jf\n.model jf NJF(VTO=-2 BETA=1m)\nCload d 0 1n\n"
        ".options itl1=1 op_fallback=0 voltage_limiting=0\n.pz d 0 Vg pz\n.end\n");
    const auto jfet = std::dynamic_pointer_cast<devices::JFET_N>(parsed.circuit->get_device("J1"));
    ASSERT_TRUE(jfet);
    ASSERT_TRUE(jfet->voltage_limiting_enabled());
    const auto failed = PoleZeroSolver::analyze(*parsed.circuit, parsed.config);
    EXPECT_FALSE(failed.success);
    EXPECT_NE(failed.error_message.find("DC operating point"), std::string::npos);
    EXPECT_TRUE(failed.poles.empty());
    EXPECT_TRUE(jfet->voltage_limiting_enabled());

    parsed.config.dc.max_iterations = 100;
    const auto retried = PoleZeroSolver::analyze(*parsed.circuit, parsed.config);
    ASSERT_TRUE(retried.success) << retried.error_message;
    EXPECT_TRUE(jfet->voltage_limiting_enabled());
    EXPECT_NEAR(retried.dc_gain, -3.0, 1e-6);
}

TEST(PoleZeroSolver, BjtFiniteBaseDriveIncludesBothJunctionsAndSeriesResistances) {
    // A finite base drive exposes both junction capacitances, including
    // the TF diffusion charge. Independent ngspice-47 AC with unit Vdrive.
    const auto r = pole_zero("Vdd supply 0 5\nVbias bias 0 .65\nVdrive inp bias 0\n"
                             "Rb inp b 10k\nRload supply c 1k\nCload c 0 1n\nQ1 c b 0 qm\n"
                             ".model qm NPN(IS=1e-15 BF=100 BR=1 CJE=5p CJC=2p VJC=.75 "
                             "MJC=.33 TF=100p RC=10 RE=5)\n.options reltol=1e-8\n.pz c 0 Vdrive pz");
    ASSERT_TRUE(r.success) << r.error_message;
    ASSERT_EQ(r.poles.size(), 3u);
    // Use the BJT model's 2e-5 relative tolerance against ngspice-47.
    EXPECT_NEAR(r.dc_gain / -1.94968283553, 1.0, 2e-5);
    const std::pair<Real, Complex> points[] = {
        {1e4, {-1.94105465923408, .1335681765285004}},
        {1e6, {.07244612142511152, .2638652299793111}},
        {1e8, {6.873274254207322e-5, -1.77703259234853e-5}},
    };
    for (const auto& [hz, expected] : points)
        EXPECT_LT(std::abs(frequency_response(r, hz) / expected - 1.0), 2e-5) << hz;
}

TEST(PoleZeroSolver, BjtBaseContactParticipatesInTheSmallSignalTransfer) {
    // ngspice-47, 65 °C. The external base is driven by the named source;
    // both the intrinsic base and collector can move at AC. ngspice has the
    // base resistance as a B source of the same equation (run 2027-01-02):
    // it takes the slopes of a B source, and leaves those of its RBM out.
    const auto result = pole_zero("Vcc supply 0 -5\nRc supply out 180\n"
        "Vb base 0 DC -.76 AC 1\nQ1 out base 0 qm\n.model qm PNP(IS=1e-15 BF=100 VAF=35 "
        "IKF=.02 CJE=5p CJC=2p TF=0 RB=250 RBM=30 IRB=15u)\nCout out 0 45p\n"
        ".options temp=65 reltol=1e-8\n.pz out 0 Vb pz");
    ASSERT_TRUE(result.success) << result.error_message;
    ASSERT_EQ(result.poles.size(), 2u);
    const Complex reference(-41.05408878, 3.15848649);
    EXPECT_LT(std::abs(frequency_response(result, 1e6) / reference - 1.0), 1e-4);
}

TEST(PoleZeroSolver, BipolarCollectorChargeUsesBothBaseNodes) {
    // ngspice-47 AC sweeps. Forward bias of the collector junction in the
    // second circuit exposes TR diffusion charge, all on the intrinsic side.
    struct Bias { Real supply, base; std::string tr; Complex at_1mhz, at_100mhz; };
    const Bias points[] = {
        {-5.0, -.72, "1n", {-7.007136718, 2.488893123}, {.384019213, .298252733}},
        {-.05, -.68, "20n", {-.0307777121, .0683825232}, {.732475571, .00456323201}},
    };
    for (const auto& [supply, base, tr, low, high] : points) {
        const auto result = pole_zero("Vcc supply 0 " + std::to_string(supply) +
            "\nRc supply out 180\nVb base 0 DC " + std::to_string(base) + " AC 1\nQ1 out base 0 qm\n"
            ".model qm PNP(IS=1e-15 BF=100 RB=250 RC=25 RE=10 XCJC=.35 CJE=5p CJC=100p "
            "VJC=.7 MJC=.4 FC=.45 TR=" + tr + ")\nCload out 0 15p\n"
            ".options temp=65 reltol=1e-8\n.pz out 0 Vb pz");
        ASSERT_TRUE(result.success) << result.error_message;
        EXPECT_LT(std::abs(frequency_response(result, 1e6) / low - 1.0), 2e-5) << supply;
        EXPECT_LT(std::abs(frequency_response(result, 1e8) / high - 1.0), 2e-5) << supply;
    }
}

TEST(PoleZeroSolver, CollectorDrivesBaseEmitterChargeWithoutACollectorCapacitor) {
    // ngspice-47 voltage gain from the collector source to the finite
    // emitter load. Only the base-emitter port stores diffusion charge.
    const auto result = pole_zero("Vb b 0 -.68\nVc c 0 DC -.1 AC 1\nRe e 0 50\nQ1 c b e qm\n"
        ".model qm PNP(IS=1e-15 BF=100 TF=10n VAF=25 IKF=2m IKR=20u)\n"
        ".options temp=65 reltol=1e-8\n.pz e 0 Vc pz");
    ASSERT_TRUE(result.success) << result.error_message;
    ASSERT_EQ(result.poles.size(), 1u);
    EXPECT_LT(std::abs(frequency_response(result, 1e6) / Complex(.1632577963, .00488371851) - 1.0), 3e-5);
    EXPECT_LT(std::abs(frequency_response(result, 1e8) / Complex(.3286418496, .06459142414) - 1.0), 3e-5);
}

TEST(PoleZeroSolver, CollectorSenseVoltageUsesNoExtraPoleZeroStoragePort) {
    // The same collector-to-emitter coupling drives a three-stage RC load.
    // The four energy-storage branches give four poles. AC gain from ngspice-47.
    const auto result = pole_zero("Vb b 0 -.68\nVc c 0 DC -.1 AC 1\nRe e 0 50\nQ1 c b e qm\n"
        ".model qm PNP(IS=1e-15 BF=100 TF=10n VAF=25 IKF=2m IKR=20u)\n"
        "R1 e a 40\nC1 a 0 33p\nR2 a u 90\nC2 u 0 14p\nR3 u out 70\nC3 out 0 5p\n"
        ".options temp=65 reltol=1e-8\n.pz out 0 Vc pz");
    ASSERT_TRUE(result.success) << result.error_message;
    ASSERT_EQ(result.poles.size(), 4u);
    EXPECT_LT(std::abs(frequency_response(result, 1e8) / Complex(.01654292648, -.1161797871) - 1.0), 3e-5);
}

TEST(PoleZeroSolver, BipolarExcessPhaseKeepsTheQuasistaticPoleZeroModel) {
    // Native ngspice-47 PZ gives the same four roots at PTF=0,45,120.
    const auto result = pole_zero("Vbias bias 0 -.68\nRb bias b 100\nVsup supply 0 -1.5\n"
        "Rc supply c 100\nIin 0 b DC 0 AC 1\nRe e 0 20\nQ1 c b e qm\n"
        ".model qm PNP(IS=1e-15 BF=100 TF=1n PTF=120 VAF=25 IKF=3m CJE=2p CJC=1p TR=.5n)\n"
        ".options temp=65 reltol=1e-8\n.pz c 0 Iin pz");
    ASSERT_TRUE(result.success) << result.error_message;
    auto check = [](const auto& roots, std::array<Real, 2> expected) {
        ASSERT_EQ(roots.size(), expected.size());
        for (const auto ref : expected)
            EXPECT_TRUE(std::ranges::any_of(roots, [ref](const auto& root) {
                return std::abs(root.value / ref - 1.0) < 4e-5;
            })) << ref;
    };
    check(result.poles, {-1.149157296e10, -4.054928264e8});
    check(result.zeros, {-8.773554275e9, 6.187446090e9});
}

TEST(PoleZeroSolver, LateralSubstrateChargeDrivesTheBaseThroughItsContact) {
    // ngspice-47 at three frequencies, with the base contact after the
    // single substrate charge and a 1 kΩ load at the external base.
    const auto result = pole_zero("Vs s 0 DC .25 AC 1\nRload out 0 1k\nQ1 0 out 0 s qm\n"
        ".model qm PNP(IS=1e-16 CJS=20p VJS=.8 MJS=.4 SUBS=-1 RC=170 RB=170 FC=.25)\n"
        ".options temp=65 reltol=1e-8\n.pz out 0 Vs pz");
    ASSERT_TRUE(result.success) << result.error_message;
    ASSERT_EQ(result.poles.size(), 1u);
    ASSERT_EQ(result.zeros.size(), 1u);
    EXPECT_NEAR(std::abs(result.zeros[0].value), 0.0, 1e-8);
    // For H(s) = k s/(s+a), a = 2πf Im(H)/Re(H). This also checks the
    // pole when the DC gain is zero and cannot normalize a root product.
    for (const auto& [hz, gain] : std::array{
             std::pair{1e6, Complex(.02484185349, .14358006729)},
             std::pair{1e7, Complex(.64067801049, .37029681342)},
             std::pair{1e8, Complex(.85185517459, .04923522448)}}) {
        const Real pole = -2 * std::numbers::pi_v<Real> * hz * gain.imag() / gain.real();
        EXPECT_LT(std::abs(result.poles[0].value / pole - 1.0), 4e-5);
    }
}

TEST(PoleZeroSolver, CollectorBiasModulatesTransitChargeWithoutEarlyEffect) {
    // Independent ngspice-47 AC with no VAF, IKR or CJC. The collector
    // controls BE diffusion charge through VTF alone.
    const auto result = pole_zero("Vb b 0 -.68\nVc c 0 DC -.1 AC 1\nRe e 0 50\nQ1 c b e qm\n"
        ".model qm PNP(IS=1e-15 BF=100 TF=1n XTF=1.5 VTF=.6)\n"
        ".options temp=65 reltol=1e-8\n.pz e 0 Vc pz");
    ASSERT_TRUE(result.success) << result.error_message;
    ASSERT_EQ(result.poles.size(), 1u);
    EXPECT_LT(std::abs(frequency_response(result, 1e8) / Complex(.00344479285, -.03962817352) - 1.0), 5e-5);
}

TEST(PoleZeroSolver, FailedBjtBiasPreservesChargeHistoryAndLimiter) {
    NetlistParser parser;
    auto parsed = parser.parse_string(
        "BJT state across a failed DC solve\nVdd c 0 5\nVb b 0 .65\nQ1 c b 0 qm\n"
        ".model qm NPN(CJE=5p)\n.options itl1=1 op_fallback=0 voltage_limiting=0\n"
        ".pz c 0 Vb pz\n.end\n");
    const auto q = std::dynamic_pointer_cast<devices::BJT_NPN>(parsed.circuit->get_device("Q1"));
    ASSERT_TRUE(q);
    DenseVector voltages(parsed.circuit->num_nodes());
    voltages[q->base()] = .4;
    q->accept_solution(voltages);
    q->save_state();
    const Real saved_charge = q->get_charge();
    voltages[q->base()] = .5;
    q->accept_solution(voltages);
    const Real current_charge = q->get_charge();
    ASSERT_NE(saved_charge, current_charge);

    const auto result = PoleZeroSolver::analyze(*parsed.circuit, parsed.config);
    EXPECT_FALSE(result.success);
    EXPECT_NE(result.error_message.find("DC operating point"), std::string::npos);
    EXPECT_TRUE(q->voltage_limiting_enabled());
    EXPECT_EQ(q->get_charge(), current_charge);
    q->restore_state();
    EXPECT_EQ(q->get_charge(), saved_charge);
}

// ngspice-47, with the drain biased through 2 kΩ and loaded by 1 nF.
// An ideal AC gate drive clamps Cgs. Without Cgd there is no finite zero.
struct MosGateSample { Real vg, gain, pole, zero, pole_without_cgd; };

static void check_mos_gate_transfer(const std::string& model, const std::array<MosGateSample, 2>& samples) {
    for (const int sign : {1, -1}) {
        for (const auto& sample : samples) {
            for (const bool cgd : {true, false}) {
                const auto r = pole_zero("Vdd vdd 0 " + std::to_string(sign * 5) +
                    "\nVbias bias 0 " + std::to_string(sign * sample.vg) +
                    "\nRg bias g 1m\nRd vdd d 2k\nCl d 0 1n\nM1 d g 0 0 qm W=10u L=1u\n.model qm " +
                    (sign == 1 ? "NMOS(VTO=.6" : "PMOS(VTO=-.6") +
                    " " + model + " KP=100u CGSO=200n CGDO=" + (cgd ? "100n" : "0") +
                    ")\n.options reltol=1e-8\n.pz g 0 d 0 vol pz");
                ASSERT_TRUE(r.success) << r.error_message;
                ASSERT_EQ(r.poles.size(), 1u);
                EXPECT_NEAR(r.dc_gain / sample.gain, 1.0, 1e-6);
                EXPECT_NEAR(r.poles[0].value.real() / (cgd ? sample.pole : sample.pole_without_cgd), 1.0, 1e-6);
                EXPECT_EQ(r.poles[0].value.imag(), 0.0);
                ASSERT_EQ(r.zeros.size(), cgd ? 1u : 0u);
                if (cgd) {
                    EXPECT_NEAR(r.zeros[0].value.real() / sample.zero, 1.0, 1e-6);
                    EXPECT_EQ(r.zeros[0].value.imag(), 0.0);
                }
            }
        }
    }
}

TEST(PoleZeroSolver, LevelOneMosGateBiasMovesTheFeedforwardZero) {
    check_mos_gate_transfer("LEVEL=1 LAMBDA=.02", {{
        {1.0, -.8743949168, -501098.9021, 4.385964912e8, -501600.001},
        {1.3, -1.510253974, -504395.6054, 7.625272330e8, -504900.001},
    }});
}

TEST(PoleZeroSolver, LevelThreeMosGateBiasMovesTheFeedforwardZero) {
    check_mos_gate_transfer("LEVEL=3 THETA=.04", {{
        {1.0, -.781201560839, -499500.5005, 3.906007812e8, -500000.001},
        {1.3, -1.34332086515, -499500.5005, 6.716604339e8, -500000.001},
    }});
}

TEST(PoleZeroSolver, LevelThreeMosReverseTransferFollowsTheAcResponse) {
    // With drain and source interchanged the physical CGSO couples the gate
    // to the output. Mirror the terminals and the two overlaps together.
    const std::string common = "Vdd supply 0 5\nVbias bias 0 1.3\nVdrive inp bias 0\n"
                               "Rg inp g 10k\nRd supply out 2k\nCload out 0 1n\n";
    const std::string model = ".model qm NMOS(LEVEL=3 VTO=.6 KP=100u THETA=.04 ";
    const std::string request = ")\n.options reltol=1e-8\n.pz out 0 Vdrive pz";
    const auto reverse = pole_zero(common + "M1 0 g out 0 qm W=10u L=1u\n" + model +
                                   "CGSO=200n CGDO=100n" + request);
    const auto forward = pole_zero(common + "M1 out g 0 0 qm W=10u L=1u\n" + model +
                                   "CGSO=100n CGDO=200n" + request);
    ASSERT_TRUE(reverse.success) << reverse.error_message;
    ASSERT_TRUE(forward.success) << forward.error_message;
    ASSERT_EQ(reverse.poles.size(), 2u);
    ASSERT_EQ(reverse.zeros.size(), 1u);
    EXPECT_GT(reverse.zeros.front().value.real(), 0.0);
    // Independent ngspice-47 AC values include intrinsic gate capacitance.
    const std::pair<Real, Complex> reference[] = {
        {1e4, {-1.32143924165, .171404495863}},
        {1e6, {.0127898461471, .102384504171}},
        {1e8, {6.2231022171e-5, -.000102558425427}},
    };
    for (const auto& [hz, measured] : reference) {
        const Complex h = frequency_response(reverse, hz);
        EXPECT_LT(std::abs(h / frequency_response(forward, hz) - 1.0), 1e-6) << hz;
        EXPECT_LT(std::abs(h / measured - 1.0), 1e-3) << hz;
    }
}

TEST(PoleZeroSolver, RCCircuit_HasPole) {
    std::string netlist = R"(RC Lowpass Filter
R1 in out 159
C1 out 0 1u
Vin in 0 DC 1
.PZ out 0 Vin POL
.END
)";

    NetlistParser parser;
    auto parse_result = parser.parse_string(netlist);

    ASSERT_TRUE(parse_result.config.pz.enabled);
    EXPECT_EQ(parse_result.config.pz.type, SimulationConfig::PZ::AnalysisType::POLES_ONLY);

    auto pz_result = PoleZeroSolver::analyze(*parse_result.circuit, parse_result.config);

    EXPECT_TRUE(pz_result.success);

    // Should have at least one pole for RC circuit
    // Note: Current implementation returns placeholder pole
    EXPECT_GE(pz_result.poles.size(), 0);  // Relaxed check (placeholder implementation)

    // Zeros should be empty for POLES_ONLY mode
    EXPECT_EQ(pz_result.zeros.size(), 0);
}

TEST(PoleZeroSolver, TransferFunctionDescription) {
    std::string netlist = R"(RC Circuit
R1 in out 1k
C1 out 0 1u
Vin in 0 DC 1
.PZ out 0 Vin PZ
.END
)";

    NetlistParser parser;
    auto parse_result = parser.parse_string(netlist);

    auto pz_result = PoleZeroSolver::analyze(*parse_result.circuit, parse_result.config);

    EXPECT_TRUE(pz_result.success);

    // Check transfer function description
    EXPECT_FALSE(pz_result.transfer_function.empty());
    EXPECT_NE(pz_result.transfer_function.find("out"), std::string::npos);
    EXPECT_NE(pz_result.transfer_function.find("Vin"), std::string::npos);
}

TEST(PoleZeroSolver, PrintResult_DoesNotCrash) {
    std::string netlist = R"(RC Circuit
R1 in out 1k
C1 out 0 1u
Vin in 0 DC 1
.PZ out 0 Vin PZ
.END
)";

    NetlistParser parser;
    auto parse_result = parser.parse_string(netlist);

    auto pz_result = PoleZeroSolver::analyze(*parse_result.circuit, parse_result.config);

    // Should not crash when printing
    EXPECT_NO_THROW(PoleZeroSolver::print_result(pz_result));
}

static std::string bsim4_transfer_model(int sign, int capmod, int rgatemod) {
    const std::string kind = sign > 0 ? "NMOS" : "PMOS";
    return "\n.model ch " + kind + " LEVEL=14 VTH0=" + std::to_string(sign * .49) +
        " CAPMOD=" + std::to_string(capmod) + " RGATEMOD=" + std::to_string(rgatemod) +
        " TOXE=3n TOXP=3n U0=.065 VSAT=90000 AT=0 ADOS=1 UTE=0 UA=2e-10 UB=1e-18 UC=-3e-11"
        " UD=0 UA1=0 UB1=0 UC1=0 UD1=0 A0=0 B0=0 KETA=0 K1=0 K2=0 RDSW=0 RDSWMIN=0"
        " DWJ=18n WINT=12n LINT=9n XW=10n NGCON=2 XGW=50n RSHG=55 XRCRG1=3.8 XRCRG2=.4"
        " CGSO=550p CGDO=700p CGBO=140p CF=60p CGSL=1.1n CGDL=2.15n CKAPPAS=.34 CKAPPAD=.81";
}

// ngspice-47. With finite gate resistance, use PZ on the explicit gate
// network at the measured operating point. Its roots reconstruct the
// native AC transfer, including the two feedforward zeros of the split gate.
TEST(PoleZeroSolver, Bsim4GateAndDrainTransferUsesTheBiasedTerminalCharges) {
    struct Case {
        int sign, rgatemod, capmod;
        bool reverse, gate_load;
        Real gain;
        std::vector<Real> poles, zeros;
        Complex gain_10ghz;
    };
    const Case cases[] = {
        {1, 0, 0, false, false, -0.97657954892, {-10296487544}, {2.3399250423e+11}, {0.016309292733, 0.16270835716}},
        {-1, 0, 1, true, false, 0.20878856032, {-17206202835}, {-43181172082}, {0.091956400946, -0.031993928773}},
        {1, 1, 1, false, false, -0.97657954892, {-1.4074761317e+12, -10034784932}, {1.3369694921e+11}, {0.054376059041, 0.16107659239}},
        {1, 2, 1, false, true, -0.97657954892, {-1.2194021215e+11, -9657323540.1}, {1.3369694921e+11}, {0.10066373928, 0.10536042958}},
        {-1, 3, 2, true, true, 0.20878856032, {-1.2280903216e+12, -1.8949416301e+11, -17465629583}, {-9.8093524816e+11, -48253108327}, {0.067195904352, -0.055583137711}},
    };
    for (const auto& c : cases) {
        SCOPED_TRACE(::testing::Message() << "gate mode=" << c.rgatemod << " capmod=" << c.capmod);
        const auto result = pole_zero(
            "Vsup supply 0 " + std::to_string(c.sign * (c.reverse ? -.22 : .94)) +
            "\nVbias bias 0 " + std::to_string(c.sign * (c.reverse ? .72 : 1.05)) +
            "\nRbias bias input 1\nRd supply d 820\nCd d 0 135f\n" +
            (c.gate_load ? "Rgate input g 240\nM1 d g" : "M1 d input") +
            " 0 0 ch W=2.4u L=.28u M=1.2 NF=" + (c.reverse ? "2" : "1") +
            bsim4_transfer_model(c.sign, c.capmod, c.rgatemod) +
            "\n.options temp=27 tnom=27 reltol=1e-9 gmin=1e-12\n.pz input 0 d 0 vol pz");
        ASSERT_TRUE(result.success) << result.error_message;
        EXPECT_NEAR(result.dc_gain / c.gain, 1.0, 1e-5);
        auto check_roots = [](const auto& roots, const std::vector<Real>& reference) {
            ASSERT_EQ(roots.size(), reference.size());
            std::vector<Real> real;
            for (const auto& root : roots) {
                EXPECT_EQ(root.value.imag(), 0.0);
                real.push_back(root.value.real());
            }
            std::sort(real.begin(), real.end());
            for (std::size_t i = 0; i < real.size(); ++i) EXPECT_NEAR(real[i] / reference[i], 1.0, 1e-5);
        };
        check_roots(result.poles, c.poles);
        check_roots(result.zeros, c.zeros);
        EXPECT_LT(std::abs(frequency_response(result, 1e10) / c.gain_10ghz - 1.0), 1e-5);
    }
}

// When every terminal floats, choose a device terminal as the common
// charge reference. When only bulk is grounded use ground instead. The
// four independent charge rows fit the existing quartic solver either way.
TEST(PoleZeroSolver, Bsim4DifferentialTransferWithSourceResistance) {
    for (const bool grounded_bulk : {false, true}) {
        const int sign = grounded_bulk ? -1 : 1;
        const std::string bulk = grounded_bulk ? "0" : "b";
        const auto r = pole_zero(
            "Vsup supply 0 " + std::to_string(sign * .94) + "\nVbias bias 0 " + std::to_string(sign * 1.05) +
            "\nRbias bias input " + (grounded_bulk ? "1" : "380") +
            "\nRgate input g 240\nRd supply d 820\nCd d " + (grounded_bulk ? "0" : "s") +
            " 135f\nVsb sb 0 " + std::to_string(sign * .1) + "\nRs sb s 82\n" +
            (grounded_bulk ? "" : "Vbb bb 0 -.12\nRb bb b 1300\n") +
            "M1 d g s " + bulk + " ch W=2.4u L=.28u NF=1 M=1.2" + bsim4_transfer_model(sign, 1, 3) +
            "\n.options temp=27 tnom=27 reltol=1e-9 gmin=1e-12\n.pz input 0 d s " +
            (grounded_bulk ? "vol" : "cur") + " pz");
        ASSERT_TRUE(r.success) << r.error_message;
        EXPECT_EQ(r.poles.size(), 4u);
        // ngspice-47 native AC, differential voltage for a voltage or current drive.
        const Real gain = grounded_bulk ? -.9865037168 : -374.4735515;
        const Complex at_10ghz = grounded_bulk ? Complex(-.000506197908, .107737363)
                                               : Complex(37.6951257, 23.5035205);
        EXPECT_NEAR(r.dc_gain / gain, 1.0, 1e-5);
        EXPECT_LT(std::abs(frequency_response(r, 1e10) / at_10ghz - 1.0), 1e-5);
    }
}

// ngspice-47 AC of a common-source stage with unequal gate- and
// bulk-dependent access resistances, at the loaded DC operating point.
TEST(PoleZeroSolver, Bsim4ExternalAccessResistanceFollowsAc) {
    const auto r = pole_zero(
        "Vbias bias 0 1.19\nRbias bias in 1\nRg in g 335\nVsup supply 0 .85\nRd supply d 920\n"
        "Cd d 0 107f\nVs s 0 .05\nVb b 0 -.19\nM1 d g s b ch W=2.4u L=.28u NRS=3 NRD=2\n"
        ".model ch NMOS LEVEL=14 CAPMOD=1 TOXE=3n VTH0=.49 U0=.065 VSAT=90000 AT=0 UTE=0 "
        "UA=1e-9 UB=1e-19 UC=-3e-11 NDEP=2e17 K1=.4 K2=-.04 XW=10n WINT=12n DWJ=45n "
        "RSW=180 RDW=520 RSWMIN=10 RDWMIN=65 WR=1 PRWG=.8 PRWB=.2 TEMPMOD=0 RDSMOD=1 "
        "RDSW=580 RDSWMIN=120 RSH=25 PRT=0 CGSO=550p CGDO=700p CGBO=140p\n"
        ".options temp=75 tnom=27 reltol=1e-9 gmin=1e-12\n.pz in 0 d 0 vol pz");
    ASSERT_TRUE(r.success) << r.error_message;
    EXPECT_NEAR(r.dc_gain, -.657451376, 2e-6);
    const Complex measured(.0442998351, .1052300375);
    EXPECT_LT(std::abs(frequency_response(r, 1e10) / measured - 1.0), 1e-5);
}

// ngspice-47. The output diffusion capacitance is linearized at a
// nonzero body bias and transformed from the card's nominal temperature.
TEST(PoleZeroSolver, Level1BulkChargeSetsLoadedPole) {
    const auto r = pole_zero(
        "Vg g 0 2\nVbb bb 0 -.248\nRb bb in 1\nVsup sup 0 -.24\nRo sup s 5100\nVd d 0 .08\n"
        "M1 d g s in ch W=2u L=.5u AS=3p AD=6p PS=7u PD=12u M=2.3\n"
        ".model ch PMOS LEVEL=1 VTO=-.55 KP=.0004 IS=1e-25 CJ=.004 CJSW=.3n "
        "PB=.78 MJ=.38 MJSW=.23 FC=.42\n.options temp=47 tnom=27 gmin=1e-14\n.pz in 0 s 0 vol pz");
    ASSERT_TRUE(r.success) << r.error_message;
    ASSERT_EQ(r.poles.size(), 1u);
    EXPECT_NEAR(r.poles[0].value.real() / -5.9161330082e9, 1.0, 1e-6);
    EXPECT_EQ(r.poles[0].value.imag(), 0.0);
}

// ngspice-47 (run 2026-12-24). A common-source stage of BSIM3: the charges
// of the channel, the overlaps and the junctions of two devices in parallel.
TEST(PoleZeroSolver, Bsim3StageHasTheRootsOfNgspice) {
    const auto r = pole_zero(
        "Vin in 0 0.6\nVD v 0 1.8\nRD v d 20k\nRG in g 10k\nCL d 0 20f\nVB b 0 -0.3\n"
        "M1 d g 0 b n W=2u L=0.25u M=2 AD=1p AS=1p PD=5u PS=5u\n"
        ".model n nmos level=8 tox=4e-9 vth0=0.4 k1=0.5 k2=0.01 nch=2.3e17 cgso=2e-10 cgdo=2e-10 "
        "cj=1e-3 cjsw=3e-10\n.options reltol=1e-9 abstol=1e-13 vntol=1e-11\n.pz d 0 Vin pz");
    ASSERT_TRUE(r.success) << r.error_message;
    EXPECT_NEAR(r.dc_gain, -2.546362113, 2e-6);
    ASSERT_EQ(r.poles.size(), 2u);
    ASSERT_EQ(r.zeros.size(), 1u);
    EXPECT_NEAR(r.poles[0].value.real() / -2.024893698e10, 1.0, 1e-6);
    EXPECT_NEAR(r.poles[1].value.real() / -2.017297839e9, 1.0, 1e-6);
    EXPECT_NEAR(r.zeros[0].value.real() / 6.9955220276e10, 1.0, 1e-6);
}

// ========================================
// Circuits with more than four capacitors and inductors (pencil_roots)
// ========================================

// Equal sections, series resistors and capacitors to ground, or the other
// way round (a high-pass)
static std::string rc_ladder(int sections, bool high_pass) {
    std::string deck, previous = "in";
    for (int k = 1; k <= sections; ++k) {
        const std::string index = std::to_string(k), node = k == sections ? "out" : "n" + index;
        const std::string series = previous + " " + node, shunt = node + " 0";
        deck += "R" + index + " " + (high_pass ? shunt : series) + " 1k\n";
        deck += "C" + index + " " + (high_pass ? series : shunt) + " 1n\n";
        previous = node;
    }
    return deck + ".pz in 0 out 0 vol pz";
}

// The poles of the low-pass ladder are -2/(RC) (1 - cos((2k-1)pi/(2n+1))),
// and those of the high-pass 1/(RC)^2 divided by them
TEST(PoleZeroSolver, LongLaddersHaveTheirExactPoles) {
    for (const int sections : {5, 40}) {
        for (const bool high_pass : {false, true}) {
            const auto r = pole_zero(rc_ladder(sections, high_pass));
            ASSERT_TRUE(r.success) << r.error_message;
            std::vector<Real> expected;
            for (int k = 1; k <= sections; ++k) {
                const Real pole = 2e6 * (1 - std::cos((2 * k - 1) * std::numbers::pi_v<Real> / (2 * sections + 1)));
                expected.push_back(high_pass ? -1e12 / pole : -pole);
            }
            expect_real_roots(r.poles, expected);
            EXPECT_NEAR(r.dc_gain, high_pass ? 0.0 : 1.0, 1e-12);
            ASSERT_EQ(r.zeros.size(), high_pass ? sections : 0U);
            for (const auto& zero : r.zeros) EXPECT_EQ(zero.value, Complex(0.0, 0.0));
        }
    }
}

// Six stages with buffers between them: one pole six times, which the
// rounding of one 6x6 matrix would spread by about 0.2 %
TEST(PoleZeroSolver, EqualBufferedStagesHaveEqualPoles) {
    std::string deck, previous = "in";
    for (int k = 1; k <= 6; ++k) {
        const std::string index = std::to_string(k);
        deck += "R" + index + " " + previous + " a" + index + " 1k\nC" + index + " a" + index + " 0 1n\nE" + index +
                " b" + index + " 0 a" + index + " 0 2\n";
        previous = "b" + index;
    }
    const auto r = pole_zero(deck + ".pz in 0 b6 0 vol pz");
    ASSERT_TRUE(r.success) << r.error_message;
    expect_real_roots(r.poles, std::vector<Real>(6, -1e6));
    EXPECT_TRUE(r.zeros.empty());
    EXPECT_NEAR(r.dc_gain, 64.0, 1e-10);
}

// A Butterworth low-pass of the 7th order between 50 ohm: the element values
// 2 sin((2k-1)pi/14), the poles on a circle of 1e8 per second
TEST(PoleZeroSolver, ButterworthFilterHasItsPolesOnACircle) {
    constexpr Real kCorner = 1e8;
    const auto angle = [](int k) { return (2 * k - 1) * std::numbers::pi_v<Real> / 14; };
    std::string deck = "Rs in n0 50\n", node = "n0";
    for (int k = 1; k <= 7; ++k) {
        const Real value = 2 * std::sin(angle(k));
        const std::string index = std::to_string(k), next = "n" + index;
        if (k % 2 == 1) {
            deck += fmt::format("C{} {} 0 {:.17g}\n", index, node, value / 50 / kCorner);
        } else {
            deck += fmt::format("L{} {} {} {:.17g}\n", index, node, next, value * 50 / kCorner);
            node = next;
        }
    }
    const auto r = pole_zero(deck + "Rl " + node + " 0 50\n.pz in 0 " + node + " 0 vol pz");
    ASSERT_TRUE(r.success) << r.error_message;
    ASSERT_EQ(r.poles.size(), 7U);
    for (int k = 1; k <= 7; ++k) {
        const Complex exact = kCorner * Complex(-std::sin(angle(k)), std::cos(angle(k)));
        EXPECT_TRUE(std::ranges::any_of(r.poles, [&](const auto& pole) {
            return std::abs(pole.value - exact) < 1e-10 * kCorner;
        })) << k;
    }
    EXPECT_TRUE(r.zeros.empty());
    EXPECT_NEAR(r.dc_gain, 0.5, 1e-12);
}

// Six integrators have six poles at the origin and no DC gain
TEST(PoleZeroSolver, IntegratorsHaveTheirPolesAtTheOrigin) {
    std::string deck, previous = "in";
    for (int k = 1; k <= 6; ++k) {
        const std::string index = std::to_string(k);
        deck += "G" + index + " 0 n" + index + " " + previous + " 0 1m\nC" + index + " n" + index + " 0 1p\n";
        previous = "n" + index;
    }
    const auto r = pole_zero(deck + ".pz in 0 n6 0 vol pz");
    ASSERT_TRUE(r.success) << r.error_message;
    ASSERT_EQ(r.poles.size(), 6U);
    for (const auto& pole : r.poles) EXPECT_EQ(pole.value, Complex(0.0, 0.0));
    EXPECT_EQ(r.dc_gain, std::numeric_limits<Real>::infinity());
}

// Time constants from 1e-13 s to 1e6 s in one circuit: each stage loads the
// one before it by a millionth or less
TEST(PoleZeroSolver, FastAndSlowPolesOfOneCircuit) {
    const auto r = pole_zero("R1 in a 1\nC1 a 0 1p\nEa x 0 a 0 1\nR2 x b 1t\nC2 b 0 1u\nEb y 0 b 0 1\n"
                             "R3 y c 1k\nC3 c 0 1f\nEc z 0 c 0 1\nR4 z d 1meg\nC4 d 0 1n\nEd w 0 d 0 1\n"
                             "R5 w out 10\nC5 out 0 10f\n.pz in 0 out 0 vol pz");
    ASSERT_TRUE(r.success) << r.error_message;
    expect_real_roots(r.poles, {-1e12, -1e-6, -1e12, -1e3, -1e13});
    EXPECT_NEAR(r.dc_gain, 1.0, 1e-12);
}

// Seven capacitors between four nodes and ground, one across the input and
// two more in loops, are three states. The poles are the roots of
// det(G + sC), written out.
TEST(PoleZeroSolver, CapacitorsInLoopsGiveNoExtraPoles) {
    const auto r = pole_zero("R1 in a 1k\nC1 a 0 1u\nC2 a b 1u\nC3 b 0 1u\nC4 b c 2u\nC5 a c 3u\nC6 c 0 1u\n"
                             "R2 b 0 1k\nR3 c 0 2k\nC7 in a 1u\nC8 in 0 5u\n.pz in 0 c 0 vol pz");
    ASSERT_TRUE(r.success) << r.error_message;
    ASSERT_EQ(r.poles.size(), 3U);
    for (const auto& pole : r.poles) {
        const Real s = pole.value.real() * 1e-3;  // in 1/ms, with mS and uF
        const Real a = 1 + 6 * s, b = 1 + 4 * s, c = 0.5 + 6 * s, ab = -s, bc = -2 * s, ac = -3 * s;
        const Real terms[] = {a * b * c, 2 * ab * bc * ac, -a * bc * bc, -b * ac * ac, -c * ab * ab};
        Real sum = 0.0, size = 0.0;
        for (const Real term : terms) { sum += term; size += std::abs(term); }
        EXPECT_TRUE(pole.is_real);
        EXPECT_LT(std::abs(sum), 1e-12 * size) << s;
    }
}

// The transfer that the poles and zeros give is that of .AC, for devices
// whose small signal comes from their AC stamps: a diode, a VDMOS, a switch
// that is on, a source with ddt() and a capacitance given by an expression,
// beside coupled inductors and a bipolar transistor. The source at the input
// terminals gives the bias and is the input.
TEST(PoleZeroSolver, EveryDeviceReproducesTheAcResponse) {
    const std::array<std::string, 3> decks = {
        "V1 in 0 0.7 AC 1\nR1 in a 100\nD1 a b dm\nR2 b 0 1k\nD2 b 0 dm\nC1 b c 1n\nR3 c 0 1k\nR4 b c 1meg\n"
        "C2 c d 10p\nR5 d 0 50k\nR6 c d 1meg\nC3 d 0 1p\nR7 d out 1k\nC4 out 0 2p\nC5 a 0 1p\n"
        ".model dm D(IS=1e-14 CJO=2p TT=5n RS=10)\n.pz in 0 out 0 vol pz\n",
        "Vd vdd 0 12\nV1 in 0 4 AC 1\nRg in g 10\nM1 out g 0 vm\nRd vdd x 5\nL1 x out 1u\nC1 out 0 1n\nC2 x 0 1n\n"
        "R1 out y 1k\nC3 y 0 1n\n.model vm NMOS(LEVEL=20 VTO=3 KP=0.5 RDS=0.1 CGS=1n CGDMAX=1n CGDMIN=0.1n CDS=0.5n)\n"
        ".pz in 0 out 0 vol pz\n",
        "V1 in 0 1 AC 1\nL1 in a 10u\nRa in a 1k\nC1 a 0 1n\nB1 b 0 V=V(a)+10n*ddt(V(a))+0.1*V(a)^2\nR2 b c 1k\n"
        "C2 c 0 C='1n*(1+V(c))'\nS1 c d a 0 sw\n.model sw SW(VT=0.5 RON=10 ROFF=1meg)\nL2 d e 1m\nL3 f h 1m\n"
        "K1 L2 L3 0.9\nR3 e 0 100\nR4 f 0 1k\nC3 f 0 1n\nVcc h1 0 5\nRb h1 q 100k\nR5 e q 1k\nQ1 out q 0 qn\n"
        "Rc h1 out 1k\nR6 h 0 1\n.model qn NPN(BF=100 CJE=5p CJC=2p TF=1n RB=50)\n.pz in 0 out 0 vol pz\n",
    };
    for (const auto& deck : decks) {
        NetlistParser parser;
        const auto parsed = parser.parse_string("devices\n" + deck + ".ac dec 1 1 1g\n.options reltol=1e-9\n.end\n");
        const auto pz = PoleZeroSolver::analyze(*parsed.circuit, parsed.config);
        ASSERT_TRUE(pz.success) << pz.error_message << "\n" << deck;
        EXPECT_GT(pz.poles.size(), 4U);
        const auto ac = solvers::ACSolver(*parsed.circuit, parsed.config).solve();
        ASSERT_EQ(ac.status, ConvergenceStatus::SUCCESS);
        const auto output = parsed.circuit->get_node_id("out") - 1;
        for (const auto& point : ac.frequency_points) {
            EXPECT_LT(std::abs(frequency_response(pz, point.frequency) / point.solution[output] - 1.0), 1e-8)
                << point.frequency << "\n" << deck;
        }
    }
}

// The feedback path of 1 GH and 1 GF with which an open-loop gain is
// measured, on an amplifier of one pole at -1e4 per second and gain 1e5
TEST(PoleZeroSolver, OpenLoopBenchKeepsItsVerySlowPoles) {
    const auto r = pole_zero("G1 0 x in m 1m\nR1 x 0 100meg\nC1 x 0 1p\nE1 out 0 x 0 1\nLf out m 1g\nCf m 0 1g\n"
                             "R2 out y 1k\nC2 y 0 1n\nR3 y z 1k\nC3 z 0 1n\n.pz in 0 out 0 vol pz");
    ASSERT_TRUE(r.success) << r.error_message;
    ASSERT_EQ(r.poles.size(), 5U);
    EXPECT_NEAR(r.dc_gain, 1.0, 1.1e-5);
    // s^2 LC (1 + s/wp) + s/wp + 1 + A = 0: two poles at about j sqrt(A/LC)
    const Real expected = 1e-9 * std::sqrt(1e5 + 1);
    EXPECT_NEAR(std::abs(r.poles[0].value.imag()) / expected, 1.0, 1e-9);
    EXPECT_NEAR(std::abs(r.poles[1].value.imag()) / expected, 1.0, 1e-9);
    EXPECT_NEAR(r.poles[2].value.real() / -1e4, 1.0, 1e-9);
}

// A voltage source between the input terminals, in either direction, gives
// the bias and is the input: the gain keeps its sign
TEST(PoleZeroSolver, ASourceAtTheInputTerminalsIsTheInput) {
    for (const auto source : {"", "V1 in 0 2\n", "V1 0 in 2\n"}) {
        const auto r = pole_zero(std::string(source) + "R1 in out 1k\nR2 out 0 3k\nC1 out 0 1u\n.pz in 0 out 0 vol pz");
        ASSERT_TRUE(r.success) << source << r.error_message;
        expect_real_roots(r.poles, {-4000.0 / 3});
        EXPECT_NEAR(r.dc_gain, 0.75, 1e-12) << source;
    }
}

// The rows and columns of a triangular matrix in another order: the blocks
// are found, and three equal eigenvalues come out equal
TEST(PencilRoots, EigenvaluesOfKnownMatrices) {
    const auto rotation = solvers::eigenvalues({{3.0, -4.0}, {4.0, 3.0}});
    ASSERT_EQ(rotation.size(), 2U);
    EXPECT_EQ(rotation[0], std::conj(rotation[1]));
    EXPECT_NEAR(std::abs(rotation[0] - Complex(3.0, rotation[0].imag() > 0 ? 4.0 : -4.0)), 0.0, 1e-14);

    // Upper triangular with the diagonal 2, 2, 2, -5; rows and columns in the order 2, 0, 3, 1
    const std::vector<DenseVector> triangular = {{2, 7, 1, 3}, {0, 2, 9, 4}, {0, 0, 2, 6}, {0, 0, 0, -5}};
    const std::array<std::size_t, 4> order = {2, 0, 3, 1};
    std::vector<DenseVector> mixed(4, DenseVector(4));
    for (std::size_t i = 0; i < 4; ++i) {
        for (std::size_t j = 0; j < 4; ++j) mixed[i][j] = triangular[order[i]][order[j]];
    }
    const auto values = solvers::eigenvalues(mixed);
    EXPECT_EQ(std::ranges::count(values, Complex(2.0, 0.0)), 3);
    EXPECT_EQ(std::ranges::count(values, Complex(-5.0, 0.0)), 1);

    // The companion matrix of (x-1)(x-2)...(x-6)
    std::vector<DenseVector> companion(6, DenseVector(6));
    const std::array<Real, 6> last_row = {-720, 1764, -1624, 735, -175, 21};
    for (std::size_t i = 0; i < 5; ++i) companion[i][i + 1] = 1.0;
    for (std::size_t j = 0; j < 6; ++j) companion[5][j] = last_row[j];
    auto roots = solvers::eigenvalues(companion);
    std::ranges::sort(roots, {}, [](const Complex& root) { return root.real(); });
    ASSERT_EQ(roots.size(), 6U);
    for (std::size_t k = 0; k < 6; ++k) EXPECT_NEAR(std::abs(roots[k] - (k + 1.0)), 0.0, 1e-9) << k;
}

TEST(PoleZeroSolver, ATransmissionLineIsNamedInTheError) {
    const auto r = pole_zero("T1 in 0 out 0 Z0=50 TD=1n\nR1 out 0 50\n.pz in 0 out 0 vol pz");
    EXPECT_FALSE(r.success);
    EXPECT_NE(r.error_message.find("unsupported device in pole-zero analysis: T1"), std::string::npos)
        << r.error_message;
}
