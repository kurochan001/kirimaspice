// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/devices/value_scaling.hpp
#pragma once
#include "kirimaspice/core/types.hpp"

#include <spdlog/spdlog.h>

#include <cmath>
#include <optional>
#include <string>

namespace kirimaspice::devices {

/// What multiplies the value written for a resistor, a capacitor or an
/// inductor: SCALE, and the temperature coefficients of SPICE's laws,
/// 1 + TC1 (T - TNOM) + TC2 (T - TNOM)^2 or, with TCE, 1.01^(TCE (T - TNOM)),
/// which goes before the other as in ngspice-47.
struct ValueScaling {
    Real scale = 1.0;
    Real tc1 = 0.0;           ///< [1/K]
    Real tc2 = 0.0;           ///< [1/K^2]
    std::optional<Real> tce;  ///< [%/K]
    Real tnom = 300.15;       ///< [K]

    /// The factor at `kelvin`. Coefficients that make it zero or negative
    /// there are left out, with a warning that names the element.
    Real at(Real kelvin, const std::string& name) const {
        const Real dt = kelvin - tnom;
        const Real factor = tce ? std::pow(1.01, *tce * dt) : 1.0 + tc1 * dt + tc2 * dt * dt;
        if (factor > 0.0) return scale * factor;
        spdlog::warn("{}: TC1 and TC2 make the value non-positive at {:.2f} C; the value at TNOM is used", name,
                     kelvin - 273.15);
        return scale;
    }

    /// TC1 or TC2, by its name in lower case; nullptr for any other
    Real* coefficient(const std::string& parameter) {
        return parameter == "tc1" ? &tc1 : parameter == "tc2" ? &tc2 : nullptr;
    }
};

}  // namespace kirimaspice::devices
