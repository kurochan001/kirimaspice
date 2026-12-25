// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/devices/random_waveform.hpp
#pragma once

#include "kirimaspice/devices/waveform.hpp"

#include <cstdint>
#include <memory>
#include <vector>

namespace kirimaspice::devices {

/// A waveform of random numbers. It draws them for a whole transient when that
/// begins (for_transient), so its value depends on the time alone: a step that
/// the transient takes again sees the same waveform, and so does every
/// transient with the same seed. ngspice adds the DC value of the source to
/// TRNOISE and TRRANDOM.
class RandomWaveform : public Waveform {
public:
    bool adds_to_dc() const override { return true; }
};

/// Noise for a transient, TRNOISE(NA NT [NALPHA NAMP [RTSAM RTSCAPT RTSEMT]]),
/// the sum of three:
/// - white: a normal number with the standard deviation NA at each multiple of
///   NT, and straight lines between them. Its one-sided density is 2 NA^2 NT
///   well below 1/NT.
/// - 1/f^NALPHA: the same with the sequence of N. J. Kasdin, "Discrete
///   simulation of colored noise and stochastic processes and 1/f^alpha power
///   law noise generation", Proc. IEEE 83 (1995): white numbers w of the
///   standard deviation NAMP go through a filter, x_n = sum h_k w_(n-k) with
///   h_0 = 1 and h_k = h_(k-1) (k - 1 + NALPHA/2)/k. Its density is
///   2 NAMP^2 NT / (2 sin(pi f NT))^NALPHA.
/// - a random telegraph signal: 0 and RTSAM in turn, for times of exponential
///   distributions with the means RTSCAPT and RTSEMT.
/// The noise is 0 at time 0, where the operating point is taken.
class NoiseWaveform : public RandomWaveform {
public:
    struct Parameters {
        Real white = 0.0;     ///< NA [V or A]
        Real step = 0.0;      ///< NT [s]
        Real exponent = 0.0;  ///< NALPHA
        Real flicker = 0.0;   ///< NAMP [V or A]
        Real telegraph = 0.0; ///< RTSAM [V or A]
        Real capture = 0.0;   ///< RTSCAPT [s]
        Real emission = 0.0;  ///< RTSEMT [s]
    };
    explicit NoiseWaveform(const Parameters& parameters) : p_(parameters) {}

    std::shared_ptr<const Waveform> for_transient(Real step, Real stop, std::uint64_t seed) const override;
    Real evaluate(Real time) const override;
    void breakpoints(Real t_stop, std::size_t periods, std::vector<Real>& out) const override;

private:
    Parameters p_;
    std::vector<Real> samples_;   // at the multiples of NT
    std::vector<Real> switches_;  // the times at which the telegraph signal changes
};

/// Random levels for a transient, TRRANDOM(TYPE TS [TD [PARAM1 [PARAM2]]]):
/// PARAM2 up to TD, and then for each time TS another number: uniform within
/// PARAM1 about PARAM2 (TYPE 1), normal with the standard deviation PARAM1 and
/// the mean PARAM2 (2), or PARAM2 plus a number of the exponential distribution
/// (3) or the Poisson distribution (4) with the mean PARAM1
class RandomLevelsWaveform : public RandomWaveform {
public:
    enum class Type { UNIFORM = 1, NORMAL = 2, EXPONENTIAL = 3, POISSON = 4 };

    RandomLevelsWaveform(Type type, Real duration, Real delay, Real first, Real second)
        : type_(type), duration_(duration), delay_(delay), first_(first), second_(second) {}

    std::shared_ptr<const Waveform> for_transient(Real step, Real stop, std::uint64_t seed) const override;
    Real evaluate(Real time) const override;
    void breakpoints(Real t_stop, std::size_t periods, std::vector<Real>& out) const override;

private:
    Type type_;
    Real duration_, delay_, first_, second_;
    std::vector<Real> levels_;
};

}  // namespace kirimaspice::devices
