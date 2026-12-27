// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// tests/unit/test_jfet_level2.cpp
// The JFET of an NJF or PJF card with LEVEL=2, the model of Parker and
// Skellern (IEEE Trans. MTT 45, 1997, 1563-1571). The expected values follow
// from its equations, written out for cards where they are short. Those named
// so are of ngspice-47 (run 2026-12-27 with reltol=1e-10 abstol=1e-18
// vntol=1e-12).

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "kirimaspice/devices/jfet_level2.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/ac_solver.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/solvers/distortion_solver.hpp"
#include "kirimaspice/solvers/noise_solver.hpp"
#include "kirimaspice/solvers/pole_zero_solver.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"

using namespace kirimaspice;

namespace {

parser::NetlistParseResult parse(const std::string& body, Real celsius = 27.0) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string("t\n" + body + "\n.options reltol=1e-9 abstol=1e-18 vntol=1e-12\n.end\n");
    parsed.circuit->expand_all_subcircuits();
    parsed.config.temperature = celsius + 273.15;
    return parsed;
}

std::string error_of(const std::string& body) {
    try {
        parse(body);
    } catch (const std::exception& e) {
        return e.what();
    }
    return "";
}

std::size_t place(const circuit::CircuitGraph& circuit, const std::string& unknown) {
    if (unknown.starts_with("I(")) {
        return circuit.num_nodes() - 1 + *circuit.current_branch(unknown.substr(2, unknown.size() - 3));
    }
    return circuit.get_node_id(unknown) - 1;
}

struct Currents {
    Real drain = 0.0, gate = 0.0;
};

/// The currents into the terminals between the sources VD and VG
Currents currents(const std::string& card, const std::string& vg, const std::string& vd, const std::string& area = "",
                  Real celsius = 27.0) {
    auto parsed = parse("VD d 0 " + vd + "\nVG g 0 " + vg + "\nJ1 d g 0 jm " + area + "\n.model jm " + card, celsius);
    DenseVector x;
    SolverStats stats;
    EXPECT_EQ(solvers::DCSolver(*parsed.circuit, parsed.config).solve(x, stats), ConvergenceStatus::SUCCESS) << card;
    return {-x.at(place(*parsed.circuit, "I(VD)")), -x.at(place(*parsed.circuit, "I(VG)"))};
}

void expect_close(Real value, Real expected, Real relative, Real absolute = 0.0) {
    EXPECT_NEAR(value, expected, relative * std::abs(expected) + absolute);
}

/// The solution of an AC analysis at one frequency
struct SmallSignal {
    parser::NetlistParseResult parsed;
    ComplexDenseVector x;
    SmallSignal(const std::string& body, const std::string& frequency)
        : parsed(parse(body + "\n.ac lin 1 " + frequency + " " + frequency)) {
        const auto result = solvers::ACSolver(*parsed.circuit, parsed.config).solve();
        EXPECT_EQ(result.status, ConvergenceStatus::SUCCESS);
        x = result.frequency_points.front().solution;
    }
    Complex operator[](const std::string& unknown) const { return x.at(place(*parsed.circuit, unknown)); }
};

void expect_close(Complex value, Complex expected, Real relative) {
    EXPECT_LE(std::abs(value - expected), relative * std::abs(expected)) << value << " instead of " << expected;
}

/// The accepted points of a transient
class Waves {
public:
    Waves(const std::string& body, Real stop, Real step, IntegrationMethod method = IntegrationMethod::TRAPEZOIDAL)
        : parsed_(parse(".tran 1n 1u\n" + body)) {
        parsed_.config.transient.method = method;
        result_ = solvers::TransientSolver(*parsed_.circuit, parsed_.config).solve(0.0, stop, step);
        EXPECT_EQ(result_.status, ConvergenceStatus::SUCCESS);
    }
    std::size_t size() const { return result_.timepoints.size(); }
    Real time(std::size_t k) const { return result_.timepoints.at(k).time; }
    Real voltage(std::size_t k, const std::string& node) const {
        return result_.timepoints.at(k).node_voltages.at(place(*parsed_.circuit, node));
    }
    Real current(std::size_t k, const std::string& source) const {
        return result_.timepoints.at(k).branch_currents.at(*parsed_.circuit->current_branch(source));
    }
    /// The first point at or after a time
    std::size_t at(Real time) const {
        std::size_t k = 0;
        while (k + 1 < size() && this->time(k) < time * (1 - 1e-9)) ++k;
        return k;
    }

private:
    parser::NetlistParseResult parsed_;
    solvers::TransientResult result_;
};

// With P = Q = 2, no rounding at the knee and a velocity that does not
// saturate the channel is a square law: BETA (V^2 - (V - min(VDS, V))^2)
const std::string kSquareLaw = "LEVEL=2 VTO=-2 BETA=1m Z=0 XI=1e12 ";
constexpr Real kBeta = 1e-3, kVto = -2.0;

const std::string kFull =
    "LEVEL=2 VTO=-2 BETA=2m VBI=0.8 P=2.3 Q=1.8 LAMBDA=0.02 XI=1.5 MXI=0.2 Z=0.6 VST=0.08 MVST=0.05 LFGAM=0.05 "
    "LFG1=0.01 LFG2=0.005 DELTA=2 IS=1e-15 N=1.1 IBD=1e-10 VBD=2";

// All slow effects, the capacitances and the noise
const std::string kSlow =
    "LEVEL=2 VTO=-2 BETA=2m VBI=0.8 P=2.3 Q=1.8 XI=1.5 MXI=0.2 Z=0.6 LFGAM=0.05 LFG1=0.01 LFG2=0.005 HFGAM=0.02 "
    "HFG1=0.004 HFG2=0.002 HFETA=0.06 HFE1=0.003 HFE2=0.002 TAUG=1u DELTA=2 TAUD=20u CGS=2p CGD=0.8p CDS=0.3p FC=0.6 "
    "XC=0.2 ACGAM=0.03 KF=1e-14 AF=1.3";

}  // namespace

// The current of the drain within 1e-7, and that of the gate within 1e-5: the
// exponential of a junction shows the last digits of k/q, for which ngspice
// has values from before 2019
TEST(JfetLevel2, OperatingPointOfNgspice) {
    const std::string channel = "LEVEL=2 VTO=-3 BETA=0.5m Q=1.8 LFGAM=0.05";
    const struct {
        Real celsius;
        std::string card, vg, vd, area;
        Real drain, gate;
    } references[] = {
        {27, channel, "-1", "5", "1", 0.002227104772, -7.02e-12},
        {27, kFull, "0", "5", "1", 0.006908890774, -1.1232504e-09},
        {27, kFull, "-1", "0.3", "1", 0.0008127378389, -1.5872821e-10},
        {27, kFull, "-1", "5", "1", 0.002698162012, -1.9804278e-09},
        {27, kFull, "-2.1", "5", "1", 9.200064604e-05, -3.5762989e-09},
        {27, kFull, "-0.5", "-1", "1", -0.006709262983, 4.2869693e-08},
        {27, kFull, "-1", "5", "2.5", 0.006745405022, -4.9405695e-09},
        {27, kFull, "-4", "12", "1", 2.980117997e-07, -2.9865471e-07},
        {27, channel, "-1", "-0.5", "1", -0.0008801517395, -1.52e-12},
        {-40, channel, "-1", "5", "1", 0.002226984048, -7.0000001e-12},
        {-40, kFull, "0", "5", "1", 0.006942952859, -1.1232494e-09},
        {-40, kFull, "-1", "0.3", "1", 0.0008002511798, -1.5872621e-10},
        {-40, kFull, "-2.1", "5", "1", 9.201628005e-05, -3.5762969e-09},
        {-40, kFull, "-0.5", "-1", "1", -0.006656904336, 2.3197859e-11},
        {100, channel, "-1", "5", "1", 0.002227252866, -9.5550108e-11},
        {100, kFull, "0", "5", "1", 0.0068661818, -1.1276769e-09},
        {100, kFull, "-1", "0.3", "1", 0.0008280343549, -1.6758122e-10},
        {100, kFull, "-2.1", "5", "1", 9.198039781e-05, -3.5851519e-09},
        {100, kFull, "-0.5", "-1", "1", -0.006774985183, 6.0991374e-06},
    };
    for (const auto& r : references) {
        SCOPED_TRACE(r.vg + " V, " + r.vd + " V at " + std::to_string(r.celsius));
        const Currents n = currents("NJF(" + r.card + ")", r.vg, r.vd, r.area, r.celsius);
        expect_close(n.drain, r.drain, 1e-7);
        expect_close(n.gate, r.gate, 1e-5);
        // The P channel is its mirror image
        const auto minus = [](const std::string& v) { return v.starts_with('-') ? v.substr(1) : "-" + v; };
        const Currents p = currents("PJF(" + r.card + ")", minus(r.vg), minus(r.vd), r.area, r.celsius);
        expect_close(p.drain, -n.drain, 1e-12);
        expect_close(p.gate, -n.gate, 1e-12);
    }
}

// Level 1 has the same square law, and the same LAMBDA and gate junctions
TEST(JfetLevel2, SquareLawIsThatOfLevel1) {
    const std::string same = "VTO=-2 BETA=1m LAMBDA=0.03 IS=1e-13 PB=0.9 ";
    for (const Real celsius : {27.0, 80.0}) {
        for (const char* vg : {"0.4", "0", "-1", "-1.9", "-2.5"}) {
            for (const char* vd : {"1e-6", "0.2", "1", "1.5", "8", "-0.15", "-0.6"}) {
                SCOPED_TRACE(std::string(vg) + " V, " + vd + " V");
                const Currents one = currents("NJF(LEVEL=1 " + same + ")", vg, vd, "3", celsius);
                const Currents two = currents("NJF(LEVEL=2 Z=0 XI=1e12 " + same + ")", vg, vd, "3", celsius);
                expect_close(two.drain, one.drain, 1e-9, 1e-20);
                expect_close(two.gate, one.gate, 1e-9, 1e-20);
            }
        }
    }
}

// Below VTO the current of the square law goes on as the logarithm of
// 1 + exp((VGS - VTO)/VST), squared
TEST(JfetLevel2, SubthresholdCurrent) {
    for (const Real vgs : {-1.0, -2.0, -2.5, -4.0}) {
        const Real drive = 0.1 * std::log1p(std::exp((vgs - kVto) / 0.1));
        const Currents i = currents("NJF(" + kSquareLaw + "VST=0.1)", std::to_string(vgs), "3");
        // The drain also has the current of its junction, IS and GMIN
        expect_close(i.drain - (1e-14 + 1e-12 * (3.0 - vgs)), kBeta * drive * drive, 1e-8, 1e-19);
    }
}

TEST(JfetLevel2, DefaultsAndOtherNames) {
    const Currents plain = currents("NJF(LEVEL=2)", "-1", "3");
    expect_close(plain.drain, currents("NJF(LEVEL=2 VTO=-2 BETA=1e-4 PB=1 P=2 Q=2 XI=1000 Z=1 VER=3)", "-1", "3").drain,
                 1e-12);
    expect_close(currents("NJF(LEVEL=2 VT0=-2.5 VBI=0.7)", "-1", "3").drain,
                 currents("NJF(LEVEL=2 VTO=-2.5 PB=0.7)", "-1", "3").drain, 1e-12);
    // HFGAM is LFGAM when the card does not give it: the voltage of the drain
    // then moves the threshold in the same way at every frequency
    const std::string sources = "VD d 0 3 AC 1\nVG g 0 -1\nJ1 d g 0 jm\n.model jm NJF(" + kSquareLaw + "TAUG=1m ";
    const SmallSignal without(sources + "LFGAM=0.1)", "1meg"), with(sources + "LFGAM=0.1 HFGAM=0)", "1meg");
    // d ID/d VDS = 2 BETA V LFGAM with V = VGS - VTO - LFGAM VGD = 1.4
    expect_close(-without["I(VD)"].real(), 2 * kBeta * 1.4 * 0.1, 1e-6);
    EXPECT_LT(std::abs(with["I(VD)"]), 1e-7);
}

TEST(JfetLevel2, SizeAndSeriesResistances) {
    const std::string card = "NJF(" + kFull + ")";
    const Currents one = currents(card, "-0.5", "4", "10");
    const Currents many = currents(card, "-0.5", "4", "2.5 M=4");
    expect_close(many.drain, one.drain, 1e-9);
    // The GMIN of its junctions counts for each of the M devices
    expect_close(many.gate - one.gate, -3e-12 * (0.5 + 4.5), 1e-6);
    // RD and RS lie outside, divided by the area
    auto parsed = parse("VD d 0 4\nVG g 0 -0.5\nJ1 d g 0 jm 10\n.model jm NJF(" + kFull + " RD=20 RS=10)\n"
                        "VD2 d2 0 4\nRD d2 x 2\nRS y 0 1\nJ2 x g y ji 10\n.model ji NJF(" + kFull + ")");
    DenseVector x;
    SolverStats stats;
    ASSERT_EQ(solvers::DCSolver(*parsed.circuit, parsed.config).solve(x, stats), ConvergenceStatus::SUCCESS);
    expect_close(x.at(place(*parsed.circuit, "I(VD)")), x.at(place(*parsed.circuit, "I(VD2)")), 1e-9);
}

// The currents into drain and gate for 1 V at the gate or at the drain
TEST(JfetLevel2, SmallSignalOfNgspice) {
    const struct {
        char port;
        std::string vg, vd, frequency;
        Complex drain, gate;
    } references[] = {
        {'g', "-1", "4", "100", {0.00655229882, 1.52495232e-06}, {2e-12, 2.75259694e-09}},
        {'g', "-1", "4", "20k", {0.00666243343, 2.10596798e-05}, {2e-12, 5.50519388e-07}},
        {'g', "-1", "4", "300k", {0.00653328511, -7.88719612e-05}, {2e-12, 8.25779082e-06}},
        {'g', "-1", "4", "1g", {0.00649117261, -0.00930654009}, {2e-12, 0.0275259694}},
        {'g', "0.3", "0.5", "20k", {0.00401201601, -1.24157247e-05}, {8.42539912e-08, 1.09180881e-06}},
        {'g', "0.3", "0.5", "300k", {0.0039088716, -6.15580815e-05}, {8.42539912e-08, 1.63771322e-05}},
        {'g', "0.3", "0.5", "1g", {0.00387870261, -0.0168384608}, {8.42539912e-08, 0.0545904407}},
        {'d', "-1", "4", "100", {6.27402256e-05, 3.41641323e-07}, {-1e-12, -9.30651055e-10}},
        {'d', "-1", "4", "20k", {8.53346601e-05, 1.25988977e-05}, {-1e-12, -1.86130211e-07}},
        {'d', "-1", "4", "300k", {0.000110597294, 1.63889566e-05}, {-1e-12, -2.79195317e-06}},
        {'d', "-1", "4", "1g", {0.000116867879, 0.0130764265}, {-1e-12, -0.00930651055}},
        {'d', "0.3", "0.5", "20k", {0.01206318, 1.87292366e-05}, {-1.00033896e-12, -3.36768782e-07}},
        {'d', "0.3", "0.5", "1g", {0.0119656124, 0.0206083332}, {-1.00033896e-12, -0.0168384391}},
    };
    for (const auto& r : references) {
        SCOPED_TRACE(std::string(1, r.port) + " " + r.vg + " " + r.vd + " " + r.frequency);
        const std::string gate = r.port == 'g' ? " AC 1" : "", drain = r.port == 'd' ? " AC 1" : "";
        const SmallSignal y("VD d 0 " + r.vd + drain + "\nVG g 0 " + r.vg + gate + "\nJ1 d g 0 jm 2\n.model jm NJF(" +
                                kSlow + ")",
                            r.frequency);
        expect_close(-y["I(VD)"], r.drain, 1e-6);
        expect_close(-y["I(VG)"], r.gate, 1e-5);
    }
}

// The channel has no direction: with VDS < 0 it is the device with drain and
// source exchanged, at every frequency. (The AC of ngspice-47 is not, with
// TAUG, but its transient is.) CGS and CGD have their own terminals.
TEST(JfetLevel2, DrainAndSourceAreEqual) {
    const std::string card = "\n.model jm NJF(" + kSlow + " CGS=0 CGD=0 CDS=0)";
    for (const char* frequency : {"100", "20k", "300k", "1g"}) {
        for (const char* sources : {"VD d 0 -0.6 AC 1\nVG g 0 -0.7", "VD d 0 -0.6\nVG g 0 -0.7 AC 1"}) {
            const SmallSignal reverse(std::string(sources) + "\nJ1 d g 0 jm" + card, frequency);
            const SmallSignal forward(std::string(sources) + "\nJ1 0 g d jm" + card, frequency);
            expect_close(reverse["I(VD)"], forward["I(VD)"], 1e-9);
            EXPECT_GT(std::abs(reverse["I(VD)"]), 1e-4);
        }
    }
}

// The averages after a step at the drain, in saturation: the threshold follows
// VGD at once by HFGAM and with the time TAUG by LFGAM, and the power lowers
// the current with the time TAUD
TEST(JfetLevel2, AveragesFollowAStep) {
    const std::string sources = "VG g 0 -0.5\nVD d 0 PULSE(3 5 10n 10n 10n 1 2)\nJ1 d g 0 jm\n.model jm NJF(";
    // The middle of the ramp. The first step of a ramp is one of backward
    // Euler, which counts for h^2/(10 ns TAUG) of the 2 V
    constexpr Real begin = 15e-9;
    const Waves trap(sources + kSquareLaw + "LFGAM=0.1 HFGAM=0.02 TAUG=1u)", 4e-6, 2.5e-10);
    const Waves heat(sources + kSquareLaw + "DELTA=20 TAUD=1u)", 4e-6, 2.5e-10);
    for (const Real t : {25e-9, 100e-9, 500e-9, 1e-6, 2e-6, 4e-6}) {
        SCOPED_TRACE(t);
        const std::size_t k = trap.at(t), m = heat.at(t);
        const Real average = -5.5 + 2.0 * std::exp(-(trap.time(k) - begin) / 1e-6);
        const Real drive = -0.5 - kVto - 0.1 * average - 0.02 * (-5.5 - average);
        EXPECT_NEAR(trap.voltage(k, "j1#vgd"), average, 2e-5);
        EXPECT_NEAR(trap.voltage(k, "j1#vgs"), -0.5, 1e-9);
        expect_close(-trap.current(k, "VD"), kBeta * drive * drive, 1e-5);
        const Real current = kBeta * 1.5 * 1.5;
        const Real power = 20 * current * (5.0 - 2.0 * std::exp(-(heat.time(m) - begin) / 1e-6));
        EXPECT_NEAR(heat.voltage(m, "j1#power"), power, 1e-6);
        expect_close(-heat.current(m, "VD"), current / (1 + power), 1e-6);
    }
}

// Without an operating point the averages start from 0 V, as in ngspice-47
TEST(JfetLevel2, AveragesUnderUic) {
    const Waves run(".tran 50n 5u UIC\nVD d 0 3\nVG g 0 -1\nJ1 d g 0 jm\n.model jm NJF(" + kSquareLaw +
                        "LFGAM=0.05 HFGAM=0.02 HFETA=0.05 TAUG=1u)",
                    5e-6, 1e-9);
    for (const Real t : {0.0, 1e-7, 1e-6, 5e-6}) {
        SCOPED_TRACE(t);
        const std::size_t k = run.at(t);
        const Real share = -std::expm1(-run.time(k) / 1e-6);
        EXPECT_NEAR(run.voltage(k, "j1#vgs"), -1.0 * share, 1e-5);
        EXPECT_NEAR(run.voltage(k, "j1#vgd"), -4.0 * share, 1e-5);
        const Real drive = -1.0 - kVto + 0.05 * 4.0 * share + 0.02 * 4.0 * (1 - share) + 0.05 * (1 - share);
        expect_close(-run.current(k, "VD"), kBeta * drive * drive, 1e-6);
    }
}

// The charge that has flowed into the gate depends on the end alone, not on
// the way. With XC = 1 the published charge is that of CGS at the higher of
// VGS and VGD, rounded off, and 0.1 V, and that of CGD at the lower
TEST(JfetLevel2, GateChargeByItsFormula) {
    const std::string card = "LEVEL=2 VTO=-2 BETA=1u VBI=0.8 XI=2 XC=1 CGS=2p CGD=0.5p";
    const auto charge = [](Real vgs, Real vgd) {
        const Real round = 2.0 * 2.8 / (2 * 3.0), vds = vgs - vgd;
        const Real step = 0.5 * (std::sqrt(vds * vds + round * round) - vds);
        return 2 * 2e-12 * 0.8 * (1 - std::sqrt(1 - (vgs + step + 0.1) / 0.8)) + 0.5e-12 * (vgd - step);
    };
    for (const bool p_channel : {false, true}) {
        const std::string sign = p_channel ? "-" : "";
        const Waves run("VG g 0 PULSE(" + sign + "2 " + sign + "1.2 10n 50n 50n 1 2)\nVD d 0 PULSE(" +
                            (p_channel ? "-4 0.5" : "4 -0.5") + " 100n 50n 50n 1 2)\nVB g b " + (p_channel ? "-3" : "3") +
                            "\nJ1 d b 0 jm\n.model jm " + (p_channel ? "PJF(" : "NJF(") + card + ")",
                        2e-7, 1e-9, IntegrationMethod::BACKWARD_EULER);
        // Of backward Euler the current of a step is the change of the charge
        Real flowed = 0.0;
        const std::size_t half = run.at(8e-8);
        for (std::size_t k = 1; k < run.size(); ++k) {
            flowed -= run.current(k, "VG") * (run.time(k) - run.time(k - 1));
            // From VGS = -1 V, VDS = 4 V to VGS = -1.8 V
            if (k == half) expect_close((p_channel ? -1 : 1) * flowed, charge(-1.8, -5.8) - charge(-1, -5), 1e-4);
        }
        // and then to VDS = -0.5 V
        expect_close((p_channel ? -1 : 1) * flowed, charge(-1.8, -1.3) - charge(-1, -5), 1e-4);
    }
}

TEST(JfetLevel2, NoiseOfNgspice) {
    auto parsed = parse("VDD dd 0 5\nRL dd d 200 NOISY=0\nVG g 0 -1 AC 1\nJ1 d g 0 jm 2 M=3\n.model jm NJF(" + kSlow +
                        ")\n.ac dec 1 100 100meg\n.noise v(d) VG dec 1 100 100meg");
    const auto noise = solvers::NoiseSolver(*parsed.circuit, parsed.config).solve("VG", parsed.circuit->get_node_id("d"));
    ASSERT_EQ(noise.output_noise.size(), 7u);
    expect_close(noise.output_noise.front(), 9.018006198751368e-08, 1e-6);
    expect_close(noise.output_noise.back(), 2.094150692382725e-09, 1e-6);
}

// An amplifier with a load R, whose drain moves the threshold: with
// g = 2 BETA V and L(s) = HFGAM + (LFGAM - HFGAM)/(1 + s TAUG), the current is
// g (vg (1 - L) + L vd), so that the gain is -g R (1 - L)/(1 + g R L)
TEST(JfetLevel2, PoleAndZeroOfTheAverages) {
    const std::string circuit = "VDD dd 0 20\nRL dd d 2k\nVG g 0 -1 AC 1\nJ1 d g 0 jm\n.model jm NJF(" + kSquareLaw +
                                "LFGAM=0.1 HFGAM=0.02 TAUG=1u)";
    auto parsed = parse(circuit + "\n.pz g 0 d 0 vol pz");
    const auto r = PoleZeroSolver::analyze(*parsed.circuit, parsed.config);
    ASSERT_TRUE(r.success) << r.error_message;
    DenseVector x;
    SolverStats stats;
    ASSERT_EQ(solvers::DCSolver(*parsed.circuit, parsed.config).solve(x, stats), ConvergenceStatus::SUCCESS);
    const Real gain = 2 * std::sqrt(kBeta * -x.at(place(*parsed.circuit, "I(VDD)"))) * 2e3;
    const Real pole = -(1 + 0.1 * gain) / (1 + 0.02 * gain) / 1e-6, zero = -(1 - 0.1) / (1 - 0.02) / 1e-6;
    const auto has = [](const auto& roots, Real value) {
        return std::ranges::any_of(roots, [&](const auto& root) { return std::abs(root.value - value) < 1e-6 * std::abs(value); });
    };
    EXPECT_TRUE(has(r.poles, pole)) << pole;
    EXPECT_TRUE(has(r.zeros, zero)) << zero;
    for (const auto& [name, frequency] : {std::pair{"1k", 1e3}, {"200k", 2e5}, {"50meg", 5e7}}) {
        const Complex s(0.0, 2 * std::numbers::pi * frequency);
        const Complex l = 0.02 + 0.08 / (1.0 + s * 1e-6);
        expect_close(SmallSignal(circuit, name)["d"], -gain * (1.0 - l) / (1.0 + gain * l), 1e-6);
    }
}

namespace {

// The harmonics 1, 2 and 3 at the drain
std::vector<Complex> harmonics(const std::string& card, const std::string& frequency) {
    auto parsed = parse("VDD dd 0 12\nRL dd d 1k\nVG g 0 -1 DISTOF1 0.1\nJ1 d g 0 jm\n.model jm NJF(LEVEL=2 BETA=2m P=2.3 "
                        "Q=1.8 XI=1.5 Z=0.6 VST=0.08 " + card + ")\n.disto lin 1 " + frequency + " " + frequency);
    const auto result = solvers::DistortionSolver(*parsed.circuit, parsed.config).solve(parsed.config.distortion);
    EXPECT_EQ(result.status, ConvergenceStatus::SUCCESS) << result.error_message;
    const std::size_t d = parsed.circuit->get_node_id("d") - 1;
    std::vector<Complex> values{result.fundamental.at(0).at(d)};
    for (const auto& product : result.products) values.push_back(product.phasors.at(0).at(d));
    return values;
}

}  // namespace

// Far below the frequency of the averages the device has none, and far above
// it they stand at the values of the operating point: LFGAM <VGD> is part of
// VTO, and the power is part of BETA
TEST(JfetLevel2, DistortionBelowAndAboveTheAverages) {
    const std::string slow = "VTO=-2 LFGAM=0.08 HFGAM=0.03 DELTA=3 ";
    const auto compare = [](const std::vector<Complex>& a, const std::vector<Complex>& b) {
        ASSERT_EQ(a.size(), b.size());
        ASSERT_GE(a.size(), 3u);
        for (std::size_t k = 0; k < a.size(); ++k) {
            SCOPED_TRACE(k + 1);
            EXPECT_GT(std::abs(b[k]), 0.0);
            expect_close(a[k], b[k], 1e-4);
        }
    };
    compare(harmonics(slow + "TAUG=1n TAUD=1n", "10"), harmonics("VTO=-2 LFGAM=0.08 DELTA=3", "10"));

    auto parsed = parse("VDD dd 0 12\nRL dd d 1k\nVG g 0 -1\nJ1 d g 0 jm\n.model jm NJF(LEVEL=2 BETA=2m P=2.3 Q=1.8 "
                        "XI=1.5 Z=0.6 VST=0.08 TAUG=1n TAUD=1n " + slow + ")");
    DenseVector x;
    SolverStats stats;
    ASSERT_EQ(solvers::DCSolver(*parsed.circuit, parsed.config).solve(x, stats), ConvergenceStatus::SUCCESS);
    const auto digits = [](Real value) {
        std::ostringstream text;
        text.precision(16);
        text << value;
        return text.str();
    };
    // LFGAM <VGD> + HFGAM (VGD - <VGD>) = (LFGAM - HFGAM) <VGD> + HFGAM VGD.
    // The width VBI - VTO, by which P, XI and VBI count, stays the same
    const Real shift = 0.05 * x.at(place(*parsed.circuit, "j1#vgd"));
    const Real power = x.at(place(*parsed.circuit, "j1#power"));
    compare(harmonics(slow + "TAUG=1 TAUD=1", "1meg"),
            harmonics("LFGAM=0.03 VTO=" + digits(-2 + shift) + " VBI=" + digits(1 + shift) + " BETA=" +
                          digits(2e-3 / (1 + power)),
                      "1meg"));
}

// A differential pair on a current source, with one side cut off. Newton's
// iteration finds its operating point only with the steps of the gate voltages
// limited as in SPICE (core::limit_jfet_gate_step)
TEST(JfetLevel2, DifferentialPairConverges) {
    auto parsed = parse(
        "VDD dd 0 15\nVSS ss 0 -15\nVIN a 0 -4\nR1 dd x 2k\nR2 dd y 2k\nJ1 x a t j1\nJ2 y 0 t j2\nJ3 t ss w j3\n"
        "RW w ss 300\n.model j1 NJF(LEVEL=2 VTO=-1.2 BETA=0.6m VBI=0.86 Z=1.9 DELTA=2)\n"
        ".model j2 NJF(LEVEL=2 VTO=-3.8 BETA=5.9m VBI=0.77)\n.model j3 NJF(LEVEL=2 VTO=-2 BETA=0.5m)");
    DenseVector x;
    SolverStats stats;
    ASSERT_EQ(solvers::DCSolver(*parsed.circuit, parsed.config).solve(x, stats), ConvergenceStatus::SUCCESS);
    // The current of J3 flows through R2 and RW, and next to none through R1
    const Real current = (x.at(place(*parsed.circuit, "w")) + 15.0) / 300.0;
    EXPECT_GT(current, 1e-3);
    EXPECT_NEAR(x.at(place(*parsed.circuit, "y")), 15.0 - 2e3 * current, 1e-6);
    EXPECT_NEAR(x.at(place(*parsed.circuit, "x")), 15.0, 1e-6);
}

// Only a card whose current reads an average has a node for it
TEST(JfetLevel2, NodesOfTheAverages) {
    const auto nodes = [](const std::string& card) {
        return parse("VD d 0 3\nVG g 0 -1\nJ1 d g 0 jm\n.model jm NJF(LEVEL=2 " + card + ")").circuit->num_nodes();
    };
    EXPECT_EQ(nodes("LFGAM=0.1 HFETA=0.1 DELTA=2"), 3u);
    EXPECT_EQ(nodes("TAUG=1u TAUD=1u"), 3u);
    EXPECT_EQ(nodes("LFGAM=0.1 TAUG=1u"), 5u);
    EXPECT_EQ(nodes("DELTA=2 TAUD=1u"), 4u);
    EXPECT_EQ(nodes("HFETA=0.1 TAUG=1u DELTA=2 TAUD=1u"), 6u);
}

TEST(JfetLevel2, WhatIsRefused) {
    const auto error = [](const std::string& card) {
        return error_of("VD d 0 3\nVG g 0 -1\nJ1 d g 0 jm\n.model jm NJF(" + card + ")");
    };
    EXPECT_EQ(error("LEVEL=2 VTO=-1"), "");
    EXPECT_NE(error("LEVEL=2 VTO=1").find("VTO must be below VBI"), std::string::npos);
    EXPECT_NE(error("LEVEL=2 XI=0").find("XI must be positive"), std::string::npos);
    EXPECT_NE(error("LEVEL=2 TAUG=-1u").find("TAUG and TAUD must not be negative"), std::string::npos);
    EXPECT_NE(error("LEVEL=2 FC=1").find("FC must be from 0 to below 1"), std::string::npos);
    EXPECT_NE(error("LEVEL=2 RD=-1").find("RD and RS must not be negative"), std::string::npos);
}
