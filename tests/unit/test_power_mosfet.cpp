// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Power MOSFETs of cards of type VDMOS: the channel, the gate charges, the
// resistances with quasi-saturation, the body diode and the temperature. The
// names are those of the ngspice manual (section 7.7). The reference values
// are of ngspice-47 (run 2026-12-25 with reltol=1e-9 abstol=1e-15 gmin=1e-15
// vntol=1e-12); the others follow from the equations in power_mosfet.hpp.

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <memory>
#include <numbers>
#include <sstream>
#include <string>
#include <vector>

#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/spdlog.h>

#include "kirimaspice/core/constants.hpp"
#include "kirimaspice/devices/power_mosfet.hpp"
#include "kirimaspice/devices/resistor.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/ac_solver.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"

using namespace kirimaspice;

namespace {

// Everything at once; VTO stands for itself, as its sign is that of the channel
const std::string kFull =
    "KP=15 LAMBDA=0.02 THETA=0.05 MTRIODE=0.7 RD=30m RS=9m RG=4 RB=11m RDS=1e7 RQ=0.3 VQ=5 KSUBTHRES=0.2 "
    "CGS=1.1n CGDMAX=1.5n CGDMIN=40p A=0.4 IS=30p N=1.1 CJO=1.2n VJ=0.75 M=0.4 BV=120 IBV=1m TT=100n "
    "TCVTH=-5m MU=-1.8 TEXP0=1.7 ";
// The channel alone: a square law without weak inversion, no body diode's
// charge and no resistance
const std::string kChannel = "VTO=2 KP=5 KSUBTHRES=0 CGS=0 CGDMAX=0 CGDMIN=0 CJO=0 ";

parser::NetlistParseResult parse(const std::string& card, const std::string& line = "M1 d g 0 QM",
                                 const std::string& more = "") {
    parser::NetlistParser parser;
    return parser.parse_string("t\nVG g 0 0 AC 1\nVD d 0 0\n" + line + "\n.model QM VDMOS " + card + "\n" + more +
                               ".options reltol=1e-9 abstol=1e-15 vntol=1e-12 gmin=1e-15\n.end\n");
}

// The node voltages, then the currents of VG and VD
DenseVector solve(parser::NetlistParseResult& parsed, double vg, double vd, double celsius = 27.0) {
    parsed.circuit->get_device("VG")->set_parameter("dc", vg);
    parsed.circuit->get_device("VD")->set_parameter("dc", vd);
    parsed.config.temperature = core::celsius_to_kelvin(celsius);
    solvers::DCSolver solver(*parsed.circuit, parsed.config);
    DenseVector x;
    SolverStats stats;
    EXPECT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS);
    return x;
}

// The current into the drain
double drain_current(const std::string& card, double vg, double vd, double celsius = 27.0,
                     const std::string& line = "M1 d g 0 QM") {
    auto parsed = parse(card, line);
    const auto x = solve(parsed, vg, vd, celsius);
    return -x[parsed.circuit->num_nodes()];
}

std::shared_ptr<devices::PowerMosfet> channel(const std::string& card, const std::string& line = "M1 d g 0 QM") {
    auto found = std::dynamic_pointer_cast<devices::PowerMosfet>(parse(card, line).circuit->get_device("M1"));
    if (!found) throw std::runtime_error("no channel");
    return found;
}

std::string warnings_of(const std::string& card, const std::string& line = "M1 d g 0 QM") {
    std::ostringstream captured;
    auto sink = std::make_shared<spdlog::sinks::ostream_sink_mt>(captured);
    sink->set_pattern("%v");
    auto logger = std::make_shared<spdlog::logger>("power_mosfet", sink);
    logger->set_level(spdlog::level::warn);
    const auto previous = spdlog::default_logger();
    spdlog::set_default_logger(logger);
    parse(card, line);
    spdlog::set_default_logger(previous);
    return captured.str();
}

std::string error_of(const std::string& card, const std::string& line = "M1 d g 0 QM") {
    try {
        parse(card, line);
    } catch (const std::exception& e) {
        return e.what();
    }
    return "";
}

}  // namespace

TEST(PowerMosfet, CurrentsOfNgspice47) {
    struct Point {
        double vgs, vds, id;
    };
    const auto check = [](bool p_channel, double celsius, const std::vector<Point>& points) {
        const std::string card = (p_channel ? "PCHAN VTO=-3.4 " : "VTO=3.4 ") + kFull;
        const double sign = p_channel ? -1.0 : 1.0;
        for (const auto& [vgs, vds, id] : points) {
            SCOPED_TRACE(card.substr(0, 8) + " " + std::to_string(celsius) + " " + std::to_string(vgs) + " " +
                         std::to_string(vds));
            EXPECT_NEAR(sign * drain_current(card, sign * vgs, sign * vds, celsius), id, 1e-5 * std::abs(id));
        }
    };
    const std::vector<Point> at_tnom = {{2.9, 5, 0.002053905}, {3.6, 20, 0.6909804}, {4.5, 0.3, 1.943378},
                                        {6, 1, 7.512511},      {8, 10, 37.29749},    {10, 0.1, 1.559474},
                                        {0, -0.8, -5.600762},  {0, 125, 424.077}};
    check(false, 27.0, at_tnom);
    check(true, 27.0, at_tnom);
    check(false, 85.0, {{2.9, 5, 0.02158064}, {3.6, 20, 1.790826}, {4.5, 0.3, 1.726351}, {6, 1, 6.370318},
                        {8, 10, 33.52691}, {10, 0.1, 1.229864}, {0, -0.8, -11.41762}});
    // TCVTH moves VTO as it is written on the card, so that -5 mV/K makes the
    // threshold of a P channel larger
    check(true, 85.0, {{2.9, 5, 8.78603e-05}, {3.6, 20, 0.07393753}, {4.5, 0.3, 1.180519}, {6, 1, 5.865461},
                       {8, 10, 32.90672}, {10, 0.1, 1.203829}, {0, -0.8, -11.41762}});
}

TEST(PowerMosfet, DefaultsAreThoseOfNgspice47) {
    const auto n = channel(""), p = channel("PCHAN");
    EXPECT_EQ(n->get_parameter("VTO"), 3.0);
    EXPECT_EQ(n->get_parameter("KP"), 20.0);
    EXPECT_EQ(p->get_parameter("VTO"), -3.0);
    EXPECT_EQ(p->get_parameter("KP"), 10.0);
    for (const auto& device : {n, p}) {
        EXPECT_EQ(device->get_parameter("KSUBTHRES"), 0.1);
        EXPECT_EQ(device->get_parameter("CGS"), 1.4e-9);
        EXPECT_EQ(device->get_parameter("CGDMAX"), 2e-9);
        EXPECT_EQ(device->get_parameter("CGDMIN"), 2e-11);
        EXPECT_EQ(device->get_parameter("A"), 1.0);
    }
}

// Without weak inversion the channel is SPICE's level 1 with W / L = 1, whose
// voltage in the triode region MTRIODE scales and whose mobility THETA lowers
TEST(PowerMosfet, ChannelIsASquareLaw) {
    const auto id = [](const std::string& card, double vgs, double vds) {
        return channel(kChannel + card)->drain_current(vgs, vds).value;
    };
    EXPECT_NEAR(id("", 5.0, 4.0), 2.5 * 9.0, 1e-12);
    EXPECT_NEAR(id("", 5.0, 1.0), 5.0 * (3.0 - 0.5), 1e-12);
    EXPECT_NEAR(id("LAMBDA=0.1", 5.0, 4.0), 2.5 * 9.0 * 1.4, 1e-12);
    EXPECT_NEAR(id("THETA=0.2", 5.0, 4.0), 2.5 * 9.0 / 1.6, 1e-12);
    EXPECT_NEAR(id("MTRIODE=0.5", 5.0, 4.0), 5.0 * 2.0 * (3.0 - 1.0), 1e-12);
    EXPECT_NEAR(id("MTRIODE=0.5", 5.0, 7.0), 2.5 * 9.0, 1e-12);
    EXPECT_NEAR(id("SUBSHIFT=0.5", 5.0, 4.0), 2.5 * 6.25, 1e-12);
    EXPECT_EQ(id("", 1.9, 4.0), 0.0);
    // Drain and source exchanged: from VGD = 5 V, the current from source to drain
    EXPECT_NEAR(id("LAMBDA=0.1", 4.0, -1.0), -5.0 * (3.0 - 0.5) * 1.1, 1e-12);
}

// Far below the threshold V = KSUBTHRES exp((VGS - VTO) / KSUBTHRES), so that
// the current falls by e^2 for every KSUBTHRES; at the threshold it is
// KP / 2 (KSUBTHRES ln 2)^2
TEST(PowerMosfet, WeakInversionIsExponential) {
    const auto device = channel("VTO=2 KP=5 KSUBTHRES=0.15");
    const auto id = [&](double vgs) { return device->drain_current(vgs, 5.0).value; };
    EXPECT_NEAR(id(2.0), 2.5 * std::pow(0.15 * std::numbers::ln2, 2), 1e-14);
    EXPECT_NEAR(std::log(id(-1.0) / id(-1.15)), 2.0, 1e-7);
    EXPECT_NEAR(id(200.0), 5.0 * (198.0 - 2.5) * 5.0, 1e-9);  // no overflow far above it
    const auto hot = channel("VTO=2 KP=5 KSUBTHRES=0.15 TKSUBTHRES1=2m TKSUBTHRES2=10u MU=0");
    hot->set_temperature(core::celsius_to_kelvin(127.0));
    EXPECT_NEAR(hot->drain_current(2.0, 5.0).value, 2.5 * std::pow(0.15 * 1.3 * std::numbers::ln2, 2), 1e-13);
}

TEST(PowerMosfet, SlopesAreThoseOfTheCurrent) {
    for (const std::string polarity : {"VTO=3.4 ", "PCHAN VTO=-3.4 "}) {
        const auto device = channel(polarity + kFull);
        for (const auto& [vgs, vds] : {std::pair{3.0, 5.0}, {4.5, 0.4}, {6.0, 9.0}, {5.0, -0.7}, {2.0, -3.0}}) {
            SCOPED_TRACE(std::to_string(vgs) + " " + std::to_string(vds));
            const auto i = device->drain_current(vgs, vds);
            const double h = 1e-5;
            const double gm = (device->drain_current(vgs + h, vds).value - device->drain_current(vgs - h, vds).value) / (2 * h);
            const double gds = (device->drain_current(vgs, vds + h).value - device->drain_current(vgs, vds - h).value) / (2 * h);
            EXPECT_NEAR(i.slope[0], gm, 1e-7 * (std::abs(gm) + std::abs(gds)));
            EXPECT_NEAR(i.slope[1], gds, 1e-7 * (std::abs(gm) + std::abs(gds)));
        }
    }
}

// CGD goes from CGDMIN far below VGD = 0 to CGDMAX far above it
TEST(PowerMosfet, GateDrainCapacitanceAndItsCharge) {
    const auto device = channel("CGDMAX=1.5n CGDMIN=40p A=0.4");
    const double s = 1.46e-9 / (1.0 + std::numbers::pi / 2.0);
    EXPECT_NEAR(device->gate_drain_charge(1e12).c, 1.5e-9, 1e-18);
    EXPECT_NEAR(device->gate_drain_charge(-1e12).c, 40e-12, 1e-18);
    EXPECT_NEAR(device->gate_drain_charge(0.0).c, 1.5e-9 - s, 1e-20);
    EXPECT_NEAR(device->gate_drain_charge(2.0).c, 1.5e-9 - s + s * std::tanh(0.8), 1e-20);
    EXPECT_NEAR(device->gate_drain_charge(-20.0).c, 1.5e-9 - s + s * std::atan(-8.0), 1e-20);
    EXPECT_EQ(device->gate_drain_charge(0.0).q, 0.0);
    for (const double v : {-60.0, -3.0, -0.1, 0.1, 1.0, 40.0}) {
        const double h = 1e-4;
        EXPECT_NEAR((device->gate_drain_charge(v + h).q - device->gate_drain_charge(v - h).q) / (2 * h),
                    device->gate_drain_charge(v).c, 1e-16) << v;
    }
    EXPECT_NEAR(channel("CGDMAX=1.5n CGDMIN=40p A=0")->gate_drain_charge(3.0).c, 1.5e-9 - s, 1e-20);
}

// The capacitance that the gate source sees at a low frequency, where the
// resistances take no voltage: CGS and the CGD of VGD
TEST(PowerMosfet, InputCapacitanceInAc) {
    for (const bool p_channel : {false, true}) {
        auto parsed = parse((p_channel ? "PCHAN VTO=-3.4 " : "VTO=3.4 ") + kFull, "M1 d g 0 QM M=2");
        const double sign = p_channel ? -1.0 : 1.0;
        solve(parsed, sign * 1.0, sign * 21.0);
        solvers::ACSolver ac(*parsed.circuit, parsed.config);
        const auto result = ac.solve_sweep({.start_freq = 1e3, .stop_freq = 1e3, .num_points = 1});
        ASSERT_FALSE(result.frequency_points.empty());
        const auto i = result.frequency_points[0].solution[parsed.circuit->num_nodes() - 1];
        const double cgd = channel("VTO=3.4 " + kFull)->gate_drain_charge(-20.0).c;
        EXPECT_NEAR(-i.imag() / (2.0 * std::numbers::pi * 1e3), 2.0 * (1.1e-9 + cgd), 1e-14);
    }
}

// R = RD + RQ VDS / (VDS + VQ) between the terminal and the inner drain, and
// RD alone for a reversed voltage. In AC its change with VDS counts too
TEST(PowerMosfet, QuasiSaturation) {
    const std::string card = "VTO=2 KP=50 RD=0.1 RQ=0.4 VQ=6 KSUBTHRES=0 CJO=0 CGS=0 CGDMAX=0 CGDMIN=0";
    const auto resistance = [&](double vg, double vd) {
        auto parsed = parse(card);
        const auto x = solve(parsed, vg, vd);
        const double inner = x[parsed.circuit->get_node_id("M1#drain") - 1];
        return (vd - inner) / -x[parsed.circuit->num_nodes()];
    };
    EXPECT_NEAR(resistance(10.0, 2.0), 0.1 + 0.4 * 2.0 / 8.0, 1e-9);
    EXPECT_NEAR(resistance(10.0, 12.0), 0.1 + 0.4 * 12.0 / 18.0, 1e-9);
    EXPECT_NEAR(resistance(10.0, -0.1), 0.1, 1e-9);

    auto parsed = parse(card);
    solve(parsed, 10.0, 2.0);
    parsed.circuit->get_device("VG")->set_parameter("acmag", 0.0);
    parsed.circuit->get_device("VD")->set_parameter("acmag", 1.0);
    solvers::ACSolver ac(*parsed.circuit, parsed.config);
    const auto result = ac.solve_sweep({.start_freq = 1.0, .stop_freq = 1.0, .num_points = 1});
    ASSERT_FALSE(result.frequency_points.empty());
    const double h = 1e-4;
    const double slope = (drain_current(card, 10.0, 2.0 + h) - drain_current(card, 10.0, 2.0 - h)) / (2 * h);
    EXPECT_NEAR(-result.frequency_points[0].solution[parsed.circuit->num_nodes()].real(), slope, 1e-6 * slope);
}

TEST(PowerMosfet, TemperatureOfTheResistances) {
    const auto resistance = [](const std::string& card, const char* name) {
        auto parsed = parse(card);
        const auto device = parsed.circuit->get_device(name);
        device->set_temperature(core::celsius_to_kelvin(127.0));
        if (const auto drift = std::dynamic_pointer_cast<devices::DriftResistance>(device)) return drift->resistance(5.0).value;
        return std::dynamic_pointer_cast<devices::Resistor>(device)->resistance();
    };
    const double r = 400.15 / 300.15;
    EXPECT_NEAR(resistance("RD=2 TRD1=3m TRD2=10u", "M1#rd"), 2.0 * 1.4, 1e-12);
    EXPECT_NEAR(resistance("RD=2 TRD1=3m TEXP0=1.7", "M1#rd"), 2.0 * std::pow(r, 1.7), 1e-12);
    EXPECT_NEAR(resistance("RD=2 RQ=3 VQ=5", "M1#rd"), 2.0 + 1.5 * std::pow(r, 0.3), 1e-12);
    EXPECT_NEAR(resistance("RD=2 RQ=3 VQ=-5 TEXP1=2", "M1#rd"), 2.0 + 1.5 * r * r, 1e-12);
    EXPECT_NEAR(resistance("RS=2 TRS1=3m TRS2=10u", "M1#rs"), 2.0 * 1.4, 1e-12);
    EXPECT_NEAR(resistance("RG=2 TRG1=3m TRG2=10u", "M1#rg"), 2.0 * 1.4, 1e-12);
    EXPECT_NEAR(resistance("RB=2 TRB1=3m TRB2=10u", "M1#rb"), 2.0 * 1.4, 1e-12);
}

// The body diode with RB lies between the terminals, beside the channel, RD and RS
TEST(PowerMosfet, BodyDiode) {
    const std::string diode = "IS=1p N=1.2 RB=0.1 RD=1 RS=1 VTO=3 KSUBTHRES=0.01 ";
    const double vt = core::compute_thermal_voltage(300.15);
    for (const double sign : {1.0, -1.0}) {
        const std::string card = (sign > 0.0 ? "" : "PCHAN VTO=-3 ") + (sign > 0.0 ? diode : diode.substr(0, diode.find("VTO")) + "KSUBTHRES=0.01");
        const double i = -sign * drain_current(card, 0.0, -0.9 * sign);
        EXPECT_NEAR(1.2 * vt * std::log1p(i / 1e-12) + 0.1 * i, 0.9, 1e-7);
        // At BV the current is IBV, and it grows by e for every NBV Vt
        const std::string breakdown = card + " BV=50 IBV=1m NBV=2";
        const double at = sign * drain_current(breakdown, 0.0, 50.0 * sign);
        EXPECT_NEAR(2.0 * vt * std::log(at / 1e-3) + 0.1 * at, 0.0, 1e-6);
    }
}

TEST(PowerMosfet, CopiesAreParallelTransistors) {
    const std::string card = "VTO=3.4 " + kFull;
    for (const auto& [vg, vd] : {std::pair{6.0, 2.0}, {3.0, 30.0}, {0.0, -0.8}, {0.0, 122.0}}) {
        const double one = drain_current(card, vg, vd);
        EXPECT_NEAR(drain_current(card, vg, vd, 27.0, "M1 d g 0 QM M=3"), 3.0 * one, 1e-8 * std::abs(one)) << vg << " " << vd;
    }
}

// The channel's noise: 4 k T (2/3) gm and KF I^AF / (f Cox^2) with the oxide
// of 100 nm that ngspice-47 takes; M copies are independent of each other
TEST(PowerMosfet, NoiseOfTheChannel) {
    const std::string card = kChannel + "KF=1e-20 AF=1.4";
    const auto power = [&](const std::string& line, const char* suffix, double frequency) {
        const auto device = channel(card, line);
        DenseVector x(2);
        x[device->nodes()[0] - 1] = 4.0;
        x[device->nodes()[1] - 1] = 5.0;
        for (const auto& source : device->get_noise_sources(x, frequency)) {
            if (source.name.ends_with(suffix)) return source.spectral_density;
        }
        return 0.0;
    };
    const double oxide = core::OXIDE_PERMITTIVITY / 1e-7;
    const double thermal = 4.0 * 1.380649e-23 * 300.15 * 2.0 / 3.0 * 15.0;
    const double flicker = 1e-20 * std::pow(22.5, 1.4) / (10.0 * oxide * oxide);
    EXPECT_NEAR(power("M1 d g 0 QM", "_thermal", 10.0), thermal, 1e-9 * thermal);
    EXPECT_NEAR(power("M1 d g 0 QM", "_flicker", 10.0), flicker, 1e-9 * flicker);
    EXPECT_NEAR(power("M1 d g 0 QM M=4", "_thermal", 10.0), 4.0 * thermal, 4e-9 * thermal);
    EXPECT_NEAR(power("M1 d g 0 QM M=4", "_flicker", 10.0), 4.0 * flicker, 4e-9 * flicker);
}

// A constant current into the gate raises it by the charges of CGS and CGD
TEST(PowerMosfet, GateChargeInTheTransient) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string(
        "t\nIG 0 g PWL(0 0 1n 1m)\nVD d 0 10\nRG g 0 1e12\nM1 d g 0 QM\n"
        ".model QM VDMOS VTO=30 CGS=1n CGDMAX=2n CGDMIN=0.1n A=0.5\n.options reltol=1e-6\n.end\n");
    parsed.config.temperature = 300.15;
    solvers::TransientSolver solver(*parsed.circuit, parsed.config);
    const auto result = solver.solve(0.0, 20e-6, 10e-9);
    ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
    const auto device = channel("VTO=30 CGS=1n CGDMAX=2n CGDMIN=0.1n A=0.5");
    const auto gate = parsed.circuit->get_node_id("g") - 1;
    for (const auto& point : result.timepoints) {
        if (point.time < 1e-6) continue;
        const double v = point.node_voltages[gate];
        const double charge = 1e-9 * v + device->gate_drain_charge(v - 10.0).q - device->gate_drain_charge(-10.0).q;
        ASSERT_NEAR(charge, 1e-3 * (point.time - 0.5e-9), 2e-12) << point.time;
    }
    EXPECT_GT(result.timepoints.back().node_voltages[gate], 10.0);  // through both branches of CGD
}

TEST(PowerMosfet, FormsOfTheCard) {
    const auto type = [](const std::string& card) { return channel(card)->type(); };
    EXPECT_EQ(type("(VTO=4)"), DeviceType::POWER_MOSFET_N);
    EXPECT_EQ(type("NCHAN VTO=4"), DeviceType::POWER_MOSFET_N);
    EXPECT_EQ(type("(pchan VTO=-4)"), DeviceType::POWER_MOSFET_P);
    EXPECT_EQ(type("Pchan (VTO=-4)"), DeviceType::POWER_MOSFET_P);
    EXPECT_EQ(type("VTO=-4 PCHAN KP=3"), DeviceType::POWER_MOSFET_P);
    // What a card tells its reader, and the parameters of THERMAL
    EXPECT_EQ(warnings_of("(Vto=4 mfg=Some_Maker Vds=100 Ron=40m Qg=60n Rthjc=1 Rthca=20 Cthj=1m)"), "");
    EXPECT_NE(warnings_of("FOO=1").find("VDMOS model QM: foo is not used"), std::string::npos) << warnings_of("FOO=1");
    EXPECT_NE(warnings_of("RD=1 RQ=1").find("rq without vq is not used"), std::string::npos);
    EXPECT_NE(warnings_of("RD=1 VQ=1").find("vq without rq is not used"), std::string::npos);
    EXPECT_NE(warnings_of("RQ=1 VQ=1").find("rq without rd is not used"), std::string::npos);
    EXPECT_EQ(warnings_of("RD=1 RQ=1 VQ=1"), "");
}

TEST(PowerMosfet, FormsOfTheElementLine) {
    EXPECT_EQ(warnings_of("VTO=4", "M1 d g 0 0 QM"), "");  // as LTspice writes it
    EXPECT_NE(error_of("VTO=4", "M1 d g 0 d QM").find("bulk at its source"), std::string::npos);
    EXPECT_NE(error_of("VTO=4", "M1 d g 0 tj tc QM THERMAL").find("THERMAL"), std::string::npos);
    EXPECT_NE(error_of("VTO=4", "M1 d g 0 QM THERMAL").find("THERMAL"), std::string::npos);
    EXPECT_EQ(error_of("VTO=4\n.model NM NMOS VTO=1", "M1 d g 0 QM\nM2 d g 0 thermal NM"), "");  // a node
    EXPECT_NE(warnings_of("VTO=4", "M1 d g 0 QM W=1").find("'W=1' is not used"), std::string::npos);
    EXPECT_NE(error_of("VTO=4", "M1 d g 0 QM M=-1"), "");
}

TEST(PowerMosfet, ValuesThatTheModelCannotTakeAreErrors) {
    EXPECT_NE(error_of("KP=0").find("KP must be positive"), std::string::npos) << error_of("KP=0");
    EXPECT_NE(error_of("CGS=-1p").find("must not be negative"), std::string::npos);
    EXPECT_NE(error_of("FC=1").find("FC must be below 1"), std::string::npos);
    EXPECT_NE(error_of("MTRIODE=0").find("MTRIODE must be positive"), std::string::npos);
}

// The names of .STEP, .SENS and Monte Carlo; a value that is refused leaves
// the element as it was
TEST(PowerMosfet, SetAndGetByName) {
    const auto device = channel("VTO=3.4 " + kFull);
    ASSERT_TRUE(device->set_parameter("vto", 2.5));
    ASSERT_TRUE(device->set_parameter("LAMBDA", 0.0));
    EXPECT_EQ(device->get_parameter("VTH0"), 2.5);
    std::string card = "VTO=2.5 " + kFull;
    card.replace(card.find("LAMBDA=0.02"), 11, "LAMBDA=0");
    EXPECT_FALSE(device->set_parameter("KP", -1.0));
    EXPECT_FALSE(device->set_parameter("RD", 1.0));  // another element
    EXPECT_FALSE(device->get_parameter("IS").has_value());
    EXPECT_EQ(device->drain_current(5.0, 3.0).value, channel(card)->drain_current(5.0, 3.0).value);

    auto parsed = parse("RD=1 RQ=2 VQ=4");
    const auto drift = std::dynamic_pointer_cast<devices::DriftResistance>(parsed.circuit->get_device("M1#rd"));
    ASSERT_TRUE(drift);
    ASSERT_TRUE(drift->set_parameter("RQ", 6.0));
    EXPECT_FALSE(drift->set_parameter("RD", 0.0));
    EXPECT_FALSE(drift->set_parameter("KP", 1.0));
    EXPECT_NEAR(drift->resistance(4.0).value, 1.0 + 3.0, 1e-12);
}
