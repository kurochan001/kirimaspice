// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// In a transient a BSIM4 transistor whose voltages have hardly moved takes its
// currents and charges, those of the junctions and the overlaps too, from their
// tangent at its last evaluation (MOSFET_BSIM4::evaluation_point). A current
// that grows by the factor e in the voltage v is off its tangent by the part
// (d / v)^2 / 2 after a step d, and the device goes as far as that is
// 1e-4 RELTOL for the steepest of its currents (core::TangentReach).

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "kirimaspice/core/constants.hpp"
#include "kirimaspice/devices/mosfet_bsim4.hpp"

using namespace kirimaspice;

namespace {

using Voltages = std::array<Real, 4>;  // drain, gate, source, bulk
constexpr Real kReltol = 1e-3;
const Real kReach = core::compute_thermal_voltage(300.15) * std::sqrt(2.0 * 1e-4 * kReltol);

struct Stamp {
    std::vector<Real> numbers;   // all of the stamp
    std::vector<Real> currents;  // into the terminals at the voltages of the stamp
};

struct Card {
    void (*set)(devices::BSIM4Params&) = [](devices::BSIM4Params&) {};
    bool junctions = false;        // areas and perimeters of the diffusions
    bool inner_terminals = false;  // the gate electrode and the bodies of the junctions, nodes 5 to 7
};

template<class Device>
std::unique_ptr<Device> transistor(Real reltol = kReltol, const Card& card = {}) {
    devices::BSIM4Params params;
    params.w = 2e-6;
    params.l = 0.18e-6;
    if constexpr (std::is_same_v<Device, devices::MOSFET_BSIM4_P>) params.vth0 = -std::abs(params.vth0);
    if (card.junctions) {
        params.as = params.ad = 1e-12;
        params.ps = params.pd = 5e-6;
    }
    card.set(params);
    std::optional<NodeId> electrode;
    std::optional<typename Device::JunctionBodies> bodies;
    if (card.inner_terminals) {
        electrode = 5;
        bodies = {.drain = 6, .source = 7};
    }
    auto device = std::make_unique<Device>(1, "M1", 1, 2, 3, 4, params, electrode, bodies);
    device->set_temperature(300.15);
    device->set_transient_tolerance(reltol);
    return device;
}

/// @param step 0 for the stamp of a DC analysis
Stamp stamp(const devices::Device& device, std::span<const Real> v, Real step) {
    const DenseVector x(v.begin(), v.end());
    MNASystem system;
    system.resize(v.size(), 0);
    if (step > 0.0) {
        device.stamp_transient(system, x, step, IntegrationMethod::BACKWARD_EULER);
    } else {
        device.stamp_dc_nonlinear(system, x);
    }
    Stamp result{system.G.values, std::vector<Real>(v.size())};
    result.numbers.insert(result.numbers.end(), system.b.begin(), system.b.end());
    for (std::size_t k = 0; k < system.G.values.size(); ++k) {
        result.currents[system.G.rows[k]] += system.G.values[k] * x[system.G.cols[k]];
    }
    for (std::size_t i = 0; i < v.size(); ++i) result.currents[i] -= system.b[i];
    return result;
}

template<std::size_t N>
std::array<Real, N> moved(std::array<Real, N> v, std::size_t terminal, Real by) {
    v[terminal] += by;
    return v;
}

const Voltages kBiases[] = {
    {1.2, 0.2, 0.0, 0.0},    // below threshold
    {1.2, 0.9, 0.0, -0.1},   // saturated
    {0.05, 1.2, 0.0, 0.0},   // a resistor
    {-0.3, 0.8, 0.0, -0.4},  // drain and source exchanged
};
constexpr Real kLongStep = 1.0, kShortStep = 1e-13;  // for the currents alone, and with those of the charges

/// One terminal moves from the bias, by 0.9 and by 1.1 times the reach
template<class Device, std::size_t N>
void check_reach_of(std::size_t terminal, const std::array<Real, N>& bias, Real step, const Card& card, Real reach) {
    SCOPED_TRACE(testing::Message() << "bias " << bias[0] << " " << bias[1] << " " << bias[3] << ", step " << step
                                    << ", terminal " << terminal);
    const auto device = transistor<Device>(kReltol, card);
    const auto at = stamp(*device, bias, step);
    const auto near = moved(bias, terminal, 0.9 * reach), far = moved(bias, terminal, 1.1 * reach);
    const auto exact = stamp(*transistor<Device>(kReltol, card), near, step);
    const auto tangent = stamp(*device, near, step);
    EXPECT_NE(tangent.numbers, exact.numbers);
    Real scale = 0.0, move = 0.0;
    for (std::size_t i = 0; i < N; ++i) {
        scale = std::max(scale, std::abs(exact.currents[i]));
        move = std::max(move, std::abs(exact.currents[i] - at.currents[i]));
    }
    // Of the change itself, which the tangent has to follow, as
    // much as of the whole: near Vds = 0 the current is small
    for (std::size_t i = 0; i < N; ++i) {
        EXPECT_NEAR(tangent.currents[i], exact.currents[i], 1e-4 * kReltol * scale + 1e-3 * move) << i;
    }
    EXPECT_EQ(stamp(*device, far, step).numbers, stamp(*transistor<Device>(kReltol, card), far, step).numbers);
}

template<class Device>
void check_reach(Real sign) {
    for (Voltages bias : kBiases) {
        for (Real& v : bias) v *= sign;
        for (const Real step : {kLongStep, kShortStep}) {
            for (const std::size_t terminal : {0u, 1u, 3u}) {
                check_reach_of<Device>(terminal, bias, step, {}, kReach);
            }
        }
    }
}

}  // namespace

TEST(BSIM4Tangent, HoldsNearTheLastEvaluationOnly) {
    check_reach<devices::MOSFET_BSIM4_N>(1.0);
    check_reach<devices::MOSFET_BSIM4_P>(-1.0);
}

// Biases at which a junction conducts more than the channel. An emission
// coefficient below 1, of either junction or of its tunnelling in reverse,
// makes its current steeper than the channel can be, and the tangent reaches
// less far; one above 1 changes nothing for the channel.
TEST(BSIM4Tangent, ReachesAsFarAsTheSteepestJunctionAllows) {
    struct Case {
        const char* name;
        Voltages bias;
        Real part;  // of the reach of the channel
        void (*set)(devices::BSIM4Params&);
    };
    const Case cases[] = {
        {"NJS = NJD = 1", {0.1, 0.2, 0.0, 0.75}, 1.0, [](devices::BSIM4Params&) {}},
        {"NJS = 0.5", {0.1, 0.2, 0.0, 0.4}, 0.5, [](devices::BSIM4Params& p) { p.njs = 0.5; }},
        {"NJD = 0.5", {0.1, 0.2, 0.0, 0.4}, 0.5, [](devices::BSIM4Params& p) { p.njd = 0.5; }},
        {"NJS = NJD = 2", {0.1, 0.2, 0.0, 1.2}, 1.0, [](devices::BSIM4Params& p) { p.njs = p.njd = 2.0; }},
        {"NJTSD = 0.8", {0.3, 0.0, 0.0, 0.0}, 0.8,
         [](devices::BSIM4Params& p) {
             p.jtsd = 1e-3;
             p.njtsd = 0.8;
         }},
    };
    for (const auto& [name, positive, part, set] : cases) {
        SCOPED_TRACE(name);
        const Card card{.set = set, .junctions = true};
        for (const Real step : {kLongStep, kShortStep}) {
            for (const std::size_t terminal : {0u, 1u, 3u}) {
                check_reach_of<devices::MOSFET_BSIM4_N>(terminal, positive, step, card, part * kReach);
                Voltages negative = positive;
                for (Real& v : negative) v = -v;
                check_reach_of<devices::MOSFET_BSIM4_P>(terminal, negative, step, card, part * kReach);
            }
        }
        const auto currents = stamp(*transistor<devices::MOSFET_BSIM4_N>(kReltol, card), positive, kLongStep).currents;
        EXPECT_GT(std::abs(currents[3]), 0.5 * std::max(std::abs(currents[0]), std::abs(currents[2])));
    }
}

// The gate electrode of RGATEMOD = 3 has the overlaps, and the substrate beside
// the diffusions the junctions of RBODYMOD = 1: a move of one of them alone
// counts as one of the other terminals does
TEST(BSIM4Tangent, CountsTheInnerTerminals) {
    const auto set = [](devices::BSIM4Params& p) {
        p.rgatemod = 3;
        p.cgsl = p.cgdl = 2e-10;  // overlaps that change with the voltage
    };
    const Card card{.set = set, .junctions = true, .inner_terminals = true};
    // Drain, gate, source, bulk, gate electrode, bodies at the drain and at the source
    const std::array<Real, 7> bias{0.1, 0.5, 0.0, 0.6, 0.55, 0.62, 0.61};
    for (std::size_t terminal = 0; terminal < bias.size(); ++terminal) {
        if (terminal != 2) check_reach_of<devices::MOSFET_BSIM4_N>(terminal, bias, kShortStep, card, kReach);
    }
}

// The device keeps the currents of its junctions while their voltages stay,
// whatever the channel does: each stamp has the numbers of a new device
TEST(BSIM4Tangent, KeepsTheCurrentsOfTheJunctionsUnchanged) {
    const auto make = [] { return transistor<devices::MOSFET_BSIM4_N>(0.0, {.junctions = true}); };
    const auto device = make();
    device->set_voltage_limiting(false);
    const Voltages bias{0.1, 0.2, 0.0, 0.6};
    // The gate, then each junction alone, then both
    const Voltages walk[] = {bias, bias, moved(bias, 1, 0.3), moved(bias, 2, -0.1), bias, moved(bias, 0, 0.2),
                             moved(bias, 3, 0.05), bias};
    for (const Real step : {0.0, kLongStep, kShortStep}) {
        for (const Voltages& v : walk) EXPECT_EQ(stamp(*device, v, step).numbers, stamp(*make(), v, step).numbers);
    }
    device->set_temperature(350.0);
    const auto warm = make();
    warm->set_temperature(350.0);
    EXPECT_EQ(stamp(*device, bias, 0.0).numbers, stamp(*warm, bias, 0.0).numbers);
}

// While the step of the channel is limited, the junctions are at the voltages
// themselves, and no tangent is taken from there
TEST(BSIM4Tangent, HasTheJunctionsAtTheVoltagesOfALimitedStep) {
    const auto make = [] { return transistor<devices::MOSFET_BSIM4_N>(kReltol, {.junctions = true}); };
    const auto device = make();
    stamp(*device, Voltages{1.0, 0.2, 0.0, -2.4}, kLongStep);
    const Voltages v{-3.0, -2.4, 0.0, -2.4};  // the channel steps to VDS = -0.5 V, the drain junction has 0.6 V forward
    const Real limited = stamp(*device, v, kLongStep).currents[3];
    ASSERT_TRUE(device->limited_in_last_stamp());
    const auto exact = stamp(*make(), v, kLongStep);
    EXPECT_GT(exact.currents[3], 1e-9);
    EXPECT_NEAR(limited, exact.currents[3], 1e-12 * std::abs(exact.currents[0]));
    for (int i = 0; i < 10 && device->limited_in_last_stamp(); ++i) stamp(*device, v, kLongStep);
    ASSERT_FALSE(device->limited_in_last_stamp());
    EXPECT_EQ(stamp(*device, v, kLongStep).numbers, exact.numbers);
}

// Small steps in one direction: the distance counts from the evaluation, not
// from the stamp before
TEST(BSIM4Tangent, DoesNotDriftAway) {
    const auto device = transistor<devices::MOSFET_BSIM4_N>();
    const Voltages bias{1.2, 0.2, 0.0, 0.0};
    stamp(*device, bias, kLongStep);
    for (int i = 1; i <= 100; ++i) {
        const auto v = moved(bias, 1, 0.3 * i * kReach);
        const Real exact = stamp(*transistor<devices::MOSFET_BSIM4_N>(), v, kLongStep).currents[0];
        EXPECT_NEAR(stamp(*device, v, kLongStep).currents[0], exact, 1e-4 * kReltol * std::abs(exact)) << i;
    }
}

// The voltages of the terminals against the source count, not those to ground
TEST(BSIM4Tangent, FollowsTheSource) {
    const auto device = transistor<devices::MOSFET_BSIM4_N>();
    const Voltages bias{1.2, 0.9, 0.0, -0.1};
    for (const Real step : {kLongStep, kShortStep}) {
        const auto at = stamp(*device, bias, step);
        Voltages up = bias;
        for (Real& v : up) v += 2.0;
        up[1] += 0.5 * kReach;
        const auto exact = stamp(*transistor<devices::MOSFET_BSIM4_N>(), up, step);
        const auto tangent = stamp(*device, up, step);
        EXPECT_NE(tangent.numbers, exact.numbers);
        for (std::size_t i = 0; i < 4; ++i) {
            EXPECT_NEAR(tangent.currents[i], exact.currents[i], 1e-7 * std::abs(at.currents[0])) << i;
        }
    }
}

// Not in a DC analysis, nor in a device to which no tolerance was given
TEST(BSIM4Tangent, IsForTransientsOnly) {
    const Voltages bias{1.2, 0.9, 0.0, -0.1}, near = moved(bias, 1, 0.5 * kReach);
    const auto exact = [&](Real step) { return stamp(*transistor<devices::MOSFET_BSIM4_N>(), near, step).numbers; };
    const auto device = transistor<devices::MOSFET_BSIM4_N>();
    stamp(*device, bias, kLongStep);
    EXPECT_EQ(stamp(*device, near, 0.0).numbers, exact(0.0));
    const auto without = transistor<devices::MOSFET_BSIM4_N>(0.0);
    stamp(*without, bias, kLongStep);
    EXPECT_EQ(stamp(*without, near, kLongStep).numbers, exact(kLongStep));
}

// The place of the evaluation belongs to the state of the device: a step taken
// again after it went elsewhere gives the same numbers, to the last digit. A
// new run and a new temperature forget it.
TEST(BSIM4Tangent, GoesWithTheStateOfTheDevice) {
    const Voltages bias{1.2, 0.9, 0.0, -0.1}, near = moved(bias, 1, 0.5 * kReach), elsewhere{0.4, 0.7, 0.0, 0.0};
    for (const bool checkpoint : {false, true}) {
        const auto device = transistor<devices::MOSFET_BSIM4_N>();
        stamp(*device, bias, kShortStep);
        device->save_state();
        const auto restore = device->checkpoint();
        const auto first = stamp(*device, near, kShortStep).numbers;
        stamp(*device, elsewhere, kShortStep);
        checkpoint ? restore() : device->restore_state();
        EXPECT_EQ(stamp(*device, near, kShortStep).numbers, first);

        const auto exact = stamp(*transistor<devices::MOSFET_BSIM4_N>(), near, kShortStep).numbers;
        EXPECT_NE(first, exact);
        device->reset_state();
        EXPECT_EQ(stamp(*device, near, kShortStep).numbers, exact);
        stamp(*device, bias, kShortStep);
        device->set_temperature(300.15);
        EXPECT_EQ(stamp(*device, near, kShortStep).numbers, exact);
    }
}
