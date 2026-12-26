// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// In a transient a BSIM3 transistor whose voltages have hardly moved takes all
// its currents and charges, those of the junctions too, from their tangent at
// its last evaluation (MOSFET_BSIM3::evaluation_point). A current that grows by
// the factor e in the voltage v is off its tangent by the part (d / v)^2 / 2
// after a step d, and the device goes as far as that is 1e-4 RELTOL for the
// steepest of its currents (core::TangentReach).

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <vector>

#include "kirimaspice/core/constants.hpp"
#include "kirimaspice/devices/mosfet_bsim3.hpp"

using namespace kirimaspice;
using devices::MOSFET_BSIM3_N;
using devices::MOSFET_BSIM3_P;

namespace {

using Voltages = std::array<Real, 4>;  // drain, gate, source, bulk
constexpr Real kReltol = 1e-3;
constexpr Real kLongStep = 1.0, kShortStep = 1e-13;  // for the currents alone, and with those of the charges

Real reach(Real nj = 1.0) {
    return core::compute_thermal_voltage(300.15) * std::min(nj, 1.0) * std::sqrt(2.0 * 1e-4 * kReltol);
}

struct Card {
    Real capmod = 3, nj = 1.0;
};

template <class Device>
std::unique_ptr<Device> transistor(const Card& card = {}, Real reltol = kReltol) {
    devices::BSIM3Params params;
    params.w = 2e-6;
    params.l = 0.18e-6;
    params.tox = 4e-9;
    params.ad = params.as = 1e-12;
    params.pd = params.ps = 5e-6;
    params.cgso = params.cgdo = 2e-10;
    params.vth0 = std::is_same_v<Device, MOSFET_BSIM3_P> ? -0.42 : 0.42;
    params.capmod = static_cast<decltype(params.capmod)>(card.capmod);
    params.nj = card.nj;
    auto device = std::make_unique<Device>(1, "M1", 1, 2, 3, 4, params);
    device->set_temperature(300.15);
    device->set_transient_tolerance(reltol);
    return device;
}

struct Stamp {
    std::vector<Real> numbers;  // all of the stamp
    Voltages currents{};        // into the terminals at the voltages of the stamp
};

/// @param step 0 for the stamp of a DC analysis
Stamp stamp(const devices::Device& device, const Voltages& v, Real step) {
    const DenseVector x(v.begin(), v.end());
    MNASystem system;
    system.resize(4, 0);
    if (step > 0.0) {
        device.stamp_transient(system, x, step, IntegrationMethod::BACKWARD_EULER);
    } else {
        device.stamp_dc_nonlinear(system, x);
    }
    Stamp result{system.G.values, {}};
    result.numbers.insert(result.numbers.end(), system.b.begin(), system.b.end());
    for (std::size_t k = 0; k < system.G.values.size(); ++k) {
        result.currents[system.G.rows[k]] += system.G.values[k] * x[system.G.cols[k]];
    }
    for (std::size_t i = 0; i < 4; ++i) result.currents[i] -= system.b[i];
    return result;
}

Voltages moved(Voltages v, std::size_t terminal, Real by) {
    v[terminal] += by;
    return v;
}

const Voltages kBiases[] = {
    {1.2, 0.2, 0.0, 0.0},    // below threshold
    {1.2, 0.9, 0.0, -0.1},   // saturated
    {0.05, 1.2, 0.0, 0.0},   // a resistor
    {-0.3, 0.8, 0.0, -0.4},  // drain and source exchanged
    {0.1, 0.2, 0.0, 0.75},   // junctions that conduct more than the channel
};

template <class Device>
void check_reach(Real sign, const Card& card) {
    const Real step_of_voltage = reach(card.nj);
    for (Voltages bias : kBiases) {
        for (Real& v : bias) v *= sign;
        for (const Real step : {kLongStep, kShortStep}) {
            for (const std::size_t terminal : {0u, 1u, 3u}) {
                SCOPED_TRACE(testing::Message() << "CAPMOD " << card.capmod << ", NJ " << card.nj << ", bias " << bias[0]
                                                << " " << bias[1] << ", step " << step << ", terminal " << terminal);
                const auto device = transistor<Device>(card);
                const auto at = stamp(*device, bias, step);
                const auto near = moved(bias, terminal, 0.9 * step_of_voltage);
                const auto far = moved(bias, terminal, 1.1 * step_of_voltage);
                const auto exact = stamp(*transistor<Device>(card), near, step);
                const auto tangent = stamp(*device, near, step);
                EXPECT_NE(tangent.numbers, exact.numbers);
                Real scale = 0.0, move = 0.0;
                for (std::size_t i = 0; i < 4; ++i) {
                    scale = std::max(scale, std::abs(exact.currents[i]));
                    move = std::max(move, std::abs(exact.currents[i] - at.currents[i]));
                }
                // Of the change itself, which the tangent has to follow, as
                // much as of the whole: near Vds = 0 the current is small
                for (std::size_t i = 0; i < 4; ++i) {
                    EXPECT_NEAR(tangent.currents[i], exact.currents[i], 1e-4 * kReltol * scale + 1e-3 * move) << i;
                }
                EXPECT_EQ(stamp(*device, far, step).numbers, stamp(*transistor<Device>(card), far, step).numbers);
            }
        }
    }
}

}  // namespace

TEST(BSIM3Tangent, HoldsNearTheLastEvaluationOnly) {
    for (const Real capmod : {0.0, 1.0, 2.0, 3.0}) {
        check_reach<MOSFET_BSIM3_N>(1.0, {.capmod = capmod});
        check_reach<MOSFET_BSIM3_P>(-1.0, {.capmod = capmod});
    }
}

// NJ below 1 makes the junctions steeper than the channel can be, and the
// tangent reaches less far; NJ above 1 changes nothing for the channel
TEST(BSIM3Tangent, ReachesAsFarAsTheSteepestCurrentAllows) {
    for (const Real nj : {0.5, 2.0}) check_reach<MOSFET_BSIM3_N>(1.0, {.nj = nj});
}

// The device keeps the currents of its junctions while its voltages stay: each
// stamp has the numbers of a new device
TEST(BSIM3Tangent, KeepsTheCurrentsOfTheJunctionsUnchanged) {
    const auto device = transistor<MOSFET_BSIM3_N>({}, 0.0);
    device->set_voltage_limiting(false);
    const Voltages bias{0.1, 0.2, 0.0, 0.6};
    // The gate, then each junction alone, then both
    const Voltages walk[] = {bias, bias, moved(bias, 1, 0.3), moved(bias, 2, -0.1), bias, moved(bias, 0, 0.2),
                             moved(bias, 3, 0.05), bias};
    for (const Real step : {0.0, kLongStep, kShortStep}) {
        for (const Voltages& v : walk) {
            EXPECT_EQ(stamp(*device, v, step).numbers, stamp(*transistor<MOSFET_BSIM3_N>({}, 0.0), v, step).numbers);
        }
    }
    ASSERT_TRUE(device->set_parameter("NJ", 1.5));
    const auto warm = transistor<MOSFET_BSIM3_N>({.nj = 1.5}, 0.0);
    EXPECT_EQ(stamp(*device, bias, 0.0).numbers, stamp(*warm, bias, 0.0).numbers);
    device->set_temperature(350.0);
    warm->set_temperature(350.0);
    EXPECT_EQ(stamp(*device, bias, 0.0).numbers, stamp(*warm, bias, 0.0).numbers);
}

// Small steps in one direction: the distance counts from the evaluation, not
// from the stamp before
TEST(BSIM3Tangent, DoesNotDriftAway) {
    const auto device = transistor<MOSFET_BSIM3_N>();
    const Voltages bias{1.2, 0.2, 0.0, 0.0};
    stamp(*device, bias, kLongStep);
    for (int i = 1; i <= 100; ++i) {
        const auto v = moved(bias, 1, 0.3 * i * reach());
        const Real exact = stamp(*transistor<MOSFET_BSIM3_N>(), v, kLongStep).currents[0];
        EXPECT_NEAR(stamp(*device, v, kLongStep).currents[0], exact, 1e-4 * kReltol * std::abs(exact)) << i;
    }
}

// Not in a DC analysis, nor in a device to which no tolerance was given
TEST(BSIM3Tangent, IsForTransientsOnly) {
    const Voltages bias{1.2, 0.9, 0.0, -0.1}, near = moved(bias, 1, 0.5 * reach());
    const auto exact = [&](Real step) { return stamp(*transistor<MOSFET_BSIM3_N>(), near, step).numbers; };
    const auto device = transistor<MOSFET_BSIM3_N>();
    stamp(*device, bias, kLongStep);
    EXPECT_EQ(stamp(*device, near, 0.0).numbers, exact(0.0));
    const auto without = transistor<MOSFET_BSIM3_N>({}, 0.0);
    stamp(*without, bias, kLongStep);
    EXPECT_EQ(stamp(*without, near, kLongStep).numbers, exact(kLongStep));
}

// The place of the evaluation belongs to the state of the device: a step taken
// again after it went elsewhere gives the same numbers, to the last digit. A
// new run, a new temperature and a new parameter forget it.
TEST(BSIM3Tangent, GoesWithTheStateOfTheDevice) {
    const Voltages bias{1.2, 0.9, 0.0, -0.1}, near = moved(bias, 1, 0.5 * reach()), elsewhere{0.4, 0.7, 0.0, 0.0};
    for (const bool checkpoint : {false, true}) {
        const auto device = transistor<MOSFET_BSIM3_N>();
        stamp(*device, bias, kShortStep);
        device->save_state();
        const auto restore = device->checkpoint();
        const auto first = stamp(*device, near, kShortStep).numbers;
        stamp(*device, elsewhere, kShortStep);
        checkpoint ? restore() : device->restore_state();
        EXPECT_EQ(stamp(*device, near, kShortStep).numbers, first);

        const auto exact = stamp(*transistor<MOSFET_BSIM3_N>(), near, kShortStep).numbers;
        EXPECT_NE(first, exact);
        device->reset_state();
        EXPECT_EQ(stamp(*device, near, kShortStep).numbers, exact);
        stamp(*device, bias, kShortStep);
        device->set_temperature(300.15);
        EXPECT_EQ(stamp(*device, near, kShortStep).numbers, exact);
        stamp(*device, bias, kShortStep);
        ASSERT_TRUE(device->set_parameter("W", 2e-6));
        EXPECT_EQ(stamp(*device, near, kShortStep).numbers, exact);
    }
}
