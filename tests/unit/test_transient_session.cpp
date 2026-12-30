// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#include "kirimaspice/solvers/transient_session.hpp"
#include <gtest/gtest.h>

#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <random>

using namespace kirimaspice;
using namespace kirimaspice::solvers;

namespace {
const std::string rc = "session\nV1 in 0 1\nR1 in out 1k\nC1 out 0 1u\n";

void same_values(const DenseVector& a, const DenseVector& b) {
    ASSERT_EQ(a.size(), b.size());
    for (std::size_t i = 0; i < a.size(); ++i) {
        ASSERT_EQ(std::bit_cast<std::uint64_t>(a[i]), std::bit_cast<std::uint64_t>(b[i])) << i;
    }
}
void same_point(const TimePoint& a, const TimePoint& b) {
    ASSERT_EQ(std::bit_cast<std::uint64_t>(a.time), std::bit_cast<std::uint64_t>(b.time));
    same_values(a.node_voltages, b.node_voltages);
    same_values(a.branch_currents, b.branch_currents);
}

TransientResult solve_once(parser::NetlistParseResult parsed) {
    parsed.circuit->set_simulation_config(&parsed.config);
    parsed.circuit->expand_all_subcircuits();
    TransientSolver solver(*parsed.circuit, parsed.config);
    const auto& tran = parsed.config.transient;
    return solver.solve(tran.start_time, tran.end_time, std::min(tran.initial_step, tran.max_step));
}

void exercise_pieces(TransientSession& session, const TransientResult& reference) {
    ASSERT_EQ(reference.status, ConvergenceStatus::SUCCESS);
    ASSERT_FALSE(reference.timepoints.empty());
    const auto& points = reference.timepoints;
    while (session.point().time < points.front().time) {
        ASSERT_EQ(session.advance(points.front().time), ConvergenceStatus::SUCCESS);
    }
    same_point(session.point(), points.front());
    session.commit();
    std::mt19937 random(3741);
    for (std::size_t first = 0; first + 1 < points.size();) {
        const std::size_t last = std::min(points.size() - 1, first + 1 + random() % 17);
        for (int attempt = 0; attempt < 2; ++attempt) {
            for (std::size_t i = first + 1; i <= last; ++i) {
                SCOPED_TRACE(i);
                ASSERT_EQ(session.advance(points[last].time), ConvergenceStatus::SUCCESS);
                ASSERT_NO_FATAL_FAILURE(same_point(session.point(), points[i]));
            }
            if (attempt == 0) {
                session.rollback();
                ASSERT_NO_FATAL_FAILURE(same_point(session.point(), points[first]));
            }
        }
        session.commit();
        first = last;
    }
    EXPECT_EQ(session.point().time, session.stop_time());
}

void check_deck(const std::string& deck) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string(deck);
    if (!parsed.config.temp_sweep.temperatures.empty())
        parsed.config.temperature = parsed.config.temp_sweep.temperatures.front();
    const auto reference = solve_once(std::move(parsed));
    TransientSession session(parser.parse_string(deck));
    exercise_pieces(session, reference);
}

TEST(TransientSession, UsesTheSettingsOfTheLastSelectedTransient) {
    // A host requests one transient. Its RC step response must be the
    // same as for a netlist containing just the selected 3 kOhm circuit.
    parser::NetlistParser parser;
    const auto reference = solve_once(parser.parse_string(
        "reference\nV1 in 0 1\nR1 in out 3k\nC1 out 0 1u\n.tran 100u 1m uic\n.end\n"));
    TransientSession session(parser.parse_string(
        rc + ".control\ntran 10u 50u uic\nalter R1=3k\ntran 100u 1m uic\nalter R1=9k\n.endc\n.end\n"));
    exercise_pieces(session, reference);
    // The .TRAN line at the run command
    TransientSession of_line(parser.parse_string(
        rc + ".tran 100u 1m uic\n.control\ntran 10u 50u uic\nalter R1=3k\nrun\nalter R1=9k\n.endc\n.end\n"));
    exercise_pieces(of_line, reference);
}

// The host runs the last tran, on the circuit as the commands before it left it
TEST(TransientSession, ResetSelectsTheCircuitOfTheLastTran) {
    parser::NetlistParser parser;
    const auto resistance_of = [&](const std::string& commands) {
        const std::string deck = "t\n.param r=1k\nV1 in 0 1\nR1 in out {r}\nC1 out 0 1u\n.control\n" + commands +
                                 ".endc\n.end\n";
        TransientSession session(parser.parse_string(deck));
        EXPECT_EQ(session.advance(session.stop_time()), ConvergenceStatus::SUCCESS);
        // One step from 0 V with 1 V at R1: the backward Euler step v = h / (h + R C)
        const auto& point = session.point();
        const Real v = point.node_voltages[1];
        return point.time * (1.0 / v - 1.0) / 1e-6;
    };
    const std::string tran = "tran 10u 10u uic\n";
    EXPECT_NEAR(resistance_of(tran), 1e3, 1e-6);
    EXPECT_NEAR(resistance_of("alterparam r=2k\nreset\n" + tran + "alterparam r=4k\nreset\nalter R1=9k\n"), 2e3, 1e-6);
    EXPECT_NEAR(resistance_of(tran + "alterparam r=2k\nreset\n" + tran), 2e3, 1e-6);
}

TEST(TransientSession, NearbyWaveformCornersUseTheSameGridAsOneShot) {
    // The two corners straddle the same time within the accumulated grid rounding.
    check_deck("corners\nV1 in 0 PWL(0 0 1.25u 1 1.250001u 1.2 3u 0)\n"
               "R1 in out 1k\nC1 out 0 1n\n.tran 1u 5u uic\n.end\n");
}

TEST(TransientSession, RoundoffBetweenHostTickAndAnalogGridNeedsOnlyOneStep) {
    parser::NetlistParser parser;
    TransientSession session(parser.parse_string(rc + ".tran 100u 1m uic\n.end\n"));
    ASSERT_EQ(session.advance(session.stop_time()), ConvergenceStatus::SUCCESS);
    const auto tick = std::nextafter(session.point().time, session.stop_time());
    session.rollback();
    ASSERT_EQ(session.advance(tick), ConvergenceStatus::SUCCESS);
    EXPECT_EQ(session.point().time, tick);
}

TEST(TransientSession, AccumulatedGridRoundingLandsOnEachHostTick) {
    parser::NetlistParser parser;
    TransientSession session(parser.parse_string(rc + ".tran 2.5p 300p uic\n.end\n"));
    for (int tick = 1; tick <= 2; ++tick) {
        const Real limit = tick * 1e-10;
        for (int i = 0; i < 40; ++i) {
            ASSERT_LT(session.point().time, limit);
            ASSERT_EQ(session.advance(limit), ConvergenceStatus::SUCCESS);
        }
        EXPECT_EQ(session.point().time, limit);
        session.commit();
    }
}

TEST(TransientSession, RetakesTransmissionLineHistoryAndCoupledCurrents) {
    for (const char* line : {"T1 a 0 b 0 Z0=50 TD=2n",
                             "O1 a 0 b 0 R=5 L=250n C=100p G=0 TD=2n",
                             "L1 a 0 10n\nL2 b 0 15n\nK1 L1 L2 .75"}) {
        SCOPED_TRACE(line);
        check_deck(std::string("waves\nV1 in 0 PULSE(0 1 2n .1n .3n 5n 20n)\nR1 in a 50\n") +
                   line + "\nR2 b 0 50\n.tran .3n 40n\n.end\n");
    }
}

TEST(TransientSession, RetakesTheArrivalsOfReflectedWaves) {
    // Points between those of the grid, at times that follow from the waves
    for (const char* line : {"T1 a 0 b 0 Z0=50 TD=2.03n", "O1 a 0 b 0 R=5 L=250n C=100p G=0 TD=2.03n"}) {
        SCOPED_TRACE(line);
        check_deck(std::string("waves\nV1 in 0 PULSE(0 1 2n .1n .3n 5n 20n)\nR1 in a 10\n") +
                   line + "\nR2 b 0 1k\nC2 b 0 1p\n.tran .3n 40n\n.end\n");
    }
}

TEST(TransientSession, RetakesTheEdgeOfAJumpAtTimeZero) {
    // The first step and every arrival have an edge of 2e-5 of a step
    for (const char* line : {"T1 a 0 b 0 Z0=50 TD=2.03n", "O1 a 0 b 0 R=5 L=250n C=100p G=0 TD=2.03n",
                             "E1 b 0 FREQ {V(a)} MAG (0,1,0) (100meg,.7071,-45) (1g,.0995,-84.29) DELAY=2.03n"}) {
        SCOPED_TRACE(line);
        check_deck(std::string("waves\nV1 in 0 1\nR1 in a 10\n") + line +
                   "\nR2 b 0 1k\nC2 b 0 1p\n.tran .3n 40n uic\n.end\n");
    }
}

TEST(TransientSession, RetakesTablesOfTheFrequency) {
    // A resonance, a pole with a delay that no grid holds, and a loop through it
    for (const char* table : {"FREQ {V(a)} MAG (0,1,0) (100meg,1.25,-53.13) (200meg,1,-126.87) (1g,.0405,-175.4)",
                              "FREQ {V(a)} MAG (0,1,0) (100meg,.7071,-45) (1g,.0995,-84.29) DELAY=2.03n",
                              "FREQ {V(a)-V(b)} MAG (0,.5,0) (1g,.5,0) DELAY=2.03n"}) {
        SCOPED_TRACE(table);
        check_deck(std::string("tables\nV1 in 0 PULSE(0 1 2n .1n .3n 5n 20n)\nR1 in a 10\nC1 a 0 1p\nE1 b 0 ") +
                   table + "\nR2 b 0 1k\n.tran .3n 40n\n.end\n");
    }
}

TEST(TransientSession, RetakesIntegralsAndDelays) {
    // The corners of the pulse arrive between two points of the grid
    for (const char* method : {"trap", "gear", "gear3", "tr_bdf2", "be"}) {
        SCOPED_TRACE(method);
        check_deck(std::string("integrals and delays\nV1 a 0 PULSE(0 1 20n 3n 3n 100n 400n)\nR1 a b 1k\nC1 b 0 5p\n"
                               "B1 c 0 V=sdt(V(a)*1meg)+delay(V(a),33.3n)+delay(V(b),20n*(1+V(a)))\nR2 c 0 1k\n"
                               ".options method=") + method + "\n.tran 10n 1.5u\n.end\n");
    }
}

TEST(TransientSession, RetakesTheResetsOfAnIntegral) {
    // A sawtooth that resets itself about every eighth step, and later as well.
    // A host's tick shortens the step in which the reset is searched for, so
    // the points are those of the whole run only within a thousandth of a step.
    constexpr Real rate = 12.3e6, late = 33.3e-9;
    parser::NetlistParser parser;
    for (const char* method : {"trap", "gear", "gear3", "tr_bdf2", "be"}) {
        SCOPED_TRACE(method);
        TransientSession session(parser.parse_string(
            std::string("resets\nB1 saw 0 V=idt(12.3meg,0,V(saw)-0.5)\nR1 saw 0 1k\n"
                        "B2 c 0 V=delay(V(saw),33.3n)\nR2 c 0 1k\n.options method=") + method +
            "\n.tran 10n 1.5u\n.end\n"));
        std::mt19937 random(3741);
        std::size_t falls = 0;
        while (session.point().time < session.stop_time()) {
            const Real start = session.point().time;
            const Real limit = std::min(session.stop_time(), start + 1e-9 * static_cast<Real>(1 + random() % 60));
            std::vector<TimePoint> first, second;
            for (auto* points : {&first, &second}) {
                points->push_back(session.point());
                while (session.point().time < limit) {
                    ASSERT_EQ(session.advance(limit), ConvergenceStatus::SUCCESS);
                    points->push_back(session.point());
                }
                if (points == &first) session.rollback();
            }
            session.commit();
            ASSERT_EQ(first.size(), second.size());
            for (std::size_t i = 0; i < first.size(); ++i) {
                ASSERT_NO_FATAL_FAILURE(same_point(first[i], second[i]));
                const Real t = first[i].time;
                const auto off = [](Real value, Real periods) {
                    return std::abs(value - periods - std::round(value - periods));
                };
                EXPECT_LT(off(first[i].node_voltages[0], rate * t), 2e-3) << t;
                EXPECT_LT(off(first[i].node_voltages[1], rate * std::max(t - late, 0.0)), 2e-3) << t;
                if (i > 0 && first[i].node_voltages[0] < first[i - 1].node_voltages[0] - 0.5) ++falls;
            }
        }
        EXPECT_EQ(falls, 18U);
    }
}

TEST(TransientSession, RetakesNonlinearChargeAcrossIntegrationMethods) {
    const std::string deck =
        "junctions\n.subckt load a b\nD1 a b junction\nC1 b 0 2n\n.ends\n"
        ".model junction D(IS=1e-12 CJO=10p TT=2n)\n.temp 65\n"
        "V1 in 0 PWL(0 0 1u 1 3u .1 5u 1)\nR1 in a 100\nX1 a out load\nR2 out 0 1k\n";
    for (const char* method : {"be", "trap", "bdf2", "bdf3", "tr_bdf2"}) {
        SCOPED_TRACE(method);
        check_deck(deck + ".options method=" + method + "\n.tran 25n 6u\n.end\n");
    }
}

class SessionDeck : public testing::TestWithParam<const char*> {};
TEST_P(SessionDeck, PiecesAndRetakenPiecesMatchTheWholeWaveform) {
    const std::string path = std::string(KIRIMASPICE_SOURCE_DIR) + "/" + GetParam();
    parser::NetlistParser parser;
    const auto reference = solve_once(parser.parse_file(path));
    TransientSession session(parser.parse_file(path));
    exercise_pieces(session, reference);
}
INSTANTIATE_TEST_SUITE_P(TransientNetlists, SessionDeck, testing::Values(
    "examples/rc_step.sp", "examples/rc_discharge.sp", "tests/netlists/repl_rc.sp",
    "tests/validation/circuits/rc_transient.cir", "tests/validation/circuits/rl_transient.cir",
    "tests/validation/circuits/rlc_transient.cir", "tests/validation/test_bdf_rl.sp",
    "tests/validation/test_bdf_rc.sp", "validation/rlc_resonance.cir",
    "validation/rlc_resonance_bdf2.cir", "validation/rlc_resonance_bdf3.cir",
    "validation/rlc_resonance_R5_bdf2.cir", "validation/rlc_resonance_R5_bdf3.cir",
    "validation/rlc_resonance_R20_bdf2.cir", "validation/rlc_resonance_R20_bdf3.cir",
    "validation/bsim4_inv_chain.cir"));


TEST(TransientSession, IndependentSessionsCanInterleaveAndRollbackAtDifferentTimes) {
    parser::NetlistParser parser;
    const auto a = rc + ".tran 100u 1m uic\n.end\n";
    const auto b = "RL\nV1 in 0 SIN(0 2 1500)\nR1 in out 1k\nL1 out 0 10m\n.tran 50u 1m uic\n.end\n";
    const auto whole_a = solve_once(parser.parse_string(a)), whole_b = solve_once(parser.parse_string(b));
    ASSERT_EQ(whole_a.status, ConvergenceStatus::SUCCESS);
    ASSERT_EQ(whole_b.status, ConvergenceStatus::SUCCESS);
    TransientSession one(parser.parse_string(a)), two(parser.parse_string(b));
    for (std::size_t i = 1; i < whole_b.timepoints.size(); ++i) {
        ASSERT_EQ(two.advance(two.stop_time()), ConvergenceStatus::SUCCESS);
        if (i < whole_a.timepoints.size()) {
            ASSERT_EQ(one.advance(one.stop_time()), ConvergenceStatus::SUCCESS);
            ASSERT_NO_FATAL_FAILURE(same_point(one.point(), whole_a.timepoints[i]));
            one.commit();
        }
        two.rollback();
        ASSERT_NO_FATAL_FAILURE(same_point(two.point(), whole_b.timepoints[i - 1]));
        ASSERT_EQ(two.advance(two.stop_time()), ConvergenceStatus::SUCCESS);
        ASSERT_NO_FATAL_FAILURE(same_point(two.point(), whole_b.timepoints[i]));
        two.commit();
    }
}

TEST(TransientSession, OffGridEventRetakesAShorterPieceAndReturnsToTheGrid) {
    parser::NetlistParser parser;
    const auto deck = rc + ".tran 100u 1m uic\n.end\n";
    auto event_deck = parser.parse_string(deck);
    const Real event = 125e-6;
    event_deck.config.transient.start_time = event; // independent one-shot boundary
    const auto expected = solve_once(std::move(event_deck));
    TransientSession session(parser.parse_string(deck));
    ASSERT_EQ(session.advance(session.stop_time()), ConvergenceStatus::SUCCESS);
    session.commit();
    ASSERT_EQ(session.advance(session.stop_time()), ConvergenceStatus::SUCCESS);
    session.rollback();
    ASSERT_EQ(session.advance(event), ConvergenceStatus::SUCCESS);
    ASSERT_EQ(session.point().time, event);
    exercise_pieces(session, expected);
}

TEST(TransientSession, RollbackRecoversAfterExceedingTheStepLimit) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string(rc + ".tran 100u 1m uic\n.end\n");
    parsed.config.transient.max_timesteps = 2;
    TransientSession session(std::move(parsed));
    ASSERT_EQ(session.advance(1e-3), ConvergenceStatus::SUCCESS);
    session.commit();
    const TimePoint committed = session.point();
    ASSERT_EQ(session.advance(1e-3), ConvergenceStatus::SUCCESS);
    ASSERT_EQ(session.advance(1e-3), ConvergenceStatus::MAX_ITERATIONS);
    EXPECT_THROW(session.commit(), std::logic_error);
    session.rollback();
    same_point(session.point(), committed);
    const Real limit = 1.5e-4;
    ASSERT_EQ(session.advance(limit), ConvergenceStatus::SUCCESS);
    EXPECT_EQ(session.point().time, limit);
    EXPECT_THROW(session.advance(-1), std::invalid_argument);
    EXPECT_THROW(session.advance(std::numeric_limits<Real>::quiet_NaN()), std::invalid_argument);
    ASSERT_EQ(session.advance(limit), ConvergenceStatus::SUCCESS);
    session.commit();
    session.rollback();
    EXPECT_EQ(session.point().time, limit);
}

#ifdef KIRIMASPICE_TEST_OSDI_REACTIVE
TEST(TransientSession, OsdiReplaysChargeHistoryAcrossMultipleAcceptedPoints) {
    parser::NetlistParser parser;
    parser.open_trusted_osdi(KIRIMASPICE_TEST_OSDI_REACTIVE);
    const std::string waveform = "external capacitor\nV1 in 0 PWL(0 .3 .2m 0 .4m 1 1m 0 3m 1)\nR1 in out 1k\n";
    const auto external = waveform + "N1 out 0 k_capacitor c=1u\n";
    for (const std::string method : {"be", "trap", "gear2", "gear3", "ndf2", "tr_bdf2"}) {
        SCOPED_TRACE(method);
        const auto options = ".options method=" + method;
        const auto deck = external + options + " adaptive_step=0\n.tran 13u 5m\n.end\n";
        const auto reference = solve_once(parser.parse_string(deck));
        TransientSession session(parser.parse_string(deck));
        ASSERT_NO_FATAL_FAILURE(exercise_pieces(session, reference));

        // In a one-shot adaptive solve the same waveform forces actual retries.
        const auto adaptive = options + " adaptive_step=1 reltol=1e-4\n.tran 100u 5m\n.end\n";
        const auto result = solve_once(parser.parse_string(external + adaptive));
        parser::NetlistParser builtin;
        const auto control = solve_once(builtin.parse_string(waveform + "C1 out 0 1u\n" + adaptive));
        ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
        ASSERT_EQ(control.status, ConvergenceStatus::SUCCESS);
        EXPECT_GT(result.stats.timestep_rejects, 0u);
        EXPECT_EQ(result.stats.timestep_rejects, control.stats.timestep_rejects);
    }
}

TEST(TransientSession, OsdiSessionsKeepIndependentChargeAndDigitalCrossings) {
    using devices::Logic;
    const DigitalDrive low{"D", Logic::zero};
    const auto make_session = [&](const std::string& capacitor) {
        parser::NetlistParser parser;
        parser.open_trusted_osdi(KIRIMASPICE_TEST_OSDI_REACTIVE);
        auto parsed = parser.parse_string(
            "digital input and charge\nA1 [D] [src] dac\nA2 [out] [edge] adc\nR1 src out 1k\n"
            "N1 out 0 k_capacitor c=" + capacitor + "\n.model dac dac_bridge(t_rise=.1u)\n"
            ".model adc adc_bridge(in_low=.5 in_high=.2 cross_tol=100p rise_delay=3n)\n"
            ".options method=tr_bdf2 adaptive_step=0\n.tran 5n 2u\n.end\n");
        return TransientSession(std::move(parsed), std::span(&low, 1));
    };
    auto one = make_session("1n");
    auto two = make_session("2n");
    one.drive("D", Logic::one);
    two.drive("D", Logic::one);
    const auto reach = [](TransientSession& s, Real end) {
        while (s.point().time < end) {
            const Real before = s.point().time;
            ASSERT_EQ(s.advance(end), ConvergenceStatus::SUCCESS);
            ASSERT_GT(s.point().time, before);
        }
    };
    ASSERT_NO_FATAL_FAILURE(reach(one, 0.4e-6));
    one.commit();
    ASSERT_NO_FATAL_FAILURE(reach(two, 1e-6));
    two.commit();
    ASSERT_NO_FATAL_FAILURE(reach(one, 1e-6));
    ASSERT_EQ(one.sample(0).value, Logic::one);
    ASSERT_EQ(two.sample(0).value, Logic::zero);
    const auto point = one.point();
    const auto crossing = one.sample(0);
    one.rollback();
    EXPECT_EQ(one.sample(0).value, Logic::zero);
    ASSERT_NO_FATAL_FAILURE(reach(two, two.stop_time()));
    ASSERT_EQ(two.sample(0).value, Logic::one);
    const auto later = two.point();
    EXPECT_GT(two.sample(0).time, crossing.time);
    ASSERT_NO_FATAL_FAILURE(reach(one, 1e-6));
    ASSERT_NO_FATAL_FAILURE(same_point(one.point(), point));
    EXPECT_EQ(one.sample(0).value, crossing.value);
    EXPECT_EQ(one.sample(0).time, crossing.time);
    EXPECT_EQ(one.sample(0).delay, crossing.delay);
    two.rollback();
    EXPECT_EQ(two.sample(0).value, Logic::zero);
    one.commit();
    one.drive("D", Logic::zero);
    ASSERT_NO_FATAL_FAILURE(reach(one, one.stop_time()));
    ASSERT_NO_FATAL_FAILURE(reach(two, two.stop_time()));
    ASSERT_NO_FATAL_FAILURE(same_point(two.point(), later));
}
#endif

} // namespace
