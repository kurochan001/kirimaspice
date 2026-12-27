// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Runs the commands of a .CONTROL block for the tests of their language
#pragma once

#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/spdlog.h>

#include "kirimaspice/parser/netlist_parser.hpp"

namespace kirimaspice::test {

/// v(b) is half of v(a) at DC
inline const std::string kDivider = "t\nV1 a 0 DC 1 AC 1\nR1 a b 1k\nR2 b 0 1k\nC1 b 0 1n\n";

/// What the commands print and echo, and their messages from warnings on
struct Commands {
    explicit Commands(const std::string& commands, const std::string& circuit = kDivider) {
        std::ostringstream log;
        const auto before = spdlog::default_logger();
        const auto logger = std::make_shared<spdlog::logger>("test", std::make_shared<spdlog::sinks::ostream_sink_st>(log));
        logger->set_pattern("%v");
        logger->set_level(spdlog::level::warn);
        spdlog::set_default_logger(logger);
        struct Restore {
            const std::shared_ptr<spdlog::logger>& logger;
            ~Restore() { spdlog::set_default_logger(logger); }
        } restore{before};
        parsed = parser::NetlistParser().parse_string(circuit + ".control\n" + commands + "\n.endc\n.end\n");
        messages = log.str();
        const auto& sweeps = parsed.config.control_sweeps;
        text = sweeps.first_text;
        for (const auto& reading : sweeps.before_reset) {
            for (const auto& request : reading.config->control_sweeps.order) text += request.text;
        }
        for (const auto& request : sweeps.order) text += request.text;
    }

    const std::vector<AnalysisRequest>& order() const { return parsed.config.control_sweeps.order; }

    parser::NetlistParseResult parsed;
    std::string text, messages;
};

/// What commands without a message print and echo
inline std::string printed(const std::string& commands, const std::string& circuit = kDivider) {
    const Commands run(commands, circuit);
    return run.messages.empty() ? run.text : run.text + "[messages] " + run.messages;
}

}  // namespace kirimaspice::test
