// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include "kirimaspice/core/types.hpp"

#include <map>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace kirimaspice::circuit {

/// A B expression compiled once. Set the values corresponding to its node
/// and source names before evaluating it at the requested time.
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
    Real evaluate(Real time);

private:
    std::vector<std::string> nodes_, sources_;
    std::vector<Real> voltages_, currents_;
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace kirimaspice::circuit
