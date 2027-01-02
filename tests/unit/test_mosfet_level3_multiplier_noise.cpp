// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// M, KF and AF of the level 3 MOSFET, against ngspice-47 (run 2026-12-23)
// and against devices in parallel.

#include <gtest/gtest.h>
#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cmath>
#include <sstream>
#include <string>
#include <vector>

#include "kirimaspice/devices/mosfet_level3.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/ac_solver.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/solvers/noise_solver.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"

using namespace kirimaspice;

namespace {

const std::string kChannel = "KP=2e-5 TOX=5e-8 KAPPA=0 GAMMA=0.5 PHI=0.6 ";

parser::NetlistParseResult parse(const std::string& deck) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string("level 3\n" + deck + "\n.end\n");
    EXPECT_TRUE(parsed.circuit);
    parsed.circuit->set_simulation_config(&parsed.config);
    return parsed;
}

std::string warnings_of(const std::string& deck) {
    std::ostringstream captured;
    auto sink = std::make_shared<spdlog::sinks::ostream_sink_mt>(captured);
    sink->set_pattern("%v");
    auto logger = std::make_shared<spdlog::logger>("level3_multiplier", sink);
    logger->set_level(spdlog::level::warn);
    const auto previous = spdlog::default_logger();
    spdlog::set_default_logger(logger);
    parse(deck);
    spdlog::set_default_logger(previous);
    return captured.str();
}

}  // namespace

// The channel, the bulk junctions and the conductances of RD, RS and RSH
// scale with M; GMIN (5e-13 A here) does not
TEST(Level3Multiplier, CurrentsFollowNgspice) {
    struct Reference {
        const char *card, *element;
        double vb, id, ib;  // currents of Vd and Vb with VD = 0.5 V, VG = 3 V
    };
    const Reference references[] = {
        {"", " M=3", 0, -3.014485e-04, 5.299944e-13},
        {"", " M=0.5", .45, -5.250386e-05, -1.798303e-07},
        {"RD=100 RS=200", " M=3", 0, -2.832536e-04, 5.549798e-13},
        {"RSH=50", " NRD=2 NRS=3 M=3", .45, -2.990409e-04, -6.045720e-07},
        {"RSH=50", " NRD=2 NRS=3 M=0.5", .45, -4.984015e-05, -1.007623e-07},
        {"JS=1e-3 IS=1e-13", " AD=100p AS=200p M=3", .45, -3.150232e-04, -2.157959e-05},
    };
    for (const auto& r : references) {
        const auto parsed = parse("Vd d 0 0.5\nVg g 0 3\nVb b 0 " + std::to_string(r.vb) + "\nM1 d g 0 b m W=10u L=2u" +
                                  r.element + "\n.model m NMOS(LEVEL=3 VTO=0.7 " + kChannel + r.card + ")");
        solvers::DCSolver solver(*parsed.circuit, parsed.config);
        DenseVector x;
        SolverStats stats;
        ASSERT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS);
        // The fixed 1e-12 S between the other terminals carries a few 1e-12 A
        EXPECT_NEAR(*solver.get_branch_current("Vd"), r.id, 2e-6 * std::abs(r.id)) << r.card << r.element;
        EXPECT_NEAR(*solver.get_branch_current("Vb"), r.ib, 1e-5 * std::abs(r.ib) + 4e-12) << r.card << r.element;
    }
}

// One device with M=3 is three devices, in every analysis
TEST(Level3Multiplier, IsDevicesInParallel) {
    for (const int sign : {1, -1}) {
        const auto v = [&](double volts) { return std::to_string(sign * volts); };
        const std::string model = std::string(".model m ") + (sign > 0 ? "NMOS" : "PMOS") + "(LEVEL=3 VTO=" + v(.7) +
                                  " " + kChannel +
                                  "RD=100 RS=50 CJ=1e-4 CJSW=1e-9 CGSO=1e-10 CGDO=2e-10 CGBO=3e-10 KF=1e-25 AF=1.1)\n";
        const std::string circuit = "Vdd vdd 0 " + v(3) + "\nVin in 0 DC " + v(1.5) + " AC 1 PULSE(" + v(-1) + " " +
                                    v(3) + " 1n 1n 1n 3n 20n)\nRg in g 2k\nRd vdd d 10k\nRs s 0 1k\nVb b 0 " + v(-.3) +
                                    "\n" + model;
        const std::string size = " d g s b m W=10u L=2u AD=100p AS=200p PD=40u PS=60u";
        const std::string decks[] = {circuit + "M1" + size + " M=3",
                                     circuit + "M1" + size + "\nM2" + size + "\nM3" + size};
        Complex ac[2];
        Real noise[2];
        std::vector<Real> wave[2];
        for (int k = 0; k < 2; ++k) {
            auto parsed = parse(decks[k]);
            const auto d = parsed.circuit->get_node_id("d");
            parsed.config.ac.sweep_type = SimulationConfig::AC::SweepType::LIN;
            parsed.config.ac.num_points = 1;
            parsed.config.ac.start_freq = parsed.config.ac.stop_freq = 1e8;
            const auto ac_result = solvers::ACSolver(*parsed.circuit, parsed.config).solve();
            ASSERT_EQ(ac_result.status, ConvergenceStatus::SUCCESS);
            ac[k] = ac_result.frequency_points.at(0).solution.at(d - 1);
            parsed.config.ac.start_freq = parsed.config.ac.stop_freq = 1e3;
            const auto noise_result = solvers::NoiseSolver(*parsed.circuit, parsed.config)
                                          .solve("Vin", d, parsed.circuit->get_node_id("0"));
            ASSERT_EQ(noise_result.status, ConvergenceStatus::SUCCESS);
            noise[k] = noise_result.output_noise.at(0);
            auto again = parse(decks[k]);
            const auto result = solvers::TransientSolver(*again.circuit, again.config).solve(0.0, 8e-9, 2e-11);
            ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
            const auto node = again.circuit->get_node_id("d") - 1;
            for (const auto& point : result.timepoints) wave[k].push_back(point.node_voltages.at(node));
        }
        EXPECT_LT(std::abs(ac[0] - ac[1]), 1e-6 * std::abs(ac[1])) << sign;
        EXPECT_NEAR(noise[0], noise[1], 1e-6 * noise[1]) << sign;
        ASSERT_EQ(wave[0].size(), wave[1].size());
        Real worst = 0.0, swing = 0.0;
        for (std::size_t i = 0; i < wave[0].size(); ++i) {
            worst = std::max(worst, std::abs(wave[0][i] - wave[1][i]));
            swing = std::max(swing, std::abs(wave[1][i] - wave[1][0]));
        }
        EXPECT_GT(swing, 1.0) << sign;
        EXPECT_LT(worst, 1e-5) << sign;
    }
}

// An M that is no multiplier is named and the device stays single, as at
// level 1; the library refuses such parameters. With M=0 a netlist has no
// such device (test_zero_and_negative_values.cpp)
TEST(Level3Multiplier, MustBePositive) {
    const std::string model = "\n.model m NMOS(LEVEL=3 VTO=0.7 " + kChannel + ")";
    for (const char* m : {"-1", "-2"}) {
        const std::string deck = "Vd d 0 1\nM1 d d 0 0 m W=10u L=2u M=" + std::string(m) + model;
        EXPECT_NE(warnings_of(deck).find("M1: MOSFET parallel multiplier M must be positive"), std::string::npos) << m;
        const auto parsed = parse(deck);
        const auto* device = dynamic_cast<const devices::MOSFET_Level3_N*>(parsed.circuit->get_device("M1").get());
        ASSERT_TRUE(device);
        EXPECT_EQ(device->parameters().copies, 1.0);
    }
    for (const Real m : {0.0, -2.0}) {
        devices::MOSFETLevel3Params p;
        p.copies = m;
        EXPECT_FALSE(p.validate());
    }
    EXPECT_EQ(warnings_of("Vd d 0 1\nM1 d d 0 0 m W=10u L=2u M=2" + model), "");
}

// KF gm^2 / (Cox Weff Leff f^AF) and 4 k T (2/3) gm for each of M copies:
// both regions and modes, LD and WD, AF, M, the default TOX, a PMOS at 125 C
TEST(Level3Noise, FlickerAndThermalFollowNgspice) {
    struct Reference {
        int sign, temperature;
        const char *card, *element;
        double f, vg, vd, flicker, thermal;  // [A^2/Hz]
    };
    const Reference references[] = {
        {1, 27, "TOX=5e-8", "", 1e3, 2, 3, 9.071260e-24, 1.236976e-24},
        {1, 27, "TOX=5e-8 AF=1.2", "", 1e3, 2, 3, 2.278598e-24, 1.236976e-24},
        {1, 27, "TOX=5e-8 LD=.2u WD=.5u", "", 1e3, 2, 3, 1.594557e-23, 1.391598e-24},
        {1, 27, "TOX=5e-8", " M=3", 1e3, 2, 3, 2.721378e-23, 3.710929e-24},
        {1, 27, "TOX=5e-8", "", 1e4, 4, .3, 6.515802e-26, 3.315213e-25},
        {1, 27, "TOX=5e-8", "", 1e3, 2, -1, 7.239780e-24, 1.105071e-24},
        {-1, 125, "TOX=5e-8", "", 1e3, 2, 3, 4.869901e-24, 1.202253e-24},
        {1, 27, "", "", 1e3, 2, 3, 1.814252e-23, 1.236976e-24},
    };
    for (const auto& r : references) {
        const auto parsed = parse("Vd d 0 " + std::to_string(r.sign * r.vd) + "\nVg g 0 " + std::to_string(r.sign * r.vg) +
                                  "\nM1 d g 0 0 m W=10u L=2u" + r.element + "\n.model m " + (r.sign > 0 ? "NMOS" : "PMOS") +
                                  "(LEVEL=3 VTO=" + (r.sign > 0 ? "0.7" : "-0.7") +
                                  " KP=2e-5 KAPPA=0 GAMMA=0.5 PHI=0.6 KF=1e-26 " + r.card + ")\n.options temp=" +
                                  std::to_string(r.temperature));
        solvers::DCSolver solver(*parsed.circuit, parsed.config);
        DenseVector x;
        SolverStats stats;
        ASSERT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS);
        const auto sources = parsed.circuit->get_device("M1")->get_noise_sources(x, r.f);
        const std::string where = std::string(r.card) + r.element + " VD=" + std::to_string(r.sign * r.vd);
        ASSERT_EQ(sources.size(), 2u) << where;
        EXPECT_EQ(sources[0].name, "M1_thermal");
        EXPECT_NEAR(sources[0].spectral_density, r.thermal, 1e-5 * r.thermal) << where;
        EXPECT_EQ(sources[1].name, "M1_flicker");
        EXPECT_NEAR(sources[1].spectral_density, r.flicker, 1e-5 * r.flicker) << where;
    }
}

// KF and AF draw no warning; a negative KF does and gives no noise
TEST(Level3Noise, KfAndAfAreRead) {
    const std::string deck = "Vd d 0 1\nM1 d d 0 0 NX W=10u L=2u\n.model NX NMOS(LEVEL=3 VTO=0.7 AF=1.1 KF=";
    EXPECT_EQ(warnings_of(deck + "1e-26)"), "");
    EXPECT_NE(warnings_of(deck + "-1e-26)").find("MOSFET model NX (level 3): a negative kf is not used"),
              std::string::npos)
        << warnings_of(deck + "-1e-26)");
    const auto parsed = parse(deck + "-1e-26)");
    EXPECT_EQ(parsed.circuit->get_device("M1")->get_noise_sources({1.0, 0.0}, 1e3).size(), 1u);
}
