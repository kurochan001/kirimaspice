// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Effects of BSIM4 that a card switches on, against ngspice-47 (runs of
// 2026-12-25): the currents into the drain and the bulk of whole transistors.

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <string>
#include <vector>

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/solvers/temperature_utils.hpp"

using namespace kirimaspice;

namespace {

// VDS, VGS and VBS of an NMOS (their negatives for a PMOS) and the temperature
struct Bias {
    Real vd, vg, vb, celsius;
};
constexpr std::array<Bias, 6> kBias = {{{3.0, 1.5, -0.3, 27},
                                        {-2.5, 1.2, -2.8, 85},
                                        {1.0, 0.8, -0.3, 27},
                                        {0.1, 1.2, 0.0, 27},
                                        {-0.4, 1.0, -1.0, 85},
                                        {1.2, 0.4, -0.2, 60}}};

struct Reference {
    const char* card;
    const char* instance;
    int bias;
    bool p_channel;
    Real drain, bulk;  ///< Currents into the terminals [A]
};

// L = 0.13 um and W = 0.7 um
std::array<Real, 2> currents(const Reference& r) {
    const Bias& bias = kBias.at(r.bias);
    const Real sign = r.p_channel ? -1.0 : 1.0;
    parser::NetlistParser parser;
    auto parsed = parser.parse_string(
        "t\nVD d 0 " + std::to_string(sign * bias.vd) + "\nVG g 0 " + std::to_string(sign * bias.vg) + "\nVB b 0 " +
        std::to_string(sign * bias.vb) + "\nM1 d g 0 b nm L=0.13u W=0.7u " + r.instance + "\n.model nm " +
        (r.p_channel ? "pmos" : "nmos") + " level=14 version=4.8.3 " + r.card +
        "\n.options reltol=1e-9 abstol=1e-16 gmin=1e-15 vntol=1e-12\n.op\n.end\n");
    parsed.config.temperature = bias.celsius + 273.15;
    solvers::apply_temperature_to_devices(*parsed.circuit, parsed.config.temperature, parsed.config.gmin);
    solvers::DCSolver solver(*parsed.circuit, parsed.config);
    std::vector<Real> x;
    SolverStats stats;
    EXPECT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS) << r.card;
    // The currents of VD, VG and VB follow the nodes without ground
    const std::size_t nodes = parsed.circuit->num_nodes() - 1;
    return {-x.at(nodes), -x.at(nodes + 2)};
}

void agrees(const std::vector<Reference>& references) {
    for (const auto& r : references) {
        const auto [drain, bulk] = currents(r);
        const std::string trace = std::string(r.card) + " " + r.instance + ", bias " + std::to_string(r.bias);
        EXPECT_NEAR(drain, r.drain, 1e-8 * std::abs(r.drain)) << trace;
        EXPECT_NEAR(bulk, r.bulk, 1e-8 * std::abs(r.bulk) + 1e-15) << trace;
    }
}

}  // namespace

// ALPHA0, ALPHA1 and BETA0: from the end of the channel that is its drain to
// the bulk. Nothing flows without BETA0.
TEST(Bsim4Effects, ImpactIonization) {
    agrees({
        {"alpha0=1e-7 beta0=10 vth0=0.4", "", 0, false, 8.4153059992e-04, -2.3469740205e-05},
        {"alpha0=1e-7 beta0=10 vth0=0.4", "", 1, false, -1.7401259858e-03, -5.1228120251e-06},
        {"alpha0=-1e-7 alpha1=2 beta0=8 pvag=1 vth0=0.4", "", 0, false, 6.8916369376e-04, -6.1993888057e-05},
        {"alpha0=-1e-7 alpha1=2 beta0=8 pvag=1 vth0=0.4", "", 1, false, -1.4688712899e-03, -2.3234358786e-05},
        {"alpha0=1e-7 lalpha0=2e-8 alpha1=1 walpha1=0.5 beta0=12 wbeta0=0.2 vth0=0.4", "", 0, false, 8.6462446820e-04, -4.6563608492e-05},
        {"alpha0=1e-7 lalpha0=2e-8 alpha1=1 walpha1=0.5 beta0=12 wbeta0=0.2 vth0=0.4", "", 1, false, -1.7401259858e-03, -6.1164622911e-06},
        {"alpha0=1e-6 vth0=0.4", "", 0, false, 8.1806085972e-04, -3.6000000000e-15},
        {"alpha0=1e-6 vth0=0.4", "", 1, false, -1.7401259858e-03, -3.1000000000e-15},
        {"alpha0=1e-7 beta0=10 vth0=0.4", "nf=3 m=2 mult_i=1.7", 0, false, 2.8261811180e-03, -7.8955372056e-05},
        {"alpha0=1e-7 beta0=10 vth0=0.4", "nf=3 m=2 mult_i=1.7", 1, false, -5.8908824075e-03, -1.7365424830e-05},
        {"alpha0=1e-7 beta0=10 vth0=-0.4", "", 0, true, -4.3979862607e-04, 9.9134953288e-06},
        {"alpha0=1e-7 beta0=10 vth0=-0.4", "", 1, true, 1.1191881230e-03, 7.3530255507e-08},
    });
}

// MOBMOD=2 with the default UA1 has a mobility below 1e-6 m^2/Vs above TNOM,
// and the saturation field 2 VSAT / ueff follows it
TEST(Bsim4Effects, SaturationFieldOfASmallMobility) {
    agrees({
        {"mobmod=2 vth0=0.4", "", 1, false, -4.2110248731e-08, -3.1000000000e-15},
        {"mobmod=2 vth0=0.4", "", 4, false, -9.4207145347e-09, -1.6000000000e-15},
        {"mobmod=2 vth0=-0.4", "", 1, true, 1.5617528124e-03, 3.1000000000e-15},
    });
}
