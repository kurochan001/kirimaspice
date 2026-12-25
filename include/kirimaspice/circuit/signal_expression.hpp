// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include "kirimaspice/core/types.hpp"

#include <cstddef>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace kirimaspice::circuit {

/// A B expression compiled once. Set the values corresponding to its node
/// and source names before evaluating it at the requested time and, for
/// TEMPER, at the temperature of the circuit in degrees Celsius.
///
/// A time derivative ddt(<x>) in it is a value from outside too: rates() are
/// the values of all of them, and differentiated() gives their arguments <x>,
/// which may hold the rates before their own.
class SignalExpression {
public:
    SignalExpression(const std::string& expression,
                     const std::map<std::string, std::string>& functions,
                     const std::map<std::string, Real>& parameters);
    ~SignalExpression();

    const std::vector<std::string>& nodes() const { return nodes_; }
    const std::vector<std::string>& sources() const { return sources_; }
    std::span<Real> voltages() { return voltages_; }
    std::span<Real> currents() { return currents_; }
    std::span<Real> rates() { return rates_; }
    /// `hertz` is the frequency of small signals, 0 in every other analysis
    Real evaluate(Real time, Real temperature = 27.0, Real hertz = 0.0);
    /// The argument of the k-th ddt()
    Real differentiated(std::size_t k, Real time, Real temperature = 27.0, Real hertz = 0.0);
    /// Whether the expression names TEMPER
    bool reads_temperature() const { return reads_temperature_; }
    /// Whether it names HERTZ, itself or in a .FUNC that it calls
    bool reads_frequency() const { return reads_frequency_; }

private:
    std::vector<std::string> nodes_, sources_;
    std::vector<Real> voltages_, currents_, rates_;
    bool reads_temperature_ = false;
    bool reads_frequency_ = false;
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace kirimaspice::circuit
