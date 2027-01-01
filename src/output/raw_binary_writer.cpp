// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "kirimaspice/output/raw_binary_writer.hpp"
#include "kirimaspice/output/output_error.hpp"
#include "kirimaspice/output/point_rows.hpp"
#include "kirimaspice/output/raw_plot_writer.hpp"
#include "kirimaspice/output/signal_names.hpp"
#include "kirimaspice/util/string_utils.hpp"

#include <fmt/format.h>
#include <iomanip>
#include <limits>
#include <spdlog/spdlog.h>
#include <sstream>

namespace kirimaspice::output {

RawBinaryWriter::RawBinaryWriter(std::string filepath, bool append_mode)
    : filepath_(std::move(filepath))
    , append_mode_(append_mode) {}

std::ofstream RawBinaryWriter::open_stream() {
    std::ios::openmode mode = std::ios::out | std::ios::binary;
    mode |= append_mode_ ? std::ios::app : std::ios::trunc;
    std::ofstream out = open_output(filepath_, mode);

    if (!out.is_open() || !out.good()) {
        throw OutputFileError(
            fmt::format("Failed to open RAW Binary output file: {}", filepath_));
    }

    append_mode_ = true; // Subsequent writes append
    return out;
}

std::vector<std::string> RawBinaryWriter::align_node_names(
    const std::vector<std::string>& node_names,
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

/// The points of a sweep or a transient, each with the values of its scales first
/// @param add_scales calls its second argument with each of them
template <class Points, class AddScales>
static void write_points(std::ofstream& out, const Points& points, AddScales add_scales, std::size_t nodes,
                         std::size_t branches) {
    static_assert(sizeof(Real) == 8, "the format has 8-byte floating-point numbers");
    CollectedOutput<std::vector<Real>> collected(out);
    auto& values = collected.buffer();
    const auto add = [&](Real value) { values.push_back(value); };
    for (const auto& point : points) {
        add_scales(point, add);
        for_each_value(point, nodes, branches, add);
        collected.end_point();
    }
    collected.write();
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

void RawBinaryWriter::write_variables(
    std::ostream& out,
    const std::vector<std::pair<std::string, std::string>>& vars) const {
    out << "Variables:\n";
    for (std::size_t i = 0; i < vars.size(); ++i) {
        out << "\t" << i << "\t" << vars[i].first << "\t" << vars[i].second << "\n";
    }
}

void RawBinaryWriter::write_header(std::ostream& out,
                                   const std::string& plotname,
                                   const std::string& flags,
                                   std::size_t num_vars,
                                   const std::string& num_points,
                                   const std::string& title_suffix) const {
    out << "Title: kirimaspice " << (title_suffix.empty() ? plotname : title_suffix) << "\n";
    out << "Date: " << raw_file_date() << "\n";
    out << "Plotname: " << plotname << "\n";
    out << "Flags: " << flags << "\n";
    out << "No. Variables: " << num_vars << "\n";
    out << "No. Points: " << num_points << "\n";
}

void RawBinaryWriter::write_binary_marker(std::ostream& out) const {
    out << "Binary:\n";
}

void RawBinaryWriter::write_binary_values(std::ofstream& out,
                                          const std::vector<Real>& values) const {
    out.write(reinterpret_cast<const char*>(values.data()),
              static_cast<std::streamsize>(values.size() * sizeof(Real)));
}

std::vector<Real> RawBinaryWriter::build_dc_values(
    const DenseVector& node_voltages,
    const DenseVector& branch_currents) const {
    std::vector<Real> values;
    values.reserve(node_voltages.size() + branch_currents.size());

    // First: node voltages
    for (std::size_t i = 0; i < node_voltages.size(); ++i) {
        values.push_back(node_voltages[i]);
    }

    // Then: branch currents
    for (std::size_t i = 0; i < branch_currents.size(); ++i) {
        values.push_back(branch_currents[i]);
    }

    return values;
}

void RawBinaryWriter::write_dc(const std::vector<std::string>& node_names,
                                const DenseVector& node_voltages,
                                const std::vector<std::string>& branch_names,
                                const DenseVector& branch_currents) {
    auto out = open_stream();

    const auto aligned_nodes = align_node_names(node_names, node_voltages.size());
    const auto aligned_branches = align_branch_names(branch_names, branch_currents.size());

    std::vector<std::pair<std::string, std::string>> vars;
    vars.reserve(aligned_nodes.size() + aligned_branches.size());

    for (const auto& node : aligned_nodes) {
        vars.emplace_back(voltage_signal(node), "voltage");
    }

    for (const auto& branch : aligned_branches) {
        const auto signal = branch_signal(branch);
        vars.emplace_back(signal.name, signal.quantity);
    }

    write_header(out, "DC Operating Point", "real", vars.size(), "1");
    write_variables(out, vars);
    write_binary_marker(out);

    auto values = build_dc_values(node_voltages, branch_currents);
    write_binary_values(out, values);
    close_output(out, filepath_);

    spdlog::info("Wrote DC operating point to RAW Binary file: {} ({} variables)",
                 filepath_, vars.size());
}

void RawBinaryWriter::write_dc_sweep(const std::string& sweep_name,
                                      const std::optional<std::string>& nested_name,
                                      const std::vector<std::string>& node_names,
                                      const std::vector<std::string>& branch_names,
                                      const DCSweepResult& result) {
    auto out = open_stream();

    const std::size_t num_points = result.points.size();
    if (num_points == 0) {
        spdlog::warn("DC sweep result is empty, skipping RAW Binary output");
        return;
    }

    const auto& first_point = result.points.front();
    const auto aligned_nodes = align_node_names(node_names, first_point.node_voltages.size());
    const auto aligned_branches = align_branch_names(
        branch_names, first_point.branch_currents.size());

    std::vector<std::pair<std::string, std::string>> vars;
    vars.reserve(2 + aligned_nodes.size() + aligned_branches.size());

    vars.emplace_back(sweep_name, "sweep");
    if (nested_name) vars.emplace_back(*nested_name, "sweep");

    for (const auto& node : aligned_nodes) {
        vars.emplace_back(voltage_signal(node), "voltage");
    }

    for (const auto& branch : aligned_branches) {
        const auto signal = branch_signal(branch);
        vars.emplace_back(signal.name, signal.quantity);
    }

    write_header(out, nested_name ? "DC Sweep (2D)" : "DC Sweep", "real", vars.size(), std::to_string(num_points),
                 "DC Sweep Analysis");
    write_variables(out, vars);
    write_binary_marker(out);

    const auto add_swept = [&](const DCSweepPoint& point, const auto& add) {
        add(point.sweep_value);
        if (nested_name) add(point.nested_sweep_value.value_or(0.0));
    };
    write_points(out, result.points, add_swept, aligned_nodes.size(), aligned_branches.size());
    close_output(out, filepath_);

    spdlog::info("Wrote DC sweep to RAW Binary file: {} ({} points, {} variables)",
                 filepath_, num_points, vars.size());
}

RawBinaryWriter::Variables RawBinaryWriter::transient_variables(const std::vector<std::string>& node_names,
                                                                const std::vector<std::string>& branch_names,
                                                                const solvers::TimePoint& first) const {
    Variables vars{{"time", "time"}};
    for (const auto& node : align_node_names(node_names, first.node_voltages.size())) {
        vars.emplace_back(voltage_signal(node), "voltage");
    }
    for (const auto& branch : align_branch_names(branch_names, first.branch_currents.size())) {
        const auto signal = branch_signal(branch);
        vars.emplace_back(signal.name, signal.quantity);
    }
    return vars;
}

void RawBinaryWriter::write_transient(const std::vector<std::string>& node_names,
                                       const std::vector<std::string>& branch_names,
                                       const solvers::TransientResult& result,
                                       const std::string& plot_name) {
    auto out = open_stream();

    const std::size_t num_points = result.timepoints.size();
    if (num_points == 0) {
        spdlog::warn("Transient result is empty, skipping RAW Binary output");
        return;
    }

    const auto vars = transient_variables(node_names, branch_names, result.timepoints.front());
    write_header(out, plot_name, "real", vars.size(), std::to_string(num_points));
    write_variables(out, vars);
    write_binary_marker(out);

    const auto& first = result.timepoints.front();
    const auto add_time = [](const solvers::TimePoint& point, const auto& add) { add(point.time); };
    write_points(out, result.timepoints, add_time, first.node_voltages.size(), first.branch_currents.size());
    close_output(out, filepath_);

    spdlog::info("Wrote {} to RAW Binary file: {} ({} points, {} variables)",
                 util::to_lower_copy(plot_name), filepath_, num_points, vars.size());
}

GrowingRawPlot RawBinaryWriter::begin_transient(const std::vector<std::string>& node_names,
                                                const std::vector<std::string>& branch_names,
                                                const solvers::TimePoint& first) {
    // Room for the digits of any number, as ngspice leaves behind it
    const std::string none = fmt::format("{:<{}}", 0, std::numeric_limits<std::size_t>::digits10 + 1);
    std::ostringstream header;
    header.imbue(std::locale::classic());
    const auto vars = transient_variables(node_names, branch_names, first);
    write_header(header, "Transient Analysis", "real", vars.size(), none);
    const auto number_at = header.str().size() - none.size() - 1;
    write_variables(header, vars);
    write_binary_marker(header);
    open_stream();  // Makes the file, or empties it unless the plot is added
    return {filepath_, header.str(), number_at, first.node_voltages.size(), first.branch_currents.size()};
}

GrowingRawPlot::GrowingRawPlot(const std::string& filepath, const std::string& header, std::size_t number_at,
                               std::size_t nodes, std::size_t branches)
    : filepath_(filepath), file_(filepath, std::ios::in | std::ios::out | std::ios::binary | std::ios::ate),
      nodes_(nodes), branches_(branches) {
    number_at_ = file_.tellp() + static_cast<std::streamoff>(number_at);
    file_ << header;
    if (!file_.flush()) throw OutputFileError("Failed to write output file: " + filepath_);
}

void GrowingRawPlot::add(const solvers::TimePoint& point) {
    collected_.push_back(point.time);
    for_each_value(point, nodes_, branches_, [this](Real value) { collected_.push_back(value); });
    ++points_;
}

void GrowingRawPlot::flush() {
    if (collected_.empty()) return;
    file_.seekp(0, std::ios::end);
    file_.write(reinterpret_cast<const char*>(collected_.data()), static_cast<std::streamsize>(collected_.size() * sizeof(Real)));
    collected_.clear();
    file_.flush();  // The number counts only points that the file has
    file_.seekp(number_at_);
    file_ << points_;
    if (!file_.flush()) throw OutputFileError("Failed to write output file: " + filepath_);
}

} // namespace kirimaspice::output
