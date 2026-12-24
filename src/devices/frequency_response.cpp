// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/devices/frequency_response.cpp
#include "kirimaspice/devices/frequency_response.hpp"

#include "kirimaspice/devices/device_evaluation_error.hpp"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace kirimaspice::devices {

FrequencyTable::FrequencyTable(std::vector<Entry> entries) : entries_(std::move(entries)) {
    if (entries_.empty()) throw std::invalid_argument("a table of a frequency response needs an entry");
    Real before = -1.0;
    for (const auto& entry : entries_) {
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

void FrequencyResponse::stamp_transient(MNASystem&, const DenseVector&, Real, IntegrationMethod,
                                        const BDFCoefficients*, const TR_BDF2_Coefficients*) const {
    throw DeviceEvaluationError(element() + ": a transient analysis cannot use a source with FREQ, whose table gives "
                                            "no response in time; LAPLACE does");
}

void FrequencyResponse::stamp_ac(ComplexMNASystem& sys, Real omega, const DenseVector& /*dc_solution*/) const {
    const int out = static_cast<int>(nodes_[0]) - 1, in = static_cast<int>(nodes_[1]) - 1;
    sys.Y.add_entry(in, in, Complex(1.0));
    sys.Y.add_entry(out, out, Complex(1.0));
    sys.Y.add_entry(out, in, -response(omega / (2.0 * std::numbers::pi)));
}

} // namespace kirimaspice::devices
