// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "kirimaspice/output/raw_plot_writer.hpp"
#include "kirimaspice/output/output_error.hpp"
#include "kirimaspice/output/point_rows.hpp"
#include "kirimaspice/output/signal_names.hpp"
#include "kirimaspice/util/ascii.hpp"
#include "kirimaspice/util/string_utils.hpp"

#include <algorithm>
#include <chrono>
#include <ctime>
#include <fmt/format.h>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string_view>

namespace kirimaspice::output {

std::string raw_file_date() {
    const std::time_t now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm local{};
#if defined(_WIN32)
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    char text[64];
    std::strftime(text, sizeof(text), "%a %b %d %H:%M:%S %Y", &local);
    return text;
}

// The name of a signal as ngspice has it: in lower case, and without blanks,
// at which readers of the file would part it
static std::string raw_name(const std::string& title) {
    std::string name = lower_case(title);
    std::erase_if(name, [](char c) { return util::is_space(c); });
    return name;
}

// The quantity of a signal by its name; that of an expression is not known
static std::string raw_quantity(const std::string& name) {
    if (name.starts_with('@')) return branch_signal(name).quantity;
    if (name == "time" || name == "frequency") return name;
    const auto open = name.find('(');
    // One signal, whose bracket the end closes; it may have a range, v(b)[2,4]
    const auto close = name.find(')');
    const bool one = open != std::string::npos && close != std::string::npos && name.find('(', open + 1) == std::string::npos &&
                     (close + 1 == name.size() || name[close + 1] == '[');
    if (!one) return "notype";
    const std::string_view letters = std::string_view(name).substr(0, open);
    if (letters == "vdb" || letters == "idb") return "decibel";
    if (letters == "vp" || letters == "ip") return "phase";
    if (letters == "v" || letters == "vm" || letters == "vr" || letters == "vi") return "voltage";
    if (letters == "i" || letters == "im" || letters == "ir" || letters == "ii") return "current";
    return "notype";
}

FileSignal plot_signal(const DataTable::Column& column) {
    auto name = raw_name(column.name);
    auto quantity = column.quantity;
    if (quantity.empty()) {
        quantity = raw_quantity(name);
    } else if ((quantity == "voltage" || quantity == "current") && !name.contains('(')) {
        name = fmt::format("{}({})", quantity == "voltage" ? 'v' : 'i', name);  // v(onoise_total), as in ngspice-47
    }
    std::string unit;
    if (quantity == "voltage") unit = "V";
    if (quantity == "current") unit = "A";
    if (quantity == "voltage-density") unit = "V/sqrt(Hz)";
    if (quantity == "current-density") unit = "A/sqrt(Hz)";
    return {name, quantity, unit};
}

void write_raw_plot(const std::string& path, const DataFileRequest& request, const std::string& title,
                    const RawPlotKind& kind, const DataTable& table) {
    std::vector<const DataTable::Column*> columns;
    for (const auto& column : table.columns) {
        if (column.scale || !util::equals_icase(column.name, table.scale_name)) columns.push_back(&column);
    }
    const auto scale_of = [&](const DataTable::Column& column) -> const std::vector<Real>& {
        return column.scale ? column.scale->x : table.scale;
    };
    for (const auto* column : columns) {
        if (scale_of(*column) != scale_of(*columns.front()) || column->values.size() != columns.front()->values.size()) {
            throw std::runtime_error(fmt::format("{} and {} do not have the same points, as the signals of one plot of a raw file have",
                                                 columns.front()->name, column->name));
        }
    }

    struct Variable {
        std::string name, quantity;
        const std::vector<Real>*real, *imaginary;
    };
    std::vector<Variable> variables;
    const auto* own = columns.empty() ? nullptr : columns.front()->scale.get();
    if (own && own->name != table.scale_name) {
        const auto name = raw_name(own->name);
        variables.push_back({name, own->quantity.empty() ? raw_quantity(name) : own->quantity, &own->x, nullptr});
    } else if (!kind.scale.empty()) {
        variables.push_back({kind.scale, kind.scale_quantity, own ? &own->x : &table.scale, nullptr});
    }
    for (const auto* column : columns) {
        const auto signal = plot_signal(*column);
        const auto* imaginary = column->imaginary.empty() ? nullptr : &column->imaginary;
        variables.push_back({signal.name, signal.quantity, &column->values, imaginary});
    }
    if (variables.empty()) return;
    const bool complex = kind.complex || std::ranges::any_of(variables, &Variable::imaginary);
    const std::size_t points = variables.front().real->size();

    std::ofstream out = open_output(path, std::ios::binary | (request.append ? std::ios::app : std::ios::trunc));
    if (!out.is_open()) throw OutputFileError(fmt::format("Failed to open file for writing: {}", path));
    out << "Title: " << title << "\nDate: " << raw_file_date() << "\nPlotname: " << kind.name
        << "\nFlags: " << (complex ? "complex" : "real") << "\nNo. Variables: " << variables.size()
        << "\nNo. Points: " << points << "\nVariables:\n";
    for (std::size_t k = 0; k < variables.size(); ++k) {
        out << '\t' << k << '\t' << variables[k].name << '\t' << variables[k].quantity << '\n';
    }
    out << (request.ascii ? "Values:\n" : "Binary:\n");

    const auto for_each_part = [&](std::size_t point, const auto& use) {
        for (const auto& variable : variables) {
            use((*variable.real)[point], variable.imaginary ? (*variable.imaginary)[point] : 0.0);
        }
    };
    if (request.ascii) {
        CollectedOutput<fmt::memory_buffer> text(out);
        for (std::size_t point = 0; point < points; ++point) {
            const auto end = std::back_inserter(text.buffer());
            fmt::format_to(end, " {}", point);
            for_each_part(point, [&](Real real, Real imaginary) {
                fmt::format_to(end, "\t{:.15e}", real);
                if (complex) fmt::format_to(end, ",{:.15e}", imaginary);
                fmt::format_to(end, "\n");
            });
            fmt::format_to(end, "\n");
            text.end_point();
        }
        text.write();
    } else {
        static_assert(sizeof(Real) == 8, "the format has 8-byte floating-point numbers");
        CollectedOutput<std::vector<Real>> values(out);
        for (std::size_t point = 0; point < points; ++point) {
            for_each_part(point, [&](Real real, Real imaginary) {
                values.buffer().push_back(real);
                if (complex) values.buffer().push_back(imaginary);
            });
            values.end_point();
        }
        values.write();
    }
    close_output(out, path);
}

}  // namespace kirimaspice::output
