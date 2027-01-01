// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/solvers/solver_factory.cpp
#include "kirimaspice/solvers/solver_factory.hpp"
#include "kirimaspice/solvers/klu_solver_adapter.hpp"
#include "kirimaspice/util/ascii.hpp"

#include <algorithm>
#include <cstdlib>
#include <optional>
#include <sstream>
#include <spdlog/spdlog.h>

namespace kirimaspice::solvers {

static std::string to_upper(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), util::to_upper);
    return s;
}

std::optional<SolverBackend> parse_backend_string(const std::string& s) {
    const std::string u = to_upper(s);
    if (u == "KLU") return SolverBackend::KLU;
    if (u == "KLU_SUN") return SolverBackend::KLU; // KLU_SUN is alias for KLU (native SUNDIALS KLU integration)
    return std::nullopt;
}

// CLI overrides (optional)
static std::optional<std::string> g_cli_backend;
static std::vector<std::string> g_cli_fallback_order; // lower-case names
static bool g_cli_strict = false;

void set_cli_backend_override(const std::optional<std::string>& backend_name) {
    g_cli_backend = backend_name;
}

void set_cli_fallback_order(const std::vector<std::string>& order) {
    g_cli_fallback_order.clear();
    g_cli_fallback_order.reserve(order.size());
    for (auto s : order) {
        std::transform(s.begin(), s.end(), s.begin(), util::to_lower);
        g_cli_fallback_order.push_back(std::move(s));
    }
}

void set_cli_strict_backend(bool strict) { g_cli_strict = strict; }

// helper: available at build-time?
static bool is_backend_built(SolverBackend b) {
    switch (b) {
        case SolverBackend::KLU: return true;
        default:
            return false;
    }
}

SolverBackend choose_backend() {
    // 1) CLI override
    if (g_cli_backend.has_value()) {
        auto b = parse_backend_string(*g_cli_backend);
        if (b && is_backend_built(*b)) {
            spdlog::info("Solver backend (CLI): {}", *g_cli_backend);
            return *b;
        }
        if (g_cli_strict) {
            throw std::runtime_error("Requested backend not available (strict mode): " + *g_cli_backend);
        }
        // fallback chain from CLI setting
        std::vector<std::string> order = g_cli_fallback_order;
        if (order.empty()) order = {"klu"};
        for (const auto& name : order) {
            auto fb = parse_backend_string(name);
            if (fb && is_backend_built(*fb)) {
                spdlog::warn("Falling back to {} due to unavailable backend {} (CLI)", name, *g_cli_backend);
                return *fb;
            }
        }
        spdlog::warn("No available backend in CLI fallback order; using KLU");
        return SolverBackend::KLU;
    }

    // 2) Build default (the environment chooses nothing: one backend, KLU,
    // exists so far)
#ifdef KIRIMASPICE_BUILD_DEFAULT_SOLVER
    {
        const std::string def = KIRIMASPICE_BUILD_DEFAULT_SOLVER;
        if (auto b = parse_backend_string(def)) {
            if (is_backend_built(*b)) {
                spdlog::info("Solver backend: default={} (build)", def);
                return *b;
            }
        }
    }
#endif
    spdlog::info("Solver backend: default=KLU");
    return SolverBackend::KLU;
}

SolverExecution default_solver_execution() {
    return {choose_backend(), true, std::getenv("KIRIMASPICE_DEBUG_DUMP") != nullptr};
}

std::unique_ptr<ISparseLinearSolver> make_solver(SolverBackend backend) {
    switch (backend) {
        case SolverBackend::KLU:
        default:
            return std::make_unique<KluSolverAdapter>();
    }
}

} // namespace kirimaspice::solvers
