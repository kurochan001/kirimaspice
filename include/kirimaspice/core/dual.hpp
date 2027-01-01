// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Forward-mode automatic differentiation: a value and its derivatives in N
// variables. A device equation written once for a scalar type T gives its
// current with T = Real, and its current and conductances with T = Dual.

#pragma once

#include "kirimaspice/core/types.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <utility>

namespace kirimaspice::core {

template <std::size_t N>
class Dual {
public:
    constexpr Dual() = default;
    /// A constant. The conversion is implicit so that equations can mix
    /// parameters, which do not depend on the variables, with Dual.
    constexpr Dual(Real v) : value(v) {}

    /// The variable `index` at `v`.
    static constexpr Dual variable(Real v, std::size_t index) {
        Dual x(v);
        x.slope[index] = 1.0;
        return x;
    }

    Real value = 0.0;
    std::array<Real, N> slope{};  ///< d value / d variable

    friend constexpr Dual operator-(const Dual& a) { return a.map(-a.value, -1.0); }

    friend constexpr Dual operator+(const Dual& a, const Dual& b) { return combine(a.value + b.value, a, 1.0, b, 1.0); }
    friend constexpr Dual operator+(const Dual& a, Real b) { return a.map(a.value + b, 1.0); }
    friend constexpr Dual operator+(Real a, const Dual& b) { return b + a; }

    friend constexpr Dual operator-(const Dual& a, const Dual& b) { return combine(a.value - b.value, a, 1.0, b, -1.0); }
    friend constexpr Dual operator-(const Dual& a, Real b) { return a.map(a.value - b, 1.0); }
    friend constexpr Dual operator-(Real a, const Dual& b) { return b.map(a - b.value, -1.0); }

    friend constexpr Dual operator*(const Dual& a, const Dual& b) {
        return combine(a.value * b.value, a, b.value, b, a.value);
    }
    friend constexpr Dual operator*(const Dual& a, Real b) { return a.map(a.value * b, b); }
    friend constexpr Dual operator*(Real a, const Dual& b) { return b * a; }

    friend constexpr Dual operator/(const Dual& a, const Dual& b) {
        const Real q = a.value / b.value;
        const Real inverse = 1.0 / b.value;
        return combine(q, a, inverse, b, -q * inverse);
    }
    friend constexpr Dual operator/(const Dual& a, Real b) { return a.map(a.value / b, 1.0 / b); }
    friend constexpr Dual operator/(Real a, const Dual& b) {
        const Real q = a / b.value;
        return b.map(q, -q / b.value);
    }

    constexpr Dual& operator+=(const Dual& b) { return *this = *this + b; }
    constexpr Dual& operator-=(const Dual& b) { return *this = *this - b; }
    constexpr Dual& operator*=(const Dual& b) { return *this = *this * b; }

    // The value alone decides a comparison: it selects the branch of the
    // equations, and the derivatives are those of the selected branch.
    friend constexpr bool operator<(const Dual& a, const Dual& b) { return a.value < b.value; }
    friend constexpr bool operator>(const Dual& a, const Dual& b) { return a.value > b.value; }
    friend constexpr bool operator<=(const Dual& a, const Dual& b) { return a.value <= b.value; }
    friend constexpr bool operator>=(const Dual& a, const Dual& b) { return a.value >= b.value; }

    // Of equal values the first is taken, as std::max and std::min do.
    friend constexpr Dual max(const Dual& a, const Dual& b) { return a.value < b.value ? b : a; }
    friend constexpr Dual min(const Dual& a, const Dual& b) { return b.value < a.value ? b : a; }
    friend constexpr Dual clamp(const Dual& x, Real low, Real high) {
        return x.value < low ? Dual(low) : high < x.value ? Dual(high) : x;
    }

    friend Dual abs(const Dual& x) { return x.value < 0.0 ? -x : x; }
    /// The derivative at zero, which is infinite, is taken as zero.
    friend Dual sqrt(const Dual& x) {
        const Real root = std::sqrt(x.value);
        return x.map(root, root == 0.0 ? 0.0 : 0.5 / root);
    }
    friend Dual exp(const Dual& x) {
        const Real e = std::exp(x.value);
        return x.map(e, e);
    }
    friend Dual log(const Dual& x) { return x.map(std::log(x.value), 1.0 / x.value); }
    friend Dual log1p(const Dual& x) { return x.map(std::log1p(x.value), 1.0 / (1.0 + x.value)); }
    friend Dual expm1(const Dual& x) { return x.map(std::expm1(x.value), std::exp(x.value)); }
    friend Dual tan(const Dual& x) {
        const Real t = std::tan(x.value);
        return x.map(t, 1.0 + t * t);
    }
    friend Dual tanh(const Dual& x) {
        const Real t = std::tanh(x.value);
        return x.map(t, (1.0 - t) * (1.0 + t));
    }

private:
    constexpr Dual(Real v, const std::array<Real, N>& s) : value(v), slope(s) {}

    // The slopes are written out one by one. With a loop over them, GCC 16
    // keeps them in memory through a whole equation, which then takes half as
    // long again.
    /// f(x) of value `v` and derivative `df`.
    constexpr Dual map(Real v, Real df) const { return map(v, df, std::make_index_sequence<N>{}); }
    template <std::size_t... I>
    constexpr Dual map(Real v, Real df, std::index_sequence<I...>) const {
        return Dual(v, {df * slope[I]...});
    }
    /// f(a, b) of value `v` and partial derivatives `da` and `db`.
    static constexpr Dual combine(Real v, const Dual& a, Real da, const Dual& b, Real db) {
        return combine(v, a, da, b, db, std::make_index_sequence<N>{});
    }
    template <std::size_t... I>
    static constexpr Dual combine(Real v, const Dual& a, Real da, const Dual& b, Real db, std::index_sequence<I...>) {
        return Dual(v, {da * a.slope[I] + db * b.slope[I]...});
    }
};

/// The value of a number that may carry derivatives.
constexpr Real value_of(Real x) { return x; }
template <std::size_t N>
constexpr Real value_of(const Dual<N>& x) { return x.value; }

}  // namespace kirimaspice::core
