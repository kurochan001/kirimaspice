// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Noise sources as SPICE gives them: a resistor's 4kT/R at its own
// temperature; the channel thermal noise 4kT (2/3) gm of the level-1 MOSFET
// at its temperature, and of the level-3 MOSFET in either direction of the
// channel. Before, the resistor and level 1 took 300.15 K at any
// temperature, and level 3 took 8/3 and gave none in reverse.
// The simplified BSIM3 (levels 8 and 49) and the GaN HEMT (level 11) take
// the same 4kT (2/3) gm; they took 8/3, four times the power.
// The T of 4kT is the circuit's for every device, also for level 3, the
// MESFET, the SCR and the TRIAC, which have no temperature model: before,
// level 3 took 300.15 K and the other three their TNOM.

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <string>

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/devices/resistor.hpp"
#include "kirimaspice/devices/jfet.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/solvers/noise_solver.hpp"

using namespace kirimaspice;

namespace {

constexpr double kBoltzmann = 1.380649e-23;

struct Solved {
    parser::NetlistParseResult parsed;
    DenseVector x;
};

Solved solve(const std::string& netlist) {
    parser::NetlistParser parser;
    Solved s{parser.parse_string(netlist), {}};
    solvers::DCSolver solver(*s.parsed.circuit, s.parsed.config);
    SolverStats stats;
    EXPECT_EQ(solver.solve(s.x, stats), ConvergenceStatus::SUCCESS) << netlist;
    return s;
}

double unknown(const Solved& s, const std::string& name) {
    for (std::uint32_t i = 0; i < s.x.size(); ++i) {
        if (s.parsed.circuit->unknown_name(i) == name) {
            return s.x[i];
        }
    }
    ADD_FAILURE() << "no unknown " << name;
    return 0.0;
}

double channel_noise(const Solved& s, const std::string& device = "M1") {
    const auto sources = s.parsed.circuit->get_device(device)->get_noise_sources(s.x, 1e3);
    for (const auto& source : sources) {
        if (source.name.find("thermal") != std::string::npos) {
            return source.spectral_density;
        }
    }
    ADD_FAILURE() << "no thermal noise source";
    return 0.0;
}

std::string mosfet(double vd, double vg, double vs, const std::string& card) {
    return "t\nVD d 0 " + std::to_string(vd) + "\nVG g 0 " + std::to_string(vg) + "\nVS s 0 " +
           std::to_string(vs) + "\nM1 d g s 0 mm W=10u L=2u\n" + card + "\n.end\n";
}

}  // namespace

TEST(NoiseCoefficients, ResistorAtItsTemperature) {
    devices::Resistor r(1, "R1", 1, 0, 1e3);
    r.set_temperature(400.15);
    const auto sources = r.get_noise_sources(DenseVector(2, 0.0), 1e3);
    ASSERT_EQ(sources.size(), 1u);
    EXPECT_NEAR(sources[0].spectral_density, 4.0 * kBoltzmann * 400.15 / 1e3, 1e-30);
}

TEST(NoiseCoefficients, Level3ChannelNoiseIsTwoThirdsOfGm) {
    const std::string card = ".model mm NMOS LEVEL=3 VTO=0.7 KP=5e-5";
    const double dv = 1e-4;
    const double gm = (-unknown(solve(mosfet(2.0, 1.5 + dv, 0.0, card)), "I(VD)") +
                       unknown(solve(mosfet(2.0, 1.5 - dv, 0.0, card)), "I(VD)")) /
                      (2.0 * dv);
    ASSERT_GT(gm, 1e-6);
    const double forward = channel_noise(solve(mosfet(2.0, 1.5, 0.0, card)));
    EXPECT_NEAR(forward, 4.0 * kBoltzmann * 300.15 * (2.0 / 3.0) * gm, 1e-4 * forward);
    // The same bias with drain and source exchanged: the same noise
    const double reverse = channel_noise(solve(mosfet(0.0, 1.5, 2.0, card)));
    EXPECT_NEAR(reverse, forward, 1e-6 * forward);
}

TEST(NoiseCoefficients, Level1ChannelNoiseAtItsTemperature) {
    const std::string card = ".model mm NMOS VTO=0.7 KP=5e-5\n.options temp=127";
    const double dv = 1e-4;
    const double gm = (-unknown(solve(mosfet(2.0, 1.5 + dv, 0.0, card)), "I(VD)") +
                       unknown(solve(mosfet(2.0, 1.5 - dv, 0.0, card)), "I(VD)")) /
                      (2.0 * dv);
    ASSERT_GT(gm, 1e-6);
    const double noise = channel_noise(solve(mosfet(2.0, 1.5, 0.0, card)));
    EXPECT_NEAR(noise, 4.0 * kBoltzmann * 400.15 * (2.0 / 3.0) * gm, 1e-4 * noise);
}

TEST(NoiseCoefficients, GanHemtChannelNoiseIsTwoThirdsOfGm) {
    // 4kT (2/3) gm with gm the slope of the drain current the netlist
    // gives, dI(VD)/dVG by a central difference, at 27 C
    const char* card = ".model mm NMOS LEVEL=11";
    const double dv = 1e-4;
    const double gm = (-unknown(solve(mosfet(5.0, dv, 0.0, card)), "I(VD)") +
                       unknown(solve(mosfet(5.0, -dv, 0.0, card)), "I(VD)")) /
                      (2.0 * dv);
    ASSERT_GT(gm, 1e-6);
    const double noise = channel_noise(solve(mosfet(5.0, 0.0, 0.0, card)));
    EXPECT_NEAR(noise, 4.0 * kBoltzmann * 300.15 * (2.0 / 3.0) * gm, 1e-4 * noise);
}

TEST(NoiseCoefficients, Bsim3ChannelNoiseIsTwoThirdsOfItsConductances) {
    // NOIMOD = 1, the default: 4kT (2/3) (gm + gds + gmbs) (BSIM3v3.3 manual,
    // 8.2). A change of VS alone is one of VGS, VDS and VBS together, so that
    // the sum is the slope -dI(VD)/dVS, here by a central difference.
    for (const char* card : {".model mm NMOS LEVEL=8 VTH0=0.7", ".model mm NMOS LEVEL=49 VTH0=0.7"}) {
        SCOPED_TRACE(card);
        const double dv = 1e-4;
        const double sum = (unknown(solve(mosfet(2.0, 1.5, dv, card)), "I(VD)") -
                            unknown(solve(mosfet(2.0, 1.5, -dv, card)), "I(VD)")) /
                           (2.0 * dv);
        ASSERT_GT(sum, 1e-6);
        const double noise = channel_noise(solve(mosfet(2.0, 1.5, 0.0, card)));
        EXPECT_NEAR(noise, 4.0 * kBoltzmann * 300.15 * (2.0 / 3.0) * sum, 1e-4 * noise);
    }
}

TEST(NoiseCoefficients, Level3AndMesfetChannelNoiseAtTheCircuitsTemperature) {
    // Level 3 and the MESFET at 127 C: the channel noise is 4kT (2/3) gm
    // with T = 400.15 K and gm the slope of the current at that temperature.
    const struct {
        const char* what;
        const char* device;
        const char* element;
        const char* card;
    } fets[] = {
        {"level 3", "M1", "M1 d g 0 0 mm W=10u L=2u", ".model mm NMOS LEVEL=3 VTO=0.7 KP=5e-5"},
        {"MESFET", "Z1", "Z1 d g 0 zm", ".model zm NMF BETA=0.01 VTO=-2 LAMBDA=0.05"},
    };
    for (const auto& c : fets) {
        SCOPED_TRACE(c.what);
        const double vg = std::string(c.device) == "Z1" ? -1.0 : 1.5;
        const auto deck = [&](double v) {
            return "t\nVD d 0 3\nVG g 0 " + std::to_string(v) + "\n" + c.element + "\n" + c.card +
                   "\n.options temp=127\n.end\n";
        };
        const double dv = 1e-4;
        const double gm = (-unknown(solve(deck(vg + dv)), "I(VD)") +
                           unknown(solve(deck(vg - dv)), "I(VD)")) /
                          (2.0 * dv);
        ASSERT_GT(gm, 1e-6);
        const double noise = channel_noise(solve(deck(vg)), c.device);
        EXPECT_NEAR(noise, 4.0 * kBoltzmann * 400.15 * (2.0 / 3.0) * gm, 1e-4 * noise);
    }
}

TEST(NoiseCoefficients, ConductingScrAndTriacTakeTheCircuitsTemperature) {
    // A conducting SCR or TRIAC has the thermal noise 4kT/RON of its on
    // resistance, with the circuit's T and not the card's TNOM (350 K here)
    for (const double kelvin : {300.15, 400.15}) {
        SCOPED_TRACE(kelvin);
        SimulationConfig config;
        config.temperature = kelvin;
        const double expected = 4.0 * kBoltzmann * kelvin / 0.1;

        circuit::CircuitGraph scr;
        scr.add_voltage_source("VAK", "anode", "0", 50.0);
        scr.add_resistor("RLOAD", "anode", "cathode", 10.0);
        scr.add_voltage_source("VG", "gate", "0", 2.0);
        scr.add_resistor("RG", "gate", "cathode", 100.0);  // 20 mA into the gate, above IGT
        scr.add_scr_n("S1", "cathode", "0", "gate", 600.0, 10e-3, 5e-3, 15e-3, 1.0, 0.1, 1.5, 10.0,
                      350.0);
        solvers::DCSolver scr_solver(scr, config);
        DenseVector x;
        SolverStats stats;
        ASSERT_EQ(scr_solver.solve(x, stats), ConvergenceStatus::SUCCESS);
        const auto scr_sources = scr.get_device("S1")->get_noise_sources(x, 1e3);
        ASSERT_EQ(scr_sources.size(), 1u);
        EXPECT_NEAR(scr_sources[0].spectral_density, expected, 1e-12 * expected);

        circuit::CircuitGraph triac;
        triac.add_voltage_source("Vin", "mt2_in", "0", 50.0);
        triac.add_resistor("Rmt", "mt2_in", "mt2", 10.0);
        triac.add_voltage_source("Vg_supply", "gate_in", "0", 10.0);
        triac.add_resistor("Rg", "gate_in", "gate", 100.0);  // 90 mA into the gate, above IGT
        triac.add_triac("Y1", "mt2", "0", "gate", 400.0, 20e-3, 10e-3, 1.0, 0.1, 1.5, 10.0, 350.0);
        solvers::DCSolver triac_solver(triac, config);
        ASSERT_EQ(triac_solver.solve(x, stats), ConvergenceStatus::SUCCESS);
        const auto triac_sources = triac.get_device("Y1")->get_noise_sources(x, 1e3);
        ASSERT_EQ(triac_sources.size(), 1u);
        EXPECT_NEAR(triac_sources[0].spectral_density, expected, 1e-12 * expected);
    }
}

TEST(NoiseCoefficients, MesfetNoiseAt127CAgainstNgspice) {
    // ngspice-45.2 (run 2026-11-29): VG -1 V, 3 V through 1 ohm to the drain
    // of BETA=0.01 VTO=-2 LAMBDA=0, at 1 kHz. onoise_z1_id is 1.226353e-11 V/sqrt(Hz) at 27 C and
    // 1.415983e-11 at 127 C, a ratio of powers of 400.15/300.15 with the
    // same gm (1.36095e-2 S by a difference of its DC currents, and
    // 4kT (2/3) gm = 1.50396e-22 A^2/Hz at 27 C); onoise_spectrum is
    // 1.293308e-10 and 1.493290e-10. With the MESFET's TNOM in the noise,
    // the device's part would stay 1.226353e-11 at 127 C.
    const struct {
        const char* options;
        double device, total;
    } cases[] = {
        {"", 1.226353e-11, 1.293308e-10},
        {".options temp=127", 1.415983e-11, 1.493290e-10},
    };
    for (const auto& c : cases) {
        SCOPED_TRACE(c.options);
        parser::NetlistParser parser;
        auto parsed = parser.parse_string(
            std::string("t\nVG g 0 DC -1 AC 1\nVDD vdd 0 DC 3\nRD vdd d 1\nZ1 d g 0 zm\n"
                        ".model zm NMF BETA=0.01 VTO=-2 LAMBDA=0\n") +
            c.options + "\n.end\n");
        SimulationConfig config = parsed.config;
        config.ac.sweep_type = SimulationConfig::AC::SweepType::LIN;
        config.ac.num_points = 1;
        config.ac.start_freq = config.ac.stop_freq = 1e3;
        solvers::NoiseSolver solver(*parsed.circuit, config);
        const auto result =
            solver.solve("VG", parsed.circuit->get_node_id("d"), parsed.circuit->get_node_id("0"));
        ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
        ASSERT_TRUE(result.contributions.count("Z1_thermal"));
        EXPECT_NEAR(std::sqrt(result.contributions.at("Z1_thermal")[0]), c.device, 1e-5 * c.device);
        EXPECT_NEAR(result.output_noise[0], c.total, 1e-5 * c.total);
    }
}

namespace {

// The flicker noise current [A^2/Hz] of M1 at the operating point of 5 V
// through 1 kohm to the drain and VG on the gate, at f
double level1_flicker(const std::string& card, const std::string& size, double vg, double f) {
    const auto s = solve("t\nVDD vdd 0 5\nVG g 0 " + std::to_string(vg) +
                         "\nRL vdd d 1k\nM1 d g 0 0 nm " + size + "\n" + card + "\n.end\n");
    for (const auto& source : s.parsed.circuit->get_device("M1")->get_noise_sources(s.x, f)) {
        if (source.name.find("flicker") != std::string::npos) {
            return source.spectral_density;
        }
    }
    ADD_FAILURE() << "no flicker noise source";
    return 0.0;
}

}  // namespace

// The level-1 flicker noise is ngspice-45.2's by default (its NLEV 2 and 3):
// KF gm^2 / (Cox W L f^AF), with Cox = 3.9 eps0 / TOX, or of 100 nm on a card
// without TOX, and AF the exponent of the frequency. ngspice-45.2's current
// density from onoise_m1_1overf (run 2026-11-29), KP=50u VTO=1 KF=1e-26 AF=1
// TOX=20n, W=10u L=1u, VG = 2 V, 1 kHz, and one change at a time. Before,
// the program took KF Id^AF / (f W L)^EF without Cox: 2.5e-22 for the first.
TEST(NoiseCoefficients, Level1FlickerNoiseAsNgspice) {
    const std::string base = "KP=50u VTO=1 KF=1e-26";
    const auto card = [&](const std::string& extra) {
        return ".model nm NMOS(LEVEL=1 " + base + " " + extra + ")";
    };
    const struct {
        const char* what;
        std::string card, size;
        double vg, f, s;
    } cases[] = {
        {"base", card("AF=1 TOX=20n"), "W=10u L=1u", 2.0, 1e3, 1.447955e-22},
        {"W=20u", card("AF=1 TOX=20n"), "W=20u L=1u", 2.0, 1e3, 2.895912e-22},
        {"L=2u", card("AF=1 TOX=20n"), "W=10u L=2u", 2.0, 1e3, 1.809945e-23},
        {"TOX=40n", card("AF=1 TOX=40n"), "W=10u L=1u", 2.0, 1e3, 2.895912e-22},
        {"AF=1.5", card("AF=1.5 TOX=20n"), "W=10u L=1u", 2.0, 1e3, 4.578838e-24},
        {"AF=2", card("AF=2 TOX=20n"), "W=10u L=1u", 2.0, 1e3, 1.447956e-25},
        {"AF=0.5", card("AF=0.5 TOX=20n"), "W=10u L=1u", 2.0, 1e3, 4.578839e-21},
        {"10 kHz", card("AF=1 TOX=20n"), "W=10u L=1u", 2.0, 1e4, 1.447956e-23},
        {"no TOX", card("AF=1"), "W=10u L=1u", 2.0, 1e3, 7.239780e-22},
        {"VG = 3 V", card("AF=1 TOX=20n"), "W=10u L=1u", 3.0, 1e3, 5.791825e-22},
        {"VG = 1.5 V", card("AF=1 TOX=20n"), "W=10u L=1u", 1.5, 1e3, 3.619890e-23},
    };
    for (const auto& c : cases) {
        SCOPED_TRACE(c.what);
        EXPECT_NEAR(level1_flicker(c.card, c.size, c.vg, c.f), c.s, 1e-5 * c.s);
    }
    // KF scales it
    EXPECT_NEAR(level1_flicker(".model nm NMOS(LEVEL=1 KP=50u VTO=1 KF=2e-26 TOX=20n)",
                               "W=10u L=1u", 2.0, 1e3),
                2.895912e-22, 1e-5 * 2.895912e-22);
}

// In saturation without LAMBDA gm^2 is 2 KP W/L Id, so the runs above do not
// tell gm^2 from Id; deep in the linear region and with LAMBDA they do, and
// ngspice-45.2 takes gm^2 (run 2026-11-29, 1 kHz): 3.592724e-25 A^2/Hz at
// VG = 5 V with 5 V through 50 kohm to the drain (VDS = 0.0498 V), where
// 2 KF KP Id / (Cox L^2 f) would be 5.7e-23, and 3.100917e-22 with
// LAMBDA=0.1 at VG = 2 V. A PMOS with TOX and no KP takes KP = U0 Cox with
// the same U0 600: 5.17971574e-04 A from 5 V at VG = 3 V into 1 kohm, and
// 6.215659e-22 A^2/Hz.
TEST(NoiseCoefficients, Level1FlickerNoiseOutsideSaturationAndForPmos) {
    const auto flicker_and_current = [](const std::string& netlist) {
        const auto s = solve(netlist);
        double density = 0.0;
        for (const auto& source : s.parsed.circuit->get_device("M1")->get_noise_sources(s.x, 1e3)) {
            if (source.name.find("flicker") != std::string::npos) {
                density = source.spectral_density;
            }
        }
        return std::pair{density, unknown(s, "I(VDD)")};
    };
    const auto linear = flicker_and_current(
        "t\nVDD vdd 0 5\nVG g 0 5\nRL vdd d 50k\nM1 d g 0 0 nm W=10u L=1u\n"
        ".model nm NMOS(LEVEL=1 KP=50u VTO=1 KF=1e-26 AF=1 TOX=20n)\n.end\n");
    EXPECT_NEAR(linear.first, 3.592724e-25, 1e-5 * 3.592724e-25);
    const auto lambda = flicker_and_current(
        "t\nVDD vdd 0 5\nVG g 0 2\nRL vdd d 1k\nM1 d g 0 0 nm W=10u L=1u\n"
        ".model nm NMOS(LEVEL=1 KP=50u VTO=1 LAMBDA=0.1 KF=1e-26 AF=1 TOX=20n)\n.end\n");
    EXPECT_NEAR(lambda.first, 3.100917e-22, 1e-5 * 3.100917e-22);
    const auto pmos = flicker_and_current(
        "t\nVDD vdd 0 5\nVG g 0 3\nRL d 0 1k\nM1 d g vdd vdd pm W=10u L=1u\n"
        ".model pm PMOS(LEVEL=1 VTO=-1 KF=1e-26 AF=1 TOX=20n)\n.end\n");
    EXPECT_NEAR(pmos.first, 6.215659e-22, 1e-5 * 6.215659e-22);
    EXPECT_NEAR(pmos.second, -5.17971574e-04, 3e-6 * 5.18e-4);
}

// A level-1 card without KP and with TOX takes KP = U0 Cox, U0 (or UO)
// 600 cm^2/Vs by default, as ngspice-45.2: with VTO=1, W=10u L=1u and
// VG = 2 V, i(vdd) = -5.1797157e-04 A for TOX=20n, -2.5898579e-04 A for
// U0=300 TOX=20n (UO=600 as U0=600), and -1e-4 A, KP 2e-5, without TOX
// whatever U0 is (run 2026-11-29). A KP the card gives stays.
TEST(NoiseCoefficients, Level1KpFromU0AndTox) {
    const struct {
        const char* card;
        double i;
    } cases[] = {
        {"VTO=1 TOX=20n", -5.1797157e-04},       {"VTO=1 UO=600 TOX=20n", -5.1797157e-04},
        {"VTO=1 U0=300 TOX=20n", -2.5898579e-04}, {"VTO=1 U0=300", -1.0e-04},
        {"VTO=1 KP=50u TOX=40n", -2.5e-04},
    };
    for (const auto& c : cases) {
        SCOPED_TRACE(c.card);
        const auto s = solve(std::string("t\nVDD vdd 0 5\nVG g 0 2\nRL vdd d 1k\nM1 d g 0 0 nm W=10u "
                                         "L=1u\n.model nm NMOS(LEVEL=1 ") +
                             c.card + ")\n.end\n");
        EXPECT_NEAR(unknown(s, "I(VDD)"), c.i, 3e-6 * std::abs(c.i));
    }
}

TEST(NoiseCoefficients, JfetFlickerAtZeroDrainCurrentUsesTheReferenceFloor) {
    devices::JFET_N jfet(1, "J1", 1, 2, NODE_GND);
    // ngspice-47, zero terminal voltages, KF=1e-14: current-squared
    // densities at 10 Hz for AF=-1, 0 and 1. Channel gm is zero here.
    for (const auto& [af, density] : {std::pair{-1.0, 1e23}, {0.0, 1e-15}, {1.0, 1e-53}}) {
        jfet.set_flicker_noise(1e-14, af);
        const auto sources = jfet.get_noise_sources({0.0, 0.0}, 10.0);
        ASSERT_EQ(sources.size(), 1u);
        EXPECT_EQ(sources.front().node_p, 1u);
        EXPECT_EQ(sources.front().node_n, NODE_GND);
        EXPECT_NEAR(sources.front().spectral_density / density, 1.0, 1e-13);
    }
    EXPECT_TRUE(jfet.get_noise_sources({0.0, 0.0}, 0.0).empty());
}
