// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The drain current and the conductances that a BSIM4 transistor stamps,
// against reference runs of ngspice-47.
//
// The card gives only TOXE, VTH0, U0 and VSAT, so every other parameter takes
// its default. The values are ngspice-47's `show m1 : id gm gds gmbs` (six
// digits) for
//
//   VD d 0 DC <vds>
//   VG g 0 DC <vgs>
//   VB b 0 DC <vbs>
//   M1 d g 0 b nch L=0.18u W=1u
//   .model nch nmos level=14 version=4.8.1 toxe=3e-9 vth0=0.5 u0=0.067 vsat=8e4
//
// ngspice's `id` is the channel current alone: its i(vd) also holds the
// GMIN currents of the drain and source junctions.

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/core/matrix_types.hpp"
#include "kirimaspice/devices/bsim4_core.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/temperature_utils.hpp"

using namespace kirimaspice;

namespace {

const char* kCard =
    ".model nch nmos level=14 version=4.8.1 toxe=3e-9 vth0=0.5 u0=0.067 vsat=8e4\n";

struct Reference {
    Real vgs, vds, vbs;
    Real id, gm, gds, gmbs;
};

// ngspice-47
const Reference kReference[] = {
    {0.6, 0.05, 0.0, 1.13795e-07, 3.5163e-06, 8.37322e-07, 4.54219e-07},
    {0.6, 1.0, 0.0, 3.20828e-07, 9.80864e-06, 1.95104e-07, 1.24704e-06},
    {1.0, 0.05, 0.0, 2.97985e-05, 9.22035e-05, 0.000517094, 1.3342e-05},
    {1.0, 1.0, 0.0, 0.00012292, 0.000533238, 2.96913e-05, 6.59131e-05},
    {1.8, 0.3, 0.0, 0.000388301, 0.000328869, 0.00081393, 5.3649e-05},
    {1.8, 1.8, 0.0, 0.000696688, 0.00074506, 7.45275e-05, 8.64832e-05},
    {0.6, 1.0, -1.0, 1.79532e-08, 6.22826e-07, 1.23007e-08, 3.76343e-08},
    {1.0, 0.3, -1.0, 5.81894e-05, 0.00036773, 5.22846e-05, 2.18678e-05},
    {1.8, 0.05, -1.0, 8.01833e-05, 6.15796e-05, 0.00149815, 6.41768e-06},
    {1.8, 1.8, -1.0, 0.000637051, 0.000741189, 7.13974e-05, 4.02567e-05},
    {1.0, 1.0, -0.5, 9.67119e-05, 0.000510096, 2.52199e-05, 4.16814e-05},
};

// What M1 stamps in the row of its drain: gm, gds and gmb are the entries in
// the gate, drain and bulk columns, and the drain current follows from the
// right-hand side, b = -(ids - gm vgs - gds vds - gmb vbs).
struct DrainRow {
    Real ids = 0.0;
    Real gm = 0.0;
    Real gds = 0.0;
    Real gmb = 0.0;
};

// options holds further lines such as ".options temp=100", whose temperature
// is applied to the devices as the DC solver applies it.
DrainRow drain_row_of_m1(const std::string& instance, const std::string& card,
                         Real vd, Real vg, Real vs, Real vb,
                         const std::string& options = "") {
    parser::NetlistParser parser;
    auto parsed =
        parser.parse_string("bias\n" + instance + "\n" + card + options + ".end\n");
    EXPECT_NE(parsed.circuit, nullptr);
    auto& circuit = *parsed.circuit;
    if (parsed.config.temperature_explicitly_set) {
        solvers::apply_temperature_to_devices(circuit, parsed.config.temperature);
    }
    auto device = circuit.get_device("M1");
    EXPECT_NE(device, nullptr);

    const NodeId d = circuit.get_node_id("d");
    const NodeId g = circuit.get_node_id("g");
    const NodeId s = circuit.get_node_id("s");
    const NodeId b = circuit.get_node_id("b");
    const std::size_t size = circuit.num_nodes() + device->extra_node_count();
    DenseVector v(size, 0.0);
    v[d - 1] = vd;
    v[g - 1] = vg;
    v[s - 1] = vs;
    v[b - 1] = vb;

    MNASystem mna;
    mna.resize(size, 0);
    mna.zero();
    device->stamp_dc_nonlinear(mna, v);

    DrainRow row;
    for (std::size_t k = 0; k < mna.G.nnz(); ++k) {
        if (mna.G.rows[k] != static_cast<int>(d - 1)) {
            continue;
        }
        const auto col = mna.G.cols[k];
        if (col == static_cast<int>(g - 1)) row.gm += mna.G.values[k];
        if (col == static_cast<int>(d - 1)) row.gds += mna.G.values[k];
        if (col == static_cast<int>(b - 1)) row.gmb += mna.G.values[k];
    }
    row.ids = -mna.b[d - 1] + row.gm * (vg - vs) + row.gds * (vd - vs) + row.gmb * (vb - vs);
    return row;
}

std::string bias_of(const Reference& ref) {
    char text[64];
    std::snprintf(text, sizeof text, "VGS=%.2f VDS=%.2f VBS=%.2f", ref.vgs, ref.vds, ref.vbs);
    return text;
}

DrainRow nmos_at(Real vgs, Real vds, Real vbs) {
    return drain_row_of_m1("M1 d g s b nch L=0.18u W=1u", kCard, vds, vgs, 0.0, vbs);
}

}  // namespace

// The drain current over the inversion regions, with and without body bias.
TEST(BSIM4AgainstNgspice, DrainCurrent) {
    for (const auto& ref : kReference) {
        const DrainRow row = nmos_at(ref.vgs, ref.vds, ref.vbs);
        EXPECT_NEAR(row.ids, ref.id, 2e-4 * ref.id) << bias_of(ref);
    }
}

// The drain current at other temperatures than TNOM = 27 C: Vth (KT1),
// the mobility (UTE, UA1, UB1) and VSAT (AT) follow the temperature.
// ngspice-47 with ".temp <T>" (here ".options temp=<T>"), VDS = 1 V, VBS = 0.
TEST(BSIM4AgainstNgspice, DrainCurrentAtOtherTemperatures) {
    struct AtTemperature {
        Real celsius, vgs, id;
    };
    const AtTemperature points[] = {
        {100.0, 0.6, 6.04225e-07}, {100.0, 1.0, 1.04236e-04}, {100.0, 1.8, 5.17267e-04},
        {-40.0, 0.6, 1.20355e-07}, {-40.0, 1.0, 1.45518e-04}, {-40.0, 1.8, 7.41321e-04},
    };
    for (const auto& p : points) {
        char options[64];
        std::snprintf(options, sizeof options, ".options temp=%.1f\n", p.celsius);
        const DrainRow row = drain_row_of_m1("M1 d g s b nch L=0.18u W=1u", kCard, 1.0, p.vgs,
                                             0.0, 0.0, options);
        EXPECT_NEAR(row.ids, p.id, 2e-4 * p.id) << options << "VGS=" << p.vgs;
    }
}

// With body bias the temperature also acts through UC1, whose default for
// MOBMOD = 0 is -0.056e-9 m/V^2. ngspice-47 with ".temp <T>", VDS = 1 V,
// VBS = -1 V.
TEST(BSIM4AgainstNgspice, DrainCurrentAtOtherTemperaturesWithBodyBias) {
    struct AtTemperature {
        Real celsius, vgs, id;
    };
    const AtTemperature points[] = {
        {100.0, 1.0, 7.04314e-05}, {100.0, 1.8, 4.73168e-04},
        {-40.0, 1.0, 8.95418e-05}, {-40.0, 1.8, 6.72150e-04},
    };
    for (const auto& p : points) {
        char options[64];
        std::snprintf(options, sizeof options, ".options temp=%.1f\n", p.celsius);
        const DrainRow row = drain_row_of_m1("M1 d g s b nch L=0.18u W=1u", kCard, 1.0, p.vgs,
                                             0.0, -1.0, options);
        EXPECT_NEAR(row.ids, p.id, 2e-4 * p.id) << options << "VGS=" << p.vgs;
    }
}

// A PMOS card gives VTH0 negative, as BSIM4 cards do; the model takes
// TYPE * VTH0. ngspice-47's `show m1 : id` for
// .model pch pmos level=14 version=4.8.1 toxe=3e-9 vth0=-0.5 u0=0.025 vsat=8e4,
// M1 d g 0 b pch L=0.18u W=1u, VBS = 0. ngspice gives the magnitude; the
// current that flows from drain to source is negative.
TEST(BSIM4AgainstNgspice, PmosDrainCurrent) {
    const std::string card =
        ".model pch pmos level=14 version=4.8.1 toxe=3e-9 vth0=-0.5 u0=0.025 vsat=8e4\n";
    struct Point {
        Real vgs, vds, id;
    };
    const Point points[] = {
        {-0.6, -0.1, 5.14543e-08}, {-0.6, -1.0, 1.11298e-07}, {-1.0, -0.1, 2.23597e-05},
        {-1.0, -1.0, 5.50758e-05}, {-1.8, -0.1, 7.44459e-05}, {-1.8, -1.0, 3.39023e-04},
    };
    for (const auto& p : points) {
        const DrainRow row =
            drain_row_of_m1("M1 d g s b pch L=0.18u W=1u", card, p.vds, p.vgs, 0.0, 0.0);
        EXPECT_NEAR(-row.ids, p.id, 2e-4 * p.id) << "VGS=" << p.vgs << " VDS=" << p.vds;
    }
}

// The mobility models: MOBMOD 1 and 2, and MOBMOD 0 with Coulomb
// scattering (UD) and the channel-length factor of U0 (UP, LP = 1e-8 m).
// ngspice-47's `show m1 : id` for the card above with the parameters added.
TEST(BSIM4AgainstNgspice, MobilityModels) {
    struct Point {
        const char* extra;
        Real vgs, vds, vbs, id;
    };
    const Point points[] = {
        {"mobmod=1", 1.0, 0.1, 0.0, 5.21294e-05},
        {"mobmod=1", 1.8, 0.1, 0.0, 1.66861e-04},
        {"mobmod=1", 1.0, 1.0, -0.5, 9.66785e-05},
        {"mobmod=2", 1.0, 0.1, 0.0, 6.58641e-05},
        {"mobmod=2", 1.8, 0.1, 0.0, 2.01013e-04},
        {"ud=1e17 up=1e7", 0.6, 1.0, 0.0, 2.32463e-07},
        {"ud=1e17 up=1e7", 1.0, 0.1, 0.0, 4.23974e-05},
        {"ud=1e17 up=1e7", 1.8, 1.0, 0.0, 5.60731e-04},
    };
    for (const auto& p : points) {
        const std::string card =
            std::string(".model nch nmos level=14 version=4.8.1 toxe=3e-9 vth0=0.5 u0=0.067 "
                        "vsat=8e4 ") + p.extra + "\n";
        const DrainRow row =
            drain_row_of_m1("M1 d g s b nch L=0.18u W=1u", card, p.vds, p.vgs, 0.0, p.vbs);
        EXPECT_NEAR(row.ids, p.id, 2e-4 * p.id)
            << p.extra << " VGS=" << p.vgs << " VDS=" << p.vds << " VBS=" << p.vbs;
    }
}

// U0 and EU that a card does not give take the defaults of its TYPE: 0.067
// m^2/Vs and 1.67 for NMOS, 0.025 m^2/Vs and 1.0 for PMOS (EU acts for
// MOBMOD 2). ngspice-47's `show m1 : id`, VBS = 0.
TEST(BSIM4AgainstNgspice, MobilityDefaultsOfEachType) {
    struct Point {
        const char* instance;
        const char* card;
        Real vgs, vds, id;
    };
    const Point points[] = {
        {"M1 d g s b nch L=0.18u W=1u",
         ".model nch nmos level=14 version=4.8.1 toxe=3e-9 vth0=0.5 vsat=8e4\n", 1.0, 0.1,
         5.21294e-05},
        {"M1 d g s b pch L=0.18u W=1u",
         ".model pch pmos level=14 version=4.8.1 toxe=3e-9 vth0=-0.5 vsat=8e4\n", -1.0, -0.1,
         2.23597e-05},
        {"M1 d g s b pch L=0.18u W=1u",
         ".model pch pmos level=14 version=4.8.1 toxe=3e-9 vth0=-0.5 vsat=8e4\n", -1.8, -1.0,
         3.39023e-04},
        {"M1 d g s b pch L=0.18u W=1u",
         ".model pch pmos level=14 version=4.8.1 toxe=3e-9 vth0=-0.5 u0=0.025 vsat=8e4 "
         "mobmod=2\n",
         -1.0, -0.1, 3.38160e-05},
        {"M1 d g s b pch L=0.18u W=1u",
         ".model pch pmos level=14 version=4.8.1 toxe=3e-9 vth0=-0.5 u0=0.025 vsat=8e4 "
         "mobmod=2\n",
         -1.8, -1.0, 5.16942e-04},
    };
    for (const auto& p : points) {
        const DrainRow row = drain_row_of_m1(p.instance, p.card, p.vds, p.vgs, 0.0, 0.0);
        EXPECT_NEAR(std::abs(row.ids), p.id, 2e-4 * p.id) << p.card << "VGS=" << p.vgs;
    }
}

// gm, gds and gmb are the derivatives of that drain current.
TEST(BSIM4AgainstNgspice, Conductances) {
    for (const auto& ref : kReference) {
        const DrainRow row = nmos_at(ref.vgs, ref.vds, ref.vbs);
        const std::string at = bias_of(ref);
        EXPECT_NEAR(row.gm, ref.gm, 1e-3 * ref.gm) << at;
        EXPECT_NEAR(row.gds, ref.gds, 1e-3 * ref.gds) << at;
        EXPECT_NEAR(row.gmb, ref.gmbs, 1e-3 * ref.gmbs) << at;
    }
}

// With the drain below the source the device swaps them, and with a P-channel
// card it works on the negated voltages. In both cases the stamped gm, gds and
// gmb are still the derivatives of the stamped drain current with respect to
// the gate, drain and bulk voltages, as Newton's method and the AC analysis
// take them.
TEST(BSIM4Conductances, AreTheDerivativesOfTheStampedCurrent) {
    const std::string pmos_card =
        ".model pch pmos level=14 version=4.8.1 toxe=3e-9 vth0=-0.5 u0=0.025 vsat=8e4\n";
    struct Case {
        const char* what;
        std::string instance;
        std::string card;
        Real vd, vg, vs, vb;
    };
    const Case cases[] = {
        {"NMOS, drain below source", "M1 d g s b nch L=0.18u W=1u", kCard, 0.2, 1.4, 1.0, -0.3},
        {"PMOS", "M1 d g s b pch L=0.18u W=1u", pmos_card, 0.4, 0.3, 1.8, 1.8},
        {"PMOS, drain above source", "M1 d g s b pch L=0.18u W=1u", pmos_card, 1.8, 0.3, 1.2, 1.8},
    };
    const Real h = 1e-4;
    for (const auto& c : cases) {
        const DrainRow row = drain_row_of_m1(c.instance, c.card, c.vd, c.vg, c.vs, c.vb);
        auto ids = [&](Real vd, Real vg, Real vb) {
            return drain_row_of_m1(c.instance, c.card, vd, vg, c.vs, vb).ids;
        };
        const Real gm = (ids(c.vd, c.vg + h, c.vb) - ids(c.vd, c.vg - h, c.vb)) / (2 * h);
        const Real gds = (ids(c.vd + h, c.vg, c.vb) - ids(c.vd - h, c.vg, c.vb)) / (2 * h);
        const Real gmb = (ids(c.vd, c.vg, c.vb + h) - ids(c.vd, c.vg, c.vb - h)) / (2 * h);
        ASSERT_GT(std::abs(row.ids), 1e-6) << c.what;
        EXPECT_NEAR(row.gm, gm, 1e-3 * std::abs(gm)) << c.what;
        EXPECT_NEAR(row.gds, gds, 1e-3 * std::abs(gds)) << c.what;
        EXPECT_NEAR(row.gmb, gmb, 1e-3 * std::abs(gmb)) << c.what;
    }
}

// A transient Newton iterate may have a voltage across the intrinsic gate
// resistor even when the final DC operating point has none. Both sides of
// that branch must carry the same current and opposite voltage derivatives.
TEST(BSIM4Conductances, IntrinsicGateResistanceAtNonzeroVoltageDrop) {
    for (int sign : {1, -1}) {
        parser::NetlistParser parser;
        const std::string model = sign == 1 ? "nmos vth0=0.49" : "pmos vth0=-0.49";
        auto parsed = parser.parse_string("gate current\nM1 d g s b ch L=.28u W=2.4u NF=3 M=2\n"
                                          ".model ch " + model + " level=14 rgatemod=2 rshg=38\n.end\n");
        ASSERT_NE(parsed.circuit, nullptr);
        const auto device = parsed.circuit->get_device("M1");
        ASSERT_NE(device, nullptr);
        const auto& nodes = device->nodes();
        ASSERT_EQ(nodes.size(), 5u);
        const auto gate = nodes[1] - 1;
        const auto electrode = nodes[4] - 1;
        const auto size = parsed.circuit->num_nodes();
        auto stamp = [&](const DenseVector& v) {
            MNASystem dc;
            dc.resize(size, 0);
            dc.zero();
            device->stamp_dc_nonlinear(dc, v);
            return dc;
        };
        auto current = [&](const DenseVector& v) {
            const auto dc = stamp(v);
            Real result = -dc.b[electrode];
            for (std::size_t k = 0; k < dc.G.nnz(); ++k) {
                if (dc.G.rows[k] == electrode) result += dc.G.values[k] * v[dc.G.cols[k]];
            }
            return result;
        };
        auto entry = [](const auto& matrix, NodeId row, NodeId col) {
            Real result = 0.0;
            for (std::size_t k = 0; k < matrix.nnz(); ++k) {
                if (matrix.rows[k] == row && matrix.cols[k] == col) result += std::real(matrix.values[k]);
            }
            return result;
        };
        for (Real drain : {0.76, -0.25}) {
            SCOPED_TRACE(::testing::Message() << "polarity=" << sign << " drain=" << drain);
            DenseVector v(size, 0.0);
            v[nodes[0] - 1] = sign * drain;
            v[gate] = sign * 1.02;
            v[nodes[2] - 1] = sign * 0.13;
            v[nodes[3] - 1] = sign * -0.19;
            v[electrode] = sign * 1.21;
            const auto dc = stamp(v);
            ComplexMNASystem ac;
            ac.resize(size, 0);
            ac.zero();
            device->stamp_ac(ac, 0.0, v);
            EXPECT_GT(sign * current(v), 0.0);
            EXPECT_DOUBLE_EQ(dc.b[gate], -dc.b[electrode]);
            for (const NodeId node : nodes) {
                const NodeId col = node - 1;
                constexpr Real h = 1e-5;
                auto plus = v, minus = v;
                plus[col] += h;
                minus[col] -= h;
                const Real slope = (current(plus) - current(minus)) / (2 * h);
                const Real tol = 2e-6 * std::abs(slope) + 1e-12;
                EXPECT_NEAR(entry(dc.G, electrode, col), slope, tol);
                EXPECT_NEAR(entry(dc.G, gate, col), -slope, tol);
                EXPECT_NEAR(entry(ac.Y, electrode, col), slope, tol);
                EXPECT_NEAR(entry(ac.Y, gate, col), -slope, tol);
            }
        }
    }
}

// Long channels: Theta0, the short-channel factor of Vth, takes BSIM4's
// constant 1 / (MAX_EXP - 2), about zero, once DVT1 Leff / lt1 reaches 34
// (BSIM4 4.8.3 b4ld.c), so that Vth tends to its long-channel value. DSUB and
// DROUT are small here so that their factors stay below that limit.
// ngspice-47, run 2026-11-21: `id gm gds gmbs` of m1 for
//
//   .model nch nmos level=14 version=4.8.1 toxe=3e-9 vth0=0.5 u0=0.067 vsat=8e4
//   +   dsub=0.05 drout=0.05
//   .model pch pmos level=14 version=4.8.1 toxe=3e-9 vth0=-0.5 u0=0.025 vsat=8e4
//   +   dsub=0.05 drout=0.05
//   M1 d g 0 b nch W=10u L=<L>
TEST(BSIM4AgainstNgspice, LongChannelThreshold) {
    const std::string nmos =
        ".model nch nmos level=14 version=4.8.1 toxe=3e-9 vth0=0.5 u0=0.067 vsat=8e4 "
        "dsub=0.05 drout=0.05\n";
    const std::string pmos =
        ".model pch pmos level=14 version=4.8.1 toxe=3e-9 vth0=-0.5 u0=0.025 vsat=8e4 "
        "dsub=0.05 drout=0.05\n";
    struct Point {
        const char* instance;
        const std::string& card;
        Real vgs, vds, vbs;
        Real id, gm, gds, gmbs;
    };
    const Point points[] = {
        {"M1 d g s b nch L=3.1u W=10u", nmos, 1.8, 1.8, 0.0,
         9.034393e-04, 1.137719e-03, 2.762677e-05, 1.060951e-04},
        {"M1 d g s b nch L=3.1u W=10u", nmos, 1.8, 1.8, -1.0,
         8.178243e-04, 1.129566e-03, 2.661236e-05, 6.582295e-05},
        {"M1 d g s b nch L=3.1u W=10u", nmos, 0.6, 0.1, 0.0,
         5.300985e-06, 9.942084e-05, 1.480805e-05, 1.369951e-05},
        {"M1 d g s b nch L=10u W=10u", nmos, 1.8, 1.8, 0.0,
         2.944434e-04, 3.808298e-04, 5.489122e-06, 3.366409e-05},
        // ngspice gives the magnitudes; the PMOS current flows from source
        // to drain
        {"M1 d g s b pch L=10u W=10u", pmos, -1.8, -1.8, 0.0,
         1.115056e-04, 1.453695e-04, 1.916612e-06, 1.275424e-05},
    };
    for (const auto& p : points) {
        const DrainRow row = drain_row_of_m1(p.instance, p.card, p.vds, p.vgs, 0.0, p.vbs);
        const std::string at = std::string(p.instance) + " VGS=" + std::to_string(p.vgs) +
                               " VDS=" + std::to_string(p.vds) + " VBS=" + std::to_string(p.vbs);
        EXPECT_NEAR(std::abs(row.ids), p.id, 2e-4 * p.id) << at;
        EXPECT_NEAR(std::abs(row.gm), p.gm, 1e-3 * p.gm) << at;
        EXPECT_NEAR(std::abs(row.gds), p.gds, 1e-3 * p.gds) << at;
        EXPECT_NEAR(std::abs(row.gmb), p.gmbs, 1e-3 * p.gmbs) << at;
    }
}

// The DIBL factors of long channels: theta0vb0, the factor of the DIBL shift
// of Vth, of DSUB Leff / lt0, and the factor of thetaRout of the output
// resistance, of DROUT Leff / lt0, take the same constant 1 / (MAX_EXP - 2)
// as Theta0 once their argument reaches 34 (BSIM4 4.8.3 b4temp.c). At
// L = 1.5 um, DROUT Leff / lt0 is about 31.5 with the reference card; with
// DSUB = 2 at L = 1 um, DSUB Leff / lt0 is about 75. ngspice-47, run
// 2026-11-21: `id gm gds gmbs` of m1 for the cards
//
//   ref:   .model nch nmos level=14 version=4.8.1 toxe=3e-9 vth0=0.5 u0=0.067 vsat=8e4
//   short: .model nch nmos level=14 version=4.8.1 toxe=2e-9 vth0=0.4 u0=0.03 vsat=1e5
//   M1 d g 0 b nch W=<W> L=<L>, VBS = 0
TEST(BSIM4AgainstNgspice, LongChannelDibl) {
    const std::string ref =
        ".model nch nmos level=14 version=4.8.1 toxe=3e-9 vth0=0.5 u0=0.067 vsat=8e4\n";
    const std::string ref_dsub =
        ".model nch nmos level=14 version=4.8.1 toxe=3e-9 vth0=0.5 u0=0.067 vsat=8e4 dsub=2\n";
    const std::string short_card =
        ".model nch nmos level=14 version=4.8.1 toxe=2e-9 vth0=0.4 u0=0.03 vsat=1e5\n";
    struct Point {
        const char* instance;
        const std::string& card;
        Real vgs, vds;
        Real id, gm, gds, gmbs;
    };
    const Point points[] = {
        {"M1 d g s b nch L=1.5u W=10u", ref, 1.8, 1.8,
         1.727650e-03, 2.113506e-03, 6.839317e-05, 2.124033e-04},
        {"M1 d g s b nch L=1.5u W=10u", ref, 0.7, 1.0,
         5.309869e-05, 5.825637e-04, 5.659477e-06, 7.897428e-05},
        {"M1 d g s b nch L=3.1u W=10u", ref, 1.8, 1.8,
         9.016743e-04, 1.137933e-03, 2.573890e-05, 1.065600e-04},
        {"M1 d g s b nch L=10u W=10u", ref, 1.8, 1.8,
         2.944434e-04, 3.808298e-04, 5.489120e-06, 3.366409e-05},
        {"M1 d g s b nch L=2u W=1u", short_card, 0.6, 1.2,
         2.117607e-06, 2.616217e-05, 2.027710e-07, 2.366206e-06},
        {"M1 d g s b nch L=2u W=1u", short_card, 1.2, 1.2,
         3.479863e-05, 7.668591e-05, 1.497999e-06, 6.133006e-06},
        {"M1 d g s b nch L=1u W=10u", ref_dsub, 0.5, 1.8,
         1.356353e-06, 3.899271e-05, 3.127132e-07, 5.498242e-06},
        {"M1 d g s b nch L=1u W=10u", ref_dsub, 1.0, 1.8,
         4.870999e-04, 1.749397e-03, 2.818408e-05, 2.276706e-04},
    };
    for (const auto& p : points) {
        const DrainRow row = drain_row_of_m1(p.instance, p.card, p.vds, p.vgs, 0.0, 0.0);
        const std::string at = p.card + p.instance + " VGS=" + std::to_string(p.vgs) +
                               " VDS=" + std::to_string(p.vds);
        EXPECT_NEAR(row.ids, p.id, 2e-4 * p.id) << at;
        EXPECT_NEAR(row.gm, p.gm, 1e-3 * p.gm) << at;
        EXPECT_NEAR(row.gds, p.gds, 1e-3 * p.gds) << at;
        EXPECT_NEAR(row.gmb, p.gmbs, 1e-3 * p.gmbs) << at;
    }
}

// ngspice-47 operating points for the threshold shift at short DSUB lengths.
// The body-biased sample crosses the low-ETA transition through ETAB.
TEST(BSIM4AgainstNgspice, DrainInducedBarrierLowering) {
    struct Point {
        const char* parameters;
        Reference bias;
    };
    const Point points[] = {
        {"dsub=.05", {1.8, 1.8, 0.0, 1.92622117e-3, 8.39395294e-4, 9.00364148e-4, -1.06976198e-3}},
        {"dsub=.01", {1.2, 0.5, -0.5, 1.10445882e-2, 7.56415869e-4, 2.59133357e-2, -5.76965361e-3}},
        {"dsub=.05 eta0=-.002 etab=.0015",
         {1.2, 1.0, 0.0, 2.35446240e-4, 5.95890101e-4, 5.00198635e-5, 7.43565233e-5}},
        {"dsub=.05 eta0=.0002 etab=.0015",
         {1.2, 1.0, -0.5, 2.05376225e-4, 5.83344829e-4, 4.47589796e-5, 4.87707173e-5}},
    };
    for (const auto& p : points) {
        const std::string card =
            std::string(".model ch nmos level=14 version=4.8.1 toxe=3n vth0=.5 u0=.067 vsat=8e4 ") +
            p.parameters + "\n";
        const auto& ref = p.bias;
        const auto row = drain_row_of_m1("M1 d g s b ch L=.18u W=1u", card, ref.vds, ref.vgs, 0.0, ref.vbs);
        SCOPED_TRACE(card);
        EXPECT_NEAR(row.ids, ref.id, 2e-4 * ref.id);
        EXPECT_NEAR(row.gm, ref.gm, 1e-3 * std::abs(ref.gm));
        EXPECT_NEAR(row.gds, ref.gds, 1e-3 * std::abs(ref.gds));
        EXPECT_NEAR(row.gmb, ref.gmbs, 1e-3 * std::abs(ref.gmbs));
    }
}

// With DSUB omitted, DROUT also sets the threshold-shift length. The
// ngspice-47 reference below is intrinsic drain current (@m1[id]), measured
// separately from the terminal GMIN current of a clamped voltage source.
TEST(BSIM4AgainstNgspice, ZeroDiblLength) {
    struct Point { const char* parameters; Real id; };
    const Point points[] = {
        {"dsub=0", 1.64216631e-14},
        {"drout=0", 1.73948284e-14},
        {"drout=0 dsub=.56", 1.24382554e11},
    };
    for (const auto& p : points) {
        for (const int sign : {1, -1}) {
            const std::string card = std::string(".model ch ") +
                (sign > 0 ? "nmos vth0=.5" : "pmos vth0=-.5") +
                " level=14 version=4.8.1 toxe=3n u0=.067 vsat=8e4 " + p.parameters + "\n";
            const auto row = drain_row_of_m1("M1 d g s b ch L=.18u W=1u", card,
                                             sign * 1.8, sign * 1.8, 0.0, 0.0);
            EXPECT_NEAR(sign * row.ids, p.id, 1e-15 + 2e-4 * p.id) << card;
        }
    }
}

// ngspice-47 AC drain-source conductance at 1 Hz with a clamped drain.
TEST(BSIM4AgainstNgspice, ConductanceAtTheDrainSourceInterchange) {
    struct Point { Real vds, gds; };
    const Point points[] = {
        {-1.34e-7, 2.68720900e3}, {0.0, 1.03745643e-3},
        {1e-9, 2.00548419e1}, {1.34e-7, 2.68720986e3},
    };
    for (const int sign : {1, -1}) {
        const std::string card = std::string(".model ch ") +
            (sign > 0 ? "nmos vth0=.5" : "pmos vth0=-.5") +
            " level=14 version=4.8.1 toxe=3n u0=.067 vsat=8e4 drout=0 dsub=.56\n";
        for (const Real vs : {0.0, 0.8}) {
            for (const auto& p : points) {
                SCOPED_TRACE(card + " VS=" + std::to_string(vs) + " VDS=" + std::to_string(p.vds));
                const auto row = drain_row_of_m1("M1 d g s b ch L=.18u W=1u", card, vs + sign * p.vds,
                                                 vs + sign * 1.2, vs, vs);
                EXPECT_NEAR(row.gds, p.gds, 2e-4 * p.gds);
            }
        }
    }
}

// As RDSW tends to zero the saturation-voltage quadratic reduces to its
// linear root. An increment of 1e-8 ohm·um at W=1 um changes the internal
// voltage by less than 10 pV for this sub-milliampere operating point.
TEST(BSIM4AgainstNgspice, SaturationVoltageIsContinuousAtZeroResistance) {
    const auto current = [](const char* resistance) {
        const std::string card = std::string(".model ch nmos level=14 version=4.8.1 toxe=3n vth0=.5 ") +
                                 "u0=.067 vsat=8e4 rdsw=" + resistance + "\n";
        return drain_row_of_m1("M1 d g s b ch L=.18u W=1u", card, 1.8, 1.8, 0.0, 0.0).ids;
    };
    const Real ideal = current("0");
    EXPECT_NEAR(ideal, 7.67226225e-4, 2e-4 * ideal);  // ngspice-47 at RDSW=0
    EXPECT_NEAR(current("1e-8"), ideal, 1e-9 * ideal);
}

// ngspice-47 intrinsic drain currents at zero and nearly zero DVT1.
// DVT0 multiplies the threshold shift, while the slope factor can still
// depend on the short-channel factor when DVT0 is zero.
TEST(BSIM4AgainstNgspice, ZeroShortChannelLengthFactor) {
    struct Point { const char* parameters; Real id; };
    const Point points[] = {
        {"dvt1=0", 3.68041810e-15},
        {"dvt1=0 dvt0=0", 4.53228209e-7},
        {"dvt1=0 dvt0=1e-13", 3.39534242e-6},
        {"dvt1=1e-12 dvt0=1e-13", 3.39534242e-6},
        {"dvt1=.05 dvt0=0", 6.86169583e-4},
    };
    for (const auto& p : points) {
        for (const int sign : {1, -1}) {
            const std::string card = std::string(".model ch ") +
                (sign > 0 ? "nmos vth0=.5" : "pmos vth0=-.5") +
                " level=14 version=4.8.1 toxe=3n u0=.067 vsat=8e4 " + p.parameters + "\n";
            const auto row = drain_row_of_m1("M1 d g s b ch L=.18u W=1u", card,
                                             sign * 1.8, sign * 1.8, 0.0, 0.0);
            EXPECT_NEAR(sign * row.ids, p.id, 2e-17 + 2e-4 * p.id) << card;
        }
    }
}

// ngspice-47 with fixed terminal voltages and W=0.5 um, L=0.18 um.
// The C++ model parameters also apply to the DC bias used in AC and transient.
TEST(BSIM4AgainstNgspice, NarrowWidthThresholdFromDeviceParameters) {
    struct Point { Real dvt2w, vth, id, gmb; };
    const Point points[] = {
        {0.5, 0.734200276, 8.78216380e-5, 2.34828855e-5},
        {-0.4, 0.718114684, 9.22440700e-5, 1.33660337e-5},
    };
    for (const auto& p : points) {
        for (const int sign : {1, -1}) {
            auto model = devices::bsim4_params_from_model(
                {{"toxe", 3e-9}, {"vth0", sign * .5}, {"u0", .067}, {"vsat", 8e4}}, "ch");
            model.w = .5e-6;
            model.l = .18e-6;
            model.dvt0w = .08;
            model.dvt1w = 3e5;
            model.dvt2w = p.dvt2w;
            model.type = sign;
            model.compute_derived_params(model.tnom);
            devices::BSIM4Core core(model, sign < 0);
            const Real lt0 = model.factor1 * std::sqrt(model.Xdep0);
            const Real theta0 = devices::bsim4_short_channel_factor(model.dsub * model.get_leff() / lt0).value;
            const auto op = core.evaluate(sign * 1.2, sign * .5, 0.0, sign * -.5, model.tnom, theta0);
            SCOPED_TRACE(p.dvt2w);
            EXPECT_NEAR(sign * op.vth, p.vth, 1e-5);
            EXPECT_NEAR(sign * op.ids, p.id, 2e-4 * p.id);
            EXPECT_NEAR(op.gmb, p.gmb, 1e-3 * p.gmb);
        }
    }
}

// The threshold voltage follows ngspice-47's to a nanovolt with body bias and
// temperature: k/q, q and the permittivities are BSIM4's own (CODATA's move
// these points by up to 3 uV). ngspice-47, run 2026-12-22: `@m1[vth]` for the
// reference card with <extra>, VGS = 0.9 V, VDS = 0.05 V.
struct ThresholdPoint {
    std::map<std::string, Real> extra;
    Real length, width, vbs, celsius, vth;
};

void expect_thresholds(const std::vector<ThresholdPoint>& points) {
    for (const auto& p : points) {
        std::map<std::string, Real> card = {{"toxe", 3e-9}, {"vth0", 0.5}, {"u0", 0.067}, {"vsat", 8e4}};
        card.insert(p.extra.begin(), p.extra.end());
        auto model = devices::bsim4_params_from_model(card, "nch");
        model.w = p.width;
        model.l = p.length;
        model.compute_derived_params(model.tnom);
        const Real lt0 = model.factor1 * std::sqrt(model.Xdep0);
        const Real theta0 = devices::bsim4_short_channel_factor(model.dsub * model.get_leff() / lt0).value;
        devices::BSIM4Core core(model, false);
        const auto op = core.evaluate(0.9, 0.05, 0.0, p.vbs, p.celsius + 273.15, theta0);
        EXPECT_NEAR(op.vth, p.vth, 1e-9) << "L=" << p.length << " VBS=" << p.vbs << " T=" << p.celsius;
    }
}

TEST(BSIM4AgainstNgspice, ThresholdWithBodyBiasToANanovolt) {
    expect_thresholds({
        {{}, 0.18e-6, 1e-6, -1.0, 27.0, 0.771108579541},
        {{}, 0.09e-6, 0.2e-6, -3.0, 125.0, 0.660906774884},
        {{{"k1", 0.53}, {"k2", -0.0186}}, 0.09e-6, 1e-6, -2.0, -40.0, 1.066617021852},
    });
}

// EPSROX, the relative permittivity of the gate dielectric, is part of Coxe
// everywhere, also in Weff VSAT Coxe of the saturation voltage and of the
// output resistance. ngspice-47, run 2026-12-22: `@m1[id]` for the reference
// card with <extra>, W = 1 um.
TEST(BSIM4AgainstNgspice, GateDielectricOtherThanSiliconDioxide) {
    struct Point {
        const char* extra;
        const char* length;
        Real vgs, vds, vbs, id;
    };
    for (const auto& p : {Point{"epsrox=7", "0.18u", 1.0, 1.0, 0.0, 2.3726853793e-04},
                          Point{"epsrox=20", "0.09u", 1.2, 1.2, -0.8, 1.2332010767e-03},
                          Point{"epsrox=7 rdsw=500", "0.09u", 1.2, 1.2, -0.8, 5.3757098793e-04}}) {
        const DrainRow row = drain_row_of_m1(
            std::string("M1 d g s b nch W=1u L=") + p.length,
            std::string(".model nch nmos level=14 version=4.8.1 toxe=3e-9 vth0=0.5 u0=0.067 vsat=8e4 ") +
                p.extra + "\n",
            p.vds, p.vgs, 0.0, p.vbs);
        EXPECT_NEAR(row.ids, p.id, 2e-5 * p.id) << p.extra;
    }
}

// The output-resistance terms of DIBL, of the substrate current and of
// channel-length modulation count however large their Early voltages are:
// here above 1e5 V each, or with PCLM near zero. ngspice-47, run 2026-12-23:
// `id gm gds gmbs` of m1 for the reference card with <extra>, W = 1 um,
// L = 0.18 um, VGS = 1.2 V, VDS = 1.3 V.
TEST(BSIM4AgainstNgspice, LargeEarlyVoltages) {
    struct Point {
        const char* extra;
        Real vbs, id, gm, gds, gmb;
    };
    for (const auto& p : {
             Point{"pdits=0.1 pditsd=1.2 pditsl=1e6 fprout=100 pvag=1.5", 0.0,
                   2.281109460248e-04, 5.627908507593e-04, 2.26135511604e-05, 6.608776695933e-05},
             Point{"pscbe1=4.2e8 pscbe2=1e-5 pclm=0.8 pdiblc1=0.4 pdiblc2=0.01", -0.7,
                   1.983752087571e-04, 5.810845214196e-04, 2.980316548015e-05, 4.015240368646e-05},
             Point{"pclm=2e-5", 0.0,
                   1.887950860491e-04, 5.034458501097e-04, 1.071914227626e-05, 5.904110466697e-05},
             Point{"pdiblc1=0 pdiblc2=1e-6", 0.0,
                   2.384771801842e-04, 6.224341272202e-04, 2.867794908637e-05, 7.557601664607e-05},
             Point{"pdiblc1=0 pdiblc2=0", 0.0,
                   2.384765238218e-04, 6.224339579462e-04, 2.867720570463e-05, 7.557597944666e-05}}) {
        const DrainRow row = drain_row_of_m1(
            "M1 d g s b nch W=1u L=0.18u",
            std::string(".model nch nmos level=14 version=4.8.1 toxe=3e-9 vth0=0.5 u0=0.067 vsat=8e4 ") +
                p.extra + "\n",
            1.3, 1.2, 0.0, p.vbs);
        EXPECT_NEAR(row.ids, p.id, 1e-9 * p.id) << p.extra;
        EXPECT_NEAR(row.gm, p.gm, 1e-9 * p.gm) << p.extra;
        EXPECT_NEAR(row.gds, p.gds, 1e-8 * p.gds) << p.extra;
        EXPECT_NEAR(row.gmb, p.gmb, 1e-9 * p.gmb) << p.extra;
    }
}

// Dopings of the channel, the source and drain, and the gate above 1e20,
// 1e23 and 1e23 are per m^3. ngspice-47, run 2026-12-23: `id` of m1 for the
// reference card with <per_cm3> and with <per_m3>, W = 1 um, L = 0.18 um,
// VGS = VDS = 1 V.
TEST(BSIM4AgainstNgspice, DopingsPerCubicMetre) {
    struct Point {
        const char *per_cm3, *per_m3;
        Real id;
    };
    for (const auto& p : {Point{"ndep=3e17", "ndep=3e23", 2.456944742625e-05},
                          Point{"nsd=2e20", "nsd=2e26", 1.235891559863e-04},
                          Point{"ngate=5e19", "ngate=5e25", 9.769636897436e-05}}) {
        for (const char* extra : {p.per_cm3, p.per_m3}) {
            const DrainRow row = drain_row_of_m1("M1 d g s b nch L=0.18u W=1u",
                std::string(".model nch nmos level=14 version=4.8.1 toxe=3e-9 vth0=0.5 u0=0.067 vsat=8e4 ") +
                    extra + "\n", 1.0, 1.0, 0.0, 0.0);
            EXPECT_NEAR(row.ids, p.id, 1e-7 * p.id) << extra;
        }
    }
}

// The depletion of the poly-silicon gate (NGATE) takes a part of the gate
// voltage above VFB + phi, on either side of the drain/source interchange.
// VFB is that of the card or follows from VTH0, and NGATE above 1e23 is
// per m^3. ngspice-47, run 2026-12-23: `id gm gds gmbs` of m1 for the
// reference card with <extra>, W = 1 um, L = 0.18 um; for PMOS with VTH0 and
// all voltages negated, which gives the same values.
TEST(BSIM4AgainstNgspice, PolyGateDepletion) {
    struct Point {
        const char* extra;
        Real vgs, vds, vbs, id, gm, gds, gmb;
    };
    for (const auto& p : {
             Point{"ngate=2e18", 0.4, 1.0, 0.0,
                   4.727171787090e-11, 9.840313126433e-10, 2.958259445534e-11, 2.337478545133e-10},
             Point{"ngate=2e18", 1.8, 1.8, 0.0,
                   1.327691037663e-04, 3.207789719907e-04, 2.536777529205e-05, 7.163806860374e-05},
             Point{"ngate=5e19", 1.0, 1.0, 0.0,
                   9.769636897436e-05, 4.571219759460e-04, 2.482767625049e-05, 6.322514848818e-05},
             Point{"ngate=5e25", 1.8, 0.05, -1.0,
                   6.972451743427e-05, 5.390158510767e-05, 1.294590604653e-03, 6.311054392600e-06},
             Point{"ngate=5e19 vfb=-0.7", 1.8, 1.8, 0.0,
                   5.715734941294e-04, 5.984373625916e-04, 6.416395427343e-05, 8.575223435567e-05}}) {
        for (const int sign : {1, -1}) {
            const DrainRow row = drain_row_of_m1(
                "M1 d g s b ch L=0.18u W=1u",
                std::string(sign > 0 ? ".model ch nmos vth0=0.5" : ".model ch pmos vth0=-0.5") +
                    " level=14 version=4.8.1 toxe=3e-9 u0=0.067 vsat=8e4 " + p.extra + "\n",
                sign * p.vds, sign * p.vgs, 0.0, sign * p.vbs);
            SCOPED_TRACE(std::string(p.extra) + (sign > 0 ? " N" : " P"));
            EXPECT_NEAR(sign * row.ids, p.id, 1e-7 * p.id);
            EXPECT_NEAR(row.gm, p.gm, 1e-7 * p.gm);
            EXPECT_NEAR(row.gds, p.gds, 1e-7 * p.gds);
            EXPECT_NEAR(row.gmb, p.gmb, 1e-7 * p.gmb);
        }
    }

    // Drain and source interchanged: the gate voltage counts from the drain
    const DrainRow reverse = drain_row_of_m1("M1 d g s b nch L=0.18u W=1u",
        ".model nch nmos level=14 version=4.8.1 toxe=3e-9 vth0=0.5 u0=0.067 vsat=8e4 ngate=5e19\n",
        -0.6, 1.8, 0.0, -0.6);
    EXPECT_NEAR(reverse.ids, -7.135945312799e-04, 1e-7 * 7.135945312799e-04);

    // As in the BSIM4 code, a gate of 1e18 cm^-3 and less does not deplete
    auto current = [](const char* extra) {
        return drain_row_of_m1("M1 d g s b nch L=0.18u W=1u",
            std::string(".model nch nmos level=14 version=4.8.1 toxe=3e-9 vth0=0.5 u0=0.067 vsat=8e4 ") +
                extra + "\n", 1.0, 1.0, 0.0, 0.0).ids;
    };
    EXPECT_EQ(current("ngate=1e18"), current(""));
}

// The DIBL term of the output resistance (PDIBLC1) takes the depletion width
// of the threshold's DIBL, however light the channel doping. ngspice-47, run
// 2026-12-23: `id gm gds gmbs` of m1 for the reference card with <extra>,
// W = 1 um, L = 0.18 um, VBS = 0.
TEST(BSIM4AgainstNgspice, OutputResistanceOfALightlyDopedChannel) {
    struct Point {
        const char* extra;
        Real vgs, vds, id, gm, gds, gmb;
    };
    for (const auto& p : {
             Point{"ndep=2e14", 1.0, 1.0,
                   1.28390575038808e-03, 6.55265320491567e-04, 9.36632739532002e-04, -7.3117976252816e-04},
             Point{"ndep=5e14 dvt0=0 eta0=0", 1.0, 1.0,
                   3.82471020463922e-04, 6.51030883264520e-04, 3.26627794113018e-04, 1.68823717790645e-05},
             Point{"ndep=5e14 dvt0=0 eta0=0", 0.6, 1.5,
                   2.47395679480172e-05, 6.33445463480598e-04, 1.90396967602336e-05, 1.41232420929731e-05}}) {
        const DrainRow row = drain_row_of_m1(
            "M1 d g s b nch W=1u L=0.18u",
            std::string(".model nch nmos level=14 version=4.8.1 toxe=3e-9 vth0=0.5 u0=0.067 vsat=8e4 ") +
                p.extra + "\n",
            p.vds, p.vgs, 0.0, 0.0);
        SCOPED_TRACE(p.extra);
        EXPECT_NEAR(row.ids, p.id, 1e-7 * p.id);
        EXPECT_NEAR(row.gm, p.gm, 1e-7 * p.gm);
        EXPECT_NEAR(row.gds, p.gds, 1e-7 * p.gds);
        EXPECT_NEAR(row.gmb, p.gmb, 1e-7 * std::abs(p.gmb));
    }
}

// K3B, the body-bias coefficient of the narrow-width threshold shift, is part
// of the bulk charge factor Abulk too, where it counts at VBS = 0 as well.
// ngspice-47, run 2026-12-23: `id gm gds gmbs` of m1 for the reference card
// with <extra>, L = 0.18 um.
TEST(BSIM4AgainstNgspice, NarrowWidthTermOfTheBulkChargeFactor) {
    struct Point {
        const char* extra;
        const char* width;
        Real vgs, vds, vbs, id, gm, gds, gmb;
    };
    for (const auto& p : {
             Point{"k3b=10", "1u", 1.2, 1.3, 0.0,
                   2.5061032049136e-04, 6.2616054374815e-04, 4.2063551887893e-05, 7.1507591736247e-05},
             Point{"k3b=-10", "1u", 0.7, 0.1, -0.8,
                   2.5056341465865e-07, 7.7228447366831e-06, 5.8394949459250e-07, 5.8430197675324e-07},
             Point{"k3=0 k3b=2 w0=0", "0.15u", 1.2, 1.3, 0.0,
                   4.3778056638408e-05, 9.7216674895608e-05, 7.1173525663678e-06, 8.3046354738098e-06},
             Point{"k3=0 k3b=2 w0=0 ags=0.4 b0=1e-7", "0.5u", 1.2, 0.6, -0.7,
                   1.0587571360465e-04, 2.6805908563390e-04, 4.3178813636767e-05, 1.6061753521167e-05}}) {
        const DrainRow row = drain_row_of_m1(
            std::string("M1 d g s b nch L=0.18u W=") + p.width,
            std::string(".model nch nmos level=14 version=4.8.1 toxe=3e-9 vth0=0.5 u0=0.067 vsat=8e4 ") +
                p.extra + "\n",
            p.vds, p.vgs, 0.0, p.vbs);
        EXPECT_NEAR(row.ids, p.id, 1e-8 * p.id) << p.extra;
        EXPECT_NEAR(row.gm, p.gm, 1e-8 * p.gm) << p.extra;
        EXPECT_NEAR(row.gds, p.gds, 1e-7 * p.gds) << p.extra;
        EXPECT_NEAR(row.gmb, p.gmb, 1e-8 * p.gmb) << p.extra;
    }
}

// The BSIM4 code bends Abulk0 and Abulk below 0.1 smoothly towards 0.05, each
// from its own value (A0 below zero, a large AGS, a large K3B), and sets no
// upper limit (B0). ngspice-47, run 2026-12-23, as above.
TEST(BSIM4AgainstNgspice, LimitsOfTheBulkChargeFactor) {
    struct Point {
        const char* extra;
        const char* width;
        Real vgs, vds, vbs, id, gm, gds, gmb;
    };
    for (const auto& p : {
             Point{"a0=-10", "1u", 1.2, 1.3, 0.0,
                   3.7999710162390e-04, 8.2813188820448e-04, 6.5360510300684e-05, 3.0706082572765e-04},
             Point{"a0=-6 ags=-1", "1u", 0.8, 0.1, -0.7,
                   6.0051206258508e-06, 1.1845369675288e-04, 2.4166277181288e-05, 9.2936110978223e-06},
             Point{"a0=2 ags=40", "1u", 1.2, 0.6, 0.0,
                   2.6900964108080e-04, 7.7622763290633e-04, 1.3432184516113e-04, 2.0006821028437e-04},
             Point{"k3=0 k3b=40 w0=0 a0=6", "0.15u", 1.2, 0.6, 0.0,
                   6.0281456184139e-05, 9.5806107042492e-05, 5.6241546009777e-05, -5.725555014514e-05},
             Point{"k1=0.5 k2=0 b0=1e-4", "1u", 1.2, 1.3, 0.0,
                   1.8919166136029e-05, 6.3484131649845e-05, 3.2763833913563e-06, 8.5213581228256e-06}}) {
        const DrainRow row = drain_row_of_m1(
            std::string("M1 d g s b nch L=0.18u W=") + p.width,
            std::string(".model nch nmos level=14 version=4.8.1 toxe=3e-9 vth0=0.5 u0=0.067 vsat=8e4 ") +
                p.extra + "\n",
            p.vds, p.vgs, 0.0, p.vbs);
        EXPECT_NEAR(row.ids, p.id, 1e-8 * p.id) << p.extra;
        EXPECT_NEAR(row.gm, p.gm, 1e-8 * p.gm) << p.extra;
        EXPECT_NEAR(row.gds, p.gds, 1e-7 * p.gds) << p.extra;
        EXPECT_NEAR(row.gmb, p.gmb, 1e-8 * std::abs(p.gmb)) << p.extra;
    }
}

// DVT0W, DVT1W and DVT2W of a card, the short-channel shift of a narrow
// device; DVT1W and DVT2W default to 5.3e6 1/m and -0.032 1/V. ngspice-47,
// run 2026-12-22, as in ThresholdWithBodyBiasToANanovolt.
TEST(BSIM4AgainstNgspice, NarrowWidthThresholdFromTheCard) {
    expect_thresholds({
        {{{"dvt0w", 1.5}, {"dvt1w", 5e6}}, 0.09e-6, 0.2e-6, -1.0, 27.0, 0.726707814755},
        {{{"dvt0w", 1.5}, {"dvt1w", 5e6}, {"dvt2w", 0.1}}, 0.09e-6, 0.2e-6, -3.0, 27.0, 0.707051698744},
        {{{"dvt0w", 1.5}}, 0.09e-6, 0.2e-6, 0.0, 125.0, 0.675744888081},
    });
}

// BSIM4 4.8.3, equations 13.20–25 and 13.32. Doubling the absolute
// temperature isolates the four mobility exponents, including a negative
// exponent on a negative coefficient. PRT and AT still use the kelvin change.
TEST(BSIM4Temperature, ModeThreeUsesPowerLawsOnlyForMobility) {
    devices::BSIM4Params p;
    p.tempmod = 3;
    p.tnom = 200.0;
    p.ua = 2e-9;
    p.ub = 4e-18;
    p.uc = -1e-9;
    p.ud = 2e17;
    p.ua1 = 1.0;
    p.ub1 = -1.0;
    p.uc1 = -2.0;
    p.ud1 = 2.0;
    p.vsat = 80000.0;
    p.at = .001;
    const auto [ua, ub, uc, ud] = p.mobility_coefficients(400.0);
    EXPECT_DOUBLE_EQ(ua, 4e-9);
    EXPECT_DOUBLE_EQ(ub, 2e-18);
    EXPECT_DOUBLE_EQ(uc, -2.5e-10);
    EXPECT_DOUBLE_EQ(ud, 8e17);
    EXPECT_DOUBLE_EQ(p.transport_parameter(120.0, .0005, 400.0), 132.0);
    EXPECT_DOUBLE_EQ(p.saturation_velocity(400.0), 64000.0);
}

// A long channel in saturation, far above the threshold: the noise factors of
// the drain and the gate are 2/3 and 16/135, their cross term is 1/9, and the
// correlation is (1/9) / sqrt(2/3 * 16/135) = 0.395 (van der Ziel).
TEST(BSIM4Noise, GateNoiseCorrelationOfALongChannel) {
    auto p = devices::bsim4_params_from_model(
        {{"vth0", .5}, {"toxe", 3e-9}, {"tnoimod", 2}, {"tnoic", 0}, {"k1", 0}, {"k2", 0}, {"a0", 0}}, "ch");
    p.w = 10e-6;
    p.l = 100e-6;
    devices::BSIM4Core device(p, false);
    const auto noise = device.evaluate_noise(6.0, 8.0, 0.0, 0.0, 300.15, 0.0);
    EXPECT_NEAR(noise.gate_noise_correlation, 0.395, 0.004);
}

// PRT, the temperature coefficient of the source/drain resistance: for
// TEMPMOD = 0, BSIM4 adds PRT (T / TNOM - 1) to RDSW and to RDSWMIN, and sets
// either to zero where it then is negative (BSIM4 4.8.3 b4temp.c and
// b4check.c; ngspice-47 warns "Rdswmin at current temperature ... is
// negative. Set to zero." at -40 C here). ngspice-47, run 2026-11-21: `id gm
// gds gmbs` of m1 for the reference card with PRT (and WR) added, TNOM = 27 C
// by default, ".options temp=<T>", VBS = 0.
TEST(BSIM4AgainstNgspice, ResistanceTemperatureCoefficient) {
    struct Point {
        const char* extra;
        Real celsius, vgs, vds;
        Real id, gm, gds, gmbs;
    };
    const Point points[] = {
        {"prt=100", 100.0, 1.0, 1.0, 1.031982e-04, 4.386847e-04, 2.515803e-05, 5.098189e-05},
        {"prt=100", 100.0, 1.0, 0.05, 2.305873e-05, 6.817505e-05, 4.089174e-04, 9.456655e-06},
        {"prt=100", 100.0, 1.8, 1.8, 5.712953e-04, 6.116536e-04, 6.336622e-05, 6.613293e-05},
        {"prt=100", -40.0, 1.0, 0.05, 3.901680e-05, 1.282546e-04, 6.573084e-04, 1.905093e-05},
        {"prt=100", -40.0, 1.8, 1.8, 8.339461e-04, 8.773435e-04, 8.510996e-05, 1.070088e-04},
        {"prt=500 wr=0.9", -40.0, 1.8, 1.8,
         8.819032e-04, 9.297548e-04, 9.338121e-05, 1.171777e-04},
        {"prt=500 wr=0.9", 100.0, 1.0, 0.05,
         2.133481e-05, 5.900563e-05, 3.819493e-04, 8.168147e-06},
    };
    for (const auto& p : points) {
        const std::string card =
            std::string(".model nch nmos level=14 version=4.8.1 toxe=3e-9 vth0=0.5 u0=0.067 "
                        "vsat=8e4 ") + p.extra + "\n";
        char options[64];
        std::snprintf(options, sizeof options, ".options temp=%.1f\n", p.celsius);
        const DrainRow row =
            drain_row_of_m1("M1 d g s b nch L=0.18u W=1u", card, p.vds, p.vgs, 0.0, 0.0, options);
        const std::string at = std::string(p.extra) + " " + options + "VGS=" +
                               std::to_string(p.vgs) + " VDS=" + std::to_string(p.vds);
        EXPECT_NEAR(row.ids, p.id, 2e-4 * p.id) << at;
        EXPECT_NEAR(row.gm, p.gm, 1e-3 * p.gm) << at;
        EXPECT_NEAR(row.gds, p.gds, 1e-3 * p.gds) << at;
        EXPECT_NEAR(row.gmb, p.gmbs, 1e-3 * p.gmbs) << at;
    }
}

// ngspice-47 operating points for the gate-overdrive resistance floor.
// Use the same mobility for both polarities to check the signed drain stamp.
TEST(BSIM4AgainstNgspice, ResistanceFloorFromModelCard) {
    struct Point {
        const char* geometry;
        const char* options;
        const char* floor;
        Reference bias;
    };
    const Point points[] = {
        {"W=1u NF=1", ".options temp=-40\n", "350",
         {1.8, 1.8, 0.0, 6.29302417e-4, 5.92072513e-4, 5.72333817e-5, 6.09539991e-5}},
        {"W=3u NF=2", ".options temp=27\n", "350",
         {1.2, 0.5, -0.5, 4.68610080e-4, 1.17887556e-3, 2.59715538e-4, 9.65363298e-5}},
        {"W=3u NF=2", ".options temp=100\n", "75",
         {1.0, 0.05, 0.0, 6.92116270e-5, 1.93653706e-4, 1.23277547e-3, 2.70088271e-5}},
    };
    for (const auto& p : points) {
        for (const int sign : {1, -1}) {
            const auto& ref = p.bias;
            const std::string card = std::string(".model ch ") +
                (sign > 0 ? "nmos vth0=0.5" : "pmos vth0=-0.5") +
                " level=14 version=4.8.1 toxe=3n u0=.067 vsat=8e4 rdsw=150 prt=100 wr=.9 rdswmin=" +
                p.floor + "\n";
            SCOPED_TRACE(card + p.geometry + " " + p.options);
            const DrainRow row = drain_row_of_m1(std::string("M1 d g s b ch L=.18u ") + p.geometry,
                                                 card, sign * ref.vds, sign * ref.vgs, 0.0,
                                                 sign * ref.vbs, p.options);
            EXPECT_NEAR(sign * row.ids, ref.id, 2e-4 * ref.id);
            EXPECT_NEAR(row.gm, ref.gm, 1e-3 * ref.gm);
            EXPECT_NEAR(row.gds, ref.gds, 1e-3 * ref.gds);
            EXPECT_NEAR(row.gmb, ref.gmbs, 1e-3 * ref.gmbs);
        }
    }
}

// DSUB, the DIBL coefficient of the threshold, takes the value of DROUT when
// the card does not give it (BSIM4 4.8.3 b4set.c); a card that gives DSUB
// keeps it. ngspice-47, run 2026-11-21: `id gm gds gmbs` of m1 for
//
//   .model nch nmos level=14 version=4.8.1 toxe=2e-9 vth0=0.4 u0=0.03 vsat=1e5 <extra>
//   M1 d g 0 b nch L=0.09u W=1u, VBS = 0
//
// With DROUT = 0.3 the DIBL shift is large enough to make gmbs negative.
TEST(BSIM4AgainstNgspice, DsubDefaultsToDrout) {
    struct Point {
        const char* extra;
        Real vgs, vds;
        Real id, gm, gds, gmbs;
    };
    const Point points[] = {
        {"drout=0.3", 0.6, 1.2, 1.264765e-04, 1.196847e-03, 1.711610e-04, -1.546362e-05},
        {"drout=0.3", 1.2, 1.2, 7.051427e-04, 8.888970e-04, 4.472779e-04, -1.611683e-05},
        {"drout=0.3", 0.6, 0.05, 4.992666e-06, 9.217409e-05, 7.243528e-05, 3.489092e-06},
        {"drout=1", 0.6, 1.2, 1.407893e-05, 2.880668e-04, 6.125130e-06, 1.069648e-05},
        {"drout=0.3 dsub=0.56", 0.6, 1.2, 7.424805e-05, 1.041407e-03, 7.952337e-05, 2.898417e-05},
    };
    for (const auto& p : points) {
        const std::string card =
            std::string(".model nch nmos level=14 version=4.8.1 toxe=2e-9 vth0=0.4 u0=0.03 "
                        "vsat=1e5 ") + p.extra + "\n";
        const DrainRow row =
            drain_row_of_m1("M1 d g s b nch L=0.09u W=1u", card, p.vds, p.vgs, 0.0, 0.0);
        const std::string at = std::string(p.extra) + " VGS=" + std::to_string(p.vgs) +
                               " VDS=" + std::to_string(p.vds);
        EXPECT_NEAR(row.ids, p.id, 2e-4 * p.id) << at;
        EXPECT_NEAR(row.gm, p.gm, 1e-3 * std::abs(p.gm)) << at;
        EXPECT_NEAR(row.gds, p.gds, 1e-3 * std::abs(p.gds)) << at;
        EXPECT_NEAR(row.gmb, p.gmbs, 1e-3 * std::abs(p.gmbs)) << at;
    }
}

// XL and XW, the offsets of the drawn length and width due to mask and etch,
// add to L and to the width of one finger before LINT and WINT are taken off
// (BSIM4 4.8.3 b4temp.c: Lnew = L + XL, Wnew = W / NF + XW). ngspice-47, run
// 2026-11-21: `id gm gds gmbs` of m1 for the reference card with XL and XW
// added, VBS = 0.
TEST(BSIM4AgainstNgspice, MaskAndEtchOffsets) {
    struct Point {
        const char* extra;
        const char* instance;
        Real vgs, vds;
        Real id, gm, gds, gmbs;
    };
    const Point points[] = {
        {"xl=-20n", "M1 d g s b nch L=0.18u W=1u", 1.0, 1.0,
         1.334358e-04, 5.740063e-04, 3.692863e-05, 6.702098e-05},
        {"xw=50n", "M1 d g s b nch L=0.18u W=1u", 1.0, 1.0,
         1.295435e-04, 5.603433e-04, 3.126674e-05, 6.926451e-05},
        {"xl=-20n xw=50n", "M1 d g s b nch L=0.18u W=1u", 1.8, 1.8,
         7.837104e-04, 8.193489e-04, 9.333495e-05, 8.931589e-05},
        {"xl=-20n xw=50n", "M1 d g s b nch L=0.18u W=1u", 1.0, 0.05,
         3.361626e-05, 1.063809e-04, 5.789036e-04, 1.457901e-05},
        {"xl=20n xw=-0.2u", "M1 d g s b nch L=0.18u W=1u", 1.0, 1.0,
         9.059279e-05, 3.980001e-04, 1.967083e-05, 5.103348e-05},
        {"xw=50n", "M1 d g s b nch L=0.18u W=2u nf=2", 1.8, 1.8,
         1.464495e-03, 1.564875e-03, 1.566237e-04, 1.816377e-04},
    };
    for (const auto& p : points) {
        const std::string card =
            std::string(".model nch nmos level=14 version=4.8.1 toxe=3e-9 vth0=0.5 u0=0.067 "
                        "vsat=8e4 ") + p.extra + "\n";
        const DrainRow row = drain_row_of_m1(p.instance, card, p.vds, p.vgs, 0.0, 0.0);
        const std::string at = std::string(p.extra) + " " + p.instance + " VGS=" +
                               std::to_string(p.vgs) + " VDS=" + std::to_string(p.vds);
        EXPECT_NEAR(row.ids, p.id, 2e-4 * p.id) << at;
        EXPECT_NEAR(row.gm, p.gm, 1e-3 * p.gm) << at;
        EXPECT_NEAR(row.gds, p.gds, 1e-3 * p.gds) << at;
        EXPECT_NEAR(row.gmb, p.gmbs, 1e-3 * p.gmbs) << at;
    }
}

// PRWB, the body-bias coefficient of Rds, multiplies the rise of sqrt(Phis)
// over sqrt(Phi), so it has no effect at VBS = 0 (BSIM4 4.8.3 b4ld.c). With
// body bias gmbs is here the small difference of the body effects of Vth and
// of Rds.
// ngspice-47, run 2026-11-21: `id gm gds gmbs` of m1 for
//
//   .model nch nmos level=14 version=4.8.1 toxe=2e-9 vth0=0.4 u0=0.03 vsat=1e5 <extra>
//   M1 d g 0 b nch L=0.09u W=1u
TEST(BSIM4AgainstNgspice, ResistanceBodyBiasCoefficient) {
    struct Point {
        const char* extra;
        Real vgs, vds, vbs;
        Real id, gm, gds, gmbs;
    };
    const Point points[] = {
        {"prwb=0.2", 1.2, 1.2, 0.0, 5.133164e-04, 9.088863e-04, 1.698216e-04, 3.250307e-05},
        {"prwb=0.2", 1.2, 0.05, 0.0, 6.721244e-05, 8.175533e-05, 1.257236e-03, 7.679876e-06},
        {"prwb=0.2", 1.2, 0.05, -0.8, 6.315824e-05, 7.792985e-05, 1.185023e-03, 3.228307e-06},
        {"prwb=0.2 rdsw=500", 1.2, 1.2, -0.8,
         4.432191e-04, 7.514371e-04, 1.543774e-04, 4.082084e-06},
        {"prwb=-0.1 rdsw=500", 1.2, 0.05, -0.8,
         5.287505e-05, 6.109865e-05, 1.002819e-03, 3.276873e-07},
    };
    for (const auto& p : points) {
        const std::string card =
            std::string(".model nch nmos level=14 version=4.8.1 toxe=2e-9 vth0=0.4 u0=0.03 "
                        "vsat=1e5 ") + p.extra + "\n";
        const DrainRow row =
            drain_row_of_m1("M1 d g s b nch L=0.09u W=1u", card, p.vds, p.vgs, 0.0, p.vbs);
        const std::string at = std::string(p.extra) + " VGS=" + std::to_string(p.vgs) +
                               " VDS=" + std::to_string(p.vds) + " VBS=" + std::to_string(p.vbs);
        EXPECT_NEAR(row.ids, p.id, 2e-4 * p.id) << at;
        EXPECT_NEAR(row.gm, p.gm, 1e-3 * p.gm) << at;
        EXPECT_NEAR(row.gds, p.gds, 1e-3 * p.gds) << at;
        EXPECT_NEAR(row.gmb, p.gmbs, 1e-3 * p.gmbs) << at;
    }
}

// Strong body bias: Vbseff follows Vbs down to VBSC and then levels off
// (BSIM4 4.8.3 b4ld.c), where VBSC is 0.9 (phi - (K1 / (2 K2))^2) limited to
// -30 V to -3 V for K2 < 0, and at most VBM (b4temp.c). K2 = -0.3 (with
// K1 = 0.53, the default when only K2 is given) gives VBSC = -3 V; the
// reference card gives about -6.7 V. ngspice-47, run 2026-11-21: `id gm gds
// gmbs` of m1 for the reference card with <extra>, L = 0.18 um, W = 1 um.
TEST(BSIM4AgainstNgspice, StrongBodyBias) {
    struct Point {
        const char* extra;
        Real vgs, vds, vbs;
        Real id, gm, gds, gmbs;
    };
    const Point points[] = {
        {"k2=-0.3", 1.0, 1.0, -1.0, 1.503119e-04, 5.796334e-04, 3.663403e-05, -7.845208e-05},
        {"k2=-0.3", 1.0, 1.0, -3.0, 3.732647e-04, 6.935759e-04, 8.200463e-05, -7.217976e-05},
        {"k2=-0.3", 1.0, 1.0, -5.0, 3.809922e-04, 6.958078e-04, 8.357128e-05, -1.100030e-07},
        {"k2=-0.3", 1.8, 1.8, -5.0, 1.071010e-03, 8.101868e-04, 1.108232e-04, -1.381891e-07},
        {"k2=-0.3", 0.6, 1.0, -3.0, 1.106824e-04, 5.977090e-04, 3.141091e-05, -5.790727e-05},
        {"", 1.0, 1.0, -5.0, 4.737332e-05, 4.382350e-04, 1.864956e-05, -2.670049e-06},
        {"", 1.8, 1.8, -5.0, 5.990866e-04, 7.428428e-04, 7.508538e-05, -8.650276e-06},
    };
    for (const auto& p : points) {
        const std::string card =
            std::string(".model nch nmos level=14 version=4.8.1 toxe=3e-9 vth0=0.5 u0=0.067 "
                        "vsat=8e4 ") + p.extra + "\n";
        const DrainRow row =
            drain_row_of_m1("M1 d g s b nch L=0.18u W=1u", card, p.vds, p.vgs, 0.0, p.vbs);
        const std::string at = std::string(p.extra) + " VGS=" + std::to_string(p.vgs) +
                               " VDS=" + std::to_string(p.vds) + " VBS=" + std::to_string(p.vbs);
        EXPECT_NEAR(row.ids, p.id, 2e-4 * p.id) << at;
        EXPECT_NEAR(row.gm, p.gm, 1e-3 * p.gm) << at;
        EXPECT_NEAR(row.gds, p.gds, 1e-3 * p.gds) << at;
        EXPECT_NEAR(row.gmb, p.gmbs, std::max(1e-3 * std::abs(p.gmbs), 1e-5 * p.gm)) << at;
    }
}

// ngspice-47 OP, VDS=0 and VGS=0.9 V in channel coordinates. Isolating
// K1 makes the threshold sensitive to the nominal surface potential alone.
TEST(BSIM4AgainstNgspice, BodyEffectAcrossNominalTemperatureAndDoping) {
    struct Point { Real tnom_c, ndep, vbs, vth; };
    const Point points[] = {
        {0.0, 5e16, -0.5, 0.695375511119248},
        {27.0, 1.7e17, -3.0, 1.338733783883039},
        {75.0, 5e17, -1.0, 0.854929265978977},
    };
    for (const auto& p : points) {
        for (const int sign : {1, -1}) {
            auto model = devices::bsim4_params_from_model(
                {{"toxe", 3e-9}, {"vth0", sign * 0.5}, {"u0", 0.067}, {"vsat", 8e4},
                 {"tnom", p.tnom_c}, {"ndep", p.ndep}, {"k1", 0.8}, {"k2", 0.0},
                 {"k3", 0.0}, {"dvt0", 0.0}, {"lpe0", 0.0}, {"lpeb", 0.0}}, "ch");
            model.w = 1e-6;
            model.l = 0.18e-6;
            model.type = sign;
            model.compute_derived_params(model.tnom);
            devices::BSIM4Core core(model, sign < 0);
            const auto op = core.evaluate(sign * 0.9, 0.0, 0.0, sign * p.vbs, model.tnom, 0.0);
            EXPECT_NEAR(sign * op.vth, p.vth, 1e-10) << "TNOM=" << p.tnom_c << " type=" << sign;
        }
    }
}

// A TNOM other than 27 C: phi and Vbi take the intrinsic carrier density at
// TNOM, 1.45e10 (TNOM / 300.15)^1.5 exp(Eg0(300.15) / (2 Vt(300.15)) -
// Eg0(TNOM) / (2 Vt(TNOM))) cm^-3 (BSIM4 4.8.3 b4temp.c). ngspice-47, run
// 2026-11-21: `id gm gds gmbs` of m1 for the reference card with TNOM (and
// PRT) added, ".options temp=<T>", L = 0.18 um, W = 1 um.
TEST(BSIM4AgainstNgspice, NominalTemperatureOtherThan27C) {
    struct Point {
        const char* extra;
        Real celsius, vgs, vds, vbs;
        Real id, gm, gds, gmbs;
    };
    const Point points[] = {
        {"tnom=50", 50.0, 1.0, 1.0, 0.0, 1.241101e-04, 5.402347e-04, 2.974885e-05, 6.766748e-05},
        {"tnom=50", 50.0, 0.4, 1.0, 0.0, 8.056049e-10, 2.576318e-08, 4.821972e-10, 3.643659e-09},
        {"tnom=50", 50.0, 1.0, 0.05, 0.0, 2.994819e-05, 9.312431e-05, 5.202889e-04, 1.364839e-05},
        {"tnom=50", 50.0, 1.0, 1.0, -1.0, 7.951818e-05, 4.990304e-04, 2.211452e-05, 2.907137e-05},
        {"tnom=-20", 27.0, 1.0, 1.0, 0.0, 1.063593e-04, 4.490570e-04, 2.629736e-05, 5.185238e-05},
        {"tnom=-20", 27.0, 0.4, 1.0, 0.0, 5.202638e-10, 1.796777e-08, 3.309658e-10, 2.318965e-09},
        {"tnom=25 prt=100", 27.0, 1.0, 1.0, 0.0,
         1.221796e-04, 5.294826e-04, 2.954339e-05, 6.527108e-05},
    };
    for (const auto& p : points) {
        const std::string card =
            std::string(".model nch nmos level=14 version=4.8.1 toxe=3e-9 vth0=0.5 u0=0.067 "
                        "vsat=8e4 ") + p.extra + "\n";
        char options[64];
        std::snprintf(options, sizeof options, ".options temp=%.1f\n", p.celsius);
        const DrainRow row =
            drain_row_of_m1("M1 d g s b nch L=0.18u W=1u", card, p.vds, p.vgs, 0.0, p.vbs, options);
        const std::string at = std::string(p.extra) + " " + options + "VGS=" +
                               std::to_string(p.vgs) + " VDS=" + std::to_string(p.vds) +
                               " VBS=" + std::to_string(p.vbs);
        EXPECT_NEAR(row.ids, p.id, 2e-4 * p.id) << at;
        EXPECT_NEAR(row.gm, p.gm, 1e-3 * p.gm) << at;
        EXPECT_NEAR(row.gds, p.gds, 1e-3 * p.gds) << at;
        EXPECT_NEAR(row.gmb, p.gmbs, 1e-3 * p.gmbs) << at;
    }
}

// BSIM4 13.3–4 and 13.6–7. At each operating temperature, a card with
// explicit corrected coefficients must produce the same current and charge.
TEST(BSIM4AgainstNgspice, ThresholdTemperatureSweepUsesNominalCoefficients) {
    auto p = devices::bsim4_params_from_model(
        {{"tnom", 12}, {"toxe", 3e-9}, {"vth0", .5}, {"voff", -.08}, {"tvoff", .008},
         {"voffcv", .065}, {"tvoffcv", .012}, {"voffl", -1e-9}, {"voffcvl", 3e-9},
         {"nfactor", 1.1}, {"tnfactor", 1.2}, {"eta0", .09}, {"teta0", .16},
         {"capmod", 1}, {"cvchargemod", 1}}, "ch");
    p.w = 1e-6;
    p.l = .24e-6;
    p.compute_derived_params(p.tnom);
    const Real lt = p.factor1 * std::sqrt(p.Xdep0);
    const Real theta = devices::bsim4_short_channel_factor(p.dsub * p.get_leff() / lt).value;
    devices::BSIM4Core swept(p, false);
    const devices::BSIM4Terminals v{.65, .9, 0.0, -.1};
    for (Real celsius : {80.0, -20.0, 12.0, 80.0}) {
        SCOPED_TRACE(celsius);
        const Real temp = celsius + 273.15;
        const Real dt = celsius - 12.0;
        auto fixed = p;
        fixed.voff = -.08 * (1.0 + .008 * dt);
        fixed.voffcv = .065 * (1.0 + .012 * dt);
        fixed.nfactor = 1.1 + 1.2 * dt / 285.15;
        fixed.eta0 = .09 + .16 * dt / 285.15;
        fixed.tvoff = fixed.tvoffcv = fixed.tnfactor = fixed.teta0 = 0.0;
        devices::BSIM4Core reference(fixed, false);
        const auto op = swept.evaluate(v[0], v[1], v[2], v[3], temp, theta);
        const auto expected = reference.evaluate(v[0], v[1], v[2], v[3], temp, theta);
        EXPECT_NEAR(op.vth, expected.vth, 1e-13);
        EXPECT_NEAR(op.ids, expected.ids, 1e-12 * std::abs(expected.ids));
        const auto charge = swept.intrinsic_charges(v, temp, theta);
        const auto q = reference.intrinsic_charges(v, temp, theta);
        for (size_t i = 0; i < q.size(); ++i) EXPECT_NEAR(charge[i], q[i], 1e-27);
    }
}

// ngspice-47 @m1[qg] with no overlaps and the gate in accumulation.
// KT1L affects the DC threshold in all modes and the C-V flat band in 0/1.
TEST(BSIM4AgainstNgspice, FlatBandTemperatureInAccumulation) {
    for (const int mode : {0, 1, 2, 3}) {
        auto p = devices::bsim4_params_from_model(
            {{"tnom", 12}, {"capmod", 1}, {"tempmod", mode}, {"toxe", 3e-9}, {"vth0", .4},
             {"k1", 0}, {"k2", 0}, {"k3", 0}, {"dvt0", 0}, {"lpe0", 0}, {"lpeb", 0},
             {"kt1", -.2}, {"kt1l", 8e-9}, {"at", 0}}, "ch");
        p.w = 1e-6;
        p.l = .2e-6;
        devices::BSIM4Core device(p, false);
        auto q = device.intrinsic_charges({-1.2, 0.0, 0.0, 0.0}, 353.15, 0.0);
        const Real qgate = mode < 2 ? -1.66477552e-15 : -1.85444242e-15;
        EXPECT_NEAR(q[0], qgate, 1e-20) << mode;
    }
}

// BSIM4 2.20–2.22. With NFACTOR=CDSC=CIT=0 the ideality is one.
// The common threshold cancels when the pocket terms are disabled.
TEST(BSIM4AgainstNgspice, PocketShiftAtOperatingAndNominalTemperature) {
    for (int mode : {0, 1, 2, 3}) {
        auto p = devices::bsim4_params_from_model(
            {{"tnom", 27}, {"tempmod", mode}, {"vth0", .45}, {"toxe", 3e-9}, {"at", 0},
             {"nfactor", 0}, {"cdsc", 0}, {"cit", 0}, {"dvtp1", -80}, {"dvtp4", 2.1}}, "ch");
        p.l = .18e-6;
        p.w = 1e-6;
        devices::BSIM4Core reference(p, false);
        p.dvtp0 = 50e-9;
        p.dvtp5 = .055;
        devices::BSIM4Core pocket(p, false);
        for (const Real vd : {0.0, -.35, 1.1}) {
            const Real temp = 353.15;
            const Real drop = std::abs(vd);
            const Real vt = devices::bsim4_thermal_voltage(mode < 2 ? temp : p.tnom);
            const Real expected = vt * std::log1p(50.0 / 180.0 * (1.0 + std::exp(80 * drop)))
                                  - .055 * std::tanh(2.1 * drop);
            const auto base = reference.evaluate(.7, vd, 0.0, -.5, temp, 0.0);
            const auto op = pocket.evaluate(.7, vd, 0.0, -.5, temp, 0.0);
            EXPECT_NEAR(op.vth - base.vth, expected, 1e-12) << mode << ' ' << vd;
        }
    }
}

TEST(BSIM4AgainstNgspice, PocketLengthFactorKeepsRepresentableVoltage) {
    // Equation 2.22 for the drawn length 1 um and a negative DVTP2.
    // The length power alone is 1e312, but the voltage is representable.
    auto p = devices::bsim4_params_from_model(
        {{"dvtp2", -1e-300}, {"dvtp3", 52}, {"dvtp4", 1}, {"dvtp5", .25}}, "ch");
    p.l = 1e-6;
    EXPECT_NEAR(p.asymmetric_pocket_amplitude(), .25 - 1e12, .2);
}
