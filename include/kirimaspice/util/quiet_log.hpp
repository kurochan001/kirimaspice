// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/util/quiet_log.hpp
#pragma once

#include <spdlog/spdlog.h>

#include <algorithm>
#include <mutex>
#include <set>

namespace kirimaspice::util {

/// While one lives, messages below its level are not shown: what a netlist
/// read many times, or an analysis run many times, would repeat. With the
/// level debug or trace asked for, all messages stay. Several may live at
/// once, also in several threads.
class QuietLog {
public:
    explicit QuietLog(spdlog::level::level_enum least) {
        const std::scoped_lock lock(state().mutex);
        if (state().active.empty()) state().asked = spdlog::get_level();
        entry_ = state().active.insert(least);
        apply();
    }
    ~QuietLog() {
        const std::scoped_lock lock(state().mutex);
        state().active.erase(entry_);
        apply();
    }
    QuietLog(const QuietLog&) = delete;
    QuietLog& operator=(const QuietLog&) = delete;

private:
    struct State {
        std::mutex mutex;
        std::multiset<spdlog::level::level_enum> active;
        spdlog::level::level_enum asked = spdlog::level::info;
    };
    static State& state() {
        static State shared;
        return shared;
    }
    static void apply() {
        const State& now = state();
        const bool all = now.asked <= spdlog::level::debug || now.active.empty();
        spdlog::set_level(all ? now.asked : std::max(now.asked, *now.active.rbegin()));
    }

    std::multiset<spdlog::level::level_enum>::iterator entry_;
};

} // namespace kirimaspice::util
