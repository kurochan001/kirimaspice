// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/devices/waveform.hpp
#pragma once
#include "kirimaspice/core/types.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kirimaspice::devices {

/// The transient waveform of an independent source (VoltageSource,
/// CurrentSource): its value, in volts or amperes, at a time of the transient
class Waveform {
public:
    virtual ~Waveform() = default;

    /// The shape for a transient with this TSTEP and TSTOP, where it depends on
    /// them, as with omitted timing arguments, or on the seed of its random
    /// numbers (RandomWaveform). An empty result keeps the reference shape.
    virtual std::shared_ptr<const Waveform> for_transient(Real step, Real stop, std::uint64_t seed) const {
        (void)step;
        (void)stop;
        (void)seed;
        return {};
    }
    virtual const Waveform& reference_shape() const { return *this; }

    /// A cycle that repeats indefinitely from phase zero. Finite trains,
    /// delayed starts and unspecified shapes have no such period.
    virtual std::optional<Real> steady_period() const { return std::nullopt; }

    /// Evaluate waveform at given time
    /// @param time Simulation time (seconds)
    /// @return The value at time t
    virtual Real evaluate(Real time) const = 0;

    /// Whether the DC value of the source is added to the waveform, rather than
    /// replaced by it
    virtual bool adds_to_dc() const { return false; }

    /// The times in (0, t_stop) at which the waveform or its slope jumps,
    /// appended to out: the transient steps onto each of them
    /// (TransientSolver), as SPICE does at the breakpoints of a source. A
    /// periodic waveform gives those of its first `periods` periods.
    virtual void breakpoints(Real t_stop, std::size_t periods, std::vector<Real>& out) const {
        (void)t_stop;
        (void)periods;
        (void)out;
    }
};

/// The seed of the source of that name, in either case, in a netlist with that
/// seed: every source has random numbers of its own (random_waveform.cpp)
std::uint64_t source_seed(std::uint64_t netlist_seed, const std::string& source);

/// The netlist shape and, while a transient runs, the shape resolved for
/// its TSTEP and TSTOP. Each independent source owns its run-time state.
class SourceWaveform {
public:
    void set(std::shared_ptr<const Waveform> shape) {
        reference_ = std::move(shape);
        active_.reset();
    }

    void begin(Real step, Real stop, std::uint64_t seed) {
        active_ = reference_ ? reference_->for_transient(step, stop, seed) : nullptr;
    }
    void end() { active_.reset(); }

    const Waveform* get() const {
        if (active_) return active_.get();
        return reference_ ? &reference_->reference_shape() : nullptr;
    }

    /// The value of the source at a time, or its DC value without a waveform
    Real value(Real time, Real dc) const {
        const Waveform* shape = get();
        if (!shape) return dc;
        return shape->evaluate(time) + (shape->adds_to_dc() ? dc : 0.0);
    }

private:
    std::shared_ptr<const Waveform> reference_;
    std::shared_ptr<const Waveform> active_;
};

/// Sinusoidal waveform, SPICE syntax SIN(VO VA FREQ TD THETA PHASE NCYCLES):
///   VO + VA sin(PHASE) before TD, and from TD on
///   VO + VA exp(-THETA (t - TD)) sin(2 pi FREQ (t - TD) + PHASE)
/// with PHASE in degrees (ngspice-47 holds VO + VA sin(PHASE) before TD too).
/// After NCYCLES periods, unless it is 0, the value stays at that of their end.
class SinWaveform : public Waveform {
public:
    void breakpoints(Real t_stop, std::size_t /*periods*/, std::vector<Real>& out) const override {
        if (delay_ > 0.0 && delay_ < t_stop) {
            out.push_back(delay_);
        }
        if (delay_ + length_ > 0.0 && delay_ + length_ < t_stop) out.push_back(delay_ + length_);
    }

    SinWaveform(Real offset, Real amplitude, Real frequency,
                Real delay = 0.0, Real damping = 0.0, Real phase = 0.0, Real cycles = 0.0)
        : offset_(offset)
        , amplitude_(amplitude)
        , frequency_(frequency)
        , delay_(delay)
        , damping_(damping)
        , phase_(phase * M_PI / 180.0)  // Convert degrees to radians
        , length_(cycles > 0.0 && frequency > 0.0 ? cycles / frequency : std::numeric_limits<Real>::infinity())
    {}

    std::optional<Real> steady_period() const override {
        if (frequency_ > 0 && delay_ == 0 && damping_ == 0 && std::isinf(length_)) return 1.0 / frequency_;
        return std::nullopt;
    }

    Real evaluate(Real time) const override {
        if (time < delay_) {
            return offset_ + amplitude_ * std::sin(phase_);
        }

        Real t = std::min(time - delay_, length_);
        Real omega = 2.0 * M_PI * frequency_;
        Real decay = (damping_ != 0.0) ? std::exp(-damping_ * t) : 1.0;

        return offset_ + amplitude_ * decay * std::sin(omega * t + phase_);
    }

private:
    Real offset_;     // VO (V)
    Real amplitude_;  // VA (V)
    Real frequency_;  // FREQ (Hz)
    Real delay_;      // TD (s)
    Real damping_;    // THETA (1/s)
    Real phase_;      // PHASE (radians)
    Real length_;     // NCYCLES / FREQ (s)
};

/// Pulse waveform: Rectangular pulse train
/// SPICE syntax: PULSE(V1 V2 TD TR TF PW PER NP)
/// - V1: Initial value (V)
/// - V2: Pulsed value (V)
/// - TD: Delay time (s)
/// - TR: Rise time (s)
/// - TF: Fall time (s)
/// - PW: Pulse width (s)
/// - PER: Period (s)
/// - NP: Number of pulses, after which it stays at V1; 0: no end
class PulseWaveform : public Waveform {
public:
    /// The four corners of each period: TD + k PER + {0, TR, TR + PW, TR + PW + TF}
    void breakpoints(Real t_stop, std::size_t periods, std::vector<Real>& out) const override {
        const Real corners[] = {0.0, rise_time_, rise_time_ + pulse_width_,
                                rise_time_ + pulse_width_ + fall_time_};
        for (std::size_t k = 0; k < periods; ++k) {
            const Real start = delay_ + static_cast<Real>(k) * period_;
            if (start >= t_stop || (pulses_ > 0.0 && static_cast<Real>(k) >= pulses_)) {
                break;
            }
            for (const Real c : corners) {
                if (start + c > 0.0 && start + c < t_stop) {
                    out.push_back(start + c);
                }
            }
            if (period_ <= 0.0) {
                break;  // one pulse
            }
        }
    }

    PulseWaveform(Real v1, Real v2, Real delay, Real rise_time,
                  Real fall_time, Real pulse_width, Real period, Real pulses = 0.0)
        : v1_(v1)
        , v2_(v2)
        , delay_(delay)
        , rise_time_(rise_time)
        , fall_time_(fall_time)
        , pulse_width_(pulse_width)
        , period_(period)
        , pulses_(pulses)
    {}

    std::optional<Real> steady_period() const override {
        if (delay_ == 0 && pulses_ == 0 && period_ > 0 && rise_time_ >= 0 && fall_time_ >= 0 &&
            pulse_width_ >= 0 && rise_time_ + pulse_width_ + fall_time_ <= period_) return period_;
        return std::nullopt;
    }

    /// The value at a time. On a corner the value is the one from before
    /// it (the left limit), as PWL's is on a time given twice: with TR = 0
    /// the pulse is V1 on TD + k PER and V2 after it, with TF = 0 it is V2
    /// on TD + k PER + TR + PW and V1 after it. So the transient, which
    /// steps onto each corner (breakpoints), has the old level at the point
    /// on the corner and the new one at the next point, and the operating
    /// point of a pulse with TD = TR = 0 takes V1. A time within a few
    /// roundings of a corner is on it, as the transient's time on a corner,
    /// a sum of steps, can differ from the corner by a rounding.
    Real evaluate(Real time) const override {
        const Real on_corner =
            16.0 * std::numeric_limits<Real>::epsilon() * (std::abs(time) + std::abs(delay_));
        if (time <= delay_ + on_corner) {
            return v1_;
        }
        if (pulses_ > 0.0 && period_ > 0.0 && time > delay_ + pulses_ * period_ + on_corner) return v1_;

        // Time within the current period, in (0, PER]: the start of a
        // period is the end of the one before
        Real t = time - delay_;
        if (period_ > 0.0) {
            t = std::fmod(t, period_);
            if (t <= on_corner) {
                t = period_;
            }
        }

        // Rising edge: (0, TR)
        if (t < rise_time_) {
            Real fraction = t / rise_time_;
            return v1_ + (v2_ - v1_) * fraction;
        }

        // High level: [TR, TR+PW], its end included
        if (t <= rise_time_ + pulse_width_ + on_corner) {
            return v2_;
        }

        // Falling edge: (TR+PW, TR+PW+TF)
        if (t < rise_time_ + pulse_width_ + fall_time_) {
            Real t_fall = t - rise_time_ - pulse_width_;
            Real fraction = t_fall / fall_time_;
            return v2_ - (v2_ - v1_) * fraction;
        }

        // Low level: [TR+PW+TF, PER]
        return v1_;
    }

private:
    Real v1_;          // Initial value (V)
    Real v2_;          // Pulsed value (V)
    Real delay_;       // TD (s)
    Real rise_time_;   // TR (s)
    Real fall_time_;   // TF (s)
    Real pulse_width_; // PW (s)
    Real period_;      // PER (s)
    Real pulses_;      // NP
};

/// Piecewise linear waveform, PWL(T1 V1 T2 V2 ...) [R=<time>] [TD=<delay>]:
/// V1 before T1, straight lines between the points and the last value after
/// them, all of it TD later. With R, one of the times but the last, the part
/// from there to the last point repeats for ever, as in ngspice-47. On a time
/// given twice the value is the first one, the level before the jump.
class PWLWaveform : public Waveform {
public:
    /// points: (time, value), sorted by time; repeat_from: R
    explicit PWLWaveform(std::vector<std::pair<Real, Real>> points, Real delay = 0.0,
                         std::optional<Real> repeat_from = std::nullopt)
        : points_(std::move(points)), delay_(delay), repeat_from_(repeat_from) {
        if (points_.empty()) {
            throw std::invalid_argument("PWLWaveform: points vector cannot be empty");
        }
        const auto on_repeat = [&](const auto& point) { return point.first == *repeat_from_; };
        if (repeat_from_ && (std::ranges::none_of(points_, on_repeat) || !(period() > 0.0))) {
            throw std::invalid_argument("the time R of a PWL must be that of one of its points, but not of the last");
        }
    }

    void breakpoints(Real t_stop, std::size_t periods, std::vector<Real>& out) const override {
        for (std::size_t k = 0; k < periods; ++k) {
            const Real shift = delay_ + (k ? static_cast<Real>(k) * period() : 0.0);
            if (k > 0 && *repeat_from_ + shift >= t_stop) return;
            for (const auto& [time, value] : points_) {
                if (k > 0 && time <= *repeat_from_) continue;
                if (time + shift > 0.0 && time + shift < t_stop) out.push_back(time + shift);
            }
            if (!repeat_from_) return;
        }
    }

    Real evaluate(Real time) const override {
        // A time within a few roundings of a point is on it (PulseWaveform::evaluate)
        const Real on_point = 16.0 * std::numeric_limits<Real>::epsilon() * (std::abs(time) + std::abs(delay_));
        Real t = time - delay_;
        const auto& [end, last] = points_.back();
        if (repeat_from_ && t > end + on_point) {
            t = std::fmod(t - *repeat_from_, period());
            t = t <= on_point ? end : *repeat_from_ + t;  // the start of a period is the end of the one before
        }
        const auto next = std::ranges::lower_bound(points_, t - on_point, {}, &std::pair<Real, Real>::first);
        if (next == points_.end()) return last;
        if (next == points_.begin() || next->first <= t) return next->second;
        const auto& [t1, v1] = *(next - 1);
        return v1 + (next->second - v1) * ((t - t1) / (next->first - t1));
    }

private:
    Real period() const { return points_.back().first - *repeat_from_; }

    std::vector<std::pair<Real, Real>> points_;  // (time, value)
    Real delay_;
    std::optional<Real> repeat_from_;
};

/// Exponential waveform, SPICE syntax EXP(V1 V2 TD1 TAU1 TD2 TAU2):
///   V1 before TD1,
///   V1 + (V2 - V1) (1 - exp(-(t - TD1) / TAU1)) from TD1 to TD2,
///   and from TD2 on that plus (V1 - V2) (1 - exp(-(t - TD2) / TAU2))
class ExpWaveform : public Waveform {
public:
    ExpWaveform(Real v1, Real v2, Real td1, Real tau1, Real td2, Real tau2)
        : v1_(v1), v2_(v2), td1_(td1), tau1_(tau1), td2_(td2), tau2_(tau2) {}

    void breakpoints(Real t_stop, std::size_t /*periods*/, std::vector<Real>& out) const override {
        for (const Real t : {td1_, td2_}) {
            if (t > 0.0 && t < t_stop) {
                out.push_back(t);
            }
        }
    }

    Real evaluate(Real time) const override {
        if (time < td1_) {
            return v1_;
        }
        Real value = v1_ + (v2_ - v1_) * (1.0 - std::exp(-(time - td1_) / tau1_));
        if (time >= td2_) {
            value += (v1_ - v2_) * (1.0 - std::exp(-(time - td2_) / tau2_));
        }
        return value;
    }

private:
    Real v1_, v2_, td1_, tau1_, td2_, tau2_;
};

/// Single-frequency FM waveform, SFFM(VO VA FC MDI FS TD PHASEM PHASEC), as
/// ngspice-47 gives it (src/spicelib/devices/vsrc/vsrcload.c, Modified BSD,
/// read 2026-11-21): 0 up to TD, then, with t = time - TD,
///   VO + VA sin(2 pi FC t + PHASEC + MDI sin(2 pi FS t + PHASEM))
/// with the phases in degrees. The parser gives the defaults of the
/// arguments left out and keeps MDI within 0 and FC/FS (make_waveform).
class SffmWaveform : public Waveform {
public:
    SffmWaveform(Real offset, Real amplitude, Real carrier, Real modulation_index,
                 Real signal, Real delay = 0.0, Real signal_phase_deg = 0.0,
                 Real carrier_phase_deg = 0.0)
        : offset_(offset), amplitude_(amplitude), carrier_(carrier),
          modulation_index_(modulation_index), signal_(signal), delay_(delay),
          signal_phase_(signal_phase_deg * M_PI / 180.0),
          carrier_phase_(carrier_phase_deg * M_PI / 180.0) {}

    /// TD, where the value jumps from 0
    void breakpoints(Real t_stop, std::size_t /*periods*/, std::vector<Real>& out) const override {
        if (delay_ > 0.0 && delay_ < t_stop) out.push_back(delay_);
    }

    Real evaluate(Real time) const override {
        const Real t = time - delay_;
        if (t <= 0.0) {
            return 0.0;
        }
        return offset_ + amplitude_ * std::sin(2.0 * M_PI * carrier_ * t + carrier_phase_ +
                                               modulation_index_ *
                                                   std::sin(2.0 * M_PI * signal_ * t + signal_phase_));
    }

private:
    Real offset_, amplitude_, carrier_, modulation_index_, signal_, delay_, signal_phase_,
        carrier_phase_;
};

/// Amplitude-modulated waveform, AM(VO VMO VMA FM FC TD PHASEM PHASEC), as
/// ngspice-47 gives it (src/spicelib/devices/vsrc/vsrcload.c, Modified BSD,
/// read 2026-12-25): 0 up to TD, then, with t = time - TD,
///   VO + (VMO + VMA sin(2 pi FM t + PHASEM)) sin(2 pi FC t + PHASEC)
/// with the phases in degrees
class AmWaveform : public Waveform {
public:
    AmWaveform(Real offset, Real carrier_amplitude, Real modulation, Real signal, Real carrier, Real delay = 0.0,
               Real signal_phase_deg = 0.0, Real carrier_phase_deg = 0.0)
        : offset_(offset), carrier_amplitude_(carrier_amplitude), modulation_(modulation), signal_(signal),
          carrier_(carrier), delay_(delay), signal_phase_(signal_phase_deg * M_PI / 180.0),
          carrier_phase_(carrier_phase_deg * M_PI / 180.0) {}

    /// TD, where the value jumps from 0
    void breakpoints(Real t_stop, std::size_t /*periods*/, std::vector<Real>& out) const override {
        if (delay_ > 0.0 && delay_ < t_stop) out.push_back(delay_);
    }

    Real evaluate(Real time) const override {
        const Real t = time - delay_;
        if (t <= 0.0) return 0.0;
        const Real envelope = carrier_amplitude_ + modulation_ * std::sin(2.0 * M_PI * signal_ * t + signal_phase_);
        return offset_ + envelope * std::sin(2.0 * M_PI * carrier_ * t + carrier_phase_);
    }

private:
    Real offset_, carrier_amplitude_, modulation_, signal_, carrier_, delay_, signal_phase_, carrier_phase_;
};

} // namespace kirimaspice::devices
