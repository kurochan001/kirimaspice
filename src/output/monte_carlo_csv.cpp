// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/output/monte_carlo_csv.cpp
#include "kirimaspice/output/monte_carlo_csv.hpp"

#include "kirimaspice/output/output_error.hpp"

#include <fmt/format.h>

#include <cmath>
#include <fstream>

namespace kirimaspice::output {

void write_monte_carlo_csv(const std::string& path, const MonteCarloTable& table) {
    std::ofstream out = open_output(path);
    if (!out) {
        throw OutputFileError(fmt::format("Failed to open file for writing: {}", path));
    }
    out << "# Monte Carlo analysis, seed " << table.seed << "\nrun";
    for (const auto& name : table.names) {
        out << (name.find(',') == std::string::npos ? fmt::format(",{}", name) : fmt::format(",\"{}\"", name));
    }
    for (std::size_t run = 0; run < table.values.size(); ++run) {
        out << '\n' << run + 1;
        for (const Real value : table.values[run]) {
            out << (std::isnan(value) ? "," : fmt::format(",{:.17g}", value));
        }
    }
    out << '\n';
    close_output(out, path);
}

}  // namespace kirimaspice::output
