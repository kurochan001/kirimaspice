// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The library side of the CLI comparison. Print each named scalar with
// enough digits to round-trip, without using any CLI output code.
#include "kirimaspice/analysis/netlist_run.hpp"

#include <spdlog/spdlog.h>

#include <iomanip>
#include <iostream>
#include <limits>
#include <string>

int main(int argc, char** argv) {
    if (argc != 2 && argc != 4) return 2;
    spdlog::set_level(spdlog::level::off);
    try {
        kirimaspice::analysis::NetlistRunRequest request;
        request.file = argv[1];
        if (argc == 4) request.parameters[argv[2]] = std::stod(argv[3]);
        const auto result = kirimaspice::analysis::run_netlist(request);
        if (!result.error.empty()) {
            std::cerr << result.error << '\n';
            return 1;
        }
        std::cout << std::setprecision(std::numeric_limits<double>::max_digits10);
        for (std::size_t i = 0; i < result.names.size(); ++i) {
            std::cout << result.names[i] << '\t' << result.values.at(i) << '\n';
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 2;
    }
}
