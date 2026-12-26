// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// In a transient a BSIM4 transistor whose voltages have hardly moved takes its
// currents and charges from their tangent at its last evaluation
// (MOSFET_BSIM4::evaluation_point). A current that grows by the factor e in
// the thermal voltage VT is off its tangent by the part (d / VT)^2 / 2 after a
// step d, and the device goes as far as that is 1e-4 RELTOL.

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <vector>

#include "kirimaspice/core/constants.hpp"
#include "kirimaspice/devices/mosfet_bsim4.hpp"

using namespace kirimaspice;

namespace {

using Voltages = std::array<Real, 4>;  // drain, gate, source, bulk
constexpr Real kReltol = 1e-3;
const Real kReach = core::compute_thermal_voltage(300.15) * std::sqrt(2.0 * 1e-4 * kReltol);

struct Stamp {
    std::vector<Real> numbers;  // all of the stamp
    Voltages currents{};        // into the terminals at the voltages of the stamp
};

template<class Device>
std::unique_ptr<Device> transistor(Real reltol = kReltol) {
    devices::BSIM4Params params;
    params.w = 2e-6;
    params.l = 0.18e-6;
    if constexpr (std::is_same_v<Device, devices::MOSFET_BSIM4_P>) params.vth0 = -std::abs(params.vth0);
    auto device = std::make_unique<Device>(1, "M1", 1, 2, 3, 4, params);
    device->set_temperature(300.15);
    device->set_transient_tolerance(reltol);
    return device;
}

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
};
constexpr Real kLongStep = 1.0, kShortStep = 1e-13;  // for the currents alone, and with those of the charges

template<class Device>
void check_reach(Real sign) {
    for (Voltages bias : kBiases) {
        for (Real& v : bias) v *= sign;
        for (const Real step : {kLongStep, kShortStep}) {
            for (const std::size_t terminal : {0u, 1u, 3u}) {
                SCOPED_TRACE(testing::Message() << "bias " << bias[0] << " " << bias[1] << ", step " << step
                                                << ", terminal " << terminal);
                const auto device = transistor<Device>();
                const auto at = stamp(*device, bias, step);
                const auto near = moved(bias, terminal, 0.9 * kReach), far = moved(bias, terminal, 1.1 * kReach);
                const auto exact = stamp(*transistor<Device>(), near, step);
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
                EXPECT_EQ(stamp(*device, far, step).numbers, stamp(*transistor<Device>(), far, step).numbers);
            }
        }
    }
}

}  // namespace

TEST(BSIM4Tangent, HoldsNearTheLastEvaluationOnly) {
    check_reach<devices::MOSFET_BSIM4_N>(1.0);
    check_reach<devices::MOSFET_BSIM4_P>(-1.0);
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
