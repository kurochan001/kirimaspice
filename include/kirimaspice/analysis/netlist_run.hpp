// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/analysis/netlist_run.hpp
#pragma once

#include "kirimaspice/core/types.hpp"

#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace kirimaspice::analysis {

/// A netlist to be run for the results that are one number each, as the
/// analyses need it that repeat a netlist with other values
struct NetlistRunRequest {
    std::string file;
    std::unordered_map<std::string, Real> parameters;  ///< Values in place of those of the .PARAM lines
    std::optional<Real> temperature;                   ///< In place of that of the netlist [K]
    /// Which analyses of the netlist to run: DC (the operating point and the
    /// sweep), AC and TRANSIENT
    std::set<SimMode> analyses{SimMode::DC, SimMode::AC, SimMode::TRANSIENT};
    RandomNumbers random;  ///< What the random functions of the netlist draw from
};

/// The results of a run by their names: v(<node>) and i(<source>) of the
/// operating point (those of .SAVE, if the netlist has it), then the .MEASURE
/// lines of the DC sweep, of the transient and of AC. A measure that could
/// not be evaluated is NaN; one of a nested sweep has its outer value in its
/// name.
struct NetlistRunResult {
    std::vector<std::string> names;
    std::vector<Real> values;
    std::string error;  ///< Why an analysis failed; empty if none did
};

/// Read the netlist and run its analyses. The operating point is run when
/// the netlist has .OP or no analysis at all, as by the program.
/// @throws parser::ParseError and std::runtime_error for a netlist that
///         cannot be read
NetlistRunResult run_netlist(const NetlistRunRequest& request);

/// The Monte Carlo analysis of `config` (.MC): the netlist is read and run
/// config.num_runs times, each time with new numbers of its random functions.
/// The numbers of a run depend on the seed and on the run alone
/// (MonteCarloExecutor::run_seed). `request.analyses` and `request.random`
/// are not used.
MonteCarloTable run_monte_carlo(const NetlistRunRequest& request, const MonteCarloConfig& config);

}  // namespace kirimaspice::analysis
