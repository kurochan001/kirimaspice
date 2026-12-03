// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include "kirimaspice/core/matrix_types.hpp"

namespace kirimaspice::solvers {

// Accumulate each device separately so its net current sets the relative
// tolerance, even when two devices nearly cancel in the same row.
class KclResidual {
public:
    KclResidual(const DenseVector& x, std::uint32_t num_nodes, std::uint32_t num_branches);

    template<class Stamp>
    void add(const Stamp& stamp, bool rhs_rows_covered_by_matrix = false) {
        scratch_.G.rows.clear();
        scratch_.G.cols.clear();
        scratch_.G.values.clear();
        stamp(scratch_);
        accumulate(rhs_rows_covered_by_matrix);
    }

    bool holds(Real reltol, Real abstol, Real vntol) const;

private:
    void accumulate(bool rhs_rows_covered_by_matrix);
    void finish_row(std::size_t row);

    const DenseVector& x_;
    MNASystem scratch_;
    DenseVector sum_, scale_, part_, magnitude_;
    std::vector<char> touched_;
    std::vector<std::uint32_t> rows_;
};

}  // namespace kirimaspice::solvers
