// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/solvers/pencil_roots.cpp
#include "kirimaspice/solvers/pencil_roots.hpp"

#include "kirimaspice/solvers/solver_factory.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <stdexcept>
#include <utility>

namespace kirimaspice::solvers {
namespace {

constexpr Real kEpsilon = std::numeric_limits<Real>::epsilon();

using Rows = std::vector<DenseVector>;

/// The strongly connected components of the graph whose edge i -> j is a
/// nonzero element (Tarjan's algorithm, without recursion)
std::vector<std::vector<std::size_t>> components(const Rows& a) {
    constexpr std::size_t kNew = std::numeric_limits<std::size_t>::max();
    const std::size_t n = a.size();
    std::vector<std::size_t> order(n, kNew), low(n, 0), next(n, 0), open, path;
    std::vector<bool> is_open(n, false);
    std::vector<std::vector<std::size_t>> out;
    std::size_t count = 0;
    for (std::size_t start = 0; start < n; ++start) {
        if (order[start] != kNew) continue;
        path.push_back(start);
        while (!path.empty()) {
            const std::size_t i = path.back();
            if (order[i] == kNew) {
                order[i] = low[i] = count++;
                open.push_back(i);
                is_open[i] = true;
            }
            bool deeper = false;
            for (; next[i] < n && !deeper; ++next[i]) {
                const std::size_t j = next[i];
                if (a[i][j] == 0.0) continue;
                if (order[j] == kNew) {
                    path.push_back(j);
                    deeper = true;
                    break;  // j is looked at again when it is done
                }
                if (is_open[j]) low[i] = std::min(low[i], low[j]);
            }
            if (deeper) continue;
            path.pop_back();
            if (low[i] != order[i]) continue;
            out.emplace_back();
            std::size_t member;
            do {
                member = open.back();
                open.pop_back();
                is_open[member] = false;
                out.back().push_back(member);
            } while (member != i);
        }
    }
    return out;
}

/// Scale rows and columns by powers of two until each row is about as large as
/// its column, which leaves the eigenvalues as they are
void balance(Rows& a) {
    const std::size_t n = a.size();
    for (bool changed = true; changed;) {
        changed = false;
        for (std::size_t i = 0; i < n; ++i) {
            Real row = 0.0, column = 0.0;
            for (std::size_t j = 0; j < n; ++j) {
                if (j == i) continue;
                row += std::abs(a[i][j]);
                column += std::abs(a[j][i]);
            }
            if (row == 0.0 || column == 0.0) continue;
            const Real factor = std::exp2(std::round(0.5 * std::log2(row / column)));
            if (!(column * factor + row / factor < 0.95 * (column + row))) continue;
            for (std::size_t j = 0; j < n; ++j) {
                a[i][j] /= factor;
                a[j][i] *= factor;
            }
            changed = true;
        }
    }
}

/// To Hessenberg form, zero below the first subdiagonal, by reflections
void to_hessenberg(Rows& a) {
    const std::size_t n = a.size();
    DenseVector v(n);
    for (std::size_t k = 0; k + 2 < n; ++k) {
        Real scale = 0.0;
        for (std::size_t i = k + 1; i < n; ++i) scale = std::max(scale, std::abs(a[i][k]));
        if (scale == 0.0) continue;
        Real square = 0.0;
        for (std::size_t i = k + 1; i < n; ++i) {
            v[i] = a[i][k] / scale;
            square += v[i] * v[i];
        }
        const Real length = std::copysign(std::sqrt(square), v[k + 1]);
        v[k + 1] += length;
        const Real half = length * v[k + 1];  // half of v^T v
        if (half == 0.0) continue;
        for (std::size_t j = k; j < n; ++j) {
            Real sum = 0.0;
            for (std::size_t i = k + 1; i < n; ++i) sum += v[i] * a[i][j];
            sum /= half;
            for (std::size_t i = k + 1; i < n; ++i) a[i][j] -= sum * v[i];
        }
        for (std::size_t i = 0; i < n; ++i) {
            Real sum = 0.0;
            for (std::size_t j = k + 1; j < n; ++j) sum += a[i][j] * v[j];
            sum /= half;
            for (std::size_t j = k + 1; j < n; ++j) a[i][j] -= sum * v[j];
        }
        for (std::size_t i = k + 2; i < n; ++i) a[i][k] = 0.0;
    }
}

/// The eigenvalues of a matrix in one block: the QR algorithm in complex
/// numbers with the shift of Wilkinson (Golub and Van Loan, Matrix
/// Computations, sections 7.4 and 7.5)
std::vector<Complex> block_eigenvalues(Rows a) {
    const std::size_t n = a.size();
    if (n == 1) return {Complex(a[0][0], 0.0)};
    balance(a);
    to_hessenberg(a);
    std::vector<ComplexDenseVector> h(n);
    for (std::size_t i = 0; i < n; ++i) h[i].assign(a[i].begin(), a[i].end());

    std::vector<Complex> out(n);
    std::vector<std::pair<Real, Complex>> turns(n);
    std::size_t last = n - 1;
    int iterations = 0;
    while (true) {
        std::size_t first = last;
        while (first > 0) {
            const Real beside = std::abs(h[first - 1][first - 1]) + std::abs(h[first][first]);
            if (std::abs(h[first][first - 1]) <= kEpsilon * beside) {
                h[first][first - 1] = 0.0;
                break;
            }
            --first;
        }
        if (first == last) {
            out[last] = h[last][last];
            if (last == 0) break;
            --last;
            iterations = 0;
            continue;
        }
        if (++iterations > 300) throw std::runtime_error("the eigenvalues of the circuit did not converge");
        // The eigenvalue of the last 2x2 block that is nearer to its corner
        const Complex p = h[last - 1][last - 1], q = h[last - 1][last], r = h[last][last - 1], t = h[last][last];
        const Complex half = 0.5 * (p - t);
        const Complex root = std::sqrt(half * half + q * r);
        const Complex far = std::abs(half + root) > std::abs(half - root) ? half + root : half - root;
        Complex shift = far == Complex(0.0, 0.0) ? t : t - q * r / far;
        if (iterations % 10 == 0) shift = t + std::abs(r);  // out of a cycle
        for (std::size_t k = first; k <= last; ++k) h[k][k] -= shift;
        for (std::size_t k = first; k < last; ++k) {
            const Complex x = h[k][k], y = h[k + 1][k];
            const Real length = std::hypot(std::abs(x), std::abs(y));
            Real cosine = 1.0;
            Complex sine = 0.0;
            if (length > 0.0 && std::abs(x) > 0.0) {
                cosine = std::abs(x) / length;
                sine = (x / std::abs(x)) * std::conj(y) / length;
            } else if (length > 0.0) {
                cosine = 0.0;
                sine = 1.0;
            }
            turns[k] = {cosine, sine};
            for (std::size_t j = k; j <= last; ++j) {
                const Complex upper = h[k][j], lower = h[k + 1][j];
                h[k][j] = cosine * upper + sine * lower;
                h[k + 1][j] = -std::conj(sine) * upper + cosine * lower;
            }
        }
        for (std::size_t k = first; k < last; ++k) {
            const auto [cosine, sine] = turns[k];
            for (std::size_t i = first; i <= std::min(k + 1, last); ++i) {
                const Complex left = h[i][k], right = h[i][k + 1];
                h[i][k] = left * cosine + right * std::conj(sine);
                h[i][k + 1] = -left * sine + right * cosine;
            }
        }
        for (std::size_t k = first; k <= last; ++k) h[k][k] += shift;
    }

    // Those of a real matrix are real or in pairs
    std::vector<Complex> real, upper;
    for (const Complex& value : out) {
        if (std::abs(value.imag()) <= 1e-7 * std::abs(value)) real.emplace_back(value.real(), 0.0);
        else if (value.imag() > 0.0) upper.push_back(value);
    }
    if (real.size() + 2 * upper.size() != n) return out;
    for (const Complex& value : upper) {
        real.push_back(value);
        real.push_back(std::conj(value));
    }
    return real;
}

class Pencil {
public:
    Pencil(const SparseMatrix& G, const SparseMatrix& E) : G_(G), E_(E) {
        std::map<std::pair<std::uint32_t, std::uint32_t>, Real> sums;
        for (std::size_t k = 0; k < E.nnz(); ++k) sums[{E.rows[k], E.cols[k]}] += E.values[k];
        E_.clear();
        for (const auto& [at, value] : sums) {
            if (value == 0.0) continue;
            E_.add_entry(at.first, at.second, value);
            if (rows_.empty() || rows_.back() != at.first) {
                rows_.push_back(at.first);
                begins_.push_back(E_.nnz() - 1);
            }
        }
        begins_.push_back(E_.nnz());
        E_.n_rows = E_.n_cols = G.n_rows;
    }

    bool has_storage() const { return !rows_.empty(); }

    bool is_regular_at_origin() const { return make_solver(choose_backend())->analyze_and_factorize(G_); }

    /// E (G + s E)^-1 on the rows of E: det(G + t E) / det(G + s E) is
    /// det(1 + (t - s) of it). Nothing if G + s E is singular.
    std::optional<Rows> reduced(Real s) const {
        SparseMatrix sum = G_;
        for (std::size_t k = 0; k < E_.nnz(); ++k) sum.add_entry(E_.rows[k], E_.cols[k], s * E_.values[k]);
        const auto solver = make_solver(choose_backend());
        if (!solver->analyze_and_factorize(sum)) return std::nullopt;
        Rows out(rows_.size(), DenseVector(rows_.size()));
        DenseVector unit(G_.n_rows, 0.0), x;
        for (std::size_t j = 0; j < rows_.size(); ++j) {
            unit[rows_[j]] = 1.0;
            if (!solver->solve(unit, x)) return std::nullopt;
            unit[rows_[j]] = 0.0;
            for (std::size_t i = 0; i < rows_.size(); ++i) {
                Real value = 0.0, size = 0.0;
                for (std::size_t k = begins_[i]; k < begins_[i + 1]; ++k) {
                    const Real term = E_.values[k] * x[E_.cols[k]];
                    value += term;
                    size += std::abs(term);
                }
                if (!std::isfinite(value)) return std::nullopt;
                out[i][j] = std::abs(value) <= 16.0 * kEpsilon * size ? 0.0 : value;
            }
        }
        return out;
    }

    /// The smallest shift at which s E is not lost in the rounding of G
    Real smallest_visible_shift() const {
        Real conductance = 0.0, storage = std::numeric_limits<Real>::infinity();
        for (const Real value : G_.values) conductance = std::max(conductance, std::abs(value));
        for (std::size_t i = 0; i < rows_.size(); ++i) {
            Real largest = 0.0;
            for (std::size_t k = begins_[i]; k < begins_[i + 1]; ++k) largest = std::max(largest, std::abs(E_.values[k]));
            storage = std::min(storage, largest);
        }
        return 1e4 * kEpsilon * conductance / storage;
    }

    /// The root beside an estimate, improved by the vectors x and y with
    /// (G + s E) x = 0 and y^T (G + s E) = 0: s = -(y^T G x) / (y^T E x).
    /// Nothing if it follows from the rounding of G and E alone, its relative
    /// change being the condition number times that of the elements, or if the
    /// steps go to the origin, by 1/m of the way at a root of multiplicity m.
    std::optional<Complex> improved(const Complex estimate) const {
        Complex root = estimate;
        for (int round = 0; round < 12; ++round) {
            const Complex beside = root * (1.0 + 1e-9);
            const auto x = null_vector(beside, false), y = null_vector(beside, true);
            if (x.empty() || y.empty()) return std::nullopt;
            Real size = 0.0;
            Complex conductance = 0.0, storage = 0.0;
            for (std::size_t k = 0; k < G_.nnz(); ++k) {
                const Complex term = y[G_.rows[k]] * G_.values[k] * x[G_.cols[k]];
                conductance += term;
                size += std::abs(term);
            }
            for (std::size_t k = 0; k < E_.nnz(); ++k) {
                const Complex term = y[E_.rows[k]] * E_.values[k] * x[E_.cols[k]];
                storage += term;
                size += std::abs(term * root);
            }
            if (!(size * kEpsilon < 1e-4 * std::abs(storage * root))) return std::nullopt;
            Complex next = -conductance / storage;
            if (root.imag() == 0.0) next = next.real();
            const Real change = std::abs(next - root) / std::abs(root);
            root = next;
            if (change < 1e-12 || root == Complex(0.0, 0.0)) break;
        }
        if (std::abs(root) < 0.7 * std::abs(estimate)) return std::nullopt;
        // Farther away, it is another root
        return std::abs(root - estimate) < 0.1 * std::abs(estimate) ? root : estimate;
    }

private:
    /// x with (G + s E) x = 0, or with x^T (G + s E) = 0, for s beside a root
    ComplexDenseVector null_vector(Complex s, bool from_left) const {
        const std::uint32_t n = G_.n_rows;
        SparseMatrix parts;
        const auto add = [&](std::uint32_t row, std::uint32_t col, Complex value) {
            if (from_left) std::swap(row, col);
            parts.add_entry(row, col, value.real());
            parts.add_entry(row + n, col + n, value.real());
            if (value.imag() == 0.0) return;
            parts.add_entry(row, col + n, -value.imag());
            parts.add_entry(row + n, col, value.imag());
        };
        for (std::size_t k = 0; k < G_.nnz(); ++k) add(G_.rows[k], G_.cols[k], G_.values[k]);
        for (std::size_t k = 0; k < E_.nnz(); ++k) add(E_.rows[k], E_.cols[k], s * E_.values[k]);
        parts.n_rows = parts.n_cols = 2 * n;
        const auto solver = make_solver(choose_backend());
        if (!solver->analyze_and_factorize(parts)) return {};
        DenseVector right(2 * n), x;
        for (std::uint32_t i = 0; i < 2 * n; ++i) right[i] = 1.0 + 0.37 * std::sin(1.0 + i);
        for (int round = 0; round < 3; ++round) {
            if (!solver->solve(right, x)) return {};
            Real largest = 0.0;
            for (const Real value : x) largest = std::max(largest, std::abs(value));
            if (!(largest > 0.0) || !std::isfinite(largest)) return {};
            for (std::uint32_t i = 0; i < 2 * n; ++i) right[i] = x[i] / largest;
        }
        ComplexDenseVector out(n);
        for (std::uint32_t i = 0; i < n; ++i) out[i] = {right[i], right[i + n]};
        return out;
    }

    const SparseMatrix& G_;
    SparseMatrix E_;                    ///< Summed, row by row
    std::vector<std::uint32_t> rows_;   ///< Those of E that are not empty
    std::vector<std::size_t> begins_;   ///< Where each begins in E_
};

/// The distance from the origin that parts the roots of one shift from those
/// of the next, between 10 and 1000 times the shift: in the widest gap, so
/// that no root is on both sides or on none
Real border_above(Real shift, const std::vector<Complex>& roots) {
    std::vector<Real> sizes{10.0 * shift, 1000.0 * shift};
    for (const Complex& root : roots) {
        if (const Real size = std::abs(root); size > sizes[0] && size < sizes[1]) sizes.push_back(size);
    }
    std::ranges::sort(sizes);
    Real best = 0.0, border = 0.0;
    for (std::size_t k = 0; k + 1 < sizes.size(); ++k) {
        if (const Real gap = sizes[k + 1] / sizes[k]; gap > best) {
            best = gap;
            border = std::sqrt(sizes[k] * sizes[k + 1]);
        }
    }
    return border;
}

} // namespace

std::vector<Complex> eigenvalues(const std::vector<DenseVector>& matrix) {
    std::vector<Complex> out;
    for (const auto& members : components(matrix)) {
        Rows block(members.size(), DenseVector(members.size()));
        for (std::size_t i = 0; i < members.size(); ++i) {
            for (std::size_t j = 0; j < members.size(); ++j) block[i][j] = matrix[members[i]][members[j]];
        }
        const auto values = block_eigenvalues(std::move(block));
        out.insert(out.end(), values.begin(), values.end());
    }
    return out;
}

std::optional<std::vector<Complex>> pencil_roots(const SparseMatrix& G, const SparseMatrix& E) {
    const Pencil pencil(G, E);
    if (!pencil.has_storage()) {
        if (!pencil.is_regular_at_origin()) return std::nullopt;
        return std::vector<Complex>();
    }
    // With a root at the origin, G + s E is regular by s E alone
    const Real visible = pencil.is_regular_at_origin() ? 0.0 : pencil.smallest_visible_shift();
    constexpr std::array<Real, 8> kShifts{1e-12, 1e-8, 1e-4, 1e0, 1e4, 1e8, 1e12, 1e16};
    std::vector<Complex> roots;
    Real from = 0.0;
    std::optional<Real> first;
    for (const Real nominal : kShifts) {
        if (nominal < visible && nominal < kShifts.back()) continue;
        std::optional<Rows> matrix;
        Real shift = nominal;
        for (const Real factor : {1.0, 1.37, 0.71}) {  // beside a root there
            shift = factor * nominal;
            if ((matrix = pencil.reduced(shift))) break;
        }
        if (!matrix) continue;
        if (!first) first = nominal;
        std::vector<Complex> here;
        for (const Complex& value : eigenvalues(*matrix)) {
            if (value != Complex(0.0, 0.0)) here.push_back(shift - 1.0 / value);
        }
        const Real to = border_above(nominal, here);
        for (const Complex& root : here) {
            const Real size = std::abs(root);
            if (size < from || size >= to) continue;
            // A double root at the origin comes out as large as 1e-8 of the
            // shift, and one at infinity as small as 1e8 of it. The rounding
            // alone makes their distance from there.
            const bool small = size < 10.0 * *first, large = size > 1e11;
            if (!small && !large) {
                roots.push_back(root);
            } else if (const auto better = pencil.improved(root)) {
                roots.push_back(*better);
            } else if (small) {
                roots.emplace_back(0.0, 0.0);
            }
        }
        from = to;
    }
    if (!first) return std::nullopt;
    std::ranges::stable_sort(roots, {}, [](const Complex& root) { return std::abs(root); });
    return roots;
}

} // namespace kirimaspice::solvers
