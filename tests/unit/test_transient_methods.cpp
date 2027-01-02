// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <fmt/format.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "kirimaspice/devices/waveform.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/klu_solver.hpp"
#include "kirimaspice/solvers/transient_session.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"
#include "linear_transient.hpp"

using namespace kirimaspice;
using namespace kirimaspice::solvers;

namespace {

const std::string rc = "step\nV1 in 0 1\nR1 in out 1k\nC1 out 0 1u\n";

auto parse(const std::string& options, const std::string& tran = "50u 1m 0 200u UIC",
           const std::string& circuit = rc) {
    parser::NetlistParser parser;
    return parser.parse_string(circuit + ".options " + options + "\n.tran " + tran + "\n.end\n");
}

auto run(const std::string& options, const std::string& tran = "50u 1m 0 200u UIC",
         const std::string& circuit = rc) {
    auto deck = parse(options, tran, circuit);
    const auto out = deck.circuit->get_node_id("out") - 1;
    const auto& t = deck.config.transient;
    TransientSolver solver(*deck.circuit, deck.config);
    auto result = solver.solve(t.start_time, t.end_time, std::min(t.initial_step, t.max_step));
    EXPECT_EQ(result.status, ConvergenceStatus::SUCCESS);
    return std::pair{std::move(result), out};
}

// Amplification of the decaying mode, h in time constants.
Real gain(Real h) {
    const Real d = 1.0 - 1.0 / std::sqrt(2.0);
    return (1.0 - (std::sqrt(2.0) - 1.0) * h) / std::pow(1.0 + d * h, 2);
}

TEST(TransientMethods, StepSelectionIsIndependentOfOptionOrder) {
    EXPECT_TRUE(parse("adaptive_step=1").config.transient.adaptive_order);
    for (const std::string name : {"be", "trap", "gear", "bdf2", "gear3", "tr_bdf2", "NDF2"}) {
        SCOPED_TRACE(name);
        EXPECT_FALSE(parse("method=" + name + " adaptive_step=1").config.transient.adaptive_order);
        EXPECT_FALSE(parse("adaptive_step=1 method=" + name).config.transient.adaptive_order);
    }
    const auto t = parse("method=gear3 method=auto adaptive_step=1").config.transient;
    EXPECT_TRUE(t.adaptive_order);
    EXPECT_EQ(t.method, IntegrationMethod::TRAPEZOIDAL);
    EXPECT_EQ(parse("method=TR-BDF2").config.transient.method, IntegrationMethod::TR_BDF2);
    EXPECT_EQ(parse("method=ndf2").config.transient.method, IntegrationMethod::NDF2);
}

TEST(TransientMethods, NamedMethodsOverrideMaxordOnTheActualAdaptiveGrid) {
    // MAXORD=1 confines AUTO to BE. Check every accepted interval of the
    // other methods independently, including startup and the shortened last step.
    for (const std::string name : {"auto", "be", "trap", "gear2", "gear3", "ndf2", "trbdf2"}) {
        SCOPED_TRACE(name);
        auto [r, out] = run("adaptive_step=1 maxord=1 method=" + name);
        const auto& p = r.timepoints;
        ASSERT_GT(p.size(), 5u);
        EXPECT_DOUBLE_EQ(p.back().time, 1e-3);
        auto y = [&](std::size_t i) { return p[i].node_voltages.at(out); };
        auto h = [&](std::size_t i) { return (p[i].time - p[i - 1].time) * 1e3; };
        bool varied = false;
        for (std::size_t i = 1; i < p.size(); ++i) {
            SCOPED_TRACE(i);
            varied |= std::abs(h(i) - h(1)) > 1e-6;
            const Real slope = (y(i) - y(i - 1)) / h(i);
            if (name == "be" || name == "auto" || i == 1 || (name == "gear2" && i == 2)) {
                EXPECT_NEAR(slope, 1 - y(i), 1e-8);
            } else if (name == "trap") {
                EXPECT_NEAR(slope, 1 - (y(i) + y(i - 1)) / 2, 1e-8);
            } else if (name == "trbdf2") {
                EXPECT_NEAR(y(i), 1 + (y(i - 1) - 1) * gain(h(i)), 1e-11);
            } else {
                // Newton divided differences on the measured grid, as
                // opposed to the solver's Lagrange derivative coefficients.
                const Real prev = (y(i - 1) - y(i - 2)) / h(i - 1);
                const Real second = (slope - prev) / (h(i) + h(i - 1));
                Real derivative = slope + h(i) * second;
                if (i >= 4 && name != "gear2") {
                    const Real older = (y(i - 2) - y(i - 3)) / h(i - 2);
                    const Real prev2 = (prev - older) / (h(i - 1) + h(i - 2));
                    const Real third = (second - prev2) / (h(i) + h(i - 1) + h(i - 2));
                    derivative += (name == "ndf2" ? 0.5 : 1.0) * h(i) * (h(i) + h(i - 1)) * third;
                }
                EXPECT_NEAR(derivative, 1 - y(i), 1e-8);
            }
        }
        EXPECT_TRUE(varied);
        if (name == "be") EXPECT_GT(r.stats.timestep_rejects, 0u);
    }
}

TEST(TransientMethods, EqualStepNdf2ForChargeAndFlux) {
    for (bool rl : {false, true}) {
        const std::string circuit = rl ? "rl\nV1 in 0 1\nR1 in out 1k\nL1 out 0 1\n" : rc;
        auto [r, out] = run("method=ndf2", "100u 1m UIC", circuit);
        ASSERT_EQ(r.timepoints.size(), 11u);
        Real a = 0, b = 0, c = 0;
        constexpr Real h = 0.1;
        for (std::size_t i = 1; i < r.timepoints.size(); ++i) {
            const Real v = r.timepoints[i].node_voltages.at(out);
            Real expected = (15 * a - 6 * b + c + 6 * h) / (10 + 6 * h);
            if (i == 1) expected = h / (1 + h);
            else if (i < 4) expected = (4 * a - b + 2 * h) / (3 + 2 * h);
            EXPECT_NEAR(rl ? 1 - v : v, expected, 1e-11) << i;
            c = b;
            b = a;
            a = expected;
        }
    }
}

TEST(TransientMethods, Ndf2ConvergesAtSecondOrder) {
    auto error = [](const std::string& step) {
        auto [r, out] = run("method=ndf2", step + " 1m UIC");
        return std::abs(r.timepoints.back().node_voltages.at(out) - (1 - std::exp(-1.0)));
    };
    const Real ratio = error("20u") / error("10u");
    EXPECT_GT(ratio, 3.8);
    EXPECT_LT(ratio, 4.2);
}

TEST(TransientMethods, AutomaticOrderEstimatesTheFirstBackwardEulerStep) {
    const std::string discharge = "discharge\nR1 out 0 1k\nC1 out 0 1u\n.ic v(out)=1\n";
    for (const std::string estimator : {"physical", "pc", "combined"}) {
        SCOPED_TRACE(estimator);
        auto [r, out] = run("method=auto adaptive_step=1 trtol=1 lte_reltol=1e-3 "
                            "lte_abstol=1e-6 error_est=" + estimator, "1m 1m UIC", discharge);
        ASSERT_GT(r.timepoints.size(), 2u);
        EXPECT_GT(r.stats.timestep_rejects, 0u);
        const auto& first = r.timepoints[1];
        const Real h = first.time / 1e-3;  // in RC time constants
        const Real full = 1 / (1 + h);
        const Real halves = 1 / std::pow(1 + h / 2, 2);
        EXPECT_NEAR(first.node_voltages.at(out), full, 1e-12);
        EXPECT_LE(2 * std::abs(full - halves), 1e-6 + 1e-3 * full);
    }
}

// No step is refused at min_step or below it. One that the stop time cuts
// shorter than min_step still ends at the stop time.
TEST(TransientMethods, MinimumStepCannotCrossTheStopTime) {
    auto deck = parse("method=tr_bdf2 adaptive_step=1 lte_reltol=1e-6", "100u 50u 0 100u UIC");
    auto& t = deck.config.transient;
    t.min_step = 100e-6;
    TransientSolver solver(*deck.circuit, deck.config);
    const auto r = solver.solve(0, t.end_time, t.initial_step);
    EXPECT_EQ(r.status, ConvergenceStatus::SUCCESS);
    EXPECT_EQ(r.stats.timestep_rejects, 0u);
    ASSERT_EQ(r.timepoints.size(), 2u);
    EXPECT_EQ(r.timepoints.back().time, t.end_time);
}

TEST(TransientMethods, RepeatedMatrixUsesNewRhsAndAnyCoefficientChange) {
    // The same linear circuit can have different sources or history at
    // each stage. A small coefficient change must still invalidate the LU.
    KLUSolver solver;
    SparseMatrix g;
    g.n_rows = g.n_cols = 2;
    g.add_entry(0, 0, 2.0);
    g.add_entry(1, 1, 4.0);
    DenseVector x;
    ASSERT_TRUE(solver.analyze_and_factorize(g));
    ASSERT_TRUE(solver.solve({2, 8}, x));
    EXPECT_EQ(x, (DenseVector{1, 2}));
    ASSERT_TRUE(solver.refactorize(g));
    ASSERT_TRUE(solver.solve({4, 4}, x));
    EXPECT_EQ(x, (DenseVector{2, 1}));
    g.values[0] += 1e-10;
    ASSERT_TRUE(solver.refactorize(g));
    ASSERT_TRUE(solver.solve({4, 4}, x));
    EXPECT_DOUBLE_EQ(x[0], 4.0 / g.values[0]);
    g.values[0] = 0;
    EXPECT_FALSE(solver.refactorize(g));
    g.values[0] = 2;
    ASSERT_TRUE(solver.analyze_and_factorize(g));
    ASSERT_TRUE(solver.solve({2, 8}, x));
    EXPECT_EQ(x, (DenseVector{1, 2}));
}

TEST(TransientMethods, TrBdf2RejectsDoNotAdvanceHistory) {
    std::size_t embedded_points = 0;
    for (const std::string estimate : {"physical", "pc", "combined"}) {
        SCOPED_TRACE(estimate);
        auto [r, out] = run("method=tr_bdf2 adaptive_step=1 lte_reltol=1e-5 error_est=" + estimate);
        ASSERT_GT(r.stats.timestep_rejects, 0u);
        ASSERT_GT(r.timepoints.size(), 3u);
        // On this smooth decay a quadratic predictor permits a larger
        // step. A silent override to PHYSICAL would give identical grids.
        if (estimate == "physical") embedded_points = r.timepoints.size();
        if (estimate == "pc") EXPECT_LT(r.timepoints.size(), embedded_points);
        Real y = 0;
        for (std::size_t i = 1; i < r.timepoints.size(); ++i) {
            const auto& p = r.timepoints[i];
            const Real h = 1e3 * (p.time - r.timepoints[i - 1].time);
            y = i == 1 ? h / (1 + h) : 1 + (y - 1) * gain(h);
            ASSERT_NEAR(p.node_voltages.at(out), y, 1e-10) << i;
        }
    }
}

TEST(TransientMethods, TrBdf2RestartsAtTheActualSourceEdge) {
    // The pulse jumps immediately after the corner. Every post-edge
    // interval, including the first accepted retry, has the same gain law.
    for (const std::string adaptive : {"0", "1"}) {
        auto [r, out] = run("method=tr_bdf2 adaptive_step=" + adaptive, "100u 1m 0 100u",
                            "pulse\nV1 in 0 PULSE(0 1 250u 0 0 2m 4m)\nR1 in out 1k\nC1 out 0 1u\n");
        if (adaptive == "1") EXPECT_GT(r.stats.timestep_rejects, 0u);
        Real y = 0.0;
        bool corner = false;
        for (std::size_t i = 1; i < r.timepoints.size(); ++i) {
            const auto& p = r.timepoints[i];
            if (corner) y = 1 + (y - 1) * gain(1e3 * (p.time - r.timepoints[i - 1].time));
            if (std::abs(p.time - 250e-6) < 1e-15) corner = true;
            ASSERT_NEAR(p.node_voltages.at(out), y, 1e-10) << i;
        }
        EXPECT_TRUE(corner);
    }
}

TEST(TransientMethods, TrBdf2PredictorUsesOnlyWholeSteps) {
    // A linear source is predicted exactly even when the step grows.
    for (const std::string estimate : {"pc", "combined"}) {
        auto [r, out] = run("method=tr_bdf2 adaptive_step=1 error_est=" + estimate,
                            "10u 1m 0 100u", "ramp\nV1 out 0 PWL(0 0 1m 1)\nC1 out 0 1u\n");
        EXPECT_EQ(r.stats.timestep_rejects, 0u);
        EXPECT_LT(r.timepoints.size(), 40u);
        EXPECT_NEAR(r.timepoints.back().node_voltages.at(out), 1.0, 1e-12);
    }
}

TEST(TransientMethods, TrBdf2RepeatedDacEdgesAndRollback) {
    using devices::Logic;
    auto deck = parse("method=tr_bdf2", "200u 2m",
                      "dac\nA1 [d] [in] dac\n.model dac dac_bridge(t_rise=0 t_fall=0)\n"
                      "R1 in out 1k\nC1 out 0 1u\n");
    const auto out = deck.circuit->get_node_id("out") - 1;
    const DigitalDrive initial{"d", Logic::zero};
    TransientSession session(std::move(deck), std::span(&initial, 1));
    Real y = 0.0;
    for (int i = 1; i <= 10; ++i) {
        const Real input = i % 2;
        session.drive("d", input == 1 ? Logic::one : Logic::zero);
        y = input + (y - input) * gain(0.2);
        ASSERT_EQ(session.advance(session.stop_time()), ConvergenceStatus::SUCCESS);
        const Real first = session.point().node_voltages.at(out);
        EXPECT_NEAR(first, y, 1e-11) << i;
        session.rollback();
        ASSERT_EQ(session.advance(session.stop_time()), ConvergenceStatus::SUCCESS);
        EXPECT_EQ(session.point().node_voltages.at(out), first);
        session.commit();
    }
}

// The vector for the charges, like accept_solution, has ground at zero. The
// charges follow the nodes of the device, and only those: a one-place shift
// would react to another node. They are those of the candidate, before it is
// accepted, and accepting or restoring a point does not change them.
TEST(TransientMethods, JunctionChargeEstimatesUseTheCandidateAtTheCorrectNodes) {
    for (const std::string device : {
             "D1 a c dm\n.model dm D cjo=2p",
             "Q1 a b c qm\n.model qm NPN cje=1p cjc=1p",
             "Z1 a b c zm\n.model zm NMF cgs=1p cgd=0.5p cds=0.1p",
             "M1 a b c d mm W=10u L=1u\n.model mm nmos level=8",
             "M1 a b c d mm W=10u L=1u\n.model mm nmos level=14"}) {
        SCOPED_TRACE(device);
        auto deck = parse("method=ndf2", "1n 10n",
                          "junctions\nRa a 0 1k\nRb b 0 1k\nRc c 0 1k\nRd d 0 1k\n" + device + "\n");
        auto part = deck.circuit->get_device(device.substr(0, 2));
        ASSERT_TRUE(part);
        DenseVector v(deck.circuit->num_nodes(), 0);
        v.at(deck.circuit->get_node_id("a")) = 0.4;
        v.at(deck.circuit->get_node_id("b")) = 0.85;
        v.at(deck.circuit->get_node_id("c")) = 0.25;
        v.at(deck.circuit->get_node_id("d")) = 0.1;
        part->accept_operating_point(v);
        part->save_state();
        const auto charges_at = [&](const DenseVector& x) {
            std::vector<Real> charges;
            part->append_charges(x, charges);
            return charges;
        };
        const auto charges = charges_at(v);
        ASSERT_FALSE(charges.empty());
        const auto nodes = part->nodes();
        for (const char* name : {"a", "b", "c", "d"}) {
            SCOPED_TRACE(name);
            const NodeId node = deck.circuit->get_node_id(name);
            DenseVector changed = v;
            changed.at(node) += 0.05;
            if (std::find(nodes.begin(), nodes.end(), node) == nodes.end()) {
                EXPECT_EQ(charges_at(changed), charges);
                continue;
            }
            EXPECT_NE(charges_at(changed), charges);
            part->accept_solution(changed);
            part->restore_state();
            EXPECT_EQ(charges_at(v), charges);
        }
    }
}

TEST(TransientMethods, AdaptiveJunctionCapacitanceDoesNotStallAfterWarmup) {
    // A small junction capacitance in parallel with the 100 nF load.
    // The 0.8 ms high plateau is eight time constants long.
    const std::string diode =
        "diode\nV1 in 0 PWL(0 0 200u 0.85 1m 0.85 1.05m 0 2m 0)\n"
        "R1 in out 1k\nC1 out 0 100n\nD1 out 0 dm\n.model dm D(IS=1p N=1 CJO=2p TT=1n)\n";
    for (const std::string method : {"ndf2", "tr_bdf2"}) {
        SCOPED_TRACE(method);
        auto [r, out] = run("adaptive_step=1 method=" + method + " lte_reltol=1e-5 itl5=10000",
                            "5u 2m 0 50u", diode);
        ASSERT_FALSE(r.timepoints.empty());
        EXPECT_DOUBLE_EQ(r.timepoints.back().time, 2e-3);
        // After the ramp down, passive discharge is at least as fast
        // as an RC decay from 0.85 V over 9.5 nominal time constants.
        EXPECT_NEAR(r.timepoints.back().node_voltages.at(out), 0.0, 1e-4);
    }
}

TEST(TransientMethods, MesfetChargeEstimateUsesTheWholeTrBdf2Step) {
    // Far above VTO, with a large PB and a large ALPHA, Statz's gate charge is
    // CGS VGS, all of it on the gate-source branch
    for (const std::string model : {"NMF", "PMF"}) {
        SCOPED_TRACE(model);
        const std::string sign = model == "NMF" ? "" : "-";
        const std::string wave = "gate sine\nVd d 0 " + sign + "1\nVg out 0 SIN(" + sign + "0.2 " + sign +
                                 "0.1 1k)\n"
                                 "Z1 d out 0 zm\n.model zm " + model +
                                 " beta=1n vto=-1000 pb=1e9 alpha=1e6 cgs=1p cgd=0 cds=0\n";
        auto [r, gate] = run("method=tr_bdf2 adaptive_step=1 trtol=0.5 chgtol=1e-18 lte_reltol=1e-3",
                             "1u 2m 0 1m", wave);
        ASSERT_GT(r.timepoints.size(), 40u);
        EXPECT_GT(r.stats.timestep_rejects, 0u);
        // The source holds the gate, so only the 1 pF gate-source charge sets
        // the steps. Its error is h^3 q''' / 12 over the whole step from the
        // previous accepted endpoint, with q''' from the accepted points.
        Real largest = 0.0;
        for (std::size_t i = 4; i < r.timepoints.size(); ++i) {
            const auto q = [&](std::size_t k) { return 1e-12 * r.timepoints[k].node_voltages.at(gate); };
            const Real h = r.timepoints[i].time - r.timepoints[i - 1].time;
            const Real h1 = r.timepoints[i - 1].time - r.timepoints[i - 2].time;
            const Real h2 = r.timepoints[i - 2].time - r.timepoints[i - 3].time;
            const Real slope = (q(i) - q(i - 1)) / h, previous = (q(i - 1) - q(i - 2)) / h1;
            const Real second = (slope - previous) / (h + h1);  // q'' / 2, one step apart
            const Real before = (previous - (q(i - 2) - q(i - 3)) / h2) / (h1 + h2);
            const Real error = h * h * h * std::abs(6.0 * (second - before) / (h + h1 + h2)) / 12.0;
            const Real tolerance = std::max(1e-3 * std::max({std::abs(q(i)), std::abs(q(i - 1)), 1e-18}),
                                            h * (1e-12 + 1e-3 * std::max(std::abs(slope), std::abs(previous))));
            largest = std::max(largest, error / tolerance);
        }
        EXPECT_LE(largest, 0.5 * (1.0 + 1e-9));
        EXPECT_GT(largest, 0.4);  // the estimate, not another limit, sets the steps
    }
}

TEST(TransientMethods, Bsim3ClearsTheTrialStageOnAcceptanceAndRollback) {
    auto deck = parse("method=tr_bdf2", "10m 100m", "gate ramp\nVd d 0 1\n"
                      "Vg g 0 PWL(0 0 1 1)\nM1 d g 0 0 mm w=10u l=1u\n.model mm nmos level=8\n");
    TransientSolver solver(*deck.circuit, deck.config);
    const auto r = solver.solve(0, 0.1, 0.01);
    ASSERT_EQ(r.status, ConvergenceStatus::SUCCESS);
    const auto device = deck.circuit->get_device("M1");
    ASSERT_TRUE(device);
    const auto& x = r.timepoints.back().node_voltages;
    DenseVector accepted{0.0};
    accepted.insert(accepted.end(), x.begin(), x.end());
    // Discarding a trial stamped with stage-2 coefficients leaves the charges
    // and the next stamp as they were.
    const auto charges_at_the_point = [&] {
        std::vector<Real> charges;
        device->append_charges(accepted, charges);
        return charges;
    };
    const auto next_stamp = [&] {
        MNASystem mna;
        mna.resize(x.size(), 0);
        device->stamp_transient(mna, x, 0.01, IntegrationMethod::BACKWARD_EULER, nullptr, nullptr);
        return mna.b;
    };
    const auto charges = charges_at_the_point();
    const auto rhs = next_stamp();
    ASSERT_FALSE(charges.empty());
    device->save_state();
    MNASystem mna;
    mna.resize(x.size(), 0);
    TR_BDF2_Coefficients stage{};
    stage.stage = 2;
    stage.gamma = 2.0 - std::sqrt(2.0);
    stage.full_dt = 0.01;
    stage.stage_dt = (1.0 - stage.gamma) * stage.full_dt;
    stage.alpha0 = 1.0;
    stage.beta0 = stage.gamma / 2.0;
    stage.alpha2 = (1.0 - stage.gamma) / 2.0;
    stage.alpha1 = -(1.0 + stage.alpha2);
    device->stamp_transient(mna, x, stage.full_dt, IntegrationMethod::TR_BDF2, nullptr, &stage);
    device->restore_state();
    EXPECT_EQ(charges_at_the_point(), charges);
    EXPECT_EQ(next_stamp(), rhs);
}

}  // namespace

// A behavioural source that switches in the middle of a step makes the
// current of a capacitor, or the voltage of an inductor, jump at a time that
// is no breakpoint. The error of the charge then shrinks no faster than its
// tolerance, wherever the jump lies, and the run must still end.
TEST(TransientMethods, JumpOfACurrentDoesNotStopAnAdaptiveRun) {
    const Real golden = 0.6180339887498949;  // spreads the instants evenly
    for (const std::string method : {"gear2", "trap"}) {
        for (int k = 0; k < 30; ++k) {
            const Real level = 0.3 + 0.4 * std::fmod(k * golden, 1.0);
            // Keep the same switching instant in C++23 and C++26.
            const std::string threshold = fmt::format("{:.6f}", level);
            SCOPED_TRACE(method + " " + threshold);
            const std::string gate = "jump\nVg g 0 pulse(0 1 1u 1u 1u 50u 200u)\n";
            const std::string test = "V(g)>" + threshold + " ? 10 : 0";
            const std::string options = "adaptive_step=1 method=" + method;
            const Real after = 20e-6 - (1.0 + std::stod(threshold)) * 1e-6;

            auto [c, vc] = run(options, "0.1u 20u 0 1u",
                               gate + "B1 0 out I={" + test + "}\nC1 out 0 10u\nR1 out 0 10\n");
            const Real charged = 100.0 * -std::expm1(-after / 100e-6);
            EXPECT_NEAR(c.timepoints.back().node_voltages.at(vc), charged, 2e-3 * charged);

            auto [l, vl] = run(options, "0.1u 20u 0 1u",
                               gate + "B1 x 0 V={" + test + "}\nL1 x out 10u\nR1 out 0 1\n");
            const Real driven = 10.0 * -std::expm1(-after / 10e-6);
            EXPECT_NEAR(l.timepoints.back().node_voltages.at(vl), driven, 2e-3 * driven);
        }
    }
}

// Under UIC a supply jumps from 0 to its value in the first step. A node
// behind 6 ohm and 1 fF follows in 6 fs: two formulas differ there by more
// than the tolerance at every step down to min_step, 1 fs, and the run must
// go on from there. The exact voltages are the step response of the two RC
// sections.
TEST(TransientMethods, JumpAtTheStartDoesNotStopAnAdaptiveRun) {
    const std::string circuit =
        "jump\nV1 in 0 1.8\nR1 in x 6\nC1 x 0 1f\nR2 x out 1k\nC2 out 0 5f\n";
    const Real a = 1.0 / (6.0 * 1e-15), b = 1.0 / (1e3 * 1e-15), c = 1.0 / (1e3 * 5e-15);
    const Real half = 0.5 * (a + b + c);
    const Real fast = -half - std::sqrt(half * half - a * c), slow = a * c / fast;
    const auto exact = [&](Real t) {
        return 1.8 * (1.0 - (fast * std::exp(slow * t) - slow * std::exp(fast * t)) / (fast - slow));
    };
    for (const std::string options : {"", " method=trap", " method=tr_bdf2", " error_est=physical"}) {
        SCOPED_TRACE(options);
        const auto [result, out] = run("adaptive_step=1" + options, "1p 50p UIC", circuit);
        ASSERT_GT(result.timepoints.size(), 50u);
        for (const auto& point : result.timepoints) {
            EXPECT_NEAR(point.node_voltages.at(out), exact(point.time), 5e-3) << point.time;
        }
    }
}

// Every period of a source takes a step at least, so a run needs the corners
// of no more periods than ITL5 allows steps. A TSTOP of 1e11 s behind a period
// of 2 s took 44 GB for the corners of all of them.
TEST(TransientMethods, CornersBeyondTheLastPossibleStepAreNotListed) {
    const devices::PulseWaveform pulse(0.0, 1.0, 1e-6, 1e-9, 1e-9, 1.0, 2.0);
    std::vector<Real> corners;
    pulse.breakpoints(1e11, 3, corners);
    ASSERT_EQ(corners.size(), 12u);
    EXPECT_DOUBLE_EQ(corners.front(), 1e-6);
    EXPECT_DOUBLE_EQ(corners.back(), 5.000001002);

    // One step from each corner to the next: ITL5 stops the run on the last
    // corner that it allows
    const std::string circuit = "pulses\nV1 out 0 pulse(0 1 1 1 1 1 4)\nR1 out 0 1k\nC1 out 0 1u\n";
    for (const std::string options : {"", " adaptive_step=1"}) {
        SCOPED_TRACE(options);
        auto deck = parse("itl5=40" + options, "1 10000", circuit);
        TransientSolver solver(*deck.circuit, deck.config);
        const auto result = solver.solve(0, 10000, 1);
        EXPECT_EQ(result.status, ConvergenceStatus::MAX_ITERATIONS);
        ASSERT_EQ(result.timepoints.size(), 41u);
        for (std::size_t n = 0; n < result.timepoints.size(); ++n) {
            EXPECT_NEAR(result.timepoints[n].time, static_cast<Real>(n), 1e-9);
        }
    }
}

// ERROR_EST=pc estimates the error that the formula in use makes in a step,
// and the steps aim at an estimate of 0.9^(order + 1): 0.81 for BE and 0.73
// for order 2. On a lossless LC circuit that is the usual error of a step,
// measured from the exact solution through the point before it. For BDF2 the
// error of the point before that one adds its share, a third of it from step
// to step: 0.73 / (1 - 1/3) = 1.1.
TEST(TransientMethods, EstimateIsTheErrorOfTheFormula) {
    const struct { IntegrationMethod method; Real usual; } cases[] = {
        {IntegrationMethod::BACKWARD_EULER, 0.81}, {IntegrationMethod::TRAPEZOIDAL, 0.73}, {IntegrationMethod::GEAR2, 1.1}};
    for (const auto& c : cases) {
        SCOPED_TRACE(static_cast<int>(c.method));
        circuit::CircuitGraph circuit;
        const auto system = test::add_series_rlc(circuit, 0.0, 1e-3, 1e-6, 10.0);
        SimulationConfig config;
        config.transient.use_initial_conditions = true;
        config.transient.use_adaptive_timestep = true;
        config.transient.adaptive_order = false;
        config.transient.method = c.method;
        config.transient.error_est = ErrorEstimation::PREDICTOR_CORRECTOR;
        config.transient.lte_reltol = 1e-12;
        config.transient.lte_abstol = 1e-4;
        config.transient.chgtol = 1e9;  // leaves the decision to the node voltages
        config.transient.max_step = 1e-3;
        const auto result = TransientSolver(circuit, config).solve(0.0, 1e-3, 1e-7);
        ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
        const auto path = test::trajectory(circuit, system, result);
        std::vector<Real> errors;
        for (std::size_t n = 1; n < path.t.size(); ++n) {
            const auto exact = test::exact_flow(system, path.x[n - 1], path.t[n] - path.t[n - 1]);
            errors.push_back(std::abs(path.x[n].back() - exact.back()) / config.transient.lte_abstol);
        }
        ASSERT_GT(errors.size(), 100u);
        std::nth_element(errors.begin(), errors.begin() + errors.size() / 2, errors.end());
        EXPECT_NEAR(errors[errors.size() / 2], c.usual, 0.1);
    }
}

// The free solutions of the variable-step formulas die out up to a ratio of
// steps of 1 + sqrt(2) for BDF2 and of about 1.6 for BDF3. A constant current
// into a capacitor lets every step grow to the bound: 2, and 1.5 before a
// step of BDF3.
TEST(TransientMethods, StepsGrowWithinTheZeroStabilityOfTheFormula) {
    for (auto method : {IntegrationMethod::BACKWARD_EULER, IntegrationMethod::TRAPEZOIDAL,
                        IntegrationMethod::GEAR2, IntegrationMethod::GEAR3}) {
        SCOPED_TRACE(static_cast<int>(method));
        circuit::CircuitGraph circuit;
        circuit.add_current_source("I1", "0", "out", 0.25);
        circuit.add_capacitor("C1", "out", "0", 0.125);
        SimulationConfig config;
        config.transient.use_initial_conditions = true;
        config.transient.use_adaptive_timestep = true;
        config.transient.adaptive_order = false;
        config.transient.method = method;
        config.transient.max_step = 10.0;
        const auto result = TransientSolver(circuit, config).solve(0.0, 2.0, 1e-3);
        ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
        const auto& p = result.timepoints;
        ASSERT_GT(p.size(), 10u);
        const Real bound = method == IntegrationMethod::GEAR3 ? 1.5 : 2.0;
        for (std::size_t n = 2; n + 1 < p.size(); ++n) {  // the last step ends at the stop time
            EXPECT_NEAR((p[n].time - p[n - 1].time) / (p[n - 1].time - p[n - 2].time), bound, 1e-6) << n;
        }
    }
}

// A discharge through a resistor goes on falling whatever the steps are. With
// fixed steps the whole one may follow one that a host or a corner has cut short
TEST(TransientMethods, WholeStepAfterAShortOneDoesNotOvershoot) {
    for (const std::string method : {"trap", "be", "gear2", "gear3", "ndf2", "tr_bdf2"}) {
        for (const Real tau : {1e-5, 1e-6, 1e-7, 1e-8}) {
            for (const int cuts : {1, 2, 3, 5}) {
                SCOPED_TRACE(fmt::format("{} tau={} cuts={}", method, tau, cuts));
                TransientSession session(parse("method=" + method, "1u 20u UIC",
                                               fmt::format("discharge\nR1 out 0 1\nC1 out 0 {}\n.ic v(out)=1\n", tau)));
                const auto voltage = [&] { return session.point().node_voltages.front(); };
                for (int cut = 1; cut <= cuts; ++cut) {
                    ASSERT_EQ(session.advance(cut * 1e-9), ConvergenceStatus::SUCCESS);
                }
                const Real before = voltage();
                EXPECT_NEAR(before, std::exp(-cuts * 1e-9 / tau), 0.06);
                // The trapezoidal rule alternates here, by as much as the last value
                while (session.point().time < session.stop_time()) {
                    ASSERT_EQ(session.advance(session.stop_time()), ConvergenceStatus::SUCCESS);
                    EXPECT_LE(std::abs(voltage()), 1.0001 * before) << session.point().time;
                    if (method != "trap") EXPECT_GE(voltage(), -0.25 * before) << session.point().time;
                }
            }
        }
    }
}

// TSTART off the grid adds a short step. The step behind it keeps the second order
TEST(TransientMethods, ShortStepOnASmoothWaveformKeepsTheAccuracy) {
    const auto error = [](const std::string& method, const std::string& start) {
        const auto [result, out] = run("method=" + method, "10u 1m " + start + " UIC",
                                       "discharge\nR1 out 0 1k\nC1 out 0 1u\n.ic v(out)=1\n");
        Real largest = 0.0;
        for (const auto& point : result.timepoints) {
            if (point.time < 209e-6) continue;
            largest = std::max(largest, std::abs(point.node_voltages[out] - std::exp(-point.time / 1e-3)));
        }
        return largest;
    };
    for (const std::string method : {"gear2", "gear3", "ndf2"}) {
        for (const std::string start : {"200.1u", "205u", "209u"}) {
            EXPECT_LT(error(method, start), 1.05 * error(method, "0")) << method << " " << start;
        }
    }
}

// The rounding of the time adds up over many steps. After 260 000 of them a step
// of 1e-6 of the others brought the time back to its grid, and the current of a
// capacitor in such a step is the rounding of its voltage over next to no time.
TEST(TransientMethods, ManyStepsStayOnTheirGridWithoutATinyOne) {
    auto deck = parse("itl5=0", "10n 3m", "grid\nV1 a 0 SIN(0 1 1k)\nR1 a 0 1k\n");
    const auto result = TransientSolver(*deck.circuit, deck.config).solve(0.0, 3e-3, 1e-8);
    ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
    ASSERT_EQ(result.timepoints.size(), 300001u);
    Real shortest = 1.0;
    for (std::size_t k = 1; k < result.timepoints.size(); ++k) {
        shortest = std::min(shortest, result.timepoints[k].time - result.timepoints[k - 1].time);
    }
    EXPECT_GT(shortest, 0.99e-8);
}

// ITL5 bounds the accepted steps, and 0 is no bound
TEST(TransientMethods, Itl5OfZeroIsNoLimit) {
    for (const std::string itl5 : {"50", "0"}) {
        parser::NetlistParser parser;
        auto netlist = parser.parse_string("t\nV1 in 0 1\nR1 in out 1k\nC1 out 0 1n\n.options itl5=" + itl5 +
                                           "\n.end\n");
        ASSERT_TRUE(netlist.circuit);
        const auto result = TransientSolver(*netlist.circuit, netlist.config).solve(0.0, 1e-6, 1e-8);
        EXPECT_EQ(result.status == ConvergenceStatus::SUCCESS, itl5 == "0") << itl5;
        EXPECT_EQ(result.timepoints.size(), itl5 == "0" ? 101u : 51u);
    }
}
