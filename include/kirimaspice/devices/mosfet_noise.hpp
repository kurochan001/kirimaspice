// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once
#include "kirimaspice/core/constants.hpp"
#include "kirimaspice/core/types.hpp"
#include <cmath>
#include <string>
#include <vector>

namespace kirimaspice::devices {

/// What the channel noise of SPICE's levels 1 and 3 depends on
struct MosChannelNoise {
    Real gm = 0.0;           ///< d Id / d VGS of the M copies, of either sign [S]
    Real id = 0.0;           ///< drain current of the M copies [A]
    Real copies = 1.0;       ///< M
    Real temperature = 0.0;  ///< of the device [K]
    Real gamma = 2.0 / 3.0;  ///< thermal noise coefficient
    Real kf = 0.0;           ///< KF
    Real af = 1.0;           ///< AF, the exponent of the frequency
    Real oxide = 0.0;        ///< Cox Weff Leff of one copy [F]
};

/// The current noise between drain and source:
///   thermal  4 k T gamma gm
///   flicker  KF gm^2 / (Cox Weff Leff f^AF), where a current flows
/// The flicker noise is ngspice's by default (its NLEV 2 and 3). The M copies
/// are independent: the noise power of one, M times. Agrees with ngspice-45.2
/// at level 1 (run 2026-11-29) and ngspice-47 at level 3 (run 2026-12-23).
inline std::vector<NoiseSource> mos_channel_noise(const std::string& name, NodeId drain, NodeId source,
                                                  const MosChannelNoise& n, Real frequency) {
    constexpr Real k_boltzmann = 1.380649e-23;
    constexpr Real gm_threshold = 1e-15;  // [S]
    constexpr Real id_threshold = 1e-15;  // [A]
    const Real gm = std::abs(n.gm) / n.copies;
    std::vector<NoiseSource> sources;
    if (gm > gm_threshold) {
        const Real density = 4.0 * k_boltzmann * n.temperature * n.gamma * gm;
        sources.push_back({name + "_thermal", drain, source, n.copies * density, true});
    }
    if (n.kf > 0.0 && std::abs(n.id) / n.copies > id_threshold && frequency > 0.0) {
        const Real density = n.kf * gm * gm / (n.oxide * std::pow(frequency, n.af));
        sources.push_back({name + "_flicker", drain, source, n.copies * density, true});
    }
    return sources;
}

}  // namespace kirimaspice::devices
