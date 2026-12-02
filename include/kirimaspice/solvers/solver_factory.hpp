// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/solvers/solver_factory.hpp
#pragma once

#include "kirimaspice/solvers/isparse_solver.hpp"

#include <memory>
#include <string>
#include <optional>
#include <vector>

namespace kirimaspice::solvers {

/// Supported solver backends (expand as implementations land)
enum class SolverBackend {
    KLU,
    SUPERLU_DIST,
    // KLU_SUN,        // SUNDIALS KLU adapter (later)
};

/// Settings captured before the first stamp. Embedded sessions use KLU on
/// the caller's thread and never consult process-wide CLI or debug settings.
struct SolverExecution {
    SolverBackend backend = SolverBackend::KLU;
    bool parallel_stamping = false;
    bool dump_dc_system = false;
};
SolverExecution default_solver_execution();

/// Choose the configured backend for a standalone solver.
SolverBackend choose_backend();

/// Create a solver instance for the given backend
std::unique_ptr<ISparseLinearSolver> make_solver(SolverBackend backend);

/// Parse backend string (e.g., "KLU", "SUPERLU_DIST"). Returns std::nullopt on failure.
std::optional<SolverBackend> parse_backend_string(const std::string& s);

// --- CLI overrides (optional) ---
// Set from main() when parsing command-line flags. If unset, the environment variable and then the default of the build apply.
void set_cli_backend_override(const std::optional<std::string>& backend_name);
void set_cli_fallback_order(const std::vector<std::string>& order); // e.g., {"klu"}
void set_cli_strict_backend(bool strict);

// Optional: SUPERLU_DIST parameters (accepted and stored for future use)
void set_cli_superludist_topology(const std::string& topo);
void set_cli_superludist_grid(const std::string& grid);

} // namespace kirimaspice::solvers
