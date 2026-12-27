// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/solvers/named_results.hpp
#pragma once

#include "kirimaspice/core/types.hpp"

#include <cstddef>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace kirimaspice::circuit {
class CircuitGraph;
}

namespace kirimaspice::solvers {

struct RequestedAnalysis;

/// Results that have names of their own and are no signals of the circuit: those
/// of noise, tf, pz, sens, sp and of the commands fft and psd, and those of a
/// raw file, for the commands and files of a .CONTROL block
struct NamedResults {
    std::string scale;              ///< frequency, or noise, tf, pz or sens for numbers: the first column of a table
    std::vector<Real> frequencies;  ///< or in a raw file what its scale is; none when each result is one number
    ComputedWaveforms signals;      ///< by their titles
    /// `all` is the first ones: the parts of a noise stand behind them
    std::size_t listed = std::numeric_limits<std::size_t>::max();
    /// They may be of another circuit: b is v(b) or i(b), as in ngspice-47 (run 2026-12-27)
    bool of_file = false;

    /// How many values each result has
    std::size_t points() const { return frequencies.empty() ? 1 : frequencies.size(); }

    /// The one of this name, in either case and with any blanks, or null
    std::shared_ptr<const ComputedWaveform> find(const std::string& name) const;

    /// v(a,b) from v(a) and v(b), or null; 0 is ground
    std::shared_ptr<const ComputedWaveform> difference(const std::string& name) const;

    /// The names of `all`
    std::vector<std::string> names() const;
};

/// Those of an analysis, one for each of its plots (plot_titles), or none when its
/// results are signals of the circuit. They have the names of ngspice-47 (run
/// 2026-12-27): onoise_spectrum, onoise_total_r1, transfer_function, pole(1),
/// m1:vto, S_2_1. A noise has its densities and then its totals, and a
/// sensitivity one plot for each output.
/// @param circuit in which it was computed; asked: whose lists hold the request
std::vector<NamedResults> named_results(const circuit::CircuitGraph& circuit, const SimulationConfig& asked,
                                        const AnalysisRequest& request, const RequestedAnalysis& analysis);

}  // namespace kirimaspice::solvers
