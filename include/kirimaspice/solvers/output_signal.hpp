// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/solvers/output_signal.hpp
#pragma once

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/circuit/signal_expression.hpp"
#include "kirimaspice/core/matrix_types.hpp"
#include "kirimaspice/core/types.hpp"

#include <cmath>
#include <complex>
#include <cstddef>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace kirimaspice::solvers {

/// The output of .TF and of .SENS: the voltage v(<node>) or v(<n1>,<n2>),
/// by its two nodes, or the current i(<name>) of a voltage source, or of a
/// terminal that has a probe (CircuitGraph::current_branch), by its
/// branch. The letter is read in either case. The outputs of a transient and
/// of a DC sweep may also be an operating value of a device, @M1[gm], by its
/// place in CircuitGraph::device_values.
struct OutputSignal {
    bool current = false;
    NodeId first = NODE_GND, second = NODE_GND;
    BranchId branch = 0;
    std::optional<std::size_t> device_value{};

    /// The output at a point of a transient or of a DC sweep
    template <class Point>
    Real value_at(const Point& point) const {
        if (!device_value) return value_of(point.node_voltages, point.branch_currents);
        return *device_value < point.device_values.size() ? point.device_values[*device_value]
                                                          : std::numeric_limits<Real>::quiet_NaN();
    }

    /// The output in a solution that holds the voltages of the nodes other
    /// than ground and then the branch currents: the voltage of the first
    /// node less that of the second, or the branch current (into the +
    /// terminal of its source)
    template <class Vector>
    typename Vector::value_type value_in(const Vector& x, std::size_t nodes) const {
        using Value = typename Vector::value_type;
        if (current) {
            const std::size_t k = nodes + branch;
            return k < x.size() ? x[k] : Value{};
        }
        auto voltage = [&](NodeId node) {
            return (node == NODE_GND || node - 1 >= x.size()) ? Value{} : x[node - 1];
        };
        return voltage(first) - voltage(second);
    }

    /// The same where the voltages of the nodes and the branch currents are
    /// two vectors, as a point of a transient or of a DC sweep holds them
    template <class Vector>
    typename Vector::value_type value_of(const Vector& node_voltages, const Vector& branch_currents) const {
        using Value = typename Vector::value_type;
        if (current) {
            return branch < branch_currents.size() ? branch_currents[branch] : Value{};
        }
        auto voltage = [&](NodeId node) {
            return (node == NODE_GND || node - 1 >= node_voltages.size()) ? Value{} : node_voltages[node - 1];
        };
        return voltage(first) - voltage(second);
    }
};

/// The letters after the v or i of an AC signal, in lower case, when they
/// name a part of its complex value: "" (v(out)), "r", "i", "m", "p" or "db"
/// (vdb(out)); nothing for other letters. `kind` is the text before the
/// parenthesis, in either case.
std::optional<std::string> ac_part_of(const std::string& kind);

/// The part of a complex value by those letters: the real part ("r"), the
/// imaginary part ("i"), the magnitude ("m"), the phase in radians ("p") or
/// 20 log10 of the magnitude ("db"). .PRINT AC and .MEASURE AC take their
/// values here.
inline Real ac_part(const Complex& value, const std::string& part) {
    if (part == "i") return value.imag();
    if (part == "m") return std::abs(value);
    if (part == "p") return std::arg(value);
    if (part == "db") return 20.0 * std::log10(std::abs(value));
    return value.real();
}

/// The output a signal names, or nothing for a node or source the circuit
/// does not have, a single node that is ground, or a current that is no
/// unknown of the circuit
std::optional<OutputSignal> output_signal(const circuit::CircuitGraph& circuit, const std::string& signal);

/// An operating value of a device, @M1[gm] or v(@M1[vth]), at the points of a
/// transient or of a DC sweep; nothing for one that the circuit does not have
std::optional<OutputSignal> device_value_signal(const circuit::CircuitGraph& circuit, const std::string& signal);

/// A signal for waveform output (.PRINT and .FOUR). All MNA branch
/// currents, the zero waveform V(0) and the operating values of devices can
/// be measured.
std::optional<OutputSignal> waveform_signal(const circuit::CircuitGraph& circuit, const std::string& signal);

/// What `all` is where a line takes signals: every node voltage and every branch
/// current of the circuit, without the nodes of its current probes
std::vector<std::string> every_signal(const circuit::CircuitGraph& circuit);

/// The name of the waveform at the place k of a list, where a line takes a signal
std::string computed_waveform_name(std::size_t k);

/// The waveform of the list that the signal names so, or null
std::shared_ptr<const ComputedWaveform> computed_waveform(const ComputedWaveforms& waveforms, const std::string& signal);

/// An expression of signals and TIME, as par('v(d)*i(M1:d)') on a line with
/// outputs (util::par_expression gives its text): .PRINT, .FOUR and .MEASURE
/// evaluate it here. It reads saved solutions and leaves the circuit unchanged.
class WaveformExpression {
public:
    /// @param parameters, functions those of the netlist, which it may name
    ///        (SimulationConfig::global_params and global_funcs)
    /// @param waveforms those that it may name, of real numbers
    /// @throws std::runtime_error when it does not compile, names a signal
    ///         that the circuit does not have, TEMPER or ddt()
    WaveformExpression(const std::string& text, const circuit::CircuitGraph& circuit,
                       const std::map<std::string, Real>& parameters,
                       const std::map<std::string, std::string>& functions,
                       const ComputedWaveforms& waveforms = {});

    /// Its value at a point of a transient, or of a DC sweep (at time 0),
    /// with the values that the parameters have at that point. `place`: the
    /// number of the point, for computed waveforms.
    template <class Point>
    Real value_at(const Point& point, Real time = 0.0, std::size_t place = 0) {
        if constexpr (requires { point.parameters; }) read_parameters(point.parameters);
        for (const auto& input : inputs_) {
            *input.value = input.computed ? input.computed->values.at(place).real() : input.signal.value_at(point);
        }
        return expression_->evaluate(time);
    }

    /// Its value at the point `place` when computed waveforms are all that it names
    /// @throws std::runtime_error when it names a signal of the circuit
    Real value_of_waveforms(std::size_t place);

    /// Its slopes at the operating point, which AC needs before value_in
    /// @throws std::runtime_error when there is none, a slope is not finite, or
    ///         it reads an operating value of a device
    void linearize(const DenseVector& operating_point, std::size_t nodes);

    /// Its small-signal response in the solution at one frequency, as ngspice
    /// gives that of the B source it puts in place of par(...)
    template <class Vector>
    Complex value_in(const Vector& x, std::size_t nodes) const {
        Complex response{};
        for (std::size_t i = 0; i < inputs_.size(); ++i) response += slopes_[i] * inputs_[i].signal.value_in(x, nodes);
        return response;
    }

private:
    using Computed = std::shared_ptr<const ComputedWaveform>;
    struct Input {
        Real* value;
        OutputSignal signal;
        Computed computed = nullptr;  ///< in place of the signal
    };
    using Parameters = std::map<std::string, Real>;

    /// Lets expression_ take its inputs from the signals
    void bind();
    /// Compiles the expression with the values at a point of a DC sweep
    /// (DCSweepPoint::parameters)
    void read_parameters(const std::shared_ptr<const Parameters>& parameters);

    std::string text_;
    Parameters own_;                                    ///< of the netlist
    std::map<std::string, std::string> functions_;
    std::shared_ptr<const Parameters> parameters_;      ///< those compiled with; null for own_
    std::optional<circuit::SignalExpression> expression_;
    std::vector<OutputSignal> nodes_, sources_;         ///< those that it names, in its order
    std::vector<Computed> computed_;                    ///< for each of nodes_, null where that is a signal
    std::vector<Input> inputs_;
    std::vector<Real> slopes_;
};

/// One signal as the tables of .PRINT, the files of wrdata and the commands of
/// a .CONTROL block name it
struct AnalysisSignal {
    std::string title;
    OutputSignal signal;
    std::string part;   ///< AC and DISTO: "", "r", "i", "m", "p" or "db"
    std::string whole;  ///< the signal without that letter
    std::shared_ptr<WaveformExpression> expression = nullptr;  ///< of par('...'), in place of the signal
    std::shared_ptr<const ComputedWaveform> computed = nullptr;  ///< in place of the signal

    /// Whether a command has computed it with complex numbers. Outside AC only
    /// such a column has an imaginary part, and value_at() gives the real one.
    bool computed_complex() const { return computed && computed->complex; }

    /// At a point of a transient, a DC sweep or an operating point, the one at `place`
    template <class Point>
    Real value_at(const Point& point, Real time, std::size_t place) const {
        if (computed) return computed->values.at(place).real();
        return expression ? expression->value_at(point, time, place) : signal.value_at(point);
    }

    /// In the solution at one frequency, the one at `place`; its part is ac_part of this
    template <class Vector>
    Complex value_in(const Vector& x, std::size_t nodes, std::size_t place) const {
        if (computed) return computed->values.at(place);
        return expression ? expression->value_in(x, nodes) : signal.value_in(x, nodes);
    }
};

/// One signal of `analysis` (OP, DC, TRAN, AC or DISTO); AC needs the
/// operating point for an expression. `waveforms` are those of the commands.
/// @throws std::runtime_error with the reason when it has no values there
AnalysisSignal read_analysis_signal(const std::string& analysis, const std::string& signal,
                                    const circuit::CircuitGraph& circuit, const SimulationConfig& config,
                                    const DenseVector* operating_point = nullptr,
                                    const ComputedWaveforms& waveforms = {});

}  // namespace kirimaspice::solvers
