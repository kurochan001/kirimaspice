// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The operating values of transistors and diodes (Device::operating_values),
// which .OP prints. The expected values are those that ngspice-47 lists for
// the same netlist in a .OP (run 2026-12-25), but for the signs of the P
// devices: here the voltages, the currents, VTH and VDSAT are those at the
// terminals, and ngspice-47 gives most of them the sign of an N device.

#include <gtest/gtest.h>

#include <cmath>
#include <map>
#include <string>

#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/solvers/operating_point_table.hpp"

using namespace kirimaspice;

namespace {

using Values = std::map<std::string, double>;

std::vector<solvers::OperatingPointTable> tables(const std::string& netlist) {
    parser::NetlistParser parser;
    auto parsed = parser.parse_string(netlist);
    parsed.circuit->expand_all_subcircuits();
    solvers::DCSolver solver(*parsed.circuit, parsed.config);
    DenseVector x;
    SolverStats stats;
    EXPECT_EQ(solver.solve(x, stats), ConvergenceStatus::SUCCESS);
    return solvers::operating_point_tables(*parsed.circuit, x);
}

std::map<std::string, Values> by_device(const std::string& netlist) {
    std::map<std::string, Values> found;
    for (const auto& table : tables(netlist)) {
        for (const auto& row : table.rows) {
            EXPECT_EQ(row.values.size(), table.columns.size()) << row.device;
            for (std::size_t k = 0; k < row.values.size(); ++k) {
                found[row.device][std::string(table.columns[k])] = row.values[k];
            }
        }
    }
    return found;
}

void expect_values(const std::map<std::string, Values>& found, const std::string& device, const Values& expected,
                   double relative) {
    ASSERT_TRUE(found.contains(device)) << device;
    for (const auto& [name, value] : expected) {
        ASSERT_TRUE(found.at(device).contains(name)) << device << " " << name;
        EXPECT_NEAR(found.at(device).at(name), value, relative * std::abs(value)) << device << " " << name;
    }
}

const std::string kMosfets = R"(t
Vd d 0 1.2
Vg g 0 0.9
Vb b 0 -0.3
Vdp dp 0 -1.2
Vgp gp 0 -0.9
Vbp bp 0 0.3
M1 d g 0 b n1 W=10u L=1u
M3 d g 0 b n3 W=10u L=1u
M8 d g 0 b n8 W=10u L=1u
M14 d g 0 b n14 W=10u L=1u
MP1 dp gp 0 bp p1 W=10u L=1u
MP3 dp gp 0 bp p3 W=10u L=1u
MP14 dp gp 0 bp p14 W=10u L=1u
.model n1 nmos(level=1 vto=0.5 kp=100u lambda=0.05 gamma=0.4 phi=0.7 tox=10n cgso=1e-10 cgdo=1e-10 cgbo=1e-10)
.model p1 pmos(level=1 vto=-0.5 kp=40u lambda=0.05 gamma=0.4 phi=0.7 tox=10n)
.model n3 nmos(level=3 vto=0.5 kp=100u gamma=0.4 phi=0.7 tox=10n theta=0.1 eta=0.01 kappa=0.2)
.model p3 pmos(level=3 vto=-0.5 kp=40u gamma=0.4 phi=0.7 tox=10n theta=0.1)
.model n8 nmos(level=8)
.model n14 nmos(level=14)
.model p14 pmos(level=14)
)";

}  // namespace

TEST(OperatingValues, Mosfets) {
    const auto found = by_device(kMosfets + ".end\n");
    expect_values(found, "M1", {{"id", 5.936e-5}, {"vgs", 0.9}, {"vds", 1.2}, {"vbs", -0.3}, {"vth", 0.565336},
                                {"vdsat", 0.334664}, {"gm", 3.54744e-4}, {"gds", 2.8e-6}, {"gmb", 7.09488e-5},
                                {"cgs", 2.4021e-14}, {"cgd", 1e-15}, {"cgb", 1e-16}}, 5e-6);
    expect_values(found, "M3", {{"id", 5.00841e-5}, {"vth", 0.562504}, {"vdsat", 0.306815}, {"gm", 2.91953e-4},
                                {"gds", 6.89058e-7}, {"gmb", 5.61141e-5}, {"cgs", 2.3021e-14}}, 5e-6);
    expect_values(found, "M8", {{"id", 6.77501e-19}, {"vth", 2.00244}, {"vdsat", 0.0302208}, {"gm", 1.7643e-17},
                                {"gds", 1.10692e-19}, {"gmb", 1.22579e-17}}, 1e-5);
    expect_values(found, "M14", {{"id", 9.73915e-4}, {"vth", 0.249668}, {"vdsat", 0.548055}, {"gm", 2.36027e-3},
                                 {"gds", 7.01961e-5}, {"gmb", 2.43175e-4}, {"cgb", 4.10585e-15}}, 5e-6);
    // The P devices, with the signs at the terminals
    expect_values(found, "MP1", {{"id", -2.3744e-5}, {"vgs", -0.9}, {"vds", -1.2}, {"vbs", 0.3}, {"vth", -0.565336},
                                 {"vdsat", -0.334664}, {"gm", 1.41898e-4}, {"gds", 1.12e-6}, {"gmb", 2.83795e-5},
                                 {"cgs", 2.3021e-14}}, 5e-6);
    expect_values(found, "MP3", {{"id", -1.97042e-5}, {"vth", -0.565336}, {"vdsat", -0.30424}, {"gm", 1.15849e-4},
                                 {"gmb", 2.22741e-5}}, 5e-6);
    expect_values(found, "MP14", {{"id", -3.99263e-4}, {"vgs", -0.9}, {"vth", -0.249668}, {"vdsat", -0.608102},
                                  {"gm", 1.01641e-3}, {"gds", 2.72049e-5}, {"gmb", 1.04072e-4}}, 5e-6);
}

TEST(OperatingValues, BipolarTransistorsAndDiodes) {
    // The last digits differ by the physical constants of the two programs
    const auto found = by_device(R"(t
.options gmin=1e-15
Vc c 0 3
Vb b 0 0.7
Vcp cp 0 -3
Vbp bp 0 -0.7
Q1 c b 0 qn
Q2 cp bp 0 qp
D1 b 0 dd
.model qn npn(is=1f bf=100 vaf=50 ikf=10m cje=1p cjc=0.5p tf=10p tr=1n)
.model qp pnp(is=1f bf=50 vaf=50 cje=1p cjc=0.5p tf=10p)
.model dd d(is=1f cjo=1p tt=1n)
.end
)");
    expect_values(found, "Q1", {{"ic", 5.62833e-4}, {"ib", 5.67035e-6}, {"vbe", 0.7}, {"vbc", -2.3}, {"vce", 3.0},
                                {"gm", 0.0206926}, {"gpi", 2.19229e-4}, {"gmu", 1e-15}, {"go", 1.07616e-5},
                                {"cpi", 1.82355e-12}, {"cmu", 3.14718e-13}}, 2e-5);
    expect_values(found, "Q2", {{"ic", -5.93118e-4}, {"ib", -1.13407e-5}, {"vbe", -0.7}, {"vbc", 2.3}, {"vce", -3.0},
                                {"gm", 0.02292}, {"gpi", 4.38459e-4}, {"go", 1.13407e-5}, {"cpi", 1.84583e-12},
                                {"cmu", 3.14718e-13}}, 2e-5);
    expect_values(found, "D1", {{"id", 5.67035e-4}, {"vd", 0.7}, {"gd", 0.0219229}, {"cd", 2.362e-11}}, 2e-5);
}

TEST(OperatingValues, OtherFieldEffectTransistors) {
    const auto found = by_device(R"(t
Vd d 0 1.2
Vg g 0 -0.5
Vdv dv 0 3
Vgv gv 0 5
J1 d g 0 jn
Z1 d g 0 zn
MV dv gv 0 vd
.model jn njf(vto=-2 beta=1m lambda=0.01 cgs=1p cgd=1p)
.model zn nmf(vto=-2 beta=1m lambda=0.01 alpha=2 cgs=1p cgd=1p)
.model vd vdmos(vto=3 kp=10 lambda=0.01 cgs=1n cgdmax=1n cgdmin=0.1n)
.end
)");
    expect_values(found, "J1", {{"id", 2.18592e-3}, {"vgs", -0.5}, {"vds", 1.2}, {"vth", -2.0}, {"gm", 2.4288e-3},
                                {"gds", 6.288e-4}, {"cgs", 1e-12 / std::sqrt(1.5)}, {"cgd", 1e-12 / std::sqrt(2.7)}}, 5e-6);
    expect_values(found, "Z1", {{"id", 1.55778e-3}, {"vth", -2.0}, {"gm", 1.75474e-3}, {"gds", 1.41021e-4}}, 5e-6);
    expect_values(found, "MV", {{"id", 20.6}, {"vgs", 5.0}, {"vds", 3.0}, {"vth", 3.0}, {"gm", 20.6}, {"gds", 0.2},
                                {"cgs", 1e-9}, {"cgd", 9.87407e-10}}, 5e-6);
}

// The definitions, where drain and source have changed places: gm, gds and
// gmb are the derivatives of the current into the drain in VGS, VDS and VBS,
// and VTH is that at the end that acts as the source
TEST(OperatingValues, WithTheDrainBelowTheSource) {
    const std::string card = ".model n1 nmos(level=1 vto=0.5 kp=100u lambda=0.05 gamma=0.4 phi=0.7 tox=10n)\n.end\n";
    const auto at = [&](double vgs, double vds, double vbs) {
        return by_device("t\nVd d 0 " + std::to_string(vds) + "\nVg g 0 " + std::to_string(vgs) + "\nVb b 0 " +
                         std::to_string(vbs) + "\nM1 d g 0 b n1 W=10u L=1u\n" + card).at("M1");
    };
    const auto middle = at(-0.3, -1.2, -1.5);
    const auto forward = at(0.9, 1.2, -0.3);  // the same device from its other end
    EXPECT_NEAR(middle.at("id"), -forward.at("id"), 1e-12);
    EXPECT_NEAR(middle.at("vth"), forward.at("vth"), 1e-12);
    EXPECT_NEAR(middle.at("vdsat"), forward.at("vdsat"), 1e-12);
    EXPECT_NEAR(middle.at("cgd"), forward.at("cgs"), 1e-20);
    const double h = 1e-3;
    const auto slope = [&](double g, double d, double b) {
        return (at(-0.3 + g * h, -1.2 + d * h, -1.5 + b * h).at("id") -
                at(-0.3 - g * h, -1.2 - d * h, -1.5 - b * h).at("id")) / (2.0 * h);
    };
    EXPECT_NEAR(middle.at("gm"), slope(1, 0, 0), 1e-9);
    EXPECT_NEAR(middle.at("gds"), slope(0, 1, 0), 1e-9);
    EXPECT_NEAR(middle.at("gmb"), slope(0, 0, 1), 1e-9);
}

// Behind series resistances the voltages are those of the inner transistor,
// and M equal devices give the sum of their currents
TEST(OperatingValues, SeriesResistancesAndCopies) {
    const auto found = by_device(R"(t
Vd d 0 1.2
Vg g 0 0.9
M1 d g 0 0 n1 W=10u L=1u
M2 d g 0 0 n1 W=10u L=1u M=3
M3 d g 0 0 nr W=10u L=1u
.model n1 nmos(level=1 vto=0.5 kp=100u tox=10n)
.model nr nmos(level=1 vto=0.5 kp=100u tox=10n rd=1k rs=1k)
.end
)");
    const auto& one = found.at("M1");
    for (const std::string name : {"id", "gm", "cgs"}) {
        EXPECT_NEAR(found.at("M2").at(name), 3.0 * one.at(name), 3e-9 * one.at(name)) << name;
    }
    for (const std::string name : {"vgs", "vth", "vdsat"}) EXPECT_EQ(found.at("M2").at(name), one.at(name)) << name;
    const auto& inner = found.at("M3");
    EXPECT_NEAR(inner.at("vgs"), 0.9 - 1e3 * inner.at("id"), 1e-7);
    EXPECT_NEAR(inner.at("vds"), 1.2 - 2e3 * inner.at("id"), 1e-7);
    EXPECT_NEAR(inner.at("id"), 0.5e-3 * std::pow(inner.at("vgs") - 0.5, 2), 1e-10);
}

TEST(OperatingValues, OneTableForDevicesOfAKind) {
    const auto found = tables("t\nV1 a 0 0.6\nR1 a b 1k\nD1 b 0 dd\nX1 a s\nM1 a a 0 0 n1\nD2 a 0 dd\n"
                              ".subckt s p\nD1 p 0 dd\nM1 p p 0 0 n3\n.ends\n"
                              ".model dd d\n.model n1 nmos(level=1)\n.model n3 nmos(level=3)\n.end\n");
    ASSERT_EQ(found.size(), 2u);
    const auto names = [&](std::size_t k) {
        std::string all;
        for (const auto& row : found[k].rows) all += row.device + " ";
        return all;
    };
    EXPECT_EQ(names(0), "D1 D2 X1.D1 ");
    EXPECT_EQ(names(1), "M1 X1.M1 ");
    EXPECT_TRUE(tables("t\nV1 a 0 1\nR1 a 0 1k\n.end\n").empty());
}
