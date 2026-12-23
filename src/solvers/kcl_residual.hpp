// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include "kirimaspice/core/matrix_types.hpp"
#include "kirimaspice/devices/device.hpp"

namespace kirimaspice::solvers {

// Accumulate each device separately so its net current sets the relative
// tolerance, even when two devices nearly cancel in the same row.
class KclResidual {
public:
    KclResidual(const DenseVector& x, std::uint32_t num_nodes, std::uint32_t num_branches);

    template<class Stamp>
    void add(const Stamp& stamp, bool rhs_rows_covered_by_matrix = false,
             std::span<const NodeId> rhs_nodes = {}) {
        scratch_.G.rows.clear();
        scratch_.G.cols.clear();
        scratch_.G.values.clear();
        stamp(scratch_);
        accumulate(rhs_rows_covered_by_matrix, rhs_nodes);
    }

    template<class Stamp>
    void add_device(const devices::Device& device, const Stamp& stamp) {
        const bool covered = device.rhs_rows_covered_by_matrix();
        add(stamp, covered, covered ? std::span<const NodeId>{} : device.rhs_only_nodes());
    }

    bool holds(Real reltol, Real abstol, Real vntol) const;

    /// The largest current of one device into each node, and the largest
    /// voltage of one device in each branch equation
    const std::vector<Real>& largest_terms() const { return scale_; }

private:
    void accumulate(bool rhs_rows_covered_by_matrix, std::span<const NodeId> rhs_nodes);
    void finish_row(std::size_t row);

    const DenseVector& x_;
    MNASystem scratch_;
    DenseVector sum_, scale_, part_, magnitude_;
    std::vector<char> touched_;
    std::vector<std::uint32_t> rows_;
};

}  // namespace kirimaspice::solvers
