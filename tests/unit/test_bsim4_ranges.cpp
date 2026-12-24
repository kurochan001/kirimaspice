// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// How a BSIM4 card's values are completed and checked: the parameters that
// follow from others, the values out of range that are corrected and those
// that are errors (b4temp.c and b4check.c of the BSIM4 4.8.3 code). The drain
// currents are those of ngspice-47 (run 2026-12-25).

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <vector>

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/devices/device_evaluation_error.hpp"
#include "kirimaspice/devices/mosfet_bsim4.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/solvers/temperature_utils.hpp"

using namespace kirimaspice;

namespace {

auto transistor(const std::string& card, const std::string& instance = "") {
    parser::NetlistParser parser;
    return parser.parse_string("t\nVD d 0 1\nVG g 0 0.8\nVB b 0 -0.3\nM1 d g 0 b nm L=0.13u W=0.7u " + instance +
                               "\n.model nm nmos level=14 version=4.8.3 " + card +
                               "\n.options reltol=1e-9 abstol=1e-18 gmin=1e-15 vntol=1e-12\n.op\n.end\n");
}

Real drain_current(const std::string& card) {
    const auto parsed = transistor(card);
    solvers::apply_temperature_to_devices(*parsed.circuit, 300.15);
    solvers::DCSolver solver(*parsed.circuit, parsed.config);
    std::vector<Real> x;
    SolverStats stats;
    EXPECT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS) << card;
    return -x.at(parsed.circuit->num_nodes() - 1);  // the current of VD follows the nodes without ground
}

const devices::BSIM4Params& params(const auto& parsed) {
    return dynamic_cast<const devices::MOSFET_BSIM4_N&>(*parsed.circuit->get_device("M1")).params();
}

std::string error_of(const std::string& card, const std::string& instance = "") {
    try {
        transistor(card, instance);
    } catch (const std::exception& e) {
        return e.what();
    }
    return {};
}

struct Reference {
    const char* card;
    Real current;
};

void agrees(const std::vector<Reference>& references) {
    for (const auto& [card, current] : references) {
        EXPECT_NEAR(drain_current(card), current, 1e-7 * current) << card;
    }
}

}  // namespace

// TOXE = TOXP + DTOX: what the card leaves out follows. With all three, DTOX
// does not count.
TEST(Bsim4Ranges, OxideThicknesses) {
    agrees({
        {"toxe=2.5n dtox=0.3n vth0=0.4", 8.5325888882e-05},
        {"toxp=2.2n dtox=0.3n vth0=0.4", 8.5325888882e-05},
        {"toxp=2.2n vth0=0.4", 9.1572925434e-05},
        {"toxe=2.5n toxp=2n dtox=0.3n vth0=0.4", 9.2747074433e-05},
        {"dtox=0.3n vth0=0.4", 5.5583125228e-05},
    });
}

// NDEP that the card leaves out follows from GAMMA1
TEST(Bsim4Ranges, DopingFromTheBodyEffectCoefficient) {
    agrees({
        {"gamma1=0.3 vth0=0.4", 2.8710141058e-10},
        {"gamma1=0.3", 1.3036866711e-15},
        {"gamma1=0.3 gamma2=0.2 vfb=-0.8", 1.0958741005e-12},
        {"gamma1=0.3 k1=0.35 vth0=0.4", 4.3155790157e-05},
        {"gamma1=0.3 ndep=1e17 vth0=0.4", 6.3189622933e-05},
    });
    EXPECT_NEAR(params(transistor("gamma1=0.3")).ndep, 3.01248e22 * std::pow(0.3 * 3.9 * 8.85418e-12 / 3e-9, 2), 1e12);
}

TEST(Bsim4Ranges, CorrectedValues) {
    agrees({
        {"a1=0.1 a2=0.005 vth0=0.4", 9.2324881165e-06},
        {"a1=0.1 a2=1.5 vth0=0.4", 5.5583125228e-05},
        {"prwg=-0.5 vth0=0.4", 5.5231940412e-05},
        {"rdsw=-100 vth0=0.4", 5.7813081819e-05},
        {"rdswmin=-50 vth0=0.4", 5.5583125228e-05},
        {"eu=-1 mobmod=2 vth0=0.4", 7.2708449796e-05},
        // PARAMCHK=0 leaves these as they are
        {"paramchk=0 a1=0.1 a2=1.5 vth0=0.4", 5.5582164445e-05},
        {"paramchk=0 prwg=-0.1 vth0=0.4", 5.5190596232e-05},
        // No value out of range, but one that had a limit of its own here
        {"vsat=2e3 vth0=0.4", 5.3637774331e-06},
        {"w0=1e-6 b0=1e-7 b1=-1e-6 vth0=0.4", 3.3632967026e-05},
    });
    // The resistances of RDSMOD = 1, to which ngspice adds 1 mOhm each
    EXPECT_NEAR(drain_current("rdsmod=1 rsw=80 rdw=90 prwg=-0.5 vth0=0.4"), 5.4378327495e-05, 1e-10);
    const auto overlaps = transistor("cgso=-1e-10 cgdo=-1e-10 cgbo=-1e-10 ckappas=0.01 ckappad=0.01");
    EXPECT_EQ(params(overlaps).cgso, 0.0);
    EXPECT_EQ(params(overlaps).cgdo, 0.0);
    EXPECT_EQ(params(overlaps).cgbo, 0.0);
    EXPECT_EQ(params(overlaps).ckappas, 0.02);
    EXPECT_EQ(params(overlaps).ckappad, 0.02);
}

// The correction is named, and holds for the value of this size
TEST(Bsim4Ranges, CorrectionsAreNamed) {
    auto corrections = [](std::map<std::string, Real> card, Real length) {
        auto p = devices::bsim4_params_from_model(card, "m");
        p.l = length;
        p.compute_derived_params();
        return p.corrections;
    };
    EXPECT_TRUE(corrections({{"a2", 0.9}, {"la2", 0.05}}, 1e-6).empty());
    EXPECT_EQ(corrections({{"a2", 0.9}, {"la2", 0.05}}, 0.25e-6),
              std::vector<std::string>{"A2 = 1.1 is above 1; A2 = 1 and A1 = 0 are used"});
    EXPECT_EQ(corrections({{"prwg", -0.5}}, 1e-6), std::vector<std::string>{"PRWG = -0.5 is below 0, which is used"});
}

TEST(Bsim4Ranges, Errors) {
    for (const std::string card :
         {"toxe=0", "toxp=0 toxe=3n", "toxm=-1n", "epsrox=0", "ndep=0", "nsd=0", "nsub=0", "xj=0", "u0=-0.01", "vsat=0",
          "tnom=-300", "dvt1=-1", "dvt1w=-1", "dsub=-1", "drout=-1 dsub=0.5", "delta=-0.01", "pclm=-1", "fprout=-1", "pdits=-1",
          "pditsl=-1", "clc=-1n", "ngate=-1", "lpe0=-2e-7", "lpeb=-2e-7", "w0=-0.7e-6", "b1=-0.7e-6",
          "vsat=1e5 lvsat=-2e4"}) {
        const auto equals = card.find('=');
        std::string name = card.substr(0, equals);
        std::transform(name.begin(), name.end(), name.begin(), ::toupper);
        EXPECT_NE(error_of(card).find("BSIM4 " + name), std::string::npos) << card << ": " << error_of(card);
    }
    EXPECT_NE(error_of("phin=-2").find("the surface potential"), std::string::npos);
    EXPECT_NE(error_of("lint=1u").find("positive effective I-V length"), std::string::npos);
    EXPECT_NE(error_of("", "NF=0.5").find("BSIM4 NF must be 1 or more"), std::string::npos);
    // PCLM = 0 is no channel-length modulation
    EXPECT_EQ(error_of("pclm=0"), "");
}

// VSAT and U0 at the operating temperature
TEST(Bsim4Ranges, ErrorsAtATemperature) {
    const auto parsed = transistor("vsat=1e5 at=1e6");
    EXPECT_NO_THROW(solvers::apply_temperature_to_devices(*parsed.circuit, 300.15));
    try {
        solvers::apply_temperature_to_devices(*parsed.circuit, 373.15);
        ADD_FAILURE();
    } catch (const devices::DeviceEvaluationError& e) {
        EXPECT_NE(std::string(e.what()).find("M1: BSIM4 VSAT at the operating temperature must be positive"),
                  std::string::npos) << e.what();
    }
}

// The layout's values: those of the stress count, and are checked, only with
// SA and SB; those of the well only with WPEMOD=1
TEST(Bsim4Ranges, ValuesOfTheLayout) {
    auto corrections = [](const std::map<std::string, Real>& card, const std::map<std::string, Real>& instance) {
        auto p = devices::bsim4_params_from_model(card, "nm");
        for (const auto& [name, value] : instance) EXPECT_TRUE(devices::set_bsim4_instance_parameter(p, name, value));
        p.compute_derived_params();
        return p.corrections;
    };
    using Texts = std::vector<std::string>;
    const std::map<std::string, Real> stress = {{"ku0", 1e-7}, {"wlod", -1e-6}, {"kvsat", 2}};
    EXPECT_EQ(corrections(stress, {}), Texts{});
    EXPECT_EQ(corrections(stress, {{"sa", 3e-7}, {"sb", 3e-7}}),
              (Texts{"WLOD = -1e-06 is below 0, which is used", "KVSAT = 2 is above 1, which is used"}));
    EXPECT_EQ(corrections({{"kvsat", -2}}, {{"sa", 3e-7}, {"sb", 3e-7}}),
              Texts{"KVSAT = -2 is below -1, which is used"});
    EXPECT_EQ(corrections({{"wpemod", 1}}, {{"sca", -1}, {"scb", 0.1}, {"scc", -2}}),
              (Texts{"SCA = -1 is below 0, which is used", "SCC = -2 is below 0, which is used"}));
    EXPECT_EQ(corrections({{"wpemod", 0}}, {{"sca", -1}}), Texts{});
    EXPECT_EQ(corrections({{"wpemod", 1}}, {{"sc", -1e-7}}),
              Texts{"WPEMOD = 1 has no effect without SCA, SCB, SCC or a positive SC"});
}

// KU0WE that would make the mobility negative
TEST(Bsim4Ranges, NoMobilityAtTheEdgeOfTheWell) {
    EXPECT_GT(params(transistor("wpemod=1 ku0we=-0.4", "sca=2")).low_field_mobility(300.15), 0.0);
    EXPECT_THROW(params(transistor("wpemod=1 ku0we=-0.6", "sca=2")).low_field_mobility(300.15), std::domain_error);
}
