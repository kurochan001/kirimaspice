// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Words without a value on an .OPTIONS line. ngspice-47 (manual, chapter
// 11.1), PSpice (reference guide, .OPTIONS) and LTspice (help) have options
// that are on when they are named. Those that only choose what is printed or
// kept, or ask for what kirimaspice does in any case, pass in silence; those
// that would change the computation are named in a warning; the switches of
// kirimaspice are on. Before, each word was "malformed" and skipped.

#include <gtest/gtest.h>

#include <memory>
#include <sstream>
#include <string>
#include <utility>

#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/spdlog.h>

#include "kirimaspice/parser/netlist_parser.hpp"

using namespace kirimaspice;

namespace {

// The configuration that `.options <words>` gives, and the warnings
std::pair<SimulationConfig, std::string> read_options(const std::string& words, const std::string& more = "") {
    std::ostringstream captured;
    auto previous = spdlog::default_logger();
    auto logger = std::make_shared<spdlog::logger>("captured", std::make_shared<spdlog::sinks::ostream_sink_mt>(captured));
    logger->set_level(spdlog::level::warn);
    logger->set_pattern("%v");
    spdlog::set_default_logger(logger);
    parser::NetlistParser parser;
    auto parsed = parser.parse_string("t\n.options " + words + "\n" + more + "V1 a 0 1\nR1 a 0 1k\n.op\n.end\n");
    spdlog::set_default_logger(previous);
    return {parsed.config, captured.str()};
}

}  // namespace

TEST(OptionFlags, ThoseWithoutEffectOnTheResultsPassInSilence) {
    for (const char* words : {
             "acct noacct noinit list nomod nopage node norefvalue opts seedinfo keepopinfo klu sparse badmos3",
             "EXPAND LIBRARY NOBIAS NOECHO NOOUTMSG NOPRBMSG NOREUSE STEPGMIN",
             "debugtran fastaccess logopinfo logparams nomarch no_caret_warning", "noacct=1 list=0"}) {
        EXPECT_EQ(read_options(words).second, "") << words;
    }
    // The options beside them count
    const auto [config, warnings] = read_options("noacct reltol=1e-5 nopage abstol=1p");
    EXPECT_EQ(warnings, "");
    EXPECT_DOUBLE_EQ(config.dc.reltol, 1e-5);
    EXPECT_DOUBLE_EQ(config.dc.abstol, 1e-12);
}

TEST(OptionFlags, ThoseThatWouldChangeTheComputationAreNamed) {
    for (const char* name : {"AUTOSTOP", "INTERP", "NOOPITER", "NOOPAC", "SAVECURRENTS", "TRYTOCOMPACT",
                             "NOICTRANSLATE", "ALLOW_AMBIGUOUS_MODELS", "FLAGLOADS", "REJECT_NUMBER_TAILS"}) {
        const std::string warning = std::string("Line 2: .OPTIONS ") + name + " is not supported and is ignored\n";
        EXPECT_EQ(read_options(name).second, warning);
        EXPECT_EQ(read_options(std::string(name) + "=1").second, warning);
        EXPECT_EQ(read_options(std::string(name) + "=0").second, "");  // off, as here
    }
}

TEST(OptionFlags, SwitchesOfKirimaspiceAreOnWhenNamed) {
    const auto [config, warnings] = read_options(
        "Adaptive_Step gmin_stepping source_stepping dyn_gmin continuation pseudo_transient wnflag");
    EXPECT_EQ(warnings, "");
    EXPECT_TRUE(config.transient.use_adaptive_timestep);
    EXPECT_TRUE(config.dc.enable_gmin_stepping);
    EXPECT_TRUE(config.dc.enable_source_stepping);
    EXPECT_TRUE(config.dc.enable_dynamic_gmin);
    EXPECT_TRUE(config.dc.enable_continuation_method);
    EXPECT_TRUE(config.dc.enable_pseudo_transient);
    EXPECT_TRUE(config.bins_by_finger_width);

    // On is the default of these two; the word after a 0 turns them on again
    const auto on = read_options("op_fallback=0 voltage_limiting=0 op_fallback voltage_limiting").first;
    EXPECT_TRUE(on.dc.op_fallback);
    EXPECT_TRUE(on.dc.enable_voltage_limiting);

    const auto off = read_options("noacct").first;
    EXPECT_FALSE(off.transient.use_adaptive_timestep);
    EXPECT_FALSE(off.bins_by_finger_width);
}

// SAVECURRENTS itself is in test_terminal_currents.cpp
TEST(OptionFlags, SaveCurrents) {
    for (const char* on : {"savecurrents", "SAVECURRENTS=1"}) {
        const auto [config, warnings] = read_options(on);
        EXPECT_TRUE(config.output.save_currents) << on;
        EXPECT_EQ(warnings, "") << on;
    }
    EXPECT_FALSE(read_options("savecurrents=0").first.output.save_currents);
    EXPECT_FALSE(read_options("noacct").first.output.save_currents);
    // ngspice adds the inner currents of the transistors
    for (const std::string model : {"MOS1", "BSIM3", "BSIM4"}) {
        const auto [config, warnings] = read_options("savecurrents_" + model);
        EXPECT_TRUE(config.output.save_currents);
        EXPECT_EQ(warnings, "Line 2: .OPTIONS SAVECURRENTS_" + model + " saves the currents into the terminals, as "
                            "SAVECURRENTS does, but not the inner ones, such as @m1[ibd]\n");
        EXPECT_EQ(read_options("savecurrents_" + model + "=0").second, "");
    }
    EXPECT_EQ(read_options("savecurrents_foo").second, "Unknown .OPTION parameter: savecurrents_foo\n");
}

TEST(OptionFlags, OthersNeedTheirValue) {
    const SimulationConfig defaults;
    for (const char* name : {"RELTOL", "ITL1", "METHOD", "ERROR_EST", "TNOM", "SEED"}) {
        const std::string warning =
            std::string(".OPTIONS ") + name + " needs a value, " + name + "=<value>, and is ignored\n";
        const auto [config, warnings] = read_options(name);
        EXPECT_EQ(warnings, warning);
        EXPECT_EQ(read_options(std::string(name) + "=").second, warning);
        EXPECT_DOUBLE_EQ(config.dc.reltol, defaults.dc.reltol);
        EXPECT_EQ(config.dc.max_iterations, defaults.dc.max_iterations);
        EXPECT_EQ(config.transient.method, defaults.transient.method);
    }
}

TEST(OptionFlags, UnknownWordsAreNamed) {
    EXPECT_EQ(read_options("foo").second, "Unknown .OPTION parameter: foo\n");
    EXPECT_EQ(read_options("foo=1").second, "Unknown .OPTION parameter: foo\n");
}
