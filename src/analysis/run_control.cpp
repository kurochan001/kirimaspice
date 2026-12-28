// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/analysis/run_control.cpp
#include "kirimaspice/analysis/run_control.hpp"

#include "kirimaspice/output/output_error.hpp"
#include "kirimaspice/parser/transient_options.hpp"
#include "kirimaspice/util/string_utils.hpp"

#include <fmt/ranges.h>  // fmt::join
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <variant>

#ifndef _WIN32
#include <poll.h>
#include <unistd.h>
#endif

namespace kirimaspice::analysis {

using Json = nlohmann::ordered_json;
using namespace std::chrono_literals;

/// Between two progress events of a transient
static constexpr auto kReport = 50ms;
/// These change only the acceptance criteria of Newton iterations.
static constexpr std::initializer_list<const char*> kNewtonSettings{"ITL4", "RELTOL", "ABSTOL", "VNTOL"};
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

// The host explicitly opts in before the first run or step. The identifier
// belongs to one failure only, even across .STEP and successive transients.
struct RunControl::Retry {
    bool enabled = false, started = false;
    std::uint64_t serial = 0;
    std::string waiting, retry_of;
    Json diagnostic, step, temperature;
    Json files = Json::array();
    bool complete = true;
    std::size_t bytes = 2;
    SimulationConfig::Transient before{};

    bool changed(const SimulationConfig::Transient& now) const {
        return now.max_iterations != before.max_iterations || now.reltol != before.reltol ||
               now.abstol != before.abstol || now.vntol != before.vntol;
    }

    void describe(Json& message, const solvers::TransientSolver& solver) const {
        message["reason"] = "nonconvergence";
        message["analysis"] = "tran";
        message["failureId"] = waiting;
        message["canRetry"] = changed(solver.settings());
        message["nonconvergence"] = diagnostic;
        if (complete && !files.empty()) message["files"] = files;
    }
};

void RunControl::read(const std::string& path, const std::string& sha256) {
    auto& r = *retry_;
    if (!r.complete) return;
    for (const auto& file : r.files) {
        if (file["path"] != path) continue;
        if (file["sha256"] != sha256) r.complete = false;
        return;
    }
    Json entry{{"path", path}, {"sha256", sha256}};
    r.bytes += entry.dump(-1, ' ', false, Json::error_handler_t::replace).size() + !r.files.empty();
    if (r.files.size() >= 1000 || r.bytes > 512 * 1024) r.complete = false;
    else r.files.push_back(std::move(entry));
}

void RunControl::at(std::optional<std::pair<std::string, Real>> step, std::optional<Real> celsius) {
    retry_->step = step ? Json{{"name", step->first}, {"value", step->second}} : Json();
    retry_->temperature = celsius ? Json(*celsius) : Json();
}

RunControl::RunControl(int requests, int events)
    : channel_(std::make_unique<Channel>(requests, events)), text_(std::make_unique<Text>(*channel_)),
      retry_(std::make_unique<Retry>()) {}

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

void RunControl::accepted(const solvers::TimePoint& point, bool kept, solvers::TransientSolver& solver) {
    // Also when the run ends here
    const struct Within {
        solvers::TransientSolver*& present;
        ~Within() { present = nullptr; }
    } within{solver_};
    solver_ = &solver;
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

bool RunControl::retry(Real dt, const std::vector<std::string>& nodes, solvers::TransientSolver& solver) {
    auto& r = *retry_;
    if (!r.enabled || !now_.time) return false;
    r.before = solver.settings();
    r.waiting = "f" + std::to_string(++r.serial);
    Json names = Json::array();
    for (const auto& node : nodes) {
        if (node.size() <= 1024) names.push_back(node);
    }
    r.diagnostic = {{"analysis", "tran"}, {"phase", "step"}, {"time", *now_.time}, {"dt", dt}, {"nodes", names}};
    if (!r.step.is_null()) r.diagnostic["step"] = r.step;
    if (!r.temperature.is_null()) r.diagnostic["temperature"] = r.temperature;
    // Do not call accepted(): no point, count or solution has advanced.
    const struct Within {
        solvers::TransientSolver*& present;
        ~Within() { present = nullptr; }
    } within{solver_};
    solver_ = &solver;
    pause_for_ = "nonconvergence";
    pause();  // Only retry can resume here. A stop throws RunStopped.
    return true;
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
    if (reason && !retry_->retry_of.empty()) message["retryOf"] = retry_->retry_of;
    if (!retry_->waiting.empty()) {
        if (now_.plot) message["plot"] = *now_.plot;
        retry_->describe(message, transient());
    }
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

// The settings of a transient that can change while it runs, by their names on
// the lines .TRAN and .OPTIONS

using Settings = SimulationConfig::Transient;

/// Calls `use` with the name of each and a parser::TransientWord, TransientTime or TransientNumber
template <class Use>
static void for_each_setting(Use use) {
    for (const auto& word : parser::kTransientWords) use(util::to_upper_copy(word.name), word);
    for (const auto& time : parser::kTransientTimes) use(util::to_upper_copy(time.name), time);
    for (const auto& number : parser::kTransientNumbers) use(util::to_upper_copy(number.name), number);
}

static Json value_of(const Settings& settings, const parser::TransientWord& word) { return word.get(settings); }
static Json value_of(const Settings& settings, const parser::TransientTime& time) { return settings.*time.field; }
static Json value_of(const Settings& settings, const parser::TransientNumber& number) {
    return std::visit([&](auto field) -> Json {
        if constexpr (std::is_same_v<decltype(field), std::optional<std::uint32_t> Settings::*>) {
            return settings.*field ? Json(*(settings.*field)) : Json(nullptr);
        } else {
            return settings.*field;
        }
    }, number.field);
}

static Json values_of(const Settings& settings) {
    Json values = Json::object();
    for_each_setting([&](const std::string& name, const auto& setting) { values[name] = value_of(settings, setting); });
    return values;
}

static Json type_of(const parser::TransientWord& word) { return {{"type", "word"}, {"values", word.words()}}; }
static Json type_of(const parser::TransientTime&) { return {{"type", "number"}, {"unit", "s"}}; }
static Json type_of(const parser::TransientNumber& number) {
    return std::visit([](auto field) -> Json {
        using Field = decltype(field);
        return {{"type", std::is_same_v<Field, Real Settings::*> ? "number" : std::is_same_v<Field, bool Settings::*> ? "boolean" : "integer"}};
    }, number.field);
}

static Json types_of_settings() {
    Json types = Json::object();
    for_each_setting([&](const std::string& name, const auto& setting) { types[name] = type_of(setting); });
    return types;
}

static Real number_in(const Json& value, const std::string& name) {
    if (!value.is_number()) throw Refusal{"INVALID_PARAMS", name + " must be a number"};
    return value.get<Real>();
}

static void put(Settings& settings, const std::string& name, const parser::TransientWord& word, const Json& value) {
    if (value.is_string() && word.set(settings, util::to_lower_copy(value.get<std::string>()))) return;
    throw Refusal{"INVALID_PARAMS", fmt::format("{} must be one of {}", name, fmt::join(word.words(), ", "))};
}
static void put(Settings& settings, const std::string& name, const parser::TransientTime& time, const Json& value) {
    settings.*time.field = number_in(value, name);
}
static void put(Settings& settings, const std::string& name, const parser::TransientNumber& number, const Json& value) {
    std::visit([&](auto field) {
        using Field = decltype(field);
        if constexpr (std::is_same_v<Field, Real Settings::*>) {
            settings.*field = number_in(value, name);
        } else if constexpr (std::is_same_v<Field, bool Settings::*>) {
            if (!value.is_boolean()) throw Refusal{"INVALID_PARAMS", name + " must be true or false"};
            settings.*field = value.get<bool>();
        } else {
            if (!value.is_number_unsigned() || value.get<std::uint64_t>() > std::numeric_limits<std::uint32_t>::max()) {
                throw Refusal{"INVALID_PARAMS", name + " must be an integer that is not negative"};
            }
            settings.*field = value.get<std::uint32_t>();
        }
    }, number.field);
}

/// An object of the params, or an empty one
static Json object_in(const Json& params, const char* name) {
    const Json object = params.value(name, Json::object());
    if (!object.is_object()) throw Refusal{"INVALID_PARAMS", std::string(name) + " must be an object"};
    return object;
}

/// The settings, and the values of the elements that the params of `get` name
static Json present(const solvers::TransientSolver& solver, const Json& params) {
    Json result = {{"settings", values_of(solver.settings())}};
    const auto names = params.find("elements");
    if (names == params.end()) return result;
    if (!names->is_array()) throw Refusal{"INVALID_PARAMS", "elements must be a list of names"};
    auto& elements = result["elements"] = Json::object();
    for (const auto& name : *names) {
        if (!name.is_string()) throw Refusal{"INVALID_PARAMS", "elements must be a list of names"};
        try {
            elements[name.get<std::string>()] = solver.element(name.get<std::string>());
        } catch (const std::invalid_argument& e) {
            throw Refusal{"INVALID_PARAMS", e.what()};
        }
    }
    return result;
}

/// Changes the settings and elements that the params of `set` give, and returns what has changed
static Json change(solvers::TransientSolver& solver, const Json& params) {
    const Json wanted = object_in(params, "settings"), elements = object_in(params, "elements");
    const Settings before = solver.settings();
    solvers::TransientChange asked{before};
    std::size_t known = 0;
    for_each_setting([&](const std::string& name, const auto& setting) {
        const auto value = wanted.find(name);
        if (value == wanted.end()) return;
        put(asked.settings, name, setting, *value);
        ++known;
    });
    if (known != wanted.size()) {
        const Json values = values_of(before);
        for (const auto& [name, value] : wanted.items()) {
            if (!values.contains(name)) throw Refusal{"INVALID_PARAMS", name + " is no setting that can change during a run"};
        }
    }
    // As on the line .TRAN, where TMAX is TSTEP unless it is given
    if (wanted.contains("TSTEP") && !wanted.contains("TMAX")) asked.settings.max_step = std::max(before.max_step, asked.settings.initial_step);

    Json changes = Json::array();
    try {
        std::vector<Json> changed;
        for (const auto& [name, value] : elements.items()) {
            const Real present = solver.element(name), next = number_in(value, name);
            asked.elements.emplace_back(name, next);
            if (next != present) changed.push_back({{"element", name}, {"old", present}, {"new", next}});
        }
        const bool restart = solver.change(asked);
        const Json old = values_of(before), now = values_of(solver.settings());
        for (const auto& [name, value] : now.items()) {
            if (old[name] != value) changes.push_back({{"setting", name}, {"old", old[name]}, {"new", value}});
        }
        for (auto& entry : changed) changes.push_back(std::move(entry));
        return {{"changes", changes}, {"restart", restart}};
    } catch (const std::invalid_argument& e) {
        throw Refusal{"INVALID_PARAMS", e.what()};
    }
}

solvers::TransientSolver& RunControl::transient() const {
    if (!solver_) throw Refusal{"NO_TRANSIENT", "there are settings only while a transient runs or is paused"};
    return *solver_;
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
        auto& retry = *retry_;
        const auto check_failure = [&] {
            const auto id = params.find("failureId");
            if (id == params.end() || !id->is_string()) throw Refusal{"INVALID_PARAMS", "failureId is required"};
            const auto& token = id->get_ref<const std::string&>();
            if (token.empty() || token.size() > 64 ||
                token.find_first_not_of("0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ") != std::string::npos) {
                throw Refusal{"INVALID_PARAMS", "invalid failureId"};
            }
            if (token != retry.waiting) throw Refusal{"STALE_FAILURE", "this failure is no longer waiting"};
        };
        const auto go_on = [&] {
            if (!retry.waiting.empty()) throw Refusal{"INVALID_STATE", "change Newton settings and retry or finish"};
            retry.started = true;
            retry.retry_of.clear();
            paused_ = false;
            pause_for_ = nullptr;
            until_.reset();
            steps_left_.reset();
        };

        Json result = Json::object();
        if (method == "hello") {
            only({"enable"});
            if (params.contains("enable")) {
                if (params["enable"] != Json::array({"retryStep/1"})) throw Refusal{"INVALID_PARAMS", "unknown extension"};
                if (!retry.enabled && retry.started) throw Refusal{"INVALID_STATE", "enable before run or step"};
                retry.enabled = true;
            }
            result["schema"] = "kirimaspice.control/1";
            result["tool"] = {{"name", "kirimaspice"}, {"version", KIRIMASPICE_VERSION}};
            result["methods"] = {"hello", "status", "run", "step", "pause", "pace", "get", "set"};
            if (retry.enabled) result["methods"].push_back("retry");
            result["methods"].push_back("finish");
            result["extensions"]["retryStep/1"] = {
                {"enabled", retry.enabled}, {"settings", Json(kNewtonSettings)}};
            result["settings"] = types_of_settings();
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
            if (!retry.retry_of.empty()) {
                result["retryOf"] = retry.retry_of;
                if (paused_) result["reason"] = "step";
            }
            if (!retry.waiting.empty()) retry.describe(result, transient());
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
        } else if (method == "get") {
            only({"elements"});
            result = present(transient(), params);
        } else if (method == "retry" && retry.enabled) {
            only({"failureId"});
            check_failure();
            if (!retry.changed(transient().settings())) throw Refusal{"NO_CHANGE", "change a Newton setting before retry"};
            auto consumed = std::exchange(retry.waiting, {});
            go_on();
            steps_left_ = 1;
            retry.retry_of = std::move(consumed);
            result["retryOf"] = retry.retry_of;
        } else if (method == "set") {
            if (retry.enabled && (!retry.waiting.empty() || params.contains("failureId"))) {
                check_failure();
                only({"failureId", "settings"});
                const auto settings = object_in(params, "settings");
                if (settings.empty()) throw Refusal{"INVALID_PARAMS", "settings are required"};
                check_names(settings, kNewtonSettings, "INVALID_PARAMS", "retry settings");
            } else {
                only({"settings", "elements"});
            }
            result = change(transient(), params);
            if (!retry.waiting.empty()) {
                result["failureId"] = retry.waiting;
                result["canRetry"] = retry.changed(transient().settings());
            }
            if (growing_) growing_->flush();
            result["time"] = *now_.time;
            result["points"] = now_.points;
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
