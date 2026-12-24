// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/solvers/device_curvature.hpp
#pragma once

#include "kirimaspice/core/matrix_types.hpp"
#include "kirimaspice/core/types.hpp"

#include <cstdint>
#include <vector>

namespace kirimaspice::devices {
class Device;
}

namespace kirimaspice::solvers {

/// A part of the response at one frequency: Re(x e^(j omega t)), x holding the
/// node voltages and then the branch currents. A negative omega goes with the
/// conjugate phasor and names the same signal.
struct SmallSignal {
    Real omega = 0.0;
    ComplexDenseVector x;
    SmallSignal conjugate() const;
};

/// What the devices of one thread share while their derivatives are found: the
/// bias, and the system that they stamp
struct CurvatureWorkspace {
    CurvatureWorkspace(const DenseVector& bias, std::uint32_t num_nodes, std::uint32_t num_branches);

    const DenseVector& bias;
    DenseVector x;  ///< the bias, but for the unknowns that are moved at the moment
    ComplexMNASystem system;
};

/// The second and third derivatives of a device's currents and charges at a
/// bias. The device's AC stamp G + j omega C holds the first ones at any
/// voltages, and their differences over small moves of each voltage and
/// controlling current give the others, so that the equations stay the
/// device's own. With them the current of a deviation x(t) from the bias is
///   G x + G'[x] x / 2 + G''[x, x] x / 6  +  (C + C'[x] + C''[x, x] / 2) dx/dt.
/// The part of a frequency omega in a device's stamp counts to its first
/// order, as for the excess phase (PTF) of a bipolar transistor.
class DeviceCurvature {
public:
    DeviceCurvature(const devices::Device& device, CurvatureWorkspace& workspace);

    /// Adds, `factor` times, the current that the second-order terms draw at
    /// a.omega + b.omega, b taken as the x that is multiplied by G'[a] or
    /// whose rate is multiplied by C'[a]: sum the two orders of a and b
    void add_second(ComplexDenseVector& current, Real factor, const SmallSignal& a, const SmallSignal& b) const;

    /// Adds, `factor` times, that of the third-order terms at the sum of the
    /// three frequencies, for G''[a, b] c and C''[a, b] dc/dt: sum the orders
    void add_third(ComplexDenseVector& current, Real factor, const SmallSignal& a, const SmallSignal& b,
                   const SmallSignal& c) const;

    /// Whether every derivative is a finite number
    bool finite() const { return finite_; }

    /// Whether the differences over smaller and smaller moves come to an end.
    /// They do not at a corner or a jump of the device's equations, which has
    /// no series.
    bool settled() const { return settled_; }

private:
    // d1_[(row * n + column) * n + k], and d2_ with one more index of n
    std::vector<std::uint32_t> columns_, rows_;
    std::vector<Complex> d1_, d2_;
    bool finite_ = true, settled_ = true;
};

}  // namespace kirimaspice::solvers
