// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/solvers/superlu_dist_solver.hpp
#pragma once

#include "kirimaspice/solvers/isparse_solver.hpp"
#include <string>

namespace kirimaspice::solvers {

/// The SuperLU_DIST backend (a skeleton). A build without its implementation always
/// returns failure.
class SuperLUDISTSolver final : public ISparseLinearSolver {
public:
    bool analyze_and_factorize(const SparseMatrix&) override {
        last_error_ = "SuperLU_DIST backend not available in this build";
        return false;
    }
    bool refactorize(const SparseMatrix&) override {
        last_error_ = "SuperLU_DIST backend not available in this build";
        return false;
    }
    bool solve(const DenseVector&, DenseVector&) override {
        last_error_ = "SuperLU_DIST backend not available in this build";
        return false;
    }
    const std::string& last_error() const override { return last_error_; }
    void reset() override { last_error_.clear(); }

private:
    std::string last_error_;
};

} // namespace kirimaspice::solvers

