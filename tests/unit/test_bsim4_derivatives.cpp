// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// gm, gds and gmb of BSIM4 (BSIM4Core::evaluate) are the derivatives of its
// drain current, and the capacitances of CAPMOD 0 those of its charges. The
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
        {"MOBMOD 5", {{"mobmod", 5}, {"ud", 1e15}}},
        {"pocket implant", {{"dvtp0", 5e-8}, {"dvtp1", 0.6}, {"dvtp4", 0.8}, {"dvtp5", 0.01}}},
        {"DITS and PVAG", {{"pdits", 0.1}, {"pditsd", 1.2}, {"pditsl", 1e6}, {"fprout", 100}, {"pvag", 1.5}}},
        {"A1 above zero", {{"a1", 0.1}, {"a2", 0.8}, {"rdsw", 150}}},
        {"A1 below zero", {{"a1", -0.1}, {"a2", 0.8}, {"rdsw", 150}}},
        {"bulk charge", {{"keta", -0.06}, {"ags", 0.4}, {"b0", 1e-7}, {"b1", 1e-7}, {"k3", 10}, {"k3b", 1}}},
        {"swing and DIBL", {{"cdscb", 1e-4}, {"cdscd", 2e-4}, {"etab", -0.1}, {"pdiblc1", 0.4}, {"pdiblcb", -0.2}}},
        {"substrate current", {{"pscbe1", 4.2e8}, {"pscbe2", 1e-5}, {"pclm", 0.8}}},
        {"narrow width", {{"dvt0w", 1.5}, {"dvt1w", 5e6}, {"dvt2w", 0.1}, {"lpeb", 1e-8}, {"minv", 0.3}}},
        {"KT2", {{"kt2", 0.03}, {"rdsw", 100}}},
        {"intrinsic input resistance", {{"rgatemod", 2}, {"xrcrg1", 12}, {"xrcrg2", 1}, {"rdsw", 200}}},
        {"VBSC", {}, [](BSIM4Params& p) { p.vbsc = -2.0; }},
        {"GIDL and GISL", {}, [](BSIM4Params& p) {
             p.agidl = p.agisl = 1e-2;
             p.bgidl = p.bgisl = 0.1;
             p.cgidl = p.cgisl = -0.1;
         }},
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
        p.compute_derived_params(p.tnom);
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

// The leakage current of the source end flows for Vgs < 0 only and starts
// with a step. The conductances at Vgs = 0 are those of the current there,
// which has no leakage: no difference is taken across the step.
TEST(BSIM4Derivatives, NoConductanceFromAStepOfTheLeakage) {
    const Card leakage = {"GISL", {}, [](BSIM4Params& p) {
        p.agisl = 1e-9;
        p.bgisl = 1.0;
        p.cgisl = -0.1;
    }};
    for (const int sign : {1, -1}) {
        const Device with(leakage, sign), without(cards().front(), sign);
        const auto op = with.at({0.0, sign * 0.05, sign * -0.5});
        const auto channel = without.at({0.0, sign * 0.05, sign * -0.5});
        ASSERT_GT(std::abs(with.at({sign * -1e-6, sign * 0.05, sign * -0.5}).ids), 2.0 * std::abs(op.ids));
        EXPECT_EQ(op.ids, channel.ids);
        EXPECT_EQ(op.gm, channel.gm);
        EXPECT_EQ(op.gds, channel.gds);
        EXPECT_EQ(op.gmb, channel.gmb);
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
