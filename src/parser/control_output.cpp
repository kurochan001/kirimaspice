// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Print, read, transform and save plot data.
#include "control_output.hpp"
#include "control_syntax.hpp"
#include "current_probes.hpp"
#include "directives.hpp"
#include "parse_state.hpp"
#include "kirimaspice/output/raw_plot_reader.hpp"
#include "kirimaspice/solvers/fourier_analyzer.hpp"
#include "kirimaspice/solvers/output_signal.hpp"
#include "kirimaspice/solvers/spectrum.hpp"
#include "kirimaspice/util/expression_names.hpp"
#include "kirimaspice/util/string_utils.hpp"
#include "kirimaspice/util/units.hpp"

#include <fmt/ranges.h>
#include <spdlog/spdlog.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <numeric>
#include <ranges>
#include <tuple>

namespace kirimaspice::parser {

// The signal without its plot, when it is one signal, one variable or all
// signals of a plot by its name: tran1.v(b), tran1.p, tran1.all
static std::optional<std::pair<ControlBindings::Plot, std::string>> signal_of_plot(const ControlBindings& bindings,
                                                                                    const std::string& signal) {
    const auto dot = signal.find('.');
    if (dot == std::string::npos) return std::nullopt;
    const auto* plot = bindings.plot_named(signal.substr(0, dot));
    if (!plot) return std::nullopt;
    const auto own = signal.substr(dot + 1);
    const bool word = std::ranges::all_of(own, [](unsigned char c) { return std::isalnum(c) || c == '_'; });
    if (own.empty() || (!word && !names_of_expression(own).one_signal)) return std::nullopt;
    return std::pair{*plot, own};
}

// A scalar in a table occupies one row, at index zero when it has its own scale.
static ComputedWaveform single_value(const std::string& signal, const CommandValue& number, bool indexed) {
    ComputedWaveform point{signal, {number.value}, number.complex};
    if (indexed) point.scale = std::make_shared<WaveformScale>(WaveformScale{"", "index", "Index", {0.0}});
    return point;
}

// A signal of wrdata or write for the output of the current plot
static std::string signal_for_file(const ControlBindings& bindings, const std::string& signal) {
    const auto& plot = *bindings.current;
    const bool variables_only = !plot.kind;
    if (const auto quantity = bindings.chosen_quantity(plot.name, bindings.with_node_names(signal, true))) {
        const auto value = bindings.value_of_signal(signal);
        if (value.waveform) {
            auto typed = variables_only ? bindings.with_scale(value, plot.name) : *value.waveform;
            typed.title = bindings.with_node_names(signal, true);
            typed.quantity = *quantity;
            return bindings.reference(bindings.with_chosen_scale(std::make_shared<ComputedWaveform>(std::move(typed))));
        }
    }
    // A result with a name of its own is there for the program too
    if (!bindings.scales.contains(plot.name) && ControlBindings::has_names(plot) && !bindings.has_value(plot, signal, true) && bindings.result().named()->find(signal)) return signal;
    const auto column = bindings.column(signal, plot.kind);
    if (column.number && !variables_only && bindings.result().points() > 1) throw std::runtime_error("it is one number, which print writes");
    if (column.number) {
        return bindings.reference(std::make_shared<ComputedWaveform>(single_value(signal, *column.number, variables_only)));
    }
    return column.own ? bindings.reference(column.own) : column.signal;
}

// wrdata <file> <signal> ... and write [<file>] [<signal> ...]: signals of the
// analysis before it, or of that of setplot, in a file that the program writes
// after that analysis. write also takes those of other plots, tran1.v(b), each
// plot after its analysis, and without signals all of the current one.
void request_data_file(ControlBindings& bindings, const ControlCommand& cmd) {
    using Form = DataFileRequest::Form;
    const bool raw = cmd.type == ControlCommandType::WRITE;
    const char* command = raw ? "write" : "wrdata";
    if (!raw && cmd.args.size() < 2) {
        spdlog::warn("wrdata takes the name of a file and signals: {}", cmd.raw_command);
        return;
    }
    if (!bindings.current) {
        spdlog::warn("{}: there is no analysis to write from; not written", cmd.raw_command);
        return;
    }
    DataFileRequest file = bindings.file_format;
    file.form = raw ? Form::RAW : Form::TABLE;
    file.path = cmd.args.empty() ? "rawspice.raw" : cmd.args.front();
    if (cmd.args.size() > 1) file.signals.assign(cmd.args.begin() + 1, cmd.args.end());
    else file.signals = {"all"};
    if (!bindings.expand_file_name(file.path) || !bindings.expand_arguments(file.signals)) return;

    // The signals by their plots, as the command names them first
    std::vector<std::pair<ControlBindings::Plot, std::vector<std::string>>> parts;
    for (const auto& signal : file.signals) {
        const auto of_plot = raw ? signal_of_plot(bindings, signal) : std::nullopt;
        auto [plot, own] = of_plot ? *of_plot : std::pair{*bindings.current, signal};
        if (const auto* with = bindings.plot_with_names_of(plot, own)) plot = *with;
        auto part = std::ranges::find(parts, plot.name, [](const auto& known) { return known.first.name; });
        if (part == parts.end()) part = parts.insert(parts.end(), {plot, {}});
        part->second.push_back(own);
    }
    if (!raw && parts.size() > 1) {
        spdlog::warn("wrdata {} is not written: {} is of {} and {} of {}: write them in files of their own", file.path,
                     parts[0].second.front(), parts[0].first.name, parts[1].second.front(), parts[1].first.name);
        return;
    }

    const ControlBindings::CurrentPlot restore{bindings.current};
    for (auto& [plot, signals] : parts) {
        bindings.current = plot;
        bindings.write_out_all(signals);
        for (auto& signal : signals) {
            try {
                signal = signal_for_file(bindings, signal);
            } catch (const std::runtime_error& e) {
                spdlog::warn("{} {} is not written: {}: {}", command, file.path, signal, e.what());
                return;
            }
        }
    }

    file.file = bindings.file_number(file.path, file.append);
    for (auto& [plot, signals] : parts) {
        auto& written = bindings.plots_of_files[std::filesystem::path(file.path).lexically_normal()];
        if (!std::ranges::contains(written, plot.name)) written.push_back(plot.name);
        auto& request = bindings.request_for_files(plot);
        file.plot_name = plot.kind ? plot.type : bindings.type_of(plot);
        file.plot_title = plot.kind ? plot.title : bindings.title_of(plot);
        file.of_variables = !plot.kind;
        file.part = plot.part;
        while (!signals.empty()) {
            // The signals of one plot of a raw file have the same points: each scale of
            // setplot new has one there, as in ngspice-47 (run 2026-12-27)
            const auto scale = [&](const std::string& signal) { return solvers::computed_waveform(request.waveforms, signal)->scale; };
            const auto others = raw && !plot.kind ? std::ranges::stable_partition(signals, [&, first = scale(signals.front())](const auto& signal) {
                return *scale(signal) == *first;
            }).begin() : signals.end();
            file.signals.assign(signals.begin(), others);
            signals.erase(signals.begin(), others);
            request.data_files.push_back(file);
        }
    }
}

// wrs2p [<file>]: the S-parameters of the sp before it, between two ports, in a Touchstone file
void request_touchstone_file(ControlBindings& bindings, const ControlCommand& cmd) {
    auto args = cmd.args;
    if (!bindings.expand_arguments(args)) return;
    DataFileRequest file{.form = DataFileRequest::Form::TOUCHSTONE, .path = args.empty() ? "s_param.s2p" : args.front(),
                         .signals = {}};
    if (!bindings.expand_file_name(file.path)) return;
    const auto& current = bindings.current;
    if (!current || current->kind != AnalysisRequest::Kind::SP) {
        spdlog::warn("{}: it takes the results of sp, and {}; not written", cmd.raw_command,
                     current ? "the current plot is " + current->name : "there is no analysis before it");
        return;
    }
    const auto ports = bindings.result().netlist().config->sparam.ports.size();
    if (ports != 2) {
        spdlog::warn("{}: it takes two ports, and the netlist has {}: --touchstone writes a file of any number; not written", cmd.raw_command, ports);
        return;
    }
    file.file = bindings.file_number(file.path, false);
    bindings.request_of(*current).data_files.push_back(std::move(file));
}

// The name of a plot of load before its number, by the first of these words that its kind holds,
// as ngspice-47 has it (run 2026-12-27): op of DC Operating Point. psd is here only.
static std::string word_of_plot(const std::string& type) {
    static constexpr std::pair<std::string_view, std::string_view> kWords[] = {
        {"transient", "tran"}, {"op", "op"},       {"function", "tf"},    {"d.c.", "dc"},     {"dc", "dc"},     {"transfer", "dc"},
        {"a.c.", "ac"},        {"ac", "ac"},       {"pz", "pz"},          {"pole-zero", "pz"}, {"disto", "disto"}, {"dist", "dist"},
        {"noise", "noise"},    {"sens", "sens"},   {"s.p.", "sp"},        {"sp", "sp"},       {"harm", "harm"}, {"periodic", "pss"},
        {"psd", "sp"},
    };
    const auto kind = util::to_lower_copy(type);
    const auto found = std::ranges::find_if(kWords, [&](const auto& entry) { return kind.contains(entry.first); });
    return found == std::end(kWords) ? "unknown" : std::string(found->second);
}

// What a plot of a raw file gives the commands
static solvers::NamedResults results_of(const output::RawPlot& plot) {
    solvers::NamedResults results{.scale = "op", .frequencies = {}, .signals = {}, .of_file = true};
    auto first = plot.variables.begin();
    if (plot.has_scale()) {
        // v(v-sweep) and i(i-sweep) are v-sweep and i-sweep of dc
        results.scale = util::to_lower_copy(first->name);
        if (results.scale.ends_with("-sweep)")) results.scale = results.scale.substr(2, results.scale.size() - 3);
        std::ranges::transform(first->values, std::back_inserter(results.frequencies), [](const Complex& x) { return x.real(); });
        ++first;
    }
    for (; first != plot.variables.end(); ++first) {
        results.signals.push_back(std::make_shared<ComputedWaveform>(ComputedWaveform{first->name, first->values, plot.complex, {}, first->quantity}));
    }
    return results;
}

// load <file> ...: each plot of a raw file becomes one here, and the last is the current one. The
// program writes the files of this run behind all commands, so that they cannot be read here.
void load_files(ControlBindings& bindings, const ControlCommand& cmd) {
    auto args = cmd.args;
    if (!bindings.expand_arguments(args)) return;
    if (args.empty()) spdlog::warn("load takes raw files, as in load ref.raw");
    for (auto& path : args) {
        if (!bindings.expand_file_name(path)) return;
        const auto place = std::filesystem::path(path).lexically_normal();
        if (const auto own = bindings.plots_of_files.find(place); own != bindings.plots_of_files.end()) {
            spdlog::warn("load {}: this run writes the file, behind all commands: its signals are those of {}, as in setplot {}; left out", path,
                         fmt::join(own->second, " and "), own->second.back());
            continue;
        }
        std::vector<output::RawPlot> plots;
        try {
            plots = output::read_raw_plots(path);
        } catch (const std::runtime_error& e) {
            spdlog::warn("load {}: {}; left out", path, e.what());
            continue;
        }
        for (const auto& plot : plots) {
            auto results = results_of(plot);
            const bool known = results.scale == "time" || results.scale == "frequency" || results.scale.ends_with("-sweep");
            const auto scale = util::to_upper_copy(results.scale);
            bindings.add_loaded_plot(word_of_plot(plot.name), std::move(results), plot.name, plot.title);
            const auto& name = bindings.current->name;
            if (plot.has_scale() && !known) bindings.quantities[name][scale] = plot.variables.front().quantity;
            bindings.write(fmt::format("load {}: {} is {}, {} point{}\n", path, name, plot.name, plot.points(), plot.points() == 1 ? "" : "s"));
        }
    }
}

// A table of waveforms with the same scale of their own, v(b)[2,4] v(a)[2,4]
static std::string own_table(const std::string& heading, const std::vector<std::shared_ptr<const ComputedWaveform>>& columns) {
    const auto& scale = *columns.front()->scale;
    std::string text = fmt::format("\n=== {} ===\n{}", heading, scale.title);
    if (!scale.outer.empty()) text += "\t" + scale.outer_title;
    for (const auto& column : columns) {
        text += column->complex ? fmt::format("\t{0}_real\t{0}_imag", column->title) : "\t" + column->title;
    }
    for (std::size_t k = 0; k < scale.x.size(); ++k) {
        text += fmt::format("\n{:g}", scale.x[k]);
        if (!scale.outer.empty()) text += fmt::format("\t{:g}", scale.outer[k]);
        for (const auto& column : columns) {
            text += fmt::format("\t{:g}", column->values[k].real());
            if (column->complex) text += fmt::format("\t{:g}", column->values[k].imag());
        }
    }
    return text + "\n";
}

// The tables of waveforms with scales of their own, one for each scale. `every_plot`: one
// with all points of a plot has the name of its analysis, and not that of a spectrum only.
static std::string own_tables(const ControlBindings& bindings, std::vector<std::shared_ptr<const ComputedWaveform>> own, bool every_plot) {
    std::string text;
    while (!own.empty()) {
        const auto scale = own.front()->scale;
        const auto others = std::ranges::stable_partition(own, [&](const auto& column) { return *column->scale == *scale; }).begin();
        const auto* plot = bindings.plot_named(scale->plot);
        const bool named = plot && scale->whole &&
                           (every_plot || ControlBindings::has_names(*plot) || plot->kind == AnalysisRequest::Kind::DISTO ||
                            bindings.scales.contains(plot->name));
        const std::string heading = scale->plot.empty() ? "Values by Index" : plot && !plot->kind ? bindings.title_of(*plot)
                                  : named ? bindings.type_of(*plot) : "Selected Points";
        text += own_table(heading, {own.begin(), others});
        own.erase(own.begin(), others);
    }
    return text;
}

// print line, print col and print > file: the values of the signals here, as lines
// x = 3 and p = ( 1 2 3 ), or in tables. As usual only the numbers have lines.
enum class PrintLayout { USUAL, LINES, COLUMNS };
static std::string printed_values(const ControlBindings& bindings, const std::vector<std::string>& given, PrintLayout layout) {
    // all and tran1.all: every signal of the analysis
    std::vector<std::string> signals;
    for (const auto& signal : given) {
        const auto dot = signal.find('.');
        const std::string prefix = dot == std::string::npos ? "" : signal.substr(0, dot + 1);
        const auto* plot = prefix.empty() ? (bindings.current ? &*bindings.current : nullptr) : bindings.plot_named(signal.substr(0, dot));
        if (!plot || !util::equals_icase(signal.substr(prefix.size()), "all")) {
            signals.push_back(signal);
            continue;
        }
        const auto& result = bindings.result_of(*plot);
        const auto every = result.named() ? result.named()->names() : solvers::every_signal(*result.netlist().circuit);
        for (const auto& name : every) signals.push_back(prefix + name);
    }
    std::string lines;
    std::vector<std::shared_ptr<const ComputedWaveform>> own;
    for (const auto& signal : signals) {
        try {
            const auto value = bindings.value_of_signal(signal);
            if (value.number && layout != PrintLayout::COLUMNS) {
                lines += fmt::format("{} = {}\n", signal, printed(*value.number, "{:g}"));
                continue;
            }
            ComputedWaveform waveform;
            if (value.number) {
                waveform = single_value(signal, *value.number, true);
            } else {
                waveform = *value.waveform;
                waveform.title = signal;
            }
            if (layout == PrintLayout::LINES) {
                lines += signal + " = (";
                for (const auto& x : waveform.values) lines += " " + printed({x, waveform.complex}, "{:g}");
                lines += " )\n";
                continue;
            }
            if (!waveform.scale) waveform.scale = std::make_shared<WaveformScale>(bindings.result_named(value.plot).scale());
            own.push_back(std::make_shared<ComputedWaveform>(std::move(waveform)));
        } catch (const std::runtime_error& e) {
            spdlog::warn("print {}: {}; left out", signal, e.what());
        }
    }
    return lines + own_tables(bindings, std::move(own), true);
}

// print [<analysis>] <signal> ...: the signals go to the .PRINT table of the
// analysis named first (print ac v(out)), else of the last analysis command
// before it, or of that of setplot, else of every analysis. What is one number,
// v(b)[3], x or t50, is a line of its own behind the output of the analysis, and
// ranges and rows, v(b)[2,4] and vector(5), have tables there, one for each scale.
void print_signals(ControlBindings& bindings, const ControlCommand& cmd) {
    using Kind = AnalysisRequest::Kind;
    static const std::map<std::string, Kind> kTables = {
        {"op", Kind::OP}, {"dc", Kind::DC}, {"tran", Kind::TRAN}, {"ac", Kind::AC}, {"disto", Kind::DISTO}};
    auto args = cmd.args;
    if (args.empty() || !bindings.expand_arguments(args)) return;
    auto layout = PrintLayout::USUAL;
    if (args.size() > 1 && (util::equals_icase(args.front(), "line") || util::equals_icase(args.front(), "col"))) {
        layout = util::equals_icase(args.front(), "line") ? PrintLayout::LINES : PrintLayout::COLUMNS;
        args.erase(args.begin());
    }
    std::string analysis = bindings.last_analysis;
    const auto named = kTables.find(util::to_lower_copy(args.front()));

    // Of a named analysis the last result is the current one for this command
    const ControlBindings::CurrentPlot restore{bindings.current};
    if (named != kTables.end()) {
        analysis = named->first;
        if (!bindings.current || bindings.current->kind != named->second) {
            const auto plot = std::ranges::find(bindings.plots.rbegin(), bindings.plots.rend(), named->second, &ControlBindings::Plot::kind);
            bindings.current = plot == bindings.plots.rend() ? std::nullopt : std::optional(*plot);
        }
    }
    const auto& current = bindings.current;
    const auto kind = current ? current->kind : std::nullopt;
    const auto table = std::ranges::find_if(kTables, [&](const auto& one) { return one.second == kind; });
    const bool on_current = current && table != kTables.end();

    const auto list_of = [](SimulationConfig::Output& output, Kind of) -> std::vector<std::string>& {
        return of == Kind::OP ? output.print_op_signals : of == Kind::DC ? output.print_dc_signals
             : of == Kind::TRAN ? output.print_tran_signals : of == Kind::AC ? output.print_ac_signals : output.print_disto_signals;
    };
    const auto to_current = [&](const std::string& signal) {
        auto& config = bindings.readings[current->reading]->config;
        auto& signals = list_of(config.output, *kind);
        if (kind == Kind::DISTO) {
            // Behind each of its plots: one table has all products
            const auto known = solvers::commands_of(config.control_sweeps.disto, bindings.request_of(*current).index,
                                                    &ControlWaveformSweep<SimulationConfig::Distortion>::first_print, signals);
            if (std::ranges::any_of(known, [&](const auto& before) { return util::equals_icase(before, signal); })) return;
        }
        signals.push_back(signal);
        bindings.give_signals(signals, signals.size() - 1);
    };
    std::vector<std::shared_ptr<const ComputedWaveform>> own;
    std::shared_ptr<const WaveformScale> whole;  // of a spectrum, whose waveforms have none
    auto signals = expression_arguments(args, named != kTables.end() ? 1 : 0);
    bindings.write_out_all(signals);
    if (cmd.output_file || layout != PrintLayout::USUAL) {
        try {
            bindings.write(printed_values(bindings, signals, layout), &cmd);
        } catch (const std::runtime_error& e) {
            spdlog::warn("{}: {}; left out", cmd.raw_command, e.what());
        }
        return;
    }
    for (const auto& signal : signals) {
        // tran1.all as behind setplot tran1
        if (const auto dot = signal.find('.'); dot != std::string::npos && util::equals_icase(signal.substr(dot), ".all")) {
            if (const auto* plot = bindings.plot_named(signal.substr(0, dot))) {
                const auto before = std::pair{bindings.last_analysis, bindings.measured};
                const ControlBindings::CurrentPlot back{bindings.current};
                bindings.take_plot(*plot);
                ControlCommand all{};
                all.type = ControlCommandType::PRINT;
                all.raw_command = "print all";
                all.args = {"all"};
                print_signals(bindings, all);
                std::tie(bindings.last_analysis, bindings.measured) = before;
                continue;
            }
        }
        try {
            const auto column = bindings.column(signal, kind);
            if (const auto& number = column.number) {
                bindings.write(fmt::format("{} = {}\n", signal, printed(*number, "{:g}")));
            } else if (column.own && column.own->scale) {
                own.push_back(column.own);
            } else if (column.own) {
                if (!whole) whole = std::make_shared<WaveformScale>(bindings.result().scale());
                auto scaled = std::make_shared<ComputedWaveform>(*column.own);
                scaled->scale = whole;
                own.push_back(std::move(scaled));
            } else if (on_current && (column.reference || analysis == table->first)) {
                to_current(column.signal);
            } else {
                for (const auto& [name, of] : kTables) {
                    if (analysis.empty() || analysis == name) list_of(bindings.with_results().config.output, of).push_back(column.signal);
                }
            }
        } catch (const std::runtime_error& e) {
            spdlog::warn("print {}: {}; left out", signal, e.what());
        }
    }
    bindings.write(own_tables(bindings, std::move(own), false));
}

// display [<signal> ...]: the signals of the current plot and the variables on it, or those
// named, each with its kind and its number of points, in the form of ngspice-47 (run 2026-12-27)
void display(ControlBindings& bindings, const ControlCommand& cmd) {
    auto args = cmd.args;
    if (!bindings.expand_arguments(args)) return;
    std::string text;
    const auto chosen = bindings.scales.find(bindings.current ? bindings.current->name : "");
    const auto line = [&](const std::string& name, const std::string& given, bool complex, std::size_t points, bool own_scale = false) {
        const bool scale = chosen == bindings.scales.end() ? own_scale : util::equals_icase(chosen->second->name, name);
        const auto quantity = bindings.current ? bindings.chosen_quantity(bindings.current->name, name).value_or(given) : given;
        text += fmt::format("    {:<20}: {}, {}, {} long{}\n", name, quantity, complex ? "complex" : "real", points, scale ? " [default scale]" : "");
    };
    const auto quantity = [](const std::string& name) {
        const auto dot = name.find('.');
        const bool of_plot = dot != std::string::npos && name.find('(') > dot;  // tran1.time
        const auto key = util::to_lower_copy(of_plot ? name.substr(dot + 1) : name);
        if (key == "time" || key == "frequency" || key == "temp-sweep" || key == "res-sweep") return key;
        if (key == "v-sweep" || (key.starts_with("v") && names_of_expression(name).one_signal)) return std::string("voltage");
        if (key == "i-sweep" || (key.starts_with("i") && names_of_expression(name).one_signal)) return std::string("current");
        return std::string("notype");
    };
    const auto variable = [&](const std::string& name) {
        try {
            const auto value = bindings.value_of_signal(name);
            line(name, quantity(name), value.number ? value.number->complex : value.waveform->complex,
                 value.number ? 1 : value.waveform->values.size());
        } catch (const std::runtime_error& e) {
            spdlog::warn("display {}: {}", name, e.what());
        }
    };
    if (!args.empty() && !(args.size() == 1 && util::equals_icase(args.front(), "all"))) {
        bindings.write_out_all(args);
        for (const auto& name : args) variable(name);
        bindings.write(text, &cmd);
        return;
    }

    const auto& current = bindings.current;
    if (current && current->kind) {
        const auto& result = bindings.result();
        const auto* named = result.named();
        if (const auto scale = result.own_scale(); *current->kind != AnalysisRequest::Kind::OP && !(named && named->frequencies.empty())) {
            line(scale.name, quantity(scale.name), false, result.points(), true);
        }
        const auto signals = !current->signals.empty() ? current->signals : named ? named->names() : solvers::every_signal(*result.netlist().circuit);
        for (const auto& name : signals) {
            const auto known = named ? named->find(name) : nullptr;
            line(name, known && !known->quantity.empty() ? known->quantity : quantity(name), known ? known->complex : result.gives_waveforms(),
                 result.points());
        }
    }
    for (const auto& name : bindings.variables_of(current ? current->name : ControlBindings::kConstants)) variable(name);
    if (!current) {
        for (const auto& [name, value] : ControlBindings::kConstantValues) {
            if (!bindings.is_constant(name)) line(util::to_lower_copy(name), "notype", false, 1);
        }
    }
    const auto heading = fmt::format("Here are the vectors currently active:\nTitle: {}\nName: {} ({})\n",
                                     current ? bindings.title_of(*current) : "Constant values",
                                     current ? current->name : ControlBindings::kConstants, current ? bindings.type_of(*current) : "constants");
    bindings.write(text.empty() ? "There are no vectors currently active.\n" : heading + text, &cmd);
}

// meas <analysis> <name> <function> <signal> ...: a waveform of let stands where
// a signal does, as p, p=0.5 or v(b)=p; the measure reads it by its reference, which
// is one of the plot that is measured, whichever is the current one.
// Nothing when the measure cannot be read.
std::optional<std::vector<std::string>> measured_waveforms(ControlBindings& bindings, std::vector<std::string> args,
                                                           const ControlBindings::Plot& plot) {
    static const std::set<std::string> kKeywords = {"AT", "FROM", "TO", "TD", "VAL", "RISE", "FALL", "CROSS", "WHEN", "FIND", "TRIG",
                                                    "TARG", "PARAM", "GOAL", "MINVAL", "WEIGHT", "TARGET", "DEFAULT"};
    const ControlBindings::CurrentPlot restore{bindings.current};
    bindings.current = plot;
    std::string complex, own;
    const auto names_node = [&](const std::string& word) {
        return !word.empty() && !std::isdigit(static_cast<unsigned char>(word.front())) &&
               word.find_first_of("()[]{}'\"+-*/^") == std::string::npos && bindings.has_node(plot, word);
    };
    // f(v(b)) of define, and vp(b) in degrees: the measure takes the values from here
    const auto computed = [&](const std::string& word) {
        const auto text = bindings.functions.written_out(word);
        return text != word || (bindings.functions.degrees && word.contains('(')) ? bindings.column(word, plot.kind).signal : std::string();
    };
    // S_2_1 of sp, vm(b) of fft and expressions of them: a number stays. As in AC, a
    // signal alone is its real part, and a complex variable is refused
    const auto read_named = [&](std::string& word) {
        static const std::set<std::string> kNoSignals = {"LAST", "MAX", "MIN", "PP", "AVG", "RMS", "INTEG", "INTEGRAL", "MAX_AT", "MIN_AT"};
        const auto key = util::to_upper_copy(word);
        if (word.empty() || std::string_view("'{").contains(word.front()) || kKeywords.contains(key) || kNoSignals.contains(key)) return;
        const auto value = bindings.value_of_signal(util::par_expression(word).value_or(word));
        if (value.number) return;
        if (value.waveform->scale || value.plot != plot.name) own = word;
        const bool signal = names_of_expression(word).one_signal || bindings.result().named()->find(word);
        if (value.waveform->complex && !signal) complex = word;
        auto real = std::make_shared<ComputedWaveform>(*value.waveform);
        real->title = word;
        real->complex = false;
        word = bindings.reference(std::move(real));
    };
    const auto read = [&](std::string& word) {
        if (ControlBindings::has_names(plot) || bindings.scales.contains(plot.name)) return read_named(word);
        if (const auto signal = computed(word); !signal.empty()) {
            word = signal;
            return;
        }
        const auto key = util::to_upper_copy(word);
        auto waveform = kKeywords.contains(key) ? nullptr : bindings.waveform_variable(key, plot.name);
        const auto constant = bindings.constant_waveforms.find(key);
        if (!waveform && !kKeywords.contains(key) && constant != bindings.constant_waveforms.end()) waveform = constant->second;
        if (!waveform && bindings.complex_numbers.contains(key)) complex = word;
        if (!waveform && !kKeywords.contains(key) && names_node(word)) word = "v(" + word + ")";
        if (!waveform) return;
        if (waveform->scale && !waveform->scale->is_that_of(plot.name)) own = word;
        if (waveform->complex) complex = word;
        word = bindings.reference(waveform);
    };
    for (std::size_t k = 3; k < args.size(); ++k) {
        const auto equal = args[k].find('=');
        std::string left = args[k].substr(0, equal), right = equal == std::string::npos ? "" : args[k].substr(equal + 1);
        const bool assigns = kKeywords.contains(util::to_upper_copy(left));
        read(left);
        if (!assigns) read(right);
        args[k] = left + (equal == std::string::npos ? "" : "=" + right);
    }
    if (!own.empty()) {
        spdlog::warn("meas {}: {} has points of its own, and a measure takes those of {}; left out", args[1], own, plot.name);
        return std::nullopt;
    }
    if (complex.empty()) return args;
    spdlog::warn("meas {}: {} is complex{}, and a measure takes real numbers: let x=mag({}) or db({}) before it; left out",
                 args[1], complex, bindings.result_of(plot).place_of_complex(), complex, complex);
    return std::nullopt;
}

// The words of a command behind its name. Quotes keep their blanks, and are taken away.
static std::vector<std::string> words_with_quotes(const std::string& command) {
    std::vector<std::string> words;
    char quote = '\0';
    bool inside = false;
    for (const char c : command) {
        if (quote ? c == quote : c == '"' || c == '\'') {
            quote = quote ? '\0' : c;
            if (!inside) words.emplace_back();
            inside = true;
        } else if (!quote && std::isspace(static_cast<unsigned char>(c))) {
            inside = false;
        } else {
            if (!inside) words.emplace_back();
            inside = true;
            words.back() += c;
        }
    }
    words.erase(words.begin());
    return words;
}

// echo [-n] <text>: a line of the output, -n without its end. As in ngspice-47
// (run 2026-12-26), one blank stands between two words, quotes keep their
// blanks, and quotes and braces are not written: out_{$r}.txt.
void echo(ControlBindings& bindings, const ControlCommand& cmd) {
    auto command = cmd.raw_command;
    take_output_file(command);
    auto words = words_with_quotes(command);
    const bool open = !words.empty() && words.front() == "-n";
    if (open) words.erase(words.begin());
    std::erase_if(words, [&](std::string& word) {
        const bool written = !word.empty();
        bindings.expand(word, true);
        return written && word.empty();  // a name without a value
    });
    for (auto& word : words) std::erase_if(word, [](char c) { return c == '{' || c == '}'; });
    bindings.write(fmt::format("{}{}", fmt::join(words, " "), open ? "" : "\n"), &cmd);
}

// strcmp <variable> <text> <text>: $variable is 0 when they are the same, -1 when the
// first stands before the second, and 1 behind it. ngspice-47 gives the difference
// of the first letters that differ (run 2026-12-27).
void compare_texts(ControlBindings& bindings, const ControlCommand& cmd) {
    const auto words = words_with_quotes(cmd.raw_command);
    if (words.size() != 3) {
        spdlog::warn("{}: strcmp takes the name of a variable and two texts; left out", cmd.raw_command);
        return;
    }
    std::string left = words[1], right = words[2];
    if (!bindings.expand(left) || !bindings.expand(right)) return;
    for (auto* text : {&left, &right}) std::erase_if(*text, [](char c) { return c == '{' || c == '}'; });
    const int order = left.compare(right);
    bindings.words.insert_or_assign(util::to_upper_copy(words[0]), ControlWords(order < 0 ? "-1" : order > 0 ? "1" : "0"));
}

// compose <variable> values <value> ..., or with the parameters of CommandFunctions::compose
void compose(ControlBindings& bindings, const ControlCommand& cmd) {
    try {
        auto args = cmd.args;
        if (args.size() < 2) throw std::runtime_error("expected compose <variable> values <value> ... or <parameter>=<value> ...");
        if (!bindings.expand_arguments(args)) return;
        const auto number = [&](std::string text) {
            if (text.size() > 1 && text.front() == '{' && text.back() == '}') text = text.substr(1, text.size() - 2);
            const auto value = bindings.evaluate_any(text);
            if (!value.number) throw std::runtime_error(fmt::format("{} is a waveform, and one number is needed", text));
            return *value.number;
        };
        auto row = std::make_shared<ComputedWaveform>(ComputedWaveform{args.front(), {}});
        if (util::equals_icase(args[1], "values")) {
            if (args.size() < 3) throw std::runtime_error("values needs a number behind it");
            for (std::size_t k = 2; k < args.size(); ++k) {
                const auto value = number(args[k]);
                row->values.push_back(value.value);
                row->complex = row->complex || value.complex;
            }
        } else {
            std::map<std::string, Real> parameters;
            for (const auto& setting : read_settings(fmt::format("{}", fmt::join(args.begin() + 1, args.end(), " ")))) {
                if (!setting.value) throw std::runtime_error(fmt::format("{} has no value", setting.name));
                const auto value = number(*setting.value);
                if (value.complex) throw std::runtime_error(fmt::format("{} is complex", setting.name));
                parameters[util::to_lower_copy(setting.name)] = value.value.real();
            }
            for (const Real x : bindings.functions.compose(parameters)) row->values.emplace_back(x);
        }
        if (row->values.size() == 1) {
            bindings.assign_number(args.front(), {row->values.front(), row->complex});
            return;
        }
        WaveformScale numbers{"", "index", "Index", std::vector<Real>(row->values.size())};
        std::iota(numbers.x.begin(), numbers.x.end(), 0.0);
        row->scale = std::make_shared<WaveformScale>(std::move(numbers));
        bindings.assign_waveform(args.front(), {{}, std::move(row), ""});
    } catch (const std::runtime_error& e) {
        spdlog::warn("{}: {}; left out", cmd.raw_command, e.what());
    }
}
// save <signal> ...: the files of the analyses from here on have these signals and
// those of .SAVE, up to the next reset, as in ngspice-47 (run 2026-12-27). The
// other results are there for the commands.
void save_signals(ControlBindings& bindings, const ControlCommand& cmd) {
    auto args = cmd.args;
    if (!bindings.expand_arguments(args)) return;
    if (args.empty()) spdlog::warn("save takes signals, all or none");
    else bindings.save(waveform_arguments(args, 0));
}

// Whether fft, psd, spec and fourier have the transient that they take, of tran or of load
static bool on_transient(const ControlBindings& bindings, const std::string& command) {
    const auto& current = bindings.current;
    if (current && bindings.is_scale(*current, "time")) return true;
    spdlog::warn("{}: it takes the results of a transient, and {}; left out", command,
                 current ? "the current plot is " + current->name : "there is no analysis before it");
    return false;
}

// That of linearize
static const solvers::TransientResult* current_transient(const ControlBindings& bindings, const std::string& command) {
    if (!on_transient(bindings, command)) return nullptr;
    const auto* transient = std::get_if<solvers::TransientResult>(&bindings.result().analysis().values);
    if (!transient) {
        spdlog::warn("{}: {} is of a file, and linearize takes a transient of the netlist: write linearize before the write of the file; left out",
                     command, bindings.current->name);
    }
    return transient;
}

// setscale [<signal>]: the values of a signal or variable of the current plot stand in place of
// its time, frequency or swept value, in print, wrdata, write, meas, deriv() and
// integ(), as in ngspice-47 (run 2026-12-27). Its own scale by its name takes it back.
void set_scale(ControlBindings& bindings, const ControlCommand& cmd) {
    auto args = cmd.args;
    if (!bindings.expand_arguments(args)) return;
    const auto signals = expression_arguments(args, 0);
    try {
        if (!bindings.current) throw std::runtime_error("there is no plot before it");
        if (signals.size() > 1) throw std::runtime_error("it takes one signal");
        const auto plot = *bindings.current;
        const auto* result = plot.kind ? &bindings.result() : nullptr;
        if (signals.empty()) {
            const auto chosen = bindings.scales.find(plot.name);
            const std::string name = chosen != bindings.scales.end() ? chosen->second->name : result ? result->own_scale().name : "";
            bindings.write(name.empty() ? fmt::format("Each variable of {} has its own scale\n", plot.name)
                                        : fmt::format("The scale of {} is {}\n", plot.name, name));
            return;
        }
        if (result && util::equals_icase(signals.front(), result->own_scale().name)) return bindings.choose_scale(plot, nullptr);
        const auto value = bindings.value_of_signal(signals.front());
        if (value.number) throw std::runtime_error(fmt::format("{} is one number", signals.front()));
        if (value.waveform->complex) {
            throw std::runtime_error(fmt::format("{0} is complex, and a scale has real numbers: let x=mag({0}) before it", signals.front()));
        }
        if (result && value.waveform->values.size() != result->points()) {
            throw std::runtime_error(fmt::format("{} has {} points, and {} has {}", signals.front(), value.waveform->values.size(), plot.name,
                                                 result->points()));
        }
        const std::string name = bindings.with_node_names(signals.front(), true);
        auto scale = std::make_shared<WaveformScale>(WaveformScale{plot.name, name, name, {}});
        scale->quantity = bindings.chosen_quantity(plot.name, name).value_or("");
        std::ranges::transform(value.waveform->values, std::back_inserter(scale->x), [](const Complex& x) { return x.real(); });
        if (result) {
            const auto own = result->own_scale();
            scale->outer_title = own.outer_title;
            scale->outer = own.outer;
            scale->whole = true;
        }
        bindings.choose_scale(plot, std::move(scale));
    } catch (const std::runtime_error& e) {
        spdlog::warn("{}: {}; left out", cmd.raw_command, e.what());
    }
}

// settype <quantity> <signal> ...: what display and write call the signals of the current plot
void set_quantity(ControlBindings& bindings, const ControlCommand& cmd) {
    static const std::set<std::string> kQuantities = {
        "notype", "time", "frequency", "voltage", "current", "voltage-density", "current-density", "voltage^2-density", "current^2-density",
        "temperature", "charge", "capacitance", "admittance", "impedance", "power", "phase", "decibel", "s-param", "temp-sweep", "res-sweep",
        "pole", "zero"};
    auto args = cmd.args;
    if (!bindings.expand_arguments(args)) return;
    if (args.size() < 2) {
        spdlog::warn("{}: settype takes a quantity and signals, as in settype power p; left out", cmd.raw_command);
        return;
    }
    const auto quantity = util::to_lower_copy(args.front());
    if (!kQuantities.contains(quantity)) {
        spdlog::warn("{}: no quantity {}: there are {}; left out", cmd.raw_command, args.front(), fmt::join(kQuantities, ", "));
        return;
    }
    auto signals = expression_arguments(args, 1);
    bindings.write_out_all(signals);
    for (const auto& signal : signals) {
        try {
            if (!bindings.current) throw std::runtime_error("there is no plot before it");
            (void)bindings.value_of_signal(signal);
            const auto& plot = bindings.current->name;
            const auto name = bindings.with_node_names(signal, true);
            bindings.quantities[plot][util::to_upper_copy(name)] = quantity;
            if (const auto chosen = bindings.scales.find(plot); chosen != bindings.scales.end() && util::equals_icase(chosen->second->name, name)) {
                auto scale = *chosen->second;
                scale.quantity = quantity;
                bindings.choose_scale(*bindings.current, std::make_shared<WaveformScale>(std::move(scale)));
            }
        } catch (const std::runtime_error& e) {
            spdlog::warn("settype {} {}: {}; left out", args.front(), signal, e.what());
        }
    }
}

// linearize [<signal> ...]: the current transient at even times, from TSTART on
// every TSTEP, or by the variables lin-tstart, lin-tstop and lin-tstep, as a new
// plot. As in ngspice-47 (run 2026-12-27) but for its last point, which may lie
// behind TSTOP there. Its variables are there too.
void linearize(ControlBindings& bindings, const ControlCommand& cmd) {
    auto args = cmd.args;
    if (!bindings.expand_arguments(args)) return;
    const auto* transient = current_transient(bindings, cmd.raw_command);
    if (!transient) return;
    const auto source = *bindings.current;
    const auto& result = bindings.result();
    const auto& own = bindings.plot_variables[source.name].waveforms;
    std::vector<std::string> signals;
    std::map<std::string, std::shared_ptr<const ComputedWaveform>> variables;  // by their names in upper case
    auto asked = expression_arguments(args, 0);
    bindings.write_out_all(asked);
    for (const auto& name : asked) {
        const auto key = util::to_upper_copy(name);
        const auto signal = bindings.with_node_names(name, true);
        const auto waveform = bindings.waveform_named(key);
        try {
            if (waveform && (!waveform->scale || waveform->scale->is_that_of(source.name))) {
                variables[key] = waveform;
            } else if (waveform) {
                throw std::runtime_error("it has points of its own");
            } else if (!names_of_expression(signal).one_signal && !util::equals_icase(signal, "all")) {
                throw std::runtime_error("it is no signal and no waveform of let");
            } else if (!util::equals_icase(signal, "all")) {
                (void)result.values(signal, 0, 1);
            }
            signals.push_back(signal);
        } catch (const std::runtime_error& e) {
            spdlog::warn("linearize {}: {}; left out", name, e.what());
        }
    }
    if (!asked.empty() && signals.empty()) return;
    const bool every = asked.empty() || std::ranges::any_of(signals, [](const auto& name) { return util::equals_icase(name, "all"); });
    if (every) {
        signals.clear();
        for (const auto& [key, waveform] : own) {
            if (!waveform->scale || waveform->scale->is_that_of(source.name)) variables[key] = waveform;
        }
    }

    auto& sweeps = bindings.readings[source.reading]->config.control_sweeps.tran;
    auto times = sweeps[bindings.request_of(source).index].sweep;
    Real* const grid[] = {&times.start_time, &times.end_time, &times.initial_step};
    for (std::size_t k = 0; k < std::size(grid); ++k) {
        if (const auto value = bindings.scalar_value(std::string(ControlBindings::kGridVariables[k]))) *grid[k] = value->value.real();
    }
    std::optional<solvers::EvenTimes> even;
    try {
        even.emplace(result.own_scale().x, times.start_time, times.end_time, times.initial_step);
    } catch (const std::runtime_error& e) {
        spdlog::warn("{}: {}; left out", cmd.raw_command, e.what());
        return;
    }
    times.end_time = even->times().back();  // for another linearize
    const auto& output = bindings.readings[source.reading]->config;
    sweeps.push_back({times, output.output.print_tran_signals.size(), output.measures.size()});
    bindings.add_derived_plot(source, AnalysisRequest::Kind::TRAN, "tran", sweeps.size() - 1,
                              {ConvergenceStatus::SUCCESS, even->values(*transient)}, std::move(signals));
    for (const auto& [key, waveform] : variables) {
        bindings.plot_variables[bindings.current->name].waveforms[key] = std::make_shared<ComputedWaveform>(
            ComputedWaveform{waveform->title, even->values(waveform->values), waveform->complex});
    }
    bindings.last_analysis = "tran";
    spdlog::info("LINEARIZE: {} has {} points", bindings.current->name, even->times().size());
}

// The waveforms of fft and fourier: signals, variables and expressions of the
// transient, with a value for each of its times
static std::vector<std::shared_ptr<const ComputedWaveform>> transient_waveforms(const ControlBindings& bindings, const std::string& command,
                                                                                std::vector<std::string> signals) {
    bindings.write_out_all(signals);
    const auto points = bindings.result().points();
    std::vector<std::shared_ptr<const ComputedWaveform>> waveforms;
    for (std::size_t k = 0; k < signals.size(); ++k) {
        if (util::equals_icase(signals[k], "all")) {
            const auto every = solvers::every_signal(*bindings.result().netlist().circuit);
            signals.erase(signals.begin() + static_cast<std::ptrdiff_t>(k));
            signals.insert(signals.begin() + static_cast<std::ptrdiff_t>(k), every.begin(), every.end());
        }
        auto signal = bindings.with_node_names(signals[k], true);
        try {
            const auto text = bindings.functions.written_out(signals[k]);
            if (text != signals[k]) signal = signals[k];
            const auto value = evaluate_command(bindings.with_node_names(text, true), bindings.sources());
            if (value.number) throw std::runtime_error("it is one number");
            const auto& scale = value.waveform->scale;
            if ((scale && !scale->is_that_of(bindings.current->name)) || value.waveform->values.size() != points) {
                throw std::runtime_error(fmt::format("it has not the times of {}", bindings.current->name));
            }
            if (value.waveform->complex) throw std::runtime_error("it is complex");
            waveforms.push_back(std::make_shared<ComputedWaveform>(ComputedWaveform{signal, value.waveform->values}));
        } catch (const std::runtime_error& e) {
            spdlog::warn("{} {}: {}; left out", command, signals[k], e.what());
        }
    }
    return waveforms;
}

// The frequencies of spec <start> <stop> <step>, with the limits of ngspice-47 (run 2026-12-27)
static std::vector<Real> frequencies_of_spec(const std::vector<Real>& numbers, Real span, Real step_of_time) {
    constexpr Real kRounding = 1e-6;
    constexpr Real kMostFrequencies = 1e6;
    const Real first = numbers[0], last = numbers[1], step = numbers[2];
    const Real most = 0.5 / step_of_time, least = 1.0 / span;
    if (!(first >= 0.0) || !(last >= first)) throw std::runtime_error(fmt::format("no frequencies rise from {:g} to {:g} Hz", first, last));
    if (!(step >= least * (1.0 - kRounding))) {
        throw std::runtime_error(fmt::format("the time of {:g} s tells frequencies apart that are {:g} Hz apart or more, and not {:g} Hz",
                                             span, least, step));
    }
    if (last > most * (1.0 + kRounding)) {
        throw std::runtime_error(fmt::format("{:g} Hz is above {:g} Hz, half the rate of the points", last, most));
    }
    const Real steps = std::floor((last - first) / step + kRounding);
    if (steps >= kMostFrequencies) throw std::runtime_error(fmt::format("{:g} frequencies are more than {:g}", steps + 1.0, kMostFrequencies));
    std::vector<Real> frequencies;
    for (Real k = 0.0; k <= steps; ++k) frequencies.push_back(first + k * step);
    return frequencies;
}

// fft <signal> ...: the spectra of the current transient, as a new plot. Its times are to be
// even, where ngspice-47 takes any for even ones, without a message.
void add_spectrum(ControlBindings& bindings, const ControlCommand& cmd) {
    const bool psd = cmd.type == ControlCommandType::PSD, spec = cmd.type == ControlCommandType::SPEC;
    const char* command = psd ? "psd" : spec ? "spec" : "fft";
    auto args = cmd.args;
    if (!bindings.expand_arguments(args)) return;
    // Behind the numbers of the command stand the signals
    std::vector<Real> numbers;
    const std::size_t count = psd ? 1 : spec ? 3 : 0;
    try {
        while (numbers.size() < count && numbers.size() + 1 < args.size()) numbers.push_back(bindings.evaluate(args[numbers.size()]));
    } catch (const std::exception&) {
        numbers.clear();  // a signal
    }
    if (args.empty() || numbers.size() < count) {
        spdlog::warn("{}: {}; left out", cmd.raw_command,
                     psd    ? "psd takes the number of frequencies to average over and signals, as in psd 5 v(b)"
                     : spec ? "spec takes the first and the last frequency, their step and signals, as in spec 0 10k 100 v(b)"
                            : "fft takes signals, as in fft v(b)");
        return;
    }
    if (!on_transient(bindings, cmd.raw_command)) return;
    const auto times = bindings.result().own_scale().x;
    if (!solvers::evenly_spaced(times)) {
        spdlog::warn("{}: the times of {} are not evenly spaced, so that it gives no spectrum: write linearize before it; left out",
                     cmd.raw_command, bindings.current->name);
        return;
    }
    const Real span = times.back() - times.front(), step = span / static_cast<Real>(times.size() - 1);
    solvers::NamedResults spectrum{"frequency", {}, {}};
    if (spec) {
        try {
            spectrum.frequencies = frequencies_of_spec(numbers, span, step);
        } catch (const std::runtime_error& e) {
            spdlog::warn("{}: {}; left out", cmd.raw_command, e.what());
            return;
        }
    } else {
        spectrum.frequencies = solvers::spectrum_frequencies(times.size(), step);
    }
    const auto waveforms = transient_waveforms(bindings, command, expression_arguments(args, count));
    if (waveforms.empty()) return;
    const auto window = bindings.window.factors(times.size());
    std::string powers;
    std::vector<std::string> signals;
    std::map<std::string, std::shared_ptr<const ComputedWaveform>> variables;
    for (const auto& waveform : waveforms) {
        ComputedWaveform values{waveform->title, {}, !psd};
        if (spec) {
            values.values = solvers::amplitudes_at(spectrum.frequencies, waveform->values, step, bindings.window);
        } else {
            values.values = solvers::amplitude_spectrum(waveform->values, window);
        }
        if (psd) {
            const auto density = solvers::power_density(values.values, times.size(), step);
            const Real power = std::accumulate(density.begin(), density.end(), 0.0) * spectrum.frequencies.at(1);
            const bool signal = names_of_expression(waveform->title).one_signal;
            const std::string unit = !signal ? "" : util::to_lower_copy(waveform->title).starts_with("i(") ? "A" : "V";
            powers += fmt::format("psd {}: total power up to {:g} Hz = {:g}{}, its root {:g}{}\n", waveform->title, spectrum.frequencies.back(),
                                  power, unit.empty() ? "" : " " + unit + "^2", std::sqrt(power), unit.empty() ? "" : " " + unit);
            const auto means = solvers::smoothed(density, static_cast<std::size_t>(std::max(numbers.front(), 1.0)));
            values.values.assign(means.begin(), means.end());
            values.quantity = "notype";
        }
        spectrum.signals.push_back(std::make_shared<ComputedWaveform>(std::move(values)));
        signals.push_back(waveform->title);
        const auto names = names_of_expression(waveform->title);
        if (names.names.size() == 1 && names.names.front() == waveform->title) {
            variables[util::to_upper_copy(waveform->title)] = spectrum.signals.back();
        }
    }
    bindings.add_derived_plot(*bindings.current, AnalysisRequest::Kind::SPECTRUM, "sp", 0,
                              {ConvergenceStatus::SUCCESS, std::move(spectrum)}, std::move(signals));
    bindings.plot_variables[bindings.current->name].waveforms = std::move(variables);
    bindings.last_analysis = "spectrum";
    if (psd) bindings.plots.back().type = bindings.current->type = "PSD";
    if (!powers.empty()) bindings.write(powers);
    spdlog::info("{}: {} has {} frequencies, window {}", command, bindings.current->name, bindings.result().points(), bindings.window.name);
}

// fourier <frequency> <signal> ...: the table of .FOUR for the current transient
void print_fourier(ControlBindings& bindings, const ControlCommand& cmd) {
    auto args = cmd.args;
    if (!bindings.expand_arguments(args)) return;
    if (args.size() < 2) {
        spdlog::warn("{}: fourier takes a frequency and signals, as in fourier 1k v(b)", cmd.raw_command);
        return;
    }
    if (!on_transient(bindings, cmd.raw_command)) return;
    Real frequency = 0.0;
    try {
        frequency = bindings.evaluate(args.front());
    } catch (const std::exception& e) {
        spdlog::warn("{}: {}; left out", cmd.raw_command, e.what());
        return;
    }
    const auto times = bindings.result().own_scale().x;
    for (const auto& waveform : transient_waveforms(bindings, "fourier", expression_arguments(args, 1))) {
        std::vector<Real> values;
        std::ranges::transform(waveform->values, std::back_inserter(values), [](const Complex& value) { return value.real(); });
        const auto result = FourierAnalyzer::analyze(times, values, frequency, waveform->title,
                                                     static_cast<std::uint32_t>(bindings.fourier_lines - 1));
        bindings.write(FourierAnalyzer::table_of(result));
    }
}

} // namespace kirimaspice::parser
