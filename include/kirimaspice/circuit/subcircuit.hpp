// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/circuit/subcircuit.hpp
#pragma once

#include "kirimaspice/core/types.hpp"
#include <string>
#include <vector>
#include <functional>
#include <map>
#include <memory>
#include <utility>

namespace kirimaspice::circuit {

/// Forward declaration
class CircuitGraph;

/// A line of an instance's body as substitute_parameters gives it. For a B
/// line, `parameters` holds the instance's parameters in effect at that line
/// (names in upper case), which the bodies of the .FUNC functions that its
/// expression calls see; for other lines it is empty, as their braces are
/// values already.
struct SubstitutedLine {
    std::string text;
    std::map<std::string, Real> parameters;
    std::size_t line_number = 0;  ///< of the body's line, for messages
};

/// The parameters of an instance, by their names in upper case, as the bodies
/// of the instances inside of it see them: a name that such a body does not
/// define is that of `parameters`, else that of the scopes `around` it, and
/// last a global parameter (docs/spec/MODEL_LIBRARIES.md, rule 3)
struct InstanceScope {
    std::map<std::string, Real> parameters;
    std::shared_ptr<const InstanceScope> around;
};

/// Subcircuit definition (.SUBCKT ... .ENDS)
/// Contains the internal circuit structure and interface pins
struct SubcircuitDefinition {
    /// Subcircuit name
    std::string name;

    /// Interface pins (ordered list of node names)
    /// Example: .SUBCKT OPAMP inp inn out vcc vee
    /// pins = {"inp", "inn", "out", "vcc", "vee"}
    std::vector<std::string> pins;

    /// Default parameters
    /// Example: .SUBCKT BUFFER in out GAIN=10 OFFSET=0
    /// default_params = {{"GAIN", 10.0}, {"OFFSET", 0.0}}
    std::map<std::string, Real> default_params;

    /// Defaults written as expressions, as in r=1k q={2*r}: the text with its
    /// braces, by name in upper case. Each instance evaluates them with its
    /// own parameters (substitute_parameters); default_params has the value of
    /// one that the global parameters alone can give.
    std::map<std::string, std::string> default_expressions;

    /// What the command alterparam gave parameters, as behind the = of a .PARAM
    /// line, by name in upper case: in place of every definition of the name and
    /// of the value on an X line, as in ngspice-47 (run 2026-12-26)
    std::map<std::string, std::string> altered_params;

    /// Internal circuit definition (as raw netlist lines)
    /// Stored as lines to allow deferred parsing with parameter substitution
    std::vector<std::string> internal_netlist_lines;

    /// The number of each of them in the netlist, for messages (add_line)
    std::vector<std::size_t> internal_line_numbers;

    /// Line number where .SUBCKT was defined (for error messages)
    std::size_t definition_line = 0;

    /// Constructor
    SubcircuitDefinition() = default;

    SubcircuitDefinition(const std::string& subckt_name,
                        const std::vector<std::string>& interface_pins,
                        std::size_t line_num = 0)
        : name(subckt_name)
        , pins(interface_pins)
        , definition_line(line_num) {}

    /// Add a line of the body, with its number in the netlist
    void add_line(const std::string& line, std::size_t line_number) {
        internal_netlist_lines.push_back(line);
        internal_line_numbers.push_back(line_number);
    }

    /// The number in the netlist of a line of the body, by its index
    std::size_t line_of(std::size_t index) const {
        return index < internal_line_numbers.size() ? internal_line_numbers[index] : definition_line;
    }

    /// Check if subcircuit has a given parameter
    bool has_parameter(const std::string& param_name) const {
        return default_params.contains(param_name) || default_expressions.contains(param_name);
    }

    /// Whether a value of `param_name` on an X line can act: the .SUBCKT line
    /// or a .PARAM line of the body declares the name, or the body or a
    /// default reads it
    bool uses_parameter(const std::string& param_name) const;

    /// Whether the .SUBCKT line or a .PARAM line of the body defines the name
    bool defines_parameter(const std::string& param_name) const;

    /// Get parameter value (with default if not found)
    Real get_parameter(const std::string& param_name, Real fallback = 0.0) const {
        auto it = default_params.find(param_name);
        return (it != default_params.end()) ? it->second : fallback;
    }

    /// Substitute parameters in internal netlist lines
    /// Braces see, from the lowest priority, the global .PARAM values, the
    /// defaults of the .SUBCKT line, the .PARAM lines of the body and the
    /// instance values, and above all altered_params. As on the global .PARAM lines, the order of the
    /// definitions does not matter: each sees the final values of the
    /// others, the last definition of a name counts, and every line of the
    /// body sees them all. A definition in terms of its own name, w={2*w},
    /// takes that name from outside itself: the instance, the definition
    /// before it or the global value. .PARAM lines are not returned; .MODEL
    /// lines (those with braces and those in .IF blocks are kept in the body)
    /// come first.
    /// The .IF blocks of the body are decided in the order of the lines, with
    /// these parameters; a .PARAM line in one counts from its branch on
    /// (docs/spec/MODEL_LIBRARIES.md, rule 2). Only the lines taken are returned.
    /// Braces may call the .FUNC functions of the netlist.
    /// @param instance_params Parameters from instance (e.g., X1 ... GAIN=20)
    /// @param global_params The global .PARAM values
    /// @param functions The .FUNC functions, "args|expression" by name
    ///        (SimulationConfig::global_funcs)
    /// @param random What the random functions draw from
    ///        (SimulationConfig::random)
    /// @param scope Its `around` is the scope in which the instance stands,
    ///        whose parameters hide the global ones; its `parameters` become
    ///        those of this instance
    /// @return Netlist lines with parameter expressions replaced by values
    std::vector<SubstitutedLine> substitute_parameters(
        const std::map<std::string, Real>& instance_params,
        const std::map<std::string, Real>& global_params = {},
        const std::map<std::string, std::string>& functions = {},
        const RandomNumbers& random = {},
        InstanceScope* scope = nullptr) const;

    /// The indices of the lines of elements and models that an instance takes
    /// that gives no parameter a value: where a condition cannot be decided
    /// without one, those of every branch
    std::vector<std::size_t> lines_by_default(const std::map<std::string, Real>& global_params,
                                              const std::map<std::string, std::string>& functions) const;
};

/// Subcircuit instance (X device)
/// Represents a usage of a subcircuit in the main circuit
struct SubcircuitInstance {
    /// Instance name (e.g., "X1")
    std::string instance_name;

    /// Subcircuit type name (e.g., "OPAMP")
    std::string subcircuit_type;

    /// Connected nodes (external connections)
    /// Example: X1 signal gnd output vdd vss OPAMP
    /// connected_nodes = {"signal", "gnd", "output", "vdd", "vss"}
    std::vector<std::string> connected_nodes;

    /// Instance parameters (overrides default parameters)
    /// Example: X1 in out BUFFER GAIN=20 OFFSET=0.1
    /// instance_params = {{"GAIN", 20.0}, {"OFFSET", 0.1}}
    std::map<std::string, Real> instance_params;

    /// The equal instances in parallel that this one stands for: its M, times
    /// that of the instances around it
    Real copies = 1.0;

    /// The parameters of the instance whose body holds the line of this one,
    /// or none at the top level
    std::shared_ptr<const InstanceScope> around;

    /// Line number where instance was defined (for error messages)
    std::size_t instance_line = 0;

    /// Constructor
    SubcircuitInstance() = default;

    SubcircuitInstance(const std::string& inst_name,
                      const std::string& subckt_type,
                      const std::vector<std::string>& nodes,
                      std::size_t line_num = 0)
        : instance_name(inst_name)
        , subcircuit_type(subckt_type)
        , connected_nodes(nodes)
        , instance_line(line_num) {}
};

/// The parts of an instance line, X<name> <nodes...> <type> [NAME=value ...]
struct InstanceLineParts {
    std::vector<std::string> nodes;  ///< as written
    std::string type;                ///< as written; empty if there is none
    /// NAME=value after the type, NAME in upper case, value as written
    std::vector<std::pair<std::string, std::string>> assignments;
};

/// Split the tokens of an instance line (tokens[0] is its name). The type is
/// the last token that is not an assignment; the tokens between the name and
/// the type are the nodes, whatever their names, and the assignments follow
/// the type. The main parser, the expansion of a nested instance and the
/// check for circular references all read an instance line through this.
InstanceLineParts split_instance_line(const std::vector<std::string>& tokens);

/// Reads the element lines of a subcircuit body as the netlist parser reads
/// a line of the top level, so that an element means the same in a body as
/// outside one. The parser gives the circuit one
/// (CircuitGraph::set_subcircuit_line_reader), and
/// CircuitGraph::expand_subcircuit_instance passes it each body line, its
/// parameters replaced, with the instance's name and its mapping of nodes.
class SubcircuitLineReader {
public:
    virtual ~SubcircuitLineReader() = default;

    /// The global .PARAM values that the bodies see
    virtual const std::map<std::string, Real>& global_params() const = 0;

    /// The .FUNC functions that the braces of the bodies may call,
    /// "args|expression" by name
    virtual const std::map<std::string, std::string>& global_functions() const = 0;

    /// What the random functions of the bodies' braces draw from
    virtual const RandomNumbers& random_numbers() const = 0;

    /// Read one body line of the instance `instance_name` of the subcircuit
    /// `subcircuit_name`: rename the element and the elements it names into
    /// the instance, map its nodes with `map_node`, and add the element to
    /// `circuit`, with the models of that subcircuit's body. A nested
    /// instance line registers a nested instance.
    /// `parameters` are the instance's (SubstitutedLine::parameters), and
    /// each element stands for `copies` of it (SubcircuitInstance::copies).
    virtual void read(CircuitGraph& circuit, const std::string& line,
                      const std::string& subcircuit_name,
                      const std::string& instance_name,
                      const std::function<std::string(const std::string&)>& map_node,
                      std::size_t line_number,
                      const std::map<std::string, Real>& parameters, Real copies) = 0;

    /// Throws the parser's error for a line that the circuit cannot take
    [[noreturn]] virtual void refuse(const std::string& message, std::size_t line_number) const = 0;
};

/// Subcircuit registry
/// Manages all defined subcircuits and their instances
class SubcircuitRegistry {
public:
    SubcircuitRegistry() = default;

    /// Register a new subcircuit definition
    /// @throws std::runtime_error if subcircuit already exists
    void register_subcircuit(const SubcircuitDefinition& def);

    /// Check if a subcircuit is defined
    bool has_subcircuit(const std::string& name) const;

    /// Get subcircuit definition
    /// @throws std::runtime_error if not found
    const SubcircuitDefinition& get_subcircuit(const std::string& name) const;

    /// Give a parameter of a subcircuit another definition, in every instance
    /// (SubcircuitDefinition::altered_params)
    /// @throws std::runtime_error if the subcircuit is not defined
    void alter_parameter(const std::string& subcircuit, const std::string& name, const std::string& text);

    /// Add a subcircuit instance
    void add_instance(const SubcircuitInstance& instance);

    /// The instances from `first` on stand in the body of one with these
    /// parameters
    void set_scope(std::size_t first, const std::shared_ptr<const InstanceScope>& around) {
        for (std::size_t i = first; i < instances_.size(); ++i) instances_[i].around = around;
    }

    /// Whether the body of a subcircuit, or one that it uses, reads this name
    /// (upper case) from an instance of it
    bool reads_parameter(const std::string& subcircuit, const std::string& param_name) const;

    /// Get all instances
    const std::vector<SubcircuitInstance>& get_instances() const {
        return instances_;
    }

    /// Get all subcircuit definitions
    const std::map<std::string, SubcircuitDefinition>& get_definitions() const {
        return definitions_;
    }

    /// Detect circular references in subcircuit hierarchy
    /// @throws LineError if a circular reference is detected, with the line of
    ///         the instance that closes the circle
    /// @return Ordered list of subcircuit names (dependency order, leaves first)
    std::vector<std::string> check_circular_references() const;

    /// Clear all definitions and instances
    void clear() {
        definitions_.clear();
        instances_.clear();
        global_nodes_.clear();
    }

    // Global nodes support
    /// Set global nodes from .GLOBAL directive
    void set_global_nodes(const std::set<std::string>& nodes) {
        global_nodes_ = nodes;
    }

    /// Get global nodes set
    const std::set<std::string>& get_global_nodes() const {
        return global_nodes_;
    }

private:
    /// Subcircuit definitions (key: subcircuit name in UPPER CASE)
    std::map<std::string, SubcircuitDefinition> definitions_;

    /// Subcircuit instances (X devices)
    std::vector<SubcircuitInstance> instances_;

    /// Global nodes - accessible across subcircuit boundaries
    std::set<std::string> global_nodes_;

    /// Helper: Depth-first search for topological sort + circular reference detection
    /// Post-order DFS: nodes are added to result after all dependencies are visited
    /// @param subckt_name Current subcircuit being visited
    /// @param visited Visit status (0=unvisited, 1=visiting, 2=visited)
    /// @param dependencies Dependency graph (subcircuit -> the subcircuits that it uses, each with
    ///        the line of the instance)
    /// @param result Topological sort result (post-order, will be reversed later)
    /// @param path Current DFS path (for circular reference error messages)
    /// @param depth Current recursion depth (for stack overflow prevention)
    void dfs_topological_sort(
        const std::string& subckt_name,
        std::map<std::string, int>& visited,
        const std::map<std::string, std::vector<std::pair<std::string, std::size_t>>>& dependencies,
        std::vector<std::string>& result,
        std::vector<std::string>& path,
        int depth = 0) const;
};

} // namespace kirimaspice::circuit
