// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/solvers/device_curvature.cpp
#include "kirimaspice/solvers/device_curvature.hpp"

#include "kirimaspice/devices/device.hpp"
#include "kirimaspice/devices/device_evaluation_error.hpp"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <utility>

namespace kirimaspice::solvers {

namespace {

// The moves of a voltage go up by factors of 2 from kSmallestMove volts to
// kLargestMove times its size, or times 1 V below 1 V; those of a branch
// current by kCurrentUnit amperes for each volt.
constexpr Real kSmallestMove = 1.0 / 8192;
constexpr Real kLargestMove = 1.0 / 8;
constexpr Real kCurrentUnit = 1e-3;
constexpr std::size_t kMostMoves = 30;

Real unit_of(std::size_t unknown, std::size_t num_nodes) { return unknown < num_nodes ? 1.0 : kCurrentUnit; }

using Values = std::vector<Complex>;

// The stamp of a device at moved voltages, as a dense matrix over the rows
// and columns that it touches
class MovedStamp {
public:
    MovedStamp(const devices::Device& device, CurvatureWorkspace& workspace)
        : device_(device), bias_(workspace.bias), x_(workspace.x), system_(workspace.system) {
        // The stamp may leave out a slope that is 0 at the bias, as that of
        // V(a)^2 at 0 V
        std::vector<std::uint32_t> terminals, read;
        for (const NodeId node : device.nodes()) {
            if (node != NODE_GND) terminals.push_back(node - 1);
        }
        for (const std::size_t k : device.unknowns_read(system_.num_nodes)) read.push_back(static_cast<std::uint32_t>(k));
        stamp(bias_);
        rows_ = united({&system_.Y.rows, &terminals});
        columns_ = united({&system_.Y.cols, &terminals, &read});
    }

    const std::vector<std::uint32_t>& rows() const { return rows_; }
    const std::vector<std::uint32_t>& columns() const { return columns_; }

    // The volts or amperes that a move of 1 stands for
    Real unit(std::size_t k) const { return unit_of(columns_[k], system_.num_nodes); }

    // How many moves, each twice the one before, reach kLargestMove
    std::size_t moves() const {
        Real size = 1.0;
        for (const auto column : columns_) size = std::max(size, std::abs(bias_[column]) / unit_of(column, system_.num_nodes));
        const Real count = std::log2(size * kLargestMove / kSmallestMove);
        return std::min(kMostMoves, static_cast<std::size_t>(std::ceil(count)) + 1);
    }

    // The values G + jC at the bias, with columns k and l moved
    Values at(std::size_t k = 0, Real by_k = 0.0, std::size_t l = 0, Real by_l = 0.0) {
        if (by_k != 0.0) x_[columns_[k]] += by_k * unit(k);
        if (by_l != 0.0) x_[columns_[l]] += by_l * unit(l);
        Values values(rows_.size() * columns_.size());
        if (stamp(x_)) {
            for (std::size_t e = 0; e < system_.Y.values.size(); ++e) {
                const auto row = place(rows_, system_.Y.rows[e]), column = place(columns_, system_.Y.cols[e]);
                if (row < rows_.size() && column < columns_.size()) {
                    values[row * columns_.size() + column] += system_.Y.values[e];
                }
            }
        } else {
            constexpr Real nan = std::numeric_limits<Real>::quiet_NaN();
            std::fill(values.begin(), values.end(), Complex(nan, nan));
        }
        if (by_k != 0.0) x_[columns_[k]] = bias_[columns_[k]];
        if (by_l != 0.0) x_[columns_[l]] = bias_[columns_[l]];
        return values;
    }

private:
    // At 1 rad/s, where the imaginary part is C
    bool stamp(const DenseVector& x) {
        system_.Y.rows.clear();
        system_.Y.cols.clear();
        system_.Y.values.clear();
        try {
            device_.stamp_ac(system_, 1.0, x);
        } catch (const devices::DeviceEvaluationError&) {
            return false;  // the move leaves the range of an expression
        }
        return true;
    }

    static std::size_t place(const std::vector<std::uint32_t>& sorted, std::uint32_t index) {
        const auto found = std::lower_bound(sorted.begin(), sorted.end(), index);
        return found != sorted.end() && *found == index ? static_cast<std::size_t>(found - sorted.begin())
                                                        : sorted.size();
    }

    static std::vector<std::uint32_t> united(std::initializer_list<const std::vector<std::uint32_t>*> lists) {
        std::vector<std::uint32_t> all;
        for (const auto* list : lists) all.insert(all.end(), list->begin(), list->end());
        std::sort(all.begin(), all.end());
        all.erase(std::unique(all.begin(), all.end()), all.end());
        return all;
    }

    const devices::Device& device_;
    const DenseVector& bias_;
    DenseVector& x_;
    ComplexMNASystem& system_;
    std::vector<std::uint32_t> rows_, columns_;
};

// The best of the estimates of a derivative, one for each move, from the
// smallest up. Rounding spoils those of small moves and the higher terms of
// the series those of wide ones; between them neighbours agree, and the one
// that lies closest to both of its neighbours is taken.
struct Estimate {
    Real value = std::numeric_limits<Real>::quiet_NaN();
    Real spread = std::numeric_limits<Real>::infinity();  // the distance to the farther neighbour
    std::size_t move = 0;
};

template <class At>
Estimate settle(std::size_t count, At at) {
    Estimate best;
    for (std::size_t j = 1; j + 1 < count; ++j) {
        const Real spread = std::max(std::abs(at(j) - at(j - 1)), std::abs(at(j) - at(j + 1)));
        if (spread < best.spread) best = {at(j), spread, j};
    }
    return best;
}

// Finds derivatives of one order (1 or 2) and judges them together
class Judge {
public:
    Judge(int order, Values& values) : order_(order), values_(values) {}

    // The estimates of entry `place`, `scale` the units of its moves
    void take(std::size_t place, const std::vector<Values>& estimates, std::size_t entry, Real scale) {
        const auto real = settle(estimates.size(), [&](std::size_t j) { return estimates[j][entry].real(); });
        const auto imag = settle(estimates.size(), [&](std::size_t j) { return estimates[j][entry].imag(); });
        values_[place] = Complex(real.value, imag.value) / scale;
        conductance_.add(real, order_);
        capacitance_.add(imag, order_);
    }

    bool finite() const { return conductance_.finite && capacitance_.finite; }
    // `largest` holds the largest G and C at any move
    bool settled(Complex largest) const {
        return conductance_.settled(largest.real()) && capacitance_.settled(largest.imag());
    }

private:
    struct Part {
        bool finite = true;
        Real largest = 0.0;                       // of the derivatives, per volt or unit of current
        std::vector<std::pair<Real, Real>> open;  // the spreads, and as changes of G or C over the move

        void add(const Estimate& e, int order) {
            finite = finite && std::isfinite(e.value) && std::isfinite(e.spread);
            largest = std::max(largest, std::abs(e.value));
            const Real move = std::ldexp(kSmallestMove, static_cast<int>(e.move));
            open.emplace_back(e.spread, e.spread * std::pow(move, order));
        }
        // An open derivative counts when it is one of the device's larger
        // ones and more than the rounding of the stamp
        bool settled(Real most) const {
            return std::none_of(open.begin(), open.end(), [&](const auto& o) {
                return o.first > 0.05 * largest && o.second > 1e-6 * most;
            });
        }
    };

    int order_;
    Values& values_;
    Part conductance_, capacitance_;
};

}  // namespace

SmallSignal SmallSignal::conjugate() const {
    SmallSignal other{-omega, x};
    for (auto& value : other.x) value = std::conj(value);
    return other;
}

CurvatureWorkspace::CurvatureWorkspace(const DenseVector& at, std::uint32_t num_nodes, std::uint32_t num_branches)
    : bias(at), x(at) {
    system.resize(num_nodes, num_branches);
}

DeviceCurvature::DeviceCurvature(const devices::Device& device, CurvatureWorkspace& workspace) {
    MovedStamp stamp(device, workspace);
    rows_ = stamp.rows();
    columns_ = stamp.columns();
    const std::size_t n = columns_.size(), entries = rows_.size() * n;
    d1_.resize(entries * n);
    d2_.resize(entries * n * n);
    if (entries == 0) return;

    Judge first(1, d1_), second(2, d2_);
    Complex largest;
    const auto look = [&](Values values) {
        for (const auto& v : values) {
            if (std::isfinite(v.real())) largest.real(std::max(largest.real(), std::abs(v.real())));
            if (std::isfinite(v.imag())) largest.imag(std::max(largest.imag(), std::abs(v.imag())));
        }
        return values;
    };
    const std::size_t moves = stamp.moves();
    const Values centre = look(stamp.at());
    std::vector<Values> slope(moves - 1, Values(entries)), bend(moves - 1, Values(entries));
    const auto move_of = [](std::size_t j) { return std::ldexp(kSmallestMove, static_cast<int>(j)); };

    // Each estimate takes the moves j and j + 1, h and 2h: the fourth-order
    // central differences of the slope and the curvature
    for (std::size_t k = 0; k < n; ++k) {
        std::vector<Values> up, down;
        for (std::size_t j = 0; j < moves; ++j) {
            up.push_back(look(stamp.at(k, move_of(j))));
            down.push_back(look(stamp.at(k, -move_of(j))));
        }
        for (std::size_t j = 0; j + 1 < moves; ++j) {
            const Real h = move_of(j);
            for (std::size_t e = 0; e < entries; ++e) {
                slope[j][e] = (8.0 * (up[j][e] - down[j][e]) - (up[j + 1][e] - down[j + 1][e])) / (12.0 * h);
                bend[j][e] = (16.0 * (up[j][e] + down[j][e]) - (up[j + 1][e] + down[j + 1][e]) - 30.0 * centre[e]) /
                             (12.0 * h * h);
            }
        }
        const Real unit = stamp.unit(k);
        for (std::size_t e = 0; e < entries; ++e) {
            first.take(e * n + k, slope, e, unit);
            second.take((e * n + k) * n + k, bend, e, unit * unit);
        }

        // and those of the mixed derivative, (4 D(h) - D(2h)) / 3 of the
        // difference D over the four corners
        for (std::size_t l = 0; l < k; ++l) {
            std::vector<Values> corners;
            for (std::size_t j = 0; j < moves; ++j) {
                const Real h = move_of(j);
                Values sum(entries);
                for (const Real by_k : {-h, h}) {
                    for (const Real by_l : {-h, h}) {
                        const Values values = look(stamp.at(k, by_k, l, by_l));
                        const Real sign = (by_k > 0) == (by_l > 0) ? 1.0 : -1.0;
                        for (std::size_t e = 0; e < entries; ++e) sum[e] += sign * values[e] / (4.0 * h * h);
                    }
                }
                corners.push_back(std::move(sum));
            }
            for (std::size_t j = 0; j + 1 < moves; ++j) {
                for (std::size_t e = 0; e < entries; ++e) {
                    bend[j][e] = (4.0 * corners[j][e] - corners[j + 1][e]) / 3.0;
                }
            }
            for (std::size_t e = 0; e < entries; ++e) {
                second.take((e * n + k) * n + l, bend, e, unit * stamp.unit(l));
                d2_[(e * n + l) * n + k] = d2_[(e * n + k) * n + l];
            }
        }
    }
    finite_ = first.finite() && second.finite();
    settled_ = first.settled(largest) && second.settled(largest);
}

void DeviceCurvature::add_second(ComplexDenseVector& current, Real factor, const SmallSignal& a,
                                 const SmallSignal& b) const {
    const std::size_t n = columns_.size();
    std::size_t at = 0;
    for (const auto row : rows_) {
        Complex sum;
        for (const auto c : columns_) {
            Complex slope;
            for (std::size_t k = 0; k < n; ++k, ++at) {
                slope += Complex(0.5 * d1_[at].real(), b.omega * d1_[at].imag()) * a.x[columns_[k]];
            }
            sum += slope * b.x[c];
        }
        current[row] += factor * sum;
    }
}

void DeviceCurvature::add_third(ComplexDenseVector& current, Real factor, const SmallSignal& a, const SmallSignal& b,
                                const SmallSignal& c) const {
    const std::size_t n = columns_.size();
    std::size_t at = 0;
    for (const auto row : rows_) {
        Complex sum;
        for (const auto column : columns_) {
            Complex slope;
            for (std::size_t k = 0; k < n; ++k) {
                for (std::size_t l = 0; l < n; ++l, ++at) {
                    slope += Complex(d2_[at].real() / 6.0, 0.5 * c.omega * d2_[at].imag()) * a.x[columns_[k]] *
                             b.x[columns_[l]];
                }
            }
            sum += slope * c.x[column];
        }
        current[row] += factor * sum;
    }
}

}  // namespace kirimaspice::solvers
