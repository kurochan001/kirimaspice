// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// tests/unit/test_sparam.cpp
// S-parameter Analysis Tests

#include <gtest/gtest.h>
#include "gtest_output.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/solvers/sparam_solver.hpp"
#include "kirimaspice/output/touchstone_writer.hpp"
#include <fstream>
#include <iterator>
#include <sstream>
#include <cmath>
#include <complex>
#include <numbers>
#include <string>

using namespace kirimaspice;
using namespace kirimaspice::parser;
using namespace kirimaspice::circuit;
using namespace kirimaspice::solvers;
using namespace kirimaspice::output;

namespace {

using Matrix = std::vector<std::vector<Complex>>;

// The S-parameters of a two-port with the chain matrix [a b; c d] between
// ports of the reference impedances z1 and z2
Matrix from_chain(Complex a, Complex b, Complex c, Complex d, Real z1 = 50.0, Real z2 = 50.0) {
    const Complex sum = a * z2 + b + c * z1 * z2 + d * z1;
    return {{(a * z2 + b - c * z1 * z2 - d * z1) / sum, 2.0 * std::sqrt(z1 * z2) * (a * d - b * c) / sum},
            {2.0 * std::sqrt(z1 * z2) / sum, (-a * z2 + b - c * z1 * z2 + d * z1) / sum}};
}

void expect_matrix(const Matrix& s, const Matrix& expected, Real tolerance = 1e-9) {
    ASSERT_EQ(s.size(), expected.size());
    for (std::size_t i = 0; i < expected.size(); ++i) {
        ASSERT_EQ(s[i].size(), expected[i].size());
        for (std::size_t j = 0; j < expected[i].size(); ++j) {
            EXPECT_LT(std::abs(s[i][j] - expected[i][j]), tolerance)
                << "S" << i + 1 << j + 1 << " = " << s[i][j] << ", not " << expected[i][j];
        }
    }
}

// The numbers of each data line of a Touchstone file, after its option line
std::vector<std::vector<Real>> touchstone_data(const std::string& filename, std::string& option_line) {
    std::ifstream file(filename);
    std::vector<std::vector<Real>> lines;
    for (std::string line; std::getline(file, line);) {
        if (line.starts_with('#')) option_line = line;
        if (line.empty() || line[0] == '!' || line[0] == '#') continue;
        std::istringstream words(line);
        lines.emplace_back(std::istream_iterator<Real>(words), std::istream_iterator<Real>());
    }
    return lines;
}

}  // namespace

// ============================================================================
// 5.1 Parser Tests (4 tests)
// ============================================================================

TEST(PortParsing, BasicSyntax) {
    std::string netlist = R"(* S-parameter port parsing test
.PORT 1 in 0 Z=50
.PORT 2 out 0 Z=75
.END
)";

    NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_EQ(result.config.sparam.ports.size(), 2);

    EXPECT_EQ(result.config.sparam.ports[0].port_number, 1);
    EXPECT_EQ(result.config.sparam.ports[0].node_positive, "in");
    EXPECT_EQ(result.config.sparam.ports[0].node_negative, "0");
    EXPECT_DOUBLE_EQ(result.config.sparam.ports[0].impedance, 50.0);

    EXPECT_EQ(result.config.sparam.ports[1].port_number, 2);
    EXPECT_EQ(result.config.sparam.ports[1].node_positive, "out");
    EXPECT_EQ(result.config.sparam.ports[1].node_negative, "0");
    EXPECT_DOUBLE_EQ(result.config.sparam.ports[1].impedance, 75.0);
}

TEST(PortParsing, DefaultImpedance) {
    std::string netlist = R"(* Default impedance test
.PORT 1 in 0
.END
)";

    NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_EQ(result.config.sparam.ports.size(), 1);
    EXPECT_DOUBLE_EQ(result.config.sparam.ports[0].impedance, 50.0);  // Default 50Ω
}

TEST(PortParsing, UnitSuffix) {
    std::string netlist = R"(* Unit suffix test
.PORT 1 in 0 Z=50k
.PORT 2 out 0 Z=75MEG
.END
)";

    NetlistParser parser;
    auto result = parser.parse_string(netlist);

    ASSERT_EQ(result.config.sparam.ports.size(), 2);
    EXPECT_DOUBLE_EQ(result.config.sparam.ports[0].impedance, 50000.0);  // 50k
    EXPECT_DOUBLE_EQ(result.config.sparam.ports[1].impedance, 75e6);     // 75MEG
}

TEST(PortParsing, ErrorHandling) {
    // Test 1: Port number = 0 (invalid)
    {
        std::string netlist = "* Error test\n.PORT 0 in 0 Z=50\n.END\n";
        NetlistParser parser;
        EXPECT_THROW(parser.parse_string(netlist), ParseError);
    }

    // Test 2: Negative impedance
    {
        std::string netlist = "* Error test\n.PORT 1 in 0 Z=-50\n.END\n";
        NetlistParser parser;
        EXPECT_THROW(parser.parse_string(netlist), ParseError);
    }

    // Test 3: Insufficient arguments
    {
        std::string netlist = "* Error test\n.PORT 1\n.END\n";
        NetlistParser parser;
        EXPECT_THROW(parser.parse_string(netlist), ParseError);
    }
}

// ============================================================================
// 5.2 S-parameter Calculation Tests (4 tests)
// ============================================================================

TEST(SParam, TwoPortResistorNetwork) {
    // 100 ohm in series between ports of 50 ohm: S11 = S22 = S21 = S12 =
    // 100 / 200

    std::string netlist = R"(* 2-port resistor network test
R1 in mid 50
R2 mid out 50
.PORT 1 in 0 Z=50
.PORT 2 out 0 Z=50
.END
)";

    NetlistParser parser;
    auto result = parser.parse_string(netlist);
    result.config.sparam.enabled = true;
    result.config.sparam.start_freq = 1e9;  // 1 GHz
    result.config.sparam.stop_freq = 1e9;
    result.config.sparam.num_points = 1;
    result.config.sparam.sweep_type = "LIN";

    SParameterSolver solver(*result.circuit, result.config);
    SParameterResult sparam_result = solver.solve();

    ASSERT_TRUE(sparam_result.success);
    ASSERT_EQ(sparam_result.frequency_points.size(), 1);

    expect_matrix(sparam_result.frequency_points[0].S_matrix, {{0.5, 0.5}, {0.5, 0.5}});
}

TEST(SParam, ImpedanceMatching) {
    // 50 ohm in series between ports of 50 ohm: port 1 sees 100 ohm, so
    // S11 = (100 - 50) / (100 + 50) = 1/3, and S21 = 100 / 150 = 2/3

    std::string netlist = R"(* Impedance matching test
R1 in out 50
.PORT 1 in 0 Z=50
.PORT 2 out 0 Z=50
.END
)";

    NetlistParser parser;
    auto result = parser.parse_string(netlist);
    result.config.sparam.enabled = true;
    result.config.sparam.start_freq = 1e9;
    result.config.sparam.stop_freq = 1e9;
    result.config.sparam.num_points = 1;

    SParameterSolver solver(*result.circuit, result.config);
    SParameterResult sparam_result = solver.solve();

    ASSERT_TRUE(sparam_result.success);
    expect_matrix(sparam_result.frequency_points[0].S_matrix,
                  {{1.0 / 3.0, 2.0 / 3.0}, {2.0 / 3.0, 1.0 / 3.0}});
}

TEST(SParam, FrequencySweep) {
    // RC low-pass filter: the chain matrix [1 + Z Y, Z; Y, 1] with Z = 50 ohm
    // and Y = jwC

    std::string netlist = R"(* RC low-pass filter test
R1 in out 50
C1 out 0 1e-12
.PORT 1 in 0 Z=50
.PORT 2 out 0 Z=50
.END
)";

    NetlistParser parser;
    auto result = parser.parse_string(netlist);
    result.config.sparam.enabled = true;
    result.config.sparam.start_freq = 1e9;   // 1 GHz
    result.config.sparam.stop_freq = 10e9;   // 10 GHz
    result.config.sparam.num_points = 5;
    result.config.sparam.sweep_type = "DEC";

    SParameterSolver solver(*result.circuit, result.config);
    SParameterResult sparam_result = solver.solve();

    ASSERT_TRUE(sparam_result.success);
    ASSERT_EQ(sparam_result.frequency_points.size(), 6);  // five per decade

    for (std::size_t i = 0; i < sparam_result.frequency_points.size(); ++i) {
        const auto& point = sparam_result.frequency_points[i];
        EXPECT_NEAR(point.frequency, 1e9 * std::pow(10.0, i / 5.0), 1.0);
        const Complex y(0.0, 2.0 * std::numbers::pi * point.frequency * 1e-12);
        expect_matrix(point.S_matrix, from_chain(1.0 + 50.0 * y, 50.0, y, 1.0));
    }
}

TEST(SParam, TransmissionLinePhaseDelay) {
    // Lossless T-line between two 50Ω ports
    // S21 = S12 = e^{-jωTD}, and S11 = S22 = 0.

    constexpr Real td = 1e-9;        // 1 ns delay
    constexpr Real freq = 100e6;     // 100 MHz
    constexpr Real omega = 2.0 * M_PI * freq;

    std::string netlist = R"(* Lossless transmission line S-parameter test
T1 in 0 out 0 Z0=50 TD=1e-9
.PORT 1 in 0 Z=50
.PORT 2 out 0 Z=50
.AC LIN 1 100Meg 100Meg
.END
)";

    NetlistParser parser;
    auto result = parser.parse_string(netlist);
    result.config.sparam.enabled = true;
    result.config.sparam.start_freq = freq;
    result.config.sparam.stop_freq = freq;
    result.config.sparam.num_points = 1;
    result.config.sparam.sweep_type = "LIN";

    SParameterSolver solver(*result.circuit, result.config);
    SParameterResult sparam_result = solver.solve();

    ASSERT_TRUE(sparam_result.success);
    ASSERT_EQ(sparam_result.frequency_points.size(), 1);
    const Complex through = std::polar(1.0, -omega * td);
    expect_matrix(sparam_result.frequency_points[0].S_matrix, {{0.0, through}, {through, 0.0}});
}

TEST(SParam, TransmissionLineNearPoleStability) {
    // Frequencies where θ = ω·TD ≈ nπ (n = 1, 2, 4) — sin(θ) → 0.
    // cot θ and csc θ have a pole there; S21 = e^{-jθ} and S11 = 0 have none.

    constexpr Real td = 1e-9;  // 1 ns
    const Real f_start = 0.5e9;   // θ = π
    const Real f_stop  = 2.5e9;   // θ = 5π

    std::string netlist = R"(* Lossless T-line stability near sin(theta)=0
T1 in 0 out 0 Z0=50 TD=1e-9
.PORT 1 in 0 Z=50
.PORT 2 out 0 Z=50
.AC LIN 5 500Meg 2.5Gig
.END
)";

    NetlistParser parser;
    auto result = parser.parse_string(netlist);
    result.config.sparam.enabled = true;
    result.config.sparam.start_freq = f_start;
    result.config.sparam.stop_freq = f_stop;
    result.config.sparam.num_points = 5;   // 0.5, 1.0, 1.5, 2.0, 2.5 GHz
    result.config.sparam.sweep_type = "LIN";

    SParameterSolver solver(*result.circuit, result.config);
    SParameterResult sparam_result = solver.solve();

    ASSERT_TRUE(sparam_result.success);
    ASSERT_EQ(sparam_result.frequency_points.size(), 5);

    for (const auto& fp : sparam_result.frequency_points) {
        SCOPED_TRACE(fp.frequency);
        const Complex through = std::polar(1.0, -2.0 * std::numbers::pi * fp.frequency * td);
        expect_matrix(fp.S_matrix, {{0.0, through}, {through, 0.0}});
    }
}

TEST(SParam, LossyTLine_Attenuation) {
    // Simple lossy line: add series resistance so |S21| < 1 and decreases with frequency.
std::string netlist = R"(* Lossy O-line attenuation test
O1 in 0 out 0 R=200 L=1e-6 C=1e-12 G=1e-3 TD=5e-9
.PORT 1 in 0 Z=50
.PORT 2 out 0 Z=50
.AC DEC 3 10Meg 1Gig
.END
)";

    NetlistParser parser;
    auto result = parser.parse_string(netlist);
    result.config.sparam.enabled = true;
    result.config.sparam.start_freq = 10e6;
    result.config.sparam.stop_freq = 1e9;
    result.config.sparam.num_points = 3;  // per decade; DEC will expand
    result.config.sparam.sweep_type = "DEC";

    SParameterSolver solver(*result.circuit, result.config);
    auto sparam = solver.solve();
    ASSERT_TRUE(sparam.success);
    ASSERT_GE(sparam.frequency_points.size(), 3);

    // The telegrapher's two-port: the length is TD / sqrt(L C) = 5, and with
    // g = sqrt((R + jwL)(G + jwC)), Zc = sqrt((R + jwL) / (G + jwC)) and
    // z = Zc / 50 ohm, D = 2 cosh(5 g) + (z + 1/z) sinh(5 g):
    //   S21 = S12 = 2 / D, S11 = S22 = (z - 1/z) sinh(5 g) / D
    for (const auto& point : sparam.frequency_points) {
        const std::complex<Real> jw(0.0, 2.0 * std::numbers::pi * point.frequency);
        const auto series = 200.0 + jw * 1e-6, shunt = 1e-3 + jw * 1e-12;
        const auto gl = 5.0 * std::sqrt(series * shunt);
        const auto z = std::sqrt(series / shunt) / 50.0;
        const auto d = 2.0 * std::cosh(gl) + (z + 1.0 / z) * std::sinh(gl);
        const auto s21 = 2.0 / d, s11 = (z - 1.0 / z) * std::sinh(gl) / d;
        EXPECT_LT(std::abs(point.S_matrix[1][0] - s21), 1e-6 * std::abs(s21)) << point.frequency;
        EXPECT_LT(std::abs(point.S_matrix[0][1] - s21), 1e-6 * std::abs(s21)) << point.frequency;
        EXPECT_LT(std::abs(point.S_matrix[0][0] - s11), 1e-9) << point.frequency;
        EXPECT_LT(std::abs(point.S_matrix[1][1] - s11), 1e-9) << point.frequency;
    }
}

TEST(SParam, LossyTLine_MatchedSmallLoss) {
    // L and C give Zc = sqrt(L/C) = 50 Ohm, matched to the ports but for the
    // loss, and TD a length of TD / sqrt(L C) = 0.2 m. The telegrapher's
    // two-port has the chain matrix [cosh gl, Zc sinh gl; sinh gl / Zc,
    // cosh gl]; |S11| = 9.3e-4 and |S21| = 0.999 at 100 MHz
    std::string netlist = R"(* Lossy O-line matched small loss
O1 in 0 out 0 R=0.5 L=250e-9 C=100e-12 G=0 TD=1e-9
.PORT 1 in 0 Z=50
.PORT 2 out 0 Z=50
.AC LIN 1 100Meg 100Meg
.END
)";

    NetlistParser parser;
    auto result = parser.parse_string(netlist);
    result.config.sparam.enabled = true;
    result.config.sparam.start_freq = 100e6;
    result.config.sparam.stop_freq = 100e6;
    result.config.sparam.num_points = 1;
    result.config.sparam.sweep_type = "LIN";

    SParameterSolver solver(*result.circuit, result.config);
    auto sparam = solver.solve();
    ASSERT_TRUE(sparam.success);
    const Complex jw(0.0, 2.0 * std::numbers::pi * 100e6);
    const Complex series = 0.5 + jw * 250e-9, shunt = jw * 100e-12;
    const Complex gl = 0.2 * std::sqrt(series * shunt), zc = std::sqrt(series / shunt);
    expect_matrix(sparam.frequency_points[0].S_matrix,
                  from_chain(std::cosh(gl), zc * std::sinh(gl), std::sinh(gl) / zc, std::cosh(gl)));
}

TEST(SParam, DifferentImpedances) {
    // 60 ohm in series between a port of 50 ohm and one of 75 ohm:
    // S11 = (60 + 75 - 50) / 185, S22 = (60 + 50 - 75) / 185 and
    // S21 = S12 = 2 sqrt(50 75) / 185

    std::string netlist = R"(* Mixed impedance test
R1 in out 60
.PORT 1 in 0 Z=50
.PORT 2 out 0 Z=75
.END
)";

    NetlistParser parser;
    auto result = parser.parse_string(netlist);
    result.config.sparam.enabled = true;
    result.config.sparam.start_freq = 1e9;
    result.config.sparam.stop_freq = 1e9;
    result.config.sparam.num_points = 1;

    SParameterSolver solver(*result.circuit, result.config);
    SParameterResult sparam_result = solver.solve();

    ASSERT_TRUE(sparam_result.success);
    const Real through = 2.0 * std::sqrt(50.0 * 75.0) / 185.0;
    expect_matrix(sparam_result.frequency_points[0].S_matrix,
                  {{85.0 / 185.0, through}, {through, 35.0 / 185.0}});
}

// ============================================================================
// 5.3 Touchstone Output Tests (2 tests)
// ============================================================================

TEST(Touchstone, TwoPort_MA_Format) {
    // Create simple S-parameter result
    SParameterResult result;
    result.success = true;

    PortDefinition port1, port2;
    port1.port_number = 1;
    port1.node_positive = "in";
    port1.node_negative = "0";
    port1.impedance = 50.0;

    port2.port_number = 2;
    port2.node_positive = "out";
    port2.node_negative = "0";
    port2.impedance = 50.0;

    result.ports = {port1, port2};

    // Add frequency point
    SParameterPoint point;
    point.frequency = 1e9;  // 1 GHz
    point.S_matrix.resize(2, std::vector<Complex>(2));
    point.S_matrix[0][0] = std::polar(0.1, 0.0);                       // S11
    point.S_matrix[0][1] = std::polar(0.2, std::numbers::pi / 6);      // S12
    point.S_matrix[1][0] = std::polar(0.8, -std::numbers::pi / 2);     // S21
    point.S_matrix[1][1] = std::polar(0.4, 3 * std::numbers::pi / 4);  // S22

    result.frequency_points.push_back(point);

    // Write Touchstone file
    std::string filename = kirimaspice::test::test_output_path("test_2port.s2p").string();
    bool success = TouchstoneWriter::write(filename, result, TouchstoneWriter::Format::MA);
    ASSERT_TRUE(success);

    // Touchstone 1.1: magnitude and angle in degrees, S21 before S12 in a
    // file of two ports
    std::string option;
    const auto lines = touchstone_data(filename, option);
    EXPECT_EQ(option, "# Hz S MA R 50");
    ASSERT_EQ(lines.size(), 1u);
    const std::vector<Real> expected = {1e9, 0.1, 0.0, 0.8, -90.0, 0.2, 30.0, 0.4, 135.0};
    ASSERT_EQ(lines[0].size(), expected.size());
    for (std::size_t k = 0; k < expected.size(); ++k) {
        EXPECT_NEAR(lines[0][k], expected[k], 1e-6 * std::abs(expected[k])) << k;
    }
}

TEST(Touchstone, FourPort_DB_Format) {
    // Create 4-port S-parameter result
    SParameterResult result;
    result.success = true;

    for (int i = 1; i <= 4; ++i) {
        PortDefinition port;
        port.port_number = i;
        port.node_positive = "n" + std::to_string(i);
        port.node_negative = "0";
        port.impedance = 50.0;
        result.ports.push_back(port);
    }

    // Add frequency point
    SParameterPoint point;
    point.frequency = 2e9;  // 2 GHz
    point.S_matrix.resize(4, std::vector<Complex>(4));

    // Each entry has a magnitude and an angle of its own
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) {
            point.S_matrix[i][j] = std::polar(std::pow(10.0, -(4 * i + j + 1) / 20.0),
                                              (10.0 * i + j) * std::numbers::pi / 180.0);
        }
    }

    result.frequency_points.push_back(point);

    // Write Touchstone file in DB format
    std::string filename = kirimaspice::test::test_output_path("test_4port.s4p").string();
    bool success = TouchstoneWriter::write(filename, result, TouchstoneWriter::Format::DB);
    ASSERT_TRUE(success);

    // Touchstone 1.1: the matrix row by row, each row on a line of its own,
    // the frequency before the first; decibels and degrees
    std::string option;
    const auto lines = touchstone_data(filename, option);
    EXPECT_EQ(option, "# Hz S DB R 50");
    ASSERT_EQ(lines.size(), 4u);
    EXPECT_EQ(lines[0].at(0), 2e9);
    for (int i = 0; i < 4; ++i) {
        const std::size_t first = i == 0 ? 1 : 0;
        ASSERT_EQ(lines[i].size(), first + 8);
        for (int j = 0; j < 4; ++j) {
            EXPECT_NEAR(lines[i][first + 2 * j], -(4 * i + j + 1), 1e-5) << i << j;
            EXPECT_NEAR(lines[i][first + 2 * j + 1], 10 * i + j, 1e-5) << i << j;
        }
    }
}

// ============================================================================
// 5.4 Integration Tests (2 tests)
// ============================================================================

TEST(SParam_Integration, SimpleCircuit) {
    // End-to-end test: Parse → Solve → Output

    std::string netlist = R"(* Simple integration test
R1 in mid 25
R2 mid out 25
.PORT 1 in 0 Z=50
.PORT 2 out 0 Z=50
.END
)";

    NetlistParser parser;
    auto result = parser.parse_string(netlist);
    result.config.sparam.enabled = true;
    result.config.sparam.start_freq = 1e9;
    result.config.sparam.stop_freq = 2e9;
    result.config.sparam.num_points = 2;
    result.config.sparam.sweep_type = "LIN";

    SParameterSolver solver(*result.circuit, result.config);
    SParameterResult sparam_result = solver.solve();

    ASSERT_TRUE(sparam_result.success);
    ASSERT_EQ(sparam_result.frequency_points.size(), 2);

    // Write Touchstone file
    std::string filename = kirimaspice::test::test_output_path("integration_test.s2p").string();
    bool write_success = TouchstoneWriter::write(filename, sparam_result);
    ASSERT_TRUE(write_success);

    // 50 ohm in series: S11 = S22 = 1/3 and S21 = S12 = 2/3, all of angle 0
    std::string option;
    const auto lines = touchstone_data(filename, option);
    EXPECT_EQ(option, "# Hz S MA R 50");
    ASSERT_EQ(lines.size(), 2u);
    for (int k = 0; k < 2; ++k) {
        const std::vector<Real> expected = {(k + 1) * 1e9, 1.0 / 3, 0, 2.0 / 3, 0, 2.0 / 3, 0, 1.0 / 3, 0};
        ASSERT_EQ(lines[k].size(), expected.size());
        for (std::size_t n = 0; n < expected.size(); ++n) {
            EXPECT_NEAR(lines[k][n], expected[n], 1e-6 * std::max(1.0, expected[n])) << n;
        }
    }
}

TEST(SParam_Integration, ComplexCircuit) {
    // RLC filter with 2 ports

    std::string netlist = R"(* RLC filter integration test
R1 in n1 50
L1 n1 n2 1e-9
C1 n2 0 1e-12
R2 n2 out 50
.PORT 1 in 0 Z=50
.PORT 2 out 0 Z=50
.END
)";

    NetlistParser parser;
    auto result = parser.parse_string(netlist);
    result.config.sparam.enabled = true;
    result.config.sparam.start_freq = 1e8;   // 100 MHz
    result.config.sparam.stop_freq = 10e9;   // 10 GHz
    result.config.sparam.num_points = 10;
    result.config.sparam.sweep_type = "DEC";

    SParameterSolver solver(*result.circuit, result.config);
    SParameterResult sparam_result = solver.solve();

    ASSERT_TRUE(sparam_result.success);
    ASSERT_EQ(sparam_result.frequency_points.size(), 21);  // ten per decade

    // The chain matrix of Z1 = 50 ohm + jwL in series, Y = jwC to ground and
    // Z2 = 50 ohm in series
    for (const auto& point : sparam_result.frequency_points) {
        SCOPED_TRACE(point.frequency);
        const Complex jw(0.0, 2.0 * std::numbers::pi * point.frequency);
        const Complex z1 = 50.0 + jw * 1e-9, y = jw * 1e-12, z2 = 50.0;
        expect_matrix(point.S_matrix, from_chain(1.0 + z1 * y, z1 + z2 + z1 * y * z2, y, 1.0 + y * z2));
    }
}

TEST(SParam, SourcesOfTheCircuitAreNotExcitations) {
    // A voltage source has a branch current in the AC system, which the
    // S-parameter system now holds; its AC value is not an excitation, so
    // the source is a short: the port sees 150 ohm, and S11 = (150 - 50) /
    // (150 + 50) = 0.5 (analytic)
    std::string netlist = R"(* Port into a resistor and a voltage source
R1 in b 150
V1 b 0 DC 1 AC 1
.PORT 1 in 0 Z=50
.END
)";
    NetlistParser parser;
    auto result = parser.parse_string(netlist);
    result.config.sparam.enabled = true;
    result.config.sparam.start_freq = 1e6;
    result.config.sparam.stop_freq = 1e6;
    result.config.sparam.num_points = 1;
    result.config.sparam.sweep_type = "LIN";

    SParameterSolver solver(*result.circuit, result.config);
    SParameterResult sparam_result = solver.solve();
    ASSERT_TRUE(sparam_result.success);
    ASSERT_EQ(sparam_result.frequency_points.size(), 1u);
    const Complex s11 = sparam_result.frequency_points[0].S_matrix.at(0).at(0);
    EXPECT_NEAR(s11.real(), 0.5, 1e-9);
    EXPECT_NEAR(s11.imag(), 0.0, 1e-9);
}
