// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// A transient saves the state of the devices before a step and restores it
// when the step is given up (Device::save_state, Device::restore_state).
// TR-BDF2 accepts the point of its first stage before it solves the second
// (TransientSolver::solve_timestep_tr_bdf2), so a second stage that does
// not converge leaves that point in the devices' histories unless
// restore_state takes it out again. Here each device saves its state,
// accepts a point and restores: the companion it stamps for the next step
// is then the one it stamped before.
//
// The level-1 and level-3 MOSFETs are not here: with a model card they
// stamp no capacitance in a transient (KNOWN_ISSUES), so nothing in their
// stamps shows their history.

#include <gtest/gtest.h>

#include <cmath>
#include <string>
#include <vector>

#include "kirimaspice/devices/device.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"

using namespace kirimaspice;

namespace {

struct Case {
    const char* name;
    const char* device;   // the name of the device under test
    const char* netlist;  // its element line and model card
};

// The companion a device stamps for a trapezoidal step of 1 ns at given
// node voltages
MNASystem stamped(const devices::Device& device, std::uint32_t nodes, std::uint32_t branches,
                  const DenseVector& x) {
    MNASystem mna;
    mna.resize(nodes, branches);
    mna.zero();
    device.stamp_transient(mna, x, 1e-9, IntegrationMethod::TRAPEZOIDAL, nullptr, nullptr);
    return mna;
}

// Node k at (0.2 + 0.3 k) scale volts, so that the voltages between the
// nodes change with scale: as the stamps take it (node k at element k - 1)
// and as accept_solution takes it (ground at element 0)
Real node_voltage(std::uint32_t k, Real scale) {
    return (0.2 + 0.3 * k) * scale;
}
DenseVector stamp_vector(std::uint32_t nodes, std::uint32_t branches, Real scale) {
    DenseVector x(nodes + branches, 0.0);
    for (std::uint32_t k = 1; k <= nodes; ++k) {
        x[k - 1] = node_voltage(k, scale);
    }
    return x;
}
DenseVector accepted_vector(std::uint32_t nodes, Real scale) {
    DenseVector x(nodes + 1, 0.0);
    for (std::uint32_t k = 1; k <= nodes; ++k) {
        x[k] = node_voltage(k, scale);
    }
    return x;
}

Real largest_difference(const MNASystem& a, const MNASystem& b) {
    Real worst = 0.0;
    EXPECT_EQ(a.G.values.size(), b.G.values.size());
    for (std::size_t i = 0; i < a.G.values.size() && i < b.G.values.size(); ++i) {
        EXPECT_EQ(a.G.rows[i], b.G.rows[i]);
        EXPECT_EQ(a.G.cols[i], b.G.cols[i]);
        worst = std::max(worst, std::abs(a.G.values[i] - b.G.values[i]));
    }
    for (std::size_t i = 0; i < a.b.size(); ++i) {
        worst = std::max(worst, std::abs(a.b[i] - b.b[i]));
    }
    return worst;
}

}  // namespace

TEST(DeviceStateRestore, APointGivenUpLeavesNoTraceInTheNextStep) {
    const Case cases[] = {
        {"capacitor", "C1", "C1 a b 1p"},
        {"inductor", "L1", "L1 a b 1u"},
        {"diode", "D1", "D1 a b dm\n.model dm D cjo=1p tt=1n"},
        {"bipolar transistor", "Q1", "Q1 a b c qm\n.model qm NPN is=1e-14 cje=1p cjc=1p tf=1n"},
        {"JFET", "J1", "J1 a b c jm\n.model jm NJF cgs=1p cgd=1p"},
        {"MESFET", "Z1", "Z1 a b c zm\n.model zm NMF cgs=1p cgd=0.5p cds=0.1p"},
        {"BSIM3", "M1", "M1 a b c d mm W=10u L=1u\n.model mm nmos level=8"},
        {"BSIM4", "M1", "M1 a b c d mm W=10u L=1u\n.model mm nmos level=14"},
        {"SiC MOSFET", "M1", "M1 a b c mm\n.model mm nmos level=10 cgso=1n cgdo=0.5n w=1e-3"},
        {"GaN HEMT", "M1", "M1 a b c mm\n.model mm nmos level=11 cgs=1p cgd=0.5p cds=0.1p"},
        {"FinFET", "M1", "M1 a b c mm\n.model mm nmos level=12 cgs=1p cgd=0.5p"},
        {"VDMOS", "M1",
         "M1 a b c mm\n.model mm nmos level=20 cgs=1p cgdmax=0.5p cgdmin=0.1p cds=0.1p"},
        {"IGBT", "M1", "M1 a b c mm\n.model mm nmos level=21"},
    };
    const Real gamma = 2.0 - std::sqrt(2.0);
    // The point given up: one of a whole trapezoidal step, and the stage
    // point of TR-BDF2
    for (const bool stage_point : {false, true}) {
        for (const Case& c : cases) {
            const std::string what =
                std::string(c.name) + (stage_point ? ", a stage point" : ", a whole step");
            parser::NetlistParser parser;
            // Resistors to ground keep every node in the circuit
            const std::string netlist = std::string("state\n") + c.netlist +
                                        "\nRa a 0 1k\nRb b 0 1k\nRc c 0 1k\nRd d 0 1k\n.end\n";
            auto parsed = parser.parse_string(netlist);
            auto device = parsed.circuit->get_device(c.device);
            ASSERT_TRUE(device) << what;
            const std::uint32_t nodes = parsed.circuit->num_nodes();
            const std::uint32_t branches =
                static_cast<std::uint32_t>(parsed.circuit->get_voltage_sources().size());

            // An operating point and one accepted step make a history
            device->accept_operating_point(accepted_vector(nodes, 1.0));
            stamped(*device, nodes, branches, stamp_vector(nodes, branches, 1.1));
            device->accept_solution(accepted_vector(nodes, 1.1));

            const DenseVector guess = stamp_vector(nodes, branches, 1.25);
            const MNASystem before = stamped(*device, nodes, branches, guess);

            device->save_state();
            if (stage_point) {
                TR_BDF2_Coefficients stage{};
                stage.stage = 1;
                stage.gamma = gamma;
                stage.stage_dt = gamma * 1e-9;
                stage.full_dt = 1e-9;
                MNASystem mna;
                mna.resize(nodes, branches);
                mna.zero();
                device->stamp_transient(mna, guess, stage.stage_dt, IntegrationMethod::TR_BDF2,
                                        nullptr, &stage);
            } else {
                stamped(*device, nodes, branches, guess);
            }
            device->accept_solution(accepted_vector(nodes, 0.7));
            const MNASystem with_the_point = stamped(*device, nodes, branches, guess);
            device->restore_state();
            const MNASystem after = stamped(*device, nodes, branches, guess);

            // A whole step moves the companion of every device here; the
            // capacitor and the inductor keep a stage point beside their
            // history, where the trapezoidal rule does not read it
            if (!stage_point) {
                EXPECT_GT(largest_difference(before, with_the_point), 0.0) << what;
            }
            EXPECT_EQ(largest_difference(before, after), 0.0) << what;
        }
    }
}
