// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// tests/unit/test_raw_writer.cpp
#include <gtest/gtest.h>

#include "kirimaspice/output/raw_binary_writer.hpp"
#include "kirimaspice/output/raw_writer.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <locale>
#include <sstream>
#include <string>
#include <unistd.h>
#include <vector>

using namespace kirimaspice;

namespace {

struct RawPlot {
    std::size_t num_variables = 0;
    std::vector<std::string> names;           // variable names in header order
    std::vector<std::vector<double>> points;  // values of each point, variable 0 first
};

// Read the first plot of an ASCII raw file: in each point, the first value
// is on the line with the point index and the others follow, one per line.
RawPlot read_ascii_raw(const std::filesystem::path& path) {
    std::ifstream in(path);
    RawPlot plot;
    std::string line;
    bool in_variables = false;
    while (std::getline(in, line) && line != "Values:") {
        if (line.rfind("No. Variables:", 0) == 0) {
            plot.num_variables = std::stoul(line.substr(14));
        } else if (line == "Variables:") {
            in_variables = true;
        } else if (in_variables) {
            std::istringstream fields(line);
            std::size_t index = 0;
            std::string name;
            fields >> index >> name;
            plot.names.push_back(name);
        }
    }
    while (std::getline(in, line) && !line.empty()) {
        std::istringstream fields(line);
        if (line.front() != '\t') {
            std::size_t index = 0;
            double value = 0.0;
            fields >> index >> value;
            plot.points.push_back({value});
        } else {
            double value = 0.0;
            fields >> value;
            plot.points.back().push_back(value);
        }
    }
    return plot;
}

}  // namespace

// Each point of a raw file holds one value per variable in the header. The
// operating point has no scale variable, so its first value is v(in).
TEST(RawWriter, OperatingPointHasOneValuePerVariable) {
    const auto path = std::filesystem::path(testing::TempDir()) / "raw_writer_op.raw";
    std::filesystem::remove(path);
    {
        output::RawWriter writer(path.string(), false);
        writer.write_dc({"0", "in", "out"}, DenseVector{1.0, 0.5}, {"V1"}, DenseVector{-1e-3});
    }

    const RawPlot plot = read_ascii_raw(path);
    EXPECT_EQ(plot.num_variables, 3u);
    ASSERT_EQ(plot.points.size(), 1u);
    ASSERT_EQ(plot.points[0].size(), 3u);
    EXPECT_DOUBLE_EQ(plot.points[0][0], 1.0);
    EXPECT_DOUBLE_EQ(plot.points[0][1], 0.5);
    EXPECT_DOUBLE_EQ(plot.points[0][2], -1e-3);
    std::filesystem::remove(path);
}

// Only the node "0" is ground; a node named GND is written like any other,
// in lower case as every signal name.
TEST(RawWriter, NodeNamedGndIsAVariable) {
    const auto path = std::filesystem::path(testing::TempDir()) / "raw_writer_gnd.raw";
    std::filesystem::remove(path);
    {
        output::RawWriter writer(path.string(), false);
        writer.write_dc({"0", "a", "GND"}, DenseVector{1.0, 0.75}, {"V1"}, DenseVector{2.5e-4});
    }

    const RawPlot plot = read_ascii_raw(path);
    EXPECT_EQ(plot.names, (std::vector<std::string>{"v(a)", "v(gnd)", "i(v1)"}));
    ASSERT_EQ(plot.points.size(), 1u);
    ASSERT_EQ(plot.points[0].size(), 3u);
    EXPECT_DOUBLE_EQ(plot.points[0][1], 0.75);
    std::filesystem::remove(path);
}

namespace {

// More points than one part of the file holds, with the numbers that are the
// hardest to write; every third point lacks its last node and its branch
solvers::TransientResult many_points() {
    const std::vector<Real> hard{0.0, -0.0, 1.0 / 3.0, -2.5e-13, 1e-310, 1.7976931348623157e308, 9.9999999999995e-5,
                                 std::numeric_limits<Real>::infinity(), -std::numeric_limits<Real>::infinity()};
    solvers::TransientResult result;
    for (std::size_t k = 0; k < 6000; ++k) {
        const Real t = static_cast<Real>(k) * 1.1e-12;
        result.timepoints.push_back({t, {hard[k % hard.size()], std::sin(t * 1e9)}, {std::exp(-t * 1e9)}});
        if (k % 3 == 2) {
            result.timepoints.back().node_voltages.pop_back();
            result.timepoints.back().branch_currents.pop_back();
        }
    }
    return result;
}

std::vector<Real> values_of(const solvers::TimePoint& point) {
    const bool whole = point.node_voltages.size() == 2;
    return {point.time, point.node_voltages[0], whole ? point.node_voltages[1] : 0.0,
            whole ? point.branch_currents[0] : 0.0};
}

/// What the writer leaves in the file behind the line `marker`
template <class Writer>
std::string body_of_transient(const solvers::TransientResult& result, const std::string& marker) {
    const auto path = std::filesystem::path(testing::TempDir()) / ("raw_body_" + marker + std::to_string(::getpid()));
    Writer(path.string(), false).write_transient({"0", "a", "b"}, {"V1"}, result);
    std::ifstream in(path, std::ios::binary);
    const std::string all((std::istreambuf_iterator<char>(in)), {});
    std::filesystem::remove(path);
    const auto at = all.find(marker + ":\n");
    EXPECT_NE(at, std::string::npos);
    return all.substr(at + marker.size() + 2);
}

}  // namespace

// Every number as printf writes it with 13 digits, for each point the index
// and the first value on one line and each further value on its own
TEST(RawWriter, TransientHasEveryValueOfEveryPoint) {
    const auto result = many_points();
    std::string expected;
    for (std::size_t k = 0; k < result.timepoints.size(); ++k) {
        expected += std::to_string(k);
        for (const Real value : values_of(result.timepoints[k])) {
            char text[40];
            std::snprintf(text, sizeof(text), "\t%.12e\n", value);
            expected += text;
        }
    }
    EXPECT_TRUE(body_of_transient<output::RawWriter>(result, "Values") == expected + "\n");
}

// The global C++ locale of a host program may group the digits of a number
TEST(RawWriter, CountsHaveNoSeparators) {
    struct Grouping : std::numpunct<char> {
        char do_thousands_sep() const override { return '.'; }
        std::string do_grouping() const override { return "\3"; }
    };
    struct Host {
        std::locale before = std::locale::global(std::locale(std::locale::classic(), new Grouping));
        ~Host() { std::locale::global(before); }
    } const host;
    const auto path = std::filesystem::path(testing::TempDir()) / ("raw_grouping_" + std::to_string(::getpid()));
    for (const bool binary : {false, true}) {
        if (binary) {
            output::RawBinaryWriter(path.string(), false).write_transient({"0", "a", "b"}, {"V1"}, many_points());
        } else {
            output::RawWriter(path.string(), false).write_transient({"0", "a", "b"}, {"V1"}, many_points());
        }
        std::ifstream in(path, std::ios::binary);
        const std::string all((std::istreambuf_iterator<char>(in)), {});
        EXPECT_NE(all.find("\nNo. Points: 6000\n"), std::string::npos) << all.substr(0, 300);
    }
    std::filesystem::remove(path);
}

// Every number as it is, with nothing between them
TEST(RawBinaryWriter, TransientHasEveryValueOfEveryPoint) {
    const auto result = many_points();
    std::vector<Real> expected;
    for (const auto& point : result.timepoints) {
        const auto values = values_of(point);
        expected.insert(expected.end(), values.begin(), values.end());
    }
    const std::string body = body_of_transient<output::RawBinaryWriter>(result, "Binary");
    ASSERT_EQ(body.size(), expected.size() * sizeof(Real));
    EXPECT_EQ(std::memcmp(body.data(), expected.data(), body.size()), 0);
}
