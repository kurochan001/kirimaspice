// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/solvers/operating_point_table.hpp
#pragma once

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/core/matrix_types.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace kirimaspice::solvers {

/// The devices with the same operating values (Device::operating_values), as
/// all MOSFETs with a bulk, one row each
struct OperatingPointTable {
    struct Row {
        std::string device;
        std::vector<Real> values;
    };
    std::vector<std::string_view> columns;
    std::vector<Row> rows;
};

/// The operating values of the transistors and diodes of a circuit at a
/// solution of it (the node voltages, then the branch currents), at the
/// temperature that the devices have. The tables and their rows follow the
/// order of the circuit.
std::vector<OperatingPointTable> operating_point_tables(const circuit::CircuitGraph& circuit,
                                                        const DenseVector& solution);

}  // namespace kirimaspice::solvers
