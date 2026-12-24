// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/solvers/pencil_roots.hpp
#pragma once

#include "kirimaspice/core/matrix_types.hpp"
#include "kirimaspice/core/types.hpp"

#include <optional>
#include <vector>

namespace kirimaspice::solvers {

/// The finite values of s at which the matrix G + s E is singular, each as
/// often as its multiplicity, from the slowest to the fastest: the poles of a
/// linear circuit with the conductances G and the capacitances and
/// inductances E, or its zeros with the matrix bordered by the input and the
/// output. Both have the size of G; most rows of E are empty. Complex roots
/// come in exact conjugate pairs, and a root at the origin is exactly 0.
/// Nothing if G + s E is singular for every s.
///
/// The roots are s = sigma - 1/lambda with the eigenvalues lambda of
/// (G + sigma E)^-1 E, on the rows that E has. They are exact to about the
/// rounding error where |s| is near sigma, so a series of shifts sigma, 1e4
/// apart, gives each decade its own. An eigenvalue of 0, which stands for no
/// root (capacitors in a loop have one state less than their number), comes
/// out as a small number, so a root counts only within the range of its
/// shift. A very fast or a very slow one is looked at for itself: if the
/// rounding of G and E makes it (its condition number), it is at infinity or
/// at the origin.
std::optional<std::vector<Complex>> pencil_roots(const SparseMatrix& G, const SparseMatrix& E);

/// The eigenvalues of a real square matrix, given by its rows, with complex
/// ones in exact conjugate pairs. A matrix that is block triangular after a
/// permutation, as that of stages with buffers between them, is taken block
/// by block, so that equal stages give equal eigenvalues.
std::vector<Complex> eigenvalues(const std::vector<DenseVector>& matrix);

} // namespace kirimaspice::solvers
