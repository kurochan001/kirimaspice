// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/solvers/spectrum.hpp
//
// What the commands linearize and fft of a .CONTROL block compute from a
// transient: its values at even times, and their discrete Fourier transform.
#pragma once

#include "kirimaspice/core/types.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"

#include <cstddef>
#include <span>
#include <string>
#include <vector>

namespace kirimaspice::solvers {

/// Even times within a transient, with the points that each of them lies
/// between: a value there is on the straight line from one to the other
class EvenTimes {
public:
    /// first, first + step, ... up to `last`
    /// @param from the times of the transient, which rise
    /// @throws std::runtime_error when the step is not above 0, when there are
    ///         not two times, or when they leave those of the transient
    EvenTimes(const std::vector<Real>& from, Real first, Real last, Real step);

    const std::vector<Real>& times() const { return times_; }

    /// The values there of a waveform with a value at each time of the transient
    template <class T>
    std::vector<T> values(const std::vector<T>& of) const {
        std::vector<T> out;
        out.reserve(places_.size());
        for (const auto& [point, part] : places_) out.push_back(between(of[point], of[point + 1], part));
        return out;
    }

    /// All voltages and currents of the transient there
    TransientResult values(const TransientResult& of) const;

private:
    struct Place {
        std::size_t point;  ///< the last before the time, or the one there
        Real part;          ///< of the way to the next one
    };
    template <class T>
    static T between(const T& a, const T& b, Real part) {
        return part == 0.0 ? a : part == 1.0 ? b : a + part * (b - a);
    }
    std::vector<Real> times_;
    std::vector<Place> places_;
};

/// Whether the times rise by one step, but for a millionth of it, so that
/// their transform needs no values between them
bool evenly_spaced(std::span<const Real> times);

/// The windows of fft. They have the names, the coefficients and the
/// place of those of ngspice-47 (run 2026-12-27): their mean over many points is
/// about 1, so that a sine keeps its amplitude, and the cosine ones end with
/// their 0 at the last point.
struct SpectrumWindow {
    std::string name = "hanning";
    int order = 2;  ///< of gaussian: the higher, the narrower it is

    /// Whether there is a window of this name, in either case
    static bool known(const std::string& name);
    /// The names, for a message
    static std::string names();

    /// The factor of each of `points` points
    /// @throws std::invalid_argument for an unknown name
    std::vector<Real> factors(std::size_t points) const;
};

/// The frequencies of the spectrum of so many points: k / (points x step), from 0 to
/// half the rate of the points
std::vector<Real> spectrum_frequencies(std::size_t points, Real step);

/// The complex amplitude of each of these frequencies in values at even times, each
/// multiplied by its factor of a window: A and p of A cos(2 pi f t + p),
/// with t from the first point on, and the mean at 0 Hz
std::vector<Complex> amplitude_spectrum(std::span<const Complex> values, std::span<const Real> window);

/// The same at any frequencies: over the whole time from the first value to the last
/// one, by trapezoids, so that a sine of whole periods in it has its
/// amplitude there and 0 at the others. The window has that time too, and is
/// for the values without their mean, which stands at 0 Hz alone.
/// @param step from one value to the next
std::vector<Complex> amplitudes_at(std::span<const Real> frequencies, std::span<const Complex> values, Real step,
                                   const SpectrumWindow& window);

/// The one-sided power density at each of spectrum_frequencies(points, step), V^2/Hz
/// for volts: its sum times the distance of the frequencies is the mean square of the
/// values times the window
/// @param amplitudes those of amplitude_spectrum
std::vector<Real> power_density(std::span<const Complex> amplitudes, std::size_t points, Real step);

/// The mean of `count` values around each one, from count / 2 before it on, and of
/// those that are there near the ends
std::vector<Real> smoothed(std::span<const Real> values, std::size_t count);

/// X[m] = sum of x[k] exp(-2 pi i k m / n) for all n of them, for any n
std::vector<Complex> discrete_fourier_transform(std::vector<Complex> x);

}  // namespace kirimaspice::solvers
