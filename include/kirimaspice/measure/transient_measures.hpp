// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/measure/transient_measures.hpp
#pragma once

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/core/matrix_types.hpp"
#include "kirimaspice/core/types.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"

#include <vector>

namespace kirimaspice::measure {

/// The .MEASURE TRAN lines among `measures`, each evaluated on the result of
/// the transient (MeasureEngine::evaluate), in the order of the netlist. A
/// signal is v(<node>), v(<n1>,<n2>) or i(<voltage source>), as .TF and
/// .SENS read their outputs (solvers::output_signal). A measure that cannot
/// be evaluated is in the list with `success` false and its reason.
std::vector<MeasureResult> transient_measures(const std::vector<MeasureConfig>& measures,
                                              const circuit::CircuitGraph& circuit,
                                              const solvers::TransientResult& result);

}  // namespace kirimaspice::measure
