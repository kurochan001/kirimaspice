// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/core/matrix_types.cpp
#include "kirimaspice/core/matrix_types.hpp"

#include <algorithm>
#include <numeric>
#include <stdexcept>
#include <fmt/format.h>

// OpenMP for sparse matrix operations
#ifdef _OPENMP
#include <omp.h>
#endif

namespace kirimaspice {

void SparseMatrix::add_entry(std::uint32_t row, std::uint32_t col, Real value) {
    // IMPORTANT: Do NOT skip zero entries here
    // Rationale: BJT models (both NPN and PNP) can produce exact zero from
    // conductance cancellation (e.g., g_cb + g_cc = 0 in Ebers-Moll model).
    // Skipping zeros causes sparse pattern to oscillate during Newton iterations,
    // which breaks KLU solver's assumption of fixed sparsity pattern.
    // Zero filtering is handled later in to_csc() if needed.

    rows.push_back(row);
    cols.push_back(col);
    values.push_back(value);

    // Update dimensions
    n_rows = std::max(n_rows, row + 1);
    n_cols = std::max(n_cols, col + 1);
}

namespace {

// Bucket the COO stamps by column. Within a column sort by row, retaining
// insertion order for each coefficient so its floating-point sum is unchanged.
template <class Matrix, class Value>
void collect_columns(const Matrix& matrix, std::vector<std::uint32_t>& col_ptr,
                     std::vector<std::uint32_t>& row_idx, std::vector<Value>& values_out) {
    if (matrix.rows.size() != matrix.cols.size() || matrix.rows.size() != matrix.values.size()) {
        throw std::runtime_error(fmt::format(
            "SparseMatrix::to_csc: Inconsistent COO dimensions (rows={}, cols={}, values={})",
            matrix.rows.size(), matrix.cols.size(), matrix.values.size()));
    }

    std::vector<std::size_t> column_ends(matrix.n_cols, 0);
    for (const auto col : matrix.cols) {
        ++column_ends.at(col);
    }
    std::exclusive_scan(column_ends.begin(), column_ends.end(), column_ends.begin(), std::size_t{0});
    std::vector<std::size_t> order(matrix.values.size());
    for (std::size_t i = 0; i < order.size(); ++i) {
        order[column_ends[matrix.cols[i]]++] = i;
    }

    // Construct the output separately: callers can reuse the COO arrays for CSC.
    std::vector<std::uint32_t> offsets(static_cast<std::size_t>(matrix.n_cols) + 1, 0);
    std::vector<std::uint32_t> sorted_rows;
    std::vector<Value> sums;
    sorted_rows.reserve(order.size());
    sums.reserve(order.size());
    auto first = order.begin();
    for (std::size_t col = 0; col < matrix.n_cols; ++col) {
        const auto last = order.begin() + column_ends[col];
        std::sort(first, last, [&](std::size_t a, std::size_t b) {
            if (matrix.rows[a] == matrix.rows[b]) return a < b;
            return matrix.rows[a] < matrix.rows[b];
        });
        while (first != last) {
            const auto row = matrix.rows[*first];
            Value sum{};
            do {
                sum += matrix.values[*first++];
            } while (first != last && matrix.rows[*first] == row);
            // A zero sum still belongs to the symbolic sparsity pattern.
            sorted_rows.push_back(row);
            sums.push_back(sum);
        }
        offsets[col + 1] = sorted_rows.size();
    }
    col_ptr.swap(offsets);
    row_idx.swap(sorted_rows);
    values_out.swap(sums);
}

}  // namespace

void SparseMatrix::to_csc(std::vector<std::uint32_t>& col_ptr,
                          std::vector<std::uint32_t>& row_idx,
                          std::vector<Real>& values_out) const {
    collect_columns(*this, col_ptr, row_idx, values_out);
}

void SparseMatrix::reserve(std::size_t estimated_nnz) {
    // Round up to multiple of 8 for SIMD-friendly allocation
    std::size_t padded_size = (estimated_nnz + 7) & ~std::size_t(7);
    rows.reserve(padded_size);
    cols.reserve(padded_size);
    values.reserve(padded_size);
}

void SparseMatrix::clear() {
    rows.clear();
    cols.clear();
    values.clear();
    n_rows = 0;
    n_cols = 0;
}

void MNASystem::resize(std::uint32_t nodes, std::uint32_t branches) {
    num_nodes = nodes;
    num_branches = branches;
    n_nodes = nodes;      // Backward compatibility
    n_branches = branches; // Backward compatibility
    std::uint32_t total_size = nodes + branches;

    b.resize(total_size, 0.0);
    x.resize(total_size, 0.0);

    G.n_rows = total_size;
    G.n_cols = total_size;
}

void MNASystem::zero() {
    // Parallelize vector zeroing for large systems
    // Threshold: 1000 elements (balance between parallelization benefit and overhead)
    const std::size_t parallel_threshold = 1000;
    std::size_t vec_size = b.size();

    if (vec_size >= parallel_threshold) {
        #ifdef _OPENMP
        #pragma omp parallel
        {
            #pragma omp for schedule(static) nowait
            for (std::size_t i = 0; i < vec_size; ++i) {
                b[i] = 0.0;
            }
            #pragma omp for schedule(static) nowait
            for (std::size_t i = 0; i < vec_size; ++i) {
                x[i] = 0.0;
            }
        }
        #else
        std::fill(b.begin(), b.end(), 0.0);
        std::fill(x.begin(), x.end(), 0.0);
        #endif
    } else {
        // Small systems: sequential is faster (avoid parallelization overhead)
        std::fill(b.begin(), b.end(), 0.0);
        std::fill(x.begin(), x.end(), 0.0);
    }

    G.clear();

    // Reserve capacity based on typical circuit connectivity
    // Estimation: num_nodes * average_connections_per_node
    // Typical average: 4-6 connections per node in analog circuits
    std::size_t estimated_nnz = size() * 5;
    G.reserve(estimated_nnz);
}

void MNASystem::merge(const MNASystem& other) {
    // Merge thread-local MNA system into global system
    // This is used for parallel device stamping

    // Merge sparse matrix G: concatenate COO vectors
    G.rows.insert(G.rows.end(), other.G.rows.begin(), other.G.rows.end());
    G.cols.insert(G.cols.end(), other.G.cols.begin(), other.G.cols.end());
    G.values.insert(G.values.end(), other.G.values.begin(), other.G.values.end());

    // Update sparse matrix dimensions
    G.n_rows = std::max(G.n_rows, other.G.n_rows);
    G.n_cols = std::max(G.n_cols, other.G.n_cols);

    // Merge RHS vector b: element-wise addition
    std::size_t min_size = std::min(b.size(), other.b.size());
    for (std::size_t i = 0; i < min_size; ++i) {
        b[i] += other.b[i];
    }

    // Update system dimensions (should already match, but ensure consistency)
    num_nodes = std::max(num_nodes, other.num_nodes);
    num_branches = std::max(num_branches, other.num_branches);
    n_nodes = num_nodes;  // Backward compatibility
    n_branches = num_branches;
}

// ============================================================================
// Complex number implementations
// ============================================================================

void ComplexSparseMatrix::add_entry(std::uint32_t row, std::uint32_t col, Complex value) {
    // IMPORTANT: Do NOT skip zero entries here
    // Rationale: Same as SparseMatrix - device models can produce exact zero from
    // admittance cancellation. Skipping zeros causes sparse pattern to oscillate
    // during Newton iterations, which breaks KLU solver's assumption of fixed
    // sparsity pattern. Zero filtering is handled later in to_csc() if needed.

    rows.push_back(row);
    cols.push_back(col);
    values.push_back(value);

    // Update dimensions
    n_rows = std::max(n_rows, row + 1);
    n_cols = std::max(n_cols, col + 1);
}

void ComplexSparseMatrix::to_csc(std::vector<std::uint32_t>& col_ptr,
                                 std::vector<std::uint32_t>& row_idx,
                                 std::vector<Complex>& values_out) const {
    collect_columns(*this, col_ptr, row_idx, values_out);
}

void ComplexSparseMatrix::reserve(std::size_t estimated_nnz) {
    // Round up to multiple of 8 for SIMD-friendly allocation
    std::size_t padded_size = (estimated_nnz + 7) & ~std::size_t(7);
    rows.reserve(padded_size);
    cols.reserve(padded_size);
    values.reserve(padded_size);
}

void ComplexSparseMatrix::clear() {
    rows.clear();
    cols.clear();
    values.clear();
    n_rows = 0;
    n_cols = 0;
}

void ComplexMNASystem::resize(std::uint32_t nodes, std::uint32_t branches) {
    num_nodes = nodes;
    num_branches = branches;
    n_nodes = nodes;      // Backward compatibility
    n_branches = branches; // Backward compatibility
    std::uint32_t total_size = nodes + branches;

    I.resize(total_size, Complex(0.0, 0.0));
    V.resize(total_size, Complex(0.0, 0.0));

    Y.n_rows = total_size;
    Y.n_cols = total_size;
}

void ComplexMNASystem::zero() {
    // Parallelize vector zeroing for large systems
    // Threshold: 1000 elements (balance between parallelization benefit and overhead)
    const std::size_t parallel_threshold = 1000;
    std::size_t vec_size = I.size();

    if (vec_size >= parallel_threshold) {
        #ifdef _OPENMP
        #pragma omp parallel
        {
            #pragma omp for schedule(static) nowait
            for (std::size_t i = 0; i < vec_size; ++i) {
                I[i] = Complex(0.0, 0.0);
            }
            #pragma omp for schedule(static) nowait
            for (std::size_t i = 0; i < vec_size; ++i) {
                V[i] = Complex(0.0, 0.0);
            }
        }
        #else
        std::fill(I.begin(), I.end(), Complex(0.0, 0.0));
        std::fill(V.begin(), V.end(), Complex(0.0, 0.0));
        #endif
    } else {
        // Small systems: sequential is faster (avoid parallelization overhead)
        std::fill(I.begin(), I.end(), Complex(0.0, 0.0));
        std::fill(V.begin(), V.end(), Complex(0.0, 0.0));
    }

    Y.clear();

    // Reserve capacity for AC analysis
    // Same estimation as DC: size() * 5
    std::size_t estimated_nnz = size() * 5;
    Y.reserve(estimated_nnz);
}

void ComplexMNASystem::merge(const ComplexMNASystem& other) {
    // Merge thread-local complex MNA system into global system
    // This is used for parallel device stamping in AC analysis

    // Merge sparse matrix Y: concatenate COO vectors
    Y.rows.insert(Y.rows.end(), other.Y.rows.begin(), other.Y.rows.end());
    Y.cols.insert(Y.cols.end(), other.Y.cols.begin(), other.Y.cols.end());
    Y.values.insert(Y.values.end(), other.Y.values.begin(), other.Y.values.end());

    // Update sparse matrix dimensions
    Y.n_rows = std::max(Y.n_rows, other.Y.n_rows);
    Y.n_cols = std::max(Y.n_cols, other.Y.n_cols);

    // Merge current source vector I: element-wise addition
    std::size_t min_size = std::min(I.size(), other.I.size());
    for (std::size_t i = 0; i < min_size; ++i) {
        I[i] += other.I[i];
    }

    // Update system dimensions (should already match, but ensure consistency)
    num_nodes = std::max(num_nodes, other.num_nodes);
    num_branches = std::max(num_branches, other.num_branches);
    n_nodes = num_nodes;  // Backward compatibility
    n_branches = num_branches;
}

} // namespace kirimaspice
