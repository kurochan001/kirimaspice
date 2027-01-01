// Copyright (c) 2027 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// A C++ program reads a netlist alike in every locale that it sets. argv[1]
// names one with a decimal comma; 77 if there is none of that name.
// tests/scripts/test_host_locale.py runs this in German and in Turkish, where
// i is not the small letter of I.

#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"

#include <clocale>
#include <cmath>
#include <cstdio>
#include <locale>
#include <stdexcept>
#include <string>
#include <string_view>

using namespace kirimaspice;

// Each i and I stands where the letters of a netlist are compared: an element,
// a directive, options, a parameter, a function of a netlist and those of
// ExprTk. The second byte of à is a blank in some locales.
static const char* const kDeck =
    "letters\n"
    ".param Vin=1.5 least={MIN(VIN,2)}\n"
    ".func Twice(Xi) {2*XI}\n"
    "i1 0 a 1m\n"
    "r1 a 0 ri\n"
    ".model RI r(r=1k)\n"
    "V1 b 0 {TWICE(vin)}\n"
    "B1 \u00e0 0 V=IF(V(A)>0.5, least*I(V1), 0)*1k\n"
    "r2 b 0 1k\n"
    "r3 \u00c0 0 1k\n"
    "r4 \u00e0 0 1k\n"
    ".options reltol=1e-5 itl1=77\n"
    ".dc I1 0 1m 0.5m\n"
    ".print dc i(v1)\n"
    ".end\n";

static int check(const char* locale) {
    const auto parsed = parser::NetlistParser().parse_string(kDeck);
    solvers::DCSolver solver(*parsed.circuit, parsed.config);
    DenseVector solution;
    SolverStats stats;
    if (solver.solve(solution, stats) != ConvergenceStatus::SUCCESS) throw std::runtime_error("no operating point");

    int wrong = 0;
    const auto expect = [&](const std::string& what, double value, double expected) {
        if (std::abs(value - expected) <= 1e-9 * std::abs(expected)) return;
        std::fprintf(stderr, "%s: %s is %g, not %g\n", locale, what.c_str(), value, expected);
        wrong = 1;
    };
    const auto voltage = [&](const std::string& node) { return solution.at(parsed.circuit->get_node_id(node) - 1); };
    expect("RELTOL", parsed.config.dc.reltol, 1e-5);
    expect("ITL1", parsed.config.dc.max_iterations, 77);
    expect("V(a)", voltage("a"), 1.0);
    expect("V(b)", voltage("b"), 3.0);
    expect("V(\u00e0)", voltage("\u00e0"), 1.5 * -3.0);
    expect("the step of .DC", parsed.config.dc_sweep_enabled ? parsed.config.dc_sweep.step_value : 0.0, 0.5e-3);
    return wrong;
}

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    if (!std::setlocale(LC_ALL, argv[1]) || std::string_view(std::localeconv()->decimal_point) != ",") return 77;
    try {
        int wrong = check(argv[1]);
        try {
            std::locale::global(std::locale(argv[1]));
        } catch (const std::runtime_error&) {
            return wrong;  // the C++ library has no such locale, as libstdc++ on macOS
        }
        return check(argv[1]) | wrong;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s: %s\n", argv[1], e.what());
        return 1;
    }
}
