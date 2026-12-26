// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/solvers/linear_stamps.cpp
#include "linear_stamps.hpp"

#include <algorithm>
#include <cmath>

namespace kirimaspice::solvers {

LinearStamps::LinearStamps(const std::vector<std::shared_ptr<devices::Device>>& circuit) {
    for (const auto& device : circuit) {
        if (!device->is_linear()) continue;
        devices_.push_back(device.get());
        if (!device->is_static()) moving_.push_back(device.get());
    }
}

void LinearStamps::forget() {
    for (auto& matrix : matrices_) matrix.holds = false;
}

bool LinearStamps::stamp(MNASystem& system, const DenseVector& x, const IntegrationStep& step) {
    Matrix& matrix = matrices_[step.tr_bdf2 && step.tr_bdf2->stage == 2 ? 1 : 0];
    const bool holds = matrix.holds && matrix.step == step;
    const bool same = holds && &matrix == last_;
    last_ = &matrix;
    system.b.assign(system.size(), 0.0);
    if (!holds) {
        system.G.clear();
        for (const auto* device : devices_) stamp_step(*device, system, x, step);
        matrix.take(system);
        matrix.step = step;
        matrix.holds = true;
    } else {
        if (same) system.G.truncate(entries());
        else system.G = matrix.entries;
        system.G.has_entries = true;
        for (const auto* device : moving_) stamp_step(*device, system, x, step);
        system.G.has_entries = false;
    }
    b_ = system.b;
    return same;
}

void LinearStamps::Matrix::take(const MNASystem& system) {
    const std::size_t n = system.size();
    const bool same_places = start.size() == n + 1 && system.G.rows == entries.rows && system.G.cols == entries.cols;
    entries = system.G;
    if (!same_places) {
        // The columns of the transposed matrix are the rows of this one
        SparseMatrix transposed = entries;
        std::swap(transposed.rows, transposed.cols);
        transposed.n_rows = transposed.n_cols = static_cast<std::uint32_t>(n);
        transposed.to_csc(start, unknown, value, &places);
        branches.resize(n);
        for (std::size_t i = 0; i < n; ++i) {
            const auto row = unknown.begin();
            branches[i] = static_cast<std::uint32_t>(
                std::lower_bound(row + start[i], row + start[i + 1], system.num_nodes) - row);
        }
    }
    value.assign(unknown.size(), 0.0);
    magnitude.assign(unknown.size(), 0.0);
    for (std::size_t k = 0; k < places.size(); ++k) {
        value[places[k]] += entries.values[k];
        magnitude[places[k]] += std::abs(entries.values[k]);
    }
    conductance.assign(n, 0.0);
    for (std::size_t i = 0; i < n; ++i) {
        for (auto k = start[i]; k < branches[i]; ++k) conductance[i] += magnitude[k];
    }
}

void LinearStamps::sum_at(const DenseVector& x, DenseVector& sum, DenseVector& magnitude,
                          DenseVector& branch_terms) const {
    const Matrix& G = *last_;
    const std::size_t n = b_.size();
    sum.resize(n);
    magnitude.resize(n);
    branch_terms.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
        Real total = 0.0;
        const auto add = [&](std::uint32_t from, std::uint32_t to) {
            Real size = 0.0;
            for (auto k = from; k < to; ++k) {
                const Real unknown = x[G.unknown[k]];
                total += G.value[k] * unknown;
                size += G.magnitude[k] * std::abs(unknown);
            }
            return size;
        };
        const Real nodes = add(G.start[i], G.branches[i]);
        branch_terms[i] = add(G.branches[i], G.start[i + 1]);
        sum[i] = total - b_[i];
        magnitude[i] = nodes + branch_terms[i] + std::abs(b_[i]);
    }
}

}  // namespace kirimaspice::solvers
