// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/core/eigenvalues.cpp
#include "kirimaspice/core/eigenvalues.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <stdexcept>
#include <utility>

namespace kirimaspice::core {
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

} // namespace kirimaspice::core
