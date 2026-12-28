// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/analysis/netlist_run.hpp
#pragma once

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/core/types.hpp"
#include "kirimaspice/parser/given_values.hpp"

#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace kirimaspice::analysis {

/// A netlist to be run for the results that are one number each, as the
/// analyses need it that repeat a netlist with other values
struct NetlistRunRequest {
    std::string file;
    /// Values in place of those of the netlist: of a .PARAM, by its name, or
    /// of a device's parameter, as R1.resistance
    std::map<std::string, Real> parameters;
    std::shared_ptr<const parser::GivenValues> given{};  ///< The same for settings, sources and resistors
    std::optional<Real> temperature;  ///< In place of that of the netlist [K]
    /// Which analyses run_netlist runs: DC (the operating point and the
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

/// Gives some outputs of a circuit for one set of parameter values after
/// another, for the analyses that search over them (WCaseAnalyzer,
/// CircuitOptimizer). An output is the name of a .MEASURE line, whose
/// analysis is then run, or v(<node>[,<node>]) or i(<voltage source>).
class OutputEvaluator {
public:
    using Values = std::map<std::string, Real>;

    /// Of a circuit in memory: the parameters are those of its devices, as
    /// R1.resistance, and stay as the last call set them
    OutputEvaluator(circuit::CircuitGraph& circuit, const SimulationConfig& config)
        : circuit_(&circuit), config_(&config) {}

    /// Of a netlist, which each call reads again with the values in
    /// request.parameters. Several threads may call it at once.
    explicit OutputEvaluator(NetlistRunRequest request) : request_(std::move(request)) {}

    bool reads_netlist() const { return circuit_ == nullptr; }

    /// The present values of the parameters
    /// @throws std::invalid_argument for a name that is no parameter
    Values values_of(const std::vector<std::string>& names) const;

    /// Set parameters of the circuit in memory
    /// @throws std::invalid_argument for a name that is no parameter
    void set(const Values& values) const;

    /// The outputs with these values. `signals` says which analysis gives a
    /// v() or i(): the operating point (DC), the end of the transient
    /// (TRANSIENT), or the magnitude at the last frequency (AC).
    /// @throws std::invalid_argument for a name or an analysis that the
    ///         netlist does not have, and std::runtime_error if an analysis
    ///         fails or an output has no value
    std::vector<Real> operator()(const Values& values, SimMode signals, const std::vector<std::string>& outputs) const;

private:
    circuit::CircuitGraph* circuit_ = nullptr;
    const SimulationConfig* config_ = nullptr;
    NetlistRunRequest request_;
};

}  // namespace kirimaspice::analysis
