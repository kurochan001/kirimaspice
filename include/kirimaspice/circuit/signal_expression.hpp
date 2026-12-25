// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include "kirimaspice/core/types.hpp"
#include "kirimaspice/util/time_functions.hpp"

#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kirimaspice::circuit {

/// A B expression compiled once. Set the values corresponding to its node
/// and source names before evaluating it at the requested time and, for
/// TEMPER, at the temperature of the circuit in degrees Celsius.
///
/// A call of a function over the time in it (util::kTimeFunctions), as
/// ddt(<x>), is a value from outside too: time_values() are the values of all
/// time_calls(), and argument() gives an argument of one, which may hold the
/// values before its own.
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
    struct TimeCall {
        util::TimeFunction function;
        util::ByTimeArgument<bool> given;
        util::ByTimeArgument<std::optional<Real>> constant;  ///< the value of one that is a number
    };
    const std::vector<TimeCall>& time_calls() const { return time_calls_; }
    std::span<Real> time_values() { return time_values_; }
    /// `hertz` is the frequency of small signals, 0 in every other analysis
    Real evaluate(Real time, Real temperature = 27.0, Real hertz = 0.0);
    /// An argument that the k-th of the time_calls() gives
    Real argument(std::size_t k, util::TimeArgument which, Real time, Real temperature = 27.0, Real hertz = 0.0);
    /// Whether the expression names TEMPER
    bool reads_temperature() const { return reads_temperature_; }
    /// Whether it names HERTZ, itself or in a .FUNC that it calls
    bool reads_frequency() const { return reads_frequency_; }

private:
    std::vector<std::string> nodes_, sources_;
    std::vector<Real> voltages_, currents_, time_values_;
    std::vector<TimeCall> time_calls_;
    bool reads_temperature_ = false;
    bool reads_frequency_ = false;
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace kirimaspice::circuit
