// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/devices/behavioral_source.cpp
#include "kirimaspice/devices/behavioral_source.hpp"
#include "kirimaspice/util/partial_derivative.hpp"
#include <spdlog/spdlog.h>
#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace kirimaspice::devices {

BehavioralSource::BehavioralSource(
    DeviceId id, const std::string& name,
    NodeId np, NodeId nn,
    BehavioralSourceType type,
    const std::string& expression,
    ExpressionEvaluator evaluator,
    std::vector<NodeId> controlling_nodes,
    std::vector<std::string> controlling_sources
)
    : Device(id, name, DeviceType::BEHAVIORAL_SOURCE)
    , nodes_({np, nn})
    , type_(type)
    , expression_(expression)
    , evaluator_(std::move(evaluator))
    , branch_id_(INVALID_BRANCH)
    , current_time_(0.0)
    , controlling_sources_(std::move(controlling_sources))
{
    for (const NodeId node : controlling_nodes) {
        if (node != NODE_GND &&
            std::find(controlling_nodes_.begin(), controlling_nodes_.end(), node) ==
                controlling_nodes_.end()) {
            controlling_nodes_.push_back(node);
        }
    }
    spdlog::debug("BehavioralSource '{}': type={}, expr='{}'",
                 name, (type == BehavioralSourceType::VOLTAGE ? "V" : "I"), expression);
}

void BehavioralSource::set_scaling(Real multiplier, const ValueScaling& coefficients, bool reciprocal) {
    multiplier_ = multiplier;
    coefficients_ = coefficients;
    reciprocal_ = reciprocal;
    factor_ = multiplier;
}

void BehavioralSource::set_temperature(Real kelvin) {
    const Real factor = coefficients_.at(kelvin, name());
    factor_ = multiplier_ * (reciprocal_ ? 1.0 / factor : factor);
}

void BehavioralSource::set_differentiated(std::vector<ExpressionEvaluator> arguments) {
    differentiated_ = std::move(arguments);
    histories_.assign(differentiated_.size(), {});
    saved_histories_ = histories_;
}

Real BehavioralSource::evaluate_part(std::size_t part, Moment moment, const DenseVector& x, std::size_t num_nodes,
                                     const std::vector<Real>& rates) const {
    const bool whole = part == differentiated_.size();
    const auto& evaluator = whole ? evaluator_ : differentiated_[part];
    // Check if evaluator is valid before calling
    if (!evaluator) {
        spdlog::error("BehavioralSource '{}': evaluator is not set", name());
        return 0.0;  // Fallback to zero
    }
    if (controlling_branches_.size() != controlling_sources_.size()) {
        throw std::runtime_error(fmt::format(
            "BehavioralSource '{}': the currents its expression reads have no branches", name()));
    }
    const std::lock_guard one_at_a_time(evaluation_);
    try {
        const Real celsius = circuit_temperature() - 273.15;
        const Real value = evaluator({moment, celsius, x, num_nodes, controlling_branches_, rates});
        return whole ? factor_ * value : value;
    } catch (const std::exception& e) {
        throw ExpressionEvaluationError(
            fmt::format("{}: the expression failed at {}: {}", name(),
                        moment.hertz != 0.0 ? fmt::format("HERTZ = {}", moment.hertz)
                                            : fmt::format("TIME = {}", moment.time), e.what()));
    }
}

std::vector<Real> BehavioralSource::evaluate_parts(Real time, const DenseVector& x, std::size_t num_nodes,
                                                   const Steps& steps) const {
    std::vector<Real> values, rates(differentiated_.size(), 0.0);
    for (std::size_t part = 0; part <= differentiated_.size(); ++part) {
        values.push_back(evaluate_part(part, {.time = time}, x, num_nodes, rates));
        if (part < steps.size()) rates[part] = steps[part].g * values.back() + steps[part].i_eq;
    }
    return values;
}

Real BehavioralSource::evaluate_expression(Real time, const DenseVector& x, std::size_t num_nodes,
                                           const Steps& steps) const {
    if (steps.empty()) {
        return evaluate_part(differentiated_.size(), {.time = time}, x, num_nodes, std::vector<Real>(differentiated_.size()));
    }
    return evaluate_parts(time, x, num_nodes, steps).back();
}

template <typename Use>
void BehavioralSource::for_each_unknown(std::size_t num_nodes, Use use) const {
    for (const NodeId node : controlling_nodes_) use(static_cast<std::size_t>(node - 1), 1.0);
    for (const BranchId branch : controlling_branches_) use(num_nodes + static_cast<std::size_t>(branch), 1e-3);
}

BehavioralSource::Linearization BehavioralSource::linearize(
    Real time, const DenseVector& unknowns, std::size_t num_nodes, const Steps& steps) const {
    Linearization lin;
    lin.value = evaluate_expression(time, unknowns, num_nodes, steps);
    lin.norton = lin.value;
    const bool constant = controlling_nodes_.empty() && controlling_branches_.empty();
    const bool beside = !constant && !std::isfinite(lin.value);
    if (beside != beside_iterate_) beside_iterate_ = beside;
    if (constant && std::isfinite(lin.value)) {
        return lin;
    }
    DenseVector x = unknowns;
    if (beside) {
        // Each unknown by a step of its own, so that no difference stays 0
        Real step = 1e-6;
        for_each_unknown(num_nodes, [&](std::size_t k, Real unit) {
            if (k < x.size()) x[k] += step * unit;
            step += 1e-6;
        });
        lin.value = evaluate_expression(time, x, num_nodes, steps);
        lin.norton = lin.value;
    }
    if (reads_frequency_ && !std::isfinite(lin.value) &&
        std::isfinite(evaluate_part(differentiated_.size(), {.time = time, .hertz = 1.0}, x, num_nodes,
                                    std::vector<Real>(differentiated_.size())))) {
        throw ExpressionEvaluationError(fmt::format(
            "{}: the expression has no finite value at HERTZ = 0, where the operating point is taken", name()));
    }
    for_each_unknown(num_nodes, [&](std::size_t k, Real unit) {
        if (k >= x.size()) {
            return;
        }
        const Real v = x[k];
        const Real derivative = util::partial_derivative(x[k], unit, [&] {
            return evaluate_expression(time, x, num_nodes, steps);
        });
        if (derivative != 0.0 && std::isfinite(derivative)) {
            lin.derivatives.emplace_back(static_cast<int>(k), derivative);
            lin.norton -= derivative * v;
        }
    });
    return lin;
}

std::vector<std::pair<int, Complex>> BehavioralSource::small_signal(const DenseVector& dc_solution,
                                                                    std::size_t num_nodes, Real omega) const {
    // Each part changes with the unknown itself, and with the ddt() before it
    // by jw times the change of their arguments
    const Moment moment{.hertz = omega / (2.0 * std::numbers::pi)};
    DenseVector x = dc_solution;
    const std::size_t parts = differentiated_.size() + 1;
    std::vector<Real> rates(differentiated_.size(), 0.0);
    std::vector<std::vector<Real>> by_rate(parts);
    for (std::size_t part = 0; part < parts; ++part) {
        for (std::size_t k = 0; k < std::min(part, rates.size()); ++k) {
            by_rate[part].push_back(util::partial_derivative(rates[k], 1.0, [&] {
                return evaluate_part(part, moment, x, num_nodes, rates);
            }));
        }
    }
    std::vector<std::pair<int, Complex>> result;
    for_each_unknown(num_nodes, [&](std::size_t column, Real unit) {
        if (column >= x.size()) return;
        std::vector<Complex> change;
        for (std::size_t part = 0; part < parts; ++part) {
            change.emplace_back(util::partial_derivative(x[column], unit, [&] {
                return evaluate_part(part, moment, x, num_nodes, rates);
            }));
            for (std::size_t k = 0; k < by_rate[part].size(); ++k) {
                change.back() += by_rate[part][k] * Complex(0.0, omega) * change[k];
            }
        }
        const Complex d = change.back();
        if (d != Complex() && std::isfinite(d.real()) && std::isfinite(d.imag())) {
            result.emplace_back(static_cast<int>(column), d);
        }
    });
    return result;
}

std::vector<std::size_t> BehavioralSource::unknowns_read(std::size_t num_nodes) const {
    std::vector<std::size_t> places;
    for_each_unknown(num_nodes, [&](std::size_t k, Real) { places.push_back(k); });
    return places;
}

std::optional<std::string> BehavioralSource::missing_in_ac_stamps(const DenseVector& at,
                                                                 std::size_t num_nodes) const {
    if (reads_frequency_) return "an expression without HERTZ";
    const std::string needed = "an expression that is linear in its ddt(), without a product of two or one inside another";
    // Beside the given voltages, so that no factor of a ddt() is 0 by chance
    DenseVector x = at;
    Real move = 1e-3;
    for_each_unknown(num_nodes, [&](std::size_t k, Real unit) { x[k] += (move += 0.6e-3) * unit; });
    const std::size_t count = differentiated_.size();
    for (std::size_t part = 0; part <= count; ++part) {
        // The change of the part's value when the ddt() have some values
        const auto at_rates = [&](Real size) {
            std::vector<Real> rates;
            for (std::size_t k = 0; k < count; ++k) rates.push_back(size * (1.0 + 0.3 * static_cast<Real>(k)));
            return evaluate_part(part, {}, x, num_nodes, rates);
        };
        const Real still = at_rates(0.0);
        for (Real size = 1.0; count > 0 && size < 1e13; size *= 1e3) {
            const Real change = at_rates(size) - still;
            const Real back = at_rates(-size) - still, twice = at_rates(2.0 * size) - still;
            if (part < count && change != 0.0) return needed;
            const Real rounding = 1e-6 * std::abs(change) + 1e-14 * std::abs(still);
            if (!(std::abs(change + back) <= rounding && std::abs(twice - 2.0 * change) <= 2.0 * rounding)) return needed;
        }
    }
    return std::nullopt;
}

void BehavioralSource::reset_state() {
    for (auto& history : histories_) history.reset();
    saved_histories_ = histories_;
}

void BehavioralSource::accept_solution(const DenseVector& node_voltages) {
    std::vector<Real> arguments;
    append_charges(node_voltages, arguments);
    for (std::size_t k = 0; k < histories_.size(); ++k) histories_[k].accept(arguments[k]);
}

void BehavioralSource::append_charges(const DenseVector& node_voltages, std::vector<Real>& charges) const {
    if (differentiated_.empty()) return;
    const DenseVector x(node_voltages.begin() + 1, node_voltages.end());
    Steps steps;
    for (const auto& history : histories_) steps.push_back(history.last_step());
    auto values = evaluate_parts(current_time_, x, num_nodes_ > 0 ? num_nodes_ : x.size(), steps);
    charges.insert(charges.end(), values.begin(), values.end() - 1);
}

void BehavioralSource::stamp_dc_linear(
    MNASystem& mna,
    const DenseVector& node_voltages
) const {
    (void)mna;
    (void)node_voltages;
    // Behavioral sources are inherently nonlinear (expression-based)
    // DC linear stamp is empty; use nonlinear stamp instead
}

void BehavioralSource::stamp_at(MNASystem& mna, const DenseVector& node_voltages,
                                Real time, const Steps& steps) const {
    num_nodes_ = mna.num_nodes;
    // Newton's linearization of the source, value ~ norton + sum d * V
    const Linearization lin = linearize(time, node_voltages, mna.num_nodes, steps);
    const int np_idx = (nodes_[0] == NODE_GND) ? -1 : static_cast<int>(nodes_[0] - 1);
    const int nn_idx = (nodes_[1] == NODE_GND) ? -1 : static_cast<int>(nodes_[1] - 1);

    if (type_ == BehavioralSourceType::VOLTAGE) {
        // V(np) - V(nn) - sum d * V = norton, with the branch current from np
        // through the source to nn
        if (branch_id_ == INVALID_BRANCH) {
            spdlog::error("BehavioralSource '{}' (V-mode): branch_id not set", name());
            return;
        }
        const auto br = static_cast<int>(mna.num_nodes + branch_id_);
        if (np_idx >= 0) {
            mna.G.add_entry(np_idx, br, 1.0);
            mna.G.add_entry(br, np_idx, 1.0);
        }
        if (nn_idx >= 0) {
            mna.G.add_entry(nn_idx, br, -1.0);
            mna.G.add_entry(br, nn_idx, -1.0);
        }
        for (const auto& [col, d] : lin.derivatives) {
            mna.G.add_entry(br, col, -d);
        }
        mna.b[static_cast<std::size_t>(br)] += lin.norton;
    } else {
        // The current value flows from np through the source to nn
        for (const auto& [col, d] : lin.derivatives) {
            if (np_idx >= 0) mna.G.add_entry(np_idx, col, d);
            if (nn_idx >= 0) mna.G.add_entry(nn_idx, col, -d);
        }
        if (np_idx >= 0) mna.b[static_cast<std::size_t>(np_idx)] -= lin.norton;
        if (nn_idx >= 0) mna.b[static_cast<std::size_t>(nn_idx)] += lin.norton;
    }
    spdlog::trace("BehavioralSource '{}': stamp at TIME={}, value={}, {} derivatives",
                  name(), time, lin.value, lin.derivatives.size());
}

void BehavioralSource::stamp_dc_nonlinear(
    MNASystem& mna,
    const DenseVector& node_voltages
) const {
    // TIME is 0 in the operating point, also in the one that starts a transient
    stamp_at(mna, node_voltages, 0.0, {});
    if (dc_resistance_ > 0.0 && branch_id_ != INVALID_BRANCH) {
        const auto br = static_cast<int>(mna.num_nodes + branch_id_);
        mna.G.add_entry(br, br, -dc_resistance_);
    }
}

void BehavioralSource::stamp_transient(
    MNASystem& mna,
    const DenseVector& node_voltages,
    Real timestep,
    IntegrationMethod method,
    const BDFCoefficients* bdf_coef,
    const TR_BDF2_Coefficients* tr_bdf2_coef
) const {
    Steps steps;
    for (const auto& history : histories_) {
        steps.push_back(history.begin_step(method, timestep, bdf_coef, tr_bdf2_coef));
    }
    stamp_at(mna, node_voltages, current_time_, steps);
}

void BehavioralSource::stamp_ac(
    ComplexMNASystem& sys,
    Real omega,
    const DenseVector& dc_solution
) const {
    // The small-signal source: the derivatives of the expression at the
    // operating point (TIME 0, HERTZ the frequency), with no AC input of its own
    const auto derivatives = small_signal(dc_solution, sys.num_nodes, omega);
    const int np_idx = (nodes_[0] == NODE_GND) ? -1 : static_cast<int>(nodes_[0] - 1);
    const int nn_idx = (nodes_[1] == NODE_GND) ? -1 : static_cast<int>(nodes_[1] - 1);

    if (type_ == BehavioralSourceType::VOLTAGE) {
        if (branch_id_ == INVALID_BRANCH) {
            spdlog::error("BehavioralSource '{}' (V-mode): branch_id not set", name());
            return;
        }
        const auto br = static_cast<int>(sys.num_nodes + branch_id_);
        if (np_idx >= 0) {
            sys.Y.add_entry(np_idx, br, Complex(1.0, 0.0));
            sys.Y.add_entry(br, np_idx, Complex(1.0, 0.0));
        }
        if (nn_idx >= 0) {
            sys.Y.add_entry(nn_idx, br, Complex(-1.0, 0.0));
            sys.Y.add_entry(br, nn_idx, Complex(-1.0, 0.0));
        }
        for (const auto& [col, d] : derivatives) {
            sys.Y.add_entry(br, col, -d);
        }
        if (omega == 0.0 && dc_resistance_ > 0.0) sys.Y.add_entry(br, br, Complex(-dc_resistance_, 0.0));
    } else {
        for (const auto& [col, d] : derivatives) {
            if (np_idx >= 0) sys.Y.add_entry(np_idx, col, d);
            if (nn_idx >= 0) sys.Y.add_entry(nn_idx, col, -d);
        }
    }
}

} // namespace kirimaspice::devices
