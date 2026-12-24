// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/output/distortion_csv_writer.hpp
#pragma once

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/solvers/distortion_solver.hpp"

#include <string>

namespace kirimaspice::output {

/// Writes the result of .DISTO at every node as CSV, in the form of the AC
/// file: comment lines starting with #, the column names, and a row for each
/// frequency f1. A node has, for the fundamental (f1) and each product, the
/// columns <product>:v(<node>)_real, _imag, _mag_dB and _phase_deg, and a
/// product also _percent, its ratio to the fundamental of the node.
/// Throws OutputFileError when the file cannot be written.
void write_distortion_csv(const std::string& path, const circuit::CircuitGraph& circuit,
                          const solvers::DistortionResult& result);

}  // namespace kirimaspice::output
