// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// A device that cannot be evaluated stops the analysis with its own message,
// whether the devices are stamped on one thread or, from 10000 of them on, on
// several (ParallelDeviceStamper). An exception must not leave an OpenMP
// region: it would end the program.

#include <gtest/gtest.h>

#include <map>
#include <stdexcept>
#include <string>

#ifdef _OPENMP
#include <omp.h>
#endif

#include "kirimaspice/devices/device_evaluation_error.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/solvers/parallel_stamper.hpp"

using namespace kirimaspice;

namespace {

std::string ladder(int resistors) {
    std::string deck = "ladder\nV1 n0 0 DC 1\n";
    for (int k = 0; k < resistors; ++k) {
        deck += "R" + std::to_string(k) + " n" + std::to_string(k) + " n" + std::to_string(k + 1) + " 1\n";
    }
    return deck + "Rend n" + std::to_string(resistors) + " 0 1k\n";
}

class ParallelStampingErrors : public ::testing::Test {
#ifdef _OPENMP
protected:
    void SetUp() override { omp_set_num_threads(4); }
    void TearDown() override { omp_set_num_threads(threads_); }

private:
    const int threads_ = omp_get_max_threads();
#endif
};

}  // namespace

// Of several failing devices the first is reported, on any number of threads.
TEST_F(ParallelStampingErrors, FirstFailingDeviceIsReported) {
    parser::NetlistParser parser;
    const auto parsed = parser.parse_string(ladder(200) + ".op\n.end\n");
    const auto& devices = parsed.circuit->get_devices();
    std::map<const devices::Device*, std::size_t> place;
    for (std::size_t i = 0; i < devices.size(); ++i) place[devices[i].get()] = i;

    MNASystem mna;
    mna.resize(static_cast<std::uint32_t>(parsed.circuit->num_nodes() - 1),
               static_cast<std::uint32_t>(parsed.circuit->get_voltage_sources().size()));
    solvers::ThreadLocalMNAManager systems;
    for (const std::size_t first : {std::size_t{0}, std::size_t{77}, devices.size() - 1}) {
        try {
            solvers::ParallelDeviceStamper::execute(
                devices, mna, systems,
                [&](const devices::Device& device, MNASystem&) {
                    if (const auto i = place.at(&device); i >= first) throw std::runtime_error(std::to_string(i));
                },
                {.threshold = 1, .enable_profiling = false});
            FAIL() << "no error from device " << first;
        } catch (const std::runtime_error& error) {
            EXPECT_EQ(error.what(), std::to_string(first));
        }
    }
}

// The modulus of B1 is V(n0) - 1 = 0 at the operating point.
TEST_F(ParallelStampingErrors, LargeCircuitFailsAsASmallOneDoes) {
    const auto message = [](int resistors) -> std::string {
        parser::NetlistParser parser;
        const auto parsed = parser.parse_string(
            ladder(resistors) + "B1 x 0 V=idtmod(V(n0),0,V(n0)-1)\nRx x 0 1k\n.op\n.end\n");
        solvers::DCSolver solver(*parsed.circuit, parsed.config);
        DenseVector solution;
        SolverStats stats;
        try {
            solver.solve(solution, stats);
        } catch (const devices::DeviceEvaluationError& error) {
            return error.what();
        }
        return "no error";
    };
    const auto small = message(50);
    EXPECT_NE(small.find("B1"), std::string::npos) << small;
    EXPECT_EQ(message(10050), small);
}
