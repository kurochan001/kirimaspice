// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/devices/tline_lossy.hpp
#pragma once
#include "kirimaspice/devices/device.hpp"
#include "kirimaspice/devices/line_exponentials.hpp"
#include "kirimaspice/devices/wave_history.hpp"
#include <array>
#include <cmath>
#include <vector>

namespace kirimaspice::devices {

/// Lossy transmission line (O-element): R, L, C and G per unit length, and the
/// delay TD of the line without loss, which fixes its length TD / sqrt(L C).
/// DC and AC take the line's exact two-port (two_port). The transient takes
/// the same equations in time: with Yc the characteristic admittance and P the
/// propagation, * a convolution, and J the wave that a port sends out,
///   I_A = Yc * V_A - P * J_B,   J_A = Yc * V_A + I_A,   and the same for B.
/// Both responses are sums of decaying exponentials (LineExponentials), so
/// that each term of a convolution goes on from its value at the last time
/// point, exactly for voltages and waves that are linear between the points.
/// Where G/C is larger than R/L, Yc grows without bound towards DC for a small
/// R; the line's dual, with its characteristic impedance, does not:
///   V_A = Zc * I_A + P * E_B,   E_A = Zc * I_A + V_A.
/// Without distortion (R/L = G/C, also R = G = 0) there is no exponential, and
/// the line is the T line with a wave smaller by e^(-TD R/L).
class TLineLossy : public Device {
public:
    /// The delay TD: the step is no longer than it (Device::max_time_step), so
    /// that every delayed value is accepted
    Real max_time_step() const override { return td_; }
    std::vector<WaveCorner> sent_corners() const override {
        return {waves_.corner(td_, dual_ ? 1.0 : 1.0 / at_once_)};
    }

    TLineLossy(DeviceId id, const std::string& name,
               NodeId ap, NodeId an, NodeId bp, NodeId bn,
               Real r_per_m, Real l_per_m, Real c_per_m, Real g_per_m,
               Real td);

    ~TLineLossy() override = default;

    const std::vector<NodeId>& nodes() const override { return nodes_; }
    /// As those of a lossless line. A conductance G also connects each port at DC.
    std::vector<CurrentPath> current_paths(Flow flow) const override {
        const auto [ap, an, bp, bn] = std::tie(nodes_[0], nodes_[1], nodes_[2], nodes_[3]);
        if (flow == Flow::STEADY && !(g_per_m_ > 0.0)) return {{ap, bp, {{bn, an}}}};
        return {{ap, an}, {bp, bn}};
    }

    void stamp_dc_linear(MNASystem& mna,
                         const DenseVector& node_voltages) const override;

    void stamp_dc_nonlinear(MNASystem& mna,
                            const DenseVector& node_voltages) const override {
        (void)mna; (void)node_voltages; // linear device
    }

    void stamp_transient(MNASystem& mna,
                         const DenseVector& node_voltages,
                         Real timestep,
                         IntegrationMethod method,
                         const BDFCoefficients* bdf_coef = nullptr,
                         const TR_BDF2_Coefficients* tr_bdf2_coef = nullptr) const override;

    void stamp_ac(ComplexMNASystem& sys,
                  Real omega,
                  const DenseVector& dc_solution) const override;

    bool is_linear() const override { return true; }
    bool is_dynamic() const override { return true; }

    // Accessors
    Real r() const { return r_per_m_; }
    Real l() const { return l_per_m_; }
    Real c() const { return c_per_m_; }
    Real g() const { return g_per_m_; }
    Real td() const { return td_; }
    /// TD / sqrt(L C), in the unit of length of R, L, C and G
    Real length() const { return length_; }

    /// The line's admittance parameters at angular frequency omega:
    /// I_A = Y11 V_A + Y12 V_B, I_B = Y12 V_A + Y11 V_B. With the series
    /// impedance Z = (R + j omega L) length, the shunt admittance
    /// Y = (G + j omega C) length and x = sqrt(Z Y), Y11 = x coth(x) / Z and
    /// Y12 = -x csch(x) / Z (the telegrapher's equations). Z is 0 only at DC
    /// without R, where the line is a wire: there the result is the wire as
    /// the lossless line's DC coupling (TLineLossless::kDcCoupling), with
    /// half of G length on each port. DC and AC at omega = 0 stamp the same
    /// two-port.
    struct TwoPort {
        Complex y11, y12;
    };
    TwoPort two_port(Real omega) const;

private:
    std::vector<NodeId> nodes_; // [ap, an, bp, bn]
    Real r_per_m_;
    Real l_per_m_;
    Real c_per_m_;
    Real g_per_m_;
    Real td_;
    Real length_;

    LineExponentials exponentials_;
    bool dual_;    // the equations with Zc: x below is the current, not the voltage
    Real at_once_; // sqrt(C/L), or sqrt(L/C) of the dual: Yc or Zc at infinity
    Real steady_;  // Yc or Zc at DC

    /// The waves J (E of the dual) that left the ports at an accepted point
    using Waves = WaveHistory<2>;
    /// What an accepted point leaves to the next step, for the ports A and B:
    /// x, the voltage (the current of the dual), and the outputs of the
    /// low-pass filters of LineExponentials, for x and for the arriving wave
    struct State {
        Real time = 0.0;
        std::array<Real, 2> x{};
        std::array<std::vector<Real>, 2> own;
        std::array<std::vector<Real>, 2> through;
    };
    /// How the filters go on over a duration d in which their input goes from
    /// u0 to u1 in a straight line: z1 = u1 + (z0 - u0) decay - (u1 - u0) mean,
    /// with decay = e^(-rate d) and mean its average over d
    struct Passage {
        Real duration = -1.0;
        std::vector<Real> decay;
        std::vector<Real> mean;
    };
    /// A step from the last accepted point: x's own response at its end is
    /// slope x + own[port], and arriving[port] is the wave of the other port
    struct Step {
        Real length = -1.0;  // -1: none
        Real slope = 0.0;
        std::array<Real, 2> own{};
        std::array<Real, 2> arriving{};
        std::array<std::vector<Real>, 2> through;  // State::through at its end
    };
    /// The conductance of a port and its current source over the step
    /// (I = conductance V - source)
    struct Port {
        Real conductance;
        std::array<Real, 2> source;
    };

    const Passage& passage(Real duration) const;
    Port prepare(Real length) const;
    std::array<Real, 2> port_voltages(const DenseVector& node_voltages) const;
    void accept_steady_state(const std::array<Real, 2>& voltages);

    Waves waves_;
    State state_;
    State saved_;  // for restore_state

    mutable Step step_;
    mutable std::array<Passage, 8> passages_;  // the last durations
    mutable std::size_t next_passage_ = 0;
    mutable Real last_timestep_ = 0.0;
    // The last stamp was TR-BDF2's first stage, whose point t_n + gamma h is
    // not a time point of the line (accept_solution)
    mutable bool last_stamp_was_first_stage_ = false;
    // The last stamp was the operating point's: the line is in its steady
    // state (accept_solution)
    mutable bool last_stamp_was_dc_ = false;
    Checkpoint checkpoint() override {
        // The next trial saves its own rejection history before stamping.
        return [restore = checkpoint_fields(waves_, state_, last_timestep_, last_stamp_was_first_stage_,
                                            last_stamp_was_dc_),
                this] {
            restore();
            step_.length = -1.0;
        };
    }

    void save_state() override;
    void restore_state() override;
    void reset_state() override;
    void accept_solution(const DenseVector& node_voltages) override;
    /// The line has been at rest: what enters at time 0 comes with the first step
    void accept_initial_point(const DenseVector& /*node_voltages*/) override { reset_state(); }
};

} // namespace kirimaspice::devices
