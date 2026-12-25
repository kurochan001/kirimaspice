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

void BehavioralSource::set_time_calls(std::vector<TimeCall> calls) {
    calls_ = std::move(calls);
    delayed_.resize(calls_.size());
    reset_state();
}

bool BehavioralSource::integrates_or_delays() const {
    return std::ranges::any_of(calls_, [](const TimeCall& call) {
        return call.function != util::TimeFunction::DERIVATIVE;
    });
}

Real BehavioralSource::evaluate(const ExpressionEvaluator& evaluator, const At& at,
                                const std::vector<Real>& time_values, bool scaled) const {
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
        const Real value = evaluator({at.moment, celsius, at.x, at.num_nodes, controlling_branches_, time_values});
        return scaled ? factor_ * value : value;
    } catch (const std::exception& e) {
        throw ExpressionEvaluationError(
            fmt::format("{}: the expression failed at {}: {}", name(),
                        at.moment.hertz != 0.0 ? fmt::format("HERTZ = {}", at.moment.hertz)
                                               : fmt::format("TIME = {}", at.moment.time), e.what()));
    }
}

Real BehavioralSource::evaluate(const TimeCall::Argument& argument, const At& at,
                                const std::vector<Real>& time_values, Real otherwise) const {
    if (argument.constant) return *argument.constant;
    return argument.evaluate ? evaluate(argument.evaluate, at, time_values, false) : otherwise;
}

void BehavioralSource::refuse_delay(Real delay) const {
    throw ExpressionEvaluationError(fmt::format("{}: the time of a delay() is {:g} s", name(), delay));
}

Real BehavioralSource::delayed(std::size_t k, Real time, Real x, Real delay) const {
    const auto& [before, last] = delayed_[k].last();
    if (!(time > before)) return x;  // at time 0
    if (!(delay > 0.0)) return x;
    const Real then = time - delay;
    if (then <= before) return delayed_[k].at(then).port[0];
    return std::lerp(last[0], x, (then - before) / (time - before));
}

BehavioralSource::Evaluation BehavioralSource::evaluate_calls(const At& at, const Steps& steps,
                                                             const Evaluation* beside) const {
    using enum util::TimeArgument;
    const bool step = !steps.empty();
    Evaluation now;
    now.calls.resize(calls_.size());
    now.values.assign(calls_.size(), 0.0);
    for (std::size_t k = 0; k < calls_.size(); ++k) {
        const auto& arguments = calls_[k].arguments;
        const TimeState& state = states_[k];
        auto& call = now.calls[k];
        const auto argument = [&](util::TimeArgument which, Real otherwise = 0.0) {
            return evaluate(arguments[which], at, now.values, otherwise);
        };
        switch (calls_[k].function) {
            case util::TimeFunction::DERIVATIVE:
                if (step || !beside) call.x = argument(X);
                if (step) now.values[k] = steps[k].g * call.x + steps[k].i_eq;
                break;
            case util::TimeFunction::INTEGRAL: {
                const bool at_start = !step || state.reset > 0.5;
                if (!at_start || !beside) call.x = argument(X);
                call.integral = at_start ? argument(INITIAL) : (call.x - steps[k].i_eq) / steps[k].g;
                if (!beside) call.reset = argument(RESET);
                if (arguments[MODULUS].evaluate) {
                    const Real width = argument(MODULUS);
                    if (!(width > 0.0)) {
                        throw ExpressionEvaluationError(
                            fmt::format("{}: the modulus of an idtmod() is {:g}", name(), width));
                    }
                    call.turns = beside ? beside->calls[k].turns
                                        : std::floor((call.integral - argument(OFFSET)) / width);
                    now.values[k] = call.integral - call.turns * width;
                } else {
                    now.values[k] = call.integral;
                }
                break;
            }
            case util::TimeFunction::DELAY:
                call.x = argument(X);
                call.delay = argument(DELAY);
                if (arguments[LONGEST].evaluate) {
                    call.delay = std::min(call.delay, step ? state.longest : argument(LONGEST));
                }
                now.values[k] = step ? delayed(k, at.moment.time, call.x, call.delay) : call.x;
                break;
        }
    }
    now.value = evaluate(evaluator_, at, now.values, true);
    return now;
}

template <typename Use>
void BehavioralSource::for_each_unknown(std::size_t num_nodes, Use use) const {
    for (const NodeId node : controlling_nodes_) use(static_cast<std::size_t>(node - 1), 1.0);
    for (const BranchId branch : controlling_branches_) use(num_nodes + static_cast<std::size_t>(branch), 1e-3);
}

BehavioralSource::Linearization BehavioralSource::linearize(
    Real time, const DenseVector& unknowns, std::size_t num_nodes, const Steps& steps) const {
    Linearization lin;
    Evaluation center = evaluate_calls({{.time = time}, unknowns, num_nodes}, steps);
    lin.value = center.value;
    lin.norton = lin.value;
    last_resets_.clear();
    if (!steps.empty()) {
        for (const auto& call : center.calls) last_resets_.push_back(call.reset);
    }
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
        center = evaluate_calls({{.time = time}, x, num_nodes}, steps);
        lin.value = center.value;
        lin.norton = lin.value;
    }
    if (reads_frequency_ && !std::isfinite(lin.value) &&
        std::isfinite(evaluate(evaluator_, {{.time = time, .hertz = 1.0}, x, num_nodes}, center.values, true))) {
        throw ExpressionEvaluationError(fmt::format(
            "{}: the expression has no finite value at HERTZ = 0, where the operating point is taken", name()));
    }
    for_each_unknown(num_nodes, [&](std::size_t k, Real unit) {
        if (k >= x.size()) {
            return;
        }
        const Real v = x[k];
        const Real derivative = util::partial_derivative(x[k], unit, [&] {
            return evaluate_calls({{.time = time}, x, num_nodes}, steps, &center).value;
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
    // Each call changes by a factor times the change of one of its arguments,
    // and that, as the whole expression, with the unknown itself and with the
    // calls before it
    using enum util::TimeArgument;
    DenseVector x = dc_solution;
    const At at{{.hertz = omega / (2.0 * std::numbers::pi)}, x, num_nodes};
    const Evaluation bias = evaluate_calls(at, {});
    std::vector<Real> values = bias.values;
    struct Part {
        const TimeCall::Argument* argument;  // none: the expression
        Complex factor;
        std::vector<Real> by_value;
    };
    std::vector<Part> parts;
    for (std::size_t k = 0; k < calls_.size(); ++k) {
        const auto& arguments = calls_[k].arguments;
        const auto& call = bias.calls[k];
        switch (calls_[k].function) {
            case util::TimeFunction::DERIVATIVE:
                parts.push_back({&arguments[X], Complex(0.0, omega), {}});
                break;
            case util::TimeFunction::INTEGRAL:
                if (omega == 0.0 || call.reset > 0.5) parts.push_back({&arguments[INITIAL], 1.0, {}});
                else parts.push_back({&arguments[X], 1.0 / Complex(0.0, omega), {}});
                break;
            case util::TimeFunction::DELAY:
                if (!(omega * call.delay >= -1e-6)) refuse_delay(call.delay);
                parts.push_back({&arguments[X], std::polar(1.0, -omega * call.delay), {}});
                break;
        }
    }
    parts.push_back({nullptr, 1.0, {}});
    const auto value_of = [&](const Part& part) {
        return part.argument ? evaluate(*part.argument, at, values, 0.0) : evaluate(evaluator_, at, values, true);
    };
    for (std::size_t p = 0; p < parts.size(); ++p) {
        for (std::size_t k = 0; k < p; ++k) {
            parts[p].by_value.push_back(util::partial_derivative(values[k], 1.0, [&] { return value_of(parts[p]); }));
        }
    }
    std::vector<std::pair<int, Complex>> result;
    for_each_unknown(num_nodes, [&](std::size_t column, Real unit) {
        if (column >= x.size()) return;
        std::vector<Complex> change;
        for (const Part& part : parts) {
            Complex sum = util::partial_derivative(x[column], unit, [&] { return value_of(part); });
            for (std::size_t k = 0; k < part.by_value.size(); ++k) sum += part.by_value[k] * change[k];
            change.push_back(part.factor * sum);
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
    if (integrates_or_delays()) return "an expression without sdt(), idt(), idtmod() and delay()";
    const std::string needed = "an expression that is linear in its ddt(), without a product of two or one inside another";
    // Beside the given voltages, so that no factor of a ddt() is 0 by chance
    DenseVector x = at;
    Real move = 1e-3;
    for_each_unknown(num_nodes, [&](std::size_t k, Real unit) { x[k] += (move += 0.6e-3) * unit; });
    const std::size_t count = calls_.size();
    for (std::size_t part = 0; part <= count; ++part) {
        // The change of the part's value when the ddt() have some values
        const auto at_rates = [&](Real size) {
            std::vector<Real> rates;
            for (std::size_t k = 0; k < count; ++k) rates.push_back(size * (1.0 + 0.3 * static_cast<Real>(k)));
            const At place{{}, x, num_nodes};
            return part < count ? evaluate(calls_[part].arguments[util::TimeArgument::X], place, rates, 0.0)
                                : evaluate(evaluator_, place, rates, true);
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

void BehavioralSource::save_state() {
    saved_states_ = states_;
    for (auto& history : delayed_) history.save();
}

void BehavioralSource::restore_state() {
    states_ = saved_states_;
    for (auto& history : delayed_) history.restore();
}

void BehavioralSource::reset_state() {
    states_.assign(calls_.size(), {});
    saved_states_ = states_;
    for (auto& history : delayed_) history.start({0.0, {0.0}});
    last_steps_.clear();
    last_resets_.clear();
    first_stage_ = false;
}

void BehavioralSource::accept_solution(const DenseVector& node_voltages) {
    if (calls_.empty()) return;
    using enum util::TimeArgument;
    const DenseVector x(node_voltages.begin() + 1, node_voltages.end());
    const At at{{.time = current_time_}, x, num_nodes_ > 0 ? num_nodes_ : x.size()};
    const Evaluation now = evaluate_calls(at, last_steps_);
    const bool start = last_steps_.empty();
    for (std::size_t k = 0; k < calls_.size(); ++k) {
        const auto& call = now.calls[k];
        TimeState& state = states_[k];
        switch (calls_[k].function) {
            case util::TimeFunction::DERIVATIVE:
                state.samples.accept(call.x);
                break;
            case util::TimeFunction::INTEGRAL: {
                const bool was_reset = state.reset > 0.5;
                if (start || was_reset) state.samples.start(call.integral, call.x);
                else state.samples.accept(call.integral);
                if (first_stage_) break;
                const bool jumped = state.onward == Onward::JUMP;
                const bool resets = call.reset > 0.5;
                state.onward = start ? Onward::SMOOTH
                               : resets && !was_reset ? Onward::JUMP
                               : resets != was_reset || jumped ? Onward::CORNER : Onward::SMOOTH;
                state.reset = call.reset;
                break;
            }
            case util::TimeFunction::DELAY: {
                if (first_stage_) break;
                const auto& longest = calls_[k].arguments[LONGEST];
                const Real before = delayed_[k].last().time;
                state.delay = std::max(call.delay, 0.0);
                if (start || !(current_time_ > before)) {
                    if (longest.evaluate) state.longest = evaluate(longest, at, now.values, 0.0);
                    if (!(state.longest >= 0.0)) refuse_delay(state.longest);
                    delayed_[k].start({current_time_, {call.x}});
                    break;
                }
                // What is below 0 by the tolerance of a voltage is 0
                if (!(call.delay >= -1e-6 * (current_time_ - before))) refuse_delay(call.delay);
                delayed_[k].add({current_time_, {call.x}});
                const auto& constant = calls_[k].arguments[DELAY].constant;
                delayed_[k].pass(current_time_ - std::min(state.longest, constant.value_or(state.longest)));
                break;
            }
        }
    }
    last_steps_.clear();
}

void BehavioralSource::accept_initial_point(const DenseVector& node_voltages) {
    // The rates and the delayed values of time 0. The integrals keep what an
    // impulse at time 0 has brought them.
    if (calls_.empty()) return;
    const DenseVector x(node_voltages.begin() + 1, node_voltages.end());
    const At at{{.time = current_time_}, x, num_nodes_ > 0 ? num_nodes_ : x.size()};
    const Evaluation now = evaluate_calls(at, {});
    for (std::size_t k = 0; k < calls_.size(); ++k) {
        TimeState& state = states_[k];
        if (calls_[k].function == util::TimeFunction::INTEGRAL) {
            state.samples.start(state.samples.last_voltage(), now.calls[k].x);
            state.reset = now.calls[k].reset;
            state.onward = Onward::SMOOTH;
        } else if (calls_[k].function == util::TimeFunction::DELAY) {
            delayed_[k].start({current_time_, {now.calls[k].x}});
        }
    }
    last_steps_.clear();
}

void BehavioralSource::append_charges(const DenseVector& node_voltages, std::vector<Real>& charges) const {
    if (calls_.empty()) return;
    const DenseVector x(node_voltages.begin() + 1, node_voltages.end());
    const Evaluation now = evaluate_calls({{.time = current_time_}, x, num_nodes_ > 0 ? num_nodes_ : x.size()}, last_steps_);
    for (std::size_t k = 0; k < calls_.size(); ++k) {
        if (calls_[k].function == util::TimeFunction::DERIVATIVE) charges.push_back(now.calls[k].x);
        if (calls_[k].function == util::TimeFunction::INTEGRAL) charges.push_back(now.calls[k].integral);
    }
}

std::vector<WaveCorner> BehavioralSource::sent_corners() const {
    std::vector<WaveCorner> corners;
    for (std::size_t k = 0; k < calls_.size(); ++k) {
        if (calls_[k].function != util::TimeFunction::DELAY || delayed_[k].size() < 2) continue;
        const WaveCorner corner = delayed_[k].corner(states_[k].delay, 1.0);
        if (corner.arrival > delayed_[k].last().time) corners.push_back(corner);
    }
    return corners;
}

std::optional<Real> BehavioralSource::threshold_at() const {
    std::optional<Real> first;
    for (std::size_t k = 0; k < last_resets_.size(); ++k) {
        const Real before = states_[k].reset, after = last_resets_[k];
        if ((before > 0.5) == (after > 0.5)) continue;
        const Real at = (0.5 - before) / (after - before);
        first = std::min(std::isfinite(at) ? at : 1.0, first.value_or(1.0));
    }
    return first;
}

Device::Onward BehavioralSource::goes_on() const {
    Onward onward = Onward::SMOOTH;
    for (const auto& state : states_) onward = std::max(onward, state.onward);
    return onward;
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
    last_steps_.clear();
    for (const auto& state : states_) {
        last_steps_.push_back(state.samples.begin_step(method, timestep, bdf_coef, tr_bdf2_coef));
    }
    first_stage_ = method == IntegrationMethod::TR_BDF2 && tr_bdf2_coef != nullptr && tr_bdf2_coef->stage == 1;
    stamp_at(mna, node_voltages, current_time_, last_steps_);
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
