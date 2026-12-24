// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The capacitor, the inductor and the mutual inductance take the companion
// of a time step from one place, device_utils::capacitor_companion (the
// inductor and the coupling through its dual, inductor_companion). The
// expected values here are the methods' own formulas, for the derivative of
// x at the end of a step of length h, with x1, x2, x3 the last three points
// and d1 the derivative at the last one:
//   backward Euler      dx/dt = (x - x1) / h
//   trapezoidal rule    dx/dt = 2 (x - x1) / h - d1
//   BDF2, fixed step    dx/dt = (3 x - 4 x1 + x2) / (2 h)
//   BDF3, fixed step    dx/dt = (11 x - 18 x1 + 9 x2 - 2 x3) / (6 h)
//   BDF, given coefficients   dx/dt = (a0 x + a1 x1 + a2 x2 + a3 x3) / b0
//   TR-BDF2             the trapezoidal rule over gamma h, then
//                       dx/dt = (a0 x + a1 x(gamma) + a2 x1) / (b0 h)
// A capacitor has i = C dv/dt and an inductor v = L di/dt.

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <limits>
#include <memory>
#include <numeric>
#include <string>
#include <vector>

#include "kirimaspice/core/device_utils.hpp"
#include "kirimaspice/devices/bjt.hpp"
#include "kirimaspice/devices/capacitor.hpp"
#include "kirimaspice/devices/diode.hpp"
#include "kirimaspice/devices/inductor.hpp"
#include "kirimaspice/devices/mosfet_level1.hpp"
#include "kirimaspice/devices/mosfet_level3.hpp"
#include "kirimaspice/devices/mutual_inductance.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"

using namespace kirimaspice;

namespace {

// The current g v + i_eq from a node to ground, as stamped
struct Stamp {
    Real g = 0.0;
    Real i_eq = 0.0;
};

Real entry(const MNASystem& mna, int row, int col) {
    Real sum = 0.0;
    for (std::size_t i = 0; i < mna.G.rows.size(); ++i) {
        if (static_cast<int>(mna.G.rows[i]) == row && static_cast<int>(mna.G.cols[i]) == col) {
            sum += mna.G.values[i];
        }
    }
    return sum;
}

// A device from node 1 to ground, stamped alone over one step
Stamp stamp_of(const devices::Device& device, Real dt, IntegrationMethod method,
               const BDFCoefficients* bdf = nullptr,
               const TR_BDF2_Coefficients* tr_bdf2 = nullptr) {
    MNASystem mna;
    mna.resize(1, 0);
    mna.zero();
    const DenseVector x(1, 0.0);
    device.stamp_transient(mna, x, dt, method, bdf, tr_bdf2);
    return {entry(mna, 0, 0), -mna.b[0]};
}

// An accepted point with the voltage v at node 1 (ground at element 0)
DenseVector point(Real v) {
    DenseVector x(2, 0.0);
    x[1] = v;
    return x;
}

const Real kGamma = 2.0 - std::sqrt(2.0);

TR_BDF2_Coefficients first_stage(Real dt) {
    TR_BDF2_Coefficients c{};
    c.stage = 1;
    c.gamma = kGamma;
    c.stage_dt = kGamma * dt;
    c.full_dt = dt;
    return c;
}

// Coefficients that are not those of a uniform step, so that a formula with
// fixed coefficients in their place would show
TR_BDF2_Coefficients second_stage(Real dt) {
    TR_BDF2_Coefficients c{};
    c.stage = 2;
    c.gamma = kGamma;
    c.stage_dt = (1.0 - kGamma) * dt;
    c.full_dt = dt;
    c.alpha0 = 1.7;
    c.alpha1 = -2.6;
    c.alpha2 = 0.9;
    c.beta0 = 0.8;
    return c;
}

const BDFCoefficients kBdf{1.6, -2.5, 0.7, 0.2, 1.3e-6};

// A capacitor with the voltages v0, v1, v2 accepted in this order, the
// first as the operating point and the others after steps of backward
// Euler, which leaves the current C (v2 - v1) / dt at the last point
struct CapacitorCase {
    static constexpr Real c = 2e-6, dt = 1e-6;
    static constexpr Real v0 = 1.0, v1 = 1.5, v2 = 1.2;
    static constexpr Real i2 = c * (v2 - v1) / dt;
    devices::Capacitor capacitor{1, "C1", 1, NODE_GND, c};

    CapacitorCase() {
        capacitor.accept_operating_point(point(v0));
        for (const Real v : {v1, v2}) {
            stamp_of(capacitor, dt, IntegrationMethod::BACKWARD_EULER);
            capacitor.accept_solution(point(v));
        }
    }

    // The current at the last accepted point, which the trapezoidal rule
    // takes into its companion: i_eq = -(2 C / dt) v - i
    Real current_at(Real v) const {
        const Stamp s = stamp_of(capacitor, dt, IntegrationMethod::TRAPEZOIDAL);
        return -s.i_eq - (2.0 * c / dt) * v;
    }
};

void expect_stamp(const Stamp& stamp, Real g, Real i_eq, const char* what) {
    EXPECT_NEAR(stamp.g, g, 1e-12 * std::abs(g)) << what;
    EXPECT_NEAR(stamp.i_eq, i_eq, 1e-12 * (std::abs(i_eq) + std::abs(g))) << what;
}

std::vector<Real> transient(const std::string& netlist, IntegrationMethod method,
                            const std::string& node, std::vector<Real>* times = nullptr) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string(netlist);
    SimulationConfig config = parsed.config;
    config.transient.method = method;
    config.transient.use_adaptive_timestep = false;
    solvers::TransientSolver solver(*parsed.circuit, config);
    const auto result = solver.solve(0.0, 3e-3, 20e-6);
    EXPECT_EQ(result.status, ConvergenceStatus::SUCCESS) << netlist;
    const NodeId id = parsed.circuit->get_node_id(node);
    std::vector<Real> v;
    for (const auto& tp : result.timepoints) {
        v.push_back(tp.node_voltages[id - 1]);
        if (times)
            times->push_back(tp.time);
    }
    return v;
}

}  // namespace

TEST(LinearCompanions, CapacitorStampsTheMethodsFormulas) {
    const CapacitorCase k;
    const Real c = k.c, dt = k.dt, v0 = k.v0, v1 = k.v1, v2 = k.v2, i2 = k.i2;

    expect_stamp(stamp_of(k.capacitor, dt, IntegrationMethod::BACKWARD_EULER), c / dt,
                 -(c / dt) * v2, "backward Euler");
    expect_stamp(stamp_of(k.capacitor, dt, IntegrationMethod::TRAPEZOIDAL), 2.0 * c / dt,
                 -(2.0 * c / dt) * v2 - i2, "trapezoidal rule");
    expect_stamp(stamp_of(k.capacitor, dt, IntegrationMethod::GEAR2), 3.0 * c / (2.0 * dt),
                 c * (-4.0 * v2 + v1) / (2.0 * dt), "BDF2");
    expect_stamp(stamp_of(k.capacitor, dt, IntegrationMethod::GEAR3), 11.0 * c / (6.0 * dt),
                 c * (-18.0 * v2 + 9.0 * v1 - 2.0 * v0) / (6.0 * dt), "BDF3");
    expect_stamp(stamp_of(k.capacitor, dt, IntegrationMethod::GEAR2, &kBdf),
                 c * kBdf.alpha0 / kBdf.beta0,
                 c * (kBdf.alpha1 * v2 + kBdf.alpha2 * v1) / kBdf.beta0, "BDF2 with coefficients");
    expect_stamp(stamp_of(k.capacitor, dt, IntegrationMethod::GEAR3, &kBdf),
                 c * kBdf.alpha0 / kBdf.beta0,
                 c * (kBdf.alpha1 * v2 + kBdf.alpha2 * v1 + kBdf.alpha3 * v0) / kBdf.beta0,
                 "BDF3 with coefficients");
    const TR_BDF2_Coefficients one = first_stage(dt);
    expect_stamp(stamp_of(k.capacitor, one.stage_dt, IntegrationMethod::TR_BDF2, nullptr, &one),
                 2.0 * c / one.stage_dt, -(2.0 * c / one.stage_dt) * v2 - i2, "TR-BDF2, stage 1");
}

// The current at an accepted point is that of the companion that ended
// there, g v + i_eq, whatever the method
TEST(LinearCompanions, CapacitorAcceptsTheCurrentOfItsCompanion) {
    const Real v3 = 0.7;
    struct Method {
        const char* name;
        IntegrationMethod method;
        const BDFCoefficients* bdf;
    };
    const Method methods[] = {
        {"backward Euler", IntegrationMethod::BACKWARD_EULER, nullptr},
        {"trapezoidal rule", IntegrationMethod::TRAPEZOIDAL, nullptr},
        {"BDF2", IntegrationMethod::GEAR2, nullptr},
        {"BDF3", IntegrationMethod::GEAR3, nullptr},
        {"BDF2 with coefficients", IntegrationMethod::GEAR2, &kBdf},
        {"BDF3 with coefficients", IntegrationMethod::GEAR3, &kBdf},
    };
    for (const Method& m : methods) {
        CapacitorCase k;
        const Stamp s = stamp_of(k.capacitor, k.dt, m.method, m.bdf);
        k.capacitor.accept_solution(point(v3));
        const Real expected = s.g * v3 + s.i_eq;
        EXPECT_NEAR(k.current_at(v3), expected, 1e-9 * std::abs(expected)) << m.name;
    }
}

// TR-BDF2: the point of the first stage is not a time point, so the history
// keeps the last time point for the second stage, whose formula takes both
TEST(LinearCompanions, CapacitorKeepsTheStagePointOfTrBdf2BesideItsHistory) {
    CapacitorCase k;
    const Real c = k.c, dt = k.dt, v2 = k.v2;
    const Real v_gamma = 0.9, v3 = 0.7;

    const TR_BDF2_Coefficients one = first_stage(dt);
    stamp_of(k.capacitor, one.stage_dt, IntegrationMethod::TR_BDF2, nullptr, &one);
    k.capacitor.accept_solution(point(v_gamma));

    const TR_BDF2_Coefficients two = second_stage(dt);
    const Stamp s = stamp_of(k.capacitor, dt, IntegrationMethod::TR_BDF2, nullptr, &two);
    const Real d = two.beta0 * dt;
    expect_stamp(s, c * two.alpha0 / d, c * (two.alpha1 * v_gamma + two.alpha2 * v2) / d,
                 "TR-BDF2, stage 2");

    k.capacitor.accept_solution(point(v3));
    const Real expected = s.g * v3 + s.i_eq;
    EXPECT_NEAR(k.current_at(v3), expected, 1e-9 * std::abs(expected));
    // v3 is now the last time point, and v2 the one before it
    expect_stamp(stamp_of(k.capacitor, dt, IntegrationMethod::GEAR2), 3.0 * c / (2.0 * dt),
                 c * (-4.0 * v3 + v2) / (2.0 * dt), "BDF2 after TR-BDF2");
}

TEST(LinearCompanions, InductorStampsTheMethodsFormulas) {
    const Real l = 3e-3, dt = 1e-6;
    const Real i1 = 0.3, i2 = 0.25, i3 = 0.2, v1 = 0.8;
    devices::Inductor inductor(1, "L1", 1, NODE_GND, l);
    inductor.set_current_prev(i1);
    inductor.set_current_prev2(i2);
    inductor.set_current_prev3(i3);
    inductor.set_voltage_prev(v1);

    expect_stamp(stamp_of(inductor, dt, IntegrationMethod::BACKWARD_EULER), dt / l, i1,
                 "backward Euler");
    // Over no time the current cannot change: a source of the last current
    const Stamp held = stamp_of(inductor, 0.0, IntegrationMethod::TRAPEZOIDAL);
    EXPECT_EQ(held.g, 0.0);
    EXPECT_EQ(held.i_eq, i1);
    expect_stamp(stamp_of(inductor, dt, IntegrationMethod::TRAPEZOIDAL), dt / (2.0 * l),
                 i1 + dt / (2.0 * l) * v1, "trapezoidal rule");
    expect_stamp(stamp_of(inductor, dt, IntegrationMethod::GEAR2), 2.0 * dt / (3.0 * l),
                 (4.0 * i1 - i2) / 3.0, "BDF2");
    expect_stamp(stamp_of(inductor, dt, IntegrationMethod::GEAR3), 6.0 * dt / (11.0 * l),
                 (18.0 * i1 - 9.0 * i2 + 2.0 * i3) / 11.0, "BDF3");
    expect_stamp(stamp_of(inductor, dt, IntegrationMethod::GEAR2, &kBdf),
                 kBdf.beta0 / (kBdf.alpha0 * l),
                 -(kBdf.alpha1 * i1 + kBdf.alpha2 * i2) / kBdf.alpha0, "BDF2 with coefficients");
    expect_stamp(stamp_of(inductor, dt, IntegrationMethod::GEAR3, &kBdf),
                 kBdf.beta0 / (kBdf.alpha0 * l),
                 -(kBdf.alpha1 * i1 + kBdf.alpha2 * i2 + kBdf.alpha3 * i3) / kBdf.alpha0,
                 "BDF3 with coefficients");

    // TR-BDF2: the trapezoidal rule to the stage point, kept beside the
    // history, then the second stage from that point and the last time point
    const Real v_gamma = 0.5, v_new = 0.4;
    const TR_BDF2_Coefficients one = first_stage(dt);
    const Stamp s1 = stamp_of(inductor, one.stage_dt, IntegrationMethod::TR_BDF2, nullptr, &one);
    expect_stamp(s1, one.stage_dt / (2.0 * l), i1 + one.stage_dt / (2.0 * l) * v1,
                 "TR-BDF2, stage 1");
    inductor.accept_solution(point(v_gamma));
    const Real i_gamma = s1.g * v_gamma + s1.i_eq;
    EXPECT_NEAR(inductor.current_gamma(), i_gamma, 1e-12 * std::abs(i_gamma));
    EXPECT_EQ(inductor.current_prev(), i1);

    const TR_BDF2_Coefficients two = second_stage(dt);
    const Stamp s2 = stamp_of(inductor, dt, IntegrationMethod::TR_BDF2, nullptr, &two);
    expect_stamp(s2, two.beta0 * dt / (two.alpha0 * l),
                 -(two.alpha1 * i_gamma + two.alpha2 * i1) / two.alpha0, "TR-BDF2, stage 2");
    inductor.accept_solution(point(v_new));
    const Real i_new = s2.g * v_new + s2.i_eq;
    EXPECT_NEAR(inductor.current_prev(), i_new, 1e-12 * std::abs(i_new));
    EXPECT_EQ(inductor.current_prev2(), i1);
}

// The current of the inductor at an accepted point is that of the companion
// that ended there, g v + i_eq
TEST(LinearCompanions, InductorAcceptsTheCurrentOfItsCompanion) {
    const Real l = 3e-3, dt = 1e-6, v_new = 0.4;
    struct Method {
        const char* name;
        IntegrationMethod method;
        const BDFCoefficients* bdf;
    };
    const Method methods[] = {
        {"backward Euler", IntegrationMethod::BACKWARD_EULER, nullptr},
        {"trapezoidal rule", IntegrationMethod::TRAPEZOIDAL, nullptr},
        {"BDF2", IntegrationMethod::GEAR2, nullptr},
        {"BDF3", IntegrationMethod::GEAR3, nullptr},
        {"BDF2 with coefficients", IntegrationMethod::GEAR2, &kBdf},
        {"BDF3 with coefficients", IntegrationMethod::GEAR3, &kBdf},
    };
    for (const Method& m : methods) {
        devices::Inductor inductor(1, "L1", 1, NODE_GND, l);
        inductor.set_current_prev(0.3);
        inductor.set_current_prev2(0.25);
        inductor.set_current_prev3(0.2);
        inductor.set_voltage_prev(0.8);
        const Stamp s = stamp_of(inductor, dt, m.method, m.bdf);
        inductor.accept_solution(point(v_new));
        const Real expected = s.g * v_new + s.i_eq;
        EXPECT_NEAR(inductor.current_prev(), expected, 1e-12 * std::abs(expected)) << m.name;
        EXPECT_EQ(inductor.current_prev2(), 0.3) << m.name;
        EXPECT_EQ(inductor.current_prev3(), 0.25) << m.name;
    }
}

// The error estimate of a step compares the flux predicted from the last
// point, Phi + h v, with the flux L i of the new solution, before that
// solution is accepted: i is the current of the companion stamped for the
// step, g v + i_eq, under every method.
TEST(LinearCompanions, InductorErrorEstimateTakesTheCurrentOfItsCompanion) {
    const Real l = 3e-3, dt = 1e-6, chgtol = 1e-14;
    const Real i1 = 0.3, v1 = 0.8, v_new = 0.4;
    const TR_BDF2_Coefficients two = second_stage(dt);
    struct Method {
        const char* name;
        IntegrationMethod method;
        const BDFCoefficients* bdf;
        const TR_BDF2_Coefficients* tr_bdf2;
    };
    const Method methods[] = {
        {"backward Euler", IntegrationMethod::BACKWARD_EULER, nullptr, nullptr},
        {"trapezoidal rule", IntegrationMethod::TRAPEZOIDAL, nullptr, nullptr},
        {"BDF2", IntegrationMethod::GEAR2, nullptr, nullptr},
        {"BDF3", IntegrationMethod::GEAR3, nullptr, nullptr},
        {"BDF2 with coefficients", IntegrationMethod::GEAR2, &kBdf, nullptr},
        {"BDF3 with coefficients", IntegrationMethod::GEAR3, &kBdf, nullptr},
        {"TR-BDF2, stage 2", IntegrationMethod::TR_BDF2, nullptr, &two},
    };
    for (const Method& m : methods) {
        devices::Inductor inductor(1, "L1", 1, NODE_GND, l);
        // The operating point leaves the current of the DC short and its flux
        inductor.accept_operating_point(point(i1 / devices::Inductor::kDcConductance));
        ASSERT_NEAR(inductor.current_prev(), i1, 1e-15);
        ASSERT_NEAR(inductor.get_flux(), l * i1, 1e-18);
        inductor.set_current_prev2(0.25);
        inductor.set_current_prev3(0.2);
        inductor.set_voltage_prev(v1);

        const Stamp s = stamp_of(inductor, dt, m.method, m.bdf, m.tr_bdf2);
        const Real expected = l * (s.g * v_new + s.i_eq);
        ASSERT_GT(std::abs(expected - l * i1), 1e-6 * l * i1) << m.name;
        std::vector<Real> fluxes;
        inductor.append_charges(point(v_new), fluxes);
        ASSERT_EQ(fluxes.size(), 1u) << m.name;
        EXPECT_NEAR(fluxes[0], expected, 1e-12 * std::abs(expected)) << m.name;
    }
}

// A coupled pair, L dI/dt = V with L = [[L1, M], [M, L2]]: the stamps of
// the two inductors and of the coupling together are the method's step of
// that equation. With Gamma the inverse of L:
//   trapezoidal rule  I = (h/2) Gamma (V + V1) + I1
//   BDF2, fixed step  I = (2h/3) Gamma V + (4 I1 - I2) / 3
// k = 0.5 is far from the couplings whose inverse the model limits.
TEST(LinearCompanions, CoupledPairStampsTheMethodsStep) {
    const Real l1 = 1e-3, l2 = 4e-3, k = 0.5, dt = 1e-6;
    const Real m = k * std::sqrt(l1 * l2);
    const Real det = l1 * l2 - m * m;
    const Real gamma11 = l2 / det, gamma22 = l1 / det, gamma12 = -m / det;
    const Real ia1 = 0.3, ia2 = 0.25, ib1 = -0.1, ib2 = -0.15, va1 = 0.8, vb1 = -0.2;

    devices::Inductor la(1, "L1", 1, NODE_GND, l1);
    devices::Inductor lb(2, "L2", 2, NODE_GND, l2);
    devices::MutualInductance coupling(3, "K1", "L1", "L2", k);
    coupling.set_inductors(&la, &lb);
    la.set_current_prev(ia1);
    la.set_current_prev2(ia2);
    la.set_voltage_prev(va1);
    lb.set_current_prev(ib1);
    lb.set_current_prev2(ib2);
    lb.set_voltage_prev(vb1);

    struct Expected {
        const char* name;
        IntegrationMethod method;
        Real scale;      // of Gamma V
        Real history_a;  // the part of the currents without V
        Real history_b;
    };
    const Real half = dt / 2.0;
    const Expected cases[] = {
        {"trapezoidal rule", IntegrationMethod::TRAPEZOIDAL, half,
         ia1 + half * (gamma11 * va1 + gamma12 * vb1),
         ib1 + half * (gamma12 * va1 + gamma22 * vb1)},
        {"BDF2", IntegrationMethod::GEAR2, 2.0 * dt / 3.0, (4.0 * ia1 - ia2) / 3.0,
         (4.0 * ib1 - ib2) / 3.0},
        {"backward Euler", IntegrationMethod::BACKWARD_EULER, dt, ia1, ib1},
    };
    for (const Expected& e : cases) {
        MNASystem mna;
        mna.resize(2, 0);
        mna.zero();
        const DenseVector x(2, 0.0);
        for (const devices::Device* device :
             {static_cast<const devices::Device*>(&la), static_cast<const devices::Device*>(&lb),
              static_cast<const devices::Device*>(&coupling)}) {
            device->stamp_transient(mna, x, dt, e.method, nullptr, nullptr);
        }
        const Real tol = 1e-9 * e.scale * gamma11;
        EXPECT_NEAR(entry(mna, 0, 0), e.scale * gamma11, tol) << e.name;
        EXPECT_NEAR(entry(mna, 1, 1), e.scale * gamma22, tol) << e.name;
        EXPECT_NEAR(entry(mna, 0, 1), e.scale * gamma12, tol) << e.name;
        EXPECT_NEAR(entry(mna, 1, 0), e.scale * gamma12, tol) << e.name;
        EXPECT_NEAR(-mna.b[0], e.history_a, 1e-9 * std::abs(e.history_a)) << e.name;
        EXPECT_NEAR(-mna.b[1], e.history_b, 1e-9 * std::abs(e.history_b)) << e.name;
    }
}

// An inductor is the dual of a capacitor, and both take their companion
// from the same place, so under every method the current of an inductor fed
// by a current source beside a resistor follows the voltage of a capacitor
// fed by a voltage source through a resistor: with L / R = R C, both obey
// tau dx/dt = s(t) - x. The inductor's current is the source's less the
// resistor's, s(t) - v / R.
TEST(LinearCompanions, InductorFollowsItsDualCapacitorUnderEveryMethod) {
    const std::string pulse = "PULSE(0 1 0.2m 0.1m 0.1m 1 2)";
    const std::string rc = "rc\nV1 in 0 " + pulse + "\nR1 in a 1k\nC1 a 0 1u\n.end\n";
    const std::string rl = "rl\nI1 0 a " + pulse + "\nR1 a 0 1k\nL1 a 0 1\n.end\n";
    auto source = [](Real t) {
        if (t <= 0.2e-3)
            return 0.0;
        if (t >= 0.3e-3)
            return 1.0;
        return (t - 0.2e-3) / 0.1e-3;
    };
    struct Method {
        const char* name;
        IntegrationMethod method;
    };
    const Method methods[] = {
        {"backward Euler", IntegrationMethod::BACKWARD_EULER},
        {"trapezoidal rule", IntegrationMethod::TRAPEZOIDAL},
        {"BDF2", IntegrationMethod::GEAR2},
        {"BDF3", IntegrationMethod::GEAR3},
        {"TR-BDF2", IntegrationMethod::TR_BDF2},
    };
    for (const Method& m : methods) {
        std::vector<Real> times;
        const auto v_capacitor = transient(rc, m.method, "a", &times);
        const auto v_inductor = transient(rl, m.method, "a");
        ASSERT_EQ(v_capacitor.size(), v_inductor.size()) << m.name;
        ASSERT_GT(v_capacitor.size(), 100u) << m.name;
        Real worst = 0.0, largest = 0.0;
        for (std::size_t i = 0; i < times.size(); ++i) {
            const Real i_inductor = source(times[i]) - v_inductor[i] / 1e3;
            worst = std::max(worst, std::abs(i_inductor - v_capacitor[i]));
            largest = std::max(largest, v_capacitor[i]);
        }
        EXPECT_GT(largest, 0.9) << m.name;  // 2.7 ms after the edge, tau = 1 ms
        EXPECT_LT(worst, 1e-9) << m.name;
    }
}

static void compare_overlap_history(devices::Device& mos, devices::Capacitor& cap) {
    const Real dt = 1e-8;
    auto compare = [&](IntegrationMethod method, Real step, const TR_BDF2_Coefficients* stage = nullptr) {
        const Stamp m = stamp_of(mos, step, method, nullptr, stage);
        const Stamp c = stamp_of(cap, step, method, nullptr, stage);
        EXPECT_DOUBLE_EQ(m.g, c.g);
        EXPECT_DOUBLE_EQ(m.i_eq, c.i_eq);
        std::vector<Real> of_mos, of_cap;
        mos.append_charges(point(1.25), of_mos);
        cap.append_charges(point(1.25), of_cap);
        ASSERT_EQ(of_cap.size(), 1u);
        EXPECT_NEAR(std::accumulate(of_mos.begin(), of_mos.end(), 0.0), of_cap[0],
                    8 * std::numeric_limits<Real>::epsilon() * of_cap[0]);
    };
    for (devices::Device* device : std::array<devices::Device*, 2>{&mos, &cap}) {
        device->accept_solution(point(1.0));
        stamp_of(*device, dt, IntegrationMethod::BACKWARD_EULER);
        device->accept_solution(point(1.1));
        device->save_state();
    }
    const auto first = first_stage(dt);
    compare(IntegrationMethod::TR_BDF2, first.stage_dt, &first);
    mos.accept_solution(point(1.17));
    cap.accept_solution(point(1.17));
    const auto second = second_stage(dt);
    compare(IntegrationMethod::TR_BDF2, dt, &second);
    mos.restore_state();
    cap.restore_state();
    compare(IntegrationMethod::TRAPEZOIDAL, .5 * dt);
    mos.reset_state();
    cap.reset_state();
    mos.accept_solution(point(-.5));
    cap.accept_solution(point(-.5));
    compare(IntegrationMethod::BACKWARD_EULER, dt);
}

TEST(LinearCompanions, LevelThreeOverlapRestoresHistoryAfterAStageOrRetry) {
    devices::MOSFETLevel3Params params;
    params.w = 10e-6;
    params.cgso = 100e-9;
    // In cutoff the oxide's capacitance lies between the gate and the bulk.
    // With both at one node, and junctions that carry nothing, the overlap
    // is alone.
    params.vto = 10.0;
    params.is = 0.0;
    devices::MOSFET_Level3_N mos(1, "M1", 0, 1, 0, 1, params);
    mos.set_junction_gmin(0.0);
    devices::Capacitor cap(2, "C1", 1, 0, params.cgso * params.get_weff());
    compare_overlap_history(mos, cap);
}

TEST(LinearCompanions, LevelOneOverlapRestoresCurrentAndCharge) {
    const Real width = 10e-6, length = 1e-6;
    devices::MOSFET_N mos(1, "M1", 0, 1, 0, 2e-5, width, length, .7, 1e-7);
    devices::Capacitor cap(2, "C1", 1, 0, width * 1e-7);
    compare_overlap_history(mos, cap);
    // All three far terminals are at ground. The gate sees the sum of
    // the overlaps while each individual branch keeps its own current.
    devices::MOSFET_P pmos(3, "M2", 0, 1, 0, 2e-5, width, length, -.7, 1e-7, 2e-7, 4e-7);
    const Real capacitance = width * (1e-7 + 2e-7) + length * 4e-7;
    pmos.accept_solution(point(-.75));
    pmos.save_state();
    pmos.accept_solution(point(.2));
    EXPECT_NEAR(pmos.get_charge(), .2 * capacitance, 1e-26);
    pmos.restore_state();
    EXPECT_NEAR(pmos.get_charge(), -.75 * capacitance, 1e-26);
    pmos.reset_state();
    EXPECT_EQ(pmos.get_charge(), 0);
}

// A TR-BDF2 stage lies inside its full step. A following BDF3 step
// differentiates its three previous endpoints and must skip that stage.
TEST(LinearCompanions, GateOverlapFollowingTRBDF2UsesThreeFullEndpoints) {
    const Real dt = 1e-8, c = 2e-12;
    devices::MOSFET_N mos(1, "M1", 0, 1, 0, 2e-5, 1e-5, 1e-6, .7, c / 1e-5);
    devices::Capacitor cap(2, "C1", 1, 0, c);
    for (devices::Device* d : std::array<devices::Device*, 2>{&mos, &cap}) {
        d->accept_solution(point(.4));
        stamp_of(*d, dt, IntegrationMethod::BACKWARD_EULER);
        d->accept_solution(point(.7));
        d->save_state();
        const auto first = first_stage(dt);
        stamp_of(*d, first.stage_dt, IntegrationMethod::TR_BDF2, nullptr, &first);
        d->accept_solution(point(.8));
        const auto second = second_stage(dt);
        stamp_of(*d, dt, IntegrationMethod::TR_BDF2, nullptr, &second);
        d->accept_solution(point(1.1));
        const auto stamp = stamp_of(*d, dt, IntegrationMethod::GEAR3);
        const Real expected = c * (-18 * 1.1 + 9 * .7 - 2 * .4) / (6 * dt);
        EXPECT_NEAR(stamp.i_eq, expected, 1e-18) << d->name();
    }
}

namespace {
// charge(v): the charge of the junctions at v, 0 at 0 V, where they are stamped
template <class Charge>
void expect_junction_bdf_history(devices::Device& device, Charge charge) {
    constexpr Real dt = 1e-8;
    SCOPED_TRACE(device.name());
    device.accept_operating_point(point(.1));
    stamp_of(device, dt, IntegrationMethod::BACKWARD_EULER);
    device.accept_solution(point(.2));
    device.save_state();
    const auto first = first_stage(dt);
    stamp_of(device, first.stage_dt, IntegrationMethod::TR_BDF2, nullptr, &first);
    device.accept_solution(point(.3));
    const auto second = second_stage(dt);
    const auto stage = stamp_of(device, dt, IntegrationMethod::TR_BDF2, nullptr, &second);
    const Real i_eq = (second.alpha1 * charge(.3) + second.alpha2 * charge(.2)) / (second.beta0 * dt);
    EXPECT_NEAR(stage.i_eq, i_eq, 1e-12);
    device.accept_solution(point(.4));
    const auto next = stamp_of(device, dt, IntegrationMethod::GEAR3);
    EXPECT_NEAR(next.i_eq, (-18 * charge(.4) + 9 * charge(.2) - 2 * charge(.1)) / (6 * dt), 1e-12);
}
} // namespace

TEST(DepletionCharge, IntegratesAcrossTheForwardKnee) {
    constexpr Real potential = 0.78;
    constexpr Real cj = 27e-12;
    for (const Real fc : {0.42, 0.68}) {
        for (const Real grading : {1.0 - 1.1e-12, 1.0, 1.0 + 3e-12}) {
            const Real knee = fc * potential;
            const Real half_span = 1e-7;
            const auto low = core::depletion(knee - half_span, cj, potential, grading, fc);
            const auto high = core::depletion(knee + half_span, cj, potential, grading, fc);
            // The mean capacitance over this symmetric interval equals the
            // knee capacitance to second order in the voltage increment.
            const Real expected = 2.0 * half_span * cj / std::pow(1.0 - fc, grading);
            EXPECT_NEAR(high.q - low.q, expected, expected * 2e-8);
        }
    }
    // For M = 1/2 the rationalized primitive at the knee is finite even
    // when 1 - FC is indistinguishable from one in floating point.
    constexpr Real tiny_fc = 1e-18;
    const Real small_q = 2.0 * cj * tiny_fc / (1.0 + std::sqrt(1.0 - tiny_fc));
    EXPECT_NEAR(core::depletion(tiny_fc, cj, 1.0, 0.5, tiny_fc).q,
                small_q, small_q * 2e-15);
}

// Both bipolar junctions have constant capacitance with zero grading and
// transit time. The depletion charge of the diode, with VJ = 2 V and M = 1/2,
// is the integral of C / sqrt(1 - V/2) over the voltage.
TEST(LinearCompanions, JunctionsKeepFullEndpointsAcrossTRBDF2) {
    devices::BJTParams p;
    p.cje = 2e-12;
    p.cjc = 3e-12;
    p.mje = p.mjc = 0.0;
    const Real c = p.cje + p.cjc;
    devices::BJT<devices::BJTPolarity::NPN> npn(1, "QN", 0, 1, 0, p);
    devices::BJT<devices::BJTPolarity::PNP> pnp(2, "QP", 0, 1, 0, p);
    const auto linear = [c](Real v) { return c * v; };
    expect_junction_bdf_history(npn, linear);
    expect_junction_bdf_history(pnp, linear);
    devices::Diode diode(3, "D1", 1, 0, 1e-14, 1.0, c, 2.0, .5);
    expect_junction_bdf_history(diode, [c](Real v) { return 4.0 * c * (1.0 - std::sqrt(1.0 - v / 2.0)); });
}

// A BDF3 step following two TR-BDF2 stages sees only complete endpoints.
// Vary the intermediate gate bias: it changes the second-stage source but
// has no effect on the source of that subsequent BDF3 step.
TEST(LinearCompanions, BSIM4BranchAndTerminalChargesKeepOnlyFullEndpoints) {
    for (const std::string& model : {"nmos", "pmos"}) {
        const Real sign = model == "nmos" ? 1.0 : -1.0;
        for (const std::string& parameters : {"xpart=-1 cgso=50n", "xpart=0 cgso=0"}) {
            SCOPED_TRACE(model + " " + parameters);
            auto history_sources = [&](Real gamma) {
                parser::NetlistParser parser;
                auto circuit = parser.parse_string("gate at node one\nVg g 0 0\nM1 0 g 0 0 qm W=10u L=180n\n"
                    ".model qm " + model + "(level=14 capmod=2 vth0=" + std::to_string(sign * .5) +
                    " toxe=3n cgdo=0 cgbo=0 cf=0 " + parameters + ")\n.end\n");
                auto q = circuit.circuit->get_device("M1");
                constexpr Real dt = 1e-9;
                q->accept_operating_point(point(sign * .45));
                stamp_of(*q, dt, IntegrationMethod::BACKWARD_EULER);
                q->accept_solution(point(sign * .65));
                q->save_state();
                const auto first = first_stage(dt);
                stamp_of(*q, first.stage_dt, IntegrationMethod::TR_BDF2, nullptr, &first);
                q->accept_solution(point(sign * gamma));
                const auto second = second_stage(dt);
                const auto inside = stamp_of(*q, dt, IntegrationMethod::TR_BDF2, nullptr, &second);
                q->accept_solution(point(sign * .9));
                const auto following = stamp_of(*q, dt, IntegrationMethod::GEAR3);
                return std::pair{inside.i_eq, following.i_eq};
            };
            const auto a = history_sources(.70);
            const auto b = history_sources(.85);
            EXPECT_GT(std::abs(a.first - b.first), 1e-9);
            EXPECT_NEAR(a.second, b.second, 1e-15);
        }
    }
}
