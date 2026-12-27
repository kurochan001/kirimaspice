// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The analyses a netlist asks for are those the parser reads
// (SimulationConfig's op_requested, tran_requested, ac_requested and
// dc_sweep_enabled), and the program runs those alone (main.cpp's
// run_analyses). So an analysis line counts as every other directive does:
// joined to its continuation lines, from .INCLUDE text, in the branch of .IF
// that is taken, never in a comment; .OPTIONS asks for no analysis.
// ngspice-47 runs the transient of the continued and the included .TRAN
// below (run on 2026-11-20).

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <tuple>
#include <vector>

#include "kirimaspice/parser/netlist_parser.hpp"

using namespace kirimaspice;

namespace {

SimulationConfig config_of(const std::string& netlist) {
    parser::NetlistParser parser;
    return parser.parse_string(netlist).config;
}

const std::string kCircuit = "t\nV1 in 0 PULSE(0 1 0 1u 1u 1m 2m)\nR1 in out 1k\nC1 out 0 1n\n";

bool asks_for_nothing(const SimulationConfig& c) {
    return !c.op_requested && !c.tran_requested && !c.ac_requested && !c.dc_sweep_enabled;
}

}  // namespace

TEST(AnalysisRequests, EachDirectiveIsRecorded) {
    EXPECT_TRUE(config_of(kCircuit + ".op\n.end\n").op_requested);
    EXPECT_TRUE(config_of(kCircuit + ".tran 1u 10u\n.end\n").tran_requested);
    EXPECT_TRUE(config_of(kCircuit + ".ac dec 10 1 1k\n.end\n").ac_requested);
    EXPECT_TRUE(config_of(kCircuit + ".dc V1 0 1 0.5\n.end\n").dc_sweep_enabled);
    EXPECT_TRUE(asks_for_nothing(config_of(kCircuit + ".end\n")));
}

TEST(AnalysisRequests, ContinuedTranIsRead) {
    const SimulationConfig c = config_of(kCircuit + ".tran\n+ 10u 1m\n.end\n");
    EXPECT_TRUE(c.tran_requested);
    EXPECT_DOUBLE_EQ(c.transient.initial_step, 10e-6);
    EXPECT_DOUBLE_EQ(c.transient.end_time, 1e-3);
}

TEST(AnalysisRequests, CommentAndOptionsAskForNothing) {
    const SimulationConfig comment =
        config_of(kCircuit + "* this deck used to run .tran 1n 1u before\n.op\n.end\n");
    EXPECT_TRUE(comment.op_requested);
    EXPECT_FALSE(comment.tran_requested);
    EXPECT_TRUE(asks_for_nothing(config_of(kCircuit + ".options reltol=1e-4\n.end\n")));
}

TEST(AnalysisRequests, OnlyTheBranchOfIfTaken) {
    const SimulationConfig c =
        config_of(kCircuit + ".if (0)\n.tran 1u 10u\n.else\n.op\n.endif\n.end\n");
    EXPECT_FALSE(c.tran_requested);
    EXPECT_TRUE(c.op_requested);
}

TEST(AnalysisRequests, IncludedTranIsRead) {
    std::random_device random;
    const auto dir = std::filesystem::temp_directory_path() /
                     ("kirimaspice-analysis-requests-" + std::to_string(random()));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    std::ofstream(dir / "tran.inc") << ".tran 1u 10u\n";
    std::ofstream(dir / "top.cir") << kCircuit << ".include tran.inc\n.end\n";
    parser::NetlistParser parser;
    const SimulationConfig c = parser.parse_file((dir / "top.cir").string()).config;
    std::filesystem::remove_all(dir);
    EXPECT_TRUE(c.tran_requested);
    EXPECT_DOUBLE_EQ(c.transient.end_time, 10e-6);
}

// The analysis commands of a .control block ask for their analyses as their
// directives do (run_control_analysis): op for the operating point, tran for
// the transient, dc with a second source for a nested sweep, as ngspice-45.2
// runs them (an operating point, a transient, and six points for
// dc V1 0 1 1 V2 0 2 1; run 2026-11-28). Before, op and tran asked for
// nothing and dc took its first source only.
TEST(AnalysisRequests, ControlBlockAnalyses) {
    const std::string circuit = "t\nV1 a 0 1\nV2 c 0 0\nR1 a b 1k\nR2 b c 1k\nC1 b 0 1n\n";
    const SimulationConfig op = config_of(circuit + ".control\nop\n.endc\n.end\n");
    EXPECT_TRUE(op.op_requested);
    EXPECT_FALSE(op.tran_requested);
    const SimulationConfig tran = config_of(circuit + ".control\ntran 1u 5u\n.endc\n.end\n");
    EXPECT_TRUE(tran.tran_requested);
    EXPECT_DOUBLE_EQ(tran.transient.end_time, 5e-6);
    const SimulationConfig dc = config_of(circuit + ".control\ndc V1 0 1 1 V2 0 2 1\n.endc\n.end\n");
    ASSERT_TRUE(dc.dc_sweep_enabled);
    ASSERT_NE(dc.dc_sweep.nested_sweep, nullptr);
    EXPECT_EQ(dc.dc_sweep.nested_sweep->source_name, "V2");
    EXPECT_DOUBLE_EQ(dc.dc_sweep.nested_sweep->stop_value, 2.0);
}

// The analyses in the order in which the program runs them, and how many
// alterations come before each
TEST(AnalysisRequests, OrderOfTheAnalyses) {
    using Kind = AnalysisRequest::Kind;
    const std::string circuit = "t\nV1 a 0 1 AC 1\nR1 a b 1k\nR2 b 0 1k\n";
    const auto order_of = [&](const std::string& lines) {
        std::vector<std::tuple<Kind, std::size_t, std::size_t>> out;
        for (const auto& request : config_of(circuit + lines + ".end\n").control_sweeps.order) {
            out.emplace_back(request.kind, request.index, request.alterations);
        }
        return out;
    };
    const auto all = AnalysisRequest::kAllAlterations;
    using Order = decltype(order_of(""));
    EXPECT_EQ(order_of(""), Order{});
    EXPECT_EQ(order_of(".noise v(b) V1 lin 1 1 1\n.ac lin 1 1 1\n.tran 1u 2u\n.tran 1u 3u\n.sens v(b)\n.tf v(b) V1\n"
                       ".pz a 0 b 0 vol pol\n.op\n.dc V1 0 1 1\n"),
              (Order{{Kind::DC, 0, all}, {Kind::OP, 0, all}, {Kind::PZ, 0, all}, {Kind::TF, 0, all},
                     {Kind::SENS, 0, all}, {Kind::TRAN, 0, all}, {Kind::TRAN, 1, all}, {Kind::AC, 0, all},
                     {Kind::NOISE, 0, all}}));
    EXPECT_EQ(order_of(".tf v(b) V1\n.op\n.control\ntf v(a) V1\nalter R1=2k\nrun\nalter R2=2k\nop\n.endc\n"),
              (Order{{Kind::TF, 1, 0}, {Kind::OP, 0, 1}, {Kind::TF, 0, 1}, {Kind::OP, 0, 2}}));
    EXPECT_EQ(order_of(".sp lin 1 1 1\n.tf v(b) V1\n.op\n.control\nsp lin 1 1 2\nalter R1=2k\nop\nsp lin 1 1 3\n.endc\n"),
              (Order{{Kind::SP, 0, 0}, {Kind::OP, 0, 1}, {Kind::SP, 1, 1}, {Kind::TF, 0, all}}));
}

// The command reset reads the netlist again with what alterparam gave. The
// commands go on with the new circuit, and with their variables, and the lines
// follow on the last
TEST(AnalysisRequests, ResetReadsTheNetlistAgain) {
    using Kind = AnalysisRequest::Kind;
    parser::NetlistParser parser;
    const auto last = parser.parse_string(
        "t\n.param r=1k\nV1 a 0 1 AC 1\nR1 a b {r}\nR2 b 0 1k\n.tf v(b) V1\n.op\n.control\nlet n=1\nop\nalter R1=3k\n"
        "ac lin 1 1 1\nalterparam r=2k\nreset\nreset\nlet n=n+1\nalter R1=5k\ntran 1u 5u\n.endc\n.end\n");
    const auto& before = last.config.control_sweeps.before_reset;
    ASSERT_EQ(before.size(), 2u);

    using Order = std::vector<std::tuple<Kind, std::size_t>>;
    const auto check = [](const circuit::CircuitGraph& circuit, const SimulationConfig& config, Real parameter,
                          Real resistance, const Order& expected) {
        EXPECT_EQ(config.global_params.at("r"), parameter);
        EXPECT_EQ(circuit.get_device("R1")->get_parameter("resistance"), resistance);
        Order order;
        for (const auto& request : config.control_sweeps.order) order.emplace_back(request.kind, request.alterations);
        EXPECT_EQ(order, expected);
    };
    check(*before[0].circuit, *before[0].config, 1e3, 3e3, {{Kind::OP, 0}, {Kind::AC, 1}});
    check(*before[1].circuit, *before[1].config, 2e3, 2e3, {});
    check(*last.circuit, last.config, 2e3, 5e3, {{Kind::TRAN, 1}, {Kind::TF, AnalysisRequest::kAllAlterations}});
    EXPECT_EQ(last.config.control_block->variables.at("n"), 2.0);
}
