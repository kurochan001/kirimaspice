// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include "kirimaspice/core/types.hpp"
#include <functional>

namespace kirimaspice::devices { class Device; }

namespace kirimaspice::parser {

/// Control commands run while parsing, but solvers run later, grouped by
/// analysis. Keep one reversible edit per successful assignment and one
/// position per plot. Never copy the circuit or re-evaluate a loop variable.
class ControlAlterations {
public:
    using Positions = std::vector<std::size_t>;
    Positions op, dc, tran, ac, tf, pz, sp, noise, dc_sens, ac_sens;

    bool empty() const { return changes_.empty(); }
    bool assign(const std::shared_ptr<devices::Device>& device, const std::string& parameter, Real value);

    // A plot can be preceded by ordinary directives of the same kind.
    // Those have no control command and retain the final parsed settings.
    void record(Positions& plots, std::size_t index) const {
        plots.resize(index + 1, final_settings);
        plots[index] = changes_.size();
    }

    std::size_t position(const Positions& plots, std::size_t index) const {
        if (index >= plots.size() || plots[index] == final_settings) return changes_.size();
        return plots[index];
    }

    void select(const Positions& plots, std::size_t index) {
        seek(position(plots, index));
    }

    void restore_final() { seek(changes_.size()); }

    /// The settings of the circuit as those of `other`, the alterations of
    /// the same netlist read another time
    void follow(const ControlAlterations& other) { seek(other.applied_); }

private:
    static constexpr std::size_t final_settings = static_cast<std::size_t>(-1);
    struct Change {
        std::shared_ptr<devices::Device> device;
        std::string parameter;
        Real value;
        std::function<void()> undo;
    };
    std::vector<Change> changes_;
    std::size_t applied_ = 0;
    void seek(std::size_t target);
};

} // namespace kirimaspice::parser
