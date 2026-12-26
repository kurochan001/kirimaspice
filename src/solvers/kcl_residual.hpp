// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include "linear_stamps.hpp"
#include "kirimaspice/core/matrix_types.hpp"
#include "kirimaspice/devices/device.hpp"

namespace kirimaspice::solvers {

// Accumulate each device separately so its net current sets the relative
// tolerance, even when two devices nearly cancel in the same row.
class KclResidual {
public:
    KclResidual(const DenseVector& x, std::uint32_t num_nodes, std::uint32_t num_branches);

    /// An empty one for start(), which uses its memory again each time
    KclResidual() = default;

    /// Begins a new sum at x that keeps the entries of all stamps: together
    /// they are the system of the circuit linearized at x (take_system)
    /// @param system One of the circuit, whose memory is used again
    void start(const DenseVector& x, MNASystem&& system);

    /// The same with the linear devices, whose entries are the first of the
    /// system's matrix. largest_terms() does not count them: they may add
    /// to the tolerance of holds(), not take from it (count_terms).
    void start(const DenseVector& x, MNASystem&& system, const LinearStamps& linear);

    /// Counts the largest terms of other devices with those of this sum
    void count_terms(const KclResidual& devices);

    template<class Stamp>
    void add(const Stamp& stamp, bool rhs_rows_covered_by_matrix = false,
             std::span<const NodeId> rhs_nodes = {}) {
        if (total_b_.empty()) scratch_.G.clear();
        first_ = scratch_.G.values.size();
        stamp(scratch_);
        accumulate(rhs_rows_covered_by_matrix, rhs_nodes);
    }

    template<class Stamp>
    void add_device(const devices::Device& device, const Stamp& stamp) {
        const bool covered = device.rhs_rows_covered_by_matrix();
        add(stamp, covered, covered ? std::span<const NodeId>{} : device.rhs_only_nodes());
    }

    bool holds(Real reltol, Real abstol, Real vntol) const;

    /// Of the sums whose entries are kept, zeroes those that are no more than
    /// what rounding leaves of the terms: they say nothing about how far x is
    /// from the solution. True if no other is left, so that no iteration comes
    /// nearer to it than x.
    bool drop_rounding();

    /// The largest current of one device into each node, and the largest
    /// voltage of one device in each branch equation
    const std::vector<Real>& largest_terms() const { return scale_; }

    /// What each row is off by: the current that leaves each node, and the
    /// voltage by which each branch equation fails
    const DenseVector& sums() const { return sum_; }

    /// The system whose entries were kept. No stamp can be added after it.
    MNASystem take_system() {
        std::swap(scratch_.b, total_b_);
        return std::move(scratch_);
    }

private:
    void accumulate(bool rhs_rows_covered_by_matrix, std::span<const NodeId> rhs_nodes);
    void finish_row(std::size_t row);

    const DenseVector* x_ = nullptr;
    MNASystem scratch_;
    std::size_t first_ = 0;  ///< The first entry of the stamp added last
    DenseVector sum_, scale_, part_, magnitude_;
    // Only where the entries are kept, for drop_rounding(): in each row the sum
    // of |G| over the nodes, and that of |G x| over the branch currents
    DenseVector conductance_, branch_terms_;
    DenseVector total_b_;  ///< The sum of all right-hand sides; empty unless the entries are kept
    std::vector<char> touched_;
    std::vector<std::uint32_t> rows_;
};

}  // namespace kirimaspice::solvers
