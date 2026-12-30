// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Variables, plots and analysis requests shared by the commands of one block.
#pragma once

#include "control_commands.hpp"
#include "control_functions.hpp"
#include "control_results.hpp"
#include "control_words.hpp"
#include "kirimaspice/solvers/spectrum.hpp"
#include "kirimaspice/util/string_utils.hpp"

#include <fmt/format.h>
#include <algorithm>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace kirimaspice::parser {

// Preserve the first spelling in the public variable map. ExprTk and
// the control language treat different cases as the same numeric name.
inline auto find_control_name(auto& values, const std::string& name) {
    const auto exact = values.find(name);
    if (exact != values.end()) return exact;
    return std::find_if(values.begin(), values.end(), [&](const auto& entry) {
        return util::equals_icase(entry.first, name);
    });
}

void assign_control_value(std::map<std::string, Real>& variables,
                          parser::ExpressionEvaluator& evaluator,
                          const std::string& name, Real value);
std::string printed(const CommandValue& number, fmt::string_view format);

// ngspice-47 keeps the words of set and foreach ($name) separate from let scalars ($&name).
// Scalars first assigned before an analysis belong to the constant plot. A
// scalar first assigned on an analysis plot lasts until the next analysis.
// All of them, the set variables and the plots outlast a reset (run 2026-12-26).
// A measure of an analysis is a scalar of its plot.
struct ControlBindings {
    ControlBindings(std::vector<std::unique_ptr<ControlledNetlist>>& netlists, const NetlistReader& reader,
                    std::map<std::string, Real>& scalars)
        : readings(netlists), read(reader), variables(scalars) {}

    // The netlist as read at first and by each reset and option: the commands work on the last
    std::vector<std::unique_ptr<ControlledNetlist>>& readings;
    const NetlistReader& read;
    std::vector<AlteredParameter> altered;  // for the next reset
    ReadingChanges changes;                 // of the last reading
    ControlledNetlist& now() const { return *readings.back(); }
    ExpressionEvaluator& evaluator() const { return now().evaluator; }

    // The reading with the results that print and meas take: that of the last analysis
    std::size_t measured = 0;
    bool on_analysis_plot = false;
    ControlledNetlist& with_results() const { return on_analysis_plot ? *readings[measured] : now(); }

    std::map<std::string, Real>& variables;  // of let and foreach, as they are written: the real ones
    std::map<std::string, ControlWords> words;  // of set and foreach, by their names in upper case
    std::map<std::string, CommandValue> constants;  // from before the first analysis: they outlast every one
    std::map<std::string, std::shared_ptr<const ComputedWaveform>> constant_waveforms;  // a name is in one of the two
    // The last complex numbers of let, by their names in upper case: a name is
    // in here or in `variables`
    std::map<std::string, Complex> complex_numbers;
    // What let has assigned on each plot, by its name and theirs in upper case
    struct PlotVariables {
        std::map<std::string, CommandValue> scalars;
        std::map<std::string, std::shared_ptr<const ComputedWaveform>> waveforms;
        std::set<std::string> measured_constants;  // measures whose values `constants` holds
    };
    std::map<std::string, PlotVariables> plot_variables;
    std::map<size_t, int> repeat_counts;
    std::string last_analysis;  // Target of an unqualified print command

    // The results of the analyses so far under the names that ngspice-47 gives
    // its plots: one number for all kinds, which goes on when a name is taken
    // (run 2026-12-25: tran1, then op, ac, noise twice: op1, ac1, noise1, noise2)
    struct Plot {
        std::string name;
        std::optional<AnalysisRequest::Kind> kind;  // none: that of setplot new, which has variables only
        std::size_t nth;      // among the requests of its kind
        std::size_t reading;  // in this one of the readings
        std::vector<std::string> signals = {};  // its `all`, when that is not every signal of the circuit
        std::optional<std::string> type = {}, title = {};  // of set curplotname= and curplottitle=
        std::size_t part = 0;  // of an analysis with several: 0 the densities of a noise and 1 its totals
    };
    static constexpr const char* kConstants = "const";  // the plot before the first analysis
    std::vector<Plot> plots;
    std::map<AnalysisRequest::Kind, std::size_t> named;  // the requests of the last reading that have a name
    int plot_number = 1;
    std::optional<Plot> current;  // that wrdata and write write from: the last, or that of setplot
    // By the set commands so far
    DataFileRequest file_format;
    solvers::SpectrumWindow window;
    mutable CommandFunctions functions;  // of define, and of the random numbers, which each call draws
    static constexpr std::string_view kGridVariables[] = {"LIN-TSTART", "LIN-TSTOP", "LIN-TSTEP"};
    static constexpr int kFourierLines = 10;
    int fourier_lines = kFourierLines;  // of a table of fourier, with the mean: 9 harmonics
    std::map<std::filesystem::path, std::size_t> files;  // DataFileRequest::file by the names of the files
    std::size_t files_begun = 0;
    std::map<std::filesystem::path, std::vector<std::string>> plots_of_files;  // which wrdata and write write to them

    bool lines_with_phase = has_lines_with_phase(now().config);  // vp(b) in .PRINT or .MEASURE, without a message so far
    static bool has_lines_with_phase(const SimulationConfig& config);

    // Gives the commands their current plot again, after one that has taken others
    struct CurrentPlot {
        std::optional<Plot>& current;
        std::optional<Plot> before = current;
        ~CurrentPlot() { current = std::move(before); }
    };

    // let tran1.p=... and unlet tran1.p: the plot of the name is the current one meanwhile, and
    // const for const.p. The name loses the plot.
    struct PlotOfName {
        ControlBindings& bindings;
        CurrentPlot restore{bindings.current};
        PlotOfName(ControlBindings& all, std::string& name) : bindings(all) {
            const auto dot = std::string_view(name).substr(0, name.find('[')).find('.');
            if (dot == std::string::npos) return;
            const auto plot = name.substr(0, dot);
            const auto* named = bindings.plot_named(plot);
            if (!named && !util::equals_icase(plot, kConstants)) throw std::runtime_error(bindings.no_plot(plot));
            bindings.elsewhere = named && !(bindings.current && bindings.current->name == named->name);
            bindings.current = named ? std::optional(*named) : std::nullopt;
            name.erase(0, dot + 1);
        }
        ~PlotOfName() { bindings.elsewhere = false; }
    };
    bool elsewhere = false;  // the variable is for another plot: its bare name keeps what it means here

    std::vector<std::string> saved;          // by the command save since the last reset
    mutable std::set<std::string> ambiguous;  // names of a parameter and of a node, with a warning

    // By the names of their plots, those that the commands since the last analysis have read
    mutable std::map<std::string, PlotResult> results;
    std::string first_text;  // of print and echo before the first analysis
    std::vector<DataFileRequest> first_files;

    void assign_scalar(const std::string& name, const CommandValue& value);

    // Whether let assigns the name in the constant plot: before the first analysis, and one from there
    bool is_for_constants(const std::string& key) const { return !current || (!elsewhere && is_constant(key)); }

    bool is_constant(const std::string& key) const { return constants.contains(key) || constant_waveforms.contains(key); }

    bool is_measured_constant(const Plot& plot, const std::string& key) const;

    // The new measure of a plot takes the place of the variable with its name,
    // as in ngspice-47 (run 2026-12-26). One from before the first analysis gets
    // the value and keeps it behind the next analysis; any other ends with the
    // plot. After a measure that fails, the variable has its old value again
    // behind the next analysis.
    void take_name_of_variable(const Plot& plot, const std::string& name);

    // let p=v(a)*i(V1), let w=v(b)[2,4], let r=vector(5). A number of that name
    // from before ends. As in ngspice-47 (run 2026-12-26), a name from before the
    // first analysis outlasts every one, whatever it gets: let p=0, then let p=v(a).
    // Its waveform keeps the scale of its plot.
    void assign_waveform(const std::string& name, const CommandResult& value);

    // A waveform with the points of its plot as its own, for a plot that has none
    ComputedWaveform with_scale(const CommandResult& value, const std::string& plot) const;

    void keep_waveform(const std::string& key, std::shared_ptr<const ComputedWaveform> waveform, bool constant);

    // let p[1]=7 and let p[1:2]=v(b)[3,4], as in ngspice-47 (run 2026-12-26): the
    // points are there, and as many as the values. The results of an analysis
    // stay as they are, which ngspice overwrites. What print and wrdata have
    // taken before keeps its values.
    void assign_points(const std::string& name, const std::string& index, const CommandResult& value);

    // The points of p[1] and p[1:2], of `points`
    std::pair<std::size_t, std::size_t> points_named(const std::string& name, const std::string& index, std::size_t points) const;

    std::shared_ptr<const ComputedWaveform> waveform_variable(const std::string& key, const std::string& plot) const;

    // By the names of their plots: what setscale has put in place of their scales, and the
    // quantities of settype by the names of the signals in upper case
    std::map<std::string, std::shared_ptr<const WaveformScale>> scales;
    std::map<std::string, std::map<std::string, std::string>> quantities;
    void choose_scale(const Plot& plot, std::shared_ptr<const WaveformScale> scale);
    std::optional<std::string> chosen_quantity(const std::string& plot, const std::string& signal) const;

    // That of the current plot, or else from before the first analysis
    std::shared_ptr<const ComputedWaveform> waveform_named(const std::string& key) const;

    // let x=h[3]
    void assign_number(const std::string& name, const CommandValue& value);

    // The variable of let or foreach is no real number any more: its name is
    // that of the parameter of the netlist again, if there is one
    void forget_number(const std::string& name);

    // A scalar of let or a measure, as $&name reads it
    std::optional<CommandValue> scalar_value(const std::string& key) const;

    // One of a plot
    std::optional<CommandValue> scalar_of(const Plot& plot, const std::string& key) const;

    // The request of a plot
    AnalysisRequest& request_of(const Plot& plot) const;

    // The measures of a plot, those of the .MEASURE lines among them
    std::vector<MeasureConfig> measures(const Plot& plot) const;
    // A measure names others among those with an x of their own (MeasureConfig::over), or
    // among those without. The names of the others give way to their values here.
    void write_values_of_measures(const Plot& plot, std::vector<std::string>& args, bool own_x) const;

    // With those that have an x of their own
    std::vector<MeasureConfig> every_measure(const Plot& plot) const;

    bool has_measure(const std::string& name, const Plot& plot) const;
    bool has_measure(const std::string& name) const { return current && has_measure(name, *current); }

    // Thrown where the commands end because an analysis that they need has
    // failed, which the program reports when it comes to it, or because they
    // are run again for each value of a .STEP. It is no std::exception, which
    // ends one command only.
    struct CommandsEnd {};

    // Whether the results of the plot have names of their own (solvers::named_results),
    // and are no signals of the circuit
    static bool has_names(const Plot& plot);

    // The result of a plot. The first command that needs it runs the analysis;
    // the program writes the output of it later, with the same result.
    const PlotResult& result_of(const Plot& plot) const;

    // The plot with a result of this name: the given one, or behind noise also the other of
    // its two, for which ngspice-47 needs setplot noise1. Null when they have none.
    const Plot* plot_with_result(const Plot& plot, const std::string& name) const;

    // The same for a signal, or for the names in an expression: db(onoise_spectrum)
    const Plot* plot_with_names_of(const Plot& plot, const std::string& signal) const;

    // onoise_total, r1 of sens or pole(1), also behind the name of a plot: a result that has a name of its own
    std::optional<CommandResult> named_result(const std::string& name) const;

    // The same for what looks like the call of a function
    std::optional<CommandResult> result_with_brackets(const std::string& call) const;

    // One of print line, display and such: a result that has this name, or a signal, variable or expression
    CommandResult value_of_signal(const std::string& signal) const;

    // An expression with the nodes written as voltages, or a name that nothing has
    CommandResult evaluate_signal(const std::string& signal) const;

    static std::string several_points(const std::string& name, const ComputedWaveform& waveform);

    const PlotResult& result() const;

    // That of a meas command: the current one, or the last of its analysis among
    // those of the same reading
    const Plot* plot_to_measure(const std::string& analysis) const;

    // Whether the points of a plot of load are those of the analysis
    bool is_loaded(const Plot& plot, const std::string& analysis) const;

    const Plot* plot_named(const std::string& name) const;
    const PlotResult& result_named(const std::string& name) const;
    std::string no_plot(const std::string& name) const;

    ExpressionSources sources() const;

    // What let or meas gave the name: on the current plot, before the first
    // analysis, or as p of dc1.p on that plot. A bare name also reads the
    // scalars of the plots before.
    std::optional<CommandResult> variable(const std::string& name) const;

    // The constants of ngspice in these commands alone, when nothing else has the name
    inline static const std::map<std::string, Real> kConstantValues = {
        {"C", 299792458.0}, {"KELVIN", -273.15}, {"ECHARGE", 1.602176634e-19}, {"BOLTZ", 1.380649e-23}, {"PLANCK", 6.62607015e-34},
        {"YES", 1.0}, {"TRUE", 1.0}, {"NO", 0.0}, {"FALSE", 0.0}, {"PI", std::numbers::pi}, {"E", std::numbers::e}};
    std::optional<Real> constant_named(const std::string& name) const;

    // const.pi, const.p of let before the first analysis
    static bool names_constant(const std::string& name);

    // i, when no variable and no parameter has this name
    bool is_imaginary_unit(const std::string& name) const;

    // The last plot that has a waveform of this name
    const Plot* plot_with_waveform(const std::string& key) const;

    // Whether the expression needs more than the last numbers of let and the netlist
    bool reads_results(const ExpressionNames& names) const;

    // A complex number, by the name of its variable or as i
    bool names_complex(const ExpressionNames& names) const;

    // Behind setplot a number of that plot is not the last one of its name
    bool names_scalar_of_plot(const ExpressionNames& names) const;

    // time of a transient, and frequency of the analyses and spectra over it
    bool is_scale(const Plot& plot, const std::string& name) const;
    bool names_scale(const ExpressionNames& names) const;

    // The expression with b as v(b) for each node of the circuit, as ngspice-47
    // names the voltages of its plots (run 2026-12-27); tran1.b too. A
    // variable, a measure and the scale stand before a node or a named result of the
    // same name, and in an expression a parameter does, with a warning: ngspice does not read
    // parameters. `signal`: where one name alone, b or b[3], can be a signal only.
    std::string with_node_names(const std::string& expression, bool signal) const;

    // Whether the name is one of let, meas, foreach or the scale of the plot.
    // `bare`: without the name of the plot, so that those from before it count
    bool has_value(const Plot& plot, const std::string& name, bool bare) const;

    // A node of the circuit with its subcircuits, which are expanded for the analysis only
    bool has_node(const Plot& plot, const std::string& name) const;

    // A waveform or a measure, by its name or with that of its plot
    bool names_waveform(const ExpressionNames& names) const;

    // An expression of let
    CommandResult evaluate_any(const std::string& given) const;

    // One of if, while, dowhile and alter
    Real evaluate(const std::string& given) const;

    // An expression of the numbers of let and the netlist
    Real number_of(const std::string& expression) const;

    // What a signal of print, wrdata or write is for the output of the current plot:
    // its text, when the program reads it there, or else what it gives here
    struct Column {
        std::string signal;                   // empty for one number, and for points with a scale of their own
        std::optional<CommandValue> number;
        std::shared_ptr<const ComputedWaveform> own{};  // v(b)[2,4], vector(5), and those of a plot with names
        bool reference = false;               // the signal is one that reference() gives
    };
    Column column(const std::string& given, std::optional<AnalysisRequest::Kind> kind) const;

    // A waveform with all points of the current plot, over the scale of setscale
    std::shared_ptr<const ComputedWaveform> with_chosen_scale(std::shared_ptr<const ComputedWaveform> waveform) const;

    // vp(b) and ip(v1), also in an expression
    static bool names_phase(const std::string& expression);

    // 2*pi, and before the first analysis every expression of numbers and parameters.
    // Behind one, those without a constant of these commands are for its output.
    bool is_constant_expression(const ExpressionNames& names) const;

    // The signals with the `all` of a plot that has its own written out
    // or none but variables: all, unknown1.all and const.all
    void write_out_all(std::vector<std::string>& signals) const;

    // What let has assigned on a plot, in alphabetical order
    std::vector<std::string> variables_of(const std::string& plot) const;

    // The name for the lines of the current analysis, which gets the waveform
    std::string reference(std::shared_ptr<const ComputedWaveform> waveform) const;

    // The signals that print has added at the end of a list, from `before` on, go
    // to those of the current plot: behind setplot, analyses of its kind may follow it
    void give_signals(std::vector<std::string>& signals, std::size_t before) const;

    // The same for the measures, which the analyses of all kinds have in one list
    void give_measures(const Plot& plot, std::size_t before) const;

    template <class T>
    static void move_to(std::vector<T>& list, std::size_t from, std::size_t place) {
        const auto at = [&](std::size_t k) { return list.begin() + static_cast<std::ptrdiff_t>(k); };
        std::rotate(at(place), at(from), list.end());
    }

    // What print and echo write, behind the output of the analysis before them, or
    // in the file of `command`
    void write(const std::string& text, const ControlCommand* command = nullptr);

    // The request whose files are written with those of the plot: its own, and for a plot of
    // setplot new that of the last analysis so far
    AnalysisRequest& request_for_files(const Plot& plot) const;

    // DataFileRequest::file for one more command. One without appendwrite begins the file anew.
    std::size_t file_number(const std::string& path, bool append);

    // The reading of a plot, and the analyses that it has
    std::vector<AnalysisRequest>& requests_of(const Plot& plot) const;
    static std::size_t count(const std::vector<AnalysisRequest>& order, AnalysisRequest::Kind kind);

    // The names of the plots, in the order in which one run has them
    static constexpr std::pair<AnalysisRequest::Kind, const char*> kPlotNames[] = {
        {AnalysisRequest::Kind::AC, "ac"}, {AnalysisRequest::Kind::DC, "dc"}, {AnalysisRequest::Kind::OP, "op"},
        {AnalysisRequest::Kind::TRAN, "tran"}, {AnalysisRequest::Kind::PZ, "pz"}, {AnalysisRequest::Kind::TF, "tf"},
        {AnalysisRequest::Kind::DISTO, "disto"}, {AnalysisRequest::Kind::NOISE, "noise"}, {AnalysisRequest::Kind::SENS, "sens"},
        {AnalysisRequest::Kind::AC_SENS, "sens"}, {AnalysisRequest::Kind::SP, "sp"}, {AnalysisRequest::Kind::SPECTRUM, "sp"}};

    // After an analysis command or run has added its requests. The analyses
    // of one run are named, and the last of them taken, in ngspice's order.
    void begin_plot();

    // setplot and destroy: the plot that the commands read from here on, or none for the constants
    void take_plot(const std::optional<Plot>& plot);

    // setplot new
    void add_plot_of_variables();

    // As ngspice-47 calls them (run 2026-12-27): Operating Point, and the title of the netlist
    std::string type_of(const Plot& plot) const;
    // Those of all plots of its request
    std::vector<std::string> titles_of(const Plot& plot) const;
    std::string title_of(const Plot& plot) const;

    // destroy: the plot and its variables are gone, and its name is free. The output of its
    // analysis stays. Behind the current plot the one before it takes its place, as in ngspice-47.
    void destroy(const std::string& name);

    // unlet: whether the current plot, or before the first analysis the block, had the variable
    bool forget_variable(const std::string& name);

    std::string new_plot_name(const std::string& word);

    // linearize and fft: the plot of a result that is computed from that of
    // `source`, and becomes the current one. Its request stands behind those of
    // the same reading. signals: its `all`, or none for every signal.
    void add_derived_plot(const Plot source, AnalysisRequest::Kind kind, const char* word, std::size_t index,
                          solvers::RequestedAnalysis&& values, std::vector<std::string> signals);

    // load: the plot of results that are of no analysis of the netlist
    void add_loaded_plot(const std::string& word, solvers::NamedResults&& results_there, const std::string& type, const std::string& title);

    void add_plot_with_result(AnalysisRequest request, const NetlistReading& netlist, std::size_t reading, const std::string& word,
                              solvers::RequestedAnalysis&& values, std::vector<std::string> signals);

    // reset: the netlist is read again with the values of alterparam. What
    // alter changed has its value of the netlist again.
    void reset(std::size_t line);

    // option: the netlist is read again with `more` .OPTIONS lines or another
    // temperature
    void change_options(const std::string& more, std::optional<Real> temperature, const ControlCommand& cmd);

    // altermod: the netlist is read again with other values in a .MODEL card
    void change_models(const std::vector<AlteredModel>& models, const ControlCommand& cmd);

    // The netlist as `changes` has it, which keeps what alter changed
    void read_with_changes(const ControlCommand& cmd);

    void begin_reading();

    // save: `more` signals for the files of the analyses from here on
    void save(const std::vector<std::string>& more);

    // The name of a file with its {$x} and $x written out
    bool expand_file_name(std::string& name) const;

    // ngspice-47 reads repeat counts when it reads the outermost compound
    // command, before any assignment or foreach iteration in that block.
    size_t capture_repeat_counts(const std::vector<ControlCommand>& commands,
                                 size_t opener, size_t limit);

    // Each word of a list, $v, is an argument
    bool expand_arguments(std::vector<std::string>& arguments) const;

    // $x of set, foreach or what the program itself sets, as ngspice-47 does
    std::optional<ControlWords> words_named(const std::string& key) const;

    // The text of $&x: in a message as print has it, and in another command,
    // where a comma would begin the next word, only a real number
    static std::string number_text(const std::string& name, const CommandValue& number, bool message);

    // Expand each selected request at the point where the loop reaches it.
    // Keep the original foreach spelling, including SPICE scale suffixes.
    // `message`: that of echo, with 6 digits, and nothing for an unknown name,
    // as in ngspice-47 (run 2026-12-26). `list`: set where a list has been written out.
    bool expand(std::string& argument, bool message = false, bool* list = nullptr) const;
};

} // namespace kirimaspice::parser
