// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include "kirimaspice/core/types.hpp"
#include "kirimaspice/output/output_error.hpp"
#include "kirimaspice/output/touchstone_writer.hpp"

#include <fmt/format.h>

#include <charconv>
#include <filesystem>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace kirimaspice::output {

// The path without the extension of its last component
inline std::string path_stem(const std::string& path) {
    const std::size_t slash = path.find_last_of("/\\");
    const std::size_t dot = path.find_last_of('.');
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) {
        return path;
    }
    return path.substr(0, dot);
}

// The path with suffix inserted before the extension of its last component
inline std::optional<std::string> with_suffix(const std::optional<std::string>& path,
                                              const std::string& suffix) {
    if (!path || suffix.empty()) {
        return path;
    }
    const std::string stem = path_stem(*path);
    return stem + suffix + path->substr(stem.size());
}

// Preserve compact sweep labels when they round-trip. Compare temperatures
// in kelvins so converting back to Celsius does not expose rounding noise.
inline std::string sweep_label(Real value, Real offset = 0.0) {
    const Real displayed = value - offset;
    for (int digits = 6; digits <= std::numeric_limits<Real>::max_digits10; ++digits) {
        const std::string label = fmt::format("{:.{}g}", displayed, digits);
        Real rounded{};
        const auto parsed = std::from_chars(label.data(), label.data() + label.size(), rounded);
        if (parsed.ec == std::errc{} && rounded + offset == value) return label;
    }
    return fmt::format("{}", displayed);
}

inline std::string step_tag(const std::string& name, const std::optional<Real>& value) {
    return value ? "_" + name + "_" + sweep_label(*value) : std::string{};
}

inline std::string temperature_tag(Real kelvin) {
    return "_" + sweep_label(kelvin, 273.15) + "C";
}

// Existing hard links need equivalent(). Two names for a file that has
// yet to be written can also agree, including through linked directories.
inline std::filesystem::path output_path(const std::string& path) {
    namespace fs = std::filesystem;
    std::error_code error;
    auto file = fs::absolute(path, error);
    for (int depth = 0; !error && depth < 40; ++depth) {
        if (!fs::is_symlink(file, error)) {
            file = fs::weakly_canonical(file, error);
            if (!error) return file;
            break;
        }
        const auto target = fs::read_symlink(file, error);
        file = file.parent_path() / target;
    }
    throw OutputFileError("Cannot resolve output path: " + path);
}

inline bool same_file(const std::filesystem::path& left, const std::filesystem::path& right) {
    std::error_code error;
    return left == right || std::filesystem::equivalent(left, right, error);
}

inline bool requests_monte_carlo(const SimulationConfig& config) {
    return config.directives_read.contains(".MC") || config.directives_read.contains(".MONTECARLO");
}

// The inputs and outputs of one run. Check before opening any writer.
class OutputPaths {
public:
    OutputPaths(const std::string& netlist, const std::optional<std::string>& raw,
                const std::optional<std::string>& binary, const std::optional<std::string>& result) {
        add_input("netlist", netlist);
        add("--raw-out", raw);
        add("--raw-binary-out", binary);
        add("--result", result);
    }

    // An include can occur more than once or under several names. Only
    // sharing a path with an output is an error.
    void add_input(const std::string& name, const std::string& path) {
        const auto place = output_path(path);
        if (inputs_.contains(place)) return;
        for (const auto& [other, file] : outputs_) {
            if (same_file(file, place)) throw OutputFileError(other + " and " + name + " name the same file");
        }
        inputs_.emplace(place, name);
    }

    std::optional<std::string> owner(const std::filesystem::path& place) const {
        for (const auto& [file, name] : inputs_) if (same_file(file, place)) return name;
        for (const auto& [name, file] : outputs_) if (same_file(file, place)) return name;
        return std::nullopt;
    }

    // The writers use the same names as the sweep preflight, including
    // temperature and parameter suffixes before the file extension.
    std::string ac_csv, disto_csv, mc_csv, touchstone;
    std::optional<std::string> wav;

    OutputPaths for_run(const SimulationConfig& config, const std::string& base, const std::optional<std::string>& wav,
                        const std::string& suffix) const {
        auto paths = *this;
        if (config.ac_requested) {
            paths.ac_csv = base + "_ac" + suffix + ".csv";
            paths.add("AC CSV", paths.ac_csv);
        }
        if (config.distortion.enabled) {
            paths.disto_csv = base + "_disto" + suffix + ".csv";
            paths.add("DISTO CSV", paths.disto_csv);
        }
        if (!config.control_block && requests_monte_carlo(config)) {
            paths.mc_csv = base + "_mc" + suffix + ".csv";
            paths.add("Monte Carlo CSV", paths.mc_csv);
        }
        if (config.sparam.enabled) {
            const auto ports = static_cast<std::uint32_t>(config.sparam.ports.size());
            paths.touchstone = base + suffix + TouchstoneWriter::get_extension(ports);
            paths.add("Touchstone", paths.touchstone);
        }
        paths.wav = with_suffix(wav, suffix);
        paths.add("--wav-out", paths.wav);
        return paths;
    }

    // An early step writes to the shared raw file. Check the names of
    // later steps as well before it can truncate any of their files.
    void check_sweep(const SimulationConfig& config, const std::string& base, const std::optional<std::string>& wav,
                     const std::string& name, const std::vector<std::optional<Real>>& steps) const {
        if (!config.ac_requested && !config.distortion.enabled && !config.sparam.enabled &&
            !requests_monte_carlo(config) && !wav) return;
        const auto& temperatures = config.temp_sweep.temperatures;
        for (const auto& step : steps) {
            const auto suffix = step_tag(name, step);
            if (config.temp_sweep.enabled && temperatures.size() > 1) {
                for (const auto temp : temperatures) for_run(config, base, wav, suffix + temperature_tag(temp));
            } else {
                for_run(config, base, wav, suffix);
            }
        }
    }

private:
    void add(const std::string& name, const std::optional<std::string>& path) {
        if (!path) return;
        const auto place = output_path(*path);
        if (const auto other = owner(place)) throw OutputFileError(*other + " and " + name + " name the same file");
        outputs_.emplace_back(name, place);
    }

    std::map<std::filesystem::path, std::string> inputs_;
    std::vector<std::pair<std::string, std::filesystem::path>> outputs_;
};

}  // namespace kirimaspice::output
