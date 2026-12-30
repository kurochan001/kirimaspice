// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/parser/netlist_parser.hpp
#pragma once
#include "kirimaspice/core/types.hpp"
#include <string>
#include "kirimaspice/circuit/circuit_graph.hpp"  // complete type for unique_ptr<CircuitGraph>

#include <functional>
#include <memory>
#include <stdexcept>
#include <optional>

namespace kirimaspice {

namespace parser {

/// Parse error exception
class ParseError : public std::runtime_error {
public:
    ParseError(const std::string& msg, std::size_t line_number)
        : std::runtime_error(msg), line_(line_number) {}
    /// `file`: as messages name it; empty for the netlist itself
    ParseError(const std::string& msg, std::size_t line_number, std::string file)
        : std::runtime_error(msg), line_(line_number), file_(std::move(file)) {}
    /// Another message at the place of an error
    ParseError(const std::string& msg, const ParseError& at)
        : std::runtime_error(msg), line_(at.line_), file_(at.file_) {}

    /// The number of the line in its file, or 0 where none is known. Inside the
    /// parser, while the file is not known (has_file), it counts the lines of the
    /// included files too
    std::size_t line() const { return line_; }
    bool has_file() const { return file_.has_value(); }
    /// The file that .INCLUDE or .LIB inserted, or empty for the netlist itself
    std::string file() const { return file_.value_or(""); }
    /// "line 5", "line 2 of models/diodes.lib", or empty where no line is known
    std::string place() const;

private:
    std::size_t line_;
    std::optional<std::string> file_;
};

/// Netlist parse result
/// Contains circuit graph and simulation configuration
struct NetlistParseResult {
    std::unique_ptr<circuit::CircuitGraph> circuit;
    SimulationConfig config;

    NetlistParseResult() = default;
    NetlistParseResult(std::unique_ptr<circuit::CircuitGraph> circ, SimulationConfig cfg)
        : circuit(std::move(circ)), config(std::move(cfg)) {}
};

class GivenValues;
struct InspectedLines;
struct SourceLines;

/// Netlist parser (PEGTL-based)
class NetlistParser {
public:
    NetlistParser();
    ~NetlistParser();

    /// Opening an OSDI library may execute arbitrary native code immediately.
    /// Only the host may provide this absolute path to an explicitly trusted file.
    void open_trusted_osdi(const std::string& absolute_path);

    /// Values that every reading of the netlist takes in place of its own, also
    /// those of .STEP, of a temperature and of the commands `reset` and `alterparam`
    void set_given_values(std::shared_ptr<const GivenValues> given);

    /// Calls `use` with the path of each file that parse_file reads, the
    /// netlist first, and the SHA-256 of its bytes; also for a netlist with an error
    void on_file_read(std::function<void(const std::string& path, const std::string& sha256)> use);

    /// Parse from file (returns circuit and simulation config)
    /// @param filepath Path to netlist file
    /// @param initial_params Initial parameter values (override .PARAM definitions)
    /// @param random What the random functions of the expressions draw from
    ///        (SimulationConfig::random); without it they give nominal values
    /// @throws ParseError on parse failure
    NetlistParseResult parse_file(
        const std::string& filepath,
        const std::unordered_map<std::string, Real>& initial_params = {},
        const RandomNumbers& random = {}
    );

    /// Parse from string (for testing)
    /// @param netlist Netlist content
    /// @param initial_params Initial parameter values (override .PARAM definitions)
    NetlistParseResult parse_string(
        const std::string& netlist,
        const std::unordered_map<std::string, Real>& initial_params = {},
        const RandomNumbers& random = {}
    );

    /// For the command inspect: the circuit of a netlist whose files are all
    /// inserted, from those of `source`. No command of a .CONTROL block runs.
    /// `lines` gets the lines.
    NetlistParseResult parse_for_inspection(const std::string& text, std::shared_ptr<const SourceLines> source,
                                            InspectedLines& lines);

    /// Legacy: Parse from file (returns circuit only, for backward compatibility)
    /// @deprecated Use parse_file() instead
    std::unique_ptr<circuit::CircuitGraph> parse_file_legacy(const std::string& filepath);

    /// Legacy: Parse from string (returns circuit only, for backward compatibility)
    /// @deprecated Use parse_string() instead
    std::unique_ptr<circuit::CircuitGraph> parse_string_legacy(const std::string& netlist);

private:
    class Impl;  ///< PIMPL pattern to hide PEGTL details
    std::unique_ptr<Impl> pimpl_;
};

/// Expression evaluator (ExprTk-based)
class ExpressionEvaluator {
public:
    ExpressionEvaluator();
    ~ExpressionEvaluator();

    /// Set variable (e.g., .PARAM definitions)
    void set_variable(const std::string& name, Real value);

    /// Remove an assigned numeric variable when a control word becomes text.
    void remove_variable(const std::string& name);

    /// Set user-defined functions from .FUNC directives, whose bodies see
    /// `parameters` (the global .PARAM values), and with `random` the random
    /// functions (util::RandomFunction)
    void set_functions(const std::map<std::string, std::string>& global_funcs,
                       const std::map<std::string, Real>& parameters = {},
                       const RandomNumbers* random = nullptr);

    /// Evaluate expression
    /// @throws std::runtime_error on evaluation error
    Real evaluate(const std::string& expression);

private:
    class Impl;
    std::unique_ptr<Impl> pimpl_;
};

} // namespace parser
} // namespace kirimaspice
