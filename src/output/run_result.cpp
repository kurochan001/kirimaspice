// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/output/run_result.cpp
#include "kirimaspice/output/run_result.hpp"

#include "kirimaspice/output/output_error.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>

namespace kirimaspice::output {

using Json = nlohmann::ordered_json;

// The first member of each such file, by which an earlier one is known
constexpr const char* kBegin = "{\"schema\":\"kirimaspice.result/";

struct RunResult::Document {
    Json json;
    Json step, temperature;  // of the measures, null for none
};

static Json number(Real value) { return std::isfinite(value) ? Json(value) : Json(); }

RunResult::RunResult(std::string path, const std::vector<std::string>& arguments)
    : path_(std::move(path)), document_(std::make_unique<Document>()) {
    document_->json = {{"schema", "kirimaspice.result/1"},
                       {"tool", {{"name", "kirimaspice"}, {"version", KIRIMASPICE_VERSION}}},
                       {"arguments", arguments},
                       {"exitCode", nullptr},
                       {"files", Json::array()},
                       {"measures", Json::array()},
                       {"messages", Json::array()}};
    std::error_code error;
    if (std::filesystem::exists(path_, error)) {
        const std::string begin = kBegin;
        std::string there(begin.size(), '\0');
        std::ifstream file(path_, std::ios::binary);
        file.read(there.data(), static_cast<std::streamsize>(there.size()));
        there.resize(static_cast<std::size_t>(file.gcount()));
        if (!std::filesystem::is_regular_file(path_, error) || (!there.empty() && there != begin)) {
            throw OutputFileError("--result would replace " + path_ + ", which is not the result of a run");
        }
    }
    write();
}

RunResult::~RunResult() = default;

void RunResult::read(const std::string& path, const std::string& sha256) {
    auto& files = document_->json["files"];
    if (std::ranges::any_of(files, [&](const Json& file) { return file["path"] == path; })) return;
    files.push_back({{"path", path}, {"sha256", sha256}});
}

void RunResult::at(std::optional<std::pair<std::string, Real>> step, std::optional<Real> celsius) {
    document_->step = step ? Json{{"name", step->first}, {"value", number(step->second)}} : Json();
    document_->temperature = celsius ? number(*celsius) : Json();
}

void RunResult::measured(const std::string& analysis, const std::vector<MeasureResult>& measures, const std::string& outer_source) {
    for (const auto& m : measures) {
        Json entry = {{"name", m.name}, {"analysis", analysis}, {"value", m.success ? number(m.value) : Json()}};
        if (!m.success) entry["error"] = m.error_message;
        for (const auto& [name, value] : {std::pair{"at", m.at_x}, {"with", m.with_value}, {"trig", m.trig_time}, {"targ", m.targ_time},
                                          {"from", m.range_from}, {"to", m.range_to}}) {
            if (m.success && value) entry[name] = number(*value);
        }
        if (m.outer_sweep_value) entry["outer"] = {{"name", outer_source}, {"value", number(*m.outer_sweep_value)}};
        if (!document_->step.is_null()) entry["step"] = document_->step;
        if (!document_->temperature.is_null()) entry["temperature"] = document_->temperature;
        document_->json["measures"].push_back(std::move(entry));
    }
}

void RunResult::nonconvergence(const std::string& analysis, const std::vector<std::string>& nodes,
                               std::optional<std::pair<Real, Real>> failed_step) {
    if (nodes.empty()) return;
    Json failure = {{"analysis", analysis}, {"phase", failed_step ? "step" : "bias"}, {"nodes", nodes}};
    if (failed_step) {
        const auto [time, dt] = *failed_step;
        if (!std::isfinite(time) || time < 0 || !std::isfinite(dt) || dt <= 0) return;
        failure["time"] = time;
        failure["dt"] = dt;
    }
    if (!document_->step.is_null()) failure["step"] = document_->step;
    if (!document_->temperature.is_null()) failure["temperature"] = document_->temperature;
    document_->json["nonconvergence"] = std::move(failure);
}

void RunResult::message(const std::string& level, const std::string& text) {
    document_->json["messages"].push_back({{"level", level}, {"text", text}});
}

void RunResult::finish(int exit_code) {
    if (exit_code != 1) document_->json.erase("nonconvergence");
    document_->json["exitCode"] = exit_code;
    write();
}

void RunResult::write() const {
    std::ofstream file = open_output(path_, std::ios::binary);
    if (!file) throw OutputFileError("Failed to open output file: " + path_);
    // A text that is no UTF-8 gets the replacement character for the bytes that are none
    file << document_->json.dump(-1, ' ', false, Json::error_handler_t::replace) << "\n";
    close_output(file, path_);
}

}  // namespace kirimaspice::output
