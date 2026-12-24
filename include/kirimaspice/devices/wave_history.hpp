// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/devices/wave_history.hpp
#pragma once
#include "kirimaspice/core/types.hpp"
#include "kirimaspice/devices/wave_corner.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

namespace kirimaspice::devices {

/// What has gone into a delay at the accepted points, to be read at its other
/// end later: a straight line between two points, and constant before the
/// first. Two points of one time are a jump.
template <std::size_t Ports>
class WaveHistory {
public:
    struct Wave {
        Real time;
        std::array<Real, Ports> port;
    };

    void start(const Wave& wave) {
        waves_.assign(1, wave);
        first_ = 0;
        save();
    }
    void add(const Wave& wave) { waves_.push_back(wave); }
    /// Nothing before this time is read again
    void pass(Real time) {
        while (first_ + 1 < waves_.size() && waves_[first_ + 1].time <= time) ++first_;
    }

    /// The wave at a time; after the last point, the last
    Wave at(Real time) const {
        const auto first = waves_.begin() + static_cast<std::ptrdiff_t>(first_);
        const auto after = std::upper_bound(first, waves_.end(), time,
                                            [](Real t, const Wave& wave) { return t < wave.time; });
        if (after == first) return *first;
        const Wave& before = *(after - 1);
        if (after == waves_.end()) return before;
        const Real share = (time - before.time) / (after->time - before.time);
        Wave wave{time, {}};
        for (std::size_t p = 0; p < Ports; ++p) wave.port[p] = std::lerp(before.port[p], after->port[p], share);
        return wave;
    }

    /// Call visit(from, to) with the ends of each straight line of the wave
    /// between two times, and return the wave at the end. A point within
    /// `rounding` of an end is that end; a jump there lies behind the lines at
    /// their end, and before them at their beginning.
    template <typename Visit>
    Wave for_each_line(Real begin, Real end, Real rounding, Visit visit) const {
        Wave from = at(begin);
        from.time = begin;
        std::size_t corner = first_;
        while (true) {
            for (; corner < waves_.size() && waves_[corner].time <= from.time + rounding; ++corner) {
                if (jumps(corner)) from.port = waves_[corner + 1].port;
            }
            const bool last = corner == waves_.size() || waves_[corner].time >= end - rounding;
            const bool before_jump = last && jumps(corner) && waves_[corner].time <= end + rounding;
            Wave to = last && !before_jump ? at(end) : waves_[corner];
            if (last) to.time = end;
            visit(from, to);
            if (last) return to;
            from = to;
        }
    }

    /// The corner that went in at the point before the last (Device::sent_corner),
    /// of the wave times `scale`
    std::optional<WaveCorner> corner(Real delay, Real scale) const {
        return wave_corner(waves_.size(), delay, [&](std::size_t k) {
            const Wave& wave = waves_[waves_.size() - 1 - k];
            std::array<Real, 2> port{};
            for (std::size_t p = 0; p < Ports; ++p) port[p] = scale * wave.port[p];
            return std::pair{wave.time, port};
        });
    }

    /// The points added after save() are gone after restore()
    void save() {
        // The points that have been read are dropped here, where no older
        // state is kept, and seldom, as the others move
        if (first_ > 1000 && 2 * first_ > waves_.size()) {
            waves_.erase(waves_.begin(), waves_.begin() + static_cast<std::ptrdiff_t>(first_));
            first_ = 0;
        }
        saved_first_ = first_;
        saved_size_ = waves_.size();
    }
    void restore() {
        first_ = saved_first_;
        waves_.resize(saved_size_);
    }

private:
    bool jumps(std::size_t k) const { return k + 1 < waves_.size() && waves_[k].time == waves_[k + 1].time; }

    std::vector<Wave> waves_;
    std::size_t first_ = 0;  // the last that has been read, or the one before
    std::size_t saved_first_ = 0;
    std::size_t saved_size_ = 0;
    static_assert(Ports >= 1 && Ports <= 2);
};

}  // namespace kirimaspice::devices
