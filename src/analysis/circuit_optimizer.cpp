// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/analysis/circuit_optimizer.cpp
#include "kirimaspice/analysis/circuit_optimizer.hpp"

#include <fmt/format.h>
#include <spdlog/spdlog.h>

#include <nlopt.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace kirimaspice::analysis {

namespace {

using Algorithm = OptimizerConfig::Algorithm;

SimMode mode_of(OptimizerConfig::AnalysisType type) {
    return type == OptimizerConfig::AnalysisType::DC     ? SimMode::DC
           : type == OptimizerConfig::AnalysisType::TRAN ? SimMode::TRANSIENT
                                                         : SimMode::AC;
}

nlopt::algorithm nlopt_algorithm(Algorithm algorithm) {
    switch (algorithm) {
        case Algorithm::BOBYQA: return nlopt::LN_BOBYQA;
        case Algorithm::SLSQP: return nlopt::LD_SLSQP;
        case Algorithm::NELDERMEAD: return nlopt::LN_NELDERMEAD;
        case Algorithm::COBYLA: break;
    }
    return nlopt::LN_COBYLA;
}

// The configuration of a circuit in memory with the analysis of the
// optimizer in place of its own
SimulationConfig with_analysis(SimulationConfig config) {
    const auto& optimizer = config.optimizer;
    if (optimizer.analysis_type == OptimizerConfig::AnalysisType::TRAN) {
        config.tran_requested = true;
        config.transient.start_time = optimizer.tran_start;
        config.transient.end_time = optimizer.tran_stop;
        config.transient.initial_step = optimizer.tran_step;
    } else if (optimizer.analysis_type == OptimizerConfig::AnalysisType::AC) {
        config.ac_requested = true;
        config.ac.sweep_type = SimulationConfig::AC::SweepType::DEC;
        config.ac.start_freq = optimizer.ac_start_freq;
        config.ac.stop_freq = optimizer.ac_stop_freq;
        config.ac.num_points = optimizer.ac_points_per_decade;
    }
    return config;
}

}  // namespace

// The search runs in the parameters themselves, or for SLSQP in the
// parameters scaled to their bounds, u = (x - lower) / (upper - lower), and
// with the objective over its initial size. SLSQP starts with a step of the
// size of the slope: a resistance of 3 kohm, unscaled, moved by 0.19 milliohm
// for an objective of volts, a delay of 1 ns, unscaled, did not move its
// parameter at all, and the tolerances then took the search for finished
// (measured with NLopt 2.11.0).
struct CircuitOptimizer::Function {
    CircuitOptimizer* optimizer;
    std::vector<Real> offset, scale;
    Real size = 1.0;        ///< What the value is divided by
    std::size_t index = 0;  ///< Which of values_at

    std::vector<Real> parameters(const std::vector<double>& u) const {
        std::vector<Real> x(u.size());
        for (std::size_t i = 0; i < u.size(); ++i) x[i] = offset[i] + u[i] * scale[i];
        return x;
    }

    static double call(const std::vector<double>& u, std::vector<double>& gradient, void* data) {
        const auto& f = *static_cast<const Function*>(data);
        const auto x = f.parameters(u);
        Real value = f.optimizer->values_at(x)[f.index];
        // A point where the circuit gives no objective is worse than every
        // other: by a finite amount, since the algorithms fit planes and
        // parabolas to the values
        if (!std::isfinite(value)) value = 2.0 * f.optimizer->highest_ - f.optimizer->lowest_ + f.size;
        value /= f.size;
        if (!gradient.empty()) {
            const auto& row = f.optimizer->gradients_at(x)[f.index];
            for (std::size_t i = 0; i < gradient.size(); ++i) gradient[i] = row[i] * f.scale[i] / f.size;
        }
        return value;
    }
};

CircuitOptimizer::CircuitOptimizer(circuit::CircuitGraph& circuit, const SimulationConfig& config)
    : own_config_(with_analysis(config)),
      evaluator_(circuit, *own_config_),
      config_(config.optimizer),
      signals_(mode_of(config.optimizer.analysis_type)) {}

CircuitOptimizer::CircuitOptimizer(NetlistRunRequest request, const OptimizerConfig& config)
    : evaluator_(std::move(request)), config_(config), signals_(mode_of(config.analysis_type)) {}

OutputEvaluator::Values CircuitOptimizer::named(const std::vector<Real>& x) const {
    OutputEvaluator::Values values;
    for (std::size_t i = 0; i < x.size(); ++i) values[config_.parameters[i].parameter_name] = x[i];
    return values;
}

std::vector<Real> CircuitOptimizer::evaluate(const std::vector<Real>& x) {
    ++num_evaluations_;
    std::vector<Real> outputs;
    try {
        outputs = evaluator_(named(x), signals_, outputs_);
    } catch (const std::exception& e) {
        last_error_ = e.what();
        spdlog::debug("Optimization, evaluation {}: {}", num_evaluations_, e.what());
        std::vector<Real> none(1 + limits_.size(), 1.0);
        none[0] = std::numeric_limits<Real>::infinity();
        return none;
    }
    std::vector<Real> values{outputs[0]};
    if (config_.objective == OptimizerConfig::Objective::MAXIMIZE) {
        values[0] = -outputs[0];
    } else if (config_.objective == OptimizerConfig::Objective::TARGET) {
        values[0] = (outputs[0] - config_.target) * (outputs[0] - config_.target);
    }
    for (const auto& limit : limits_) {
        values.push_back(limit.sign * (outputs[limit.output] - limit.bound) / limit.scale);
    }
    return values;
}

const std::vector<Real>& CircuitOptimizer::values_at(const std::vector<Real>& x) {
    if (x != last_x_) {
        last_values_ = evaluate(x);
        last_x_ = x;
        if (std::isfinite(last_values_[0])) {
            highest_ = std::max(highest_, last_values_[0]);
            lowest_ = std::min(lowest_, last_values_[0]);
        }
    }
    return last_values_;
}

const std::vector<std::vector<Real>>& CircuitOptimizer::gradients_at(const std::vector<Real>& x) {
    if (x == gradient_x_) return last_gradients_;
    const auto here = values_at(x);
    gradient_x_ = x;
    last_gradients_.assign(here.size(), std::vector<Real>(x.size(), 0.0));
    if (!std::isfinite(here[0])) return last_gradients_;  // no slope where the circuit has no solution
    for (std::size_t i = 0; i < x.size(); ++i) {
        const auto& parameter = config_.parameters[i];
        // The step is relative to the parameter, or to its range where the
        // parameter is 0
        const Real size = x[i] != 0.0 ? std::abs(x[i]) : parameter.upper_bound - parameter.lower_bound;
        const Real step = kGradientStep * (std::isfinite(size) ? size : 1.0);
        // The two points of the difference stay within the bounds, and one
        // that has no solution gives way to the point itself
        auto at = [&](Real& moved) {
            if (moved == x[i]) return here;
            auto point = x;
            point[i] = moved;
            auto values = evaluate(point);
            if (std::isfinite(values[0])) return values;
            moved = x[i];
            return here;
        };
        Real up = std::min(x[i] + step, parameter.upper_bound);
        Real down = std::max(x[i] - step, parameter.lower_bound);
        const auto above = at(up);
        const auto below = at(down);
        for (std::size_t k = 0; up > down && k < here.size(); ++k) {
            last_gradients_[k][i] = (above[k] - below[k]) / (up - down);
        }
    }
    return last_gradients_;
}

OptimizerResult CircuitOptimizer::optimize() {
    const std::size_t n = config_.parameters.size();
    if (n == 0) throw std::invalid_argument("the optimization has no parameters");
    const bool takes_constraints =
        config_.algorithm == Algorithm::COBYLA || config_.algorithm == Algorithm::SLSQP;
    if (!config_.constraints.empty() && !takes_constraints) {
        throw std::invalid_argument("constraints need the algorithm COBYLA or SLSQP");
    }
    std::vector<std::string> names;
    for (const auto& parameter : config_.parameters) names.push_back(parameter.parameter_name);
    (void)evaluator_.values_of(names);  // an unknown name is an error here

    outputs_ = {config_.objective_measure};
    limits_.clear();
    for (const auto& constraint : config_.constraints) {
        const Real low = constraint.lower_bound, high = constraint.upper_bound;
        const Real range = std::isfinite(high - low) && high > low ? high - low : 1.0;
        for (const auto& [sign, bound] : {std::pair{-1.0, low}, std::pair{1.0, high}}) {
            if (std::isfinite(bound)) {
                limits_.push_back({outputs_.size(), sign, bound, bound != 0.0 ? std::abs(bound) : range});
            }
        }
        outputs_.push_back(constraint.measure_name);
    }
    num_evaluations_ = 0;
    last_x_.clear();
    gradient_x_.clear();

    Function function{this, std::vector<Real>(n, 0.0), std::vector<Real>(n, 1.0)};
    std::vector<double> u(n), lower(n), upper(n);
    for (std::size_t i = 0; i < n; ++i) {
        const auto& parameter = config_.parameters[i];
        const Real range = parameter.upper_bound - parameter.lower_bound;
        if (config_.algorithm == Algorithm::SLSQP && std::isfinite(range) && range > 0.0) {
            function.offset[i] = parameter.lower_bound;
            function.scale[i] = range;
        }
        auto scaled = [&](Real x) { return (x - function.offset[i]) / function.scale[i]; };
        lower[i] = scaled(parameter.lower_bound);
        upper[i] = scaled(parameter.upper_bound);
        u[i] = scaled(std::clamp(parameter.initial_value, parameter.lower_bound, parameter.upper_bound));
    }
    const Real initial = values_at(function.parameters(u))[0];
    if (!std::isfinite(initial)) {
        throw std::invalid_argument(fmt::format("the initial values give no objective: {}", last_error_));
    }

    nlopt::opt search(nlopt_algorithm(config_.algorithm), static_cast<unsigned>(n));
    search.set_lower_bounds(lower);
    search.set_upper_bounds(upper);
    search.set_min_objective(Function::call, &function);
    std::vector<Function> constraints(limits_.size(), function);
    if (initial != 0.0) function.size = std::abs(initial);
    highest_ = lowest_ = initial;
    for (std::size_t k = 0; k < limits_.size(); ++k) {
        constraints[k].index = k + 1;
        search.add_inequality_constraint(Function::call, &constraints[k], 0.01 * kConstraintTolerance);
    }
    if (config_.algorithm == Algorithm::BOBYQA || config_.algorithm == Algorithm::NELDERMEAD) {
        // The first trust region or simplex: a tenth of the range
        std::vector<double> step(n);
        for (std::size_t i = 0; i < n; ++i) step[i] = 0.1 * (upper[i] - lower[i]);
        search.set_initial_step(step);
    }
    const auto& tolerances = config_.tolerances;
    search.set_xtol_rel(tolerances.xtol_rel);
    if (tolerances.xtol_abs > 0.0) {
        std::vector<double> xtol(n);
        for (std::size_t i = 0; i < n; ++i) xtol[i] = tolerances.xtol_abs / function.scale[i];
        search.set_xtol_abs(xtol);
    }
    search.set_ftol_rel(tolerances.ftol_rel);
    if (tolerances.ftol_abs > 0.0) search.set_ftol_abs(tolerances.ftol_abs / function.size);
    // max_evaluations counts solves of the circuit. NLopt counts the points
    // of the search, each of which takes its own solve and, for a gradient,
    // up to two more per parameter (gradients_at).
    const std::size_t solves = config_.algorithm == Algorithm::SLSQP ? 1 + 2 * n : 1;
    search.set_maxeval(static_cast<int>(std::max<std::size_t>(1, config_.max_evaluations / solves)));
    if (config_.max_time > 0.0) search.set_maxtime(config_.max_time);

    OptimizerResult result;
    try {
        double minimum = 0.0;
        switch (search.optimize(u, minimum)) {
            case nlopt::MAXEVAL_REACHED: result.message = "stopped at the limit of evaluations"; break;
            case nlopt::MAXTIME_REACHED: result.message = "stopped at the limit of time"; break;
            default: result.message = "converged"; break;
        }
    } catch (const nlopt::roundoff_limited&) {  // u is the best point found
        result.message = "converged as far as the rounding allows";
    }

    const auto x = function.parameters(u);
    const auto values = values_at(x);
    const auto outputs = std::isfinite(values[0]) ? evaluator_(named(x), signals_, outputs_) : std::vector<Real>{};
    evaluator_.set(named(x));
    result.optimal_parameters = named(x);
    result.optimal_value = values[0];
    result.num_evaluations = num_evaluations_;
    result.num_iterations = static_cast<std::uint32_t>(search.get_numevals());
    if (outputs.empty()) {
        result.message = last_error_;
        return result;
    }
    result.objective_value = outputs[0];
    result.constraint_values.assign(outputs.begin() + 1, outputs.end());
    result.success = std::all_of(values.begin() + 1, values.end(),
                                 [](Real excess) { return excess <= kConstraintTolerance; });
    if (!result.success) result.message = "no values within the bounds meet the constraints";
    return result;
}

}  // namespace kirimaspice::analysis
