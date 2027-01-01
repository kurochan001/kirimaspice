// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/output/data_table_writer.cpp
#include "kirimaspice/output/data_table_writer.hpp"

#include "kirimaspice/output/output_error.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <filesystem>
#include <fstream>

namespace kirimaspice::output {

std::optional<std::string> refused_data_file(const std::string& path, const std::string& netlist) {
    namespace fs = std::filesystem;
    const fs::path given(path);
    if (given.filename().empty()) return "it names no file";
    if (given.is_absolute()) return "it is an absolute path";
    for (const auto& part : given) {
        const std::string name = part.string();
        if (name == "..") return "it leaves the folder where the program was started";
        if (name != "." && name.starts_with('.')) return "a part of it is hidden";
    }
    std::error_code error;
    const fs::path folder = fs::canonical(fs::current_path(error), error);
    const fs::path file = error ? fs::path() : fs::weakly_canonical(folder / given, error);
    if (error) return error.message();
    if (std::ranges::mismatch(folder, file).in1 != folder.end()) {
        return "a symbolic link leads out of the folder where the program was started";
    }
    if (fs::equivalent(file, netlist, error)) return "it is the netlist";
    if (fs::exists(file, error) && !fs::is_regular_file(file, error)) return "it is no regular file";
    return std::nullopt;
}

void write_text_file(const std::string& path, const DataFileRequest& request) {
    std::ofstream out = open_output(path, request.append ? std::ios::app : std::ios::trunc);
    if (!out.is_open()) throw OutputFileError(fmt::format("Failed to open file for writing: {}", path));
    out << request.text;
}

void write_data_table(const std::string& path, const DataFileRequest& request, const DataTable& table) {
    if (table.columns.empty()) return;
    const auto& first = table.columns.front();
    const auto scale_of = [&](const DataTable::Column& column) -> const std::vector<Real>& {
        return column.scale ? column.scale->x : table.scale;
    };
    for (const auto& column : table.columns) {
        if (column.values.size() != first.values.size()) {
            throw std::runtime_error(fmt::format("{} has {} points and {} has {}: the columns of a file need the same number", first.name,
                                                 first.values.size(), column.name, column.values.size()));
        }
        if (request.one_scale && scale_of(column) != scale_of(first)) {
            throw std::runtime_error(fmt::format("{} and {} have different scales, and set wr_singlescale asks for one", first.name, column.name));
        }
    }
    std::ofstream out = open_output(path, request.append ? std::ios::app : std::ios::trunc);
    if (!out.is_open()) throw OutputFileError(fmt::format("Failed to open file for writing: {}", path));

    // Each line is that of the names or of a point
    const auto write_line = [&](const auto& write_scale, const auto& write_column) {
        for (std::size_t k = 0; k < table.columns.size(); ++k) {
            if (k == 0 || !request.one_scale) write_scale(table.columns[k]);
            write_column(table.columns[k]);
        }
        out << '\n';
    };
    if (request.with_names) {
        const auto name = [&](const std::string& text) { out << fmt::format(" {:<{}}", text, request.digits + 7); };
        const auto name_scale = [&](const DataTable::Column& column) {
            name(column.scale ? column.scale->name : table.scale_name);
        };
        write_line(name_scale, [&](const DataTable::Column& column) {
            name(column.name);
            if (!column.imaginary.empty()) name(column.name);
        });
    }
    const auto number = [&](Real value) { out << fmt::format("{: .{}e} ", value, request.digits); };
    for (std::size_t row = 0; row < first.values.size(); ++row) {
        write_line([&](const DataTable::Column& column) { number(scale_of(column)[row]); }, [&](const DataTable::Column& column) {
            number(column.values[row]);
            if (!column.imaginary.empty()) number(column.imaginary[row]);
        });
    }
    close_output(out, path);
}

}  // namespace kirimaspice::output
