// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/output/raw_plot_reader.hpp
#pragma once

#include "kirimaspice/core/types.hpp"
#include <string>
#include <vector>

namespace kirimaspice::output {

/// One plot of a SPICE3 raw file, as write_raw_plot and ngspice write it
struct RawPlot {
    struct Variable {
        std::string name;      ///< v(b), as in the file
        std::string quantity;  ///< voltage
        std::vector<Complex> values;
    };
    std::string title, name;  ///< of the netlist, and Transient Analysis
    bool complex = false;     ///< whether the imaginary parts count
    std::vector<Variable> variables;

    std::size_t points() const { return variables.empty() ? 0 : variables.front().values.size(); }
    /// Whether the first variable is the scale of the others, and no signal of an
    /// operating point: its quantity tells it, or that there are several points
    bool has_scale() const;
};

/// The plots of a raw file, ASCII or binary (doubles, the low byte first)
/// @throws std::runtime_error with the reason when it cannot be read
std::vector<RawPlot> read_raw_plots(const std::string& path);

}  // namespace kirimaspice::output
