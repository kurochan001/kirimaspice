// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/devices/tline_lossy.cpp
#include "kirimaspice/devices/tline_lossy.hpp"
#include "kirimaspice/devices/tline_lossless.hpp"
#include <fmt/format.h>
#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>
#include <utility>

namespace kirimaspice::devices {

TLineLossy::TLineLossy(DeviceId id, const std::string& name,
                       NodeId ap, NodeId an, NodeId bp, NodeId bn,
                       Real r_per_m, Real l_per_m, Real c_per_m, Real g_per_m,
                       Real td)
    : Device(id, name, DeviceType::TLINE_LOSSY),
      nodes_({ap, an, bp, bn}),
      r_per_m_(r_per_m), l_per_m_(l_per_m),
      c_per_m_(c_per_m), g_per_m_(g_per_m),
      td_(td),
      exponentials_(r_per_m / l_per_m, g_per_m / c_per_m, td),
      dual_(g_per_m / c_per_m > r_per_m / l_per_m) {
    if (!(l_per_m_ > 0.0) || !(c_per_m_ > 0.0) || !(td_ > 0.0)) {
        throw std::invalid_argument(fmt::format(
            "O line {}: L, C and TD must be above 0; the length is TD / sqrt(L C)", name));
    }
    length_ = td_ / std::sqrt(l_per_m_ * c_per_m_);

    at_once_ = dual_ ? std::sqrt(l_per_m_ / c_per_m_) : std::sqrt(c_per_m_ / l_per_m_);
    steady_ = at_once_ * std::accumulate(exponentials_.own.begin(), exponentials_.own.end(), 1.0);

    reset_state();
}

TLineLossy::TwoPort TLineLossy::two_port(Real omega) const {
    if (omega == 0.0 && !(r_per_m_ > 0.0)) {
        // Without R the DC line is a wire, V_A = V_B, with its shunt
        // conductance G length: Z is 0, and x coth(x) / Z and -x csch(x) / Z
        // are 1/Z + Y/3 and -1/Z + Y/6 there. 1/Z is the wire, as the
        // lossless line's coupling (TLineLossless::kDcCoupling); the rest is
        // Y in all, here half of G length on each port
        const Real k = TLineLossless::kDcCoupling;
        const Real half_g = 0.5 * g_per_m_ * length_;
        return {Complex(k + half_g, 0.0), Complex(-k, 0.0)};
    }
    const Complex z = Complex(r_per_m_, omega * l_per_m_) * length_;
    const Complex y = Complex(g_per_m_, omega * c_per_m_) * length_;
    const Complex x = std::sqrt(z * y);
    // x coth(x) and x csch(x), even in x: their series near 0, and their
    // limits x and 2 x exp(-x) where cosh and sinh would overflow
    Complex f, g;
    if (std::abs(x) < 1e-4) {
        const Complex x2 = x * x;
        f = 1.0 + x2 / 3.0;
        g = 1.0 - x2 / 6.0;
    } else if (x.real() > 30.0) {
        f = x;
        g = 2.0 * x * std::exp(-x);
    } else {
        f = x * std::cosh(x) / std::sinh(x);
        g = x / std::sinh(x);
    }
    return {f / z, -g / z};
}

void TLineLossy::stamp_dc_linear(MNASystem& mna, const DenseVector& node_voltages) const {
    (void)node_voltages;
    last_stamp_was_dc_ = true;
    last_stamp_was_first_stage_ = false;
    const int idx[4] = {
        (nodes_[0] == NODE_GND) ? -1 : static_cast<int>(nodes_[0] - 1),
        (nodes_[1] == NODE_GND) ? -1 : static_cast<int>(nodes_[1] - 1),
        (nodes_[2] == NODE_GND) ? -1 : static_cast<int>(nodes_[2] - 1),
        (nodes_[3] == NODE_GND) ? -1 : static_cast<int>(nodes_[3] - 1),
    };
    // The port currents in terms of u = (V_A, V_B), V_A = V(ap) - V(an) and
    // V_B = V(bp) - V(bn), each port's current entering its + node
    auto stamp = [&](Real y11, Real y12) {
        const Real y[2][2] = {{y11, y12}, {y12, y11}};
        const int plus[2] = {idx[0], idx[2]};
        const int minus[2] = {idx[1], idx[3]};
        for (int p = 0; p < 2; ++p) {
            for (int q = 0; q < 2; ++q) {
                if (plus[p] >= 0 && plus[q] >= 0) mna.G.add_entry(plus[p], plus[q], y[p][q]);
                if (plus[p] >= 0 && minus[q] >= 0) mna.G.add_entry(plus[p], minus[q], -y[p][q]);
                if (minus[p] >= 0 && plus[q] >= 0) mna.G.add_entry(minus[p], plus[q], -y[p][q]);
                if (minus[p] >= 0 && minus[q] >= 0) mna.G.add_entry(minus[p], minus[q], y[p][q]);
            }
        }
    };
    // The two-port at omega = 0, which AC stamps there too (stamp_ac)
    const TwoPort tp = two_port(0.0);
    stamp(tp.y11.real(), tp.y12.real());
}

void TLineLossy::stamp_ac(ComplexMNASystem& sys,
                          Real omega,
                          const DenseVector& dc_solution) const {
    (void)dc_solution; // unused
    const TwoPort tp = two_port(omega);
    const Complex Y11 = tp.y11;
    const Complex Y12 = tp.y12;
    const Complex Y21 = Y12;
    const Complex Y22 = Y11;

    // Node mapping
    const NodeId ap = nodes_[0];
    const NodeId an = nodes_[1];
    const NodeId bp = nodes_[2];
    const NodeId bn = nodes_[3];

    auto idx = [](NodeId n) { return (n == NODE_GND) ? -1 : static_cast<int>(n - 1); };
    int ap_idx = idx(ap), an_idx = idx(an), bp_idx = idx(bp), bn_idx = idx(bn);

    auto add = [&](int row, int col, const Complex& val) {
        if (row >= 0 && col >= 0) {
            sys.Y.add_entry(static_cast<std::uint32_t>(row),
                           static_cast<std::uint32_t>(col), val);
        }
    };

    // Port A currents: I_A = Y11*V_A + Y12*V_B (V_A = Vap-Van, V_B = Vbp-Vbn)
    add(ap_idx, ap_idx,  Y11);
    add(ap_idx, an_idx, -Y11);
    add(ap_idx, bp_idx,  Y12);
    add(ap_idx, bn_idx, -Y12);

    add(an_idx, ap_idx, -Y11);
    add(an_idx, an_idx,  Y11);
    add(an_idx, bp_idx, -Y12);
    add(an_idx, bn_idx,  Y12);

    // Port B currents: I_B = Y21*V_A + Y22*V_B
    add(bp_idx, ap_idx,  Y21);
    add(bp_idx, an_idx, -Y21);
    add(bp_idx, bp_idx,  Y22);
    add(bp_idx, bn_idx, -Y22);

    add(bn_idx, ap_idx, -Y21);
    add(bn_idx, an_idx,  Y21);
    add(bn_idx, bp_idx, -Y22);
    add(bn_idx, bn_idx,  Y22);
}

//------------------------------------------------------------------------------
// Transient: the convolutions of the class comment
//------------------------------------------------------------------------------

const TLineLossy::Passage& TLineLossy::passage(Real duration) const {
    // The durations of equal steps differ by the rounding of the times: 30
    // bits of them are enough. The result depends on the duration alone, not
    // on the ones before, so a step taken again has the same bits.
    int exponent = 0;
    const Real fraction = std::frexp(duration, &exponent);
    duration = std::ldexp(std::nearbyint(std::ldexp(fraction, 30)), exponent - 30);
    for (const Passage& known : passages_) {
        if (known.duration == duration) return known;
    }
    Passage& next = passages_[next_passage_];
    next_passage_ = (next_passage_ + 1) % passages_.size();
    const std::size_t n = exponentials_.rates.size();
    next.duration = duration;
    next.decay.resize(n);
    next.mean.resize(n);
    for (std::size_t k = 0; k < n; ++k) {
        const Real x = exponentials_.rates[k] * duration;
        const Real lost = -std::expm1(-x);
        next.decay[k] = 1.0 - lost;
        next.mean[k] = x > 0.0 ? lost / x : 1.0;
    }
    return next;
}

TLineLossy::Wave TLineLossy::wave_at(Real time) const {
    // Linear between the accepted points; before the first, the first (the
    // operating point's steady state); after the last, the last
    const auto first = waves_.begin() + static_cast<std::ptrdiff_t>(state_.first_wave);
    const auto after = std::upper_bound(first, waves_.end(), time,
                                        [](Real t, const Wave& wave) { return t < wave.time; });
    if (after == first) return *first;
    const Wave& before = *(after - 1);
    if (after == waves_.end()) return before;
    const Real share = (time - before.time) / (after->time - before.time);
    return {time, {std::lerp(before.port[0], after->port[0], share), std::lerp(before.port[1], after->port[1], share)}};
}

TLineLossy::Port TLineLossy::prepare(Real length) const {
    const std::size_t n = exponentials_.rates.size();
    if (step_.length != length) {
        step_.length = length;

        // x's own response: its part from x at the end of the step, and that
        // of the past
        {
            const Passage& over = passage(length);
            Real slope = 1.0;
            std::array<Real, 2> own{};
            for (std::size_t k = 0; k < n; ++k) slope += exponentials_.own[k] * (1.0 - over.mean[k]);
            for (std::size_t port = 0; port < 2; ++port) {
                const Real x = state_.x[port];
                const auto& filtered = state_.own[port];
                for (std::size_t k = 0; k < n; ++k) {
                    own[port] += exponentials_.own[k] * (over.mean[k] * x + over.decay[k] * (filtered[k] - x));
                }
                step_.own[port] = at_once_ * own[port];
            }
            step_.slope = at_once_ * slope;
        }

        // The waves that arrive during the step left TD earlier, in one or
        // more straight lines between points accepted then
        step_.through = state_.through;
        const Real end = state_.time + length - td_;
        Wave from = wave_at(state_.time - td_);
        from.time = state_.time - td_;
        std::size_t corner = state_.first_wave;
        while (true) {
            while (corner < waves_.size() && waves_[corner].time <= from.time + 1e-9 * length) ++corner;
            const bool last = corner == waves_.size() || waves_[corner].time >= end - 1e-9 * length;
            Wave to = last ? wave_at(end) : waves_[corner];
            to.time = last ? end : to.time;
            const Passage& over = passage(to.time - from.time);
            for (std::size_t port = 0; port < 2; ++port) {
                const Real u0 = from.port[1 - port];
                const Real u1 = to.port[1 - port];
                auto& filtered = step_.through[port];
                for (std::size_t k = 0; k < n; ++k) {
                    filtered[k] = u1 + (filtered[k] - u0) * over.decay[k] - (u1 - u0) * over.mean[k];
                }
            }
            from = to;
            if (last) break;
        }
        for (std::size_t port = 0; port < 2; ++port) {
            step_.arriving[port] = std::inner_product(exponentials_.through.begin(), exponentials_.through.end(),
                                                      step_.through[port].begin(),
                                                      exponentials_.at_once * from.port[1 - port]);
        }
    }
    // I = slope V + own - arriving; the dual, V = slope I + own + arriving
    Port result{dual_ ? 1.0 / step_.slope : step_.slope, {}};
    for (std::size_t port = 0; port < 2; ++port) {
        result.source[port] = dual_ ? (step_.own[port] + step_.arriving[port]) / step_.slope
                                    : step_.arriving[port] - step_.own[port];
    }
    return result;
}

void TLineLossy::stamp_transient(MNASystem& mna,
                         const DenseVector& node_voltages,
                         Real timestep,
                         IntegrationMethod method,
                         const BDFCoefficients* bdf_coef,
                         const TR_BDF2_Coefficients* tr_bdf2_coef) const {
    (void)node_voltages;
    (void)bdf_coef;

    last_timestep_ = timestep;
    last_stamp_was_dc_ = false;
    last_stamp_was_first_stage_ = method == IntegrationMethod::TR_BDF2 && tr_bdf2_coef != nullptr &&
                                  tr_bdf2_coef->stage == 1;

    const Port port = prepare(timestep);
    auto idx = [](NodeId n){ return (n == NODE_GND) ? -1 : static_cast<int>(n - 1); };
    const Real g = port.conductance;
    for (std::size_t p = 0; p < 2; ++p) {
        const int a = idx(nodes_[2 * p]);
        const int b = idx(nodes_[2 * p + 1]);
        if (a >= 0) {
            mna.G.add_entry(a, a, g);
            if (b >= 0) mna.G.add_entry(a, b, -g);
            mna.b[a] += port.source[p];
        }
        if (b >= 0) {
            mna.G.add_entry(b, b, g);
            if (a >= 0) mna.G.add_entry(b, a, -g);
            mna.b[b] -= port.source[p];
        }
    }
}

void TLineLossy::save_state() {
    // The waves that have arrived are dropped here, where no older state is
    // kept, and seldom, as the others move
    if (state_.first_wave > 1000 && 2 * state_.first_wave > waves_.size()) {
        waves_.erase(waves_.begin(), waves_.begin() + static_cast<std::ptrdiff_t>(state_.first_wave));
        state_.first_wave = 0;
    }
    saved_ = state_;
    saved_waves_ = waves_.size();
}

void TLineLossy::restore_state() {
    state_ = saved_;
    waves_.resize(saved_waves_);
    step_.length = -1.0;
}

void TLineLossy::reset_state() {
    const std::vector<Real> zero(exponentials_.rates.size(), 0.0);
    state_ = State{0.0, 0, {}, {zero, zero}, {zero, zero}};
    waves_.assign(1, Wave{0.0, {}});
    save_state();
    step_.length = -1.0;
    last_stamp_was_first_stage_ = false;
    last_stamp_was_dc_ = false;
}

std::array<Real, 2> TLineLossy::port_voltages(const DenseVector& node_voltages) const {
    // Ground at element 0 and node k at element k (Device::accept_solution)
    auto at = [&](NodeId n) { return (n == NODE_GND) ? 0.0 : node_voltages[n]; };
    return {at(nodes_[0]) - at(nodes_[1]), at(nodes_[2]) - at(nodes_[3])};
}

void TLineLossy::accept_solution(const DenseVector& node_voltages) {
    // TR-BDF2's first stage ends at t_n + gamma h, between two time points:
    // the line's clock and waves stay at t_n, from which the second stage
    // steps the whole h (stamp_transient)
    if (last_stamp_was_first_stage_) {
        return;
    }
    const std::array<Real, 2> voltages = port_voltages(node_voltages);
    if (last_stamp_was_dc_) {
        accept_steady_state(voltages);
        return;
    }

    const Port port = prepare(last_timestep_);
    const Passage& over = passage(last_timestep_);
    Wave wave{state_.time + last_timestep_, {}};
    for (std::size_t p = 0; p < 2; ++p) {
        const Real current = port.conductance * voltages[p] - port.source[p];
        const Real x = dual_ ? current : voltages[p];
        const Real other = dual_ ? voltages[p] : current;
        wave.port[p] = step_.slope * x + step_.own[p] + other;
        const Real before = std::exchange(state_.x[p], x);
        auto& filtered = state_.own[p];
        for (std::size_t k = 0; k < filtered.size(); ++k) {
            filtered[k] = x + (filtered[k] - before) * over.decay[k] - (x - before) * over.mean[k];
        }
    }
    std::swap(state_.through, step_.through);
    state_.time = wave.time;
    waves_.push_back(wave);
    while (state_.first_wave + 1 < waves_.size() && waves_[state_.first_wave + 1].time <= state_.time - td_) {
        ++state_.first_wave;
    }
    step_.length = -1.0;
}

void TLineLossy::accept_steady_state(const std::array<Real, 2>& voltages) {
    // An accepted operating point: the line has been in it for all t <= 0,
    // and every filter passes its constant input
    last_stamp_was_dc_ = false;
    const TwoPort dc = two_port(0.0);
    Wave wave{state_.time, {}};
    for (std::size_t p = 0; p < 2; ++p) {
        // The part of Y12 from the difference of the voltages, which is small
        // for the wire of a line without R
        const Real current = (dc.y11 + dc.y12).real() * voltages[p] - dc.y12.real() * (voltages[p] - voltages[1 - p]);
        state_.x[p] = dual_ ? current : voltages[p];
        wave.port[p] = steady_ * state_.x[p] + (dual_ ? voltages[p] : current);
    }
    for (std::size_t p = 0; p < 2; ++p) {
        std::fill(state_.own[p].begin(), state_.own[p].end(), state_.x[p]);
        std::fill(state_.through[p].begin(), state_.through[p].end(), wave.port[1 - p]);
    }
    state_.first_wave = 0;
    waves_.assign(1, wave);
    step_.length = -1.0;
    save_state();
}

} // namespace kirimaspice::devices
