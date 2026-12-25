// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/solvers/operating_point_table.cpp
#include "kirimaspice/solvers/operating_point_table.hpp"

#include <algorithm>
#include <utility>

namespace kirimaspice::solvers {

std::vector<OperatingPointTable> operating_point_tables(const circuit::CircuitGraph& circuit,
                                                        const DenseVector& solution) {
    std::vector<OperatingPointTable> tables;
    for (const auto& device : circuit.get_devices()) {
        const auto found = device->operating_values(solution);
        if (found.empty()) continue;
        std::vector<std::string_view> columns;
        OperatingPointTable::Row row{device->name(), {}};
        for (const auto& [name, value] : found) {
            columns.push_back(name);
            row.values.push_back(value);
        }
        auto table = std::ranges::find(tables, columns, &OperatingPointTable::columns);
        if (table == tables.end()) table = tables.insert(tables.end(), {std::move(columns), {}});
        table->rows.push_back(std::move(row));
    }
    return tables;
}

}  // namespace kirimaspice::solvers
