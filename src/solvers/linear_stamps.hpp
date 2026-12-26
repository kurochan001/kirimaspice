// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include "kirimaspice/core/matrix_types.hpp"
#include "kirimaspice/core/types.hpp"
#include "kirimaspice/devices/device.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace kirimaspice::solvers {

inline void stamp_step(const devices::Device& device, MNASystem& mna, const DenseVector& x, const IntegrationStep& step) {
    device.stamp_transient(mna, x, step.length, step.method, step.bdf ? &*step.bdf : nullptr,
                           step.tr_bdf2 ? &*step.tr_bdf2 : nullptr);
}

/// The linear devices of a circuit in a transient. Their stamps do not depend
/// on the solution (Device::is_linear): one serves all iterations of a step,
/// and its matrix all steps of the same length and method.
class LinearStamps {
public:
    explicit LinearStamps(const std::vector<std::shared_ptr<devices::Device>>& circuit);

    /// Makes `system` that of these devices alone, for a step that ends at the
    /// time that they were given. True where its matrix is that of the last
    /// call: such a call finds in `system` what the last one left there, and
    /// entries of other devices behind it.
    bool stamp(MNASystem& system, const DenseVector& x, const IntegrationStep& step);

    /// The devices may have changed, so that no matrix holds any longer
    void forget();

    const std::vector<const devices::Device*>& devices() const { return devices_; }

    // Of the last stamp:
    /// The number of its matrix entries
    std::size_t entries() const { return last_->entries.values.size(); }
    /// Its right-hand side
    const DenseVector& b() const { return b_; }
    /// What it leaves of each row at x: the sum G x - b, and the sum of the
    /// magnitudes of its terms, one for each entry; and of these the terms of
    /// the branch currents alone
    void sum_at(const DenseVector& x, DenseVector& sum, DenseVector& magnitude, DenseVector& branch_terms) const;
    /// In each row the sum of |G| over the nodes
    const DenseVector& conductance() const { return last_->conductance; }

private:
    struct Matrix {
        void take(const MNASystem& system);

        bool holds = false;
        IntegrationStep step;
        SparseMatrix entries;               ///< As the devices wrote them
        std::vector<std::uint32_t> places;  ///< The place of each in the rows
        // By rows, the entries of one place added up: the values, and their
        // magnitudes. Row i has the places from start[i] to start[i + 1];
        // from branches[i] on they belong to branch currents.
        std::vector<std::uint32_t> start, branches, unknown;
        std::vector<Real> value, magnitude;
        DenseVector conductance;
    };

    std::vector<const devices::Device*> devices_;
    std::vector<const devices::Device*> moving_;  ///< Those with a right-hand side
    /// The two stages of TR-BDF2 take turns, each with a matrix of its own
    std::array<Matrix, 2> matrices_;
    Matrix* last_ = matrices_.data();
    DenseVector b_;
};

}  // namespace kirimaspice::solvers
