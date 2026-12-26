// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include "kirimaspice/core/types.hpp"

#include <algorithm>
#include <cmath>

namespace kirimaspice::core {

/// How far from its last evaluation a device may take its currents and charges
/// from their tangent there, in a transient with the tolerance RELTOL. A
/// current that grows by the factor e in the voltage v is off its tangent by
/// the part (d / v)^2 / 2 after a step d; as far as that is 1e-4 RELTOL, the
/// tangent holds.
class TangentReach {
public:
    /// Before this the tangent holds nowhere but at the evaluation itself
    void set_tolerance(Real reltol) { part_ = std::sqrt(2.0 * kError * std::max(reltol, 0.0)); }

    /// The longest step, for a device whose steepest current grows by the
    /// factor e in the voltage v
    Real step(Real v) const { return part_ * v; }

private:
    static constexpr Real kError = 1e-4;  ///< Of the tangent, over RELTOL
    Real part_ = 0.0;
};

}  // namespace kirimaspice::core
