// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include "kirimaspice/osdi/catalog.hpp"

#include <span>

namespace kirimaspice::osdi {

struct Setting {
    std::string name;
    double value;
    Scope scope;
};

struct Derivative {
    std::uint32_t row, column;
    double conductance, capacitance;
};

struct Evaluation {
    std::vector<double> currents;   // A leaving each node
    std::vector<double> charges;    // C leaving each node
    std::vector<Derivative> jacobian;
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
    /// Result is valid until the next evaluation of this instance.
    /// A limited result cannot converge. Honor stop/finish only at convergence.
    [[nodiscard]] const Evaluation& evaluate(std::span<const double> potentials);

private:
    struct Data;
    std::unique_ptr<Data> data_;
};

}  // namespace kirimaspice::osdi
