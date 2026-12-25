// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/devices/operating_values.hpp
#pragma once

#include "kirimaspice/core/types.hpp"

#include <optional>
#include <string_view>
#include <vector>

namespace kirimaspice::devices {

/// A quantity of a device at a solution, as the gm of a transistor, by the
/// name that ngspice gives it. Those of `i` are in A, `v` in V, `g` in S and
/// `c` in F.
struct OperatingValue {
    std::string_view name;
    Real value = 0.0;
};
using OperatingValues = std::vector<OperatingValue>;

/// The channel of a field-effect transistor at a solution. The voltages and
/// the current are those of the device's own polarity, so that they are
/// positive for a P device that conducts. What a model does not have stays
/// empty.
struct FetOperatingPoint {
    Real id = 0.0;  ///< The channel's current from drain to source
    Real vgs = 0.0, vds = 0.0;
    std::optional<Real> vbs{};
    std::optional<Real> vth{}, vdsat{};
    Real gm = 0.0, gds = 0.0;   ///< The derivatives of id in vgs and vds
    std::optional<Real> gmb{};  ///< and in vbs
    /// The capacitances of the gate, minus the derivatives of its charge in
    /// the voltages of source, drain and bulk
    std::optional<Real> cgs{}, cgd{}, cgb{};

    /// With `sign` -1 for a P device, the voltages and the current at the
    /// terminals: VGS, VDS, VTH and the current into the drain are then
    /// negative, and the derivatives stay as they are
    OperatingValues values(Real sign) const {
        OperatingValues all{{"id", sign * id}, {"vgs", sign * vgs}, {"vds", sign * vds}};
        const auto add = [&](std::string_view name, const std::optional<Real>& value, Real factor = 1.0) {
            if (value) all.push_back({name, factor * *value});
        };
        add("vbs", vbs, sign);
        add("vth", vth, sign);
        add("vdsat", vdsat, sign);
        add("gm", gm);
        add("gds", gds);
        add("gmb", gmb);
        add("cgs", cgs);
        add("cgd", cgd);
        add("cgb", cgb);
        return all;
    }
};

}  // namespace kirimaspice::devices
