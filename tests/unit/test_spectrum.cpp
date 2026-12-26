// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The even times, the windows and the Fourier transform of the commands
// linearize and fft (src/solvers/spectrum.cpp). The transform is compared with its sum, and
// the windows with those of ngspice-47 (run 2026-12-27).

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <complex>
#include <map>
#include <numbers>
#include <stdexcept>
#include <string>
#include <vector>

#include "kirimaspice/solvers/spectrum.hpp"

using namespace kirimaspice;
using solvers::EvenTimes;
using solvers::SpectrumWindow;

namespace {

constexpr Real kPi = std::numbers::pi;

std::vector<Complex> summed(const std::vector<Complex>& x) {
    std::vector<Complex> all;
    for (std::size_t m = 0; m < x.size(); ++m) {
        Complex sum;
        for (std::size_t k = 0; k < x.size(); ++k) {
            sum += x[k] * std::polar(1.0, -2.0 * kPi * static_cast<Real>(k * m % x.size()) / static_cast<Real>(x.size()));
        }
        all.push_back(sum);
    }
    return all;
}

}  // namespace

TEST(Spectrum, TheTransformIsItsSum) {
    for (const std::size_t n : {1, 2, 3, 4, 5, 7, 8, 12, 64, 97, 100, 257, 401}) {
        std::vector<Complex> x;
        for (std::size_t k = 0; k < n; ++k) x.emplace_back(std::sin(1.3 * static_cast<Real>(k * k)), std::cos(0.7 * static_cast<Real>(k)));
        const auto found = solvers::discrete_fourier_transform(x), exact = summed(x);
        ASSERT_EQ(found.size(), n);
        for (std::size_t m = 0; m < n; ++m) EXPECT_LT(std::abs(found[m] - exact[m]), 1e-11) << n << " points, line " << m;
    }
    EXPECT_TRUE(solvers::discrete_fourier_transform({}).empty());
}

// 0.5 + 2 cos(2 pi 3 k / n + 0.4), and at half the rate of an even number of points
// 0.25 (-1)^k
TEST(Spectrum, AmplitudesAndPhases) {
    for (const std::size_t n : {20, 21}) {
        std::vector<Complex> x;
        for (std::size_t k = 0; k < n; ++k) {
            const Real angle = 2.0 * kPi * 3.0 * static_cast<Real>(k) / static_cast<Real>(n) + 0.4;
            x.emplace_back(0.5 + 2.0 * std::cos(angle) + (n % 2 ? 0.0 : k % 2 ? -0.25 : 0.25));
        }
        const auto lines = solvers::amplitude_spectrum(x, std::vector<Real>(n, 1.0));
        ASSERT_EQ(lines.size(), 11u);
        for (std::size_t m = 0; m < lines.size(); ++m) {
            const Complex exact = m == 0 ? Complex(0.5) : m == 3 ? std::polar(2.0, 0.4) : m == 10 && n == 20 ? Complex(0.25) : Complex();
            EXPECT_LT(std::abs(lines[m] - exact), 1e-13) << n << " points, line " << m;
        }
        const auto frequencies = solvers::spectrum_frequencies(n, 1e-3);
        ASSERT_EQ(frequencies.size(), lines.size());
        EXPECT_DOUBLE_EQ(frequencies[3], 3.0 / (static_cast<Real>(n) * 1e-3));
    }
}

TEST(Spectrum, WindowsOfNgspice) {
    const std::map<std::string, std::vector<Real>> windows = {
        {"hanning", {0.3765101981412666, 1.222520933956315, 1.900968867902419, 1.900968867902419, 1.222520933956314, 0.3765101981412664, 0.0}},
        {"hamming", {0.4688790576758938, 1.18955486966649, 1.767491998583542, 1.767491998583542, 1.18955486966649, 0.4688790576758936, 0.1481481481481481}},
        {"blackman", {0.2153652960812574, 1.093292756061819, 2.191341947856925, 2.191341947856924, 1.093292756061818, 0.2153652960812573, 0.0}},
        {"blackmanharris", {0.09307797485198936, 0.9277588969994846, 2.479079504455147, 2.479079504455147, 0.9277588969994838,
                            0.09307797485198932, 1.672473867595503e-04}},
        {"bartlet", {0.5714285714285712, 1.142857142857143, 1.714285714285714, 1.714285714285714, 1.142857142857143, 0.5714285714285714, 0.0}},
        {"flattop", {-0.1696424054177401, 0.04525319347985747, 3.622389211937885, 3.622389211937882, 0.04525319347985624, -0.1696424054177398, 0.004}},
        {"gaussian", {0.2246565701727771, 0.6824464022419314, 1.329224088841902, 1.66, 1.329224088841901, 0.682446402241931, 0.2246565701727771}},
        {"none", std::vector<Real>(7, 1.0)}};
    for (const auto& [name, exact] : windows) {
        const auto factors = SpectrumWindow{name}.factors(7);
        ASSERT_EQ(factors.size(), exact.size());
        for (std::size_t k = 0; k < exact.size(); ++k) EXPECT_NEAR(factors[k], exact[k], 1e-14) << name << " " << k;
    }
    // Other names of the same, in either case
    for (const auto& [other, name] : std::map<std::string, std::string>{
             {"Hann", "hanning"}, {"cosine", "hanning"}, {"BARTLETT", "bartlet"}, {"triangle", "bartlet"}, {"rectangular", "none"}}) {
        EXPECT_TRUE(SpectrumWindow::known(other));
        EXPECT_EQ(SpectrumWindow{other}.factors(9), SpectrumWindow{name}.factors(9)) << other;
    }
    // The order narrows the gaussian one: 0.83 n exp(-(n x)^2 / 2), and its mean stays
    for (const auto& [order, near] : std::map<int, Real>{{3, 2.271512651303077}, {5, 3.215575329865485}}) {
        EXPECT_NEAR((SpectrumWindow{"gaussian", order}.factors(8)[3]), near, 1e-12);
    }
    EXPECT_FALSE(SpectrumWindow::known("rect"));
    EXPECT_THROW(SpectrumWindow{"rect"}.factors(7), std::invalid_argument);
}

// With many points a window has the mean 1, so that a sine keeps its amplitude
TEST(Spectrum, WindowsKeepTheAmplitude) {
    for (const std::string name : {"none", "hanning", "hamming", "blackman", "blackmanharris", "bartlet", "flattop", "gaussian"}) {
        const std::size_t n = 4000;
        std::vector<Complex> x;
        for (std::size_t k = 0; k < n; ++k) x.emplace_back(3.0 * std::sin(2.0 * kPi * 50.0 * static_cast<Real>(k) / static_cast<Real>(n)));
        const auto lines = solvers::amplitude_spectrum(x, SpectrumWindow{name}.factors(n));
        // The gaussian one is cut off at 2 sigma: its factor 0.83 n is ngspice's
        EXPECT_NEAR(std::abs(lines[50]), 3.0, name == "gaussian" ? 0.03 : 1e-3) << name;
        EXPECT_NEAR(std::arg(lines[50]), -kPi / 2.0, 1e-2) << name;
    }
}

TEST(Spectrum, EvenTimes) {
    const std::vector<Real> from = {0.0, 1.0, 1.5, 4.0};
    const EvenTimes even(from, 0.0, 4.0, 0.5);
    ASSERT_EQ(even.times().size(), 9u);
    const auto values = even.values(std::vector<Real>{0.0, 10.0, 0.0, 5.0});
    const std::vector<Real> exact = {0.0, 5.0, 10.0, 0.0, 1.0, 2.0, 3.0, 4.0, 5.0};
    for (std::size_t k = 0; k < exact.size(); ++k) {
        EXPECT_DOUBLE_EQ(even.times()[k], 0.5 * static_cast<Real>(k));
        EXPECT_NEAR(values[k], exact[k], 1e-14) << k;
    }
    // A part of them, whose last point does not lie behind the end
    const EvenTimes part(from, 1.0, 3.0, 0.75);
    EXPECT_EQ(part.times(), (std::vector<Real>{1.0, 1.75, 2.5}));
    // 0.3 / 0.1 is below 3 by its rounding
    EXPECT_EQ(EvenTimes({0.0, 0.3}, 0.0, 0.3, 0.1).times().size(), 4u);
    // Every part of a transient
    solvers::TransientResult result;
    result.timepoints = {{0.0, {1.0, 2.0}, {3.0}, {}}, {2.0, {3.0, 0.0}, {3.0}, {}}};
    const auto points = EvenTimes({0.0, 2.0}, 0.0, 2.0, 0.5).values(result).timepoints;
    ASSERT_EQ(points.size(), 5u);
    EXPECT_EQ(points[1].node_voltages, (DenseVector{1.5, 1.5}));
    EXPECT_EQ(points[1].branch_currents, DenseVector{3.0});

    EXPECT_THROW(EvenTimes(from, 0.0, 4.0, 0.0), std::runtime_error);
    EXPECT_THROW(EvenTimes(from, 0.0, 4.0, 5.0), std::runtime_error);
    EXPECT_THROW(EvenTimes(from, 0.0, 5.0, 0.5), std::runtime_error);
    EXPECT_THROW(EvenTimes(from, -1.0, 4.0, 0.5), std::runtime_error);
    EXPECT_THROW(EvenTimes(from, 0.0, 4.0, 1e-12), std::runtime_error);
}

TEST(Spectrum, EvenlySpaced) {
    std::vector<Real> times;
    for (int k = 0; k < 1000; ++k) times.push_back(k * 1e-6);
    EXPECT_TRUE(solvers::evenly_spaced(times));
    times[500] += 1e-11;
    EXPECT_FALSE(solvers::evenly_spaced(times));
    EXPECT_FALSE(solvers::evenly_spaced(std::vector<Real>{1.0}));
    EXPECT_FALSE(solvers::evenly_spaced(std::vector<Real>{1.0, 1.0}));
}
