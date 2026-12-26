// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include "kirimaspice/core/types.hpp"
#include <algorithm>
#include <functional>

namespace kirimaspice::circuit { class CircuitGraph; }
namespace kirimaspice::devices { class Device; }

namespace kirimaspice::parser {

/// Control commands run while parsing, but solvers run later. Keep one
/// reversible edit per successful assignment; an AnalysisRequest has the number
/// of those before it. Never copy the circuit or re-evaluate a loop variable.
class ControlAlterations {
public:
    bool empty() const { return changes_.empty(); }
    bool assign(const std::shared_ptr<devices::Device>& device, const std::string& parameter, Real value);

    /// The number of alterations so far
    std::size_t size() const { return changes_.size(); }

    /// The settings of the circuit for `request`
    void select(const AnalysisRequest& request) { seek(std::min(request.alterations, changes_.size())); }

    void restore_final() { seek(changes_.size()); }

    /// The settings of the circuit as those of `other`, the alterations of
    /// the same netlist read another time
    void follow(const ControlAlterations& other) { seek(std::min(other.applied_, changes_.size())); }

    /// The settings that this circuit has now, made in `circuit`: the same
    /// netlist read again without its commands. A device that is not there,
    /// by an .IF, has none.
    void repeat_in(const circuit::CircuitGraph& circuit) const;

    /// Makes here the alterations in force of `other`, whose circuit is
    /// another reading of the netlist; `circuit` is the one of this
    void take_over(const ControlAlterations& other, const circuit::CircuitGraph& circuit);

private:
    struct Change {
        std::shared_ptr<devices::Device> device;
        std::string parameter;
        Real value;
        std::function<void()> undo;
    };
    std::vector<Change> changes_;
    std::size_t applied_ = 0;
    void seek(std::size_t target);
    /// For each change in force whose device `circuit` has: that device and the change
    void for_each_in(const circuit::CircuitGraph& circuit,
                     const std::function<void(const std::shared_ptr<devices::Device>&, const Change&)>& use) const;
};

} // namespace kirimaspice::parser
