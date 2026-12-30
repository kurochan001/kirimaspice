// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include "kirimaspice/osdi/catalog.hpp"

#include <optional>
#include <span>

namespace kirimaspice::osdi {

struct Setting {
    std::string name;
    double value;
    std::optional<Scope> scope = {};  // Omit to use the parameter's declared scope.
};

struct Collapse {
    std::uint32_t first;
    std::optional<std::uint32_t> second;  // Empty for global ground.
    bool operator==(const Collapse&) const = default;
};

struct Derivative {
    std::uint32_t row, column;
    double conductance, capacitance;
};

enum class Analysis { dc, ac, transient };

struct NoiseDensity {
    std::uint32_t positive;
    std::optional<std::uint32_t> negative;  // Disconnected index means global ground.
    double power;                          // A²/Hz
};

struct Evaluation {
    std::vector<double> currents;   // A leaving each node
    std::vector<double> charges;    // C leaving each node
    std::vector<Derivative> jacobian;
    std::vector<NoiseDensity> noise;  // In descriptor order, only for evaluate_noise().
    bool limited;
    bool finish_requested;
    bool stop_requested;
};

/// Independent storage for one stateless electrical device. Keeps the native
/// library alive. All voltages are relative to ground, in descriptor order.
class Instance {
public:
    Instance(const Catalog& catalog, std::string_view name, double kelvin,
             const std::vector<Setting>& settings = {});
    ~Instance();
    Instance(Instance&&) noexcept;
    Instance& operator=(Instance&&) noexcept;

    [[nodiscard]] std::size_t node_count() const noexcept;
    /// The host supplies identical potentials at merged nodes and sums
    /// their contributions, omitting ground from the assembled equations.
    [[nodiscard]] const std::vector<Collapse>& collapsed() const noexcept;
    /// Result is valid until the next evaluation of this instance.
    /// A limited result cannot converge. Honor stop/finish only at convergence.
    [[nodiscard]] const Evaluation& evaluate(std::span<const double> potentials,
                                             Analysis analysis = Analysis::dc, double time = 0.0);
    /// Evaluate independent current noise at the given bias and frequency in Hz.
    [[nodiscard]] const Evaluation& evaluate_noise(std::span<const double> potentials, double frequency);

private:
    struct Data;
    std::unique_ptr<Data> data_;
};

}  // namespace kirimaspice::osdi
