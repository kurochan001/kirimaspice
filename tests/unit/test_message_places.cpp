// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// An error and a warning name the line as an editor shows it: its number in the
// file that holds it and, if .INCLUDE or .LIB inserted that file, the file
// (REFERENCE_MANUAL, Lines). Before, the lines of the inserted files counted
// too, and no message named a file.

#include <gtest/gtest.h>
#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/spdlog.h>

#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>

#include "gtest_output.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"

using namespace kirimaspice;

namespace {

/// Works in a directory of its own with the files parts/*
class MessagePlaces : public ::testing::Test {
protected:
    void SetUp() override {
        before_ = std::filesystem::current_path();
        dir_ = kirimaspice::test::test_output_path("netlist").parent_path();
        write("parts/cell.inc", "* a cell\n.subckt cell a b\nR1 a b 1k\nR2 a b {width}\n.ends\n");
        write("parts/good.inc", "* two\n.param unused=1\n");
        std::filesystem::current_path(dir_);
    }
    void TearDown() override { std::filesystem::current_path(before_); }

    void write(const std::string& name, const std::string& text) const {
        std::filesystem::create_directories((dir_ / name).parent_path());
        std::ofstream(dir_ / name) << text;
    }

    /// The error of the netlist, its circuit expanded: "<place>: <message>"
    std::string error(const std::string& netlist) const {
        write("main.cir", netlist);
        try {
            read((dir_ / "main.cir").string());
        } catch (const parser::ParseError& e) {
            return e.place() + ": " + e.what();
        }
        return "none";
    }

    /// Its warnings, one per line
    std::string warnings(const std::string& netlist) const {
        write("main.cir", netlist);
        std::ostringstream captured;
        const auto original = spdlog::default_logger();
        auto logger = std::make_shared<spdlog::logger>("captured", std::make_shared<spdlog::sinks::ostream_sink_mt>(captured));
        logger->set_pattern("%v");
        logger->set_level(spdlog::level::warn);
        spdlog::set_default_logger(logger);
        read((dir_ / "main.cir").string());
        spdlog::set_default_logger(original);
        return captured.str();
    }

    std::filesystem::path dir_;

private:
    static void read(const std::string& path) {
        auto parsed = parser::NetlistParser().parse_file(path);
        parsed.circuit->set_simulation_config(&parsed.config);
        parsed.circuit->expand_all_subcircuits();
    }

    std::filesystem::path before_;
};

}  // namespace

TEST_F(MessagePlaces, ALineOfTheNetlistBehindAnIncludedFile) {
    EXPECT_EQ(error("t\n.include parts/good.inc\nV1 a 0 1\nR1 a 0 1z2k\n").substr(0, 66),
              "line 4: Error parsing device 'R1': Invalid number format: '1z2k' (");
    // The first line of a statement, whatever stands between its parts
    EXPECT_EQ(error("t\n.include parts/good.inc\nV1 a 0 1\n* note\nR1 a 0\n* note\n+ nomodel\n"),
              "line 5: Error parsing device 'R1': Undefined resistor model: nomodel");
    EXPECT_EQ(error("t\n.include parts/good.inc\n.if (1 > 2)\nR1 a 0\n.endif\n.param p={nosuch}\n").substr(0, 26),
              "line 6: Error evaluating .");
    EXPECT_EQ(error("t\n.include parts/good.inc\n.subckt s a b\nR1 a b 1\n.ends\n.subckt s a b\nR1 a b 1\n.ends\n"),
              "line 6: Subcircuit 's' is already defined");
    EXPECT_EQ(error("t\n.include parts/good.inc\nV1 a 0 1\n.control\n.control\n.endc\n"),
              "line 5: Nested .CONTROL blocks are not allowed");
    EXPECT_EQ(error("t\n.include parts/good.inc\n.func f(x) {f(x)+v(a)}\nB1 a 0 V=f(1)\n").substr(0, 28),
              "line 4: .FUNC f calls itself");
}

TEST_F(MessagePlaces, ALineOfAnIncludedFile) {
    write("parts/bad.inc", "* bad\nR1 a 0 nomodel\n");
    write("parts/outer.inc", ".include good.inc\n\n.include bad.inc\n");
    write("parts/models.lib", "* lib\n.lib ff\nR9 a 0 1\n.endl\n.lib tt\n* note\n.model d d(is=x)\n.endl\n");
    write("parts/lost.inc", "* lost\n.include nosuch.inc\n");
    write("parts/loop.inc", "* loop\n\n.include loop.inc\n");
    EXPECT_EQ(error("t\n.include parts/bad.inc\n"),
              "line 2 of parts/bad.inc: Error parsing device 'R1': Undefined resistor model: nomodel");
    EXPECT_EQ(error("t\n.include parts/good.inc\n.include parts/outer.inc\n"),
              "line 2 of parts/bad.inc: Error parsing device 'R1': Undefined resistor model: nomodel");
    EXPECT_EQ(error("t\n.include parts/good.inc\n.lib parts/models.lib tt\n"),
              "line 7 of parts/models.lib: .MODEL d: is=x: Invalid number format: 'x' has no digits");
    EXPECT_EQ(error("t\n.include parts/lost.inc\n").substr(0, 60), "line 2 of parts/lost.inc: Cannot resolve include path '" +
              std::filesystem::canonical(dir_ / "parts").string().substr(0, 5));
    EXPECT_EQ(error("t\n.include parts/loop.inc\n").substr(0, 51), "line 3 of parts/loop.inc: Circular include detected");
}

// The elements of a body are read when the circuit is expanded
TEST_F(MessagePlaces, ALineOfASubcircuitBody) {
    const std::string head = "t\n.include parts/cell.inc\nV1 in 0 1\n";
    EXPECT_EQ(error(head + ".param width=1k\nX1 in 0 cell\n"), "none");
    EXPECT_EQ(error(head + "X1 in 0 cell\n").substr(0, 26), "line 4 of parts/cell.inc: ");
    // The .PARAM lines of a body, and the defaults on its .SUBCKT line
    write("parts/own.inc", ".subckt own a b\n.param r=1k\n.param q={r*nosuch}\nR1 a b {q}\n.ends\n"
                           ".subckt bad a b\n.param r=1k }\nR1 a b {r}\n.ends\n"
                           "\n.subckt def a b r={nosuch}\nR1 a b {r}\n.ends\n");
    EXPECT_EQ(error("t\n.include parts/own.inc\nV1 in 0 1\nX1 in 0 own\n").substr(0, 45),
              "line 3 of parts/own.inc: Error evaluating .PA");
    EXPECT_EQ(error("t\n.include parts/own.inc\nV1 in 0 1\nX1 in 0 bad\n"),
              "line 7 of parts/own.inc: Cannot read '}' of a .PARAM line in subcircuit 'bad'");
    EXPECT_EQ(error("t\n.include parts/own.inc\nV1 in 0 1\nX1 in 0 def\n").substr(0, 26), "line 11 of parts/own.inc: ");
    EXPECT_EQ(error(head + ".param width=1k\nX1 in 0 0 cell\n"),
              "line 5: Subcircuit instance 'X1' has 3 pins, but definition 'cell' expects 2 pins");
}

TEST_F(MessagePlaces, Warnings) {
    write("parts/odd.inc", "* odd\n.nosuch 1\nV2 b 0 SFFM(0 1 1k 9 1k)\nR2 b 0 1k\n");
    write("parts/body.inc", ".subckt s a b\nR1 a b 1k typo=1\n.ends\n");
    EXPECT_EQ(warnings("t\n.include parts/odd.inc\n.nothing\n.tran 1u 1m\n"),
              "Line 2 of parts/odd.inc: unknown directive .nosuch is ignored\n"
              "Line 3 of parts/odd.inc: SFFM: MDI 9 is limited to FC/FS = 1\n"
              "Line 3: unknown directive .nothing is ignored\n");
    EXPECT_EQ(warnings("t\n.include parts/body.inc\nV1 a 0 1\nX1 a 0 s\nX2 a 0 s\nR3 a 0 1k typo=2\n"),
              "Line 6: R3: 'typo=2' is not used\nLine 2 of parts/body.inc: X1.R1: 'typo=1' is not used\n");
}

// A file outside the working directory has its whole path; the netlist itself is never named
TEST_F(MessagePlaces, FilesOutsideTheWorkingDirectory) {
    write("parts/bad.inc", "* bad\nR1 a 0 nomodel\n");
    write("other/file", "");
    std::filesystem::current_path(dir_ / "other");
    EXPECT_EQ(error("t\n.include parts/bad.inc\n"), "line 2 of " + std::filesystem::canonical(dir_ / "parts/bad.inc").string() +
                                                        ": Error parsing device 'R1': Undefined resistor model: nomodel");
    EXPECT_EQ(error("t\n.include parts/good.inc\nR1 a 0 nomodel\n"),
              "line 3: Error parsing device 'R1': Undefined resistor model: nomodel");
}

// What is found only when every line has been read has the line of the element
// that names another one, or of the instance that closes the circle
TEST_F(MessagePlaces, ElementsThatAreNamedButMissing) {
    const std::string head = "t\n.include parts/good.inc\nV1 a 0 1\nR1 a 0 1k\nL1 a 0 1m\n";
    EXPECT_EQ(error(head + "F1 a 0 V9 2\n"), "line 6: F1: no element is named V9");
    EXPECT_EQ(error(head + "\nH1 b 0 V9 2\n"), "line 7: H1: no element is named V9");
    EXPECT_EQ(error(head + "F1 a 0 R1 2\n"), "line 6: Error parsing device 'F1': CCCS control must reference a voltage source (V<name>)");
    EXPECT_EQ(error(head + "K1 L1 L2 0.5\n"), "line 6: K1: no element is named L2");
    EXPECT_EQ(error(head + "K1 L1 R1 0.5\n"), "line 6: Error parsing device 'K1': Mutual inductance must reference inductors (L<name>), not 'R1'");
    EXPECT_EQ(error(head + ".model s sw(it=1)\nW1 a 0 V9 s\n").substr(0, 8), "line 7: ");
    EXPECT_EQ(error(head + "B1 b 0 V=I(V9)\n").substr(0, 8), "line 6: ");

    write("parts/coils.inc", ".subckt coils a b\nL1 a b 1m\n\nK1 L1 L2 0.5\n.ends\n");
    EXPECT_EQ(error("t\n.include parts/coils.inc\nV1 a 0 1\nX1 a 0 coils\n"),
              "line 4 of parts/coils.inc: X1.K1: no element is named X1.L2");
}

TEST_F(MessagePlaces, SubcircuitsThatHoldThemselves) {
    write("parts/circle.inc", "* circle\n.subckt one a b\nR1 a b 1\nX1 a b two\n.ends\n"
                              ".subckt two a b\nR1 a b 1\n\nX1 a b one\n.ends\n");
    EXPECT_EQ(error("t\n.include parts/circle.inc\nV1 a 0 1\nX1 a 0 one\n"),
              "line 9 of parts/circle.inc: Circular subcircuit reference detected: ONE -> TWO -> ONE");
}

// A sweep of a parameter reads the netlist again for each value
TEST_F(MessagePlaces, ANetlistThatIsReadAgain) {
    write("main.cir", "t\n.include parts/root.inc\nV1 a 0 1\n.param r=1k\n.dc param r 1k 3k 1k\n");
    write("parts/root.inc", "* root\n\n.if (r > 2k)\nR1 a 0 nomodel\n.else\nR1 a 0 {r}\n.endif\n");
    const auto parsed = parser::NetlistParser().parse_file((dir_ / "main.cir").string());
    ASSERT_TRUE(parsed.config.read_with_parameters);
    try {
        parsed.config.read_with_parameters({{"r", 3e3}}, 300.15);
        FAIL() << "the model does not exist";
    } catch (const parser::ParseError& e) {
        EXPECT_EQ(e.place(), "line 4 of parts/root.inc");
        EXPECT_EQ(e.line(), 4u);
        EXPECT_EQ(e.file(), "parts/root.inc");
        EXPECT_STREQ(e.what(), "r = 3000: Error parsing device 'R1': Undefined resistor model: nomodel");
    }
}
