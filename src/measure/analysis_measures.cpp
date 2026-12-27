// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/measure/analysis_measures.cpp
#include "kirimaspice/measure/analysis_measures.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <exception>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>

#include "kirimaspice/measure/measure.hpp"
#include "kirimaspice/util/expression_names.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/output_signal.hpp"
#include "kirimaspice/util/string_utils.hpp"

namespace kirimaspice::measure {

namespace {

/// The signal of a measure of a transient or a DC sweep
std::optional<solvers::OutputSignal> measured_signal(const circuit::CircuitGraph& circuit, const std::string& signal) {
    const auto value = solvers::device_value_signal(circuit, signal);
    return value ? value : solvers::output_signal(circuit, signal);
}

/// The values of a waveform that a command has computed at `count` points from
/// `first` on, or nothing for another signal
std::optional<std::vector<Real>> computed_samples(const ComputedWaveforms& computed, const std::string& signal,
                                                  std::size_t first, std::size_t count) {
    const auto waveform = solvers::computed_waveform(computed, signal);
    if (!waveform) return std::nullopt;
    std::vector<Real> values;
    values.reserve(count);
    for (std::size_t k = first; k < first + count; ++k) values.push_back(waveform->values.at(k).real());
    return values;
}

/// The values of par('<text>') at the points of a transient or a DC sweep
template<class Points, class TimeOf>
std::vector<Real> expression_samples(const std::string& text, const circuit::CircuitGraph& circuit,
                                     const MeasureNames& names, const Points& points, TimeOf time_of) {
    solvers::WaveformExpression expression(text, circuit, names.parameters, names.functions);
    std::vector<Real> values;
    values.reserve(points.size());
    for (const auto& point : points) {
        const Real value = expression.value_at(point, time_of(point));
        if (!std::isfinite(value)) throw std::runtime_error("non-finite waveform value");
        values.push_back(value);
    }
    return values;
}

bool has_measures_for(const std::vector<MeasureConfig>& measures, SimMode mode) {
    return std::any_of(measures.begin(), measures.end(),
                       [mode](const auto& m) { return m.analysis_type == mode; });
}

/// A measure as a PARAM sees it: its value, or why it has none
struct NamedValue {
    std::optional<Real> value;
    std::string without = "which has no value";
};

/// The measures by their names in upper case
using NamedValues = std::map<std::string, NamedValue>;

/// Calls `use` for each name in the expression of a PARAM that may be that
/// of a measure: not a function's, and no node in V() or source in I()
void for_each_name(const std::string& expression, const std::function<void(const std::string&)>& use) {
    util::substitute_names(expression, [&](const std::string& name) -> std::optional<std::string> {
        use(name);
        return std::nullopt;
    });
}

/// Evaluates PARAM measures one after the other
class ParamEvaluator {
public:
    explicit ParamEvaluator(const MeasureNames& names) : names_(names) {}

    /// Each name that `measure_of` gives is written as its value, so that a
    /// measure hides a parameter or a constant of its name (a measure named e)
    MeasureResult operator()(const MeasureConfig& measure,
                             const std::function<std::optional<NamedValue>(const std::string&)>& measure_of) {
        std::string without;
        const std::string expression = util::substitute_parameter_names(
            measure.expression, [&](const std::string& name) -> std::optional<Real> {
                const auto found = measure_of(name);
                if (!found) return std::nullopt;
                if (!found->value && without.empty()) {
                    without = fmt::format("it uses the measure {}, {}", name, found->without);
                }
                return found->value;
            });
        if (!without.empty()) return MeasureResult::failure_result(measure.name, without);
        if (!evaluator_) {
            evaluator_ = std::make_unique<parser::ExpressionEvaluator>();
            for (const auto& [name, value] : names_.parameters) evaluator_->set_variable(name, value);
            evaluator_->set_functions(names_.functions, names_.parameters);
        }
        try {
            const Real value = evaluator_->evaluate(expression);
            if (!std::isfinite(value)) return MeasureResult::failure_result(measure.name, "its value is not finite");
            return MeasureResult::success_result(measure.name, value);
        } catch (const std::exception& e) {
            return MeasureResult::failure_result(
                measure.name, fmt::format("{} cannot be evaluated: {}", measure.expression, e.what()));
        }
    }

private:
    const MeasureNames& names_;
    std::unique_ptr<parser::ExpressionEvaluator> evaluator_;
};

std::optional<NamedValue> value_named(const NamedValues& values, const std::string& name) {
    const auto found = values.find(util::to_upper_copy(name));
    return found == values.end() ? std::nullopt : std::optional(found->second);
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
    if (type == MeasureType::WHEN || type == MeasureType::TRIG_TARG || type == MeasureType::INTEG ||
        type == MeasureType::MAX_AT || type == MeasureType::MIN_AT) {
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

/// What measures are evaluated on; with `reason`, each fails with it. With
/// `along_minus_x` the waveforms hold -x of a sweep that falls (mirrored, turn_back).
struct Axis {
    Waveforms waveforms;
    std::string reason = {};
    bool along_minus_x = false;

    /// Takes x as it rises, or along -x
    /// @param what for the message when it does neither
    void set(std::vector<Real> x, const std::string& what) {
        const bool rises = std::ranges::adjacent_find(x, std::less_equal{}, std::negate{}) == x.end();
        const bool falls = std::ranges::adjacent_find(x, std::less_equal{}) == x.end();
        along_minus_x = falls && !rises;
        if (!rises && !falls) reason = fmt::format("the values of {} neither rise nor fall", what);
        if (along_minus_x) std::ranges::transform(x, x.begin(), std::negate{});
        waveforms.x = std::move(x);
    }
};

/// The measures of one analysis, each on its axis. The PARAM measures, and those with a value that
/// names other measures, come last, in the order of the netlist, and take the
/// values as they are reported.
std::vector<MeasureResult> evaluate_all(const std::vector<MeasureConfig>& measures,
                                        SimMode analysis, const MeasureNames& names,
                                        const std::function<const Axis&(const MeasureConfig&)>& axis_of) {
    std::vector<MeasureResult> results;
    std::vector<const MeasureConfig*> configs;
    NamedValues values;
    const auto on_waveforms = [&](const MeasureConfig& measure) {
        const Axis& axis = axis_of(measure);
        MeasureResult result = MeasureEngine::evaluate(axis.along_minus_x ? mirrored(measure) : measure, axis.waveforms);
        if (axis.along_minus_x) turn_back(result, measure.type);
        return result;
    };
    const auto comes_last = [](const MeasureConfig& measure) {
        return measure.type == MeasureType::PARAM || !measure.computed.empty();
    };
    for (const auto& measure : measures) {
        if (measure.analysis_type != analysis || measure.combined) {
            continue;
        }
        configs.push_back(&measure);
        if (const auto& reason = axis_of(measure).reason; !reason.empty()) {
            results.push_back(MeasureResult::failure_result(measure.name, reason));
        } else if (comes_last(measure)) {
            results.push_back(MeasureResult::failure_result(measure.name, "not evaluated"));
        } else {
            results.push_back(on_waveforms(measure));
        }
        const MeasureResult& result = results.back();
        values[util::to_upper_copy(measure.name)].value =
            result.success ? std::optional<Real>(result.value) : std::nullopt;
    }

    ParamEvaluator evaluate(names);
    for (std::size_t i = 0; i < configs.size(); ++i) {
        if (!comes_last(*configs[i]) || !axis_of(*configs[i]).reason.empty()) {
            continue;
        }
        const auto measured = [&](const std::string& name) { return value_named(values, name); };
        if (configs[i]->type == MeasureType::PARAM) {
            results[i] = evaluate(*configs[i], measured);
        } else {
            MeasureConfig measure = *configs[i], param;
            param.name = measure.name;
            std::optional<MeasureResult> failed;
            for (const auto& [expression, set] : measure.computed) {
                param.expression = expression;
                const MeasureResult value = evaluate(param, measured);
                if (!value.success) {
                    failed = value;
                    break;
                }
                set(measure, value.value);
            }
            results[i] = failed ? *failed : on_waveforms(measure);
        }
        if (results[i].success) {
            values[util::to_upper_copy(configs[i]->name)].value = results[i].value;
        }
    }
    return results;
}

/// The measures that a name in a PARAM of `analysis` may mean: those of that
/// analysis, or else those of the others
std::vector<const MeasureConfig*> measures_named(const std::vector<MeasureConfig>& measures,
                                                 const std::string& name, SimMode analysis) {
    std::vector<const MeasureConfig*> own, others;
    for (const auto& measure : measures) {
        if (util::equals_icase(measure.name, name)) {
            (measure.analysis_type == analysis ? own : others).push_back(&measure);
        }
    }
    return own.empty() ? others : own;
}

}  // namespace

std::vector<MeasureResult> transient_measures(const std::vector<MeasureConfig>& measures,
                                              const circuit::CircuitGraph& circuit,
                                              const solvers::TransientResult& result,
                                              const MeasureNames& names, const ComputedWaveforms& computed) {
    if (!has_measures_for(measures, SimMode::TRANSIENT)) return {};
    Waveforms waveforms;
    waveforms.x.reserve(result.timepoints.size());
    for (const auto& point : result.timepoints) {
        waveforms.x.push_back(point.time);
    }
    waveforms.y = [&](const std::string& signal) -> std::optional<std::vector<Real>> {
        if (auto values = computed_samples(computed, signal, 0, result.timepoints.size())) return values;
        const auto output = measured_signal(circuit, signal);
        if (!output) {
            return std::nullopt;
        }
        std::vector<Real> y;
        y.reserve(result.timepoints.size());
        for (const auto& point : result.timepoints) {
            y.push_back(output->value_at(point));
        }
        return y;
    };
    waveforms.par = [&](const std::string& text, const std::string&) {
        return expression_samples(text, circuit, names, result.timepoints, [](const auto& point) { return point.time; });
    };
    const Axis axis{std::move(waveforms)};
    return evaluate_all(measures, SimMode::TRANSIENT, names, [&](const auto&) -> const Axis& { return axis; });
}

namespace {

// The measures of one sweep of a source, the points [first, last) of a DC
// sweep: x is the swept value, along -x when the values fall
std::vector<MeasureResult> one_sweep_measures(const std::vector<MeasureConfig>& measures,
                                              const circuit::CircuitGraph& circuit,
                                              const std::vector<DCSweepPoint>& points,
                                              std::size_t first, std::size_t last,
                                              const MeasureNames& names, const ComputedWaveforms& computed) {
    Axis axis;
    std::vector<Real> x;
    x.reserve(last - first);
    for (std::size_t k = first; k < last; ++k) x.push_back(points[k].sweep_value);
    axis.set(std::move(x), "the sweep");
    Waveforms& waveforms = axis.waveforms;
    waveforms.y = [&](const std::string& signal) -> std::optional<std::vector<Real>> {
        if (auto values = computed_samples(computed, signal, first, last - first)) return values;
        const auto output = measured_signal(circuit, signal);
        if (!output) {
            return std::nullopt;
        }
        std::vector<Real> y;
        y.reserve(last - first);
        for (std::size_t k = first; k < last; ++k) {
            y.push_back(output->value_at(points[k]));
        }
        return y;
    };
    waveforms.par = [&](const std::string& text, const std::string&) {
        return expression_samples(text, circuit, names, std::span(points).subspan(first, last - first),
                                  [](const auto&) { return 0.0; });
    };
    return evaluate_all(measures, SimMode::DC, names, [&](const auto&) -> const Axis& { return axis; });
}

}  // namespace

std::vector<MeasureResult> dc_sweep_measures(const std::vector<MeasureConfig>& measures,
                                             const circuit::CircuitGraph& circuit,
                                             const DCSweepResult& result,
                                             const MeasureNames& names, const ComputedWaveforms& computed) {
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
        for (auto& m : one_sweep_measures(measures, circuit, points, first, last, names, computed)) {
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
                                       const solvers::ACResult& result, const MeasureNames& names,
                                       const ComputedWaveforms& computed) {
    if (!has_measures_for(measures, SimMode::AC)) return {};
    const std::size_t nodes = circuit.num_nodes() - 1;
    Waveforms waveforms;
    waveforms.x.reserve(result.frequency_points.size());
    for (const auto& point : result.frequency_points) {
        waveforms.x.push_back(point.frequency);
    }
    waveforms.y = [&](const std::string& signal) -> std::optional<std::vector<Real>> {
        if (auto values = computed_samples(computed, signal, 0, result.frequency_points.size())) return values;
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
        const auto part = solvers::ac_part_of(left.substr(0, left.find('(')));
        if (!part) throw std::runtime_error("unknown AC signal component");
        solvers::WaveformExpression expression(text, circuit, names.parameters, names.functions);
        expression.linearize(result.operating_point, nodes);
        std::vector<Real> values;
        values.reserve(result.frequency_points.size());
        for (const auto& point : result.frequency_points) {
            values.push_back(solvers::ac_part(expression.value_in(point.solution, nodes), *part));
        }
        return values;
    };
    const Axis axis{std::move(waveforms)};
    return evaluate_all(measures, SimMode::AC, names, [&](const auto&) -> const Axis& { return axis; });
}

std::vector<MeasureResult> command_measures(const std::vector<MeasureConfig>& measures, const MeasureNames& names,
                                            const ComputedWaveforms& computed) {
    if (measures.empty()) return {};
    std::map<const WaveformScale*, Axis> axes;
    for (const auto& measure : measures) {
        const auto& over = *measure.over;
        auto& axis = axes[&over];
        if (axis.waveforms.y) continue;
        axis.set(over.x, over.name);
        axis.waveforms.y = [&](const std::string& signal) { return computed_samples(computed, signal, 0, over.x.size()); };
        axis.waveforms.par = [](const std::string&, const std::string&) -> std::vector<Real> {
            throw std::runtime_error("the commands compute expressions before the measure");
        };
    }
    return evaluate_all(measures, measures.front().analysis_type, names,
                        [&](const auto& measure) -> const Axis& { return axes.at(measure.over.get()); });
}

void mark_combined_measures(std::vector<MeasureConfig>& measures) {
    for (bool changed = true; changed;) {
        changed = false;
        for (auto& measure : measures) {
            if (measure.type != MeasureType::PARAM || measure.combined) continue;
            for_each_name(measure.expression, [&](const std::string& name) {
                for (const auto* named : measures_named(measures, name, measure.analysis_type)) {
                    if (named->analysis_type != measure.analysis_type || named->combined) measure.combined = true;
                }
            });
            changed = changed || measure.combined;
        }
    }
}

std::set<SimMode> analyses_needed(const std::vector<MeasureConfig>& measures, const MeasureConfig& combined) {
    std::set<SimMode> analyses;
    std::set<const MeasureConfig*> seen;
    const std::function<void(const MeasureConfig&)> follow = [&](const MeasureConfig& measure) {
        if (!seen.insert(&measure).second) return;
        if (!measure.combined) {
            analyses.insert(measure.analysis_type);
            return;
        }
        for_each_name(measure.expression, [&](const std::string& name) {
            for (const auto* named : measures_named(measures, name, measure.analysis_type)) follow(*named);
        });
    };
    follow(combined);
    return analyses;
}

std::vector<MeasureResult> combined_measures(const std::vector<MeasureConfig>& measures,
                                             const std::map<SimMode, std::vector<MeasureResult>>& measured,
                                             const MeasureNames& names) {
    std::vector<MeasureResult> results;
    if (std::ranges::none_of(measures, &MeasureConfig::combined)) return results;
    std::map<SimMode, NamedValues> values;
    for (const auto& measure : measures) values[measure.analysis_type][util::to_upper_copy(measure.name)];
    for (const auto& [analysis, given] : measured) {
        std::map<std::string, Real> outer;  // where a nested sweep gave the value
        for (const auto& result : given) {
            const std::string name = util::to_upper_copy(result.name);
            NamedValue& named = values[analysis][name];
            if (result.outer_sweep_value && !outer.emplace(name, *result.outer_sweep_value).second) {
                named = {std::nullopt, "of which the nested sweep gives several values"};
            } else {
                named = {result.success ? std::optional(result.value) : std::nullopt};
            }
        }
    }
    ParamEvaluator evaluate(names);
    for (const auto& measure : measures) {
        if (!measure.combined) continue;
        results.push_back(evaluate(measure, [&](const std::string& name) -> std::optional<NamedValue> {
            if (const auto own = value_named(values[measure.analysis_type], name)) return own;
            std::optional<NamedValue> found;
            for (const auto& [analysis, given] : values) {
                const auto here = value_named(given, name);
                if (here && found) return NamedValue{std::nullopt, "which two other analyses have"};
                if (here) found = here;
            }
            return found;
        }));
        if (results.back().success) {
            values[measure.analysis_type][util::to_upper_copy(measure.name)] = {results.back().value};
        }
    }
    return results;
}

}  // namespace kirimaspice::measure
