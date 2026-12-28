// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/parser/given_values.hpp
#pragma once

#include "kirimaspice/core/types.hpp"

#include <set>
#include <string>
#include <utility>
#include <vector>

namespace kirimaspice::parser {

/// Values in place of those of a netlist, as though it said so: settings of
/// the transient by their names on the lines .OPTIONS and .TRAN, and the values
/// of sources without a waveform and of resistors
class GivenValues {
public:
    /// Takes `NAME=VALUE`, such as METHOD=gear2, TSTOP=2m or X1.R1=4.7k. Any
    /// other name than that of a setting is one of an element.
    /// @throws std::invalid_argument for a value that the setting cannot have
    void add(const std::string& text);

    /// A .OPTIONS line that stands behind those of the netlist, or nothing
    const std::string& options() const { return options_; }
    const SimulationConfig::TransientTimes& times() const { return times_; }
    const std::vector<std::pair<std::string, Real>>& elements() const { return elements_; }

private:
    std::string options_;
    SimulationConfig::TransientTimes times_;
    std::vector<std::pair<std::string, Real>> elements_;
    std::set<std::string> names_;  // in lower case
    SimulationConfig::Transient checked_;  // the defaults with the values so far
};

}  // namespace kirimaspice::parser
