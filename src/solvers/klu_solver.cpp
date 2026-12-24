// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/solvers/klu_solver.cpp
#include "kirimaspice/solvers/klu_solver.hpp"
#include <spdlog/spdlog.h>
#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace kirimaspice::solvers {

KLUSolver::KLUSolver()
    : symbolic_(nullptr)
    , numeric_(nullptr)
    , n_(0) {

    // Initialize KLU common parameters
    klu_defaults(&common_);

    spdlog::debug("KLUSolver created");
}

KLUSolver::~KLUSolver() {
    reset();
    spdlog::debug("KLUSolver destroyed");
}

void KLUSolver::reset() {
    if (symbolic_) {
        klu_free_symbolic(&symbolic_, &common_);
        symbolic_ = nullptr;
    }
    if (numeric_) {
        klu_free_numeric(&numeric_, &common_);
        numeric_ = nullptr;
    }

    col_ptr_.clear();
    row_idx_.clear();
    values_.clear();
    n_ = 0;
    last_error_.clear();
    singular_column_.reset();
}

void KLUSolver::record_factor_failure(const char* what) {
    last_error_ = what;
    singular_column_.reset();
    // The caller reports the failure, naming the unknown of the column
    // (solvers::factorization_failure); this is the backend's detail
    spdlog::debug("{}: KLU status {}, rcond {:.6e}", last_error_, common_.status, common_.rcond);
    if (common_.status == KLU_SINGULAR && common_.singular_col >= 0 &&
        static_cast<std::uint32_t>(common_.singular_col) < n_) {
        singular_column_ = static_cast<std::uint32_t>(common_.singular_col);
        spdlog::debug("Matrix is singular at column: {}", common_.singular_col);
    }
}

bool KLUSolver::analyze_and_factorize(const SparseMatrix& matrix) {
    return factorize(matrix, false);
}

bool KLUSolver::refactorize(const SparseMatrix& matrix) {
    return factorize(matrix, true);
}

bool KLUSolver::factorize(const SparseMatrix& matrix, bool refactor) {
    last_error_.clear();
    singular_column_.reset();
    if (refactor) {
        if (!symbolic_) {
            last_error_ = "Must call analyze_and_factorize first";
            return false;
        }
        if (matrix.n_rows != n_ || matrix.n_cols != n_) {
            last_error_ = "Matrix dimension mismatch";
            return false;
        }
    } else if (!matrix.n_rows || matrix.n_rows != matrix.n_cols) {
        reset();
        last_error_ = matrix.n_rows != matrix.n_cols ? "Matrix must be square" : "Matrix dimension is zero";
        return false;
    }

    // KLU's int API must be able to address the dimension and every entry.
    constexpr auto max_index = static_cast<std::uint32_t>(std::numeric_limits<int>::max());
    if (matrix.n_rows > max_index) {
        if (!refactor) reset();
        last_error_ = "Matrix dimension exceeds int32 range";
        return false;
    }

    // A symbolic factorization depends on the dimension and the structural
    // entries (including explicit zeros). Values and RHS may change freely.
    // The same entries in the same order need no new conversion to columns.
    bool same_pattern = symbolic_ && matrix.n_rows == n_ && matrix.values.size() == places_.size() &&
                        matrix.rows == entry_rows_ && matrix.cols == entry_cols_;
    if (same_pattern) {
        sums_.assign(values_.size(), 0.0);
        for (std::size_t i = 0; i < places_.size(); ++i) sums_[places_[i]] += matrix.values[i];
    } else {
        std::vector<std::uint32_t> columns, rows, places;
        try {
            matrix.to_csc(columns, rows, sums_, &places);
        } catch (...) {
            if (!refactor) reset();
            throw;
        }
        if (sums_.size() > max_index ||
            std::any_of(rows.begin(), rows.end(), [&](auto row) { return row >= matrix.n_rows; })) {
            if (!refactor) reset();
            last_error_ = "Invalid CSC indices for KLU";
            return false;
        }

        same_pattern = symbolic_ && matrix.n_rows == n_ &&
            std::equal(columns.begin(), columns.end(), col_ptr_.begin(), col_ptr_.end()) &&
            std::equal(rows.begin(), rows.end(), row_idx_.begin(), row_idx_.end());
        if (refactor && !same_pattern) {
            PatternDifference diff;
            compare_columns(columns, rows, diff);
            if (diff.change_ratio(values_.size()) > 0.20) {
                last_error_ = "Sparsity pattern changed significantly (>20%)";
                return false;
            }
        }
        if (!same_pattern) {
            reset();
            col_ptr_.assign(columns.begin(), columns.end());
            row_idx_.assign(rows.begin(), rows.end());
        }
        entry_rows_ = matrix.rows;
        entry_cols_ = matrix.cols;
        places_ = std::move(places);
    }

    if (!same_pattern) {
        n_ = matrix.n_rows;
        symbolic_ = klu_analyze(static_cast<int>(n_), col_ptr_.data(), row_idx_.data(), &common_);
        if (!symbolic_) {
            last_error_ = "KLU symbolic analysis failed";
            spdlog::error("{}", last_error_);
            return false;
        }
    } else if (numeric_) {
        // TR-BDF2 has the same diagonal coefficient at both stages.
        // Reuse LU only after checking the entire assembled matrix. A
        // different RHS needs a new solve, but no new factorization.
        if (sums_ == values_) {
            spdlog::debug("KLU reused numeric factors (n={}, nnz={})", n_, values_.size());
            return true;
        }
    }

    std::swap(values_, sums_);
    row_sums_.clear();
    // The pivots of the last matrix often suit the new values too, and take
    // much less time than a new choice. solve() checks its solution, as they
    // may not (e.g. when a switch has changed state). klu_refactor does not
    // report a zero pivot of a block of one unknown; klu_rcond does.
    old_pivots_ = numeric_ &&
                  klu_refactor(col_ptr_.data(), row_idx_.data(), values_.data(), symbolic_, numeric_, &common_) &&
                  klu_rcond(symbolic_, numeric_, &common_) && common_.rcond > 0.0;
    if (!old_pivots_ && !choose_pivots()) {
        record_factor_failure(refactor && same_pattern ? "KLU refactorization failed"
                                                       : "KLU numeric factorization failed");
        if (!(refactor && same_pattern)) {
            klu_free_symbolic(&symbolic_, &common_);
            symbolic_ = nullptr;
        }
        return false;
    }
    spdlog::debug("KLU factorization succeeded (n={}, nnz={}, reused symbolic={}, reused pivots={})",
                  n_, values_.size(), same_pattern, old_pivots_);
    return true;
}

bool KLUSolver::choose_pivots() {
    if (numeric_) klu_free_numeric(&numeric_, &common_);
    old_pivots_ = false;
    numeric_ = klu_factor(col_ptr_.data(), row_idx_.data(), values_.data(), symbolic_, &common_);
    return numeric_ != nullptr;
}

// The error of a solution is that of a slightly different matrix when the
// residual of every row is small against the row's entries times the largest
// unknown. Gaussian elimination with suitable pivots reaches some units of
// 1e-16 here.
bool KLUSolver::satisfies(const DenseVector& b, const DenseVector& x) {
    constexpr Real kTolerance = 1e-12;
    if (row_sums_.empty()) {
        row_sums_.assign(n_, 0.0);
        for (std::size_t k = 0; k < values_.size(); ++k) row_sums_[row_idx_[k]] += std::abs(values_[k]);
    }
    residual_.assign(b.begin(), b.end());
    Real largest = 0.0;
    for (std::uint32_t col = 0; col < n_; ++col) {
        largest = std::max(largest, std::abs(x[col]));
        for (int k = col_ptr_[col]; k < col_ptr_[col + 1]; ++k) residual_[row_idx_[k]] -= values_[k] * x[col];
    }
    for (std::uint32_t row = 0; row < n_; ++row) {
        // Written so that a NaN fails
        if (!(std::abs(residual_[row]) <= kTolerance * (std::abs(b[row]) + row_sums_[row] * largest))) return false;
    }
    return true;
}

bool KLUSolver::solve(const DenseVector& b, DenseVector& x) {
    // Check if factorization exists
    if (!symbolic_ || !numeric_) {
        last_error_ = "Must factorize matrix first";
        spdlog::error("KLU solve failed: {}", last_error_);
        return false;
    }

    // Check dimensions
    if (b.size() != n_) {
        last_error_ = "RHS vector dimension mismatch";
        spdlog::error(fmt::runtime("KLU solve failed: {} (expected {}, got {})"),
                      last_error_, n_, b.size());
        return false;
    }

    // Resize solution vector
    x.resize(n_);

    // Solve Ax = b. KLU solves in place.
    const auto solve_once = [&] {
        std::copy(b.begin(), b.end(), x.begin());
        return klu_solve(symbolic_, numeric_, n_, 1, x.data(), &common_) == 1;
    };
    bool solved = solve_once();
    if (old_pivots_ && !(solved && satisfies(b, x))) {
        spdlog::debug("KLU chooses new pivots: the old ones give a wrong solution");
        solved = choose_pivots() && solve_once();
    }
    if (!solved) {
        last_error_ = "KLU solve failed";
        spdlog::error("{}", last_error_);
        return false;
    }

    spdlog::debug("KLU solve successful");
    return true;
}

bool KLUSolver::compute_pattern_difference(const SparseMatrix& matrix, PatternDifference& diff) {
    // Compute sparse pattern difference

    // Clear output
    diff.added_entries.clear();
    diff.removed_entries.clear();
    diff.total_changes = 0;

    // Check if solver is initialized
    if (!is_initialized()) {
        last_error_ = "Solver not initialized";
        spdlog::error("Pattern difference failed: {}", last_error_);
        return false;
    }

    // Check dimensions
    if (matrix.n_rows != n_ || matrix.n_cols != n_) {
        last_error_ = "Matrix dimension mismatch";
        spdlog::error("Pattern difference failed: {}", last_error_);
        return false;
    }

    // Convert new matrix to CSC format
    std::vector<std::uint32_t> col_ptr_new;
    std::vector<std::uint32_t> row_idx_new;
    std::vector<Real> values_new;
    matrix.to_csc(col_ptr_new, row_idx_new, values_new);

    compare_columns(col_ptr_new, row_idx_new, diff);
    return true;
}

void KLUSolver::compare_columns(const std::vector<std::uint32_t>& col_ptr_new,
                                const std::vector<std::uint32_t>& row_idx_new,
                                PatternDifference& diff) const {
    // Linear-time O(nnz) pattern difference using sorted CSC format
    // CSC row indices within each column are sorted, enabling merge-scan comparison
    for (std::uint32_t col = 0; col < n_; ++col) {
        // Current column range
        std::size_t cur_start = static_cast<std::size_t>(col_ptr_[col]);
        std::size_t cur_end = static_cast<std::size_t>(col_ptr_[col + 1]);

        // New column range
        std::size_t new_start = static_cast<std::size_t>(col_ptr_new[col]);
        std::size_t new_end = static_cast<std::size_t>(col_ptr_new[col + 1]);

        std::size_t cur_idx = cur_start;
        std::size_t new_idx = new_start;

        // Merge-scan: compare sorted row indices in each column
        while (cur_idx < cur_end && new_idx < new_end) {
            std::uint32_t cur_row = static_cast<std::uint32_t>(row_idx_[cur_idx]);
            std::uint32_t new_row = row_idx_new[new_idx];

            if (cur_row < new_row) {
                // Entry removed (in current but not in new)
                diff.removed_entries.push_back({cur_row, col});
                ++cur_idx;
            } else if (cur_row > new_row) {
                // Entry added (in new but not in current)
                diff.added_entries.push_back({new_row, col});
                ++new_idx;
            } else {
                // Same entry, advance both
                ++cur_idx;
                ++new_idx;
            }
        }

        // Remaining entries in current = removed
        while (cur_idx < cur_end) {
            std::uint32_t cur_row = static_cast<std::uint32_t>(row_idx_[cur_idx]);
            diff.removed_entries.push_back({cur_row, col});
            ++cur_idx;
        }

        // Remaining entries in new = added
        while (new_idx < new_end) {
            std::uint32_t new_row = row_idx_new[new_idx];
            diff.added_entries.push_back({new_row, col});
            ++new_idx;
        }
    }

    // Total changes
    diff.total_changes = diff.added_entries.size() + diff.removed_entries.size();

    spdlog::debug("Pattern difference computed: {} added, {} removed, {} total changes",
                  diff.added_entries.size(), diff.removed_entries.size(), diff.total_changes);

}

} // namespace kirimaspice::solvers
