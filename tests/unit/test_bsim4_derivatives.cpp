// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// gm, gds and gmb of BSIM4 (BSIM4Core::evaluate) are the derivatives of its
// drain current, and the capacitances of CAPMOD 0 to 2 those of the charges. The
// expected values are differences of the current or the charge itself,
// extrapolated to a step of zero, so that each mechanism is checked against
// its own equation and not against a second formula.

#include "kirimaspice/devices/bsim4_core.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <map>
#include <string>
#include <vector>

using namespace kirimaspice;
using namespace kirimaspice::devices;

namespace {

struct Card {
    std::string name;
    std::map<std::string, Real> parameters;
    std::function<void(BSIM4Params&)> set = {};  ///< Parameters that a card cannot give
};

/// A mechanism of the drain current per card.
const std::vector<Card>& cards() {
    static const std::vector<Card> all = {
        {"reference", {}},
        {"series resistance", {{"rdsw", 200}, {"rdswmin", 20}, {"prwg", 0.3}, {"prwb", 0.1}}},
        {"MOBMOD 1", {{"mobmod", 1}, {"ud", 1e15}}},
        {"MOBMOD 2", {{"mobmod", 2}, {"eu", 1.6}, {"ud", 1e15}, {"uc", 1e-16}}},
        {"MOBMOD 3", {{"mobmod", 3}, {"ua", 0.5}, {"uc", -0.02}, {"ud", 0.35}, {"eu", 1.4}, {"ucs", 1.3}}},
        {"MOBMOD 4", {{"mobmod", 4}, {"ud", 1e17}}},
        {"MOBMOD 5", {{"mobmod", 5}, {"ud", 1e15}}},
        {"MOBMOD 6", {{"mobmod", 6}, {"eu", 1.6}, {"ud", 1e17}, {"uc", 1e-16}}},
        {"pocket implant", {{"dvtp0", 5e-8}, {"dvtp1", 0.6}, {"dvtp4", 0.8}, {"dvtp5", 0.01}}},
        {"DITS and PVAG", {{"pdits", 0.1}, {"pditsd", 1.2}, {"pditsl", 1e6}, {"fprout", 100}, {"pvag", 1.5}}},
        {"A1 above zero", {{"a1", 0.1}, {"a2", 0.8}, {"rdsw", 150}}},
        {"A1 below zero", {{"a1", -0.1}, {"a2", 0.8}, {"rdsw", 150}}},
        {"bulk charge", {{"keta", -0.06}, {"ags", 0.4}, {"b0", 1e-7}, {"b1", 1e-7}, {"k3", 10}, {"k3b", 1}}},
        {"swing and DIBL", {{"cdscb", 1e-4}, {"cdscd", 2e-4}, {"etab", -0.1}, {"pdiblc1", 0.4}, {"pdiblcb", -0.2}}},
        {"substrate current", {{"pscbe1", 4.2e8}, {"pscbe2", 1e-5}, {"pclm", 0.8}}},
        {"impact ionization", {{"alpha0", 1e-7}, {"alpha1", 1}, {"beta0", 6}}},
        {"width by the bias", {{"dwg", 5e-8}, {"dwb", 1e-7}, {"rdsw", 200}, {"pvag", 1}}},
        {"smallest width", {{"dwg", 5.7e-7}, {"dwb", 1e-7}}},
        {"velocity overshoot", {{"lambda", 3e-10}, {"pvag", 1}, {"rdsw", 200}}},
        {"velocity limit", {{"vtl", 6e4}, {"xn", 4}, {"lc", 1e-8}, {"dwg", 2e-8}}},
        {"narrow width", {{"dvt0w", 1.5}, {"dvt1w", 5e6}, {"dvt2w", 0.1}, {"lpeb", 1e-8}, {"minv", 0.3}}},
        {"KT2", {{"kt2", 0.03}, {"rdsw", 100}}},
        {"poly-gate depletion", {{"ngate", 5e18}}},
        {"intrinsic input resistance", {{"rgatemod", 2}, {"xrcrg1", 12}, {"xrcrg2", 1}, {"rdsw", 200}}},
        {"VBSC", {}, [](BSIM4Params& p) { p.vbsc = -2.0; }},
    };
    return all;
}

/// A device of one card, W = 1 um and L = 0.09 um, at 85 °C.
class Device {
public:
    Device(const Card& card, int sign) : params_(params(card, sign)), core_(params_, sign < 0) {
        const Real lt0 = params_.factor1 * std::sqrt(params_.Xdep0);
        theta0_ = bsim4_short_channel_factor(params_.dsub * params_.get_leff() / lt0).value;
    }

    /// At Vgs, Vds and Vbs; the source is not at zero, as in a circuit.
    BSIM4OperatingPoint at(const std::array<Real, 3>& v) const {
        return core_.evaluate(kSource + v[0], kSource + v[1], kSource, kSource + v[2], kTemperature, theta0_);
    }

    BSIM4Terminals charges(const std::array<Real, 3>& v, BSIM4ChargeJacobian* jacobian = nullptr) const {
        return core_.intrinsic_charges({kSource + v[0], kSource + v[1], kSource, kSource + v[2]}, kTemperature,
                                       theta0_, jacobian);
    }

private:
    static constexpr Real kSource = 0.25;
    static constexpr Real kTemperature = 358.15;

    static BSIM4Params params(const Card& card, int sign) {
        std::map<std::string, Real> all = {{"toxe", 3e-9}, {"vth0", sign * 0.5}, {"u0", 0.067}, {"vsat", 8e4}};
        all.insert(card.parameters.begin(), card.parameters.end());
        auto p = bsim4_params_from_model(all, "ch");
        p.w = 1e-6;
        p.l = 0.09e-6;
        p.type = sign;
        if (card.set) card.set(p);
        p.compute_derived_params();
        return p;
    }

    BSIM4Params params_;
    BSIM4Core core_;
    Real theta0_ = 0.0;
};

/// The derivatives of a function of the three voltages: central differences
/// at two steps, extrapolated to zero.
template <typename F>
std::array<Real, 3> differences(const std::array<Real, 3>& v, F f) {
    std::array<Real, 3> result{};
    for (std::size_t i = 0; i < 3; ++i) {
        auto central = [&](Real h) {
            auto up = v, down = v;
            up[i] += h;
            down[i] -= h;
            return (f(up) - f(down)) / (up[i] - down[i]);
        };
        constexpr Real h = 3e-4;
        result[i] = (4.0 * central(0.5 * h) - central(h)) / 3.0;
    }
    return result;
}

void expect_derivatives(const std::array<Real, 3>& got, const std::array<Real, 3>& expected) {
    const auto largest = std::ranges::max(expected, {}, [](Real x) { return std::abs(x); });
    for (std::size_t i = 0; i < 3; ++i) {
        EXPECT_NEAR(got[i], expected[i], 1e-7 * std::abs(largest)) << "in V" << "gdb"[i] << "s";
    }
}

}  // namespace

// The impact-ionization current from the drain or, below Vds = 0, from the
// source to the bulk
TEST(BSIM4Derivatives, ConductancesOfTheImpactIonization) {
    const Card card = {"", {{"alpha0", 1e-7}, {"alpha1", 1}, {"beta0", 6}}};
    for (const int sign : {1, -1}) {
        const Device device(card, sign);
        for (const std::array<Real, 3>& v : {std::array<Real, 3>{0.8, 2.0, -0.3}, {1.4, 1.1, 0.0}, {0.9, -1.6, -1.7}}) {
            SCOPED_TRACE((sign > 0 ? "N Vds=" : "P Vds=") + std::to_string(v[1]));
            const std::array<Real, 3> at = {sign * v[0], sign * v[1], sign * v[2]};
            const auto end = [&](const BSIM4OperatingPoint& op) { return v[1] > 0 ? op.drain_impact : op.source_impact; };
            const auto other = [&](const BSIM4OperatingPoint& op) { return v[1] > 0 ? op.source_impact : op.drain_impact; };
            const auto op = device.at(at);
            EXPECT_GT(sign * end(op).current, 1e-8);
            EXPECT_EQ(other(op).current, 0.0);
            expect_derivatives({end(op).gm, end(op).gds, end(op).gmb},
                               differences(at, [&](const auto& x) { return end(device.at(x)).current; }));
        }
    }
}

// From weak to strong inversion, in the linear and the saturation region, on
// both sides of the drain/source interchange.
TEST(BSIM4Derivatives, ConductancesAreThoseOfTheCurrent) {
    for (const Card& card : cards()) {
        for (const int sign : {1, -1}) {
            const Device device(card, sign);
            for (const Real vgs : {-0.6, 0.2, 0.45, 0.7, 1.3}) {
                for (const Real vds : {0.04, 0.35, 1.2, -0.04, -0.8}) {
                    for (const Real vbs : {0.15, -0.1, -1.1}) {
                        SCOPED_TRACE(card.name + (sign > 0 ? " N" : " P") + " Vgs=" + std::to_string(vgs) +
                                     " Vds=" + std::to_string(vds) + " Vbs=" + std::to_string(vbs));
                        const std::array<Real, 3> v = {sign * vgs, sign * vds, sign * vbs};
                        const auto op = device.at(v);
                        ASSERT_NE(op.ids, 0.0);
                        expect_derivatives({op.gm, op.gds, op.gmb},
                                           differences(v, [&](const auto& x) { return device.at(x).ids; }));
                        expect_derivatives(op.d_input_conductance, differences(v, [&](const auto& x) {
                            return device.at(x).input_conductance;
                        }));
                    }
                }
            }
        }
    }
}

// At Vds = 0 no gate or bulk voltage makes a current flow, and gds is the
// limit of Id / Vds from either side.
TEST(BSIM4Derivatives, ConductancesAtZeroDrainVoltage) {
    for (const int sign : {1, -1}) {
        const Device device(cards()[1], sign);
        for (const Real vgs : {0.2, 0.7, 1.3}) {
            const auto op = device.at({sign * vgs, 0.0, 0.0});
            EXPECT_EQ(op.ids, 0.0);
            EXPECT_EQ(op.gm, 0.0);
            EXPECT_EQ(op.gmb, 0.0);
            EXPECT_GT(op.gds, 0.0);
            for (const Real h : {1e-5, -1e-5}) {
                auto ratio = [&](Real vds) { return device.at({sign * vgs, vds, 0.0}).ids / vds; };
                EXPECT_NEAR(op.gds, 2.0 * ratio(h) - ratio(2.0 * h), 1e-5 * op.gds) << sign << " " << vgs;
            }
        }
    }
}

// Accumulation, depletion, the linear and the saturation region of CAPMOD 0.
TEST(BSIM4Derivatives, PiecewiseCapacitancesAreThoseOfTheCharges) {
    const Card card = {"CAPMOD 0", {{"capmod", 0}, {"xpart", 0}, {"keta", -0.06}, {"b0", 1e-7}}};
    for (const int sign : {1, -1}) {
        const Device device(card, sign);
        for (const Real vgs : {-1.6, -0.3, 1.0, 1.6}) {
            for (const Real vds : {0.1, 1.2, -0.07, -0.9}) {
                for (const Real vbs : {0.15, -0.1, -1.1}) {
                    SCOPED_TRACE((sign > 0 ? "N Vgs=" : "P Vgs=") + std::to_string(vgs) +
                                 " Vds=" + std::to_string(vds) + " Vbs=" + std::to_string(vbs));
                    const std::array<Real, 3> v = {sign * vgs, sign * vds, sign * vbs};
                    BSIM4ChargeJacobian jacobian;
                    device.charges(v, &jacobian);
                    for (std::size_t i = 0; i < 4; ++i) {
                        const auto expected = differences(v, [&](const auto& x) { return device.charges(x)[i]; });
                        const std::array<Real, 3> got = {jacobian[i][0], jacobian[i][1], jacobian[i][3]};
                        for (std::size_t j = 0; j < 3; ++j) {
                            EXPECT_NEAR(got[j], expected[j], 1e-7 * jacobian[0][0]) << "Q" << "gdsb"[i] << " in V"
                                                                                   << "gdb"[j] << "s";
                        }
                    }
                }
            }
        }
    }
}

/// The charge models CAPMOD 1 and 2, with a mechanism of the charges per card.
const std::vector<Card>& charge_cards() {
    static const std::vector<Card> all = {
        {"CAPMOD 1", {{"capmod", 1}, {"xpart", 0}}},
        {"CAPMOD 1, CVCHARGEMOD 1", {{"capmod", 1}, {"xpart", 1}, {"cvchargemod", 1}, {"minvcv", 0.3}}},
        {"CAPMOD 2", {{"capmod", 2}, {"xpart", 1}}},
        {"CAPMOD 2, CVCHARGEMOD 1", {{"capmod", 2}, {"xpart", 0}, {"cvchargemod", 1}}},
        {"CAPMOD 2, bulk charge", {{"capmod", 2}, {"xpart", 0.5}, {"keta", -0.06}, {"b0", 1e-7}, {"cdscb", 1e-4}}},
        {"CAPMOD 2, no body effect", {{"capmod", 2}, {"xpart", 0}, {"k1", 0}, {"k2", 0}}},
        {"CAPMOD 2, poly-gate depletion", {{"capmod", 2}, {"xpart", 0}, {"ngate", 5e18}}},
    };
    return all;
}

/// All charge models: those above and the piecewise one, CAPMOD 0.
std::vector<Card> all_charge_cards() {
    auto all = charge_cards();
    all.push_back({"CAPMOD 0", {{"capmod", 0}, {"xpart", 0}, {"keta", -0.06}, {"b0", 1e-7}}});
    all.push_back({"CAPMOD 0, XPART 1", {{"capmod", 0}, {"xpart", 1}}});
    return all;
}

// Accumulation, depletion and inversion of the single-equation charge models,
// on both sides of the drain/source interchange.
TEST(BSIM4Derivatives, SingleEquationCapacitancesAreThoseOfTheCharges) {
    for (const Card& card : charge_cards()) {
        for (const int sign : {1, -1}) {
            const Device device(card, sign);
            for (const Real vgs : {-1.3, -0.35, -0.03, 0.4, 0.6, 1.4}) {
                for (const Real vds : {0.05, 0.3, 1.2, -0.05, -0.8}) {
                    for (const Real vbs : {0.15, -0.1, -1.1}) {
                        SCOPED_TRACE(card.name + (sign > 0 ? " N" : " P") + " Vgs=" + std::to_string(vgs) +
                                     " Vds=" + std::to_string(vds) + " Vbs=" + std::to_string(vbs));
                        const std::array<Real, 3> v = {sign * vgs, sign * vds, sign * vbs};
                        BSIM4ChargeJacobian jacobian;
                        device.charges(v, &jacobian);
                        for (std::size_t i = 0; i < 4; ++i) {
                            const auto expected = differences(v, [&](const auto& x) { return device.charges(x)[i]; });
                            const std::array<Real, 3> got = {jacobian[i][0], jacobian[i][1], jacobian[i][3]};
                            for (std::size_t j = 0; j < 3; ++j) {
                                EXPECT_NEAR(got[j], expected[j], 1e-9 * jacobian[0][0])
                                    << "Q" << "gdsb"[i] << " in V" << "gdb"[j] << "s";
                            }
                        }
                    }
                }
            }
        }
    }
}

// The device is symmetric: with drain and source interchanged, the rows and
// the columns of the capacitances are too. This checks the source column.
TEST(BSIM4Derivatives, CapacitancesFollowTheDrainSourceInterchange) {
    constexpr std::array<std::size_t, 4> other = {0, 2, 1, 3};
    for (const Card& card : all_charge_cards()) {
        for (const int sign : {1, -1}) {
            const Device device(card, sign);
            for (const Real vgs : {-0.35, 0.4, 1.4}) {
                for (const Real vds : {1e-8, 1e-4, 0.3, 1.2}) {
                    SCOPED_TRACE(card.name + (sign > 0 ? " N" : " P") + " Vgs=" + std::to_string(vgs) +
                                 " Vds=" + std::to_string(vds));
                    BSIM4ChargeJacobian forward, reverse;
                    device.charges({sign * vgs, sign * vds, sign * -0.2}, &forward);
                    device.charges({sign * (vgs - vds), sign * -vds, sign * (-0.2 - vds)}, &reverse);
                    for (std::size_t i = 0; i < 4; ++i) {
                        for (std::size_t j = 0; j < 4; ++j) {
                            EXPECT_NEAR(reverse[other[i]][other[j]], forward[i][j], 1e-11 * forward[0][0])
                                << "Q" << "gdsb"[i] << " in V" << "gdsb"[j];
                        }
                    }
                }
            }
        }
    }
}

// At Vds = 0 the two orientations meet, with slopes of their own. The
// capacitances there are those of the forward side.
TEST(BSIM4Derivatives, CapacitancesAtZeroDrainVoltage) {
    for (const Card& card : all_charge_cards()) {
        for (const int sign : {1, -1}) {
            const Device device(card, sign);
            for (const Real vgs : {-0.35, 0.4, 1.4}) {
                SCOPED_TRACE(card.name + (sign > 0 ? " N" : " P") + " Vgs=" + std::to_string(vgs));
                BSIM4ChargeJacobian at_zero, forward;
                device.charges({sign * vgs, 0.0, sign * -0.2}, &at_zero);
                device.charges({sign * vgs, sign * 1e-9, sign * -0.2}, &forward);
                for (std::size_t i = 0; i < 4; ++i) {
                    for (std::size_t j = 0; j < 4; ++j) {
                        EXPECT_NEAR(at_zero[i][j], forward[i][j], 1e-7 * at_zero[0][0])
                            << "Q" << "gdsb"[i] << " in V" << "gdsb"[j];
                    }
                }
            }
        }
    }
}

// KETAC is KETA for the charges and leaves the current as it is. Without
// KETAC, KETA counts for both.
TEST(BSIM4Derivatives, KetacIsKetaOfTheCharges) {
    for (const Real capmod : {0.0, 1.0, 2.0}) {
        const Device split({"", {{"capmod", capmod}, {"keta", -0.05}, {"ketac", -0.2}}}, 1);
        const Device charge({"", {{"capmod", capmod}, {"keta", -0.2}}}, 1);
        const Device current({"", {{"capmod", capmod}, {"keta", -0.05}}}, 1);
        const std::array<Real, 3> v = {1.0, 0.2, -0.9};
        for (std::size_t i = 0; i < 4; ++i) EXPECT_EQ(split.charges(v)[i], charge.charges(v)[i]);
        EXPECT_GT(std::abs(split.charges(v)[0] - current.charges(v)[0]), 1e-4 * std::abs(charge.charges(v)[0]));
        EXPECT_EQ(split.at(v).ids, current.at(v).ids);
        EXPECT_NE(split.at(v).ids, charge.at(v).ids);
    }
}
