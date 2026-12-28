// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/analysis/run_control.cpp
#include "kirimaspice/analysis/run_control.hpp"

#include "kirimaspice/output/output_error.hpp"

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <stdexcept>
#include <utility>

#ifndef _WIN32
#include <poll.h>
#include <unistd.h>
#endif

namespace kirimaspice::analysis {

using Json = nlohmann::ordered_json;
using namespace std::chrono_literals;

/// Between two progress events of a transient
static constexpr auto kReport = 50ms;
/// Between two looks for requests while it computes
static constexpr auto kLook = 1ms;
/// So far behind the pace, it starts again from the present time
static constexpr auto kBehind = 100ms;
/// Of a request. One that is longer is no JSON object any more.
static constexpr std::size_t kLongestLine = std::size_t{1} << 20;

// The lines in both directions

class RunControl::Channel {
public:
    enum class Read { SOME, NONE, END };

    Channel(int in, int out) : in_(in), out_(out) {
#ifdef _WIN32
        throw std::runtime_error("--control is not supported on this system");
#endif
    }

    /// The next complete request that has been read. The last one may have no end of its line.
    std::optional<std::string> line() {
        const auto end = buffer_.find('\n');
        if (end == std::string::npos && !(ended_ && !buffer_.empty())) return std::nullopt;
        std::string text = buffer_.substr(0, end);
        buffer_.erase(0, end == std::string::npos ? end : end + 1);
        return text;
    }

    /// Waits for more of them. @param limit How long; without one until something comes
    Read read(std::optional<std::chrono::milliseconds> limit) {
        if (ended_ || gone_) return Read::END;
#ifndef _WIN32
        if (!wait(in_, POLLIN, limit)) return Read::NONE;
        char part[4096];
        const auto count = ::read(in_, part, sizeof part);
        if (count < 0 && (errno == EINTR || errno == EAGAIN)) return Read::NONE;
        if (count <= 0) {
            ended_ = true;
            return buffer_.empty() ? Read::END : Read::SOME;
        }
        buffer_.append(part, static_cast<std::size_t>(count));
        // What is left of it must not be read as a request
        if (buffer_.size() > kLongestLine && buffer_.find('\n') == std::string::npos) buffer_ = "\1";
#endif
        return Read::SOME;
    }

    void write(const Json& message) {
        // A name in the netlist need not be UTF-8
        const std::string text = message.dump(-1, ' ', false, Json::error_handler_t::replace) + "\n";
#ifndef _WIN32
        for (std::size_t done = 0; done < text.size() && !gone_;) {
            const auto count = ::write(out_, text.data() + done, text.size() - done);
            if (count >= 0) done += static_cast<std::size_t>(count);
            else if (errno == EAGAIN) wait(out_, POLLOUT, std::nullopt);
            else if (errno != EINTR) gone_ = true;  // Nobody reads any more: read() says so
        }
#endif
    }

private:
#ifndef _WIN32
    static bool wait(int descriptor, short event, std::optional<std::chrono::milliseconds> limit) {
        pollfd asked{descriptor, event, 0};
        const auto most = std::chrono::milliseconds(std::numeric_limits<int>::max());
        return ::poll(&asked, 1, limit ? static_cast<int>(std::clamp(*limit, 0ms, most).count()) : -1) > 0;
    }
#endif
    int in_, out_;
    std::string buffer_;
    bool ended_ = false;
    bool gone_ = false;
};

// The printed results

class RunControl::Text final : public std::streambuf {
public:
    explicit Text(Channel& channel) : channel_(channel) {}

protected:
    int_type overflow(int_type c) override {
        if (!traits_type::eq_int_type(c, traits_type::eof())) text_ += traits_type::to_char_type(c);
        return traits_type::not_eof(c);
    }
    std::streamsize xsputn(const char* s, std::streamsize count) override {
        text_.append(s, static_cast<std::size_t>(count));
        send(kPart);
        return count;
    }
    int sync() override {
        send(1);
        return 0;
    }

private:
    static constexpr std::size_t kPart = std::size_t{1} << 16;  ///< The most in one event

    /// Sends the text in parts, as long as there is `least` of it
    void send(std::size_t least) {
        std::size_t from = 0;
        while (text_.size() - from >= least) {
            auto count = std::min(kPart, text_.size() - from);
            if (count == kPart) {
                // Whole lines, or else whole characters: the other bytes of one in UTF-8 are 10xxxxxx
                if (const auto end = text_.rfind('\n', from + kPart - 1); end != std::string::npos && end >= from) {
                    count = end + 1 - from;
                } else {
                    while (count > kPart - 3 && from + count < text_.size() && (text_[from + count] & 0xC0) == 0x80) --count;
                }
            }
            channel_.write({{"event", "output"}, {"text", text_.substr(from, count)}});
            from += count;
        }
        text_.erase(0, from);
    }
    Channel& channel_;
    std::string text_;
};

RunControl::RunControl(int requests, int events)
    : channel_(std::make_unique<Channel>(requests, events)), text_(std::make_unique<Text>(*channel_)) {}

RunControl::~RunControl() = default;

std::streambuf* RunControl::text() { return text_.get(); }

// The run

static const char* name_of(AnalysisRequest::Kind kind) {
    using Kind = AnalysisRequest::Kind;
    switch (kind) {
        case Kind::DC: return "dc";
        case Kind::OP: return "op";
        case Kind::PZ: return "pz";
        case Kind::TF: return "tf";
        case Kind::SENS:
        case Kind::AC_SENS: return "sens";
        case Kind::TRAN: return "tran";
        case Kind::AC: return "ac";
        case Kind::SP: return "sp";
        case Kind::DISTO: return "disto";
        case Kind::NOISE: return "noise";
        case Kind::SPECTRUM:
        case Kind::LOADED: break;
    }
    return "";
}

void RunControl::begin(AnalysisRequest::Kind kind, std::optional<std::size_t> plot) {
    now_ = {name_of(kind), plot, {}, 0, 0};
    Json event{{"event", "started"}, {"analysis", now_.analysis}};
    if (plot) event["plot"] = *plot;
    text_->pubsync();
    channel_->write(event);
    serve(Clock::now());
}

void RunControl::begin_transient(const SimulationConfig::Transient& asked, std::optional<std::size_t> plot,
                                 std::optional<output::RawBinaryWriter> file, output::SavedSignals saved) {
    now_ = {name_of(AnalysisRequest::Kind::TRAN), plot, {}, 0, 0};
    file_ = std::move(file);
    saved_ = std::move(saved);
    Json event{{"event", "started"}, {"analysis", now_.analysis}};
    if (plot) event["plot"] = *plot;
    event["start"] = asked.start_time;
    event["stop"] = asked.end_time;
    text_->pubsync();
    channel_->write(event);
    serve(Clock::now());
}

void RunControl::accepted(const solvers::TimePoint& point, bool kept) {
    const bool stepped = now_.time.has_value();  // Else it is the initial point
    step_ = stepped ? point.time - *now_.time : 0.0;
    now_.time = point.time;
    if (kept) {
        ++now_.points;
        if (file_) {
            const solvers::TimePoint own{point.time, saved_->nodes(point.node_voltages),
                                         saved_->branches(point.branch_currents, point.device_values), {}};
            if (!growing_) growing_ = file_->begin_transient(saved_->node_names(), saved_->branch_names(), own);
            growing_->add(own);
        }
    }
    if (steps_left_ && stepped) --*steps_left_;
    if (!pause_for_) {
        // The points of a grid have the rounding of many steps
        if (until_ && point.time >= *until_ - 1e-6 * step_) pause_for_ = "until";
        else if (steps_left_ == std::size_t{0}) pause_for_ = "step";
    }
    if (!pause_for_) {
        const auto now = Clock::now();
        if (now - reported_ >= kReport) report("progress");
        if (now - looked_ >= kLook) serve(now);
    }
    if (pause_for_) pause();
    keep_pace(point.time);
}

void RunControl::pause() {
    const char* reason = std::exchange(pause_for_, nullptr);
    until_.reset();
    steps_left_.reset();
    paused_ = true;
    report("paused", reason);
    serve(std::nullopt);
    pace_from_ = Clock::now();
    pace_time_ = *now_.time;
}

void RunControl::keep_pace(Real time) {
    // Again after a pause or a request for another pace, which start it anew
    while (pace_) {
        // No longer than some days at once, which a duration can hold
        const std::chrono::duration<Real> needed(std::min((time - pace_time_) / *pace_, 1e6));
        const auto due = pace_from_ + std::chrono::duration_cast<Clock::duration>(needed);
        const auto now = Clock::now();
        if (now - due > kBehind) {
            pace_from_ = now;
            pace_time_ = time;
        }
        if (due <= now) return;
        if (now_.points != now_.reported && (due - now >= kReport || now - reported_ >= kReport)) report("progress");
        serve(due);
        if (pause_for_) pause();
    }
}

void RunControl::report(const char* event, const char* reason) {
    // First the points, then the event that names them
    if (growing_) growing_->flush();
    Json message{{"event", event}};
    if (reason) message["reason"] = reason;
    message["time"] = *now_.time;
    message["points"] = now_.points;
    if (!reason) message["step"] = step_;
    text_->pubsync();
    channel_->write(message);
    now_.reported = now_.points;
    reported_ = Clock::now();
}

void RunControl::complete(std::optional<std::size_t> points) {
    Json event{{"event", "completed"}, {"analysis", now_.analysis}};
    if (now_.plot) event["plot"] = *now_.plot;
    if (now_.time) {
        if (growing_) growing_->flush();
        points = now_.points;
        event["time"] = *now_.time;
        until_.reset();
        steps_left_.reset();
    }
    if (points) event["points"] = *points;
    text_->pubsync();
    channel_->write(event);
    growing_.reset();
    file_.reset();
    saved_.reset();
    now_ = {};
}

bool RunControl::finish(bool stopped, int exit_code) {
    bool written = true;
    try {
        if (growing_) growing_->flush();
    } catch (const output::OutputFileError& e) {
        spdlog::error("Error: {}", e.what());
        written = stopped = false;
        if (exit_code == 0) exit_code = 2;
    }
    Json event{{"event", "finished"}, {"reason", stopped ? "request" : exit_code == 0 ? "end" : "error"}, {"exit", exit_code}};
    if (!now_.analysis.empty()) event["analysis"] = now_.analysis;
    if (now_.time) {
        if (now_.plot) event["plot"] = *now_.plot;
        event["time"] = *now_.time;
        event["points"] = now_.points;
    }
    text_->pubsync();
    channel_->write(event);
    return written;
}

// The requests

const char* RunControl::state() const { return paused_ ? "paused" : pause_for_ ? "pausing" : "running"; }

void RunControl::serve(std::optional<Clock::time_point> until) {
    const bool was_paused = paused_;
    while (true) {
        if (const auto request = channel_->line()) {
            answer(*request);
            if (stop_) throw solvers::RunStopped{};
            // What follows a request to go on is for the next point
            if (was_paused ? !paused_ : std::exchange(new_pace_, false)) break;
            continue;
        }
        std::optional<std::chrono::milliseconds> limit;
        if (until) {
            limit = pause_for_ ? 0ms : std::chrono::ceil<std::chrono::milliseconds>(*until - Clock::now());
        }
        const auto read = channel_->read(limit);
        // Without the other program nobody can end the run or wants its results
        if (read == Channel::Read::END) throw solvers::RunStopped{};
        if (read == Channel::Read::NONE && until && (pause_for_ || Clock::now() >= *until)) break;
    }
    looked_ = was_paused ? Clock::time_point{} : Clock::now();
}

namespace {
/// A request that is refused, and changes nothing
struct Refusal {
    const char* code;
    std::string message;
};
}  // namespace

static void check_names(const Json& object, std::initializer_list<const char*> known, const char* code, const std::string& what) {
    for (const auto& [name, value] : object.items()) {
        if (std::ranges::find(known, name) == known.end()) throw Refusal{code, what + " has no " + name};
    }
}

static Real positive(const Json& value, const std::string& name) {
    if (!value.is_number() || !(value.get<Real>() > 0.0) || !std::isfinite(value.get<Real>())) {
        throw Refusal{"INVALID_PARAMS", name + " must be a positive number"};
    }
    return value.get<Real>();
}

void RunControl::answer(const std::string& line) {
    if (line.find_first_not_of(" \t\r") == std::string::npos) return;
    Json id = nullptr;
    try {
        const Json request = Json::parse(line, nullptr, false);
        if (!request.is_object()) throw Refusal{"INVALID_REQUEST", "a request is one JSON object on one line"};
        const auto given = request.find("id");
        if (given == request.end() || !(given->is_string() || given->is_number_integer())) {
            throw Refusal{"INVALID_REQUEST", "id must be an integer or a string"};
        }
        id = *given;
        check_names(request, {"id", "method", "params"}, "INVALID_REQUEST", "a request");
        const auto called = request.find("method");
        if (called == request.end() || !called->is_string()) throw Refusal{"INVALID_REQUEST", "method must be a string"};
        const auto method = called->get<std::string>();
        const Json params = request.value("params", Json::object());
        if (!params.is_object()) throw Refusal{"INVALID_REQUEST", "params must be an object"};
        const auto only = [&](std::initializer_list<const char*> names) { check_names(params, names, "INVALID_PARAMS", method); };
        const auto go_on = [&] {
            paused_ = false;
            pause_for_ = nullptr;
            until_.reset();
            steps_left_.reset();
        };

        Json result = Json::object();
        if (method == "hello") {
            only({});
            result["schema"] = "kirimaspice.control/1";
            result["tool"] = {{"name", "kirimaspice"}, {"version", KIRIMASPICE_VERSION}};
            result["methods"] = {"hello", "status", "run", "step", "pause", "pace", "finish"};
        } else if (method == "status") {
            only({});
            if (growing_) growing_->flush();
            if (!now_.analysis.empty()) result["analysis"] = now_.analysis;
            if (now_.plot) result["plot"] = *now_.plot;
            if (now_.time) {
                result["time"] = *now_.time;
                result["points"] = now_.points;
            }
            result["pace"] = pace_ ? Json(*pace_) : Json(nullptr);
        } else if (method == "run") {
            only({"until"});
            std::optional<Real> until;
            if (params.contains("until")) {
                until = positive(params["until"], "until");
                if (now_.time && *until <= *now_.time) throw Refusal{"INVALID_PARAMS", "until must be after the present time"};
            }
            go_on();
            until_ = until;
        } else if (method == "step") {
            only({"count"});
            const Json count = params.value("count", Json(1U));
            if (!count.is_number_unsigned() || count.get<std::size_t>() == 0) {
                throw Refusal{"INVALID_PARAMS", "count must be a positive integer"};
            }
            go_on();
            steps_left_ = count.get<std::size_t>();
        } else if (method == "pause") {
            only({});
            if (!paused_ && !pause_for_) pause_for_ = "request";
        } else if (method == "pace") {
            only({"rate"});
            if (!params.contains("rate")) throw Refusal{"INVALID_PARAMS", "pace needs a rate, or null for none"};
            pace_ = params["rate"].is_null() ? std::nullopt : std::optional(positive(params["rate"], "rate"));
            pace_from_ = Clock::now();
            pace_time_ = now_.time.value_or(0.0);
            new_pace_ = true;
        } else if (method == "finish") {
            only({});
            stop_ = true;
        } else {
            throw Refusal{"UNKNOWN_METHOD", "there is no method " + method};
        }
        if (method != "hello" && !stop_) result["state"] = state();
        channel_->write({{"id", id}, {"result", result}});
    } catch (const Refusal& refusal) {
        channel_->write({{"id", id}, {"error", {{"code", refusal.code}, {"message", refusal.message}}}});
    }
}

}  // namespace kirimaspice::analysis
