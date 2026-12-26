// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "kirimaspice/output/raw_writer.hpp"
#include "kirimaspice/output/output_error.hpp"
#include "kirimaspice/output/point_rows.hpp"
#include "kirimaspice/output/signal_names.hpp"

#include <chrono>
#include <ctime>
#include <fmt/format.h>
#include <iterator>
#include <spdlog/spdlog.h>

namespace kirimaspice::output {

RawWriter::RawWriter(std::string filepath, bool append_mode)
    : filepath_(std::move(filepath))
    , append_mode_(append_mode) {}

std::ofstream RawWriter::open_stream() {
    std::ios::openmode mode = std::ios::out;
    mode |= append_mode_ ? std::ios::app : std::ios::trunc;
    std::ofstream out(filepath_, mode);

    if (!out.is_open() || !out.good()) {
        throw OutputFileError(
            fmt::format("Failed to open RAW output file: {}", filepath_));
    }

    append_mode_ = true; // Subsequent writes append
    return out;
}

std::string RawWriter::current_timestamp() const {
    auto now = std::chrono::system_clock::now();
    std::time_t now_time = std::chrono::system_clock::to_time_t(now);
    std::tm tm_buf;
#if defined(_WIN32)
    localtime_s(&tm_buf, &now_time);
#else
    localtime_r(&now_time, &tm_buf);
#endif
    char buffer[64];
    std::strftime(buffer, sizeof(buffer), "%a %b %d %H:%M:%S %Y", &tm_buf);
    return buffer;
}

std::vector<std::string> RawWriter::align_node_names(const std::vector<std::string>& node_names,
                                                     std::size_t expected) const {
    std::vector<std::string> aligned;
    aligned.reserve(expected);

    // Prefer to drop ground node if solution excludes it
    for (const auto& name : node_names) {
        if (name == NODE_GND_NAME && node_names.size() > expected) {
            continue;
        }
        aligned.push_back(name);
        if (aligned.size() == expected) {
            break;
        }
    }

    while (aligned.size() < expected) {
        aligned.push_back(fmt::format("node{}", aligned.size() + 1));
    }
    return aligned;
}

/// A point is its index and then its values, the first on the line of the index
/// and each further one on its own
static void append_value(fmt::memory_buffer& text, Real value) {
    fmt::format_to(std::back_inserter(text), "\t{:.12e}\n", value);
}

static std::vector<std::string> align_branch_names(const std::vector<std::string>& branch_names,
                                                   std::size_t expected) {
    std::vector<std::string> aligned;
    aligned.reserve(expected);
    for (std::size_t i = 0; i < expected; ++i) {
        if (i < branch_names.size()) {
            aligned.push_back(branch_names[i]);
        } else {
            aligned.push_back(fmt::format("branch{}", i));
        }
    }
    return aligned;
}

void RawWriter::write_variables(std::ofstream& out,
                                const std::vector<std::pair<std::string, std::string>>& vars) const {
    out << "Variables:\n";
    for (std::size_t i = 0; i < vars.size(); ++i) {
        out << "\t" << i << "\t" << vars[i].first << "\t" << vars[i].second << "\n";
    }
}

void RawWriter::write_header(std::ofstream& out,
                             const std::string& plotname,
                             const std::string& flags,
                             std::size_t num_vars,
                             std::size_t num_points,
                             const std::string& title_suffix) const {
    out << "Title: kirimaspice " << (title_suffix.empty() ? plotname : title_suffix) << "\n";
    out << "Date: " << current_timestamp() << "\n";
    out << "Plotname: " << plotname << "\n";
    out << "Flags: " << flags << "\n";
    out << "No. Variables: " << num_vars << "\n";
    out << "No. Points: " << num_points << "\n";
}

std::vector<Real> RawWriter::build_dc_values(const DenseVector& node_voltages,
                                             const DenseVector& branch_currents) const {
    std::vector<Real> values;
    values.reserve(node_voltages.size() + branch_currents.size());
    values.insert(values.end(), node_voltages.begin(), node_voltages.end());
    values.insert(values.end(), branch_currents.begin(), branch_currents.end());
    return values;
}

void RawWriter::write_dc(const std::vector<std::string>& node_names,
                         const DenseVector& node_voltages,
                         const std::vector<std::string>& branch_names,
                         const DenseVector& branch_currents) {
    auto aligned_nodes = align_node_names(node_names, node_voltages.size());
    std::vector<std::pair<std::string, std::string>> variables;
    for (const auto& name : aligned_nodes) {
        variables.emplace_back(voltage_signal(name), "voltage");
    }
    for (std::size_t i = 0; i < branch_currents.size() && i < branch_names.size(); ++i) {
        const auto signal = branch_signal(branch_names[i]);
        variables.emplace_back(signal.name, signal.quantity);
    }

    auto values = build_dc_values(node_voltages, branch_currents);

    std::ofstream out = open_stream();
    write_header(out, "DC Operating Point", "real", variables.size(), 1);
    write_variables(out, variables);
    out << "Values:\n";
    // A point holds one value per variable, the first on the line with the
    // point index. The operating point has no scale variable, so that first
    // value is the first variable's.
    if (!values.empty()) {
        CollectedOutput<fmt::memory_buffer> text(out);
        fmt::format_to(std::back_inserter(text.buffer()), "0");
        for (const Real value : values) append_value(text.buffer(), value);
        text.write();
    }
    out << "\n";
    close_output(out, filepath_);
}

void RawWriter::write_dc_sweep(const std::string& sweep_name,
                               const std::optional<std::string>& nested_name,
                               const std::vector<std::string>& node_names,
                               const std::vector<std::string>& branch_names,
                               const DCSweepResult& result) {
    if (result.points.empty()) {
        spdlog::warn("RAW writer: DC sweep result is empty, skipping output");
        return;
    }

    std::size_t node_count = result.points.front().node_voltages.size();
    std::size_t branch_count = result.points.front().branch_currents.size();

    auto aligned_nodes = align_node_names(node_names, node_count);
    auto aligned_branches = align_branch_names(branch_names, branch_count);

    std::vector<std::pair<std::string, std::string>> variables;
    variables.emplace_back(sweep_name, "sweep");
    if (nested_name) {
        variables.emplace_back(*nested_name, "sweep");
    }
    for (const auto& name : aligned_nodes) {
        variables.emplace_back(voltage_signal(name), "voltage");
    }
    for (const auto& bname : aligned_branches) {
        const auto signal = branch_signal(bname);
        variables.emplace_back(signal.name, signal.quantity);
    }

    std::ofstream out = open_stream();
    const bool has_nested = nested_name.has_value();
    write_header(out,
                 has_nested ? "DC Sweep (2D)" : "DC Sweep",
                 "real",
                 variables.size(),
                 result.points.size(),
                 fmt::format("{} sweep", sweep_name));
    write_variables(out, variables);
    out << "Values:\n";

    CollectedOutput<fmt::memory_buffer> text(out);
    for (std::size_t idx = 0; idx < result.points.size(); ++idx) {
        const auto& point = result.points[idx];
        const auto append = [&](Real value) { append_value(text.buffer(), value); };
        fmt::format_to(std::back_inserter(text.buffer()), "{}", idx);
        append(point.sweep_value);
        if (has_nested) append(point.nested_sweep_value.value_or(0.0));
        for_each_value(point, aligned_nodes.size(), aligned_branches.size(), append);
        text.end_point();
    }
    text.write();
    out << "\n";
    close_output(out, filepath_);
}

void RawWriter::write_transient(const std::vector<std::string>& node_names,
                                const std::vector<std::string>& branch_names,
                                const solvers::TransientResult& result) {
    std::size_t num_points = result.timepoints.size();
    if (num_points == 0) {
        spdlog::warn("RAW writer: Transient result is empty, skipping output");
        return;
    }

    const auto& first_tp = result.timepoints.front();
    std::size_t node_count = first_tp.node_voltages.size();
    std::size_t branch_count = first_tp.branch_currents.size();

    auto aligned_nodes = align_node_names(node_names, node_count);
    auto aligned_branches = align_branch_names(branch_names, branch_count);

    std::vector<std::pair<std::string, std::string>> variables;
    variables.emplace_back("time", "time");
    for (const auto& name : aligned_nodes) {
        variables.emplace_back(voltage_signal(name), "voltage");
    }

    for (const auto& bname : aligned_branches) {
        const auto signal = branch_signal(bname);
        variables.emplace_back(signal.name, signal.quantity);
    }

    std::ofstream out = open_stream();
    write_header(out, "Transient Analysis", "real", variables.size(), num_points);
    write_variables(out, variables);
    out << "Values:\n";

    CollectedOutput<fmt::memory_buffer> text(out);
    for (std::size_t idx = 0; idx < num_points; ++idx) {
        const auto& point = result.timepoints[idx];
        const auto append = [&](Real value) { append_value(text.buffer(), value); };
        fmt::format_to(std::back_inserter(text.buffer()), "{}", idx);
        append(point.time);
        for_each_value(point, aligned_nodes.size(), aligned_branches.size(), append);
        text.end_point();
    }
    text.write();
    out << "\n";
    close_output(out, filepath_);
}

} // namespace kirimaspice::output
