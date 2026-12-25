// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The quasi-saturation of a bipolar transistor: with RCO an epitaxial layer
// lies between RC and the intrinsic collector (devices::EpitaxialLayer). The
// equations are those of G. M. Kull and others (IEEE Trans. Electron Devices
// ED-32, 1985) as the PSpice Reference Guide gives them ("Bipolar transistor
// equations for quasi-saturation effect" and "... temperature effect").
// The reference values are of ngspice-47 (run 2026-12-25 with reltol=1e-9
// abstol=1e-18 gmin=1e-18 vntol=1e-12) at operating points of forward
// operation, where that program has the same current.

#include <gtest/gtest.h>

#include <cmath>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/spdlog.h>

#include "kirimaspice/core/constants.hpp"
#include "kirimaspice/core/device_utils.hpp"
#include "kirimaspice/devices/epitaxial_layer.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/ac_solver.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"

using namespace kirimaspice;

namespace {

const std::string kCurrents = "IS=2e-16 BF=120 BR=3 VAF=60 VAR=12 IKF=20m IKR=5m ISE=1e-14 NE=1.6 ISC=2e-14 NC=1.8 ";

parser::NetlistParseResult parse(const std::string& type, const std::string& card, double vbe, double vce,
                                 const std::string& line = "", const std::string& ac = "") {
    std::ostringstream netlist;
    netlist.precision(17);
    netlist << "t\nVC c 0 " << vce << "\nVB b 0 " << vbe << ac << "\nQ1 c b 0 QM " << line << "\n.model QM " << type << " " << card
            << "\n.options reltol=1e-9 abstol=1e-18 gmin=1e-18 vntol=1e-12\n.end\n";
    parser::NetlistParser parser;
    return parser.parse_string(netlist.str());
}

struct Currents {
    double collector, base;
};

Currents currents(const std::string& type, const std::string& card, double celsius, double vbe, double vce,
                  const std::string& line = "") {
    auto parsed = parse(type, card, vbe, vce, line);
    parsed.config.temperature = core::celsius_to_kelvin(celsius);
    solvers::DCSolver solver(*parsed.circuit, parsed.config);
    DenseVector solution;
    SolverStats stats;
    EXPECT_EQ(solver.solve(solution, stats), ConvergenceStatus::SUCCESS);
    return {-solver.get_branch_current("VC").value_or(NAN), -solver.get_branch_current("VB").value_or(NAN)};
}

std::shared_ptr<devices::EpitaxialLayer> layer(const std::string& card, double celsius = 27.0, const std::string& line = "",
                                               const std::string& type = "NPN") {
    auto parsed = parse(type, card, 0.7, 1.0, line);
    auto found = std::dynamic_pointer_cast<devices::EpitaxialLayer>(parsed.circuit->get_device("Q1#rco"));
    if (!found) throw std::runtime_error("no epitaxial layer");
    found->set_temperature(core::celsius_to_kelvin(celsius));
    return found;
}

std::string warnings_of(const std::string& card) {
    std::ostringstream captured;
    auto sink = std::make_shared<spdlog::sinks::ostream_sink_mt>(captured);
    sink->set_pattern("%v");
    auto logger = std::make_shared<spdlog::logger>("bjt_quasi_saturation", sink);
    logger->set_level(spdlog::level::warn);
    const auto previous = spdlog::default_logger();
    spdlog::set_default_logger(logger);
    parse("NPN", card, 0.7, 1.0);
    spdlog::set_default_logger(previous);
    return captured.str();
}

const std::vector<std::pair<double, double>> kVoltages = {
    {0.72, 0.1}, {0.72, -5.0}, {0.75, 0.74}, {0.7, 0.7}, {0.1, 0.72}, {-1.0, 0.68}, {-3.0, -1.0}};

void expect_same(const devices::EpitaxialLayer& a, const devices::EpitaxialLayer& b) {
    for (const auto& [vbc, vbw] : kVoltages) {
        const auto x = a.evaluate(vbc, vbw), y = b.evaluate(vbc, vbw);
        EXPECT_NEAR(x.current.value, y.current.value, 1e-12 * std::abs(y.current.value));
        EXPECT_NEAR(x.qbc.value, y.qbc.value, 1e-12 * y.qbc.value);
        EXPECT_NEAR(x.qbw.value, y.qbw.value, 1e-12 * y.qbw.value);
    }
}

}  // namespace

TEST(BjtQuasiSaturation, CurrentsOfNgspice47) {
    struct Point {
        double vbe, vce, ic, ib;
    };
    struct Reference {
        std::string type, card;
        double celsius;
        std::vector<Point> points;
    };
    const std::vector<Reference> references = {
        {"NPN", "RCO=50", 27.0,
         {{0.8, 3, 0.004284522, 4.762395e-05}, {0.8, 0.6, 0.004107852, 4.762459e-05},
          {0.75, 0.15, 0.0006887018, 1.009324e-05}, {0.85, 1.2, 0.01757642, 0.000321551}}},
        {"NPN", "RCO=80 VO=2 GAMMA=1e-9 RC=9 RB=40 RE=.6", 27.0,
         {{0.8, 3, 0.003755307, 4.105166e-05}, {0.8, 0.6, 0.003609956, 4.13136e-05},
          {0.75, 0.15, 0.0006720021, 9.1268e-06}, {0.85, 1.2, 0.01156125, 0.0002041779}}},
        {"PNP", "RCO=80 VO=2 GAMMA=1e-9 RC=9 RB=40 RE=.6", 27.0,
         {{0.8, 3, 0.003755307, 4.105166e-05}, {0.8, 0.6, 0.003609956, 4.13136e-05},
          {0.75, 0.15, 0.0006720021, 9.1268e-06}, {0.85, 1.2, 0.01156125, 0.0002041779}}},
        {"NPN", "RCO=80 VO=2 GAMMA=1e-9 TNOM=50", 85.0,
         {{0.8, 3, 0.002111104, 2.168338e-05}, {0.8, 0.6, 0.002024068, 2.168444e-05},
          {0.75, 0.15, 0.0004207317, 7.923212e-06}, {0.85, 1.2, 0.007877276, 0.0001065759}}},
    };
    for (const auto& r : references) {
        SCOPED_TRACE(r.type + " " + r.card);
        const double s = r.type == "NPN" ? 1.0 : -1.0;
        for (const auto& p : r.points) {
            const auto i = currents(r.type, kCurrents + r.card, r.celsius, s * p.vbe, s * p.vce);
            EXPECT_NEAR(s * i.collector, p.ic, 3e-5 * p.ic) << p.vbe << " " << p.vce;
            EXPECT_NEAR(s * i.base, p.ib, 3e-5 * p.ib) << p.vbe << " " << p.vce;
        }
    }
}

// The current and the charges, and that the first is the same in both
// directions (ngspice-47 leaves the injection out in one of them)
TEST(BjtQuasiSaturation, EquationsOfTheLayer) {
    const double rco = 80, vo = 2, gamma = 1e-9, qco = 3e-12, vt = core::compute_thermal_voltage(300.15);
    const auto q = layer("RCO=80 VO=2 GAMMA=1e-9 QCO=3p");
    const auto k = [&](double v) { return std::sqrt(1.0 + gamma * std::exp(v / vt)); };
    for (const auto& [vbc, vbw] : kVoltages) {
        const double kc = k(vbc), kw = k(vbw), across = vbc - vbw;
        const double expected = (vt * (kc - kw - std::log((1.0 + kc) / (1.0 + kw))) + across) / (rco * (1.0 + std::abs(across) / vo));
        const auto s = q->evaluate(vbc, vbw);
        EXPECT_NEAR(s.current.value, expected, 1e-13 * (1.0 + std::abs(expected)));
        EXPECT_NEAR(s.qbc.value, qco * (kc - 1.0), 1e-15 * qco * kc);
        EXPECT_NEAR(s.qbw.value, qco * (kw - 1.0), 1e-15 * qco * kw);
        EXPECT_NEAR(q->evaluate(vbw, vbc).current.value, -s.current.value, 1e-15 * std::abs(expected));
        // The slopes are those of the values
        const double h = 1e-6;
        const auto c1 = q->evaluate(vbc + h, vbw), c0 = q->evaluate(vbc - h, vbw);
        const auto w1 = q->evaluate(vbc, vbw + h), w0 = q->evaluate(vbc, vbw - h);
        EXPECT_NEAR(s.current.slope[0], (c1.current.value - c0.current.value) / (2 * h), 1e-6 * std::abs(s.current.slope[0]) + 1e-9);
        EXPECT_NEAR(s.current.slope[1], (w1.current.value - w0.current.value) / (2 * h), 1e-6 * std::abs(s.current.slope[1]) + 1e-9);
        EXPECT_NEAR(s.qbc.slope[0], (c1.qbc.value - c0.qbc.value) / (2 * h), 1e-7 * s.qbc.slope[0] + 1e-18);
        EXPECT_NEAR(s.qbw.slope[1], (w1.qbw.value - w0.qbw.value) / (2 * h), 1e-7 * s.qbw.slope[1] + 1e-18);
    }
}

// The small signal at a low frequency is the slope of the operating points
TEST(BjtQuasiSaturation, AcFollowsTheOperatingPoints) {
    const std::string card = kCurrents + "RCO=80 VO=2 GAMMA=1e-9 QCO=3p";
    for (const std::string type : {"NPN", "PNP"}) {
        for (const auto& [vbe, vce] : {std::pair{0.8, 0.6}, {0.8, 3.0}, {0.6, -0.1}}) {
            SCOPED_TRACE(type + " " + std::to_string(vbe) + " " + std::to_string(vce));
            const double s = type == "NPN" ? 1.0 : -1.0, h = 1e-5;
            const double slope = (currents(type, card, 27.0, s * vbe + h, s * vce).collector -
                                  currents(type, card, 27.0, s * vbe - h, s * vce).collector) / (2 * h);
            auto parsed = parse(type, card, s * vbe, s * vce, "", " AC 1");
            parsed.config.temperature = 300.15;
            solvers::ACSolver solver(*parsed.circuit, parsed.config);
            const auto result = solver.solve_sweep({.start_freq = 1.0, .stop_freq = 2.0, .num_points = 2});
            ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
            // The node voltages, then the current of VC
            const auto collector = result.frequency_points.at(0).solution.at(parsed.circuit->num_nodes() - 1);
            EXPECT_NEAR(-collector.real(), slope, 1e-5 * std::abs(slope));
        }
    }
}

// The layer draws no DC current from the base: with an IS that gives none
// either, the charge through the base is that of the two ends. The ramp is so
// slow that the drop over RCO is a few nV. Backward Euler with fixed steps
// integrates the current without an error.
TEST(BjtQuasiSaturation, BaseCarriesTheChargeOfTheLayer) {
    for (const std::string type : {"NPN", "PNP"}) {
        const double s = type == "NPN" ? 1.0 : -1.0, step = 1e-2, last = 0.75;
        parser::NetlistParser parser;
        auto parsed = parser.parse_string("t\nVB b 0 PWL(0 0 1 " + std::to_string(s * last) + ")\nQ1 0 b 0 QM\n.model QM " + type +
                                          " IS=1e-30 RCO=1m GAMMA=1e-9 QCO=1n\n.options gmin=1e-20\n.end\n");
        parsed.config.transient.method = IntegrationMethod::BACKWARD_EULER;
        parsed.config.transient.use_adaptive_timestep = false;
        solvers::TransientSolver solver(*parsed.circuit, parsed.config);
        const auto result = solver.solve(0.0, 1.0, step);
        ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
        double charge = 0.0;
        for (std::size_t n = 1; n < result.timepoints.size(); ++n) {
            charge -= result.timepoints[n].branch_currents.at(0) * (result.timepoints[n].time - result.timepoints[n - 1].time);
        }
        const double vt = core::compute_thermal_voltage(300.15);
        const double expected = 2.0 * 1e-9 * (std::sqrt(1.0 + 1e-9 * std::exp(last / vt)) - std::sqrt(1.0 + 1e-9));
        EXPECT_NEAR(s * charge, expected, 1e-6 * expected) << type;
    }
}

// RCO is divided by AREA and M, and QCO multiplied by them
TEST(BjtQuasiSaturation, AreaAndM) {
    expect_same(*layer("RCO=60 VO=2 GAMMA=1e-9 QCO=1p", 27.0, "AREA=2 M=3"), *layer("RCO=10 VO=2 GAMMA=1e-9 QCO=6p"));
}

// QUASIMOD=1 scales RCO with the mobility, VO with the mobility and the
// saturation velocity, and GAMMA with the square of the intrinsic density.
// Without it they keep their values.
TEST(BjtQuasiSaturation, TemperatureLaws) {
    const std::string card = "RCO=60 VO=2 GAMMA=1e-9 QCO=1p ";
    expect_same(*layer(card, 85.0), *layer(card + "TNOM=85", 85.0));
    const double t = 358.15, r = t / 300.15;
    const auto at_85 = [&](double cn, double d, double vg) {
        std::ostringstream out;
        out.precision(17);
        out << "TNOM=85 QCO=1p RCO=" << 60 * std::pow(r, cn) << " VO=" << 2 * std::pow(r, cn - d)
            << " GAMMA=" << 1e-9 * r * r * r * std::exp(vg / core::compute_thermal_voltage(t) * (r - 1.0));
        return out.str();
    };
    expect_same(*layer(card + "QUASIMOD=1", 85.0), *layer(at_85(2.42, 0.87, 1.206), 85.0));
    expect_same(*layer(card + "QUASIMOD=1", 85.0, "", "PNP"), *layer(at_85(2.2, 0.52, 1.206), 85.0, "", "PNP"));
    expect_same(*layer(card + "QUASIMOD=1 CN=2 D=0.5 VG=1.1", 85.0), *layer(at_85(2.0, 0.5, 1.1), 85.0));
}

TEST(BjtQuasiSaturation, CardsAndNames) {
    // Without RCO the transistor has no layer, and the others are named
    EXPECT_NE(warnings_of("VO=3 GAMMA=1e-9").find("vo without rco is not used"), std::string::npos) << warnings_of("VO=3 GAMMA=1e-9");
    EXPECT_NE(warnings_of("VO=3 GAMMA=1e-9").find("gamma without rco is not used"), std::string::npos);
    EXPECT_NE(warnings_of("RCO=-1").find("a negative RCO is not used"), std::string::npos);
    EXPECT_EQ(warnings_of("RCO=5 VO=3 GAMMA=1e-9 QCO=1p QUASIMOD=1 VG=1.2 CN=2.4 D=0.9"), "");
    EXPECT_THROW(layer("RCO=0"), std::runtime_error);
    EXPECT_THROW(layer("RCO=5 VO=0"), std::exception);
    EXPECT_THROW(layer("RCO=5 QUASIMOD=2"), std::exception);
    // The layer takes its own parameters by name, the transistor does not
    auto parsed = parse("NPN", "RCO=5 VO=3 RC=2", 0.7, 1.0);
    const auto q = parsed.circuit->get_device("Q1"), e = parsed.circuit->get_device("Q1#rco");
    EXPECT_FALSE(q->set_parameter("RCO", 6.0));
    ASSERT_TRUE(e->set_parameter("rco", 6.0));
    EXPECT_EQ(e->get_parameter("RCO"), 6.0);
    EXPECT_EQ(e->get_parameter("CN"), 2.42);
    EXPECT_FALSE(e->set_parameter("VO", 0.0));
    EXPECT_FALSE(e->set_parameter("RCO", 0.0));
    EXPECT_FALSE(e->set_parameter("BF", 50.0));
    EXPECT_NE(parsed.circuit->get_device("Q1#rc"), nullptr);
}
