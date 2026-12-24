// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// tests/unit/test_solver_refactorize_pattern_change.cpp
// Ensure refactorize detects sparsity pattern change and fallback works

#include <gtest/gtest.h>
#include "kirimaspice/core/matrix_types.hpp"
#include "kirimaspice/solvers/klu_solver.hpp"
#include "kirimaspice/solvers/solver_factory.hpp"

#include <vector>

using namespace kirimaspice;

TEST(SolverRefactorize, DetectsPatternChange_SuperLUMT) {
    // Force SuperLU_MT backend
    kirimaspice::solvers::set_cli_backend_override(std::make_optional<std::string>("SUPERLU_MT"));

    // Build a simple 3x3 diagonal matrix A0
    MNASystem sys0; sys0.resize(3, 0);
    sys0.G.add_entry(0,0, 2.0);
    sys0.G.add_entry(1,1, 3.0);
    sys0.G.add_entry(2,2, 4.0);
    sys0.b = {1.0, 1.0, 1.0};

    // First factorization
    auto solver = kirimaspice::solvers::make_solver(kirimaspice::solvers::choose_backend());
    ASSERT_TRUE(solver->analyze_and_factorize(sys0.G));

    // Change only values but keep pattern -> refactorize OK
    MNASystem sys1 = sys0;
    sys1.G.clear();
    sys1.G.n_rows = 3; sys1.G.n_cols = 3;
    sys1.G.add_entry(0,0, 5.0);
    sys1.G.add_entry(1,1, 6.0);
    sys1.G.add_entry(2,2, 7.0);
    EXPECT_TRUE(solver->refactorize(sys1.G));

    // Alter sparsity pattern (add off-diagonal entry) -> refactorize should fail
    MNASystem sys2 = sys1;
    sys2.G.add_entry(0,1, 0.1); // new non-zero, pattern changed
    EXPECT_FALSE(solver->refactorize(sys2.G));

    // Fallback: analyze full again should succeed
    EXPECT_TRUE(solver->analyze_and_factorize(sys2.G));

    kirimaspice::solvers::set_cli_backend_override(std::nullopt);
}

namespace {

struct Entry {
    std::uint32_t row, col;
    Real value;
};

SparseMatrix matrix_of(const std::vector<Entry>& entries) {
    SparseMatrix matrix;
    for (const auto& e : entries) matrix.add_entry(e.row, e.col, e.value);
    return matrix;
}

// A times x, from the entries
DenseVector product(const std::vector<Entry>& entries, const DenseVector& x) {
    DenseVector b(x.size(), 0.0);
    for (const auto& e : entries) b[e.row] += e.value * x[e.col];
    return b;
}

void expect_solution(solvers::KLUSolver& solver, const std::vector<Entry>& entries) {
    const DenseVector x{1.0, -2.0, 3.0};
    DenseVector solved;
    ASSERT_TRUE(solver.solve(product(entries, x), solved));
    for (std::size_t i = 0; i < x.size(); ++i) EXPECT_NEAR(solved[i], x[i], 1e-13) << i;
}

}  // namespace

// The solver keeps the places of the entries of the last matrix. Each matrix
// here differs from the one before in what may make them wrong: the values
// only, the order of the entries, how a coefficient is divided into entries,
// and the pattern.
TEST(SolverRefactorize, SolvesEveryMatrixWhateverTheOneBefore) {
    const std::vector<std::vector<Entry>> matrices{
        {{0, 0, 2.0}, {1, 1, 3.0}, {2, 2, 4.0}, {0, 1, -1.0}, {1, 0, -1.0}, {0, 0, 0.5}},
        {{0, 0, 7.0}, {1, 1, 5.0}, {2, 2, 6.0}, {0, 1, -2.0}, {1, 0, -3.0}, {0, 0, 1.5}},
        {{1, 1, 5.0}, {0, 0, 7.0}, {2, 2, 6.0}, {0, 1, -2.0}, {1, 0, -3.0}, {0, 0, 1.5}},
        {{1, 1, 5.0}, {0, 0, 7.0}, {2, 2, 6.0}, {0, 1, -2.0}, {1, 0, -3.0}, {1, 1, 1.5}},
        {{1, 1, 5.0}, {0, 0, 7.0}, {2, 2, 6.0}, {0, 1, -2.0}, {1, 2, -3.0}, {1, 1, 1.5}},
        {{1, 1, 5.0}, {0, 0, 7.0}, {2, 2, 6.0}, {0, 1, -2.0}, {1, 2, -3.0}},
    };
    solvers::KLUSolver solver;
    for (std::size_t i = 0; i < matrices.size(); ++i) {
        SCOPED_TRACE(i);
        ASSERT_TRUE(solver.analyze_and_factorize(matrix_of(matrices[i])));
        expect_solution(solver, matrices[i]);
    }
}

// A matrix that refactorize() refuses must not leave its places behind
TEST(SolverRefactorize, RefusedMatrixIsSolvedAfterANewAnalysis) {
    const std::vector<Entry> first{{0, 0, 2.0}, {1, 1, 3.0}, {2, 2, 4.0}};
    const std::vector<Entry> second{{0, 0, 2.0}, {1, 1, 3.0}, {2, 2, 4.0}, {0, 1, 1.0}, {1, 2, -1.0}};
    solvers::KLUSolver solver;
    ASSERT_TRUE(solver.analyze_and_factorize(matrix_of(first)));
    EXPECT_FALSE(solver.refactorize(matrix_of(second)));
    ASSERT_TRUE(solver.analyze_and_factorize(matrix_of(second)));
    expect_solution(solver, second);
    // and back, where the first matrix is the refused one
    EXPECT_FALSE(solver.refactorize(matrix_of(first)));
    EXPECT_FALSE(solver.refactorize(matrix_of(first)));
    ASSERT_TRUE(solver.analyze_and_factorize(matrix_of(first)));
    expect_solution(solver, first);
}

// A matrix with new values takes the pivots of the last one, which may be
// useless for it: here the first pivot falls from 2 to 1e-20 or to 0. The
// solution must be as exact as with pivots chosen for the new values.
TEST(SolverRefactorize, OldPivotsThatDoNotSuitTheNewValuesAreReplaced) {
    const auto with_corner = [](Real corner) {
        return std::vector<Entry>{{0, 0, corner}, {0, 1, 1.0}, {0, 2, 0.5}, {1, 0, 1.0}, {1, 1, 3.0},
                                  {1, 2, 1.0},    {2, 0, 0.5}, {2, 1, 1.0}, {2, 2, 4.0}};
    };
    for (const Real corner : {1e-20, 1e-9, 0.0, -2.0}) {
        SCOPED_TRACE(corner);
        solvers::KLUSolver solver;
        ASSERT_TRUE(solver.analyze_and_factorize(matrix_of(with_corner(2.0))));
        expect_solution(solver, with_corner(2.0));
        ASSERT_TRUE(solver.analyze_and_factorize(matrix_of(with_corner(corner))));
        expect_solution(solver, with_corner(corner));
        expect_solution(solver, with_corner(corner));  // the same factors again
        ASSERT_TRUE(solver.analyze_and_factorize(matrix_of(with_corner(2.0))));
        expect_solution(solver, with_corner(2.0));
    }
}

// The old pivots do not hide a singular matrix
TEST(SolverRefactorize, SingularAfterARegularMatrix) {
    const auto last = [](Real value) {
        return std::vector<Entry>{{0, 0, 1.0}, {0, 1, 2.0}, {1, 0, 2.0}, {1, 1, value}, {2, 2, 1.0}};
    };
    solvers::KLUSolver solver;
    ASSERT_TRUE(solver.analyze_and_factorize(matrix_of(last(5.0))));
    EXPECT_FALSE(solver.analyze_and_factorize(matrix_of(last(4.0))));
    EXPECT_TRUE(solver.singular_column().has_value());
    ASSERT_TRUE(solver.analyze_and_factorize(matrix_of(last(5.0))));
    expect_solution(solver, last(5.0));
}
