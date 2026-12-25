// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/devices/frequency_response.cpp
#include "kirimaspice/devices/frequency_response.hpp"

#include "kirimaspice/devices/device_evaluation_error.hpp"

#include <fmt/format.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace kirimaspice::devices {

FrequencyTable::FrequencyTable(std::vector<Entry> entries, Real delay) : entries_(std::move(entries)), delay_(delay) {
    if (entries_.empty()) throw std::invalid_argument("a table of a frequency response needs an entry");
    Real before = -1.0;
    for (auto& entry : entries_) {
        entry.phase -= 2.0 * std::numbers::pi * entry.frequency * delay;
        if (!std::isfinite(entry.frequency) || !std::isfinite(entry.magnitude) || !std::isfinite(entry.phase)) {
            throw std::invalid_argument("a value of the frequency response is not finite");
        }
        if (entry.frequency < 0.0 || entry.frequency <= before) {
            throw std::invalid_argument("the frequencies must rise from entry to entry, from 0 Hz on");
        }
        if (entry.magnitude < 0.0) {
            throw std::invalid_argument("a magnitude is below 0; give the sign as a phase of 180 degrees");
        }
        before = entry.frequency;
    }
}

std::vector<FrequencyTable::Entry> FrequencyTable::from_complex(const std::vector<std::pair<Real, Complex>>& values) {
    std::vector<Entry> out;
    Real before = 0.0;
    for (const auto& [frequency, value] : values) {
        if (value != Complex()) {
            const Real turn = 2.0 * std::numbers::pi;
            const Real phase = std::arg(value);
            before = phase + turn * std::round((before - phase) / turn);
        }
        out.push_back({frequency, std::abs(value), before});
    }
    return out;
}

Complex FrequencyTable::at(Real frequency) const {
    const auto above = std::ranges::lower_bound(entries_, frequency, {}, &Entry::frequency);
    if (above == entries_.begin()) return std::polar(entries_.front().magnitude, entries_.front().phase);
    if (above == entries_.end()) return std::polar(entries_.back().magnitude, entries_.back().phase);
    const Entry &a = *(above - 1), &b = *above;
    const Real t = (frequency - a.frequency) / (b.frequency - a.frequency);
    if (a.magnitude == 0.0) return std::polar(t * b.magnitude, b.phase);
    if (b.magnitude == 0.0) return std::polar((1.0 - t) * a.magnitude, a.phase);
    return std::polar(a.magnitude * std::pow(b.magnitude / a.magnitude, t), std::lerp(a.phase, b.phase, t));
}

FrequencyResponse::FrequencyResponse(DeviceId id, const std::string& name, NodeId out, NodeId in, FrequencyTable table)
    : Device(id, name, DeviceType::FREQUENCY_RESPONSE), nodes_{out, in}, table_(std::move(table)) {}

Complex FrequencyResponse::response(Real frequency) const {
    // The end of a sweep may be a rounding error beyond that of the table
    constexpr Real kRounding = 1e-9;
    if (frequency < table_.first() * (1.0 - kRounding) && !warned_below_.exchange(true)) {
        spdlog::warn("{}: the table of FREQ starts at {:g} Hz; its first value is used below, also for the "
                     "operating point", element(), table_.first());
    }
    if (frequency > table_.last() * (1.0 + kRounding) && !warned_above_.exchange(true)) {
        spdlog::warn("{}: the table of FREQ ends at {:g} Hz; its last value is used above", element(), table_.last());
    }
    return table_.at(frequency);
}

void FrequencyResponse::stamp_dc_linear(MNASystem& mna, const DenseVector& /*node_voltages*/) const {
    const int out = static_cast<int>(nodes_[0]) - 1, in = static_cast<int>(nodes_[1]) - 1;
    mna.G.add_entry(in, in, 1.0);
    mna.G.add_entry(out, out, 1.0);
    mna.G.add_entry(out, in, -response(0.0).real());
}

//------------------------------------------------------------------------------
// Transient
//------------------------------------------------------------------------------

void FrequencyResponse::set_transient_times(Real /*step*/, Real /*stop*/, std::uint64_t /*seed*/) {
    if (in_time_) return;
    const FittedResponse fit = fit_response(table_);
    spdlog::debug("{}: a response of {} terms and a delay of {:g} s follows the table of FREQ within {:.2g}",
                  element(), fit.response.terms.size(), fit.response.delay, fit.error);
    if (!(fit.error <= 0.1)) {
        throw DeviceEvaluationError(fmt::format(
            "{}: no response in time belongs to the table of FREQ; the nearest one differs from it by {:.0f} % of its "
            "largest value at {:g} Hz. The output of such a table begins before its input: DELAY=<t> puts it later",
            element(), 100.0 * std::min(fit.error, 9.99), fit.error_frequency));
    }
    if (fit.error > 0.01) {
        spdlog::warn("{}: the transient follows the table of FREQ only within {:.1f} % of its largest value, at {:g} Hz",
                     element(), 100.0 * fit.error, fit.error_frequency);
    } else if (fit.between > 0.1) {
        spdlog::warn("{}: between the entries of FREQ the transient differs from the straight lines of AC, by {:.0f} % of "
                     "the largest value at {:g} Hz; more entries there bring them together",
                     element(), 100.0 * fit.between, fit.between_frequency);
    }
    in_time_ = fit.response;
    reset_state();
}

Real FrequencyResponse::max_time_step() const {
    return in_time_ && in_time_->delay > 0.0 ? in_time_->delay : Device::max_time_step();
}

std::optional<WaveCorner> FrequencyResponse::sent_corner() const {
    if (!in_time_ || in_time_->delay == 0.0) return std::nullopt;
    const Real largest = std::ranges::max_element(table_.entries(), {}, &FrequencyTable::Entry::magnitude)->magnitude;
    return inputs_.corner(in_time_->delay, largest);
}

// With z a filter's output, a its rate and u = u0 + (u1 - u0) t/d its input,
//   dz/dt = a (u - z)  gives  z1 = u1 + (z0 - u0) e^(-a d) - (u1 - u0) mean,
// with the mean of e^(-a t) over the duration d.
namespace {

struct Decay {
    Decay(Complex rate, Real duration) {
        const Complex x = rate * duration;
        // 1 - e^(-x) without loss for a small x
        const Real half = std::sin(0.5 * x.imag());
        const Real size = std::exp(-x.real());
        const Complex lost(-std::expm1(-x.real()) + 2.0 * size * half * half, size * std::sin(x.imag()));
        end = 1.0 - lost;
        mean = x == Complex() ? Complex(1.0) : lost / x;
    }
    Complex end;
    Complex mean;
};

/// What a term adds to the output: with its conjugate twice the real part
Real of_term(const RationalResponse::Term& term, Complex value) {
    const Real real = (term.weight * value).real();
    return term.rate.imag() != 0.0 ? 2.0 * real : real;
}

}  // namespace

void FrequencyResponse::pass(std::vector<Complex>& filtered, Real duration, Real from, Real to) const {
    for (std::size_t k = 0; k < filtered.size(); ++k) {
        const Decay decay(in_time_->terms[k].rate, duration);
        filtered[k] = to + (filtered[k] - from) * decay.end - (to - from) * decay.mean;
    }
}

const FrequencyResponse::Step& FrequencyResponse::prepare(Real length) const {
    if (step_.length == length) return step_;
    step_ = {length, 0.0, 0.0};
    const auto& terms = in_time_->terms;
    if (in_time_->delay > 0.0) {
        // The input of the whole step has been accepted
        auto filtered = state_.filtered;
        const Real begin = state_.time - in_time_->delay;
        const auto end = inputs_.for_each_line(begin, begin + length, 1e-9 * length, [&](const auto& from, const auto& to) {
            pass(filtered, to.time - from.time, from.port[0], to.port[0]);
        });
        step_.past = in_time_->steady * end.port[0];
        for (std::size_t k = 0; k < terms.size(); ++k) step_.past += of_term(terms[k], filtered[k] - end.port[0]);
        return step_;
    }
    step_.slope = in_time_->steady;
    for (std::size_t k = 0; k < terms.size(); ++k) {
        const Decay decay(terms[k].rate, length);
        const Real slope = of_term(terms[k], decay.mean);
        step_.slope -= slope;
        step_.past += of_term(terms[k], (state_.filtered[k] - state_.input) * decay.end) + slope * state_.input;
    }
    return step_;
}

void FrequencyResponse::stamp_transient(MNASystem& mna, const DenseVector& /*node_voltages*/, Real timestep,
                                        IntegrationMethod method, const BDFCoefficients* /*bdf_coef*/,
                                        const TR_BDF2_Coefficients* tr_bdf2_coef) const {
    last_timestep_ = timestep;
    last_stamp_was_first_stage_ =
        method == IntegrationMethod::TR_BDF2 && tr_bdf2_coef != nullptr && tr_bdf2_coef->stage == 1;
    const Step& step = prepare(timestep);
    const int out = static_cast<int>(nodes_[0]) - 1, in = static_cast<int>(nodes_[1]) - 1;
    mna.G.add_entry(in, in, 1.0);
    mna.G.add_entry(out, out, 1.0);
    mna.G.add_entry(out, in, -step.slope);
    mna.b[out] += step.past;
}

Device::Checkpoint FrequencyResponse::checkpoint() {
    // The next trial saves its own rejection history before stamping
    return [restore = checkpoint_fields(state_, inputs_, last_timestep_, last_stamp_was_first_stage_), this]() mutable {
        restore();
        step_.length = -1.0;
    };
}

void FrequencyResponse::save_state() {
    saved_ = state_;
    inputs_.save();
}

void FrequencyResponse::restore_state() {
    state_ = saved_;
    inputs_.restore();
    step_.length = -1.0;
}

void FrequencyResponse::reset_state() {
    state_ = {0.0, 0.0, std::vector<Complex>(in_time_ ? in_time_->terms.size() : 0)};
    inputs_.start({0.0, {0.0}});
    saved_ = state_;
    step_.length = -1.0;
    last_timestep_ = 0.0;
    last_stamp_was_first_stage_ = false;
}

void FrequencyResponse::accept_solution(const DenseVector& node_voltages) {
    if (last_stamp_was_first_stage_ || !in_time_) return;
    const Real input = node_voltages[nodes_[1]], delay = in_time_->delay;
    if (last_timestep_ > 0.0) {
        if (delay > 0.0) {
            const Real begin = state_.time - delay;
            inputs_.for_each_line(begin, begin + last_timestep_, 1e-9 * last_timestep_, [&](const auto& from, const auto& to) {
                pass(state_.filtered, to.time - from.time, from.port[0], to.port[0]);
            });
        } else {
            pass(state_.filtered, last_timestep_, state_.input, input);
        }
        state_.time += last_timestep_;
        inputs_.add({state_.time, {input}});
        inputs_.pass(state_.time - delay);
    } else {
        inputs_.start({state_.time, {input}});  // the initial conditions
    }
    state_.input = input;
    step_.length = -1.0;
}

void FrequencyResponse::accept_operating_point(const DenseVector& node_voltages) {
    // The input has had this value for all time
    const Real input = node_voltages[nodes_[1]];
    state_.input = input;
    std::ranges::fill(state_.filtered, Complex(input));
    inputs_.start({state_.time, {input}});
    saved_ = state_;
    step_.length = -1.0;
}

void FrequencyResponse::accept_initial_point(const DenseVector& node_voltages) {
    // From rest. An input that is not delayed has jumped to this value; one
    // that is does so in the first step
    reset_state();
    state_.input = node_voltages[nodes_[1]];
}

void FrequencyResponse::stamp_ac(ComplexMNASystem& sys, Real omega, const DenseVector& /*dc_solution*/) const {
    const int out = static_cast<int>(nodes_[0]) - 1, in = static_cast<int>(nodes_[1]) - 1;
    sys.Y.add_entry(in, in, Complex(1.0));
    sys.Y.add_entry(out, out, Complex(1.0));
    sys.Y.add_entry(out, in, -response(omega / (2.0 * std::numbers::pi)));
}

} // namespace kirimaspice::devices
