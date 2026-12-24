// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/output/monte_carlo_csv.hpp
#pragma once

#include "kirimaspice/core/types.hpp"

#include <string>

namespace kirimaspice::output {

/// Write the values of a Monte Carlo analysis: a line of comment with the
/// seed, the heading "run,<quantity>,...", and one line per run, from run 1,
/// with every digit of the values and nothing where a run gave none
/// @throws OutputFileError if the file cannot be written
void write_monte_carlo_csv(const std::string& path, const MonteCarloTable& table);

}  // namespace kirimaspice::output
