// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// A file is found relative to the file that names it (REFERENCE_MANUAL,
// Lines), also a library that an included file names with .LIB: the
// netlist includes sub/inc.cir, whose `.lib models.lib tt` names
// sub/models.lib. ngspice-47 finds it there (run 2026-11-21); before, the
// library was looked for next to the netlist and not found.

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>

#include "gtest_output.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"

using namespace kirimaspice;

namespace {

void write(const std::filesystem::path& path, const std::string& text) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream(path) << text;
}

// The netlist's V(a): 4 V behind 1 kOhm with what its `lines` put from a to 0
double voltage_with(const std::filesystem::path& dir, const std::string& lines) {
    write(dir / "main.cir", "t\nV1 in 0 4\nR1 in a 1k\n" + lines + ".end\n");
    parser::NetlistParser parser;
    auto parsed = parser.parse_file((dir / "main.cir").string());
    solvers::DCSolver solver(*parsed.circuit, parsed.config);
    DenseVector x;
    SolverStats stats;
    EXPECT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS);
    return x.at(parsed.circuit->get_node_id("a") - 1);
}

}  // namespace

TEST(LibraryPaths, LibraryOfAnIncludedFileIsFoundNextToIt) {
    const auto dir = kirimaspice::test::test_output_path("netlist").parent_path();
    write(dir / "sub" / "models.lib", ".lib tt\nR2 a 0 3k\n.endl tt\n");
    write(dir / "sub" / "inc.cir", ".lib models.lib tt\n");
    write(dir / "main.cir", "t\nV1 in 0 4\nR1 in a 1k\n.include sub/inc.cir\n.end\n");
    parser::NetlistParser parser;
    auto parsed = parser.parse_file((dir / "main.cir").string());
    solvers::DCSolver solver(*parsed.circuit, parsed.config);
    DenseVector x;
    SolverStats stats;
    ASSERT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS);
    EXPECT_NEAR(x[parsed.circuit->get_node_id("a") - 1], 3.0, 1e-9);  // 4 V * 3k / (1k + 3k)
}

// A kit names its files from the directory that holds the kit: kit/all.lib has
// .include "kit/cells/x.inc", and that file "kit/cells/y.inc". ngspice-47 finds
// them from the netlist's directory (run 2027-01-02), and also from that of a
// file between the two; there it begins at the outer end.
TEST(LibraryPaths, AFileIsLookedForOutwardsToTheNetlist) {
    const auto dir = kirimaspice::test::test_output_path("netlist").parent_path();
    write(dir / "kit" / "all.lib", ".lib tt\n.include \"kit/cells/x.inc\"\n.endl\n");
    write(dir / "kit" / "cells" / "x.inc", ".include \"kit/cells/y.inc\"\n.lib kit/cells/z.lib s\n");
    write(dir / "kit" / "cells" / "y.inc", "R2 a 0 6k\n");
    write(dir / "kit" / "cells" / "z.lib", ".lib s\nR3 a 0 6k\n.endl\n");
    EXPECT_NEAR(voltage_with(dir, ".lib \"kit/all.lib\" tt\n"), 3.0, 1e-9);
    // The nearest counts
    write(dir / "kit" / "cells" / "kit" / "cells" / "y.inc", "R2 a 0 1k\n");
    EXPECT_NEAR(voltage_with(dir, ".lib kit/all.lib tt\n"), 4.0 * 6.0 / 13.0, 1e-9);
    write(dir / "kit" / "cells" / "x.inc", ".include kit/none.inc\n");
    EXPECT_THROW(voltage_with(dir, ".lib kit/all.lib tt\n"), parser::ParseError);
}

// The section may stand after a tab, as in ngspice-42 (run 2026-12-18), the
// file may be in quotes and then hold blanks, and a ';' comment ends any of
// the lines (REFERENCE_MANUAL, Lines). Before, only a space ended the file
// name, quotes or not, and a comment belonged to the name of the section.
TEST(LibraryPaths, SectionAfterATabQuotesAndComments) {
    const auto dir = kirimaspice::test::test_output_path("netlist").parent_path();
    write(dir / "my models" / "fast models.lib", ".lib tt ; typical\nR2 a 0 3k\n.endl tt ; end\n");
    write(dir / "my models" / "inc.cir", ".lib 'fast models.lib'\ttt\n");
    for (const std::string line : {".lib \"my models/fast models.lib\" tt", ".lib 'my models/fast models.lib'\tTT ; here",
                                   ".include my models/inc.cir"}) {
        SCOPED_TRACE(line);
        write(dir / "main.cir", "t\nV1 in 0 4\nR1 in a 1k\n" + line + "\n.end\n");
        parser::NetlistParser parser;
        auto parsed = parser.parse_file((dir / "main.cir").string());
        solvers::DCSolver solver(*parsed.circuit, parsed.config);
        DenseVector x;
        SolverStats stats;
        ASSERT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS);
        EXPECT_NEAR(x[parsed.circuit->get_node_id("a") - 1], 3.0, 1e-9);  // 4 V * 3k / (1k + 3k)
    }
}

TEST(LibraryPaths, CommentsOnIncludesAndLibrarySections) {
    const auto dir = kirimaspice::test::test_output_path("netlist").parent_path();
    for (const std::string note : {" ; note\n", " $ note\n", " //note\n"}) {
        SCOPED_TRACE(note);
        write(dir / "inc" / "r.inc", note.substr(1) + "R1 in a 1k" + note + ".lib 'l.lib' TT" + note);
        write(dir / "inc" / "l.lib", ".lib TT" + note + "R2 a 0 3k" + note + ".endl TT" + note);
        write(dir / "main.cir", "t\nV1 in 0 4\n.include inc//r.inc" + note + ".end\n");
        parser::NetlistParser parser;
        auto parsed = parser.parse_file((dir / "main.cir").string());
        solvers::DCSolver solver(*parsed.circuit, parsed.config);
        DenseVector x;
        SolverStats stats;
        ASSERT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS);
        EXPECT_NEAR(x.at(parsed.circuit->get_node_id("a") - 1), 3.0, 1e-9);
    }
}

TEST(LibraryPaths, QuotedNamesPreserveCommentMarkers) {
    const auto dir = kirimaspice::test::test_output_path("netlist").parent_path();
    write(dir / "r $ load.inc", "R1 in 0 1k // first line\n");
    write(dir / "main.cir", "t\n.include \"r $ load.inc\" // load\n.end\n");
    parser::NetlistParser parser;
    EXPECT_NE(parser.parse_file_legacy((dir / "main.cir").string())->get_device("R1"), nullptr);
}

// .INCLUDE in a section of a library, and .LIB in a file that it includes, at
// any depth (docs/spec/MODEL_LIBRARIES.md, rule 1). ngspice-47 reads them (run
// 2027-01-02); before, such an .INCLUDE was named in a warning and ignored.
TEST(LibraryPaths, IncludesAndLibrariesInOneAnother) {
    const auto dir = kirimaspice::test::test_output_path("netlist").parent_path();
    write(dir / "pdk" / "all.lib", ".lib tt\n.include 'corner/tt.inc'\n.endl\n.lib ff\n.inc corner/ff.inc\n.endl\n"
                                   ".lib load\nR2 a 0 3k\n.endl\n");
    write(dir / "pdk" / "corner" / "tt.inc", ".lib ../all.lib load\n");
    write(dir / "pdk" / "corner" / "ff.inc", ".include values.inc\n.lib own.lib r\n");
    write(dir / "pdk" / "corner" / "values.inc", ".param rload=1k\n");
    write(dir / "pdk" / "corner" / "own.lib", ".lib r\nR2 a 0 {rload}\n.endl\n");
    EXPECT_NEAR(voltage_with(dir, ".lib pdk/all.lib tt\n"), 3.0, 1e-9);  // 4 V * 3k / (1k + 3k)
    EXPECT_NEAR(voltage_with(dir, ".lib pdk/all.lib FF\n"), 2.0, 1e-9);  // 4 V * 1k / (1k + 1k)
    // A library that is not next to the file that names it: from the netlist's directory
    write(dir / "pdk" / "corner" / "ff.inc", ".lib pdk/all.lib load\n");
    EXPECT_NEAR(voltage_with(dir, ".lib pdk/all.lib ff\n"), 3.0, 1e-9);
}

TEST(LibraryPaths, CirclesOfIncludesAndLibraries) {
    const auto dir = kirimaspice::test::test_output_path("netlist").parent_path();
    const auto error = [&](const std::string& lines) {
        try {
            voltage_with(dir, lines);
        } catch (const parser::ParseError& e) {
            const std::string what = e.what();
            return e.place() + ": " + what.substr(0, what.find(':'));
        }
        return std::string("none");
    };
    write(dir / "a.lib", ".lib s\n.include b.inc\n.endl\n");
    write(dir / "b.inc", "* b\n.lib a.lib s\n");
    const auto line = [&](int number, const char* file) {
        const auto below = std::filesystem::canonical(dir / file).lexically_relative(std::filesystem::current_path());
        return "line " + std::to_string(number) + " of " + (*below.begin() == ".." ? std::filesystem::canonical(dir / file) : below).string();
    };
    EXPECT_EQ(error(".lib a.lib s\n"), line(2, "b.inc") + ": Circular library include detected");
    EXPECT_EQ(error(".include b.inc\n"), line(2, "a.lib") + ": Circular include detected");
    // Ten files, each in the one before it, are read; an eleventh is too many
    for (int k = 1; k <= 11; ++k) {
        write(dir / ("n" + std::to_string(k) + ".lib"),
              k == 11 ? "R2 a 0 3k\n" : (k % 2 ? ".include n" : ".lib n") + std::to_string(k + 1) + ".lib\n");
    }
    EXPECT_NEAR(voltage_with(dir, ".include n2.lib\n"), 3.0, 1e-9);
    EXPECT_NE(error(".include n1.lib\n").find("Include depth limit exceeded"), std::string::npos);
}
