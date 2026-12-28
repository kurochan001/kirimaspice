// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/analysis/run_control.hpp
#pragma once

#include "kirimaspice/core/types.hpp"
#include "kirimaspice/output/raw_binary_writer.hpp"
#include "kirimaspice/output/saved_signals.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"

#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <streambuf>
#include <string>

namespace kirimaspice::analysis {

/// Lets another program follow and control a run: kirimaspice --control=stdio
/// (docs/RUN_CONTROL.md). It takes requests, one JSON object on each line, and
/// writes their results and events in the same form.
///
/// The solver waits at accepted points or, on request, after rolling back
/// a failed trial. So a pause changes no result. New settings apply there too
/// (TransientSolver::change). Everything happens on the calling
/// thread: requests are looked for between the steps and between the analyses.
class RunControl final : public solvers::TransientMonitor {
public:
    /// @param requests,events File descriptors, which stay open
    /// @throws std::runtime_error where the system has none
    RunControl(int requests, int events);
    ~RunControl() override;

    /// For the text that the run prints: it becomes events
    std::streambuf* text();

    /// Before an analysis. @param plot The number of its plot in the binary raw file
    /// @throws solvers::RunStopped when the other program has asked for the end
    void begin(AnalysisRequest::Kind kind, std::optional<std::size_t> plot);
    /// Before a transient that this object follows. With a file, its plot grows
    /// there step by step.
    void begin_transient(const SimulationConfig::Transient& asked, std::optional<std::size_t> plot,
                         std::optional<output::RawBinaryWriter> file, output::SavedSignals saved);
    void accepted(const solvers::TimePoint& point, bool kept, solvers::TransientSolver& solver) override;
    bool retry(Real dt, const std::vector<std::string>& nodes, solvers::TransientSolver& solver) override;
    void read(const std::string& path, const std::string& sha256);
    void at(std::optional<std::pair<std::string, Real>> step, std::optional<Real> celsius);
    /// After the analysis. @param points Of its plot, when it has one
    void complete(std::optional<std::size_t> points = std::nullopt);

    /// The last event. @param stopped Whether the run ended with RunStopped
    /// @return false, and an error in the event, when the raw file cannot be written
    bool finish(bool stopped, int exit_code);

private:
    using Clock = std::chrono::steady_clock;
    class Channel;
    class Text;
    /// What has begun and not completed
    struct Progress {
        std::string analysis;
        std::optional<std::size_t> plot;
        std::optional<Real> time;  ///< Of the present point of a transient
        std::size_t points = 0;    ///< In its results
        std::size_t reported = 0;  ///< The points of the last event
    };

    void pause();
    void report(const char* event, const char* reason = nullptr);
    void keep_pace(Real time);
    /// Handles the requests that are there, and waits for more up to a time
    void serve(std::optional<Clock::time_point> until);
    void answer(const std::string& line);
    /// The one in progress. Otherwise the request is refused
    solvers::TransientSolver& transient() const;
    const char* state() const;

    std::unique_ptr<Channel> channel_;
    std::unique_ptr<Text> text_;

    struct Retry;
    std::unique_ptr<Retry> retry_;
    Progress now_;
    solvers::TransientSolver* solver_ = nullptr;  ///< Of the transient at whose point the run waits
    Real step_ = 0.0;
    std::optional<output::RawBinaryWriter> file_;
    std::optional<output::SavedSignals> saved_;
    std::optional<output::GrowingRawPlot> growing_;

    bool paused_ = false;
    const char* pause_for_ = "start";        ///< The reason to pause at the next point; none: nullptr
    std::optional<Real> until_;              ///< Pause at the first point from here on
    std::optional<std::size_t> steps_left_;  ///< Pause after so many
    bool stop_ = false;
    std::optional<Real> pace_;  ///< Simulated seconds in one second
    bool new_pace_ = false;     ///< Since the last look: the time to wait has changed
    Clock::time_point pace_from_;
    Real pace_time_ = 0.0;  ///< The simulated time at pace_from_
    Clock::time_point looked_, reported_;
};

}  // namespace kirimaspice::analysis
