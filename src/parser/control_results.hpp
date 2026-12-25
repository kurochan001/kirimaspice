// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/parser/control_results.hpp
//
// The results of the analyses for the commands behind them: print v(b)[3] and
// let f=1/t50 of a .CONTROL block. The first command that needs one runs the
// analysis, on a circuit of its own (ControlledNetlist::read_for_analysis).
#pragma once

#include "kirimaspice/core/types.hpp"
#include "kirimaspice/solvers/requested_analysis.hpp"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace kirimaspice::parser {

/// A number of a command: complex when it is that of a voltage or current in AC
struct CommandValue {
    Complex value;
    bool complex = false;
};

/// The result of one op, dc, tran or ac
class PlotResult {
public:
    /// @param plot the name of ngspice, tran1
    /// @param netlist in which it was computed; result: its values, SUCCESS
    PlotResult(std::string plot, NetlistReading netlist, std::shared_ptr<const solvers::RequestedAnalysis> result);

    const std::string& plot() const { return plot_; }
    std::size_t points() const;

    /// Whether the name is that of the scale: time of a transient, frequency of AC
    bool is_scale(const std::string& name) const;

    /// A signal, the scale or an expression of signals at one of its points
    /// @throws std::runtime_error when the analysis does not have it
    CommandValue at(const std::string& waveform, std::size_t point) const;

    /// The value of one of its measures
    /// @throws std::runtime_error when it failed, or has several values
    Real measure(const std::vector<MeasureConfig>& measures, const std::string& name) const;

private:
    std::string plot_;
    NetlistReading netlist_;
    std::shared_ptr<const solvers::RequestedAnalysis> result_;
};

/// The expression of a command with numbers in the place of points,
/// v(b)[3], of length(v(b)), of the variables, and of every signal when the
/// analysis has one point only
struct WrittenOut {
    std::string text;
    bool waveform = false;               ///< the text still names signals
    std::optional<CommandValue> single;  ///< the text is this one value
};

struct ExpressionSources {
    std::function<const PlotResult&()> result;                             ///< of the current plot
    std::function<std::optional<Real>(const std::string& name)> variable;  ///< of let or meas
    std::function<Real(const std::string& expression)> evaluate;           ///< with numbers and parameters
};

/// @throws std::runtime_error with the reason when a part has no value
WrittenOut write_out_points(const std::string& expression, const ExpressionSources& sources);

/// The value of an expression that is one real number
/// @throws std::runtime_error for a waveform, a complex number and a part without a value
Real evaluate_command(const std::string& expression, const ExpressionSources& sources);

/// The names of an expression but for those of signals, functions and values of
/// devices, and whether it has a signal, a point or length()
struct ExpressionNames {
    std::vector<std::string> names;
    bool signals = false;
    bool points = false;
};
ExpressionNames names_of_expression(const std::string& expression);

}  // namespace kirimaspice::parser
