// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/main.cpp
#include "kirimaspice/analysis/circuit_optimizer.hpp"
#include "kirimaspice/analysis/netlist_run.hpp"
#include "kirimaspice/analysis/run_control.hpp"
#include "kirimaspice/analysis/wcase_analyzer.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/parser/control_alterations.hpp"
#include "kirimaspice/parser/given_values.hpp"
#include "kirimaspice/parser/inspect.hpp"
#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/solvers/periodic_solver.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"
#include "kirimaspice/solvers/ac_solver.hpp"
#include "kirimaspice/solvers/pole_zero_solver.hpp"
#include "kirimaspice/solvers/operating_point_table.hpp"
#include "kirimaspice/solvers/output_signal.hpp"
#include "kirimaspice/solvers/requested_analysis.hpp"
#include "kirimaspice/util/expression_names.hpp"
#include "output/hdf5_writer.hpp"
#ifdef KIRIMASPICE_WITH_OSDI
#include "kirimaspice/devices/osdi_device.hpp"
#endif
#include "kirimaspice/output/output_error.hpp"
#include "kirimaspice/output/ac_csv_writer.hpp"
#include "kirimaspice/output/data_table_writer.hpp"
#include "kirimaspice/output/distortion_csv_writer.hpp"
#include "kirimaspice/output/monte_carlo_csv.hpp"
#include "kirimaspice/output/raw_plot_writer.hpp"
#include "kirimaspice/output/raw_writer.hpp"  // (Nutmeg ASCII)
#include "kirimaspice/output/raw_binary_writer.hpp"  // (Raw Binary)
#include "kirimaspice/output/run_result.hpp"
#include "kirimaspice/output/saved_signals.hpp"
#include "kirimaspice/output/signal_names.hpp"
#include "kirimaspice/output/touchstone_writer.hpp"
#include "kirimaspice/output/wav_writer.hpp"  // (WAV)
#include "kirimaspice/devices/device_evaluation_error.hpp"
#include "kirimaspice/devices/voltage_source.hpp"
#include "kirimaspice/core/types.hpp"
#include "kirimaspice/measure/analysis_measures.hpp"
#include "kirimaspice/util/quiet_log.hpp"
#include "kirimaspice/util/units.hpp"

#include <spdlog/spdlog.h>
#include <spdlog/sinks/base_sink.h>
#include <iostream>
#include <cmath>
#include <complex>
#include <type_traits>
#include <filesystem>
#include <functional>
#include <fstream>
#include <sstream>
#include <optional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <cstdlib>
#include <algorithm>
#include <charconv>
#include <csignal>
#include <limits>
#include <utility>

using namespace kirimaspice;

// The exit codes, as kirimasim's (its docs/spec/CLI.md 5): 0 the analyses
// finished, 1 an analysis failed, 2 an error of the command line or the
// input (also an output file that cannot be written), 3 an internal error
constexpr int kExitAnalysisFailed = 1;
constexpr int kExitInputError = 2;
constexpr int kExitInternalError = 3;

// The files a run writes; the WAV, CSV and Touchstone names carry
// the temperature suffix of a run under a .TEMP list (with_suffix)
struct OutputFiles {
    std::string netlist;     // which the run reads, and must not write over
    std::optional<std::string> output_base;  // -o, before stripping the extension
    std::string ac_csv;
    std::string disto_csv;
    std::string touchstone;  // without its extension, .s<ports>p
    std::string suffix;      // for the files of wrdata and write
    std::optional<std::string> raw;
    std::optional<std::string> raw_binary;
    std::optional<std::string> wav;
    std::uint32_t wav_sample_rate = 44100;
    std::uint16_t wav_bits_per_sample = 16;
    // Those of wrdata and write, with the DataFileRequest::file that has begun each
    std::shared_ptr<std::map<std::filesystem::path, std::size_t>> begun = {};
    std::shared_ptr<output::RunResult> result = {};  // of --result
    output::Hdf5Writer* hdf5 = nullptr;
};

// The path without the extension of its last component
static std::string path_stem(const std::string& path) {
    const std::size_t slash = path.find_last_of("/\\");
    const std::size_t dot = path.find_last_of('.');
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) {
        return path;
    }
    return path.substr(0, dot);
}

// The path with suffix inserted before the extension of its last component
static std::optional<std::string> with_suffix(const std::optional<std::string>& path,
                                              const std::string& suffix) {
    if (!path || suffix.empty()) {
        return path;
    }
    const std::string stem = path_stem(*path);
    return stem + suffix + path->substr(stem.size());
}

// Preserve compact sweep labels when they round-trip. Compare temperatures
// in kelvins so converting back to Celsius does not expose rounding noise.
static std::string sweep_label(Real value, Real offset = 0.0) {
    const Real displayed = value - offset;
    for (int digits = 6; digits <= std::numeric_limits<Real>::max_digits10; ++digits) {
        const std::string label = fmt::format("{:.{}g}", displayed, digits);
        Real rounded{};
        const auto parsed = std::from_chars(label.data(), label.data() + label.size(), rounded);
        if (parsed.ec == std::errc{} && rounded + offset == value) return label;
    }
    return fmt::format("{}", displayed);
}

// The signals with `all` written out
static std::vector<std::string> named_signals(const std::vector<std::string>& signals, const circuit::CircuitGraph& circuit) {
    std::vector<std::string> names;
    for (const auto& signal : signals) {
        if (!util::equals_icase(signal, "all")) {
            names.push_back(signal);
            continue;
        }
        const auto every = solvers::every_signal(circuit);
        names.insert(names.end(), every.begin(), every.end());
    }
    return names;
}

// The same for a raw file of write, whose `all` is what .SAVE keeps. The
// operating values of devices have none in AC.
static std::vector<std::string> kept_signals(const std::vector<std::string>& signals, const output::SavedSignals& saved, bool ac) {
    std::vector<std::string> names;
    for (const auto& signal : signals) {
        if (!util::equals_icase(signal, "all")) {
            names.push_back(signal);
            continue;
        }
        for (const auto& node : saved.node_names()) {
            if (node != NODE_GND_NAME) names.push_back("v(" + node + ")");
        }
        for (const auto& branch : saved.branch_names()) {
            const bool value = branch.starts_with('@');
            if (!value || !ac) names.push_back(value ? branch : "i(" + branch + ")");
        }
    }
    return names;
}

// The tables of .PRINT DC, .PRINT TRAN, .PRINT AC and .PRINT DISTO after their
// analysis: a column of the swept value (the source of .DC, time, frequency)
// and one for each signal at every point, as SPICE prints .PRINT; nothing
// without a .PRINT of that analysis (the raw, WAV and CSV files hold the
// whole result). A signal is v(node), v(positive,negative) or i(branch); in AC
// and DISTO also vr, vi, vm, vp
// (radians) and vdb, and ir, ii, im, ip and idb, as ngspice-45.2 takes them,
// and v(<node>) and i(<source>) give two columns there, _real and _imag, as
// the AC CSV file has them. par('...') is an expression of signals, in AC its
// response at the operating point, and in the others an expression may also stand
// alone, v(a)-v(b); `all` is every node voltage and every branch current; a signal
// that names no node or element is left out with a warning.
static std::vector<solvers::AnalysisSignal> print_columns(const std::string& analysis, const std::vector<std::string>& signals,
                                              const circuit::CircuitGraph& circuit, const SimulationConfig& config,
                                              const ComputedWaveforms& waveforms, const DenseVector* operating_point = nullptr) {
    std::vector<solvers::AnalysisSignal> columns;
    for (const auto& signal : named_signals(signals, circuit)) {
        try {
            columns.push_back(solvers::read_analysis_signal(analysis, signal, circuit, config, operating_point, waveforms));
            // The tables of the others hold real numbers: a column for each part
            if (analysis == "AC" || !columns.back().computed_complex()) continue;
            const auto whole = columns.back().computed;
            columns.pop_back();
            for (const bool imaginary : {false, true}) {
                auto part = std::make_shared<ComputedWaveform>(ComputedWaveform{whole->title + (imaginary ? "_imag" : "_real"), {}});
                for (const auto& value : whole->values) part->values.emplace_back(imaginary ? value.imag() : value.real());
                columns.push_back({part->title, {}, "r", part->title, nullptr, std::move(part)});
            }
        } catch (const std::exception& e) {
            spdlog::warn(".PRINT {} {}: {}; left out", analysis, signal, e.what());
        }
    }
    return columns;
}

// The scale of an analysis in the files of its wrdata and write commands
struct FileScale {
    std::string name;  // in a table
    std::vector<Real> values;
    output::RawPlotKind raw;
};

// The scale of a DC sweep in a raw file, by what it sweeps, as in ngspice-47
// (run 2026-12-27); a parameter, which ngspice cannot sweep, has its own name
static output::RawPlotKind raw_dc_plot(const DCSweepConfig& sweep) {
    const auto plot = [](const std::string& scale, const std::string& quantity) {
        return output::RawPlotKind{solvers::plot_title(AnalysisRequest::Kind::DC), scale, quantity};
    };
    if (sweep.parameter) return plot(sweep.source_name, "notype");
    if (util::equals_icase(sweep.source_name, "TEMP")) return plot("temp-sweep", "temp-sweep");
    switch (std::toupper(static_cast<unsigned char>(sweep.source_name.front()))) {
        case 'I': return plot("i(i-sweep)", "current");
        case 'R': return plot("res-sweep", "res-sweep");
        default: return plot("v(v-sweep)", "voltage");
    }
}

// The same for the scale of results with names of their own: frequency, or that of a raw file
static std::pair<std::string, std::string> raw_scale(const std::string& name) {
    if (name == "v-sweep") return {"v(v-sweep)", "voltage"};
    if (name == "i-sweep") return {"i(i-sweep)", "current"};
    const bool own = name == "time" || name == "frequency" || name.ends_with("-sweep");
    return {name, own ? name : "notype"};
}

// The scale of a plot of results with names of their own, and what a raw file says of it
static FileScale named_scale(const solvers::NamedResults& plot, const std::string& title) {
    const bool complex = std::ranges::any_of(plot.signals, [](const auto& signal) { return signal->complex; });
    if (plot.frequencies.empty()) return {plot.scale, {0.0}, {title, "", "", complex}};
    const auto [name, quantity] = raw_scale(plot.scale);
    return {plot.scale, plot.frequencies, {title, name, quantity, complex}};
}

// One of these results in a file
static output::DataTable::Column named_column(const ComputedWaveform& result) {
    output::DataTable::Column column{result.title, {}, {}, {}, result.quantity.empty() ? "notype" : result.quantity};
    for (const auto& value : result.values) {
        column.values.push_back(value.real());
        if (result.complex) column.imaginary.push_back(value.imag());
    }
    return column;
}

// Why a command of the netlist may not write a file, or nothing when it may
static std::optional<std::string> refused_file(const std::string& path, const OutputFiles& files) {
    if (files.hdf5) files.hdf5->check_other_path(path);
    if (const auto why = output::refused_data_file(path, files.netlist)) return why;
    const auto place = [](const std::string& of) { return std::filesystem::weakly_canonical(std::filesystem::absolute(of)); };
    for (const auto& [option, own] : {std::pair{"--raw-out", files.raw}, {"--raw-binary-out", files.raw_binary}}) {
        if (own && place(*own) == place(path)) return fmt::format("it is the file of {}", option);
    }
    if (files.result && place(files.result->path()) == place(path)) return "it is the file of --result";
    return std::nullopt;
}

// One file of a command of the .CONTROL block. `write` gets its request with the
// name of the file and whether it adds to it. Whether it was written.
static bool write_file_of_command(DataFileRequest request, const OutputFiles& files, const std::string& command,
                                  const std::function<void(const DataFileRequest&)>& write) {
    request.path = *with_suffix(request.path, files.suffix);
    try {
        if (const auto why = refused_file(request.path, files)) throw std::runtime_error(*why);
        const auto place = std::filesystem::path(request.path).lexically_normal();
        const auto begun = files.begun->find(place);
        // A later command, whose analysis has run before this one, has overwritten the file
        if (begun != files.begun->end() && begun->second > request.file) return false;
        request.append = request.file == 0 || (begun != files.begun->end() && begun->second == request.file);
        write(request);
        files.begun->insert_or_assign(place, request.file);
        return true;
    } catch (const output::OutputFileError&) {
        throw;
    } catch (const std::runtime_error& e) {
        spdlog::warn("{} {} is not written: {}", command, request.path, e.what());
        return false;
    }
}

// Those of print, echo and display with > or >>
static void write_text_files(const std::vector<DataFileRequest>& requests, const OutputFiles& files) {
    for (const auto& request : requests) {
        if (request.form != DataFileRequest::Form::TEXT) continue;
        write_file_of_command(request, files, ">", [](const DataFileRequest& file) { output::write_text_file(file.path, file); });
    }
}

// The files of the wrdata and write commands that follow an analysis
// (output::write_data_table, output::write_raw_plot). `column_of` gives the
// values of a signal, or throws std::runtime_error: then the file is not
// written, as in ngspice-47. `waveforms`: those of the analysis, of which some
// have a scale of their own, v(b)[2,4].
static void write_data_files(const std::vector<DataFileRequest>& requests, const ComputedWaveforms& waveforms,
                             const OutputFiles& files, const circuit::CircuitGraph& circuit, const output::SavedSignals& saved,
                             const FileScale& scale, const std::function<output::DataTable::Column(const std::string&)>& column_of) {
    for (const auto& asked : requests) {
        if (asked.form == DataFileRequest::Form::TEXT) {
            write_text_files({asked}, files);
            continue;
        }
        const bool raw = asked.form == DataFileRequest::Form::RAW;
        const char* command = raw ? "write" : "wrdata";
        write_file_of_command(asked, files, command, [&](const DataFileRequest& request) {
            output::DataTable table{scale.name, scale.values, {}};
            auto plot = scale.raw;
            if (request.of_variables) {
                table = {};
                plot = {};
            }
            if (request.plot_name) plot.name = *request.plot_name;
            for (const auto& signal : raw ? kept_signals(request.signals, saved, scale.raw.complex) : named_signals(request.signals, circuit)) {
                try {
                    if (const auto own = solvers::computed_waveform(waveforms, signal)) {
                        auto& column = table.columns.emplace_back(output::DataTable::Column{own->title, {}, {}, own->scale, own->quantity});
                        for (const auto& value : own->values) {
                            column.values.push_back(value.real());
                            if (own->complex) column.imaginary.push_back(value.imag());
                        }
                        continue;
                    }
                    if (util::equals_icase(signal, scale.name)) table.columns.push_back({signal, scale.values});
                    else table.columns.push_back(column_of(signal));
                } catch (const std::runtime_error& e) {
                    throw std::runtime_error(fmt::format("{}: {}", signal, e.what()));
                }
            }
            if (raw) {
                output::write_raw_plot(request.path, request, request.plot_title.value_or(circuit.title()), plot, table);
            } else {
                output::write_data_table(request.path, request, table);
            }
            spdlog::info("{}: {} points written to {}", command,
                         table.columns.empty() ? scale.values.size() : table.columns.front().values.size(), request.path);
        });
    }
}

// One table: `rows` gives, for each point, its value in the first column
// and the value of a column (by reference to the node or branch) there
template <typename Value>
static void print_table(const std::string& heading, const std::string& x_title,
                        const std::vector<solvers::AnalysisSignal>& columns, std::size_t rows,
                        const std::function<std::vector<Real>(std::size_t)>& x_of,
                        const std::function<Value(std::size_t, const solvers::AnalysisSignal&)>& value_of) {
    if (columns.empty()) {
        return;
    }
    std::cout << "\n=== " << heading << " ===\n" << x_title;
    for (const auto& c : columns) {
        if constexpr (std::is_same_v<Value, Complex>) {
            if (c.part.empty()) {
                std::cout << "\t" << c.title << "_real\t" << c.title << "_imag";
                continue;
            }
        }
        std::cout << "\t" << c.title;
    }
    std::cout << "\n";
    for (std::size_t row = 0; row < rows; ++row) {
        const auto x = x_of(row);
        for (std::size_t k = 0; k < x.size(); ++k) {
            std::cout << (k ? "\t" : "") << x[k];
        }
        for (const auto& c : columns) {
            const Value value = value_of(row, c);
            if constexpr (std::is_same_v<Value, Complex>) {
                if (c.part.empty()) std::cout << "\t" << value.real() << "\t" << value.imag();
                else std::cout << "\t" << solvers::ac_part(value, c.part);
            } else {
                std::cout << "\t" << value;
            }
        }
        std::cout << "\n";
    }
}

static void print_transient_table(const std::string& heading, const std::vector<std::string>& signals,
                                  const circuit::CircuitGraph& circuit, const SimulationConfig& config,
                                  const solvers::TransientResult& result, const ComputedWaveforms& waveforms) {
    print_table<Real>(
        heading, "Time (s)", print_columns("TRAN", signals, circuit, config, waveforms),
        result.timepoints.size(), [&](std::size_t row) { return std::vector<Real>{result.timepoints[row].time}; },
        [&](std::size_t row, const solvers::AnalysisSignal& c) {
            const auto& point = result.timepoints[row];
            return c.value_at(point, point.time, row);
        });
}

// "V1 swept from 0 to 5 (step=1)"
static void print_swept_range(const DCSweepConfig& sweep) {
    std::cout << sweep.source_name << " swept ";
    if (sweep.sweep_type == StepType::LIST) {
        std::cout << "over " << sweep.list_values.size() << " values\n";
        return;
    }
    std::cout << "from " << sweep.start_value << " to " << sweep.stop_value;
    if (sweep.sweep_type == StepType::LIN) std::cout << " (step=" << sweep.step_value << ")\n";
    else std::cout << " (" << std::trunc(sweep.step_value) << " points per "
                   << (sweep.sweep_type == StepType::DEC ? "decade" : "octave") << ")\n";
}

static void print_dc_sweep_table(const std::vector<std::string>& signals, const circuit::CircuitGraph& circuit,
                                 const SimulationConfig& config, const DCSweepConfig& sweep,
                                 const DCSweepResult& result, const ComputedWaveforms& waveforms) {
    std::string x_title = sweep.source_name;
    if (sweep.nested_sweep) {
        x_title += "\t" + sweep.nested_sweep->source_name;
    }
    print_table<Real>(
        "DC Sweep Table", x_title, print_columns("DC", signals, circuit, config, waveforms), result.points.size(),
        [&](std::size_t row) {
            std::vector<Real> x{result.points[row].sweep_value};
            if (result.points[row].nested_sweep_value) x.push_back(*result.points[row].nested_sweep_value);
            return x;
        },
        [&](std::size_t row, const solvers::AnalysisSignal& c) {
            return c.value_at(result.points[row], 0.0, row);
        });
}

// The values of .PRINT OP, one line for each
static void print_operating_point_signals(const std::vector<std::string>& signals, const circuit::CircuitGraph& circuit,
                                          const SimulationConfig& config, const DCSweepPoint& point) {
    const auto columns = print_columns("OP", signals, circuit, config, {});
    if (columns.empty()) return;
    std::cout << "\n=== Operating Point Values ===\n";
    for (const auto& c : columns) std::cout << c.title << " = " << c.value_at(point, 0.0, 0) << "\n";
}

static void print_ac_table(const std::vector<std::string>& signals, const circuit::CircuitGraph& circuit,
                           const SimulationConfig& config, const solvers::ACResult& result, const ComputedWaveforms& waveforms) {
    print_table<Complex>(
        "AC Analysis Table", "Frequency (Hz)", print_columns("AC", signals, circuit, config, waveforms, &result.operating_point),
        result.frequency_points.size(),
        [&](std::size_t row) { return std::vector<Real>{result.frequency_points[row].frequency}; },
        [&](std::size_t row, const solvers::AnalysisSignal& c) {
            const auto& x = result.frequency_points[row].solution;
            const std::size_t nodes = circuit.num_nodes() - 1;
            return c.value_in(x, nodes, row);
        });
}

// The products of .DISTO, a table for each, and their ratios to the fundamental
static void print_distortion_tables(const std::vector<std::string>& signals, const circuit::CircuitGraph& circuit,
                                    const SimulationConfig& config, const solvers::DistortionResult& result) {
    const std::size_t nodes = circuit.num_nodes() - 1;
    const auto columns = print_columns("DISTO", signals, circuit, config, {});
    const auto frequency = [&](std::size_t row) { return std::vector<Real>{result.frequencies[row]}; };
    for (const auto& product : result.products) {
        print_table<Complex>("Distortion Product " + product.name, "f1 (Hz)", columns,
                             result.frequencies.size(), frequency,
                             [&](std::size_t row, const solvers::AnalysisSignal& c) {
                                 return c.signal.value_in(product.phasors[row], nodes);
                             });
    }
    // v(out) and vdb(out) have the same ratios
    std::vector<solvers::AnalysisSignal> wholes;
    for (const auto& c : columns) {
        if (std::ranges::none_of(wholes, [&](const auto& other) { return other.whole == c.whole; })) wholes.push_back(c);
    }
    if (wholes.empty()) return;
    std::cout << "\n=== Distortion Ratios to f1 (%) ===\nf1 (Hz)";
    for (const auto& c : wholes) {
        for (const auto& product : result.products) {
            std::cout << "\t" << product.ratio << (product.second != 0 ? " " + product.name : "") << " " << c.whole;
        }
    }
    std::cout << "\n";
    for (std::size_t row = 0; row < result.frequencies.size(); ++row) {
        std::cout << result.frequencies[row];
        for (const auto& c : wholes) {
            for (const auto& product : result.products) {
                std::cout << "\t" << solvers::distortion_percent(c.signal.value_in(product.phasors[row], nodes),
                                                                 c.signal.value_in(result.fundamental[row], nodes));
            }
        }
        std::cout << "\n";
    }
}

// Measures of .MEASURE under their title: one line per measure, in the
// form of ngspice-45.2's batch output, the value and then the points it was
// taken from. A measure that cannot be evaluated is named with its reason
// and the others are printed; the exit code stays 0, as ngspice-45.2's does.
// As a .MEASURE line and the command meas name it
static const char* name_of_analysis(AnalysisRequest::Kind kind) {
    using Kind = AnalysisRequest::Kind;
    return kind == Kind::DC ? "dc" : kind == Kind::TRAN ? "tran" : kind == Kind::AC ? "ac" : kind == Kind::NOISE ? "noise"
         : kind == Kind::SP || kind == Kind::SPECTRUM ? "sp" : kind == Kind::OP ? "op" : "other";
}

// The measures of a nested DC sweep come in groups, one for each value of
// the outer source, each under the line "<outer source> = <value>:".
static void print_measures(const char* title, const std::vector<MeasureResult>& measures,
                           const std::string& outer_source = "") {
    if (measures.empty()) {
        return;
    }
    std::cout << "\n=== " << title << " ===\n";
    std::optional<Real> group;
    std::vector<Real> outer;
    for (const auto& m : measures) {
        if (m.outer_sweep_value) outer.push_back(*m.outer_sweep_value);
    }
    const auto labels = util::distinct_labels(outer);
    for (const auto& m : measures) {
        std::string where;
        if (m.outer_sweep_value) {
            if (!group || *group != *m.outer_sweep_value) {
                group = m.outer_sweep_value;
                std::cout << outer_source << " = " << labels.at(*group) << ":\n";
            }
            where = fmt::format(" for {} = {}", outer_source, labels.at(*group));
        }
        if (!m.success) {
            std::cout << m.name << " failed: " << m.error_message << "\n";
            spdlog::warn(".MEASURE {} failed{}: {}", m.name, where, m.error_message);
            continue;
        }
        std::cout << m.name << " = " << m.value;
        if (m.trig_time && m.targ_time) {
            std::cout << " targ= " << *m.targ_time << " trig= " << *m.trig_time;
        } else if (m.with_value) {
            std::cout << " with= " << *m.with_value;  // MAX_AT and MIN_AT
        } else if (m.at_x && m.range_from) {
            std::cout << " at= " << *m.at_x;  // MAX and MIN
        } else if (m.range_from && m.range_to) {
            std::cout << " from= " << *m.range_from << " to= " << *m.range_to;
        }
        std::cout << "\n";
    }
}

// The table of .OP with the operating values of the transistors and diodes,
// one line for each device, under the names of the values
static void print_operating_values(const std::vector<solvers::OperatingPointTable>& tables) {
    if (tables.empty()) return;
    std::cout << "\n=== Device Operating Points ===\n";
    for (std::size_t k = 0; k < tables.size(); ++k) {
        std::cout << (k > 0 ? "\n" : "") << "Device";
        for (const auto& column : tables[k].columns) std::cout << "\t" << column;
        std::cout << "\n";
        for (const auto& row : tables[k].rows) {
            std::cout << row.device;
            for (const Real value : row.values) std::cout << "\t" << value;
            std::cout << "\n";
        }
    }
}

static void print_skipped_sensitivities(const std::vector<std::string>& not_computed,
                                        const std::vector<std::string>& not_stepped) {
    const struct {
        const char* why;
        const std::vector<std::string>& names;
    } without_rows[] = {{"the value is 0", not_computed},
                        {"the device takes no step of the value", not_stepped}};
    for (const auto& list : without_rows) {
        if (list.names.empty()) {
            continue;
        }
        std::cout << "Not computed (" << list.why << "):";
        for (const auto& name : list.names) {
            std::cout << " " << name;
        }
        std::cout << "\n";
    }
}

// The kinds of analyses that a netlist asks for after one of its
// readings, where the command `reset` reads it several times
struct OtherReadings {
    std::set<AnalysisRequest::Kind> after;
};

// A single verified period is a time plot. As for .TRAN, read_output_probes
// has already provided branch currents for signals such as .SAVE i(L1).
static int run_periodic(const circuit::CircuitGraph& circuit, const SimulationConfig& config,
                        const OutputFiles& files, const output::SavedSignals& saved) {
    using enum solvers::PeriodicStatus;
    auto result = solvers::PeriodicSolver(circuit, config).solve(*config.periodic);
    if (result.status != success) {
        spdlog::error("{}", result.diagnostic);
        return result.status == invalid_input || result.status == unsupported ? kExitInputError : kExitAnalysisFailed;
    }
    std::cout << fmt::format("PSS verified {} points in one period, {} corrections, {} period evaluations, "
                             "{} accepted steps, {} transient Newton iterations, residual ratio {:.6g}, {:.6g} s elapsed\n",
                             result.timepoints.size(), result.corrections, result.period_evaluations,
                             result.accepted_steps, result.transient_iterations, result.residual_ratio,
                             result.elapsed_seconds);
    if (!files.raw && !files.raw_binary) return 0;

    solvers::TransientResult plot{};
    plot.timepoints = std::move(result.timepoints);
    if (!saved.keeps_all()) plot = saved.apply(std::move(plot));
    const std::string title = "Periodic Steady-State Analysis";
    if (files.raw)
        output::RawWriter(*files.raw, false).write_transient(saved.node_names(), saved.branch_names(), plot, title);
    if (files.raw_binary)
        output::RawBinaryWriter(*files.raw_binary, false).write_transient(saved.node_names(), saved.branch_names(), plot, title);
    return 0;
}

// Run the analyses of the netlist once, at the temperature of config, each in
// its place in control_sweeps.order, or the operating point when the netlist
// asks for none. Which ones is what the parser recorded, so an analysis line
// counts as the parser reads it: joined to its continuation lines, from
// .INCLUDE and .LIB text, in the branch of .IF taken, never in a comment.
// Returns the exit code. raw_append_mode and raw_binary_plots, the number of
// plots in the binary raw file, carry over from run to run, so the raw files
// hold the plots of every run. With `control`, another program follows the
// analyses and can hold up a transient or end the run (solvers::RunStopped).
static int run_analyses(circuit::CircuitGraph& circuit_graph, const SimulationConfig& config,
                        const SimulationConfig::ControlSweeps& control_sweeps, const OtherReadings& others,
                        const OutputFiles& files, bool& raw_append_mode, std::size_t& raw_binary_plots,
                        analysis::RunControl* control) {
    parser::ControlAlterations unchanged;
    auto& edits = control_sweeps.alterations ? *control_sweeps.alterations : unchanged;
    auto* circuit = &circuit_graph;
    const auto& raw_output_file = files.raw;
    const auto& raw_binary_output_file = files.raw_binary;
    const auto& wav_output_file = files.wav;
    const auto wav_sample_rate = files.wav_sample_rate;
    const auto wav_bits_per_sample = files.wav_bits_per_sample;

    auto node_names = circuit->get_node_names();
    const auto branch_names = circuit->branch_names();
    // The signals the output files hold: all, or those of .SAVE and of the
    // save commands before the analysis (AnalysisRequest::saved)
    const auto probe_nodes = circuit->probe_nodes();
    const auto saved_first = [&](std::size_t count) {
        auto output = config.output;
        output.saved_signals.resize(std::min(count, output.saved_signals.size()));
        return output::SavedSignals(output, node_names, branch_names, probe_nodes, circuit->device_value_names());
    };
    const auto saved_by_all = saved_first(AnalysisRequest::kAllSaved);
    if (config.periodic) {
        if (control || files.wav) {
            spdlog::error(".PSS does not support --control or --wav-out");
            return kExitInputError;
        }
        return run_periodic(circuit_graph, config, files, saved_by_all);
    }
    const auto saved_for = [&](const AnalysisRequest& request) {
        if (request.saved >= config.output.saved_signals.size()) return saved_by_all;
        const util::QuietLog quiet(spdlog::level::err);  // that of all of them has given the messages
        return saved_first(request.saved);
    };

    // What a PARAM measure may name beside the measures of its analysis
    const measure::MeasureNames measure_names{config.global_params, config.global_funcs};
    using Kind = AnalysisRequest::Kind;
    // The measures of each analysis, for the PARAM measures of several
    std::map<SimMode, std::vector<MeasureResult>> measured;
    auto report_measures = [&](SimMode analysis, const char* title, const std::vector<MeasureResult>& results,
                               const std::string& outer_source = "") {
        print_measures(title, results, outer_source);
        if (files.result) {
            const auto kind = analysis == SimMode::TRANSIENT ? Kind::TRAN : analysis == SimMode::AC ? Kind::AC : Kind::DC;
            files.result->measured(name_of_analysis(kind), results, outer_source);
        }
        measured[analysis].insert(measured[analysis].end(), results.begin(), results.end());
    };

    auto order = control_sweeps.order;
    // A netlist without an analysis line runs the operating point as if it had
    // .OP; .OP with .DC runs both, as ngspice-45.2 does (run 2026-11-28)
    if (order.empty() && config.asks_for_no_analysis()) {
        order = {{Kind::OP}};
        spdlog::info("No analysis specified, running the operating point as for .OP");
    }

    // The result of a request: that which a command of the .CONTROL block has read
    // already, or computed here
    const auto result_of = [&](const AnalysisRequest& request) {
        return request.result ? std::move(*request.result)
                              : solvers::run_requested_analysis(*circuit, config, config, control_sweeps, request, control);
    };

    // The plot that an analysis adds to the binary raw file
    const auto next_plot = [&](Kind kind) {
        const bool has_plot = raw_binary_output_file &&
            (kind == Kind::OP || kind == Kind::DC || kind == Kind::TRAN || kind == Kind::AC || kind == Kind::NOISE);
        return has_plot ? std::optional(raw_binary_plots) : std::nullopt;
    };

    // The files of wrdata and write with the results of op, dc and tran
    const auto write_real_files = [&](const AnalysisRequest& request, const std::string& analysis, FileScale scale,
                                      const auto& points, const auto& scale_of, const auto& time_of) {
        if (request.data_files.empty()) return;
        for (const auto& point : points) scale.values.push_back(scale_of(point));
        write_data_files(request.data_files, request.waveforms, files, *circuit, saved_for(request), scale, [&](const std::string& signal) {
            const auto column = solvers::read_analysis_signal(analysis, signal, *circuit, config, nullptr, request.waveforms);
            output::DataTable::Column values{column.title, {}};
            for (std::size_t k = 0; k < points.size(); ++k) {
                values.values.push_back(column.value_at(points[k], time_of(points[k]), k));
                if (column.computed_complex()) values.imaginary.push_back(column.computed->values.at(k).imag());
            }
            return values;
        });
    };

    // A signal of ac or disto in them, from the solution at each point
    const auto small_signal_column = [&](const solvers::AnalysisSignal& column, std::size_t points, const auto& solution_at) {
        output::DataTable::Column values{column.title, {}};
        for (std::size_t k = 0; k < points; ++k) {
            const Complex value = column.value_in(solution_at(k), circuit->num_nodes() - 1, k);
            values.values.push_back(column.part.empty() ? value.real() : solvers::ac_part(value, column.part));
            if (column.part.empty()) values.imaginary.push_back(value.imag());
        }
        return values;
    };

    const auto run_dc = [&](const AnalysisRequest& request) {
        const auto index = request.index;
        const auto& sweep = control_sweeps.dc[index].sweep;
        const auto signals = solvers::commands_of(control_sweeps.dc, index, &ControlWaveformSweep<DCSweepConfig>::first_print,
                                         config.output.print_dc_signals);
        const auto measures = solvers::commands_of(control_sweeps.dc, index,
                                          &ControlWaveformSweep<DCSweepConfig>::first_measure, config.measures);
        auto result = result_of(request);
        if (result.status != ConvergenceStatus::SUCCESS) {
            spdlog::error("DC sweep failed; no sweep output written");
            return false;
        }
        auto& sweep_result = std::get<DCSweepResult>(result.values);

        std::cout << "\n=== DC Sweep Results ===\n";
        std::cout << (sweep.parameter ? "Parameter " : "Source ");
        print_swept_range(sweep);
        if (sweep.nested_sweep) {
            std::cout << (sweep.nested_sweep->parameter ? "Nested parameter " : "Nested source ");
            print_swept_range(*sweep.nested_sweep);
        }
        std::cout << "Points solved: " << sweep_result.points.size()
                  << " (status=" << (sweep_result.all_converged() ? "SUCCESS" : "PARTIAL") << ")\n";
        if (!sweep_result.points.empty()) {
            const auto& first = sweep_result.points.front();
            const auto& last = sweep_result.points.back();
            std::cout << "First sweep value: " << first.sweep_value
                      << ", last sweep value: " << last.sweep_value << "\n";
        }
        std::cout << "The swept values are in the raw files (--raw-out, --raw-binary-out).\n";
        print_dc_sweep_table(signals, *circuit, config, sweep, sweep_result, request.waveforms);
        report_measures(
            SimMode::DC, "Measurements for DC Analysis",
            measure::dc_sweep_measures(measures, *circuit, sweep_result, measure_names, request.waveforms),
            sweep.nested_sweep ? sweep.nested_sweep->source_name : "");

        write_real_files(request, "DC", {sweep.scale_name(), {}, raw_dc_plot(sweep)}, sweep_result.points,
                         [](const auto& point) { return point.sweep_value; }, [](const auto&) { return 0.0; });

        const auto saved = saved_for(request);
        if ((raw_output_file || raw_binary_output_file || files.hdf5) && !saved.keeps_all()) {
            sweep_result = saved.apply(std::move(sweep_result));
        }
        if (raw_output_file) {
            output::RawWriter raw_writer(*raw_output_file, raw_append_mode);
            std::optional<std::string> nested_name;
            if (sweep.nested_sweep) {
                nested_name = sweep.nested_sweep->source_name;
            }
            raw_writer.write_dc_sweep(sweep.source_name,
                                      nested_name,
                                      saved.node_names(),
                                      saved.branch_names(),
                                      sweep_result);
            raw_append_mode = true;
        }

        if (raw_binary_output_file) {
            output::RawBinaryWriter raw_binary_writer(*raw_binary_output_file, raw_binary_plots > 0);
            std::optional<std::string> nested_name;
            if (sweep.nested_sweep) {
                nested_name = sweep.nested_sweep->source_name;
            }
            raw_binary_writer.write_dc_sweep(sweep.source_name,
                                              nested_name,
                                              saved.node_names(),
                                              saved.branch_names(),
                                              sweep_result);
            if (!sweep_result.points.empty()) ++raw_binary_plots;
        }
        if (files.hdf5) files.hdf5->sweep(saved, sweep, sweep_result);
        if (control) control->complete(sweep_result.points.size());
        return true;
    };

    const auto run_op = [&](std::size_t position) {
        const auto result = result_of(order[position]);
        if (result.status != ConvergenceStatus::SUCCESS) {
            if (files.result && result.status == ConvergenceStatus::MAX_ITERATIONS) {
                const auto& op = std::get<solvers::RequestedAnalysis::OperatingPoint>(result.values);
                files.result->nonconvergence("op", circuit->netlist_nodes(op.stats.unsettled_rows, 3));
            }
            spdlog::error("DC analysis failed to converge");
            return false;
        }
        const auto& [solution, stats, point] = std::get<solvers::RequestedAnalysis::OperatingPoint>(result.values);

        // Print node voltages
        std::cout << "\n=== DC Operating Point ===\n";

        // Print ground node explicitly (always 0V)
        for (const auto& name : node_names) {
            if (name == NODE_GND_NAME) {
                std::cout << "V(0) = 0 V\n";
                break;
            }
        }

        // Print non-ground nodes from solution vector
        size_t solution_idx = 0;
        for (const auto& name : node_names) {
            if (name == NODE_GND_NAME) {
                continue; // Skip ground node
            }
            if (solution_idx < solution.size()) {
                if (!probe_nodes.contains(name)) {
                    std::cout << "V(" << name << ") = "
                              << solution[solution_idx] << " V\n";
                }
                solution_idx++;
            }
        }

        // Print branch currents if available
        size_t remaining = solution.size() - solution_idx;
        if (remaining > 0 && !branch_names.empty()) {
            for (size_t i = 0; i < remaining && i < branch_names.size(); ++i) {
                std::cout << "I(" << branch_names[i] << ") = "
                          << solution[solution_idx + i] << " A\n";
            }
        }

        print_operating_values(solvers::operating_point_tables(*circuit, solution));

        // The signals before the first operating point belong to each,
        // and the others to the one that they follow (commands_of)
        const auto& op_signals = config.output.print_op_signals;
        const auto is_op = [](const AnalysisRequest& request) { return request.kind == Kind::OP; };
        const auto next = std::find_if(order.begin() + static_cast<std::ptrdiff_t>(position) + 1, order.end(), is_op);
        const auto signals = solvers::plot_commands(op_signals, std::ranges::find_if(order, is_op)->index, order[position].index,
                                           next == order.end() ? op_signals.size() : next->index);

        print_operating_point_signals(signals, *circuit, config, point);
        const auto zero = [](const DCSweepPoint&) { return 0.0; };
        write_real_files(order[position], "OP", {"op", {}, {solvers::plot_title(Kind::OP), "", ""}}, std::vector{point}, zero, zero);

        const auto saved = saved_for(order[position]);
        if (raw_output_file) {
            output::RawWriter raw_writer(*raw_output_file, raw_append_mode);
            raw_writer.write_dc(saved.node_names(), saved.nodes(point.node_voltages), saved.branch_names(),
                                saved.branches(point.branch_currents, point.device_values));
            raw_append_mode = true;
        }

        if (raw_binary_output_file) {
            output::RawBinaryWriter raw_binary_writer(*raw_binary_output_file, raw_binary_plots > 0);
            raw_binary_writer.write_dc(saved.node_names(), saved.nodes(point.node_voltages), saved.branch_names(),
                                       saved.branches(point.branch_currents, point.device_values));
            ++raw_binary_plots;
        }
        if (files.hdf5) files.hdf5->operating_point(saved, point);
        if (control) control->complete(1);
        return true;
    };

    // The files of wrdata and write with results that have names of their own, and of
    // the plots of setplot new behind them
    const auto report_named_results = [&](const AnalysisRequest& request, const solvers::RequestedAnalysis& result) {
        if (request.data_files.empty()) return;
        const auto plots = solvers::named_results(*circuit, config, request, result);
        const auto titles = solvers::plot_titles(config, control_sweeps, request);
        for (const auto& file : request.data_files) {
            if (file.form == DataFileRequest::Form::TOUCHSTONE) {
                write_file_of_command(file, files, "wrs2p", [&](const DataFileRequest& own) {
                    using output::TouchstoneWriter;
                    if (!TouchstoneWriter::write(own.path, std::get<SParameterResult>(result.values), TouchstoneWriter::Format::RI)) {
                        throw output::OutputFileError("Failed to write " + own.path);
                    }
                });
                continue;
            }
            const auto& plot = plots.at(file.part);
            write_data_files({file}, request.waveforms, files, *circuit, saved_for(request), named_scale(plot, titles.at(file.part)),
                             [&](const std::string& signal) {
                const auto known = plot.find(signal);
                if (!known) throw std::runtime_error("it is no result of the analysis");
                return named_column(*known);
            });
        }
    };

    // Keep a single append order for all plots, including complex AC sweeps
    // and the two real plots of a noise analysis.
    const auto append_raw_plot = [&](const output::RawPlotKind& kind, const output::DataTable& table) {
        const auto add = [&](const std::string& path, bool ascii, bool append) {
            DataFileRequest to{.form = DataFileRequest::Form::RAW, .append = append, .ascii = ascii};
            output::write_raw_plot(path, to, "kirimaspice " + kind.name, kind, table);
        };
        if (raw_output_file) add(*raw_output_file, true, std::exchange(raw_append_mode, true));
        if (raw_binary_output_file) add(*raw_binary_output_file, false, raw_binary_plots++ > 0);
    };

    // The plots of such results in the files of --raw-out and --raw-binary-out
    const auto add_named_plots = [&](const AnalysisRequest& request, const solvers::RequestedAnalysis& result) {
        if (!raw_output_file && !raw_binary_output_file && !files.hdf5) return;
        const auto plots = solvers::named_results(*circuit, config, request, result);
        const auto titles = solvers::plot_titles(config, control_sweeps, request);
        for (std::size_t k = 0; k < plots.size(); ++k) {
            const auto scale = named_scale(plots[k], titles.at(k));
            output::DataTable table{scale.name, scale.values, {}};
            for (const auto& name : plots[k].names()) table.columns.push_back(named_column(*plots[k].find(name)));
            append_raw_plot(scale.raw, table);
            if (files.hdf5) files.hdf5->noise(scale.raw, table);
        }
    };

    const auto run_pz = [&](const AnalysisRequest& request) {
        const auto computed = result_of(request);
        const auto& result = std::get<PoleZeroResult>(computed.values);
        if (computed.status != ConvergenceStatus::SUCCESS) {
            std::cerr << "Pole-zero analysis failed: " << result.error_message << "\n";
            return false;
        }
        PoleZeroSolver::print_result(result);
        report_named_results(request, computed);
        return true;
    };

    // .TF <output> <source>: the small-signal DC gain from the source to
    // the output, and the input and output resistances, at the operating
    // point (TransferFunctionSolver), as ngspice-45.2 prints them
    const auto run_tf = [&](const AnalysisRequest& request) {
        const auto computed = result_of(request);
        if (computed.status != ConvergenceStatus::SUCCESS) {
            spdlog::error("Transfer function analysis failed");
            return false;
        }
        const auto& tf = std::get<TransferFunctionResult>(computed.values);
        const auto& asked = solvers::one_of(config.earlier_tf, config.tf, request.index);
        std::cout << "\n=== Transfer Function ===\n";
        std::cout << "Transfer function " << asked.output_signal << "/" << asked.input_source << " = "
                  << tf.transfer_gain << "\n";
        std::cout << "Input resistance at " << asked.input_source << " = " << tf.input_resistance
                  << " Ohm\n";
        std::cout << "Output resistance at " << asked.output_signal << " = " << tf.output_resistance
                  << " Ohm\n";
        report_named_results(request, computed);
        return true;
    };

    // .SENS <output> ...: the derivative of each output by each parameter the
    // devices expose and by each independent source's value, at the operating
    // point (SensitivityAnalyzer), one table per output with the largest
    // normalized sensitivity first. ngspice-45.2 prints nothing for .SENS in
    // batch mode and writes these derivatives to its raw file.
    const auto run_sens = [&](const AnalysisRequest& request) {
        const auto computed = result_of(request);
        const auto& sens = std::get<SensitivityAnalysisResult>(computed.values);
        if (computed.status != ConvergenceStatus::SUCCESS) {
            spdlog::error("Sensitivity analysis failed: {}", sens.error_message);
            return false;
        }
        for (std::size_t k = 0; k < request.count; ++k) {
            const auto& output = config.sensitivity.outputs[request.index + k];
            std::cout << "\n=== Sensitivity of " << output << " ===\n";
            bool first = true;
            for (const auto& row : sens.sensitivities) {
                if (row.output != output) {
                    continue;
                }
                if (first) {
                    std::cout << output << " = " << row.nominal_output << "\n";
                    std::cout << "Element\tParameter\tValue\tSensitivity\tNormalized\n";
                    first = false;
                }
                std::cout << row.device_name << "\t" << row.parameter_name << "\t"
                          << row.nominal_value << "\t" << row.sensitivity << "\t"
                          << row.normalized_sensitivity << "\n";
            }
        }
        print_skipped_sensitivities(sens.not_computed, sens.not_stepped);
        report_named_results(request, computed);
        return true;
    };

    const auto run_ac_sens = [&](const AnalysisRequest& request) {
        const auto computed = result_of(request);
        const auto& sens = std::get<solvers::ACSensitivityResult>(computed.values);
        if (computed.status != ConvergenceStatus::SUCCESS) {
            spdlog::error("AC sensitivity analysis failed: {}", sens.error_message);
            return false;
        }
        for (const auto& output : config.ac_sensitivity[request.index].outputs) {
            std::cout << "\n=== AC sensitivity of " << output << " ===\n"
                      << "Frequency (Hz)\tElement\tParameter\tValue\tdRe/dP\tdIm/dP\n";
            for (const auto& row : sens.rows) {
                if (row.output == output) {
                    std::cout << row.frequency << "\t" << row.device << "\t" << row.parameter << "\t"
                              << row.parameter_value << "\t" << row.derivative.real() << "\t"
                              << row.derivative.imag() << "\n";
                }
            }
        }
        print_skipped_sensitivities(sens.not_computed, sens.not_stepped);
        report_named_results(request, computed);
        return true;
    };

    const auto run_tran = [&](const AnalysisRequest& request, bool last) {
        using Request = ControlWaveformSweep<SimulationConfig::Transient>;
        const auto& requests = control_sweeps.tran;
        const auto index = request.index;
        // One of linearize has the commands behind it, and no line of the netlist
        const bool derived = request.derived;
        const auto signals = solvers::commands_of(requests, index, &Request::first_print, config.output.print_tran_signals, derived);
        const auto measures = solvers::commands_of(requests, index, &Request::first_measure, config.measures, derived);
        // One that a command of the .CONTROL block has read ran with the netlist
        const bool followed = control && !request.result;
        if (followed) {
            std::optional<output::RawBinaryWriter> file;
            if (raw_binary_output_file) file.emplace(*raw_binary_output_file, raw_binary_plots > 0);
            control->begin_transient(requests[index].sweep, next_plot(Kind::TRAN), std::move(file), saved_for(request));
        }
        auto computed = result_of(request);
        if (computed.status != ConvergenceStatus::SUCCESS) {
            if (files.result && computed.status == ConvergenceStatus::MAX_ITERATIONS) {
                const auto& tran = std::get<solvers::TransientResult>(computed.values);
                files.result->nonconvergence("tran", circuit->netlist_nodes(tran.stats.unsettled_rows, 3), tran.failed_step);
            }
            spdlog::error("Transient analysis failed");
            return false;
        }
        auto& result = std::get<solvers::TransientResult>(computed.values);
        result.fourier_failed = !derived && !solvers::run_fourier_analyses(*circuit, config, result);

        print_transient_table(derived ? "Transient Analysis Results (linearized)" : "Transient Analysis Results",
                              signals, *circuit, config, result, request.waveforms);

        report_measures(SimMode::TRANSIENT, "Measurements for Transient Analysis",
                        measure::transient_measures(measures, *circuit, result, measure_names, request.waveforms));

        const auto time = [](const auto& point) { return point.time; };
        const std::string title = solvers::plot_title(Kind::TRAN, derived);
        write_real_files(request, "TRAN", {"time", {}, {title, "time", "time"}}, result.timepoints, time, time);
        if (derived) return true;

        // A failed .FOUR ends the sweep after this transient's outputs.
        const bool final_plot = last || result.fourier_failed;
        // WAV uses the complete result. The other formats share one selection.
        const auto saved = saved_for(request);
        std::optional<solvers::TransientResult> filtered;
        if ((raw_output_file || raw_binary_output_file || files.hdf5) && !saved.keeps_all()) {
            filtered.emplace(final_plot && wav_output_file ? saved.apply(result) : saved.apply(std::move(result)));
        }
        const auto& file_result = filtered ? *filtered : result;

        if (raw_output_file) {
            output::RawWriter raw_writer(*raw_output_file, raw_append_mode);
            raw_writer.write_transient(saved.node_names(), saved.branch_names(), file_result);
            raw_append_mode = true;
        }

        if (raw_binary_output_file) {
            if (!followed) {  // Its plot has grown in the file
                output::RawBinaryWriter raw_binary_writer(*raw_binary_output_file, raw_binary_plots > 0);
                raw_binary_writer.write_transient(saved.node_names(), saved.branch_names(), file_result);
            }
            ++raw_binary_plots;
        }

        if (files.hdf5) files.hdf5->transient(saved, file_result);
        if (final_plot && wav_output_file) {
            output::WavWriter wav_writer(*wav_output_file, wav_sample_rate, wav_bits_per_sample);
            // Every node of the netlist, also with .SAVE
            const output::SavedSignals channels({}, node_names, branch_names, probe_nodes);
            if (probe_nodes.empty()) {
                wav_writer.write_transient(node_names, result);
            } else {
                wav_writer.write_transient(channels.node_names(), channels.apply(result));
            }
        }
        if (control) control->complete(file_result.timepoints.size());
        return !file_result.fourier_failed;
    };

    const auto run_ac = [&](const AnalysisRequest& request, bool last) {
        using Request = ControlWaveformSweep<SimulationConfig::AC>;
        const auto& requests = control_sweeps.ac;
        const auto index = request.index;
        const auto signals = solvers::commands_of(requests, index, &Request::first_print, config.output.print_ac_signals);
        const auto measures = solvers::commands_of(requests, index, &Request::first_measure, config.measures);
        const auto computed = result_of(request);
        if (computed.status != ConvergenceStatus::SUCCESS) {
            spdlog::error("AC analysis failed");
            return false;
        }
        const auto& result = std::get<solvers::ACResult>(computed.values);
        print_ac_table(signals, *circuit, config, result, request.waveforms);
        report_measures(SimMode::AC, "Measurements for AC Analysis",
                        measure::ac_measures(measures, *circuit, result, measure_names, request.waveforms));
        FileScale frequencies{"frequency", {}, {solvers::plot_title(Kind::AC), "frequency", "frequency", true}};
        for (const auto& point : result.frequency_points) frequencies.values.push_back(point.frequency);
        const auto saved = saved_for(request);
        const auto column_of = [&](const std::string& signal) {
            return small_signal_column(
                solvers::read_analysis_signal("AC", signal, *circuit, config, &result.operating_point, request.waveforms),
                result.frequency_points.size(), [&](std::size_t k) -> const auto& { return result.frequency_points[k].solution; });
        };
        write_data_files(request.data_files, request.waveforms, files, *circuit, saved, frequencies, column_of);
        if (raw_output_file || raw_binary_output_file) {
            output::DataTable table{frequencies.name, std::move(frequencies.values), {}};
            for (const auto& signal : kept_signals({"all"}, saved, true)) {
                table.columns.push_back(column_of(signal));
            }
            append_raw_plot(frequencies.raw, table);
        }
        if (last) {
            spdlog::info("Writing AC results to CSV: {}", files.ac_csv);
            if (files.hdf5) files.hdf5->check_other_path(files.ac_csv);
            output::ACCSVWriter writer(files.ac_csv, *circuit);
            writer.write(result, circuit->title());
            spdlog::info("AC CSV file written successfully");
        }
        if (control && !request.derived) control->complete(result.frequency_points.size());
        return true;
    };

    // .DISTO <sweep> [<f2overf1>]: the products of the tones of DISTOF1 and
    // DISTOF2 (DistortionSolver)
    const auto run_disto = [&](const AnalysisRequest& request, bool last) {
        using Request = ControlWaveformSweep<SimulationConfig::Distortion>;
        const auto signals = solvers::commands_of(control_sweeps.disto, request.index, &Request::first_print,
                                                  config.output.print_disto_signals);
        const auto computed = result_of(request);
        const auto& result = std::get<solvers::DistortionResult>(computed.values);
        if (computed.status != ConvergenceStatus::SUCCESS) {
            spdlog::error("Distortion analysis failed: {}", result.error_message);
            return false;
        }
        print_distortion_tables(signals, *circuit, config, result);
        const auto titles = solvers::plot_titles(config, control_sweeps, request);
        for (const auto& file : request.data_files) {
            const auto& phasors = result.products.at(file.part).phasors;
            const FileScale scale{"frequency", result.frequencies, {titles.at(file.part), "frequency", "frequency", true}};
            write_data_files({file}, request.waveforms, files, *circuit, saved_for(request), scale, [&](const std::string& signal) {
                return small_signal_column(solvers::read_analysis_signal("DISTO", signal, *circuit, config, nullptr, request.waveforms),
                                           phasors.size(), [&](std::size_t k) -> const auto& { return phasors[k]; });
            });
        }
        if (last) {
            if (files.hdf5) files.hdf5->check_other_path(files.disto_csv);
            output::write_distortion_csv(files.disto_csv, *circuit, result);
        }
        return true;
    };

    // .SP <sweep>: the S-parameters between the ports, in a Touchstone file
    const auto run_sp = [&](const AnalysisRequest& request, bool last) {
        const auto computed = result_of(request);
        if (computed.status != ConvergenceStatus::SUCCESS) {
            spdlog::error("S-parameter analysis failed");
            return false;
        }
        report_named_results(request, computed);
        if (!last) return true;
        using output::TouchstoneWriter;
        const auto& sparam = std::get<SParameterResult>(computed.values);
        const std::string path =
            files.touchstone + TouchstoneWriter::get_extension(static_cast<std::uint32_t>(sparam.ports.size()));
        if (files.hdf5) files.hdf5->check_other_path(path);
        if (!TouchstoneWriter::write(path, sparam, TouchstoneWriter::Format::RI)) {
            throw output::OutputFileError("Failed to write " + path);
        }
        return true;
    };

    // .NOISE V(<out>[,<ref>]) <source> <sweep>: the output noise and the
    // input-referred noise at each frequency (NoiseSolver), then their
    // totals over the sweep (solvers::integrated_noise), as ngspice-45.2
    // gives onoise_spectrum, inoise_spectrum, onoise_total and inoise_total
    const auto run_noise = [&](const AnalysisRequest& request) {
        const auto computed = result_of(request);
        if (computed.status != ConvergenceStatus::SUCCESS) {
            spdlog::error("Noise analysis failed");
            return false;
        }
        const auto& noise = std::get<solvers::NoiseResult>(computed.values);
        const auto source = circuit->get_device(solvers::one_of(config.earlier_noise, config.noise, request.index).input_source);
        const std::string input_unit =
            std::dynamic_pointer_cast<devices::VoltageSource>(source) ? "V" : "A";
        std::cout << "\n=== Noise Analysis ===\n";
        std::cout << "Frequency (Hz)\tonoise (V/sqrt(Hz))\tinoise (" << input_unit << "/sqrt(Hz))\n";
        for (std::size_t k = 0; k < noise.frequency_points.size(); ++k) {
            std::cout << noise.frequency_points[k] << "\t" << noise.output_noise[k] << "\t"
                      << noise.input_referred_noise[k] << "\n";
        }
        std::cout << "onoise_total = " << noise.totals.output << " V\n";
        std::cout << "inoise_total = " << noise.totals.input_referred << " "
                  << input_unit << "\n";
        report_named_results(request, computed);
        add_named_plots(request, computed);
        return true;
    };

    // The files of a spectrum of fft or of a plot of load, which the command has given
    const auto write_given = [&](const AnalysisRequest& request) {
        report_named_results(request, *request.result);
        return true;
    };

    for (std::size_t k = 0; k < order.size(); ++k) {
        const auto& request = order[k];
        edits.select(request);
        // The files that hold one plot take the last of a kind
        const bool last = !others.after.contains(request.kind) &&
                          std::none_of(order.begin() + static_cast<std::ptrdiff_t>(k) + 1, order.end(),
                                       [&](const auto& later) { return later.kind == request.kind && !later.derived; });
        const bool own = !request.derived && request.kind != Kind::SPECTRUM && request.kind != Kind::LOADED;
        // A transient that it follows begins with more to say
        if (control && own && (request.kind != Kind::TRAN || request.result)) control->begin(request.kind, next_plot(request.kind));
        const bool success = [&] {
            switch (request.kind) {
                case Kind::DC: return run_dc(request);
                case Kind::OP: return run_op(k);
                case Kind::PZ: return run_pz(request);
                case Kind::TF: return run_tf(request);
                case Kind::SENS: return run_sens(request);
                case Kind::AC_SENS: return run_ac_sens(request);
                case Kind::TRAN: return run_tran(request, last);
                case Kind::AC: return run_ac(request, last);
                case Kind::SP: return run_sp(request, last);
                case Kind::DISTO: return run_disto(request, last);
                case Kind::NOISE: return run_noise(request);
                case Kind::SPECTRUM:
                case Kind::LOADED: return write_given(request);
            }
            return false;
        }();
        if (!success) return kExitAnalysisFailed;
        if (control && own && request.kind != Kind::OP && request.kind != Kind::DC &&
            request.kind != Kind::TRAN && request.kind != Kind::AC) control->complete();
        if (!request.measures.empty()) {
            const auto title = "Measurements for " + solvers::plot_title(request.kind);
            const auto results = measure::command_measures(request.measures, measure_names, request.waveforms);
            print_measures(title.c_str(), results);
            if (files.result) files.result->measured(name_of_analysis(request.kind), results);
        }
        std::cout << request.text;
    }

    const auto combined = measure::combined_measures(config.measures, measured, measure_names);
    print_measures("Measurements of Several Analyses", combined);
    if (files.result) files.result->measured("param", combined);
    edits.restore_final();
    return 0;
}

// .MC: run the netlist again and again with new random numbers, after its
// nominal run, and print the statistics of its results
static int run_monte_carlo(const analysis::NetlistRunRequest& request, const MonteCarloConfig& config,
                           const std::string& csv) {
    spdlog::info("Running the Monte Carlo analysis: {} runs", config.num_runs);
    const auto table = [&] {
        const util::QuietLog quiet(spdlog::level::off);
        return analysis::run_monte_carlo(request, config);
    }();

    std::size_t failed = 0;
    for (std::size_t run = 0; run < table.errors.size(); ++run) {
        if (table.errors[run].empty()) continue;
        ++failed;
        spdlog::warn("Monte Carlo run {}: {}", run + 1, table.errors[run]);
    }
    if (failed == table.errors.size()) {
        spdlog::error("Monte Carlo analysis failed: no run succeeded");
        return kExitAnalysisFailed;
    }
    if (table.names.empty()) {
        spdlog::warn(".MC has no result to give statistics of: the analyses it names need a .OP or a .MEASURE");
        return 0;
    }
    if (!table.drew_random_numbers) {
        spdlog::warn(".MC: the netlist calls no random function (gauss, agauss, unif, aunif, limit), "
                     "so that every run is the same");
    }
    std::cout << "\n=== Monte Carlo Analysis ===\n"
              << "Runs: " << table.errors.size() << ", failed: " << failed << ", seed: " << table.seed << "\n"
              << "Quantity\tRuns\tMean\tStd dev\tMin\t5 %\tMedian\t95 %\tMax\n";
    for (std::size_t k = 0; k < table.names.size(); ++k) {
        const auto& s = table.stats[k];
        std::cout << table.names[k] << "\t" << table.counts[k];
        if (table.counts[k] > 0) {
            for (const Real value : {s.mean, s.std_dev, s.min, s.percentile_5, s.median, s.percentile_95, s.max}) {
                std::cout << "\t" << value;
            }
        }
        std::cout << "\n";
    }
    spdlog::info("Writing the values of the runs to CSV: {}", csv);
    output::write_monte_carlo_csv(csv, table);
    return 0;
}

// .WCASE: the output with every combination of the limits of the parameters
static int run_worst_case(const analysis::NetlistRunRequest& request, const WorstCaseConfig& config) {
    spdlog::info("Running the worst-case analysis of {}", config.output_variable);
    if (config.variations.empty()) {
        spdlog::warn(".WCASE varies no parameter: it has no VAR=<parameter>:<deviation>%");
    }
    WorstCaseResult result;
    try {
        const util::QuietLog quiet(spdlog::level::off);
        result = analysis::WCaseAnalyzer(request, config).analyze();
    } catch (const std::invalid_argument& e) {
        spdlog::error(".WCASE: {}", e.what());
        return kExitInputError;
    }
    std::size_t failed = 0;
    for (const auto& c : result.all_cases) {
        if (c.success) continue;
        ++failed;
        spdlog::warn(".WCASE, case {}: {}", c.case_name, c.error);
    }
    if (!result.success) {
        spdlog::error("Worst-case analysis failed: no case gave {}", config.output_variable);
        return kExitAnalysisFailed;
    }
    const bool maximum = config.objective == WorstCaseConfig::Objective::MAXIMIZE;
    std::cout << "\n=== Worst-Case Analysis ===\n"
              << "Cases: " << result.all_cases.size() << ", failed: " << failed << ", worst: the "
              << (maximum ? "maximum" : "minimum") << "\n"
              << "Case\t" << config.output_variable;
    for (const auto& variation : config.variations) std::cout << "\t" << variation.parameter_name;
    auto print = [&](const char* name, Real value, const std::map<std::string, Real>& parameters) {
        std::cout << "\n" << name << "\t" << value;
        for (const auto& variation : config.variations) std::cout << "\t" << parameters.at(variation.parameter_name);
    };
    print("Nominal", result.nominal_value, result.all_cases.front().parameter_values);
    print("Worst", result.worst_value, result.worst_parameter_values);
    print("Best", result.best_value, result.best_parameter_values);
    std::cout << "\n";
    return 0;
}

// .OPTIMIZE: the parameters that give the best objective within the bounds
static int run_optimization(const analysis::NetlistRunRequest& request, const OptimizerConfig& config) {
    spdlog::info("Running the optimization of {}", config.objective_measure);
    OptimizerResult result;
    try {
        const util::QuietLog quiet(spdlog::level::off);
        result = analysis::CircuitOptimizer(request, config).optimize();
    } catch (const std::invalid_argument& e) {
        spdlog::error(".OPTIMIZE: {}", e.what());
        return kExitInputError;
    }
    std::cout << "\n=== Optimization ===\n"
              << (config.objective == OptimizerConfig::Objective::MAXIMIZE   ? "Maximized: "
                  : config.objective == OptimizerConfig::Objective::MINIMIZE ? "Minimized: "
                                                                             : fmt::format("Set to {:g}: ", config.target))
              << config.objective_measure
              << ", evaluations: " << result.num_evaluations << ", " << result.message << "\n"
              << "Quantity\tValue\tLower bound\tUpper bound\n"
              << config.objective_measure << "\t" << result.objective_value << "\n";
    auto print = [](const std::string& name, Real value, Real lower, Real upper) {
        std::cout << name << "\t" << value << "\t";
        if (std::isfinite(lower)) std::cout << lower;
        std::cout << "\t";
        if (std::isfinite(upper)) std::cout << upper;
        std::cout << "\n";
    };
    for (const auto& p : config.parameters) {
        print(p.parameter_name, result.optimal_parameters.at(p.parameter_name), p.lower_bound, p.upper_bound);
    }
    for (std::size_t k = 0; k < result.constraint_values.size(); ++k) {
        const auto& c = config.constraints[k];
        print(c.measure_name, result.constraint_values[k], c.lower_bound, c.upper_bound);
    }
    if (!result.success) {
        spdlog::error("Optimization failed: {}", result.message);
        return kExitAnalysisFailed;
    }
    return 0;
}

// The program's own messages go to standard error as "kirimaspice: <level>:
// <text>", and only results to standard output (kirimasim docs/spec/CLI.md,
// sections 3 and 4); standard output is flushed first, so that the two
// keep their order where both go to one terminal
class StderrAfterStdout final : public spdlog::sinks::base_sink<std::mutex> {
protected:
    void sink_it_(const spdlog::details::log_msg& msg) override {
        std::cout.flush();
        spdlog::memory_buf_t formatted;
        formatter_->format(msg, formatted);
        std::cerr.write(formatted.data(), static_cast<std::streamsize>(formatted.size()));
    }
    void flush_() override { std::cerr.flush(); }
};

// The warnings and errors of standard error, for --result
class MessagesOfResult final : public spdlog::sinks::base_sink<std::mutex> {
public:
    explicit MessagesOfResult(std::shared_ptr<output::RunResult> result) : result_(std::move(result)) {
        set_level(spdlog::level::warn);
    }

protected:
    void sink_it_(const spdlog::details::log_msg& msg) override {
        result_->message(msg.level == spdlog::level::warn ? "warning" : "error", {msg.payload.begin(), msg.payload.end()});
    }
    void flush_() override {}

private:
    std::shared_ptr<output::RunResult> result_;
};

static bool is_help_argument(const std::string& arg) {
    return arg == "-h" || arg == "--help";
}

static std::uint32_t read_positive_integer_option(const std::string& value,
                                                 const std::string& option) {
    std::uint32_t parsed = 0;
    const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), parsed);
    if (error != std::errc{} || end != value.data() + value.size() || parsed == 0) {
        throw std::invalid_argument(option + " requires a positive 32-bit integer");
    }
    return parsed;
}

static void print_usage(std::ostream& os, const char* program) {
    os << "\nUsage: " << program << " [options] <netlist.cir>\n"
       << "       " << program << " inspect --format=json [--stdin] [--log-level <level>] <netlist.cir>\n\n"
       << "inspect writes the circuit as JSON without running it (docs/INSPECT.md).\n"
       << "With --stdin, supply the netlist text on standard input and still give its\n"
       << "path for source locations and relative includes.\n"
       << "\n"
       << "Options:\n"
       << "  -h, --help                  Show this help and exit\n"
       << "  --version                   Show the version and exit\n"
       << "  --log-level <level>         Write error, warning, info or debug messages to\n"
       << "                              stderr (default info, warning for inspect)\n"
       << "\n"
       << "Run options:\n"
       << "  --control stdio             Read JSON requests on stdin and write replies\n"
       << "                              and events on stdout (Linux and macOS).\n"
       << "                              See docs/RUN_CONTROL.md for pauses and opt-in\n"
       << "                              retries of failed transient steps (retryStep/1)\n"
       << "  --set NAME=VALUE            Override a transient setting, a constant source\n"
       << "                              or a resistor for this run (repeatable)\n"
       << "  --probe SIGNAL              Add a .PROBE signal such as 'i(R1)', 'v(out)'\n"
       << "                              or '@m1[gm]' (repeatable)\n"
       << "  --result <file>             Write a JSON summary with exit code, inputs,\n"
       << "                              measures and diagnostics (docs/RUN_RESULT.md)\n"
       << "  -o <path>                   Use the path stem for CSV and Touchstone names\n"
       << "                              (does not write a waveform to this path)\n"
       << "  --raw-out <file>            Write SPICE3 ASCII raw for OP, DC, TRAN, PSS and NOISE\n"
       << "  --raw-binary-out <file>     Write the same plots in SPICE3 binary raw\n"
       << "  --osdi <absolute-path>     Open a trusted native OSDI library for N elements\n"
       << "  --hdf5-out <file>           Save OP, DC, TRAN and NOISE in a new HDF5 file\n"
       << "                              (requires KIRIMASPICE_WITH_HDF5=ON)\n"
       << "  --wav-out <file>            Write transient waveforms as WAV audio\n"
       << "  --wav-sample-rate <Hz>      Set the sample rate (default 44100)\n"
       << "  --wav-bits <N>              Set the bit depth to 8, 16, 24 or 32 (default 16)\n"
       << "\n"
       << "Long options with values accept --name value and --name=value.\n"
       << "Use a space after -o. See docs/REFERENCE_MANUAL.md for output formats.\n";
}

static void set_log_level(const std::string& name) {
    static const std::map<std::string, spdlog::level::level_enum> kLevels = {
        {"error", spdlog::level::err}, {"warning", spdlog::level::warn},
        {"info", spdlog::level::info}, {"debug", spdlog::level::debug}};
    const auto level = kLevels.find(name);
    if (level == kLevels.end()) {
        throw std::invalid_argument("--log-level must be error, warning, info or debug");
    }
    spdlog::set_level(level->second);
}

// kirimaspice inspect --format=json [--stdin] [--log-level <level>] <netlist.cir>
static int run_inspect(int argc, char* argv[]) {
    spdlog::set_level(spdlog::level::warn);
    std::string netlist, format;
    bool from_stdin = false;
    try {
        for (int i = 2; i < argc; ++i) {
            const std::string arg = argv[i];
            if (!arg.starts_with('-')) {
                if (!netlist.empty()) throw std::invalid_argument("more than one netlist: " + netlist + " and " + arg);
                netlist = arg;
                continue;
            }
            if (arg == "--stdin") {
                from_stdin = true;
                continue;
            }
            const auto eq = arg.find('=');
            const std::string name = arg.substr(0, eq);
            if (name != "--format" && name != "--log-level") {
                throw std::invalid_argument("inspect has no option " + arg + " (see --help)");
            }
            if (eq == std::string::npos && i + 1 >= argc) throw std::invalid_argument(name + " requires a value");
            const std::string value = eq == std::string::npos ? argv[++i] : arg.substr(eq + 1);
            if (name == "--log-level") {
                set_log_level(value);
            } else {
                format = value;
            }
        }
        if (format != "json") throw std::invalid_argument("inspect needs --format=json");
        if (netlist.empty()) throw std::invalid_argument("no netlist given");
    } catch (const std::invalid_argument& e) {
        spdlog::error("Invalid command-line option: {}", e.what());
        return kExitInputError;
    }
    try {
        const auto inspection = parser::inspect_netlist(netlist, from_stdin ? &std::cin : nullptr);
        if (inspection.error) spdlog::error("Error: {}", *inspection.error);
        std::cout << inspection.json << "\n";
        if (!std::cout.flush()) {
            spdlog::error("Error: Failed to write the results to standard output");
            return kExitInputError;
        }
        return inspection.error ? kExitInputError : 0;
    } catch (const std::exception& e) {
        spdlog::error("Internal error: {}", e.what());
        return kExitInternalError;
    }
}

// Runs a netlist with the files of `asked`, which has none for AC and .DISTO
// yet: their names follow from the others. Returns the exit code.
static int run_netlist(const OutputFiles& asked, const std::shared_ptr<const parser::GivenValues>& given,
                       analysis::RunControl* control, const std::optional<std::string>& osdi = {}) {
    const auto& netlist_file = asked.netlist;
    const auto& output_base = asked.output_base;
    const auto& raw_output_file = asked.raw;
    const auto& raw_binary_output_file = asked.raw_binary;
    const auto& wav_output_file = asked.wav;
    bool raw_append_mode = false;
    std::size_t raw_binary_plots = 0;

    // Whether the analyses have started: an exception before is an error of
    // the input (2), one while an analysis runs an internal error (3)
    bool analysing = false;
    try {
        // Parse netlist (returns circuit + simulation config)
        parser::NetlistParser parser;
        if (osdi) parser.open_trusted_osdi(*osdi);
        parser.set_given_values(given);
        if (asked.result || control) parser.on_file_read([&](const std::string& path, const std::string& sha256) {
            if (asked.result) asked.result->read(path, sha256);
            if (control) control->read(path, sha256);
        });
        auto parse_result = parser.parse_file(netlist_file);

        // .STEP param <name> ...: every analysis runs once for each value of
        // the parameter, the netlist read again with that value given, as
        // the library's parameter sweep reads it (parse_file's
        // initial_params); each step's results follow a line
        // "=== Step <name> = <value> ===", its plots are added to the raw
        // files, and its WAV and CSV files carry _<name>_<value> in
        // their names. Of several .STEP lines, the first is run.
        std::vector<std::optional<Real>> step_values{std::nullopt};
        std::string step_name;
        const auto step_configs = parse_result.config.step_configs;
        if (!step_configs.empty()) {
            step_name = step_configs.front().param_name;
            const auto points = step_configs.front().generate_points();
            step_values.assign(points.begin(), points.end());
            for (std::size_t k = 1; k < step_configs.size(); ++k) {
                spdlog::warn(".STEP param {}: only the first .STEP line is run", step_configs[k].param_name);
            }
            if (step_values.empty()) {
                spdlog::error(".STEP param {} has no values", step_name);
                return kExitInputError;
            }
        }
        bool first_step = true;
        const auto begun_files = std::make_shared<std::map<std::filesystem::path, std::size_t>>();
        for (const auto& step_value : step_values) {
            std::string step_suffix;
            if (step_value) {
                const std::string value = sweep_label(*step_value);
                step_suffix = "_" + step_name + "_" + value;
                std::cout << "\n=== Step " << step_name << " = " << value << " ===\n";
                spdlog::info("Running the analyses for {} = {}", step_name, value);
                analysing = false;
                parse_result = parser.parse_file(netlist_file, {{step_name, *step_value}});
            }
            // What the commands print and echo write before the first analysis;
            // their files are those of each temperature, as behind an analysis
            std::cout << parse_result.config.control_sweeps.first_text;
            const auto first_files = std::move(parse_result.config.control_sweeps.first_files);
            // Each command `reset` of a .CONTROL block has read the netlist again:
            // the analyses run by reading, without those that nothing asks for one
            auto readings = std::move(parse_result.config.control_sweeps.before_reset);
            readings.push_back({std::move(parse_result.circuit),
                                std::make_shared<SimulationConfig>(std::move(parse_result.config))});
            const auto asks = [](const NetlistReading& reading) { return !reading.config->control_sweeps.order.empty(); };
            if (std::ranges::any_of(readings, asks)) {
                std::erase_if(readings, std::not_fn(asks));
            } else {
                readings.erase(readings.begin(), readings.end() - 1);
            }
            std::vector<OtherReadings> others(readings.size());
            for (std::size_t k = readings.size() - 1; k > 0; --k) {
                others[k - 1].after = others[k].after;
                for (const auto& request : readings[k].config->control_sweeps.order) {
                    others[k - 1].after.insert(request.kind);
                }
            }
            // A measure has nothing to measure without its analysis
            const auto any_reading = [&](bool SimulationConfig::*asks) {
                return std::ranges::any_of(readings, [&](const auto& reading) { return (*reading.config).*asks; });
            };
            for (const auto& m : readings.back().config->measures) {
                if (m.combined) continue;  // fails by the name of what it lacks
                const bool transient = m.analysis_type == SimMode::TRANSIENT;
                const bool dc = m.analysis_type == SimMode::DC;
                const bool runs = any_reading(transient ? &SimulationConfig::tran_requested
                                              : dc ? &SimulationConfig::dc_sweep_enabled : &SimulationConfig::ac_requested);
                if (first_step && !runs) {
                    spdlog::warn(".MEASURE {} {} is not evaluated: the netlist has no {} analysis",
                                 transient ? "TRAN" : dc ? "DC" : "AC", m.name,
                                 transient ? "transient" : dc ? "DC sweep" : "AC");
                }
            }

            for (std::size_t reading = 0; reading < readings.size(); ++reading) {
                analysing = false;
                // Its memory is free when its analyses have run
                const auto [circuit, own_config] = std::exchange(readings[reading], {});
                auto& config = *own_config;
                // Keep the plot list outside the numerical configuration copied
                // for each temperature and solver.
                const auto control_sweeps = std::move(config.control_sweeps);

                // If .TEMP is specified, use the first temperature as the base temperature
                bool has_temp_sweep = config.temp_sweep.enabled && !config.temp_sweep.temperatures.empty();
                if (has_temp_sweep) {
                    config.temperature = config.temp_sweep.temperatures.front();
                }

                // Set simulation config for model parameter access during subcircuit expansion
                circuit->set_simulation_config(&config);

                // Expand subcircuits if any
                circuit->expand_all_subcircuits();
                if (!circuit->bridge_names().empty()) {
                    spdlog::error("{} requires a mixed-signal session", circuit->bridge_names().front());
                    return kExitInputError;
                }

                spdlog::info("Circuit: {}", circuit->title());
                spdlog::info("Nodes: {}", circuit->num_nodes());
                spdlog::info("Devices: {}", circuit->num_devices());

                // These repeat the analyses of the netlist's lines, not the
                // commands of a .CONTROL block with their alterations
                const bool monte_carlo = config.directives_read.count(".MC") || config.directives_read.count(".MONTECARLO");
                for (const auto& [directive, asked] : {std::pair{".MC", monte_carlo}, {".WCASE", config.wcase.enabled},
                                                       {".OPTIMIZE", config.optimizer.enabled}}) {
                    if (first_step && asked && config.control_block) {
                        spdlog::warn("{} is not run: the netlist has a .CONTROL block", directive);
                    }
                }
                if (first_step && !config.control_block && (monte_carlo || config.wcase.enabled || config.optimizer.enabled)) {
                    for (const auto& [directive, lines] : {std::pair{".DC", control_sweeps.dc.size()},
                                                           {".TRAN", control_sweeps.tran.size()},
                                                           {".AC", control_sweeps.ac.size()}}) {
                        if (lines > 1) spdlog::warn(".MC, .WCASE and .OPTIMIZE repeat only the last {} line", directive);
                    }
                }
                // .TEMP with one value is .OPTIONS TEMP (as in ngspice-47, which takes
                // one value only); with several, every analysis runs at each of them,
                // and the WAV and CSV files of a run carry its temperature in
                // their names (out_27C.wav, out_ac_27C.csv)
                std::vector<std::optional<Real>> run_temperatures;
                if (has_temp_sweep) {
                    run_temperatures.assign(config.temp_sweep.temperatures.begin(),
                                            config.temp_sweep.temperatures.end());
                } else {
                    run_temperatures.push_back(std::nullopt);
                }
                const bool several_temperatures = run_temperatures.size() > 1;
                analysing = true;
                first_step = false;
                for (const auto& temperature : run_temperatures) {
                    SimulationConfig run_config = config;
                    std::string suffix = step_suffix;
                    if (temperature) {
                        run_config.temperature = *temperature;
                        run_config.temperature_explicitly_set = true;
                        run_config.temp_sweep.enabled = false;
                    }
                    if (several_temperatures) {
                        const std::string celsius = sweep_label(*temperature, 273.15);
                        suffix += "_" + celsius + "C";
                        spdlog::info("Running the analyses at {} °C", celsius);
                        std::cout << "\n=== Temperature " << celsius << " °C ===\n";
                    }
                    if (asked.result || control) {
                        const auto step = step_value ? std::optional(std::pair(step_name, *step_value)) : std::nullopt;
                        const auto temp = several_temperatures ? std::optional(std::stod(sweep_label(*temperature, 273.15))) : std::nullopt;
                        if (asked.result) asked.result->at(step, temp);
                        if (control) control->at(step, temp);
                    }
                    // The AC CSV is <base>_ac.csv, <base> being the -o path or the
                    // netlist path without the extension of its last component
                    // and the Touchstone file <base>.s2p for two ports;
                    // that of .DISTO is <base>_disto.csv
                    const std::string base = path_stem(output_base ? *output_base : netlist_file);
                    const std::string ac_csv = *with_suffix(base + "_ac.csv", suffix);
                    if (osdi && config.ac_requested) {
                        std::error_code error;
                        if (std::filesystem::equivalent(*osdi, ac_csv, error)) {
                            throw std::invalid_argument("AC output would overwrite the --osdi library");
                        }
                    }
                    const std::string disto_csv = *with_suffix(base + "_disto.csv", suffix);
                    const OutputFiles files{netlist_file, std::nullopt, ac_csv, disto_csv, base + suffix, suffix,
                                            raw_output_file, raw_binary_output_file, with_suffix(wav_output_file, suffix),
                                            asked.wav_sample_rate, asked.wav_bits_per_sample, begun_files, asked.result, asked.hdf5};
                    if (files.hdf5 && files.wav) files.hdf5->check_other_path(*files.wav);
                    if (reading == 0) write_text_files(first_files, files);
                    // Values that read TEMPER belong to the first temperature
                    NetlistReading again;
                    if (temperature && *temperature != config.temperature && config.read_at_temperature) {
                        again = config.read_at_temperature(*temperature);
                        run_config = *again.config;
                    }
                    if (files.hdf5) {
                        const auto step = step_value ? std::optional(std::pair(step_name, *step_value)) : std::nullopt;
                        files.hdf5->begin_run(std::stod(sweep_label(run_config.temperature, 273.15)), step);
                    }
                    const int code = run_analyses(again.circuit ? *again.circuit : *circuit, run_config,
                                                  again.config ? again.config->control_sweeps : control_sweeps,
                                                  others[reading], files, raw_append_mode, raw_binary_plots, control);
                    if (code != 0) {
                        return code;
                    }
                    if (config.control_block) continue;
                    analysis::NetlistRunRequest request{.file = netlist_file, .given = given, .temperature = temperature};
                    if (step_value) request.parameters[step_name] = *step_value;
                    int failure = 0;
                    if (monte_carlo) {
                        const auto csv = *with_suffix(base + "_mc.csv", suffix);
                        if (files.hdf5) files.hdf5->check_other_path(csv);
                        failure = run_monte_carlo(request, config.monte_carlo, csv);
                    }
                    for (const auto& line : config.earlier_wcase) {
                        if (failure == 0) failure = run_worst_case(request, line);
                    }
                    if (failure == 0 && config.wcase.enabled) failure = run_worst_case(request, config.wcase);
                    for (const auto& line : config.earlier_optimizer) {
                        if (failure == 0) failure = run_optimization(request, line);
                    }
                    if (failure == 0 && config.optimizer.enabled) failure = run_optimization(request, config.optimizer);
                    if (failure != 0) return failure;
                }
            }
        }
        // The results on standard output are a file too when it is
        // redirected: a write that failed (a full disk) is no success
        if (!std::cout.flush()) {
            throw output::OutputFileError("Failed to write the results to standard output");
        }
        return 0;

    } catch (const parser::ParseError& e) {
        const std::string place = e.place();
        spdlog::error("Parse error{}: {}", place.empty() ? place : " at " + place, e.what());
        return kExitInputError;
    } catch (const output::OutputFileError& e) {
        spdlog::error("Error: {}", e.what());
        return kExitInputError;
#ifdef KIRIMASPICE_WITH_OSDI
    } catch (const devices::ModelRequestedStop& e) {
        spdlog::info("OSDI: {}", e.what());
        return 0;
#endif
    } catch (const devices::DeviceEvaluationError& e) {
        spdlog::error("Error: {}", e.what());
        return kExitAnalysisFailed;
    } catch (const solvers::RunStopped&) {
        throw;  // for run_controlled
    } catch (const std::exception& e) {
        if (analysing) {
            spdlog::error("Internal error: {}", e.what());
            return kExitInternalError;
        }
        spdlog::error("Error: {}", e.what());
        return kExitInputError;
    } catch (...) {
        spdlog::error("Internal error: an exception of an unknown type");
        return kExitInternalError;
    }
}

// The same for another program that follows and controls the run. Standard
// output has the lines for it, and what the run prints is in them.
static int run_controlled(const OutputFiles& asked, const std::shared_ptr<const parser::GivenValues>& given) {
#ifdef SIGPIPE
    std::signal(SIGPIPE, SIG_IGN);  // When it has gone, the points go to their file all the same
#endif
    std::unique_ptr<analysis::RunControl> control;
    try {
        control = std::make_unique<analysis::RunControl>(0, 1);
    } catch (const std::exception& e) {
        spdlog::error("Error: {}", e.what());
        return kExitInputError;
    }
    auto* const standard_output = std::cout.rdbuf(control->text());
    int code = 0;
    bool stopped = false;
    try {
        code = run_netlist(asked, given, control.get());
    } catch (const solvers::RunStopped&) {
        spdlog::info("The run was stopped by request");
        stopped = true;
    }
    if (!control->finish(stopped, code) && code == 0) code = kExitInputError;
    std::cout.rdbuf(standard_output);
    return code;
}

int main(int argc, char* argv[]) {
    {
        auto logger = std::make_shared<spdlog::logger>("kirimaspice",
                                                       std::make_shared<StderrAfterStdout>());
        logger->set_pattern("kirimaspice: %l: %v");
        spdlog::set_default_logger(logger);
    }
    spdlog::set_level(spdlog::level::info);

    for (int i = 1; i < argc; ++i) {
        if (is_help_argument(argv[i])) {
            print_usage(std::cout, argv[0]);
            return 0;
        }
    }

    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--version") {
            std::cout << "kirimaspice " << KIRIMASPICE_VERSION << "\n";
            return 0;
        }
    }

    // Only as the first word: a netlist of that name is ./inspect
    if (argc > 1 && std::string(argv[1]) == "inspect") return run_inspect(argc, argv);

    std::string netlist_file;
    std::optional<std::string> output_base;
    std::optional<std::string> raw_output_file;
    std::optional<std::string> hdf5_path;
    std::optional<std::string> osdi_path;
    std::unique_ptr<output::Hdf5Writer> archive;
    std::optional<std::string> raw_binary_output_file;
    std::optional<std::string> wav_output_file;
    std::optional<std::string> result_file;
    std::uint32_t wav_sample_rate = 44100;
    std::uint16_t wav_bits_per_sample = 16;
    const auto given = std::make_shared<parser::GivenValues>();
    bool controlled = false;

    // Parse command-line arguments: options anywhere, each taking its value
    // as "<option> <value>" or "<option>=<value>", and one netlist. An
    // option the program does not know, or one without its value, is an
    // error, not ignored
    static const std::set<std::string> kValueOptions = {
        "-o", "--raw-out", "--raw-binary-out", "--osdi", "--hdf5-out", "--wav-out", "--wav-sample-rate", "--wav-bits",
        "--log-level", "--control", "--set", "--probe", "--result"};
    try {
        for (int i = 1; i < argc; ++i) {
            const std::string arg = argv[i];
            if (arg.empty() || arg[0] != '-' || arg == "-") {
                if (!netlist_file.empty()) {
                    throw std::invalid_argument("more than one netlist: " + netlist_file + " and " + arg);
                }
                netlist_file = arg;
                continue;
            }
            std::string name = arg;
            std::optional<std::string> value;
            if (const auto eq = arg.find('='); arg.rfind("--", 0) == 0 && eq != std::string::npos) {
                name = arg.substr(0, eq);
                value = arg.substr(eq + 1);
            }
            if (!kValueOptions.count(name)) {
                throw std::invalid_argument("unknown option " + arg + " (see --help)");
            }
            if (!value) {
                if (i + 1 >= argc) {
                    throw std::invalid_argument(name + " requires a value");
                }
                value = argv[++i];
            }
            if (value->empty()) {
                throw std::invalid_argument(name + " requires a value");
            }
            if (name == "--log-level") {
                set_log_level(*value);
            } else if (name == "--control") {
                if (*value != "stdio") throw std::invalid_argument("--control must be stdio");
                controlled = true;
            } else if (name == "--set") {
                given->add(*value);
            } else if (name == "--probe") {
                given->probe(*value);
            } else if (name == "--result") {
                result_file = *value;
            } else if (name == "-o") {
                output_base = *value;
            } else if (name == "--raw-out") {
                raw_output_file = *value;
            } else if (name == "--raw-binary-out") {
                raw_binary_output_file = *value;
            } else if (name == "--osdi") {
                if (osdi_path) throw std::invalid_argument("only one --osdi is allowed");
                osdi_path = *value;
            } else if (name == "--hdf5-out") {
                if (hdf5_path) throw std::invalid_argument("only one --hdf5-out is allowed");
                hdf5_path = *value;
            } else if (name == "--wav-out") {
                wav_output_file = *value;
            } else if (name == "--wav-sample-rate") {
                wav_sample_rate = read_positive_integer_option(*value, name);
            } else if (name == "--wav-bits") {
                const auto bits = read_positive_integer_option(*value, name);
                if (bits != 8 && bits != 16 && bits != 24 && bits != 32) {
                    throw std::invalid_argument("--wav-bits must be 8, 16, 24, or 32");
                }
                wav_bits_per_sample = static_cast<std::uint16_t>(bits);
            }
        }
        if (netlist_file.empty()) {
            throw std::invalid_argument("no netlist given");
        }
        if (osdi_path) {
            if (controlled) throw std::invalid_argument("--osdi is unavailable with --control");
            for (const auto& path : {raw_output_file, raw_binary_output_file, result_file, wav_output_file, hdf5_path}) {
                std::error_code error;
                if (path && std::filesystem::equivalent(*osdi_path, *path, error)) {
                    throw std::invalid_argument("An output would overwrite the --osdi library");
                }
            }
        }
        if (hdf5_path) {
            if (controlled) throw std::invalid_argument("--hdf5-out is unavailable with --control");
            archive = output::open_hdf5(*hdf5_path);
            archive->check_other_path(netlist_file);
            if (result_file) archive->check_other_path(*result_file);
        }
        for (const auto& [option, other] : {std::pair{"-o", output_base}, {"--raw-out", raw_output_file},
                                            {"--raw-binary-out", raw_binary_output_file}, {"--wav-out", wav_output_file}}) {
            if (archive && other && option != std::string_view("-o")) archive->check_other_path(*other);
            if (result_file && other == result_file) throw std::invalid_argument(fmt::format("--result and {} name the same file", option));
        }
    } catch (const std::exception& e) {
        spdlog::error("Invalid command-line option: {}", e.what());
        spdlog::info("Usage: {} [options] <netlist.cir>; see --help", argv[0]);
        return kExitInputError;
    }

    spdlog::info("kirimaspice v{} - SPICE circuit simulator", KIRIMASPICE_VERSION);

    spdlog::info("Loading netlist: {}", netlist_file);
    if (output_base) {
        spdlog::info("CSV and Touchstone base: {}", path_stem(*output_base));
        if (!raw_output_file && !raw_binary_output_file &&
            output::lower_case(std::filesystem::path(*output_base).extension().string()) == ".ssf") {
            spdlog::warn("SSF output has been removed. Use --raw-binary-out <file> for waveforms. "
                         "-o only sets the base name for CSV and Touchstone files.");
        }
    }
    if (raw_output_file) {
        spdlog::info("RAW ASCII output file: {}", *raw_output_file);
    }
    if (raw_binary_output_file) {
        spdlog::info("RAW Binary output file: {}", *raw_binary_output_file);
    }
    if (wav_output_file) {
        spdlog::info("WAV output file: {} ({} Hz, {} bits)", *wav_output_file,
                     wav_sample_rate, wav_bits_per_sample);
    }

    std::shared_ptr<output::RunResult> result;
    const auto write_result = [&](const auto& write) {
        try {
            write();
            return true;
        } catch (const output::OutputFileError& e) {
            spdlog::error("Error: {}", e.what());
            return false;
        }
    };
    if (result_file) {
        if (!write_result([&] { result = std::make_shared<output::RunResult>(*result_file, std::vector<std::string>(argv + 1, argv + argc)); })) {
            return kExitInputError;
        }
        spdlog::default_logger()->sinks().push_back(std::make_shared<MessagesOfResult>(result));
    }

    const OutputFiles files{.netlist = netlist_file, .output_base = output_base, .raw = raw_output_file, .raw_binary = raw_binary_output_file,
                            .wav = wav_output_file, .wav_sample_rate = wav_sample_rate, .wav_bits_per_sample = wav_bits_per_sample, .result = result,
                            .hdf5 = archive.get()};
    int code = controlled ? run_controlled(files, given) : run_netlist(files, given, nullptr, osdi_path);
    if (archive && code == 0 && !write_result([&] { archive->finish(); })) code = kExitInputError;
    if (result && !write_result([&] { result->finish(code); }) && code == 0) return kExitInputError;
    return code;
}
