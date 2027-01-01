// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/output/distortion_csv_writer.cpp
#include "kirimaspice/output/distortion_csv_writer.hpp"

#include "kirimaspice/output/output_error.hpp"

#include <fmt/format.h>
#include <spdlog/spdlog.h>

#include <cmath>
#include <fstream>
#include <numbers>
#include <vector>

namespace kirimaspice::output {

void write_distortion_csv(const std::string& path, const circuit::CircuitGraph& circuit,
                          const solvers::DistortionResult& result) {
    std::ofstream out = open_output(path);
    if (!out.is_open()) throw OutputFileError(fmt::format("Failed to open file for writing: {}", path));

    const auto probe_nodes = circuit.probe_nodes();
    std::vector<std::string> nodes(circuit.num_nodes() - 1);  // without ground
    for (const auto& name : circuit.get_node_names()) {
        const auto id = circuit.get_node_id(name);
        if (id != NODE_GND) nodes[id - 1] = name;
    }

    out << "# Distortion Analysis Result\n";
    out << "# Title: " << circuit.title() << "\n";
    out << "# Simulator: kirimaspice v" KIRIMASPICE_VERSION "\n";
    out << "# Peak amplitudes at the frequencies made of f1, the first column";
    if (result.second_frequency > 0.0) out << fmt::format(", and f2 = {:.15e} Hz", result.second_frequency);
    out << "\nfrequency";
    const auto name_columns = [&](const std::string& product, const std::string& node, bool ratio) {
        for (const char* part : {"real", "imag", "mag_dB", "phase_deg"}) {
            out << fmt::format(",{}:v({})_{}", product, node, part);
        }
        if (ratio) out << fmt::format(",{}:v({})_percent", product, node);
    };
    for (const auto& node : nodes) {
        if (probe_nodes.contains(node)) continue;
        name_columns("f1", node, false);
        for (const auto& product : result.products) name_columns(product.name, node, true);
    }
    out << "\n";

    const auto write = [&](Complex v) {
        out << fmt::format(",{:.15e},{:.15e},{:.15e},{:.15e}", v.real(), v.imag(), 20.0 * std::log10(std::abs(v)),
                           std::arg(v) * 180.0 / std::numbers::pi);
    };
    for (std::size_t row = 0; row < result.frequencies.size(); ++row) {
        out << fmt::format("{:.15e}", result.frequencies[row]);
        for (std::size_t node = 0; node < nodes.size(); ++node) {
            if (probe_nodes.contains(nodes[node])) continue;
            const Complex fundamental = result.fundamental[row][node];
            write(fundamental);
            for (const auto& product : result.products) {
                write(product.phasors[row][node]);
                out << fmt::format(",{:.15e}", solvers::distortion_percent(product.phasors[row][node], fundamental));
            }
        }
        out << "\n";
    }
    close_output(out, path);
    spdlog::info("Distortion analysis result written to: {}", path);
}

}  // namespace kirimaspice::output
