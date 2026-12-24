// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/measure/analysis_measures.cpp
#include "kirimaspice/measure/analysis_measures.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <exception>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>

#include "kirimaspice/circuit/signal_expression.hpp"
#include "kirimaspice/measure/measure.hpp"
#include "kirimaspice/util/expression_names.hpp"
#include "kirimaspice/util/partial_derivative.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/output_signal.hpp"
#include "kirimaspice/util/string_utils.hpp"

namespace kirimaspice::measure {

namespace {

// Resolve only the inputs named by the expression, once per measurement.
// Evaluating it reads saved solutions and leaves the circuit unchanged.
class WaveformExpression {
public:
    WaveformExpression(const std::string& text, const circuit::CircuitGraph& circuit,
                       const MeasureNames& names)
        : expression_(util::substitute_parameter_names(text, names.parameters),
                      names.functions, names.parameters) {
        if (expression_.reads_temperature()) throw std::runtime_error("a measure cannot read TEMPER");
        if (!expression_.rates().empty()) throw std::runtime_error("a measure cannot take ddt()");
        for (std::size_t i = 0; i < expression_.nodes().size(); ++i) {
            const auto& name = expression_.nodes()[i];
            if (!circuit.has_node(name))
                throw std::runtime_error(fmt::format("the analysis has no signal v({})", name));
            solvers::OutputSignal voltage;
            voltage.first = circuit.get_node_id(name);
            if (voltage.first == NODE_GND) continue;  // ground is constant, including in AC
            inputs_.push_back({&expression_.voltages()[i], voltage});
        }
        for (std::size_t i = 0; i < expression_.sources().size(); ++i) {
            const auto& name = expression_.sources()[i];
            const auto branch = circuit.current_branch(name);
            if (!branch)
                throw std::runtime_error(fmt::format("the analysis has no branch current i({})", name));
            solvers::OutputSignal current;
            current.current = true;
            current.branch = *branch;
            inputs_.push_back({&expression_.currents()[i], current});
        }
    }

    template<class Points, class TimeOf>
    std::vector<Real> samples(const Points& points, TimeOf time_of) {
        std::vector<Real> values;
        values.reserve(points.size());
        for (const auto& point : points) {
            for (const auto& input : inputs_)
                *input.value = input.signal.value_of(point.node_voltages, point.branch_currents);
            const Real value = expression_.evaluate(time_of(point));
            if (!std::isfinite(value)) throw std::runtime_error("non-finite waveform value");
            values.push_back(value);
        }
        return values;
    }

    std::vector<Real> small_signal(const solvers::ACResult& result, std::size_t nodes,
                                   const std::string& left) {
        if (result.operating_point.empty()) throw std::runtime_error("missing AC operating point");
        const auto part = solvers::ac_part_of(left.substr(0, left.find('(')));
        if (!part) throw std::runtime_error("unknown AC signal component");

        for (const auto& input : inputs_)
            *input.value = input.signal.value_in(result.operating_point, nodes);
        if (!std::isfinite(expression_.evaluate(0.0)))
            throw std::runtime_error("non-finite value at the AC operating point");

        std::vector<Real> slopes;
        for (const auto& input : inputs_) {
            const Real slope = util::partial_derivative(*input.value, input.signal.current ? 1e-3 : 1.0,
                                                        [&] { return expression_.evaluate(0.0); });
            if (!std::isfinite(slope)) throw std::runtime_error("non-finite small-signal derivative");
            slopes.push_back(slope);
        }
        std::vector<Real> values;
        values.reserve(result.frequency_points.size());
        for (const auto& point : result.frequency_points) {
            Complex response{};
            for (std::size_t i = 0; i < inputs_.size(); ++i)
                response += slopes[i] * inputs_[i].signal.value_in(point.solution, nodes);
            values.push_back(solvers::ac_part(response, *part));
        }
        return values;
    }

private:
    struct Input {
        Real* value;
        solvers::OutputSignal signal;
    };
    circuit::SignalExpression expression_;
    std::vector<Input> inputs_;
};

bool has_measures_for(const std::vector<MeasureConfig>& measures, SimMode mode) {
    return std::any_of(measures.begin(), measures.end(),
                       [mode](const auto& m) { return m.analysis_type == mode; });
}

/// `expression` with each name of a measure written as its value, so that a
/// measure hides a parameter or a constant of its name (a measure named e).
/// `values` has the measures by their names in upper case, without a value
/// for one that failed or is not evaluated yet; `without` gets the first such
/// name the expression uses. A name before "(" is a function, not a measure.
std::string with_measures(const std::string& expression,
                          const std::map<std::string, std::optional<Real>>& values,
                          std::string& without) {
    auto word_char = [](char ch) {
        return std::isalnum(static_cast<unsigned char>(ch)) || ch == '_';
    };
    std::string out;
    for (std::size_t i = 0; i < expression.size();) {
        const char ch = expression[i];
        const bool starts_name =
            (std::isalpha(static_cast<unsigned char>(ch)) || ch == '_') &&
            (i == 0 || !(word_char(expression[i - 1]) || expression[i - 1] == '.'));
        if (!starts_name) {
            out += ch;
            ++i;
            continue;
        }
        std::size_t end = i;
        while (end < expression.size() && word_char(expression[end])) {
            ++end;
        }
        std::size_t next = end;
        while (next < expression.size() &&
               std::isspace(static_cast<unsigned char>(expression[next]))) {
            ++next;
        }
        const std::string name = expression.substr(i, end - i);
        const auto found = values.find(util::to_upper_copy(name));
        if (found == values.end() || (next < expression.size() && expression[next] == '(')) {
            out += name;
        } else if (found->second) {
            out += fmt::format("({:.17g})", *found->second);
        } else {
            if (without.empty()) {
                without = name;
            }
            out += name;
        }
        i = end;
    }
    return out;
}

/// A sweep whose values fall is measured along -x, on the same points in
/// the same order. RISE and FALL are then those of the points as they were
/// swept, an interval is gone through from its larger end, and a delay and
/// an integral come out negative, as ngspice-45.2 has them. `mirrored`
/// turns what a measure takes from the x axis, and `turn_back` what it
/// gives back on it.
MeasureConfig mirrored(MeasureConfig config) {
    auto turn = [](std::optional<Real>& x) {
        if (x) {
            x = -*x;
        }
    };
    turn(config.at);
    turn(config.trig_at);
    turn(config.targ_at);
    turn(config.trig_td);
    turn(config.targ_td);
    turn(config.when_td);
    if (config.from && config.to) {
        // The two ends of an interval, in either order
        const Real low = std::min(*config.from, *config.to);
        const Real high = std::max(*config.from, *config.to);
        config.from = -high;
        config.to = -low;
    } else {
        turn(config.from);
        turn(config.to);
    }
    return config;
}

void turn_back(MeasureResult& result, MeasureType type) {
    if (!result.success) {
        return;
    }
    // A value that is an x, a length along x or an area over x; the value
    // of a signal (FIND, MAX, MIN, PP, AVG, RMS) stays
    if (type == MeasureType::WHEN || type == MeasureType::TRIG_TARG || type == MeasureType::INTEG) {
        result.value = -result.value;
    }
    for (std::optional<Real>* x :
         {&result.at_x, &result.at_time, &result.at_frequency, &result.trig_time, &result.targ_time,
          &result.range_from, &result.range_to}) {
        if (*x) {
            *x = -**x;
        }
    }
}

/// The measures of one analysis on its waveforms; with `reason`, each fails
/// with it. With `along_minus_x` the waveforms hold -x of a sweep that
/// falls (mirrored, turn_back). The PARAM measures come last, in the order
/// of the netlist, and take the values as they are reported.
std::vector<MeasureResult> evaluate_all(const std::vector<MeasureConfig>& measures,
                                        SimMode analysis, const Waveforms& waveforms,
                                        const MeasureNames& names, const std::string& reason = "",
                                        bool along_minus_x = false) {
    std::vector<MeasureResult> results;
    std::vector<const MeasureConfig*> configs;
    std::map<std::string, std::optional<Real>> values;
    for (const auto& measure : measures) {
        if (measure.analysis_type != analysis) {
            continue;
        }
        configs.push_back(&measure);
        if (!reason.empty()) {
            results.push_back(MeasureResult::failure_result(measure.name, reason));
        } else if (measure.type == MeasureType::PARAM) {
            results.push_back(MeasureResult::failure_result(measure.name, "not evaluated"));
        } else if (along_minus_x) {
            results.push_back(MeasureEngine::evaluate(mirrored(measure), waveforms));
            turn_back(results.back(), measure.type);
        } else {
            results.push_back(MeasureEngine::evaluate(measure, waveforms));
        }
        const MeasureResult& result = results.back();
        values[util::to_upper_copy(measure.name)] =
            result.success ? std::optional<Real>(result.value) : std::nullopt;
    }
    if (!reason.empty()) {
        return results;
    }

    std::unique_ptr<parser::ExpressionEvaluator> evaluator;
    for (std::size_t i = 0; i < configs.size(); ++i) {
        if (configs[i]->type != MeasureType::PARAM) {
            continue;
        }
        if (!evaluator) {
            evaluator = std::make_unique<parser::ExpressionEvaluator>();
            for (const auto& [name, value] : names.parameters) {
                evaluator->set_variable(name, value);
            }
            evaluator->set_functions(names.functions, names.parameters);
        }
        std::string without;
        const std::string expression = with_measures(configs[i]->expression, values, without);
        if (!without.empty()) {
            results[i] = MeasureResult::failure_result(
                configs[i]->name, "it uses the measure " + without + ", which has no value");
            continue;
        }
        try {
            const Real value = evaluator->evaluate(expression);
            if (!std::isfinite(value)) {
                results[i] =
                    MeasureResult::failure_result(configs[i]->name, "its value is not finite");
                continue;
            }
            results[i] = MeasureResult::success_result(configs[i]->name, value);
            values[util::to_upper_copy(configs[i]->name)] = value;
        } catch (const std::exception& e) {
            results[i] = MeasureResult::failure_result(
                configs[i]->name,
                fmt::format("{} cannot be evaluated: {}", configs[i]->expression, e.what()));
        }
    }
    return results;
}

}  // namespace

std::vector<MeasureResult> transient_measures(const std::vector<MeasureConfig>& measures,
                                              const circuit::CircuitGraph& circuit,
                                              const solvers::TransientResult& result,
                                              const MeasureNames& names) {
    if (!has_measures_for(measures, SimMode::TRANSIENT)) return {};
    Waveforms waveforms;
    waveforms.x.reserve(result.timepoints.size());
    for (const auto& point : result.timepoints) {
        waveforms.x.push_back(point.time);
    }
    waveforms.y = [&](const std::string& signal) -> std::optional<std::vector<Real>> {
        const auto output = solvers::output_signal(circuit, signal);
        if (!output) {
            return std::nullopt;
        }
        std::vector<Real> y;
        y.reserve(result.timepoints.size());
        for (const auto& point : result.timepoints) {
            y.push_back(output->value_of(point.node_voltages, point.branch_currents));
        }
        return y;
    };
    waveforms.par = [&](const std::string& text, const std::string&) {
        return WaveformExpression(text, circuit, names).samples(result.timepoints,
            [](const auto& point) { return point.time; });
    };
    return evaluate_all(measures, SimMode::TRANSIENT, waveforms, names);
}

namespace {

// The measures of one sweep of a source, the points [first, last) of a DC
// sweep: x is the swept value, along -x when the values fall
std::vector<MeasureResult> one_sweep_measures(const std::vector<MeasureConfig>& measures,
                                              const circuit::CircuitGraph& circuit,
                                              const std::vector<DCSweepPoint>& points,
                                              std::size_t first, std::size_t last,
                                              const MeasureNames& names) {
    Waveforms waveforms;
    std::string reason;
    bool rises = true, falls = true;
    waveforms.x.reserve(last - first);
    for (std::size_t k = first; k < last; ++k) {
        const DCSweepPoint& point = points[k];
        if (!waveforms.x.empty()) {
            rises = rises && point.sweep_value > waveforms.x.back();
            falls = falls && point.sweep_value < waveforms.x.back();
        }
        waveforms.x.push_back(point.sweep_value);
    }
    // A sweep that falls is measured along -x (mirrored, turn_back)
    const bool along_minus_x = reason.empty() && falls && !rises;
    if (reason.empty() && !rises && !falls) {
        reason = "the values of the sweep neither rise nor fall";
    }
    if (along_minus_x) {
        for (Real& x : waveforms.x) {
            x = -x;
        }
    }
    waveforms.y = [&](const std::string& signal) -> std::optional<std::vector<Real>> {
        const auto output = solvers::output_signal(circuit, signal);
        if (!output) {
            return std::nullopt;
        }
        std::vector<Real> y;
        y.reserve(last - first);
        for (std::size_t k = first; k < last; ++k) {
            y.push_back(output->value_of(points[k].node_voltages, points[k].branch_currents));
        }
        return y;
    };
    waveforms.par = [&](const std::string& text, const std::string&) {
        return WaveformExpression(text, circuit, names).samples(
            std::span(points).subspan(first, last - first), [](const auto&) { return 0.0; });
    };
    return evaluate_all(measures, SimMode::DC, waveforms, names, reason, along_minus_x);
}

}  // namespace

std::vector<MeasureResult> dc_sweep_measures(const std::vector<MeasureConfig>& measures,
                                             const circuit::CircuitGraph& circuit,
                                             const DCSweepResult& result,
                                             const MeasureNames& names) {
    if (!has_measures_for(measures, SimMode::DC)) return {};
    // One inner sweep after another: the points of one value of the outer
    // source follow each other (DCSolver::solve_sweep); a single sweep is one
    std::vector<MeasureResult> all;
    const auto& points = result.points;
    std::size_t first = 0;
    do {
        std::size_t last = first;
        while (last < points.size() &&
               points[last].nested_sweep_value == points[first].nested_sweep_value) {
            ++last;
        }
        for (auto& m : one_sweep_measures(measures, circuit, points, first, last, names)) {
            if (first < points.size()) {
                m.outer_sweep_value = points[first].nested_sweep_value;
            }
            all.push_back(std::move(m));
        }
        first = last;
    } while (first < points.size());
    return all;
}

std::vector<MeasureResult> ac_measures(const std::vector<MeasureConfig>& measures,
                                       const circuit::CircuitGraph& circuit,
                                       const solvers::ACResult& result, const MeasureNames& names) {
    if (!has_measures_for(measures, SimMode::AC)) return {};
    const std::size_t nodes = circuit.num_nodes() - 1;
    Waveforms waveforms;
    waveforms.x.reserve(result.frequency_points.size());
    for (const auto& point : result.frequency_points) {
        waveforms.x.push_back(point.frequency);
    }
    waveforms.y = [&](const std::string& signal) -> std::optional<std::vector<Real>> {
        // vdb(out) is the part "db" of v(out)
        const auto open = signal.find('(');
        if (open == std::string::npos || open == 0) {
            return std::nullopt;
        }
        const auto part = solvers::ac_part_of(signal.substr(0, open));
        const auto output =
            part ? solvers::output_signal(circuit, signal.substr(0, 1) + signal.substr(open))
                 : std::nullopt;
        if (!output) {
            return std::nullopt;
        }
        std::vector<Real> y;
        y.reserve(result.frequency_points.size());
        for (const auto& point : result.frequency_points) {
            y.push_back(solvers::ac_part(output->value_in(point.solution, nodes), *part));
        }
        return y;
    };
    waveforms.par = [&](const std::string& text, const std::string& left) {
        return WaveformExpression(text, circuit, names).small_signal(result, nodes, left);
    };
    return evaluate_all(measures, SimMode::AC, waveforms, names);
}

}  // namespace kirimaspice::measure
