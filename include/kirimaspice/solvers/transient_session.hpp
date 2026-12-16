// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#pragma once

#include <functional>
#include <stdexcept>
#include <span>
#include <string_view>

#include "kirimaspice/devices/bridge.hpp"

#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"

namespace kirimaspice::solvers {

/// The operating point that starts the session could not be solved.
class TransientInitializationError : public std::runtime_error {
public:
    explicit TransientInitializationError(ConvergenceStatus status)
        : std::runtime_error("transient initialization failed"), status(status) {}
    ConvergenceStatus status;
};

struct DigitalDrive {
    std::string_view signal;
    devices::Logic value;
};

struct SourceVoltage {
    std::string_view source;
    Real volts;
};

struct DigitalSample {
    devices::Logic value = devices::Logic::x;
    Real time = 0.0;   ///< Most recent crossing, or the initial point.
    Real delay = 0.0;  ///< Transport delay for the host to apply after commit.
};

/// One fixed-step .TRAN on a circuit reserved for this session, on the calling thread.
/// Construction expands the circuit and solves the initial point at zero.
/// TSTART is a recording boundary; the caller can observe the warm-up points too.
/// This session runs one circuit at one temperature, with no parameter sweep.
class TransientSession {
public:
    using InitialInputReader = std::function<devices::Logic(const std::string&)>;
    explicit TransientSession(parser::NetlistParseResult netlist, std::span<const DigitalDrive> inputs = {},
                              const InitialInputReader& read_input = {});
    TransientSession(parser::NetlistParseResult netlist, std::span<const DigitalDrive> inputs,
                     const InitialInputReader& read_input, std::span<const SourceVoltage> voltages);
    /// Use an already expanded circuit, as for TransientSolver::solve. The
    /// caller keeps it alive and reserves its devices for this session.
    TransientSession(const circuit::CircuitGraph& circuit, const SimulationConfig& config,
                     Real first, Real stop, Real timestep, std::span<const DigitalDrive> inputs = {});
    TransientSession(const circuit::CircuitGraph& circuit, const SimulationConfig& config,
                     Real first, Real stop, Real timestep, std::span<const DigitalDrive> inputs,
                     std::span<const SourceVoltage> voltages);
    ~TransientSession();
    TransientSession(const TransientSession&) = delete;
    TransientSession& operator=(const TransientSession&) = delete;

    /// Take at most one accepted step, ending no later than limit (seconds).
    /// A limit at the current time is a no-op. An off-grid limit deliberately
    /// inserts a numerical step. A failed step can be retried after rollback.
    ConvergenceStatus advance(Real limit);
    const std::string& step_error() const;  ///< Diagnostic of the failed advance, until rollback.
    void commit();    ///< Make the current point final and discard the old checkpoint.
    void rollback();  ///< Undo all steps since commit (initially, since time zero).

    /// Initial D/A values supplied to the constructor apply to the operating
    /// point (omitted inputs start at X). Later changes start at a final point.
    void drive(std::string_view signal, devices::Logic value);
    /// Override a constant independent voltage source at a committed point.
    /// The original DC setting is restored when a borrowed session ends.
    void drive_voltage(std::string_view source, Real volts);
    const std::vector<std::string>& input_names() const;
    const std::vector<std::string>& output_names() const;
    const DigitalSample& sample(std::size_t output) const;

    Real stop_time() const;
    const TimePoint& point() const;
    /// Names in the same order as point().node_voltages and .branch_currents.
    const std::vector<std::string>& node_names() const;
    const std::vector<std::string>& branch_names() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace kirimaspice::solvers
