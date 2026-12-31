// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// SPICE3 limits the gate voltage of a FET between Newton iterations
// (DEVfetlim, core::limit_fet_gate_step) and its drain voltage (DEVlimvds,
// core::limit_fet_drain_step). The MOSFETs of levels 1 and 3, BSIM4 and the MESFET evaluate
// at the limited voltages and say so (limited_in_last_stamp), so that the
// solver does not accept such an iteration; at a converged iterate nothing
// is limited.

#include <fmt/format.h>
#include <gtest/gtest.h>

#include <cmath>
#include <map>
#include <string>
#include <utility>

#include "kirimaspice/core/device_utils.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"

using namespace kirimaspice;

TEST(FetLimiting, GateStepFollowsTheRegions) {
    // vto = 1 V: vtox = 4.5 V; hi = 2|vold - vto| + 2, lo = |vold - vto| + 1
    using core::limit_fet_gate_step;
    // off (vold < vto): a rise stops at vto + 0.5, or at vold + lo below it
    EXPECT_DOUBLE_EQ(limit_fet_gate_step(10.0, 0.0, 1.0), 1.5);
    EXPECT_DOUBLE_EQ(limit_fet_gate_step(0.5, 0.0, 1.0), 0.5);
    // (a rise to vto + 0.5 or less is always below vold + lo, so unchanged)
    EXPECT_DOUBLE_EQ(limit_fet_gate_step(1.4, -2.0, 1.0), 1.4);
    // off: a fall of more than hi stops at vold - hi
    EXPECT_DOUBLE_EQ(limit_fet_gate_step(-20.0, 0.0, 1.0), -4.0);
    // middle (vto <= vold < vtox): a rise stops at vto + 4, a fall at vto - 0.5
    EXPECT_DOUBLE_EQ(limit_fet_gate_step(10.0, 2.0, 1.0), 5.0);
    EXPECT_DOUBLE_EQ(limit_fet_gate_step(-3.0, 2.0, 1.0), 0.5);
    // on (vold >= vtox): hi = 12, lo = 6 from vold = 6
    EXPECT_DOUBLE_EQ(limit_fet_gate_step(20.0, 6.0, 1.0), 18.0);
    EXPECT_DOUBLE_EQ(limit_fet_gate_step(5.0, 6.0, 1.0), 5.0);
    EXPECT_DOUBLE_EQ(limit_fet_gate_step(-10.0, 6.0, 1.0), 3.0);
    // converged
    EXPECT_DOUBLE_EQ(limit_fet_gate_step(2.345, 2.345, 1.0), 2.345);
}

namespace {

// The gate of a JFET is a junction too: whichever of the three rules stops a
// step first decides (core::limit_jfet_gate_step), here for VTO = -2 V
TEST(FetLimiting, JfetGateStepByTheRuleThatStopsFirst) {
    constexpr Real vto = -2.0;
    const Real nvt = core::compute_thermal_voltage(300.15);
    const Real vcrit = core::compute_vcrit(nvt, 1e-14);
    const auto step = [&](Real vold, Real vnew) { return core::limit_jfet_gate_step(vnew, vold, nvt, vcrit, vto); };
    EXPECT_DOUBLE_EQ(step(0.7, 5.0), 0.7 + nvt * std::log(1.0 + 4.3 / nvt));  // the junction, forward
    EXPECT_DOUBLE_EQ(step(-0.2, -10.0), -1.4);                                // the junction, reverse
    EXPECT_DOUBLE_EQ(step(-1.5, -10.0), vto - 0.5);                           // the gate, turning off
    EXPECT_DOUBLE_EQ(step(-3.0, 5.0), vto + 0.5);                             // the gate, turning on
    EXPECT_DOUBLE_EQ(step(-1.0, -1.0), -1.0);
}

// Stamp the first device of netlist twice: at a point far from the last
// evaluation (0 V everywhere), then at the same point again
std::pair<bool, bool> limited_far_then_same(const std::string& netlist, const std::string& name,
                                            const DenseVector& v) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string(netlist);
    const auto device = parsed.circuit->get_device(name);
    MNASystem mna;
    mna.resize(static_cast<std::uint32_t>(v.size()), 0);
    mna.zero();
    device->stamp_dc_nonlinear(mna, v);
    const bool far = device->limited_in_last_stamp();
    // Converge onto the limited point and stamp there twice
    for (int i = 0; i < 20; ++i) {
        mna.zero();
        device->stamp_dc_nonlinear(mna, v);
    }
    return {far, device->limited_in_last_stamp()};
}

}  // namespace

TEST(FetLimiting, Level1MosfetLimitsALargeStep) {
    // d = 1, g = 2: VGS from 0 to 10 V is limited (vto + 0.5 from off); the
    // same point, once reached by repeated stamps, is not
    const auto [far, same] =
        limited_far_then_same("t\nM1 1 2 0 0 NM\n.model NM NMOS LEVEL=1 VTO=1 KP=1e-4\n.end\n", "M1",
                              DenseVector{10.0, 10.0});
    EXPECT_TRUE(far);
    EXPECT_FALSE(same);
}

TEST(FetLimiting, MesfetLimitsALargeStep) {
    const auto [far, same] =
        limited_far_then_same("t\nZ1 1 2 0 ZM\n.model ZM NMF VTO=-2 BETA=0.01 LAMBDA=0.05\n.end\n",
                              "Z1", DenseVector{10.0, 5.0});
    EXPECT_TRUE(far);
    EXPECT_FALSE(same);
}

// The two rules together: the voltage that the gate rule does not take
// follows the iterate, before the drain rule takes VDS
TEST(FetLimiting, GateAndDrainStepsTogether) {
    using core::FetVoltages;
    using core::limit_fet_steps;
    const auto expect = [](const FetVoltages& got, Real vgs, Real vds) {
        EXPECT_DOUBLE_EQ(got.vgs, vgs);
        EXPECT_DOUBLE_EQ(got.vds, vds);
    };
    // From off: VGS stops at vth + 0.5 and VGD stays 0 V
    expect(limit_fet_steps({10.0, 10.0}, {0.0, 0.0}, 1.0), 1.5, 1.5);
    // VGS does not move, VDS stops at 4 V
    expect(limit_fet_steps({2.0, 10.0}, {2.0, 1.0}, 1.0), 2.0, 4.0);
    // Reverse: VGD rises from 1 V to vth + 4 of the proposed 13 V, VGS stays 3 V
    expect(limit_fet_steps({3.0, -10.0}, {0.0, -1.0}, 1.0), 3.0, -2.0);
    // Reverse: VGD does not move, VDS stops at -4 V and VGS follows it
    expect(limit_fet_steps({-8.0, -10.0}, {1.0, -1.0}, 1.0), -2.0, -4.0);
    // Within the limits the iterate comes back exactly
    EXPECT_EQ(limit_fet_steps({0.3, 0.7}, {0.1, 0.2}, 1.0), (FetVoltages{0.3, 0.7}));
    EXPECT_EQ(limit_fet_steps({0.3, -0.7}, {0.1, -0.2}, 1.0), (FetVoltages{0.3, -0.7}));
}

namespace {

using Stamp = std::map<std::pair<int, int>, Real>;  // column -1 is the right-hand side

Stamp stamp_at(const devices::Device& device, Real v1, Real v2) {
    MNASystem mna;
    mna.resize(2, 0);
    mna.zero();
    device.stamp_dc_nonlinear(mna, DenseVector{v1, v2});
    Stamp s;
    for (std::size_t k = 0; k < mna.G.nnz(); ++k) {
        s[{static_cast<int>(mna.G.rows[k]), static_cast<int>(mna.G.cols[k])}] += mna.G.values[k];
    }
    for (int i = 0; i < 2; ++i) s[{i, -1}] = mna.b[i];
    return s;
}

// BSIM4 and level 3 step from their last evaluation, and a new device, which
// has none, is evaluated at the iterate. From VGS = VDS = 1 V a proposal of
// VDS = 10 V is evaluated at 4 V, whatever the threshold; from off, one of
// VGS = VDS = 10 V is evaluated at 0.5 V above the threshold, where an N and
// a P channel of the same card conduct alike. The card's threshold is
// `threshold` 0.5 V, with a sign for a P channel.
void check_limited_steps(const std::string& card, const std::string& threshold) {
    std::map<std::pair<int, int>, Real> n_channel;
    for (const Real sign : {1.0, -1.0}) {
        SCOPED_TRACE(sign > 0 ? "NMOS" : "PMOS");
        const std::string netlist = "t\nM1 1 2 0 0 M W=1u L=0.18u\n.model M " +
                                    std::string(sign > 0 ? "NMOS" : "PMOS") +
                                    " " + card + " " + threshold + (sign > 0 ? "=0.5" : "=-0.5") +
                                    "\n.end\n";
        const auto stamp = [&](const devices::Device& device, Real vds, Real vgs) {
            return stamp_at(device, sign * vds, sign * vgs);
        };
        const auto make = [&] { return parser::NetlistParser().parse_string(netlist).circuit->get_device("M1"); };

        const auto device = make();
        const Stamp at_ten = stamp(*device, 10.0, 1.0);
        EXPECT_FALSE(device->limited_in_last_stamp());
        const Stamp at_four = stamp(*make(), 4.0, 1.0);

        const auto stepped = make();
        stamp(*stepped, 1.0, 1.0);
        const Stamp limited = stamp(*stepped, 10.0, 1.0);
        EXPECT_TRUE(stepped->limited_in_last_stamp());
        for (const auto& [entry, value] : at_four) {
            EXPECT_NEAR(limited.at(entry), value, 1e-9 * std::abs(value) + 1e-12);
        }
        EXPECT_EQ(stamp(*stepped, 10.0, 1.0), at_ten);
        EXPECT_FALSE(stepped->limited_in_last_stamp());

        const auto from_off = make();
        stamp(*from_off, 0.0, 0.0);
        const Stamp on = stamp(*from_off, 10.0, 10.0);
        EXPECT_TRUE(from_off->limited_in_last_stamp());
        const Real gm_at_one = stamp(*make(), 1.0, 1.0).at({0, 1});
        EXPECT_GT(gm_at_one, 1e-5);
        EXPECT_NEAR(on.at({0, 1}), gm_at_one, 0.3 * gm_at_one);  // the threshold is about 0.5 V
        if (sign > 0) n_channel = on;
        for (int column : {0, 1}) {
            EXPECT_NEAR(on.at({0, column}), n_channel.at({0, column}), 1e-9 * on.at({0, 1}));
        }

        // .OPTIONS VOLTAGE_LIMITING=0
        const auto free = make();
        free->set_voltage_limiting(false);
        stamp(*free, 1.0, 1.0);
        EXPECT_EQ(stamp(*free, 10.0, 1.0), at_ten);
        EXPECT_FALSE(free->limited_in_last_stamp());
    }
}

// Solves the operating point of a netlist by Newton's iteration alone,
// without the convergence aids, and returns the voltage of each node
std::map<std::string, Real> newton_alone(const std::string& netlist) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string(netlist);
    parsed.config.dc.op_fallback = false;
    solvers::DCSolver solver(*parsed.circuit, parsed.config);
    DenseVector x;
    SolverStats stats;
    EXPECT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS);
    std::map<std::string, Real> voltages;
    for (const auto& name : parsed.circuit->get_node_names()) {
        const NodeId id = parsed.circuit->get_node_id(name);
        if (id != NODE_GND && id <= x.size()) voltages[name] = x[id - 1];
    }
    return voltages;
}

}  // namespace

TEST(FetLimiting, Bsim4LimitsALargeStep) {
    check_limited_steps("LEVEL=14 VERSION=4.8.1 TOXE=3n U0=0.04", "VTH0");
}

TEST(FetLimiting, Level3LimitsALargeStep) {
    check_limited_steps("LEVEL=3 TOX=5n UO=400 NSUB=1e17 GAMMA=0.4 PHI=0.8", "VTO");
}

// A static CMOS inverter puts its output at a supply rail, up to the leakage.
// The operating point of a chain is found from zero by Newton's iteration
// alone, and the number of iterations does not grow with the chain.
TEST(FetLimiting, OperatingPointOfALongBsim4Chain) {
    constexpr int kStages = 30;
    for (const char* supply : {"0.9", "1.0", "1.2", "1.8"}) {
        SCOPED_TRACE(supply);
        std::string netlist = "chain\nVdd vdd 0 " + std::string(supply) + "\nVin s0 0 0\n";
        for (int i = 0; i < kStages; ++i) {
            const std::string in = "s" + std::to_string(i), out = "s" + std::to_string(i + 1), n = std::to_string(i);
            netlist += "Mp" + n + " " + out + " " + in + " vdd vdd P W=2u L=0.09u\n";
            netlist += "Mn" + n + " " + out + " " + in + " 0 0 N W=1u L=0.09u\n";
        }
        const std::string card = " LEVEL=14 VERSION=4.8.1 TOXE=3n U0=0.067 VSAT=8e4 RDSW=150 VTH0=";
        netlist += ".model N NMOS" + card + "0.45\n.model P PMOS" + card + "-0.45\n.op\n.end\n";
        parser::NetlistParser parser;
        auto parsed = parser.parse_string(netlist);
        parsed.config.dc.max_iterations = 20;
        parsed.config.dc.op_fallback = false;
        solvers::DCSolver solver(*parsed.circuit, parsed.config);
        DenseVector x;
        SolverStats stats;
        ASSERT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS);
        EXPECT_LE(stats.total_iterations, 20u);
        for (int i = 0; i <= kStages; ++i) {
            const Real rail = (i % 2 == 1) ? std::stod(supply) : 0.0;
            EXPECT_NEAR(x[parsed.circuit->get_node_id("s" + std::to_string(i)) - 1], rail, 1e-6) << "stage " << i;
        }
    }
}

// The same with level 3, whose outputs reach the rails exactly but for the
// junctions and GMIN; a chain whose first stages settle last takes more
// iterations here
TEST(FetLimiting, OperatingPointOfALongLevel3Chain) {
    constexpr int kStages = 30;
    for (const std::string supply : {"1.0", "1.8", "3.3"}) {
        SCOPED_TRACE(supply);
        std::string netlist = "chain\nVdd vdd 0 " + supply + "\nVin s0 0 0\n";
        for (int i = 0; i < kStages; ++i) {
            const std::string in = "s" + std::to_string(i), out = "s" + std::to_string(i + 1), n = std::to_string(i);
            netlist += "Mp" + n + " " + out + " " + in + " vdd vdd P W=2u L=0.2u\n";
            netlist += "Mn" + n + " " + out + " " + in + " 0 0 N W=1u L=0.2u\n";
        }
        const std::string card = " LEVEL=3 UO=400 TOX=5n GAMMA=0.4 PHI=0.8 THETA=0.1 NSUB=1e17 VTO=";
        const auto v = newton_alone(netlist + ".model N NMOS" + card + "0.45\n.model P PMOS" + card + "-0.45\n.op\n.end\n");
        for (int i = 1; i <= kStages; ++i) {
            EXPECT_NEAR(v.at("s" + std::to_string(i)), (i % 2 == 1) ? std::stod(supply) : 0.0, 1e-6) << "stage " << i;
        }
    }
}

// The channel of level 3 takes the bulk voltage that its junction limits. In
// this cascode an iterate puts the inner node far below the bulk; with the
// default KAPPA a channel evaluated at that forward VBS conducts at any VGS,
// and the iteration goes back and forth for ever. The voltages are those of
// ngspice-47 (run 2026-12-23) with KAPPA=0, where its equations are the same.
TEST(FetLimiting, Level3ChannelTakesTheLimitedBulkVoltage) {
    const auto solve = [](const std::string& kappa) {
        return newton_alone(
            "cascode\nVdd vdd 0 12\nVb b 0 8.4\nVg g 0 0.9\nR1 vdd o 5k\n"
            "M2 o b x 0 N W=10u L=0.5u\nM1 x g 0 0 N W=10u L=0.5u\n"
            ".model N NMOS LEVEL=3 VTO=0.45 UO=400 TOX=5n GAMMA=0.4 PHI=0.8 THETA=0.1 NSUB=1e17 NFS=1e11" +
            kappa + "\n.options reltol=1e-6 vntol=1e-9\n.op\n.end\n");
    };
    solve("");
    const auto v = solve(" KAPPA=0");
    EXPECT_NEAR(v.at("o"), 9.592560310807, 1e-6);
    EXPECT_NEAR(v.at("x"), 6.772886227098, 1e-6);
}

// Above Vdsat level 3's current is Idsat / (1 - dL / Leff) with
// dL = Xd sqrt(KAPPA (VDS - Vdsat)), whose slope is infinite at Vdsat. A
// current source of Idsat / (1 - r) holds the drain at
//     VDS = Vdsat + (r Leff / Xd)^2 / KAPPA,
// where the tangent from a higher VDS leads below Vdsat and back: 15 uV above
// Vdsat for r = 0.001, and 0.1 uV for r = 8e-5, which needs the slope of the
// current itself and not a difference across Vdsat.
TEST(FetLimiting, Level3DrainSettlesJustAboveSaturation) {
    constexpr Real kVov = 1.5, kGamma = 0.5, kPhi = 0.7, kKappa = 0.5, kLength = 1e-6;
    constexpr Real kBeta = 1e-4 * 10.0;  // KP W / L
    const Real body = 1.0 + 0.25 * kGamma / std::sqrt(kPhi);  // 1 + Fb
    const Real vdsat = kVov / body;
    const Real idsat = 0.5 * kBeta * kVov * kVov / body;
    const Real xd = std::sqrt(2.0 * 1.03594e-10 / (1.602176634e-19 * 1e22));  // NSUB = 1e16 cm^-3

    const std::string card = " LEVEL=3 KP=1e-4 TOX=20n GAMMA=0.5 PHI=0.7 KAPPA=0.5 NSUB=1e16 VTO=";
    const std::string end = "\n.options reltol=1e-9 vntol=1e-9 abstol=1e-15\n.op\n.end\n";
    const std::string nmos = "\nVg g 0 2.5\n.model N NMOS" + card + "1" + end;
    const std::string pmos = "\nVg g 0 -2.5\n.model P PMOS" + card + "-1" + end;
    for (const Real ratio : {0.001, 8e-5}) {
        SCOPED_TRACE(ratio);
        const Real expected = vdsat + std::pow(ratio * kLength / xd, 2) / kKappa;
        const std::string current = fmt::format("{:.6f}", 1e6 * idsat / (1.0 - ratio)) + "u";
        EXPECT_NEAR(newton_alone("n\nI1 0 d " + current + "\nM1 d g 0 0 N W=10u L=1u" + nmos).at("d"), expected, 2e-9);
        EXPECT_NEAR(newton_alone("p\nI1 d 0 " + current + "\nM1 d g 0 0 P W=10u L=1u" + pmos).at("d"), -expected, 2e-9);
        // drain and source exchanged: reverse mode
        EXPECT_NEAR(newton_alone("r\nI1 0 d " + current + "\nM1 0 g d 0 N W=10u L=1u" + nmos).at("d"), expected, 2e-9);
    }
}

// A step from 0.2 V above Vdsat to 0.1 V below it is evaluated in the middle,
// 0.05 V above it; one to 0.3 V below it, whose middle is not in saturation,
// is taken as it is. Without KAPPA there is no root and no limit.
TEST(FetLimiting, Level3StepOutOfSaturation) {
    const Real vdsat = 1.5 / (1.0 + 0.25 * 0.5 / std::sqrt(0.7));  // at VGS = 2.5 V
    for (const bool reverse : {false, true}) {
        SCOPED_TRACE(reverse ? "reverse" : "forward");
        const auto make = [&](const std::string& kappa) {
            const std::string netlist = std::string(reverse ? "t\nM1 0 2 1 0" : "t\nM1 1 2 0 0") +
                " M W=10u L=1u\n.model M NMOS LEVEL=3 KP=1e-4 TOX=20n GAMMA=0.5 PHI=0.7 NSUB=1e16 VTO=1 KAPPA=" +
                kappa + "\n.end\n";
            return parser::NetlistParser().parse_string(netlist).circuit->get_device("M1");
        };
        // Nodes are numbered as they appear in the netlist
        const auto stamp = [&](const devices::Device& device, Real beyond) {
            return reverse ? stamp_at(device, 2.5, vdsat + beyond) : stamp_at(device, vdsat + beyond, 2.5);
        };
        const auto at = [&](Real beyond, const std::string& kappa = "0.5") { return stamp(*make(kappa), beyond); };
        // The stamp of a device that goes from 0.2 V above Vdsat to `beyond`
        const auto step = [&](Real beyond, bool limited, const std::string& kappa = "0.5", bool limiting = true) {
            const auto device = make(kappa);
            device->set_voltage_limiting(limiting);
            stamp(*device, 0.2);
            const Stamp s = stamp(*device, beyond);
            EXPECT_EQ(device->limited_in_last_stamp(), limited) << beyond;
            return s;
        };
        const Stamp middle = at(0.05);
        for (const auto& [entry, value] : step(-0.1, true)) {
            EXPECT_NEAR(value, middle.at(entry), 1e-8 * std::abs(value) + 1e-12) << entry.first << ", " << entry.second;
        }
        EXPECT_EQ(step(-0.3, false), at(-0.3));
        EXPECT_EQ(step(0.1, false), at(0.1));
        EXPECT_EQ(step(-0.1, false, "0.5", false), at(-0.1));
        EXPECT_EQ(step(-0.1, false, "0"), at(-0.1, "0"));
    }
}
