// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/analysis/wcase_analyzer.hpp
#pragma once

#include "kirimaspice/analysis/netlist_run.hpp"
#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/core/types.hpp"

#include <map>
#include <string>
#include <vector>

namespace kirimaspice::analysis {

/// Worst-case analysis (.WCASE): the output of a circuit with every
/// combination of the lowest, the nominal and the highest value of each
/// varied parameter, and of these the largest and the smallest. For an
/// output that rises or falls with each parameter throughout its range,
/// these are its true limits.
class WCaseAnalyzer {
public:
    /// The most parameters: 3^10 = 59049 cases
    static constexpr std::size_t kMaxParameters = 10;

    /// Of a circuit in memory, whose devices' parameters vary (R1.resistance)
    /// and are restored after the analysis
    WCaseAnalyzer(circuit::CircuitGraph& circuit, const SimulationConfig& config)
        : evaluate_(circuit, config), config_(config.wcase) {}

    /// Of a netlist, which is read again for each case: its .PARAM values
    /// vary as well
    WCaseAnalyzer(NetlistRunRequest request, const WorstCaseConfig& config)
        : evaluate_(std::move(request)), config_(config) {}

    /// @return every case, the nominal one first; success is false if none
    ///         gave the output
    /// @throws std::invalid_argument for a name that is no parameter or no
    ///         output, and for more than kMaxParameters
    WorstCaseResult analyze();

private:
    std::vector<WorstCaseCaseResult> cases() const;

    OutputEvaluator evaluate_;
    WorstCaseConfig config_;
};

}  // namespace kirimaspice::analysis
