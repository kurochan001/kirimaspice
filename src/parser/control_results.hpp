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
#include <utility>
#include <vector>

namespace kirimaspice::parser {

class CommandFunctions;

/// A number of a command: complex when it comes from a voltage or current in
/// AC, or is written so, (3,4)
struct CommandValue {
    Complex value;
    bool complex = false;
};

/// The value of an expression of a command: one number, or a waveform
struct CommandResult {
    std::optional<CommandValue> number;
    std::shared_ptr<const ComputedWaveform> waveform;  ///< in place of the number
    std::string plot;                                  ///< that the waveform belongs to; empty for a row, vector(5)
};

/// The result of one plot of an analysis, or of the command fft
class PlotResult {
public:
    /// @param plot the name of ngspice, tran1
    /// @param netlist in which it was computed; result: its values, SUCCESS
    /// @param sweep that of a DC sweep, which names the scale, else null
    /// @param named those of solvers::named_results, or none when its results are signals of the circuit
    /// @param part the product of a distortion
    PlotResult(std::string plot, NetlistReading netlist, std::shared_ptr<const solvers::RequestedAnalysis> result,
               const DCSweepConfig* sweep, std::optional<solvers::NamedResults> named, std::size_t part = 0);

    const std::string& plot() const { return plot_; }
    std::size_t points() const;
    bool is_ac() const;
    /// Whether an expression has its signals as waveforms: complex ones, and results with names of their own
    bool gives_waveforms() const;
    /// Where a complex value of it stands, for a message: " in AC"
    const char* place_of_complex() const;

    /// Whether the name is that of the scale: time of a transient, frequency of AC and of fft
    bool is_scale(const std::string& name) const;

    /// The time, the frequency or the swept value at every point
    WaveformScale scale() const { return chosen_ ? *chosen_ : own_scale(); }
    /// The times, frequencies or swept values, whatever setscale has chosen
    WaveformScale own_scale() const;
    void choose_scale(std::shared_ptr<const WaveformScale> scale) { chosen_ = std::move(scale); }

    /// A signal, the scale, or outside AC an expression of signals and of
    /// `waveforms`, at `count` of its points from `first` on
    /// @throws std::runtime_error when the analysis does not have it
    ComputedWaveform values(const std::string& text, std::size_t first, std::size_t count,
                            const ComputedWaveforms& waveforms = {}) const;

    /// Its results that have names of their own, or null
    const solvers::NamedResults* named() const { return named_ ? &*named_ : nullptr; }
    /// Which of them it has, for a message
    std::string known_names() const;

    /// The netlist in which it was computed
    const NetlistReading& netlist() const { return netlist_; }

    /// Its values
    const solvers::RequestedAnalysis& analysis() const { return *result_; }

    /// The value of one of its measures, which may name `waveforms`
    /// @throws std::runtime_error when it failed, or has several values
    Real measure(const std::vector<MeasureConfig>& measures, const std::string& name, const ComputedWaveforms& waveforms) const;

private:
    std::string plot_;
    NetlistReading netlist_;
    std::shared_ptr<const solvers::RequestedAnalysis> result_;
    std::optional<solvers::NamedResults> named_;
    std::size_t part_;
    WaveformScale names_;  // of the scale
    std::shared_ptr<const WaveformScale> chosen_;
};

/// What the expressions of commands name
struct ExpressionSources {
    std::function<const PlotResult&()> result;                                      ///< of the current plot
    std::function<const PlotResult&(const std::string& name)> plot;                 ///< of one by its name
    std::function<std::optional<CommandResult>(const std::string& name)> variable;  ///< of let or meas; dc1.p of another plot
    std::function<std::optional<CommandResult>(const std::string& name)> result_with_brackets;  ///< pole(1) of pz
    std::function<bool(const std::string& name)> is_function;                       ///< a .FUNC of the netlist
    std::function<Real(const std::string& expression)> evaluate;                    ///< with numbers and parameters
    std::function<std::pair<const circuit::CircuitGraph&, const SimulationConfig&>()> netlist;  ///< as read last
    CommandFunctions* functions;                                                    ///< random numbers and the unit of angles
};

/// The value of an expression of a command. Points of waveforms, v(b)[3], and
/// the functions of whole waveforms, mean(p), are written into it as numbers;
/// what is left is evaluated once, or at each point. Ranges, v(b)[2,4], and
/// rows, vector(5), are waveforms with a scale of their own.
/// @throws std::runtime_error with the reason when a part has no value
CommandResult evaluate_command(const std::string& expression, const ExpressionSources& sources);

/// `value`, which `expression` has given, when it is one real number
/// @throws std::runtime_error for a waveform and a complex number
Real real_number(const CommandResult& value, const std::string& expression);

/// The value of an expression that is one real number
/// @throws std::runtime_error for a waveform, a complex number and a part without a value
Real evaluate_number(const std::string& expression, const ExpressionSources& sources);

/// What an expression names, but for its signals and values of devices
struct ExpressionNames {
    std::vector<std::string> names;  ///< of variables and parameters
    bool signals = false;
    bool points = false;             ///< v(b)[3] and v(b)[2,4]
    bool functions = false;          ///< any function
    bool of_waveforms = false;       ///< what only evaluate_command() knows: mean(), db(), (3,4)
    bool one_signal = false;         ///< it is a signal and nothing else
};
ExpressionNames names_of_expression(const std::string& expression);

/// `expression` with the text that `text_of` gives for each name in it but those
/// of functions. `alone`: nothing but its points stands beside the name, b or b[3].
/// `stays`: whether what looks like the call of a function stays as it is, pole(1)
std::string replace_names_of_expression(const std::string& expression,
                                        const std::function<std::string(const std::string& name, bool alone)>& text_of,
                                        const std::function<bool(const std::string& call)>& stays);

/// `expression` with the text that `text_of` gives for each call of a function in it, or
/// with the call when it gives none. The arguments have their own calls replaced.
std::string replace_calls_of_expression(
    const std::string& expression,
    const std::function<std::optional<std::string>(const std::string& name, const std::vector<std::string>& arguments)>& text_of);

/// The text of a function with values in place of its arguments, also in v(x)
std::string replace_arguments_of_expression(const std::string& expression, const std::vector<std::string>& arguments,
                                            const std::vector<std::string>& values);

/// `expression` with the comparisons of ngspice in the form that expressions take: x gt 1 is x > 1
std::string control_comparisons(const std::string& expression);

}  // namespace kirimaspice::parser
