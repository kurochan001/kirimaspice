// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// GIDL and GISL of BSIM4, the gate-induced leakage from the drain and from
// the source to the bulk: the current of each, the terminals it flows
// between, and its derivatives.

#include "kirimaspice/devices/bsim4_core.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/ac_solver.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <string>
#include <vector>

using namespace kirimaspice;
using namespace kirimaspice::devices;

namespace {

using Parameters = std::map<std::string, Real>;

/// A device of W = 1 um and L = 0.18 um whose leakage exceeds its channel
/// current when it is off.
class LeakyMosfet {
public:
    LeakyMosfet(const Parameters& extra, int sign) : params_(params(extra, sign)), core_(params_, sign < 0) {
        const Real lt0 = params_.factor1 * std::sqrt(params_.Xdep0);
        theta0_ = bsim4_short_channel_factor(params_.dsub * params_.get_leff() / lt0).value;
    }

    /// At Vgs, Vds and Vbs; the source is not at zero, as in a circuit.
    BSIM4OperatingPoint at(const std::array<Real, 3>& v) const {
        constexpr Real source = 0.25;
        return core_.evaluate(source + v[0], source + v[1], source, source + v[2], 300.15, theta0_);
    }

private:
    static BSIM4Params params(const Parameters& extra, int sign) {
        Parameters all = {{"toxe", 3e-9}, {"vth0", sign * 0.5}, {"u0", 0.067}, {"vsat", 8e4}, {"dwj", 1e-8},
                          {"agidl", 1e-6}, {"bgidl", 5e8}, {"egidl", 0.2}};
        for (const auto& [name, value] : extra) all[name] = value;
        auto p = bsim4_params_from_model(all, "leak");
        p.w = 1e-6;
        p.l = 0.18e-6;
        p.nf = 2;
        p.m = 3;
        p.type = sign;
        p.compute_derived_params(p.tnom);
        return p;
    }

    BSIM4Params params_;
    BSIM4Core core_;
    Real theta0_ = 0.0;
};

const Parameters kOwnSource = {{"agisl", 3e-6}, {"bgisl", 3e8}, {"cgisl", 0.2}, {"egisl", -0.1}};
const Parameters kModeOne = {{"gidlmod", 1}, {"rgidl", 0.7}, {"kgidl", 0.3}, {"fgidl", 0.4}};
const Parameters kModeOneOwnSource = {{"gidlmod", 1}, {"agisl", 2e-6}, {"rgisl", 1.3}, {"kgisl", 0.2}, {"fgisl", 0.8}};

/// A device whose gate is off, with the currents of its supplies as the
/// voltages of md, ms and mb.
class Circuit {
public:
    explicit Circuit(const std::string& analysis, const std::string& drain_ac = "") {
        parsed_ = parser_.parse_string(
            "leakage\nVd d 0 1.2" + drain_ac + "\nVg g 0 -0.5\nVs s 0 0\nVb b 0 -0.3\n"
            "Hd md 0 Vd 1\nHs ms 0 Vs 1\nHb mb 0 Vb 1\nM1 d g s b n W=1u L=0.18u NF=2 M=3\n"
            ".model n nmos level=14 toxe=3n vth0=0.5 u0=0.067 vsat=8e4 dwj=10n jss=1e-40 jsd=1e-40\n"
            "+ agidl=1e-6 bgidl=5e8 egidl=0.2\n.options gmin=1e-25 reltol=1e-9 abstol=1e-18 vntol=1e-12\n" +
            analysis + "\n.end\n");
    }
    parser::NetlistParseResult& parsed() { return parsed_; }
    std::size_t index(const std::string& node) { return parsed_.circuit->get_node_id(node) - 1; }

private:
    parser::NetlistParser parser_;
    parser::NetlistParseResult parsed_;
};

}  // namespace

// ngspice-47, run 2026-12-23: @m1[igidl] and @m1[igisl], which are
// magnitudes, for both equations (GIDLMOD), with the parameters of GISL
// given and left to those of GIDL, NF = 2 and M = 3.
TEST(BSIM4Leakage, CurrentsAgreeWithNgspice) {
    struct Point {
        const char* name;
        Parameters extra;
        int sign;
        Real vgs, vds, vbs, gidl, gisl;
    };
    for (const auto& p : {
             Point{"N", {}, 1, -0.5, 1.2, -0.3, 2.0814206646694e-05, 1.5045518306276e-12},
             Point{"P", {}, -1, -0.5, 1.2, -0.3, 2.0814206646694e-05, 1.5045518306276e-12},
             Point{"reverse", {}, 1, -0.5, -1.2, -0.3, 0.0, 1.5045518306276e-12},
             Point{"GISL given", kOwnSource, 1, -0.5, 0.1, -0.6, 6.7742870249606e-10, 3.3224445031297e-06},
             Point{"GIDLMOD 1", kModeOne, 1, -0.5, 1.2, -0.3, 1.3160205194577e-05, 0.0},
             Point{"GIDLMOD 1, GISL given", kModeOneOwnSource, 1, -0.5, 0.1, -0.6, 1.6649340997206e-09,
                   2.2587510875436e-08},
             Point{"GIDLMOD 1, GIDLCLAMP", {{"gidlmod", 1}, {"kgidl", 0.1}, {"fgidl", 0.1}, {"gidlclamp", -0.05}}, 1,
                   -0.5, 0.1, 0.2, 2.2532432795599e-10, 3.9743402100338e-12},
             Point{"GIDLMOD 1, CGIDL below zero", {{"gidlmod", 1}, {"cgidl", -0.1}}, 1, -0.5, 1.2, -0.3, 0.0, 0.0}}) {
        const auto op = LeakyMosfet(p.extra, p.sign).at({p.sign * p.vgs, p.sign * p.vds, p.sign * p.vbs});
        EXPECT_NEAR(p.sign * op.gidl.current, p.gidl, 1e-9 * p.gidl) << p.name;
        EXPECT_NEAR(p.sign * op.gisl.current, p.gisl, 1e-9 * p.gisl) << p.name;
    }
}

// The gate voltage in the leakage of each end is less that of the depleted
// poly-silicon gate (NGATE), seen from that end. ngspice-47, run 2026-12-23,
// as above, for a gate 1.7 V below the drain or the source.
TEST(BSIM4Leakage, PolyGateDepletionAtEitherEnd) {
    for (auto [extra, expected] : {std::pair{Parameters{}, 6.58112609871073e-05},
                                   std::pair{kModeOne, 9.57708022647552e-05}}) {
        extra["ngate"] = 5e18;
        for (const int sign : {1, -1}) {
            const LeakyMosfet device(extra, sign);
            const auto drain = device.at({sign * 1.5, sign * 3.2, sign * -0.4});
            const auto source = device.at({sign * -1.7, sign * -3.2, sign * -3.6});
            EXPECT_NEAR(sign * drain.gidl.current, expected, 1e-7 * expected);
            EXPECT_EQ(drain.gisl.current, 0.0);
            EXPECT_NEAR(sign * source.gisl.current, expected, 1e-7 * expected);
            EXPECT_EQ(source.gidl.current, 0.0);
        }
    }
}

// The leakage current enters at the drain and leaves at the bulk; the channel
// current of the operating point does not include it.
TEST(BSIM4Leakage, FlowsFromTheDrainToTheBulk) {
    Circuit circuit(".op");
    solvers::DCSolver solver(*circuit.parsed().circuit, circuit.parsed().config);
    DenseVector solution;
    SolverStats stats;
    ASSERT_EQ(solver.solve(solution, stats), ConvergenceStatus::SUCCESS);
    const auto i = [&](const char* node) { return solution.at(circuit.index(node)); };
    constexpr Real gidl = 2.0814206646694e-05, gisl = 1.5045518306276e-12;  // as above
    EXPECT_NEAR(i("md"), -gidl, 1e-8 * gidl);
    EXPECT_NEAR(i("ms"), -gisl, 1e-3 * gisl);
    EXPECT_NEAR(i("mb"), gidl + gisl, 1e-8 * gidl);

    const auto op = LeakyMosfet({}, 1).at({-0.5, 1.2, -0.3});
    EXPECT_LT(std::abs(op.ids), 1e-12);
}

// AC takes the derivatives of the leakage in the rows of the drain and the
// bulk.
TEST(BSIM4Leakage, ConductancesInAc) {
    Circuit circuit(".ac lin 1 1 1", " AC 1");
    solvers::ACSolver solver(*circuit.parsed().circuit, circuit.parsed().config);
    const auto result = solver.solve();
    ASSERT_EQ(result.status, ConvergenceStatus::SUCCESS);
    const auto& solution = result.frequency_points.at(0).solution;
    const auto op = LeakyMosfet({}, 1).at({-0.5, 1.2, -0.3});
    ASSERT_GT(op.gidl.gds, 1e-6);
    EXPECT_NEAR(solution.at(circuit.index("md")).real(), -op.gidl.gds, 1e-6 * op.gidl.gds);
    EXPECT_NEAR(solution.at(circuit.index("mb")).real(), op.gidl.gds, 1e-6 * op.gidl.gds);
}

// Central differences of the current at two steps, extrapolated to zero.
TEST(BSIM4Leakage, ConductancesAreThoseOfTheCurrent) {
    const std::vector<std::pair<std::string, Parameters>> cards = {
        {"GIDLMOD 0", {}}, {"GIDLMOD 0, GISL given", kOwnSource},
        {"GIDLMOD 1", kModeOne}, {"GIDLMOD 1, GISL given", kModeOneOwnSource}};
    for (const auto& [name, extra] : cards) {
        for (const int sign : {1, -1}) {
            const LeakyMosfet device(extra, sign);
            for (const Real vgs : {-1.2, -0.4}) {
                for (const Real vds : {1.2, 0.2, -0.9}) {
                    for (const Real vbs : {-1.0, -0.2}) {
                        const std::array<Real, 3> v = {sign * vgs, sign * vds, sign * vbs};
                        for (const auto leakage : {&BSIM4OperatingPoint::gidl, &BSIM4OperatingPoint::gisl}) {
                            const auto got = device.at(v).*leakage;
                            const std::array slopes = {got.gm, got.gds, got.gmb};
                            const Real scale = std::max({std::abs(got.gm), std::abs(got.gds), std::abs(got.gmb), 1e-15});
                            for (std::size_t j = 0; j < 3; ++j) {
                                auto central = [&](Real h) {
                                    auto up = v, down = v;
                                    up[j] += h;
                                    down[j] -= h;
                                    return ((device.at(up).*leakage).current - (device.at(down).*leakage).current) /
                                           (up[j] - down[j]);
                                };
                                const Real expected = (4.0 * central(5e-5) - central(1e-4)) / 3.0;
                                EXPECT_NEAR(slopes[j], expected, 1e-6 * scale)
                                    << name << (sign > 0 ? " N" : " P") << " Vgs=" << vgs << " Vds=" << vds
                                    << " Vbs=" << vbs << (leakage == &BSIM4OperatingPoint::gidl ? " GIDL" : " GISL")
                                    << " in V" << "gdb"[j] << "s";
                            }
                        }
                    }
                }
            }
        }
    }
}

// The leakage rises from zero without a step, where the field begins
// (Vds - Vgs = EGIDL) and where the junction becomes reverse-biased.
TEST(BSIM4Leakage, StartsWithoutAStep) {
    const LeakyMosfet device({}, 1);
    auto gidl = [&](Real vgs, Real vds, Real vbs) { return device.at({vgs, vds, vbs}).gidl; };
    const Real typical = gidl(-0.5, 1.2, -0.3).current;
    EXPECT_EQ(gidl(0.5, 0.7 - 1e-6, -0.3).current, 0.0);
    EXPECT_LT(gidl(0.5, 0.7 + 1e-3, -0.3).current, 1e-12 * typical);
    EXPECT_EQ(gidl(-0.5, 0.3, 0.3 + 1e-6).current, 0.0);
    EXPECT_LT(gidl(-0.5, 0.3, 0.3 - 1e-3).current, 1e-6 * typical);
    EXPECT_EQ(gidl(-0.5, 0.3, 0.3).gds, 0.0);
}

// Without AGIDL, or with AGIDL and AGISL of zero, there is no leakage.
TEST(BSIM4Leakage, NoneByDefault) {
    for (const Parameters& extra : {Parameters{{"agidl", 0}}, Parameters{{"agidl", 0}, {"gidlmod", 1}}}) {
        const auto op = LeakyMosfet(extra, 1).at({-1.5, 2.0, -1.0});
        EXPECT_EQ(op.gidl.current, 0.0);
        EXPECT_EQ(op.gisl.current, 0.0);
    }
    const auto op = LeakyMosfet({{"agisl", 0}}, 1).at({-1.5, 0.5, -1.0});
    EXPECT_GT(op.gidl.current, 0.0);
    EXPECT_EQ(op.gisl.current, 0.0);
}
