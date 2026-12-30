// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Execute commands and control flow against the current netlist.
#include "control_commands.hpp"
#include "control_bindings.hpp"
#include "control_output.hpp"
#include "control_syntax.hpp"
#include "current_probes.hpp"
#include "directives.hpp"
#include "parse_state.hpp"
#include "kirimaspice/devices/device.hpp"
#include "kirimaspice/devices/voltage_source.hpp"
#include "kirimaspice/solvers/output_signal.hpp"
#include "kirimaspice/solvers/spectrum.hpp"
#include "kirimaspice/util/expression_functions.hpp"
#include "kirimaspice/util/source_syntax.hpp"
#include "kirimaspice/util/string_utils.hpp"
#include "kirimaspice/util/units.hpp"

#include <fmt/ranges.h>
#include <spdlog/spdlog.h>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <ranges>

namespace kirimaspice::parser {

using util::parse_value_with_unit;

// Numeric foreach words are also available to bare expressions in existing
// decks. When a word becomes text, restore the earlier scalar or parameter.
static void bind_foreach_word(ControlBindings& bindings, const std::string& name, const std::string& word) {
    auto& variables = bindings.variables;
    auto& evaluator = bindings.evaluator();
    const auto& config = bindings.now().config;
    const auto key = util::to_upper_copy(name);
    bindings.words.insert_or_assign(key, ControlWords(word));
    std::optional<Real> numeric;
    try {
        numeric = parse_value_with_unit(word);
    } catch (const std::runtime_error&) {
        const auto number = bindings.scalar_value(key);
        if (number && !number->complex) numeric = number->value.real();
    }
    if (numeric) {
        bindings.complex_numbers.erase(key);
        assign_control_value(variables, evaluator, name, *numeric);
        return;
    }
    bindings.forget_number(name);
}

// ngspice-47 accepts [ magnitude ] and [ magnitude phase ] on the AC
// parameter. Check both numbers before changing either phasor component.
static void alter_ac_input(ControlAlterations& edits, const std::shared_ptr<devices::Device>& device,
                           std::string expression) {
    std::replace(expression.begin(), expression.end(), ',', ' ');
    const auto fields = util::split_netlist_tokens(expression);
    if ((fields.size() != 3 && fields.size() != 4) || fields.front() != "[" || fields.back() != "]") {
        spdlog::warn("ALTER AC expects [ magnitude ] or [ magnitude phase ]: {}", expression);
        return;
    }
    const auto magnitude = safe_stod(fields[1], "AC magnitude");
    const auto phase = fields.size() == 4 ? safe_stod(fields[2], "AC phase") : std::nullopt;
    if (!magnitude || (fields.size() == 4 && !phase)) return;
    if (!edits.assign(device, "ac", *magnitude)) {
        spdlog::warn("ALTER AC requires an independent source: {}", device->name());
        return;
    }
    if (phase) edits.assign(device, "acphase", *phase);
}

// ALTER accepts a primary value, an explicit parameter, or @device[param].
static void alter_control_device(std::vector<std::string> args, const ControlBindings& bindings) {
    auto& netlist = bindings.now();
    if (!bindings.expand_arguments(args) || args.empty()) return;
    const auto assignment = fmt::format("{}", fmt::join(args, " "));
    const auto equal = assignment.find('=');
    auto target = args.front();
    std::string parameter;
    std::string expression;
    if (equal == std::string::npos) {
        expression = fmt::format("{}", fmt::join(args.begin() + 1, args.end(), " "));
    } else {
        const auto lhs = util::split_netlist_tokens(assignment.substr(0, equal));
        if (lhs.empty() || lhs.size() > 2) {
            spdlog::error("Invalid ALTER assignment: {}", assignment);
            return;
        }
        target = lhs.front();
        if (lhs.size() == 2) parameter = lhs.back();
        expression = util::trim_copy(assignment.substr(equal + 1));
    }
    if (!target.empty() && target.front() == '@') {
        target.erase(0, 1);
        const auto bracket = target.find('[');
        if (bracket != std::string::npos) {
            if (!parameter.empty() || target.back() != ']' || bracket + 2 >= target.size()) {
                spdlog::error("Invalid ALTER target: {}", assignment);
                return;
            }
            parameter = target.substr(bracket + 1, target.size() - bracket - 2);
            target.resize(bracket);
        }
    }
    if (expression.size() >= 2 && expression.front() == '{' && expression.back() == '}') {
        expression = expression.substr(1, expression.size() - 2);
    }
    try {
        const auto device = netlist.circuit->get_device(target);
        if (util::equals_icase(parameter, "ac") && expression.starts_with('[')) {
            alter_ac_input(netlist.alterations, device, expression);
            return;
        }
        const Real value = bindings.evaluate(expression);
        if (std::isfinite(value) && netlist.alterations.assign(device, parameter, value)) {
            spdlog::info("ALTER: device '{}', parameter '{}' = {}", target, parameter, value);
        } else {
            spdlog::warn("ALTER: failed to set parameter '{}' on device '{}'", parameter, target);
        }
    } catch (const std::exception& e) {
        spdlog::error("ALTER command failed: {}", e.what());
    }
}

// altermod <model> <parameter>=<value> ...: up to the next reset. As in ngspice-47
// (run 2026-12-27) the card of a subcircuit is that of one instance, x1:nm; but
// there a second value on the line is dropped without a message.
static void alter_model(ControlBindings& bindings, const ControlCommand& cmd) {
    auto args = cmd.args;
    if (!bindings.expand_arguments(args)) return;
    try {
        const auto assigned = read_model_assignments(fmt::format("{}", fmt::join(args, " ")));
        const AlteredModel card{assigned.instance, assigned.model, "", 0.0};
        const auto& netlist = bindings.now();
        if (!has_model_card(card.instance, card.model, netlist.config, std::as_const(*netlist.circuit).subcircuits())) {
            throw std::runtime_error(fmt::format("the netlist has no .MODEL {}{}", card.name(), card.instance.empty()
                                                     ? "; that of a subcircuit is named with its instance, x1:" + card.model : ""));
        }
        std::vector<AlteredModel> cards;
        for (const auto& [parameter, expression] : assigned.values) {
            if (parameter == "level" || parameter == "version") throw std::runtime_error(parameter + " cannot be altered: it selects the equations");
            const Real value = bindings.evaluate(expression);
            if (!std::isfinite(value)) throw std::runtime_error(fmt::format("{} is {}", parameter, value));
            cards.push_back({card.instance, card.model, parameter, value});
            spdlog::info("ALTERMOD: model {}, {} = {}", card.name(), parameter, value);
        }
        bindings.change_models(cards, cmd);
    } catch (const ParseError&) {
        throw;
    } catch (const std::exception& e) {
        spdlog::error("{}: {}", cmd.raw_command, e.what());
    }
}

// alterparam [<subcircuit>] <name>=<value>: from the next reset on. As in
// ngspice-47 (run 2026-12-26), the value is one word, or an expression in
// braces or quotes, and is evaluated by the reset, where the others that it
// names have their new values.
static void alter_parameter(ControlBindings& bindings, const ControlCommand& cmd) {
    std::string text = cmd.args.empty() ? std::string() : cmd.args.front();
    if (!bindings.expand(text)) return;
    const auto equal = text.find('=');
    const auto names = util::split_netlist_tokens(text.substr(0, equal));
    std::string value = equal == std::string::npos ? std::string() : util::trim_copy(text.substr(equal + 1));
    if (names.empty() || names.size() > 2 || value.empty()) {
        spdlog::warn("{}: expected alterparam [<subcircuit>] <name>=<value>; skipped", cmd.raw_command);
        return;
    }
    const char close = value.front() == '{' ? '}' : value.front() == '\'' ? '\'' : '\0';
    const auto last = close ? value.find(close, 1) : value.find_first_of(" \t") - 1;
    if (close && last == std::string::npos) {
        spdlog::warn("{}: the value has no closing {}; skipped", cmd.raw_command, close);
        return;
    }
    if (last < value.size() - 1) {
        spdlog::warn("{}: takes one value; not read: {}", cmd.raw_command, util::trim_copy(value.substr(last + 1)));
        value.resize(last + 1);
    }
    if (close == '\'') value = "{" + value.substr(1, value.size() - 2) + "}";

    auto& netlist = bindings.now();
    AlteredParameter altered{names.size() == 2 ? names.front() : std::string(), names.back(), value, cmd.line_number};
    if (altered.subcircuit.empty()) {
        const auto known = find_control_name(netlist.config.global_params, altered.name);
        if (known == netlist.config.global_params.end() || util::equals_icase(altered.name, kTemperatureName)) {
            spdlog::warn("{}: the netlist has no .PARAM {}; skipped", cmd.raw_command, altered.name);
            return;
        }
        altered.name = known->first;
    } else if (const auto& subcircuits = std::as_const(*netlist.circuit).subcircuits();
               !subcircuits.has_subcircuit(altered.subcircuit)) {
        spdlog::warn("{}: the netlist has no .SUBCKT {}; skipped", cmd.raw_command, altered.subcircuit);
        return;
    } else if (!subcircuits.get_subcircuit(altered.subcircuit).defines_parameter(altered.name)) {
        spdlog::warn("{}: the subcircuit {} has no parameter {}; skipped", cmd.raw_command, altered.subcircuit, altered.name);
        return;
    }
    std::erase_if(bindings.altered, [&](const auto& earlier) {
        return util::equals_icase(earlier.subcircuit, altered.subcircuit) && util::equals_icase(earlier.name, altered.name);
    });
    spdlog::info("ALTERPARAM: {} from the next reset on", text);
    bindings.altered.push_back(std::move(altered));
}

// define, undefine and setseed
static void change_functions(ControlBindings& bindings, const ControlCommand& cmd) {
    auto text = fmt::format("{}", fmt::join(cmd.args, " "));
    if (!bindings.expand(text)) return;
    std::erase(text, '"');  // around the name and the expression
    auto& functions = bindings.functions;
    try {
        if (cmd.type == ControlCommandType::DEFINE && text.contains('(')) {
            functions.define(text);
        } else if (cmd.type == ControlCommandType::DEFINE) {
            bindings.write(functions.list(util::trim_copy(text)));
        } else if (cmd.type == ControlCommandType::UNDEFINE) {
            for (const auto& name : util::split_netlist_tokens(text)) {
                if (!functions.undefine(name) && name != "*") spdlog::warn("undefine {}: there is no such function of define", name);
            }
        } else {
            // Without a number that of set rndseed
            if (text.empty()) {
                if (const auto seed = bindings.words_named("RNDSEED")) text = seed->text(false);
            }
            std::uint64_t seed = 0;
            const auto read = std::from_chars(text.data(), text.data() + text.size(), seed);
            if (!text.empty() && (read.ec != std::errc() || read.ptr != text.data() + text.size() || seed == 0)) {
                throw std::runtime_error("the seed is a whole number from 1 on");
            }
            functions.set_seed(text.empty() ? std::nullopt : std::optional(seed));
        }
    } catch (const std::runtime_error& e) {
        spdlog::warn("{}: {}; left out", cmd.raw_command, e.what());
    }
}

// The variables that other commands read: the form of the files of wrdata and write, the
// window of fft, the lines of fourier and the unit of angles. Returns whether it is one of them
static bool set_command_variable(ControlBindings& bindings, const Setting& setting, bool on) {
    const auto name = util::to_upper_copy(setting.name);
    auto& format = bindings.file_format;
    // A whole number from `least` on, or without one the value of `unset`
    const auto number = [&](int& target, int unset, int least) {
        const auto value = on ? safe_stoi(setting.value.value_or(""), setting.name) : std::optional(unset);
        if (value && *value < least) spdlog::warn("set {}: it takes a number from {} on", setting.text(), least);
        else if (value) target = *value;
    };
    if (name == "WR_SINGLESCALE") {
        format.one_scale = on;
    } else if (name == "WR_VECNAMES") {
        format.with_names = on;
    } else if (name == "APPENDWRITE") {
        format.append = on;
    } else if (name == "FILETYPE") {
        const auto type = on && setting.value ? util::to_upper_copy(*setting.value) : "BINARY";
        if (type != "ASCII" && type != "BINARY") {
            spdlog::warn("set {}: the type of a raw file is ascii or binary", setting.text());
            return true;
        }
        format.ascii = type == "ASCII";
    } else if (name == "NUMDGT") {
        const auto digits = on && setting.value ? safe_stoi(*setting.value, "numdgt") : std::optional(DataFileRequest{}.digits);
        if (digits) format.digits = std::clamp(*digits, 1, std::numeric_limits<Real>::max_digits10 - 1);
    } else if (name == "UNITS") {
        // Any word but one that begins as degrees is radians, as in ngspice-47
        if (!on || setting.value) bindings.functions.degrees = on && util::starts_with_icase(*setting.value, "d");
        if (bindings.functions.degrees && std::exchange(bindings.lines_with_phase, false)) {
            spdlog::warn("set {}: it is for the commands; the lines .PRINT and .MEASURE of the netlist have vp() and ip() in radians", setting.text());
        }
    } else if (name == "NFREQS") {
        number(bindings.fourier_lines, ControlBindings::kFourierLines, 2);
    } else if (name == "SPECWINDOWORDER") {
        number(bindings.window.order, solvers::SpectrumWindow{}.order, 2);
    } else if (name == "SPECWINDOW") {
        const auto window = on ? setting.value.value_or("") : solvers::SpectrumWindow{}.name;
        if (solvers::SpectrumWindow::known(window)) bindings.window.name = window;
        else spdlog::warn("set {}: there is no such window of fft, but {}; {} stays", setting.text(),
                          solvers::SpectrumWindow::names(), bindings.window.name);
    } else {
        return false;
    }
    return true;
}

// setplot <plot>: that wrdata, write and print take from here on, until the next analysis;
// new makes one for variables, and previous and next go by the order of the analyses,
// before which there is const. Alone it lists them.
static void choose_plot(ControlBindings& bindings, std::vector<std::string> args) {
    if (!bindings.expand_arguments(args)) return;
    const auto& plots = bindings.plots;
    const auto& current = bindings.current;
    if (args.empty()) {
        std::string lines = "List of plots available:\n";
        const auto line = [&](bool taken, const std::string& name, const std::string& title, const std::string& type) {
            lines += fmt::format("{}\t{}\t{} ({})\n", taken ? "Current" : "", name, title, type);
        };
        for (const auto& plot : plots | std::views::reverse) {
            line(current && current->name == plot.name, plot.name, bindings.title_of(plot), bindings.type_of(plot));
        }
        line(!current, ControlBindings::kConstants, "Constant values", "constants");
        bindings.write(lines);
        return;
    }
    if (util::equals_icase(args.front(), "new")) {
        bindings.add_plot_of_variables();
        return;
    }
    if (util::equals_icase(args.front(), ControlBindings::kConstants)) {
        bindings.take_plot(std::nullopt);
        return;
    }
    if (const bool next = util::equals_icase(args.front(), "next"); next || util::equals_icase(args.front(), "previous")) {
        // 0 is const
        const auto place = current ? std::ranges::find(plots, current->name, &ControlBindings::Plot::name) - plots.begin() + 1 : 0;
        const auto other = place + (next ? 1 : -1);
        if (other < 0 || other > std::ssize(plots)) {
            spdlog::warn("setplot {}: there is none, and {} stays", args.front(), current ? current->name : ControlBindings::kConstants);
            return;
        }
        bindings.take_plot(other == 0 ? std::nullopt : std::optional(plots[static_cast<std::size_t>(other - 1)]));
        return;
    }
    const auto found = std::ranges::find_if(plots, [&](const auto& plot) {
        return util::equals_icase(plot.name, args.front());
    });
    if (found == plots.end()) {
        bindings.current.reset();
        spdlog::warn("setplot {}: no analysis before it has that plot ({})", args.front(),
                     fmt::join(bindings.plots | std::views::transform(&ControlBindings::Plot::name), ", "));
        return;
    }
    bindings.take_plot(*found);
}

// destroy [<plot> ... | all]: without a name the current one. Behind all of them the
// numbers in the names begin at 1 again, as in ngspice-47 (run 2026-12-27).
static void destroy_plots(ControlBindings& bindings, const ControlCommand& cmd) {
    auto args = cmd.args;
    if (!bindings.expand_arguments(args)) return;
    if (args.empty()) args.push_back(bindings.current ? bindings.current->name : ControlBindings::kConstants);
    for (const auto& name : args) {
        if (util::equals_icase(name, "all")) {
            while (!bindings.plots.empty()) bindings.destroy(std::string(bindings.plots.back().name));
            bindings.take_plot(std::nullopt);
            bindings.plot_number = 1;
        } else if (util::equals_icase(name, ControlBindings::kConstants)) {
            spdlog::warn("{}: the plot of the constants stays", cmd.raw_command);
        } else if (const auto* plot = bindings.plot_named(name)) {
            bindings.destroy(std::string(plot->name));
        } else {
            spdlog::warn("{}: {}", cmd.raw_command, bindings.no_plot(name));
        }
    }
}

// unlet <variable> ...: those of the current plot, or tran1.p of that one. ngspice-47
// also takes away the results of an analysis, which stay here.
static void forget_variables(ControlBindings& bindings, const ControlCommand& cmd) {
    auto args = cmd.args;
    if (!bindings.expand_arguments(args)) return;
    if (args.empty()) spdlog::warn("unlet takes the names of variables, as in unlet x");
    for (const auto& arg : args) {
        try {
            auto name = arg;
            const ControlBindings::PlotOfName plot(bindings, name);
            if (!bindings.forget_variable(name)) {
                throw std::runtime_error(fmt::format("{} has no variable {} of let", bindings.current ? bindings.current->name
                                                                                                 : ControlBindings::kConstants, name));
            }
        } catch (const std::runtime_error& e) {
            spdlog::warn("unlet {}: {}", arg, e.what());
        }
    }
}

// set curplotname=... and curplottitle=...: in setplot and in the files of write
static void name_plot(ControlBindings& bindings, const ControlCommand& cmd, const std::string& key, const std::string& text) {
    if (!bindings.current) {
        spdlog::warn("{}: the constants keep their name; left out", cmd.raw_command);
        return;
    }
    auto& plot = *std::ranges::find(bindings.plots, bindings.current->name, &ControlBindings::Plot::name);
    (key == "CURPLOTNAME" ? plot.type : plot.title) = text;
    bindings.current = plot;
}

// The variables that name the plots, which the program itself sets
static const std::set<std::string> kPlotWords = {"CURPLOT", "CURPLOTNAME", "CURPLOTTITLE", "PLOTS"};

// set, unset and option. As in ngspice-47 (run 2026-12-27), set and option are
// one for an option of .OPTIONS, which they change from the next analysis on.
// Every one of them can be read by its name, $x.
static void change_settings(ControlBindings& bindings, const ControlCommand& cmd) {
    auto args = cmd.args;
    if (!bindings.expand_arguments(args)) return;
    const bool on = cmd.type != ControlCommandType::UNSET, option = cmd.type == ControlCommandType::OPTION;
    if (option && args.empty()) {
        spdlog::warn("{}: it lists no options here; it changes them, option reltol=1e-4", cmd.raw_command);
        return;
    }
    std::string lines;
    SimulationConfig config;
    for (auto& setting : read_settings(fmt::format("{}", fmt::join(args, " ")))) {
        const auto key = util::to_upper_copy(setting.name);
        if (!on) {
            bindings.words.erase(key);
            set_command_variable(bindings, setting, on);
            continue;
        }
        if (kPlotWords.contains(key)) {
            if (key == "CURPLOT") choose_plot(bindings, {setting.value.value_or("")});
            else if (key != "PLOTS") name_plot(bindings, cmd, key, ControlWords::read(setting.value).text(false));
            else spdlog::warn("{}: {} can only be read; left out", cmd.raw_command, setting.name);
            continue;
        }
        if (setting.value && setting.value->size() > 1 && setting.value->front() == '{' && setting.value->back() == '}') {
            try {
                setting.value = fmt::format("{}", bindings.evaluate(setting.value->substr(1, setting.value->size() - 2)));
            } catch (const std::exception& e) {
                spdlog::error("{}: {}", cmd.raw_command, e.what());
                continue;
            }
        }
        bindings.words.insert_or_assign(key, ControlWords::read(setting.value));
        if (set_command_variable(bindings, setting, on)) continue;
        // Read here for the messages, and for the temperature, which is that of the whole reading
        ParseState state;
        state.config = &config;
        state.line_number = {cmd.line_number, bindings.now().source};
        const std::vector<std::string> line = {".OPTIONS", setting.text()};
        if (const auto unknown = parse_options_directive(line, state); !unknown.empty()) {
            if (option) {
                spdlog::warn("{}: unknown option {}", cmd.raw_command, setting.name);
            } else {
                spdlog::info("SET: {}", setting.text());
            }
            continue;
        }
        const auto name = util::to_lower_copy(setting.name);
        if (name == "temp") continue;
        // The reader takes these two before the elements
        if ((name == "tnom" || name == "wnflag") && !safe_stod(setting.value.value_or(""), name)) continue;
        lines += fmt::format("{} {}\n", line[0], line[1]);
    }
    const auto temperature = config.temperature_explicitly_set ? std::optional(config.temperature) : std::nullopt;
    if (!lines.empty() || temperature) bindings.change_options(lines, temperature, cmd);
}

// What a command makes of the order of the commands behind it
struct Flow {
    enum class Kind {
        NEXT,      // the next one
        BREAK,     // leaves `count` loops
        CONTINUE,  // the next pass of the loop `count` - 1 loops around this one
        JUMP,      // goes on at the command `count`, a label
        LEAVE      // the end of the block
    };
    Kind kind = Kind::NEXT;
    std::size_t count = 0;
};

// The labels that a goto can reach: those of the blocks around it, each branch of
// an if for itself, from the innermost out, as in ngspice-47 (run 2026-12-27)
class Labels {
public:
    explicit Labels(const std::vector<ControlCommand>& commands) : commands_(commands), around_(commands.size(), kOutside) {
        std::size_t block = kOutside;  // the command that opens it
        for (std::size_t k = 0; k < commands.size(); ++k) {
            const auto type = commands[k].type;
            const bool closes = type == ControlCommandType::END || type == ControlCommandType::ELSE;
            if (closes && block != kOutside) block = around_[block];
            around_[k] = block;
            if (opens_control_block(type) || type == ControlCommandType::ELSE) block = k;
        }
    }

    std::optional<std::size_t> from(std::size_t command, const std::string& name) const {
        for (auto block = around_[command];; block = around_[block]) {
            for (std::size_t k = 0; k < commands_.size(); ++k) {
                if (around_[k] == block && commands_[k].type == ControlCommandType::LABEL && !commands_[k].args.empty() &&
                    util::equals_icase(commands_[k].args.front(), name)) return k;
            }
            if (block == kOutside) return std::nullopt;
        }
    }

    /// The end of the outermost block around a command, or the command outside of blocks
    std::size_t end_of_blocks(std::size_t command) const {
        if (around_[command] == kOutside) return command;
        while (command < commands_.size() && (around_[command] != kOutside || commands_[command].type != ControlCommandType::END)) ++command;
        return command;
    }

private:
    static constexpr std::size_t kOutside = std::numeric_limits<std::size_t>::max();
    const std::vector<ControlCommand>& commands_;
    std::vector<std::size_t> around_;  // the block of each command
};

// The number of loops that break and continue name: the digits that begin the first
// argument, as in ngspice-47, or nothing when it has no effect
static std::optional<std::size_t> loops_to_leave(const ControlCommand& cmd, const char* name) {
    if (cmd.args.empty()) return 1;
    std::size_t levels = 0;
    const auto& token = cmd.args.front();
    if (std::from_chars(token.data(), token.data() + token.size(), levels).ec == std::errc::result_out_of_range) {
        levels = std::numeric_limits<std::size_t>::max();
    }
    if (cmd.args.size() > 1) spdlog::warn("{} ignores arguments after '{}'", name, token);
    if (levels > 0) return levels;
    spdlog::warn("{} with zero levels has no effect", name);
    return std::nullopt;
}

// The passes of a while or dowhile, and the jumps back of a goto
constexpr int kMostPasses = 10000;

// Read selected commands at every nesting depth with the same analysis and variable state.
static Flow execute_commands_range(
    const std::vector<ControlCommand>& commands,
    size_t start, size_t limit, size_t depth,
    ControlBindings& bindings, const Labels& labels, std::map<std::size_t, int>& jumps_back)
{
    // One pass of a loop. Returns whether it goes on; what leaves it is in `leaving`
    Flow leaving;
    auto execute_loop_body = [&](size_t opener, size_t end) {
        for (const auto& [name, value] : bindings.variables) {
            bindings.evaluator().set_variable(name, value);
        }
        leaving = execute_commands_range(commands, opener + 1, end, depth + 1, bindings, labels, jumps_back);
        if (leaving.kind != Flow::Kind::BREAK && leaving.kind != Flow::Kind::CONTINUE) return leaving.kind == Flow::Kind::NEXT;
        if (--leaving.count > 0) return false;
        const bool next = leaving.kind == Flow::Kind::CONTINUE;
        leaving = {};
        return next;
    };

    auto request_analysis = [&](const std::string& directive, const ControlCommand& cmd,
                                const char* print_target = nullptr) {
        auto args = cmd.args;
        if (!bindings.expand_arguments(args)) return;
        const bool measures = directive == ".MEAS";
        auto& netlist = measures ? bindings.with_results() : bindings.now();
        const auto measured = netlist.config.measures.size();
        const auto* plot = measures && !args.empty() ? bindings.plot_to_measure(args.front()) : nullptr;
        const bool own_x = plot && (ControlBindings::has_names(*plot) || bindings.scales.contains(plot->name));
        if (plot) {
            try {
                const auto read = measured_waveforms(bindings, args, *plot);
                if (!read) return;
                args = *read;
                bindings.write_values_of_measures(*plot, args, own_x);
            } catch (const std::runtime_error& e) {
                spdlog::warn("{}: {}; left out", cmd.raw_command, e.what());
                return;
            }
        } else if (measures && !args.empty() && util::equals_icase(args.front(), "sp")) {
            spdlog::warn("{}: there is no sp or fft before it; left out", cmd.raw_command);
            return;
        }
        if (own_x) {
            auto& own = bindings.request_of(*plot).measures;
            const auto before = own.size();
            std::swap(netlist.config.measures, own);
            run_control_analysis(directive, args, {cmd.line_number, netlist.source}, netlist.evaluator, netlist.config, *netlist.circuit, netlist.alterations);
            std::swap(netlist.config.measures, own);
            if (own.size() > before) {
                const auto chosen = bindings.scales.find(plot->name);
                own.back().over = chosen != bindings.scales.end() ? chosen->second
                                : before > 0 ? own.front().over : std::make_shared<WaveformScale>(bindings.result_of(*plot).own_scale());
                bindings.take_name_of_variable(*plot, own.back().name);
            }
            return;
        }
        if (!run_control_analysis(directive, args, {cmd.line_number, netlist.source}, netlist.evaluator, netlist.config, *netlist.circuit,
                                  netlist.alterations)) return;
        if (plot && netlist.config.measures.size() > measured) {
            const auto name = netlist.config.measures.back().name;
            bindings.give_measures(*plot, measured);
            bindings.take_name_of_variable(*plot, name);
        }
        if (!measures) bindings.begin_plot();
        if (print_target) bindings.last_analysis = print_target;
    };

    size_t next_compound = start;
    size_t i = start;
    // Behind a loop: at its end, or at the label of a goto in it that stands here.
    // Returns whether these commands end too
    const auto leave = [&](size_t end) {
        i = end;
        if (leaving.kind == Flow::Kind::NEXT) return false;
        if (leaving.kind != Flow::Kind::JUMP || leaving.count < start || leaving.count >= limit) return true;
        i = leaving.count;
        leaving = {};
        return false;
    };
    for (; i < limit; ++i) {
        const auto& cmd = commands[i];
        if (depth == 0 && i >= next_compound && opens_control_block(cmd.type)) {
            next_compound = bindings.capture_repeat_counts(commands, i, limit);
        }

        switch (cmd.type) {
            case ControlCommandType::IF: {
                bool selected = false;
                if (cmd.args.empty()) {
                    spdlog::warn("IF command missing condition: {}", cmd.raw_command);
                } else {
                    auto condition = fmt::format("{}", fmt::join(cmd.args, " "));
                    try {
                        selected = bindings.expand(condition) &&
                                   bindings.evaluate(condition) != 0.0;
                        spdlog::info("IF: condition='{}' evaluated to {}", condition, selected);
                    } catch (const std::exception& e) {
                        spdlog::error("IF condition evaluation failed: {}", e.what());
                    }
                }

                if (!selected) {
                    const int target = find_matching_block_end(commands, i, limit, true);
                    if (target != -1) {
                        i = static_cast<size_t>(target);
                    } else {
                        spdlog::error("IF command without matching END: {}", cmd.raw_command);
                    }
                }
                break;
            }

            case ControlCommandType::ELSE: {
                // ELSE command: skip to END (reached when IF condition was true)
                int end_index = find_matching_block_end(commands, i, limit, false);
                if (end_index != -1) {
                    i = static_cast<size_t>(end_index);
                    spdlog::debug("ELSE: Skipping to END at index {}", i);
                } else {
                    spdlog::error("ELSE command without matching END");
                }
                break;
            }

            case ControlCommandType::END: {
                // END command: do nothing (block terminator)
                spdlog::debug("END command reached");
                break;
            }

            case ControlCommandType::ECHO:
                echo(bindings, cmd);
                break;

            case ControlCommandType::LET: {
                // Let command: variable assignment
                // Format: let <var> = <expression>
                if (cmd.args.size() >= 3 && cmd.args[1] == "=") {
                    std::string var_name = cmd.args[0];
                    // v{$run}, p[1] and p[1:2]
                    if (std::string name = var_name.substr(0, var_name.find('[')); name.contains('$')) {
                        const auto written = name.size();
                        if (!bindings.expand(name)) break;
                        var_name.replace(0, written, name);
                    }
                    const auto bracket = var_name.find('[');
                    std::string index = bracket == std::string::npos ? "" : util::trim_copy(var_name.substr(bracket));
                    if (!index.empty() && (index.size() < 3 || index.back() != ']' || !bindings.expand(index))) {
                        spdlog::warn("Invalid LET command syntax: {}", cmd.raw_command);
                        break;
                    }

                    auto expression = fmt::format("{}", fmt::join(cmd.args.begin() + 2, cmd.args.end(), " "));
                    if (!bindings.expand(expression)) break;
                    try {
                        const auto result = bindings.evaluate_any(expression);
                        const ControlBindings::PlotOfName plot(bindings, var_name);
                        if (!index.empty()) {
                            bindings.assign_points(util::trim_copy(var_name.substr(0, var_name.find('['))),
                                                   index.substr(1, index.size() - 2), result);
                            spdlog::info("LET: {} = {}", var_name, expression);
                            break;
                        }
                        if (result.waveform) {
                            bindings.assign_waveform(var_name, result);
                            spdlog::info("LET: {} = {} ({} points)", var_name, expression, result.waveform->values.size());
                            break;
                        }
                        bindings.assign_number(var_name, *result.number);
                        spdlog::info("LET: {} = {} (evaluated: {})", var_name, expression, printed(*result.number, "{}"));
                    } catch (const std::exception& e) {
                        spdlog::error("LET command failed for '{}': {}", var_name, e.what());
                    }
                } else {
                    spdlog::warn("Invalid LET command syntax: {}", cmd.raw_command);
                }
                break;
            }

            case ControlCommandType::PRINT:
                print_signals(bindings, cmd);
                break;

            // The analysis commands mean what their directives mean: dc, ac,
            // disto and tran are read by the parsers of .DC, .AC, .DISTO and .TRAN
            // (run_control_analysis), op asks for the operating point as .OP
            // does. Each is run in its place, with its print and measure
            // commands.
            case ControlCommandType::DC:
                request_analysis(".DC", cmd, "dc");
                break;
            case ControlCommandType::AC:
                request_analysis(".AC", cmd, "ac");
                break;
            case ControlCommandType::TRAN:
                request_analysis(".TRAN", cmd, "tran");
                break;
            case ControlCommandType::OP: {
                auto& config = bindings.now().config;
                config.op_requested = true;
                config.control_sweeps.order.push_back(
                    {AnalysisRequest::Kind::OP, config.output.print_op_signals.size(), 1, bindings.now().alterations.size()});
                bindings.begin_plot();
                bindings.last_analysis = "op";
                break;
            }

            case ControlCommandType::TF:
                request_analysis(".TF", cmd, "tf");
                break;

            case ControlCommandType::NOISE:
                request_analysis(".NOISE", cmd, "noise");
                break;

            case ControlCommandType::DISTO:
                request_analysis(".DISTO", cmd, "disto");
                break;

            case ControlCommandType::PZ:
                request_analysis(".PZ", cmd, "pz");
                break;

            case ControlCommandType::SP:
                request_analysis(".SP", cmd, "sp");
                break;

            case ControlCommandType::SENS:
                request_analysis(".SENS", cmd, "sens");
                break;

            case ControlCommandType::MEAS:
                // meas <analysis> <name> <measure>: read as a .MEASURE line
                request_analysis(".MEAS", cmd);
                break;

            case ControlCommandType::ALTER:
                alter_control_device(cmd.args, bindings);
                break;

            case ControlCommandType::ALTERMOD:
                alter_model(bindings, cmd);
                break;

            case ControlCommandType::ALTERPARAM:
                alter_parameter(bindings, cmd);
                break;

            case ControlCommandType::RESET:
                spdlog::info("RESET: reading the netlist again");
                bindings.reset(cmd.line_number);
                break;

            case ControlCommandType::RUN:
                // The analyses of the netlist's lines, here
                if (auto& netlist = bindings.now(); netlist.lines.run(netlist.config, netlist.alterations.size())) {
                    bindings.begin_plot();
                    bindings.last_analysis.clear();  // print adds to every table
                } else {
                    spdlog::warn("run: the netlist has no analysis line");
                }
                break;

            case ControlCommandType::PLOT:
                spdlog::info("PLOT command recognized (not executed in this phase)");
                break;

            case ControlCommandType::SET:
            case ControlCommandType::UNSET:
            case ControlCommandType::OPTION:
                change_settings(bindings, cmd);
                break;

            case ControlCommandType::DEFINE:
            case ControlCommandType::UNDEFINE:
            case ControlCommandType::SETSEED:
                change_functions(bindings, cmd);
                break;

            case ControlCommandType::SAVE:
                save_signals(bindings, cmd);
                break;

            case ControlCommandType::LINEARIZE:
                linearize(bindings, cmd);
                break;

            case ControlCommandType::SETSCALE:
                set_scale(bindings, cmd);
                break;

            case ControlCommandType::SETTYPE:
                set_quantity(bindings, cmd);
                break;

            case ControlCommandType::FFT:
            case ControlCommandType::PSD:
            case ControlCommandType::SPEC:
                add_spectrum(bindings, cmd);
                break;

            case ControlCommandType::FOURIER:
                print_fourier(bindings, cmd);
                break;

            case ControlCommandType::SETPLOT:
                choose_plot(bindings, cmd.args);
                break;

            case ControlCommandType::COMPOSE:
                compose(bindings, cmd);
                break;

            case ControlCommandType::STRCMP:
                compare_texts(bindings, cmd);
                break;

            case ControlCommandType::DISPLAY:
                display(bindings, cmd);
                break;

            case ControlCommandType::DESTROY:
                destroy_plots(bindings, cmd);
                break;

            case ControlCommandType::UNLET:
                forget_variables(bindings, cmd);
                break;

            case ControlCommandType::WRDATA:
            case ControlCommandType::WRITE:
                request_data_file(bindings, cmd);
                break;

            case ControlCommandType::FOREACH: {
                // FOREACH command: foreach <var> <value1> <value2> ...
                if (cmd.args.size() < 2) {
                    spdlog::warn("FOREACH command requires at least 2 arguments: {}", cmd.raw_command);
                    break;
                }

                std::string loop_var = cmd.args[0];

                // Find matching END
                int end_index = find_matching_block_end(commands, i, limit, false);
                if (end_index == -1) {
                    spdlog::error("FOREACH command without matching END: {}", cmd.raw_command);
                    break;
                }

                // Snapshot the expanded list before the body can change its names.
                std::vector<std::string> values;
                for (auto it = cmd.args.begin() + 1; it != cmd.args.end(); ++it) {
                    std::vector<std::string> words{*it};
                    if (bindings.expand_arguments(words)) std::ranges::move(words, std::back_inserter(values));
                }
                spdlog::info("FOREACH: var={}, values={}", loop_var, values.size());

                // Execute loop body for each value
                for (const auto& value_str : values) {
                    try {
                        bind_foreach_word(bindings, loop_var, value_str);
                        if (!execute_loop_body(i, static_cast<size_t>(end_index))) break;
                    } catch (const ParseError&) {
                        throw;
                    } catch (const std::exception& e) {
                        spdlog::error("FOREACH iteration failed for value '{}': {}", value_str, e.what());
                    }
                }

                if (leave(static_cast<size_t>(end_index))) return leaving;
                break;
            }

            case ControlCommandType::WHILE:
            case ControlCommandType::DOWHILE: {
                const bool post_test = cmd.type == ControlCommandType::DOWHILE;
                const char* name = post_test ? "DOWHILE" : "WHILE";
                if (cmd.args.empty()) {
                    spdlog::warn("{} command requires a condition: {}", name, cmd.raw_command);
                    break;
                }

                const auto condition = fmt::format("{}", fmt::join(cmd.args, " "));

                // Find matching END
                int end_index = find_matching_block_end(commands, i, limit, false);
                if (end_index == -1) {
                    spdlog::error("{} command without matching END: {}", name, cmd.raw_command);
                    break;
                }

                spdlog::info("{}: condition={}", name, condition);

                // Execute while loop (with maximum iteration limit for safety)
                int iteration = 0;

                while (iteration < kMostPasses) {
                    try {
                        // DOWHILE enters the body once before evaluating its condition.
                        if (!post_test || iteration > 0) {
                            auto current = condition;
                            if (!bindings.expand(current) ||
                                bindings.evaluate(current) == 0.0) break;
                        }

                        spdlog::debug("  {} iteration {}", name, iteration);

                        if (!execute_loop_body(i, static_cast<size_t>(end_index))) break;

                        iteration++;
                    } catch (const ParseError&) {
                        throw;
                    } catch (const std::exception& e) {
                        spdlog::error("{} iteration {} failed: {}", name, iteration, e.what());
                        break;
                    }
                }

                if (iteration >= kMostPasses) {
                    spdlog::warn("{} loop exceeded maximum iterations ({})", name, kMostPasses);
                }

                if (leave(static_cast<size_t>(end_index))) return leaving;
                break;
            }

            case ControlCommandType::REPEAT: {
                // REPEAT command: repeat <count>
                if (cmd.args.empty()) {
                    spdlog::warn("REPEAT command requires a count: {}", cmd.raw_command);
                    break;
                }

                const int end_index = find_matching_block_end(commands, i, limit, false);
                if (end_index == -1) {
                    spdlog::error("REPEAT command without matching END: {}", cmd.raw_command);
                    break;
                }
                const auto captured = bindings.repeat_counts.find(i);
                const int repeat_count = captured != bindings.repeat_counts.end()
                    ? captured->second : safe_stoi(cmd.args[0], "REPEAT").value_or(0);
                if (repeat_count < 0) {
                    spdlog::warn("REPEAT count must be nonnegative: {}", cmd.args[0]);
                }

                spdlog::info("REPEAT: count={}", repeat_count);

                // Execute repeat loop
                for (int iteration = 0; iteration < repeat_count; ++iteration) {
                    try {
                        spdlog::debug("  REPEAT iteration {}/{}", iteration + 1, repeat_count);

                        if (!execute_loop_body(i, static_cast<size_t>(end_index))) break;
                    } catch (const ParseError&) {
                        throw;
                    } catch (const std::exception& e) {
                        spdlog::error("REPEAT iteration {} failed: {}", iteration, e.what());
                        break;
                    }
                }

                if (leave(static_cast<size_t>(end_index))) return leaving;
                break;
            }

            case ControlCommandType::BREAK:
                if (const auto levels = loops_to_leave(cmd, "BREAK")) {
                    if (*levels > depth) spdlog::warn("BREAK requests {} levels at loop depth {}", *levels, depth);
                    if (depth > 0) return {Flow::Kind::BREAK, std::min(*levels, depth)};
                }
                break;

            case ControlCommandType::CONTINUE:
                // Out of all loops, when there are not so many, as in ngspice-47
                if (const auto levels = loops_to_leave(cmd, "CONTINUE")) {
                    if (*levels <= depth) return {Flow::Kind::CONTINUE, *levels};
                    spdlog::warn("CONTINUE requests {} levels at loop depth {}", *levels, depth);
                    if (depth > 0) return {Flow::Kind::BREAK, depth};
                }
                break;

            case ControlCommandType::LABEL:
                if (cmd.args.empty()) spdlog::warn("{}: a label needs a name", cmd.raw_command);
                break;

            case ControlCommandType::GOTO: {
                auto args = cmd.args;
                if (!bindings.expand_arguments(args)) break;
                if (args.size() != 1) {
                    spdlog::error("{}: goto takes the name of one label", cmd.raw_command);
                    break;
                }
                auto label = labels.from(i, args.front());
                if (!label) {
                    // Behind the blocks around it, as in ngspice-47
                    label = labels.end_of_blocks(i);
                    spdlog::error("{}: there is no label {} {}", cmd.raw_command, args.front(),
                                  *label == i ? "outside of the blocks" : "in the blocks around it, which end here");
                    if (*label == i) break;
                }
                if (*label < i && ++jumps_back[i] > kMostPasses) {
                    spdlog::warn("{} exceeded maximum iterations ({})", cmd.raw_command, kMostPasses);
                    break;
                }
                leaving = {Flow::Kind::JUMP, *label};
                if (leave(i)) return leaving;
                break;
            }

            case ControlCommandType::QUIT:
                // quit and exit end the block: ngspice leaves here, so what
                // follows is not read. The requests before it run, and the
                // directives of the netlist, whatever the block holds.
                spdlog::info("QUIT: the rest of the .CONTROL block is skipped");
                return {Flow::Kind::LEAVE};

            case ControlCommandType::LOAD:
                load_files(bindings, cmd);
                break;

            case ControlCommandType::WRS2P:
                request_touchstone_file(bindings, cmd);
                break;

            default:  // the reading of the command has given the warning
                break;
        }
    }
    return {};
}

// The commands of the .CONTROL block of readings.front(). Each reset adds a reading
// by `read`; the variables of the block are in the last.
void execute_control_commands(std::vector<std::unique_ptr<ControlledNetlist>>& readings, const NetlistReader& read)
{
    auto& control_block = readings.front()->config.control_block.value();
    if (!control_block.enabled || control_block.commands.empty()) {
        return;
    }

    spdlog::info("Executing .CONTROL block with {} commands", control_block.commands.size());
    ControlBindings bindings{.readings = readings, .read = read, .variables = control_block.variables};

    try {
        std::map<std::size_t, int> jumps_back;
        execute_commands_range(control_block.commands, 0, control_block.commands.size(), 0, bindings,
                               Labels(control_block.commands), jumps_back);
    } catch (const ControlBindings::CommandsEnd&) {
        spdlog::debug("The commands end before the block does");
    }
    bindings.now().config.control_sweeps.first_text = std::move(bindings.first_text);
    bindings.now().config.control_sweeps.first_files = std::move(bindings.first_files);
    if (readings.size() > 1) bindings.now().config.control_block->variables = control_block.variables;
    spdlog::info(".CONTROL block execution complete");
}

} // namespace kirimaspice::parser
