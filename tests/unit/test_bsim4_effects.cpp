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

// DWG and DWB: the channel width depends on Vgsteff and the body bias. The
// third card makes the width so small that its smooth limit counts.
TEST(Bsim4Effects, WidthDependsOnTheBias) {
    agrees({
        {"dwg=-1e-8 vth0=0.4", "", 2, false, 5.5834465569e-05, -1.6000000000e-15},
        {"dwg=5e-8 dwb=1e-7 pvag=1 rdsw=300 vth0=0.4", "", 0, false, 5.0318071069e-04, -3.6000000000e-15},
        {"dwg=5e-8 dwb=1e-7 pvag=1 rdsw=300 vth0=0.4", "", 1, false, -7.6667025842e-04, -3.1000000000e-15},
        {"dwg=5e-8 dwb=1e-7 pvag=1 rdsw=300 vth0=0.4", "", 2, false, 4.5741403138e-05, -1.6000000000e-15},
        {"dwg=2.5e-7 dwb=2e-7 vth0=0.3", "", 0, false, 2.2077966187e-04, -3.6000000000e-15},
        {"ldwg=1e-9 dwb=1e-8 pdwb=1e-10 vth0=0.4", "", 3, false, 8.6834764868e-05, -1.0000000000e-16},
        {"dwg=5e-8 dwb=1e-7 vth0=-0.4", "nf=3 m=2", 0, true, -4.3163102670e-04, 7.2000000000e-15},
        {"dwg=5e-8 dwb=1e-7 vth0=-0.4", "nf=3 m=2", 1, true, 1.0692850531e-04, 6.2000000000e-15},
    });
}

// LAMBDA: the velocity overshoot. The card's own value selects it, so that
// LLAMBDA alone has no effect.
TEST(Bsim4Effects, VelocityOvershoot) {
    agrees({
        {"lambda=1e-10 vth0=0.4", "", 0, false, 8.2441878045e-04, -3.6000000000e-15},
        {"lambda=1e-10 vth0=0.4", "", 1, false, -1.7664516598e-03, -3.1000000000e-15},
        {"lambda=1e-10 vth0=0.4", "", 2, false, 5.5731663899e-05, -1.6000000000e-15},
        {"lambda=1e-10 vth0=0.4", "", 3, false, 8.7801534056e-05, -1.0000000000e-16},
        {"lambda=5e-10 llambda=1e-11 dwg=2e-8 pvag=1 vth0=0.4", "", 0, false, 6.3424026395e-04, -3.6000000000e-15},
        {"llambda=1e-10 vth0=0.4", "", 0, false, 8.1806085972e-04, -3.6000000000e-15},
        {"lambda=1e-10 vth0=-0.4", "", 0, true, -4.3443255688e-04, 3.6000000000e-15},
    });
}

// VTL, XN and LC: the limit of the velocity at the source end, which a
// positive VTL of the card selects
TEST(Bsim4Effects, VelocityLimitAtTheSourceEnd) {
    agrees({
        {"vtl=2e5 vth0=0.4", "", 0, false, 6.4874990134e-04, -3.6000000000e-15},
        {"vtl=2e5 vth0=0.4", "", 1, false, -1.7034196588e-03, -3.1000000000e-15},
        {"vtl=2e5 vth0=0.4", "", 2, false, 5.5511788278e-05, -1.6000000000e-15},
        {"vtl=8e4 xn=4 lc=1e-8 dwg=3e-8 lambda=1e-10 vth0=0.4", "", 0, false, 3.0177902655e-04, -3.6000000000e-15},
        {"vtl=8e4 xn=4 lc=1e-8 dwg=3e-8 lambda=1e-10 vth0=0.4", "", 1, false, -8.4517137361e-04, -3.1000000000e-15},
        {"vtl=8e4 xn=2 lc=-1e-8 vth0=0.4", "", 0, false, 1.7973108713e-04, -3.6000000000e-15},
        {"vtl=8e4 lvtl=-2e3 pxn=0.1 vth0=0.4", "", 0, false, 2.6591180190e-04, -3.6000000000e-15},
        {"lvtl=1e4 vth0=0.4", "", 0, false, 8.1806085972e-04, -3.6000000000e-15},
        {"vtl=8e4 vth0=-0.4", "nf=3 m=2", 0, true, -5.3216539516e-04, 7.2000000000e-15},
        {"vtl=8e4 vth0=-0.4", "nf=3 m=2", 1, true, 1.8218720143e-03, 6.2000000000e-15},
    });
}
