// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/core/eigenvalues.hpp
#pragma once

#include "kirimaspice/core/matrix_types.hpp"
#include "kirimaspice/core/types.hpp"

#include <vector>

namespace kirimaspice::core {

/// The eigenvalues of a real square matrix, given by its rows, with complex
/// ones in exact conjugate pairs. A matrix that is block triangular after a
/// permutation, as that of stages with buffers between them, is taken block
/// by block, so that equal stages give equal eigenvalues.
std::vector<Complex> eigenvalues(const std::vector<DenseVector>& matrix);

} // namespace kirimaspice::core
