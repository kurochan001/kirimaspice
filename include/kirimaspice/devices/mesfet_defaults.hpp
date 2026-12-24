// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/devices/mesfet_defaults.hpp
#pragma once

#include "kirimaspice/core/types.hpp"

namespace kirimaspice::devices {

/// The defaults of a MESFET where a card, an element line or a library call
/// does not give the value: those of ngspice-45.2 (its showmod of an NMF and
/// a PMF card without parameters, run 2026-11-29), BETA 0.0025 A/V^2,
/// LAMBDA 0 and no capacitances. ngspice-45.2's MESFET has no CDS ("unrecognized
/// parameter"), so its default here is 0 too. The parser,
/// CircuitGraph::add_mesfet_n and _p and the constructor of MESFET take them
/// from here.
inline constexpr Real kDefaultMesfetIs = 1e-14;
inline constexpr Real kDefaultMesfetBeta = 0.0025;
inline constexpr Real kDefaultMesfetLambda = 0.0;
inline constexpr Real kDefaultMesfetCgs = 0.0;
inline constexpr Real kDefaultMesfetCgd = 0.0;
inline constexpr Real kDefaultMesfetCds = 0.0;
inline constexpr Real kDefaultMesfetPb = 1.0;

}  // namespace kirimaspice::devices
