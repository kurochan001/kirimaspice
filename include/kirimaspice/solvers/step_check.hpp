// Copyright (c) 2027 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <cstddef>
#include <optional>
#include <string>

#include "kirimaspice/solvers/transient_solver.hpp"

namespace kirimaspice::solvers {

/// A fixed step that is too long for a waveform (docs/spec/FIXED_STEPS.md, 2)
struct LongSteps {
    Real step;           ///< of the transient [s]
    std::string node;    ///< the one with the most short swings
    std::size_t others;  ///< how many more nodes have them
    Real from;           ///< where those of `node` begin [s]
    std::size_t swings;  ///< short swings of `node`

    std::string message() const;
};

/// Looks for named nodes that swing up and down six times in a row within
/// fewer than five steps each, without a corner of a source between them.
/// A swing is larger than a quarter of the node's range and than what
/// `tolerance` leaves open. Nothing is found in a transient with adaptive steps.
std::optional<LongSteps> find_long_steps(const circuit::CircuitGraph& circuit, const TransientResult& result,
                                         const SimulationConfig::Transient& tolerance);

} // namespace kirimaspice::solvers
