// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The drain current of the FinFET (LEVEL=12) against its equation in
// docs/REFERENCE_MANUAL.md and against the limits of that equation.
#include <gtest/gtest.h>

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"

#include <cmath>
#include <initializer_list>

using namespace kirimaspice;

namespace {

struct Fin {
    int nfin = 1;
    Real hfin = 30e-9, tfin = 7e-9, vth = 0.4, u0 = 0.03, vsat = 1e5, ss = 0.07, dibl = 0.05, tox = 1e-9, l = 1e-6;
    Real width() const { return nfin * (2.0 * hfin + tfin); }
    Real cox() const { return 3.9 * 8.854187817e-12 / tox; }
};

/// The current into the drain at (VGS, VDS), of the mirrored bias for P, without GMIN
Real simulated(const Fin& f, Real vgs, Real vds, bool p = false) {
    const Real s = p ? -1.0 : 1.0;
    circuit::CircuitGraph c;
    c.add_voltage_source("VD", "d", "0", s * vds);
    c.add_voltage_source("VG", "g", "0", s * vgs);
    if (p) {
        c.add_finfet_p("M1", "d", "g", "0", f.nfin, f.hfin, f.tfin, -f.vth, f.u0, f.vsat, f.ss, f.dibl, f.tox, 1e-15,
                       1e-16, 0.0, 1.0, 1e-3, 300.15, f.l);
    } else {
        c.add_finfet_n("M1", "d", "g", "0", f.nfin, f.hfin, f.tfin, f.vth, f.u0, f.vsat, f.ss, f.dibl, f.tox, 1e-15,
                       1e-16, 0.0, 1.0, -1e-3, 300.15, f.l);
    }
    solvers::DCSolver solver(c, SimulationConfig{});
    DenseVector solution;
    SolverStats stats;
    EXPECT_EQ(solver.solve(solution, stats), ConvergenceStatus::SUCCESS);
    return -s * solver.get_branch_current("VD").value() - 1e-12 * vds;
}

/// The equation of the reference manual, for VDS >= 0
Real equation(const Fin& f, Real vgs, Real vds) {
    const Real width_of_transition = 2.0 * f.ss / std::log(10.0);
    const auto overdrive = [&](Real v) { return width_of_transition * std::log1p(std::exp(v / width_of_transition)); };
    const Real vov = vgs - f.vth + f.dibl * vds;
    const Real source = overdrive(vov), drain = overdrive(vov - vds);
    const Real velocity = f.u0 / (2.0 * f.l) * (source * source - drain * drain) / source;
    return f.width() * f.cox() * source * velocity / (1.0 + velocity / f.vsat);
}

}  // namespace

TEST(FinFETCurrent, FollowsItsEquationInEveryRegion) {
    Fin fin;
    fin.nfin = 3;
    for (const Real l : {1e-6, 30e-9}) {
        fin.l = l;
        for (const Real vgs : {0.1, 0.35, 0.4, 0.5, 0.8, 1.2}) {
            for (const Real vds : {0.01, 0.1, 0.4, 1.0}) {
                SCOPED_TRACE(testing::Message() << "L=" << l << " VGS=" << vgs << " VDS=" << vds);
                const Real expected = equation(fin, vgs, vds);
                EXPECT_NEAR(simulated(fin, vgs, vds), expected, 1e-9 * expected);
                EXPECT_NEAR(simulated(fin, vgs, vds, true), expected, 1e-9 * expected);
                // The other end conducts as the source: VGD drives the channel
                EXPECT_NEAR(simulated(fin, vgs - vds, -vds), -expected, 1e-9 * expected);
            }
        }
    }
}

// The square law starts at 0 and the exponential below it at beta (n Vt)^2:
// a model with one of them on each side of the threshold jumps there.
TEST(FinFETCurrent, HasNoJumpAtTheThreshold) {
    const Fin fin;
    const Real vds = 0.8, threshold = fin.vth - fin.dibl * vds;
    const Real below = simulated(fin, threshold - 1e-6, vds), above = simulated(fin, threshold + 1e-6, vds);
    // F'/F at 0 is 1 / (4 ln 2 n Vt), so 2 uV change F^2 by 4.7e-5
    EXPECT_NEAR(above / below, 1.0 + 2.0 * 2e-6 * std::log(10.0) / (4.0 * std::log(2.0) * fin.ss), 1e-6);
}

// Far above the threshold the current is that of the square law, and far
// below it falls by a decade per SS.
TEST(FinFETCurrent, HasTheSquareLawAndTheSwingAsLimits) {
    Fin fin;
    fin.vsat = 1e12;
    fin.dibl = 0.0;
    const Real beta = fin.u0 * fin.cox() * fin.width() / fin.l;
    EXPECT_NEAR(simulated(fin, 1.4, 2.0) / (0.5 * beta), 1.0, 1e-6);
    EXPECT_NEAR(simulated(fin, 1.4, 0.5) / (beta * (0.5 - 0.125)), 1.0, 1e-4);
    EXPECT_NEAR(std::log10(simulated(fin, -0.3, 1.0) / simulated(fin, -0.37, 1.0)), 1.0, 1e-5);
}

// A saturated channel carries Weff Cox VSAT Vov^2 / (Vov + 2 VSAT L / U0): the
// square law for a long one, and Weff Cox VSAT Vov for a short one.
TEST(FinFETCurrent, SaturatesWithTheVelocity) {
    Fin fin;
    fin.dibl = 0.0;
    for (const Real l : {1e-6, 1e-7, 1e-8, 1e-10}) {
        fin.l = l;
        const Real limit = fin.width() * fin.cox() * fin.vsat;  // at Vov = 1 V
        EXPECT_NEAR(simulated(fin, 1.4, 2.5) / (limit / (1.0 + 2.0 * fin.vsat * l / fin.u0)), 1.0, 1e-6) << "L=" << l;
    }
}

// The gate lies on both sides and the top of each fin
TEST(FinFETCurrent, GrowsWithTheWidthAroundTheFins) {
    const Fin one;
    const Real current = simulated(one, 0.8, 0.8);
    Fin fins = one;
    fins.nfin = 4;
    EXPECT_NEAR(simulated(fins, 0.8, 0.8) / current, 4.0, 1e-9);
    fins = one;
    fins.tfin = 14e-9;
    EXPECT_NEAR(simulated(fins, 0.8, 0.8) / current, 74.0 / 67.0, 1e-9);
    fins.hfin = 60e-9;
    EXPECT_NEAR(simulated(fins, 0.8, 0.8) / current, 134.0 / 67.0, 1e-9);
}
