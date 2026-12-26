// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception AND ECL-2.0

// Parts of this file are based on the BSIM4 4.8.3 model code (b4ld.c, b4temp.c, b4set.c),
// as distributed by UC Berkeley and in ngspice. That code carries this notice:
//
//   Copyright (c) 2025 University of California
//   Project Directors: Prof. Sayeef Salahuddin and Prof. Chenming Hu
//   Developers list: https://www.bsim.berkeley.edu/models/bsim4/auth_bsim4/
//
//   Licensed under Educational Community License, Version 2.0 (the "License"); you may
//   not use this file except in compliance with the License. You may obtain a copy of the
//   license at http://opensource.org/licenses/ECL-2.0
//   Unless required by applicable law or agreed to in writing, software distributed under
//   the License is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY
//   KIND, either express or implied. See the License for the specific language governing
//   permissions and limitations under the License.
//
// Modified for this project: rewritten in C++ with a different structure.

// mosfet_bsim4_params.cpp
// BSIM4 parameter initialization and derived parameter calculation

#include "kirimaspice/devices/mosfet_bsim4_params.hpp"
#include "kirimaspice/devices/bsim_equations.hpp"
#include "kirimaspice/core/constants.hpp"
#include "kirimaspice/core/device_utils.hpp"
#include "kirimaspice/util/units.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <set>
#include <stdexcept>
#include <string_view>
#include <tuple>
#include <fmt/format.h>
#include <spdlog/spdlog.h>

namespace kirimaspice::devices {

static constexpr Real qElectron = kBsim4Charge;
static constexpr Real epsSi = kBsim4EpsSi;
static constexpr Real eps0 = kBsim4Eps0;

namespace {

// Exponential continuation used by the BSIM4 trap model in both its
// temperature scaling and its voltage law. Return the value and derivative.
std::pair<Real, Real> trap_exponential(Real x) {
    constexpr Real limit = 34.0;
    if (x > limit) return {std::exp(limit) * (1.0 + (x - limit)), std::exp(limit)};
    if (x < -limit) return {std::exp(-limit), 0.0};
    const Real value = std::exp(x);
    return {value, value};
}

enum class DiffusionEnd { isolated, shared, merged };

struct EndLayout {
    DiffusionEnd type;
    int count;
};

// BSIM4 table 12.1. Each interior diffusion is shared by two fingers.
EndLayout diffusion_end(const BSIM4Params& p, bool source) {
    using enum DiffusionEnd;
    static constexpr DiffusionEnd ends[][2] = {
        {isolated, isolated}, {isolated, shared}, {shared, isolated}, {shared, shared},
        {isolated, merged}, {shared, merged}, {merged, isolated}, {merged, shared},
        {merged, merged}, {isolated, shared}, {shared, isolated}
    };
    const int mode = p.geomod >= 0 && p.geomod <= 10 ? p.geomod : 0;
    const DiffusionEnd end = ends[mode][source ? 0 : 1];
    if (mode >= 9) return {end, end == isolated ? 1 : 0};
    const Real fingers = std::max(p.nf, 1.0);
    const int source_ends = std::fmod(fingers, 2.0) == 0.0 ? (p.min == 0 ? 2 : 0) : 1;
    return {end, source ? source_ends : 2 - source_ends};
}

}  // namespace

BSIM4Dimensions BSIM4Params::effective_dimensions() const {
    const Real length = l + xl;
    const Real width = w / std::max(nf, 1.0) + xw;
    // BSIM4 section 1.3. Each C-V coefficient defaults independently to
    // the corresponding I-V coefficient, including the cross term.
    auto reductions = [&](Real length_exponent, Real width_exponent, Real by_length,
                          Real by_width, Real by_both, Real cv_by_length,
                          Real cv_by_width, Real cv_by_both) {
        const Real lp = std::pow(length, length_exponent);
        const Real wp = std::pow(width, width_exponent);
        auto sum = [&](Real a, Real b, Real c) {
            return a / lp + b / wp + c / (lp * wp);
        };
        return std::pair{sum(by_length, by_width, by_both),
                         sum(std::isnan(cv_by_length) ? by_length : cv_by_length,
                             std::isnan(cv_by_width) ? by_width : cv_by_width,
                             std::isnan(cv_by_both) ? by_both : cv_by_both)};
    };
    const auto [dl, dl_cv] = reductions(lln, lwn, ll, lw, lwl, llc, lwc, lwlc);
    const auto [dw, dw_cv] = reductions(wln, wwn, wl, ww, wwl, wlc, wwc, wwlc);
    const Real base_dlc = std::isnan(dlc) ? lint : dlc;
    const Real base_dwc = cv_width_reduction();
    const Real base_dwj = std::isnan(dwj) ? base_dwc : dwj;
    return {length - 2.0 * (lint + dl), width - 2.0 * (wint + dw),
            length - 2.0 * (base_dlc + dl_cv), width - 2.0 * (base_dwc + dw_cv),
            width - 2.0 * (base_dwj + dw_cv)};
}

Real BSIM4Params::asymmetric_pocket_amplitude() const {
    if (dvtp4 == 0.0) return 0.0;
    if (dvtp2 == 0.0) return dvtp5;
    // Combine the coefficient and inverse length power before exponentiating:
    // the voltage can be representable even when Leff^-DVTP3 alone is not.
    const Real log_magnitude = std::log(std::abs(dvtp2)) - dvtp3 * std::log(get_leff());
    return dvtp5 + std::copysign(std::exp(log_magnitude), dvtp2);
}

Real BSIM4Params::gate_electrode_resistance() const {
    // BSIM4 9.10 and 12.1 use the diffusion width of one finger and the
    // physical gate length, before the I–V or C–V length corrections.
    if (rgatemod != 1 && !has_intrinsic_gate_resistance()) return 0.0;
    if (has_intrinsic_gate_resistance() && xrcrg1 <= 0.0) {
        spdlog::warn("BSIM4 XRCRG1 is nonpositive for the intrinsic gate input resistance");
    }
    const Real length = l + xl - xgl;
    if (!(length > 0.0)) throw std::domain_error("BSIM4 gate electrode requires XGL < L + XL");
    if (!(ngcon >= 1.0)) throw std::domain_error("BSIM4 gate electrode requires NGCON >= 1");
    Real contacts = ngcon;
    if (contacts != 1.0 && contacts != 2.0) {
        spdlog::warn("BSIM4 NGCON must be 1 or 2; using 1 for the gate electrode");
        contacts = 1.0;
    }
    const Real path = xgw + junction_width() / (3.0 * contacts);
    if (rshg < 0.0 || path < 0.0) {
        throw std::domain_error("BSIM4 gate electrode requires nonnegative sheet resistance and contact path");
    }
    const Real fingers = std::max(nf, 1.0);
    return rshg * path / (contacts * length * fingers * parallel_copies() * channel_current_factor());
}

// BSIM4 manual, section 9.3; b4temp.c
std::optional<BSIM4Params::BodyConductances> BSIM4Params::body_conductances() const {
    if (rbodymod == 0) return std::nullopt;
    constexpr Real least = 1e-3;  // [ohm]
    constexpr Real none = std::numeric_limits<Real>::infinity();
    Real source = rbps, drain = rbpd, bulk = rbpb, source_to_bulk = rbsb, drain_to_bulk = rbdb;
    if (rbodymod == 2) {
        const auto size = effective_dimensions();
        const Real length = std::log(size.length * 1e6), width = std::log(size.width * 1e6), fingers = std::log(nf);
        auto scale = [&](Real by_length, Real by_width, Real by_fingers) {
            return std::exp(by_length * length + by_width * width + by_fingers * fingers);
        };
        auto parallel = [](Real x, Real y) { return x * y / (x + y); };
        bulk = parallel(rbpbx0 * scale(rbpbxl, rbpbxw, rbpbxnf), rbpby0 * scale(rbpbyl, rbpbyw, rbpbynf));

        // One, three or five resistances, by the values that the card gives
        auto given = [](Real value) { return !std::isnan(value); };
        const bool three = given(rbps0) && given(rbpd0);
        const bool five = three && (given(rbsbx0) || given(rbsby0)) && (given(rbdbx0) || given(rbdby0));
        source = three ? rbps0 * scale(rbpsl, rbpsw, rbpsnf) : 0.0;
        drain = three ? rbpd0 * scale(rbpdl, rbpdw, rbpdnf) : 0.0;
        auto side = [&](Real x0, Real y0) {
            constexpr Real standard = 100.0;  // of the contacts that the card leaves out [ohm]
            return parallel((given(x0) ? x0 : standard) * scale(rbsdbxl, rbsdbxw, rbsdbxnf),
                            (given(y0) ? y0 : standard) * scale(rbsdbyl, rbsdbyw, rbsdbynf));
        };
        source_to_bulk = five ? side(rbsbx0, rbsby0) : none;
        drain_to_bulk = five ? side(rbdbx0, rbdby0) : none;
    }
    const Real copies = parallel_copies() * channel_current_factor();
    auto conductance = [&](Real resistance) {
        return copies * (resistance < least ? 1.0 / least : gbmin + 1.0 / resistance);
    };
    return BodyConductances{conductance(source), conductance(drain), conductance(bulk),
                            conductance(source_to_bulk), conductance(drain_to_bulk)};
}

Real BSIM4Params::diffusion_resistance(bool source) const {
    // An explicit square count overrides the contact layout on its side only.
    const Real squares = source ? nrs : nrd;
    const Real parallel = m * mult_i;
    if (!(rsh > 0.0 && parallel > 0.0)) return 0.0;
    const Real sheet = rsh / parallel;
    if (!std::isnan(squares)) return std::max(0.0, squares) * sheet;
    if (rgeomod < 1 || rgeomod > 8) return 0.0;

    const Real width = junction_width();
    const Real shared_length = dmcg - dmcgt;
    const Real fingers = std::max(nf, 1.0);
    if (!(width > 0.0)) return 0.0;
    // Layouts 9 and 10 have a wide contact for every finger edge.
    if (geomod == 9 || geomod == 10) return sheet * std::max(0.0, shared_length) / (width * fingers);

    const auto [end, count] = diffusion_end(*this, source);
    const Real interior = fingers - count;
    if (interior > 0.0 && shared_length <= 0.0) return 0.0;
    Real conductance = interior > 0.0 ? interior * width / shared_length : 0.0;
    if (count > 0) {
        // BSIM4 12.2.2 and table 12.2. Wide contacts carry current across
        // the finger width. A point contact collects it along the diffusion.
        const bool wide = source ? (rgeomod == 1 || rgeomod == 2 || rgeomod == 5)
                                 : (rgeomod == 1 || rgeomod == 3 || rgeomod == 7);
        const bool point = source ? (rgeomod == 3 || rgeomod == 4 || rgeomod == 6)
                                  : (rgeomod == 2 || rgeomod == 4 || rgeomod == 8);
        if (end == DiffusionEnd::merged || wide) {
            const Real length = end == DiffusionEnd::merged ? dmdg - dmcgt : shared_length;
            if (length <= 0.0) return 0.0;
            conductance += count * width / length;
        } else if (point) {
            const Real span = end == DiffusionEnd::shared ? 2.0 * shared_length
                : shared_length + (std::isnan(dmci) ? dmcg : dmci);
            conductance += count * 3.0 * std::max(0.0, span) / width;
        } else {
            spdlog::warn("BSIM4 RGEOMOD={} specifies a merged contact on a non-merged {} end; omitting the end path",
                         rgeomod, source ? "source" : "drain");
        }
    }
    return conductance > 0.0 ? sheet / conductance : 0.0;
}

BSIM4JunctionGeometry BSIM4Params::junction_geometry(bool source) const {
    using enum DiffusionEnd;
    const auto [end, end_count] = diffusion_end(*this, source);
    const Real fingers = std::max(nf, 1.0);
    const Real finger_width = junction_width();
    const Real gate_edge = fingers * finger_width;
    const Real shared_length = dmcg - dmcgt;
    Real length = fingers * shared_length;
    if (end == isolated) length += end_count * (std::isnan(dmci) ? dmcg : dmci);
    if (end == merged) length += end_count * (dmdg - dmcg);

    const Real area = source ? as : ad;
    const Real perimeter = source ? ps : pd;
    const Real isolation = std::isnan(perimeter)
        ? 2.0 * length + (end == isolated ? end_count * finger_width : 0.0)
        : perimeter - (permod ? gate_edge : 0.0);
    return {std::max(0.0, std::isnan(area) ? finger_width * length : area),
            std::max(0.0, isolation), gate_edge};
}

BSIM4JunctionDiode BSIM4Params::junction_diode(bool source, Real temperature) const {
    const auto geometry = junction_geometry(source);
    const Real emission = std::max(0.1, source ? njs : njd);
    const Real vt = bsim4_thermal_voltage(temperature);
    const Real nvt = emission * vt;
    BSIM4JunctionDiode diode{};
    // BSIM4 sections 11.1.3 and 13.5. The three densities and emission
    // coefficients scale separately and use the thermal voltage at TNOM
    // in the voltage-dependent current.
    const Real vt_nominal = bsim4_thermal_voltage(tnom);
    const Real temperature_ratio = (temperature - tnom) / tnom;
    auto add_trap = [&](Real size, Real density, Real emission_factor, Real voltage_scale,
                        Real density_exponent, Real emission_coefficient) {
        if (size == 0.0 || density == 0.0) return;
        const Real emission_voltage = emission_factor * (1.0 + emission_coefficient * temperature_ratio) * vt_nominal;
        if (voltage_scale < 0.0 || emission_factor == 0.0) {
            throw std::domain_error("BSIM4 junction tunneling requires a nonnegative voltage scale and a "
                                    "nonzero nominal emission coefficient");
        }
        const Real exponent = band_gap(tnom) / vt * temperature_ratio * density_exponent;
        diode.traps[diode.trap_count++] = {size * density * trap_exponential(exponent).first,
                                           emission_voltage, voltage_scale};
    };
    add_trap(geometry.area, source ? jtss : jtsd, source ? njts : njtsd, source ? vtss : vtsd,
             source ? xtss : xtsd, source ? tnjts : tnjtsd);
    add_trap(geometry.isolation_edge, source ? jtssws : jtsswd, source ? njtssw : njtsswd,
             source ? vtssws : vtsswd, source ? xtssws : xtsswd, source ? tnjtssw : tnjtsswd);
    const Real finger_width = geometry.gate_edge / std::max(nf, 1.0);
    const Real width_factor = jtweff > 0.0 && finger_width > 0.0 ? 1.0 + std::sqrt(jtweff / finger_width) : 1.0;
    add_trap(geometry.gate_edge * width_factor, source ? jtsswgs : jtsswgd, source ? njtsswg : njtsswgd,
             source ? vtsswgs : vtsswgd, source ? xtsswgs : xtsswgd, source ? tnjtsswg : tnjtsswgd);
    const Real nominal = geometry.area * std::max(0.0, source ? jss : jsd)
                       + geometry.isolation_edge * std::max(0.0, source ? jsws : jswd)
                       + geometry.gate_edge * std::max(0.0, source ? jswgs : jswgd);
    if (nominal <= 0.0) return diode;

    const Real energy = band_gap(tnom) / bsim4_thermal_voltage(tnom)
                      - band_gap(temperature) / vt;
    const Real exponent = source ? xtis : xtid;
    const Real saturation = nominal * std::exp((energy + exponent * std::log(temperature / tnom)) / emission);
    if (saturation == 0.0) return diode;
    diode.saturation_current = saturation;
    diode.thermal_voltage = nvt;
    if (diomod == 0 || diomod == 2) {
        const Real factor = source ? xjbvs : xjbvd;
        // BSIM4 4.8.3 Appendix A, note 8: mode 0 permits zero to disable
        // breakdown, while mode 2 resets a nonpositive factor to one.
        diode.breakdown_factor = factor < 0.0 || (diomod == 2 && factor == 0.0) ? 1.0 : factor;
        const Real bv = source ? bvs : bvd;
        diode.breakdown_voltage = bv > 0.0 ? bv : 10.0;
        diode.zero_bias_breakdown_current =
            saturation * diode.breakdown_factor * std::exp(-diode.breakdown_voltage / nvt);
    }
    if (diomod == 0) return diode;

    const Real forward_limit = source ? ijthsfwd : ijthdfwd;
    diode.forward_current = forward_limit > 0.0 ? forward_limit : (diomod == 2 ? 0.1 : 0.0);
    const Real ratio = diode.forward_current / saturation;
    const Real delta = diode.zero_bias_breakdown_current / saturation;
    // u = exp(Vf / nVt) - 1 solves u² + (1 + delta - ratio) u - ratio = 0.
    // Evaluate the small positive root without subtracting nearly equal terms.
    Real u = ratio;
    if (delta > 0.0 && ratio > 0.0 && std::isfinite(ratio)) {
        const Real half = 0.5 * (1.0 + delta - ratio);
        const Real root = std::hypot(half, std::sqrt(ratio));
        u = half >= 0.0 ? ratio / (root + half) : root - half;
    }
    diode.forward_voltage = nvt * (std::isfinite(u) ? std::log1p(u) :
                                   std::log(diode.forward_current) - std::log(saturation));
    if (diomod == 2) {
        const Real specified = source ? ijthsrev : ijthdrev;
        const Real reverse_limit = specified > 0.0 ? specified : 0.1;
        diode.reverse_excess_current = reverse_limit > saturation ? reverse_limit - saturation : 9.0 * saturation;
        diode.reverse_voltage = -diode.breakdown_voltage - nvt * (std::log(diode.reverse_excess_current)
                              - std::log(saturation) - std::log(diode.breakdown_factor));
    }
    return diode;
}

void BSIM4JunctionTrap::check_temperature() const {
    if (emission_voltage == 0.0) {
        throw std::domain_error("BSIM4 junction tunneling has a zero emission coefficient at the operating temperature");
    }
}

std::pair<Real, Real> BSIM4JunctionTrap::evaluate(Real voltage) const {
    check_temperature();
    const Real difference = voltage_scale - voltage;
    // The tangent changes on the forward side of the limit. If both
    // voltage and its scale are zero, use the finite forward-side value.
    const bool limited = difference == 0.0 || difference < 0.001 * voltage_scale;
    const Real ratio = limited ? 1000.0 : voltage_scale / difference;
    const Real x = -voltage * ratio / emission_voltage;
    const auto [exponential, slope] = trap_exponential(x);
    const Real excess = std::abs(x) < 0.5 ? std::expm1(x) : exponential - 1.0;
    const Real dx = -ratio * (limited ? 1.0 : ratio) / emission_voltage;
    return {-current_scale * excess, -current_scale * slope * dx};
}

Real BSIM4JunctionDiode::steepest() const {
    Real least = saturation_current != 0.0 ? thermal_voltage : std::numeric_limits<Real>::infinity();
    for (std::size_t i = 0; i < trap_count; ++i) least = std::min(least, std::abs(traps[i].emission_voltage));
    return least;
}

std::pair<Real, Real> BSIM4JunctionDiode::evaluate(Real voltage) const {
    auto [current, slope] = diffusion_current(voltage);
    for (std::size_t i = 0; i < trap_count; ++i) {
        const auto [trap_current, trap_slope] = traps[i].evaluate(voltage);
        current += trap_current;
        slope += trap_slope;
    }
    return {current, slope};
}

std::pair<Real, Real> BSIM4JunctionDiode::diffusion_current(Real voltage) const {
    if (saturation_current == 0.0) return {};
    // BSIM4 section 11.1: the tangent to the combined current at IJTHFWD.
    if (voltage >= forward_voltage) {
        const Real slope = std::hypot(forward_current + saturation_current - zero_bias_breakdown_current,
                                      2.0 * std::sqrt(saturation_current) * std::sqrt(zero_bias_breakdown_current))
                         / thermal_voltage;
        return {forward_current + slope * (voltage - forward_voltage), slope};
    }
    const Real x = voltage / thermal_voltage;
    if (voltage < reverse_voltage) {
        // In mode 2 linearize the breakdown factor at the reverse limit;
        // the forward exponential still varies with the junction voltage.
        const Real gradient = -reverse_excess_current / thermal_voltage;
        const Real factor = saturation_current + reverse_excess_current + gradient * (voltage - reverse_voltage);
        return {factor * std::expm1(x), factor * std::exp(x) / thermal_voltage + gradient * std::expm1(x)};
    }
    // Combine the scale with a large exponent before exponentiating. A
    // small junction can still carry a representable current for x > 709.
    auto scaled_exp = [](Real scale, Real argument) {
        return argument > 700.0 ? std::exp(std::log(scale) + argument) : scale * std::exp(argument);
    };
    const Real forward = scaled_exp(saturation_current, x);
    Real current = x > 0.5 ? forward - saturation_current : saturation_current * std::expm1(x);
    Real reverse = 0.0;
    if (breakdown_factor > 0.0) {
        reverse = scaled_exp(saturation_current * breakdown_factor, -(breakdown_voltage + voltage) / thermal_voltage);
        current += x > 0.0 ? -zero_bias_breakdown_current * std::expm1(-x) : reverse * std::expm1(x);
    }
    return {current, (forward + reverse) / thermal_voltage};
}

Real BSIM4Params::transport_parameter(Real nominal, Real coefficient, Real temperature) const {
    // BSIM4 4.8.3, sections 13.2 and 13.4.
    if (uses_nondefault_temperature_model()) return nominal * (1.0 + coefficient * (temperature - tnom));
    return nominal + coefficient * (temperature / tnom - 1.0);
}

std::array<Real, 4> BSIM4Params::mobility_coefficients(Real temperature) const {
    const Real ratio = temperature / tnom;
    if (tempmod == 3) {
        // BSIM4 4.8.3, equations 13.20–13.23.
        return {ua * std::pow(ratio, ua1), ub * std::pow(ratio, ub1),
                uc * std::pow(ratio, uc1), ud * std::pow(ratio, ud1)};
    }
    // As in the BSIM4 4.8.3 code (b4temp.c), UB follows the same rule as the
    // others. In modes 1 and 2 the manual (13.15) adds UB1 (T / TNOM - 1).
    return {transport_parameter(ua, ua1, temperature), transport_parameter(ub, ub1, temperature),
            transport_parameter(uc, uc1, temperature), transport_parameter(ud, ud1, temperature)};
}

Real BSIM4Params::coulomb_exponent(Real temperature) const {
    return ucs * std::pow(temperature / tnom, ucste);
}

static Real positive_at(Real value, const char* what, Real temperature) {
    if (value > 0.0 && std::isfinite(value)) return value;
    throw std::domain_error(fmt::format("BSIM4 {} at the operating temperature must be positive: it is {:g} at "
                                        "{:g} degC", what, value, temperature - core::celsius_to_kelvin(0.0)));
}

Real BSIM4Params::saturation_velocity(Real temperature) const {
    // BSIM4 4.8.3, section 13.3. Modes 1–3 use AT per kelvin.
    const Real relaxed = uses_nondefault_temperature_model() ? vsat * (1.0 - at * (temperature - tnom))
                                                             : vsat - at * (temperature / tnom - 1.0);
    return positive_at(relaxed * stress_factor(kvsat, temperature), "VSAT", temperature);
}

Real BSIM4Params::low_field_mobility(Real temperature) const {
    // BSIM4 4.8.3, sections 5.2 and 13.2. U0 is in m^2/Vs.
    return positive_at(u0 * (1.0 - up * std::exp(-get_leff() / lp)) * std::pow(temperature / tnom, ute) *
                           stress_factor(1.0, temperature) * layout_.u0 * mulu0,
                       "U0", temperature);
}

// BSIM4 manual, chapter 14; b4temp.c: (1 + strength rho) / (1 + strength
// rho_ref) with rho = KU0 / Kstress_u0 (1/SA + 1/SB)
Real BSIM4Params::stress_factor(Real strength, Real temperature) const {
    if (layout_.stress == 0.0) return 1.0;
    const Real change = strength * ku0 / (layout_.ku0_size * (1.0 + tku0 * (temperature / tnom - 1.0)) + 1e-9);
    return (1.0 + change * layout_.stress) / (1.0 + change * layout_.reference_stress);
}

// BSIM4 manual, chapters 14 and 15; b4temp.c. Lengths and widths are the
// drawn ones of a finger.
BSIM4Params::LayoutEffects BSIM4Params::find_layout_effects() {
    LayoutEffects effects;
    const Real width = w / nf;
    auto correct = [&](const char* name, Real& parameter, Real lowest) {
        if (!(parameter < lowest)) return;
        corrections.push_back(fmt::format("{} = {:g} is below {:g}, which is used", name, parameter, lowest));
        parameter = lowest;
    };

    if (sa > 0.0 && sb > 0.0 && (nf == 1.0 || sd > 0.0)) {
        correct("WLOD", wlod, 0.0);
        correct("KVSAT", kvsat, -1.0);
        if (kvsat > 1.0) {
            corrections.push_back(fmt::format("KVSAT = {:g} is above 1, which is used", kvsat));
            kvsat = 1.0;
        }
        const Real l_size = l + xl, w_size = width + xw + wlod;
        auto size_factor = [&](Real by_length, Real length_exponent, Real by_width, Real width_exponent, Real by_both) {
            const Real length = std::pow(l_size, length_exponent), across = std::pow(w_size, width_exponent);
            return 1.0 + by_length / length + by_width / across + by_both / (length * across);
        };
        effects.ku0_size = size_factor(lku0, llodku0, wku0, wlodku0, pku0);
        const Real kvth0_size = std::hypot(size_factor(lkvth0, llodvth, wkvth0, wlodvth, pkvth0), std::sqrt(1e-9));

        effects.reference_stress = 1.0 / (saref + 0.5 * l) + 1.0 / (sbref + 0.5 * l);
        for (Real finger = 0.0; finger < nf; ++finger) {
            const Real to_centre = 0.5 * l + finger * (sd + l);
            effects.stress += (1.0 / (sa + to_centre) + 1.0 / (sb + to_centre)) / nf;
        }
        const Real more = effects.stress - effects.reference_stress;
        effects.vth0 = kvth0 / kvth0_size * more;
        effects.k2 = stk2 / std::pow(kvth0_size, lodk2) * more;
        effects.eta0 = steta0 / std::pow(kvth0_size, lodeta0) * more;
    }

    if (wpemod == 1) {
        if (std::isnan(sca) && std::isnan(scb) && std::isnan(scc)) {
            if (sc > 0.0) {
                // The integrals of the dopant scattered from an edge along the
                // width, from SC to SC + W
                const Real far = sc + width;
                auto integral = [&](Real slope, Real offset, Real decay) {
                    auto part = [&](Real x) { return (slope * x + offset * scref) * std::exp(-decay * x / scref); };
                    return (part(sc) - part(far)) / width;
                };
                sca = scref * scref / (sc * far);
                scb = integral(0.1, 0.01, 10.0);
                scc = integral(0.05, 0.0025, 20.0);
            } else {
                corrections.push_back("WPEMOD = 1 has no effect without SCA, SCB, SCC or a positive SC");
            }
        }
        Real proximity = 0.0;
        for (const auto& [name, value, weight] : {std::tuple{"SCA", &sca, 1.0}, {"SCB", &scb, web}, {"SCC", &scc, wec}}) {
            if (std::isnan(*value)) continue;
            correct(name, *value, 0.0);
            proximity += weight * *value;
        }
        effects.vth0 += kvth0we * proximity;
        effects.k2 += k2we * proximity;
        effects.u0 = std::max(1.0 + ku0we * proximity, 0.0);
    }
    return effects;
}

Real BSIM4Params::band_gap(Real temperature) const {
    if (mtrlmod == 0) return core::silicon_band_gap(temperature);
    return bg0sub - tbgasub * temperature * temperature / (temperature + tbgbsub);
}

Real BSIM4Params::intrinsic_density(Real temperature) const {
    const Real vt = bsim4_thermal_voltage(temperature);
    if (mtrlmod == 0) return bsim::intrinsic_density(temperature, vt);
    // BSIM4 manual, eq. 8.3
    return ni0sub * std::pow(temperature / 300.15, 1.5) * std::exp((band_gap(300.15) - band_gap(temperature)) / (2.0 * vt));
}

// The work function of the gate less that of silicon, or of the substrate's
// material, doped with the density of its own type or the opposite one
// (BSIM4 manual, eq. 8.7, for the source and the drain; b4temp.c for VFB)
Real BSIM4Params::work_function_difference(Real doping, Real sign) const {
    const Real half_gap = 0.5 * band_gap(tnom);
    const Real fermi = std::min(bsim4_thermal_voltage(tnom) * std::log(doping / intrinsic_density(tnom)), half_gap);
    return phig - (easub + half_gap + sign * fermi);
}

Real BSIM4Params::diffusion_flat_band() const {
    if (mtrlmod == 1) return work_function_difference(nsd, -type);
    if (!(ngate > 0.0 && nsd > 0.0)) return 0.0;
    return bsim4_thermal_voltage(tnom) * std::log(ngate / nsd);
}

void BSIM4Params::check_gate_tunnelling() const {
    auto positive = [](const char* name, Real value) {
        if (!(value > 0.0)) throw std::domain_error(std::string("BSIM4 ") + name + " must be positive");
    };
    if (computes_gate_tunnelling()) positive("TOXREF", toxref);
    if (igcmod != 0) {
        positive("NIGC", nigc);
        positive("POXEDGE", poxedge);
        if (!std::isnan(pigcd)) positive("PIGCD", pigcd);
    }
    if (igbmod != 0) {
        positive("NIGBACC", nigbacc);
        positive("NIGBINV", nigbinv);
    }
}

void BSIM4Params::fill_defaults() {
    const bool p_channel = type < 0.0;
    auto fill = [](Real& parameter, Real value) {
        if (std::isnan(parameter)) parameter = value;
    };
    // U0, EU and UCS that the card does not give take the defaults of its TYPE
    // (BSIM4 manual, appendix A; the BSIM4 4.8.3 code): U0 = 0.067 m^2/Vs and
    // EU = UCS = 1.67 for NMOS, 0.025 m^2/Vs and 1.0 for PMOS
    if (!u0_given) u0 = p_channel ? 0.025 : 0.067;
    if (!eu_given) eu = p_channel ? 1.0 : 1.67;
    if (!ucs_given) ucs = p_channel ? 1.0 : 1.67;
    fill(noia, p_channel ? 6.188e40 : 6.25e41);
    fill(noib, p_channel ? 1.5e25 : 3.125e26);

    fill(vddeot, 1.5 * type);

    const Real coxe = this->coxe();
    // BSIM4 manual section 7.5.1, eq. 7.86. An explicit CF=0 disables the
    // outer fringe on both sides of the gate.
    fill(cf, 2.0 * oxide_permittivity() / std::numbers::pi * std::log1p(4.0e-7 / electrical_oxide()));
    fill(ckappad, ckappas);
    fill(ketac, keta);
    fill(toxp, toxe);
    fill(toxm, toxe);
    // BSIM4 section 7.5 and appendix A, note 6. An explicitly supplied
    // zero disables that overlap. Only an explicitly positive DLC selects
    // the oxide-length formula, even when the C-V length defaults to LINT.
    auto overlap = [&](Real ldd) {
        return dlc > 0.0 ? std::max(dlc * coxe - ldd, 0.0) : 0.6 * xj * coxe;
    };
    fill(cgso, overlap(cgsl));
    fill(cgdo, overlap(cgdl));
    fill(cgbo, 2.0 * cv_width_reduction() * coxe);

    // GISL takes the parameters of GIDL that its own card lines leave out
    fill(agisl, agidl);
    fill(bgisl, bgidl);
    fill(cgisl, cgidl);
    fill(egisl, egidl);
    fill(rgisl, rgidl);
    fill(kgisl, kgidl);
    fill(fgisl, fgidl);
    // The barrier of the gate oxide to electrons, or to holes
    for (Real* a : {&aigc, &aigs, &aigd}) fill(*a, p_channel ? 9.80e-3 : 1.36e-2);
    for (Real* b : {&bigc, &bigs, &bigd}) fill(*b, p_channel ? 7.59e-4 : 1.71e-3);
    for (Real* c : {&cigc, &cigs, &cigd}) fill(*c, p_channel ? 0.03 : 0.075);
}

void BSIM4Params::apply_binning() {
    if (binning.empty()) return;
    const auto size = effective_dimensions();
    if (const char* error = size.validation_error()) throw std::domain_error(error);
    // VFB that the card does not give is no value to add to: it is -1 V where
    // VTH0 follows from it, and follows from VTH0 otherwise (b4temp.c). VTH0,
    // K1, K2, GAMMA1, GAMMA2 and VBX are computed below in the same case.
    if (!vfb_given) std::erase_if(binning, [](const auto& term) { return term.parameter == &BSIM4Params::vfb; });
    bsim::apply_binning(*this, size.length, size.width);
    u0_given = eu_given = ucs_given = true;  // so that the defaults do not replace them later
}

// The corrections of the BSIM4 4.8.3 code (BSIM4checkModel in b4check.c,
// b4temp.c). Those of the junctions are in junction_diode, and RDSW and the
// others with PRT are limited at the operating temperature.
void BSIM4Params::limit_to_ranges() {
    corrections.clear();
    auto correct = [&](const char* name, Real& parameter, Real lowest) {
        if (!(parameter < lowest)) return;
        corrections.push_back(fmt::format("{} = {:g} is below {:g}, which is used", name, parameter, lowest));
        parameter = lowest;
    };
    correct("EU", eu, 0.0);
    correct("UCS", ucs, 0.0);
    correct("CKAPPAS", ckappas, 0.02);
    correct("CKAPPAD", ckappad, 0.02);
    if (source_velocity_limit) correct("LC", lc, 0.0);
    if (has_channel_delay() && has_intrinsic_gate_resistance()) {
        corrections.push_back(fmt::format("RGATEMOD = {} and {} = 1 both have the resistance of the channel; "
                                          "one of them is enough", rgatemod, acnqsmod == 1 ? "ACNQSMOD" : "TRNQSMOD"));
    }
    if (!paramchk) return;
    correct("A2", a2, 0.01);
    if (a2 > 1.0) {
        corrections.push_back(fmt::format("A2 = {:g} is above 1; A2 = 1 and A1 = 0 are used", a2));
        a2 = 1.0;
        a1 = 0.0;
    }
    correct("PRWG", prwg, 0.0);
    correct("RDSW", rdsw, 0.0);
    correct("RDSWMIN", rdswmin, 0.0);
    correct("CGSO", cgso, 0.0);
    correct("CGDO", cgdo, 0.0);
    correct("CGBO", cgbo, 0.0);
    if (tnoimod == 1) {
        correct("TNOIA", tnoia, 0.0);
        correct("TNOIB", tnoib, 0.0);
        correct("RNOIA", rnoia, 0.0);
        correct("RNOIB", rnoib, 0.0);
    }
}

// The values for which the BSIM4 4.8.3 code stops (BSIM4checkModel). Those of
// an effect that the card does not select are not checked here: the gate
// tunnelling (check_gate_tunnelling), the noise and the junctions.
void BSIM4Params::check_ranges() const {
    const auto size = effective_dimensions();
    if (const char* error = size.validation_error()) throw std::domain_error(error);
    auto require = [](bool fine, const char* name, Real value, const char* range) {
        if (!fine) throw std::domain_error(fmt::format("BSIM4 {} must be {}, and is {:g}", name, range, value));
    };
    for (const auto& [name, value] : {std::pair{"TNOM (in kelvin)", tnom}, {"EPSROX", epsrox}, {"TOXE", toxe},
                                      {"TOXP", toxp}, {"TOXM", toxm}, {"NDEP", ndep}, {"NSD", nsd}, {"NSUB", nsub},
                                      {"XJ", xj}, {"U0", u0}, {"VSAT", vsat}}) {
        require(value > 0.0, name, value, "positive");
    }
    for (const auto& [name, value] : {std::pair{"DVT1", dvt1}, {"DVT1W", dvt1w}, {"DSUB", dsub}, {"DROUT", drout},
                                      {"DELTA", delta}, {"PCLM", pclm}, {"FPROUT", fprout}, {"PDITS", pdits},
                                      {"PDITSL", pditsl}, {"CLC", clc}}) {
        require(value >= 0.0, name, value, "0 or more");
    }
    require(ngate >= 0.0 && ngate <= 1e25, "NGATE", ngate, "from 0 to 1e25");
    require(nf >= 1.0, "NF", nf, "1 or more");
    require(lpe0 >= -size.length, "LPE0", lpe0, "-Leff or more");
    require(lpeb >= -size.length, "LPEB", lpeb, "-Leff or more");
    require(w0 != -size.width, "W0", w0, "other than -Weff");
    require(b1 != -size.width, "B1", b1, "other than -Weff");
    if (mtrlmod == 1) {
        for (const auto& [name, value] : {std::pair{"EOT", eot}, {"TEMPEOT (in kelvin)", tempeot}, {"LEFFEOT", leffeot},
                                          {"EPSRSUB", epsrsub}, {"NI0SUB", ni0sub}}) {
            require(value > 0.0, name, value, "positive");
        }
        require(epsrgate >= 0.0, "EPSRGATE", epsrgate, "0 or more");
        require(easub >= 0.0, "EASUB", easub, "0 or more");
        require(band_gap(tnom) > 0.0, "band gap of the substrate", band_gap(tnom), "positive");
    }
    if (has_channel_delay()) require(xrcrg1 > 0.0, "XRCRG1", xrcrg1, "positive");
    if (rbodymod != 0) require(gbmin >= 0.0, "GBMIN", gbmin, "0 or more");
    if (rbodymod == 2) {
        for (const auto& [name, value] : {std::pair{"RBPS0", rbps0}, {"RBPD0", rbpd0}, {"RBPBX0", rbpbx0},
                                          {"RBPBY0", rbpby0}, {"RBSBX0", rbsbx0}, {"RBSBY0", rbsby0},
                                          {"RBDBX0", rbdbx0}, {"RBDBY0", rbdby0}}) {
            require(!(value <= 0.0), name, value, "positive");
        }
    }
}

void BSIM4Params::compute_derived_params() {
    fill_defaults();
    apply_binning();
    // NDEP from GAMMA1 (BSIM4 manual, appendix A, the notes to NDEP; b4temp.c):
    // (GAMMA1 Coxe)^2 / (2 q epsSi), per cm^3. The BSIM4 4.8.3 code takes the
    // permittivity of silicon here, and in K1 and K2 below, for every substrate
    if (!ndep_given && gamma1_given) ndep = 3.01248e22 * std::pow(gamma1 * coxe(), 2);
    limit_to_ranges();
    check_ranges();
    const Real Vtm0 = bsim4_thermal_voltage(tnom);
    // The intrinsic carrier density at TNOM, which phi and Vbi take [cm^-3]
    const Real ni = intrinsic_density(tnom);

    // The surface potential phi = Vtm0 ln(NDEP / ni) + PHIN + 0.4, the
    // built-in voltage Vbi = Vtm0 ln(NSD NDEP / ni^2) and the depletion width
    // at zero bias, Xdep0 = sqrt(2 epssub phi / (q NDEP)) (b4temp.c), all at
    // TNOM. NDEP is in cm^-3.
    epssub = mtrlmod == 1 ? epsrsub * eps0 : epsSi;
    phi = Vtm0 * std::log(ndep / ni) + phin + 0.4;
    if (!(phi > 0.0)) {
        throw std::domain_error(fmt::format("BSIM4: the surface potential from NDEP = {:g} and PHIN = {:g} must be "
                                            "positive, and is {:g} V", ndep, phin, phi));
    }
    sqrtPhi = std::sqrt(phi);
    Xdep0 = std::sqrt(2.0 * epssub / (qElectron * (ndep * 1e6))) * sqrtPhi;
    vbi = Vtm0 * std::log(nsd * ndep / (ni * ni));

    // factor1 = sqrt(epssub / epsOx * TOXE)
    factor1 = std::sqrt(epssub / oxide_permittivity() * electrical_oxide());

    // litl, the characteristic length of channel-length modulation and of
    // the substrate current (BSIM4 manual, eq. 5.40):
    // sqrt(epssub TOXE XJ / EPSROX), with that of silicon written as 3 * 3.9,
    // as in the BSIM4 4.8.3 code
    litl = std::sqrt((mtrlmod == 1 ? epsrsub / 3.9 : 3.0 * 3.9 / epsrox) * xj * electrical_oxide());

    // K1 and K2 (BSIM4 manual, section 2.2, eqs. 2.13-2.17, and appendix
    // A.18, Notes 1, 3 and 5): when the card gives neither, they follow from
    // the doping. gamma1 and gamma2 are the body-effect coefficients for NDEP
    // and NSUB, sqrt(2 q epsSi N) / Coxe (5.753e-12 sqrt(N[cm^-3]) / Coxe, as
    // in the BSIM4 4.8.3 code); VBX is the body bias at which the depletion
    // width is XT, phi - q NDEP XT^2 / (2 epsSi) (7.7348e-4 NDEP XT^2); VBM
    // and VBX are taken as negative. When the card gives only one of K1 and
    // K2, the other takes its default (K1 = 0.53, K2 = -0.0186), as in the
    // BSIM4 4.8.3 code.
    if (k1_given || k2_given) {
        if (!k1_given) {
            k1 = 0.53;
        }
        if (!k2_given) {
            k2 = -0.0186;
        }
    } else {
        constexpr Real kFromDoping = std::numeric_limits<Real>::quiet_NaN();
        const auto body = bsim::body_effect(phi, coxe(), ndep, nsub, xt, vbm, gamma1_given ? gamma1 : kFromDoping,
                                            gamma2_given ? gamma2 : kFromDoping, vbx_given ? vbx : kFromDoping);
        k1 = body.k1;
        k2 = body.k2;
    }

    // The layout shifts VTH0, K2 and ETA0. VBSC and K2ox take the shifted K2;
    // the flat-band voltage takes VTH0 without the shift, but with DELVTO.
    layout_ = find_layout_effects();
    const Real k2 = this->k2 + layout_.k2;

    // VBSC, the body bias below which Vbseff no longer follows Vbs (BSIM4
    // 4.8.3 b4temp.c): where K2 < 0, 0.9 (phi - (K1 / (2 K2))^2) limited to
    // -30 V to -3 V, else -30 V, and at most VBM (taken as negative when K1
    // and K2 follow from the doping, as above)
    if (k2 < 0.0) {
        const Real t0 = 0.5 * k1 / k2;
        vbsc = std::clamp(0.9 * (phi - t0 * t0), -30.0, -3.0);
    } else {
        vbsc = -30.0;
    }
    const Real vbm_limit = (!k1_given && !k2_given && vbm > 0.0) ? -vbm : vbm;
    vbsc = std::min(vbsc, vbm_limit);

    // K1ox and K2ox: K1 and K2 for the oxide thickness TOXE instead of TOXM
    k1ox = k1 * electrical_oxide() / toxm;
    k2ox = k2 * electrical_oxide() / toxm;

    // VTH0 from the flat-band voltage when the card does not give it
    // (see vth0_given): ngspice-47's current for a card without parameters
    // is that of this VTH0 (run 2026-11-21). Then the flat-band voltage,
    // the card's or TYPE * VTH0 - phi - K1 sqrt(phi) (BSIM4 4.8.3
    // b4temp.c), with VTH0 signed as on the card
    if (!vth0_given) {
        if (mtrlmod == 1 && !vfb_given && work_functions_given) vfb = work_function_difference(nsub, type);
        vth0 = type * (vfb + phi + k1 * sqrtPhi);
    }
    const Real vfb = (vfb_given ? this->vfb : type * vth0 - phi - k1 * sqrtPhi) + type * delvto;
    threshold = type * (vth0 + layout_.vth0 + delvto);
    poly_onset = vfb + phi;

    // The field terms of the mobility and of the charge layer's thickness
    // (b4temp.c), not below 0: vtfbphi1, of MOBMOD 2, is 2 T3 for NMOS and
    // 2.5 T3 for PMOS; vtfbphi2 is 4 T3
    const Real T3 = threshold - vfb - phi;
    vtfbphi1 = std::max((type > 0.0 ? 2.0 : 2.5) * T3, 0.0);
    vtfbphi2 = std::max(4.0 * T3, 0.0);

    // The field at the ends of the channel, and that of the mobility, count
    // from the work function of the gate (BSIM4 manual, eqs. 8.8 to 8.12)
    leakage_offset = mtrlmod == 1 ? diffusion_flat_band() : 0.0;
    mobility_offset = 0.0;
    if (mtrlmod == 1 && mtrlcompatmod == 0) {
        mobility_offset = 2.0 * type * (phig - easub - 0.5 * band_gap(tnom) + 0.45);
        toxp = physical_oxide_from_eot();
        coxp = oxide_permittivity() / toxp;
    } else {
        coxp = epsrox * eps0 / toxp;
    }
}

// TOXP, the thickness of SiO2 without the charge layer in the substrate: EOT
// less that layer's part of it at VDDEOT, for a transistor of LEFFEOT and
// WEFFEOT at TEMPEOT without drain and body bias (BSIM4 manual, eq. 8.6;
// b4temp.c)
Real BSIM4Params::physical_oxide_from_eot() const {
    const Real vt = bsim4_thermal_voltage(tempeot);
    const Real ni = intrinsic_density(tnom);
    const Real built_in = vt * std::log(nsd * ndep / (ni * ni));
    const Real potential = vt * std::log(ndep / ni) + phin + 0.4;
    if (!(potential > 0.0)) {
        throw std::domain_error(fmt::format("BSIM4: the surface potential at TEMPEOT must be positive, and is {:g} V",
                                            potential));
    }
    const Real root = std::sqrt(potential);
    const Real vfb = poly_onset - phi;

    // The threshold voltage
    const Real lt = factor1 * std::sqrt(Xdep0);
    const Real roll_off = bsim::short_channel_factor(dvt1 * leffeot / lt);
    const Real narrow = bsim::short_channel_factor(dvt1w * weffeot * leffeot / lt);
    Real vth = threshold + (k1ox - k1) * root * std::sqrt(1.0 + lpeb / leffeot)
             - (dvt0 * roll_off + dvt0w * narrow) * (built_in - potential)
             + k3 * eot * potential / (weffeot + w0)
             + k1ox * (std::sqrt(1.0 + lpe0 / leffeot) - 1.0) * root
             + (kt1 + kt1l / leffeot) * (tempeot / tnom - 1.0);
    if (dvtp0 > 0.0) {
        const Real excess = (nfactor * epssub / Xdep0 + cdsc * roll_off + cit) / coxe();
        const Real n = excess >= -0.5 ? 1.0 + excess : (1.0 + 3.0 * excess) / (3.0 + 8.0 * excess);
        vth -= n * vt * std::log(leffeot / (leffeot + 2.0 * dvtp0));
    }

    // The thickness of the layer depends on the field in TOXP
    const Real overdrive = effective_gate_voltage(type * vddeot, vfb + potential) - vth
                         + std::max(4.0 * (threshold - vfb - potential), 0.0);
    if (!(overdrive > 0.0)) {
        throw std::domain_error(fmt::format("BSIM4: VDDEOT = {:g} is below the threshold voltage, so that TOXP does not "
                                            "follow from EOT", vddeot));
    }
    Real thickness = eot;
    for (int i = 0; i < 5; ++i) {
        const Real before = thickness;
        const Real layer = ados * 1.9e-9 / (1.0 + std::pow(overdrive / (2.0e8 * before), 0.7 * bdos));
        thickness = eot - 3.9 / epsrsub * layer;
        if (std::abs(thickness - before) <= 1e-12) break;
    }
    if (!(thickness > 0.0)) {
        throw std::domain_error(fmt::format("BSIM4: EOT = {:g} is thinner than the charge layer in the substrate, so that "
                                            "TOXP is {:g}", eot, thickness));
    }
    return thickness;
}

namespace {

// The parameters of a card that are taken as they are written, by name. TOX is
// another name of TOXE, and VTO and VTHO of VTH0.
const std::map<std::string, Real BSIM4Params::*>& card_parameters() {
    using P = BSIM4Params;
    static const std::map<std::string, Real P::*> parameters = {
        {"version", &P::version}, {"tox", &P::toxe}, {"toxe", &P::toxe}, {"toxp", &P::toxp}, {"toxm", &P::toxm},
        {"epsrox", &P::epsrox},
        {"ados", &P::ados}, {"bdos", &P::bdos}, {"cdsc", &P::cdsc}, {"cdscb", &P::cdscb}, {"cdscd", &P::cdscd},
        {"cit", &P::cit}, {"nfactor", &P::nfactor}, {"tnfactor", &P::tnfactor}, {"xj", &P::xj}, {"vsat", &P::vsat},
        {"at", &P::at}, {"a0", &P::a0}, {"ags", &P::ags}, {"a1", &P::a1}, {"a2", &P::a2}, {"keta", &P::keta},
        {"nsub", &P::nsub}, {"phin", &P::phin}, {"gamma1", &P::gamma1}, {"gamma2", &P::gamma2},
        {"vbx", &P::vbx}, {"vbm", &P::vbm}, {"xt", &P::xt}, {"vth0", &P::vth0}, {"vfb", &P::vfb}, {"vto", &P::vth0}, {"vtho", &P::vth0},
        {"k1", &P::k1}, {"k2", &P::k2}, {"k3", &P::k3}, {"k3b", &P::k3b}, {"w0", &P::w0}, {"dvt0", &P::dvt0},
        {"dvt1", &P::dvt1}, {"dvt2", &P::dvt2}, {"dvt0w", &P::dvt0w}, {"dvt1w", &P::dvt1w}, {"dvt2w", &P::dvt2w},
        {"dvtp0", &P::dvtp0}, {"dvtp1", &P::dvtp1}, {"dvtp2", &P::dvtp2}, {"dvtp3", &P::dvtp3}, {"dvtp4", &P::dvtp4},
        {"dvtp5", &P::dvtp5}, {"drout", &P::drout}, {"dsub", &P::dsub}, {"lpe0", &P::lpe0}, {"lpeb", &P::lpeb},
        {"kt1", &P::kt1}, {"kt1l", &P::kt1l}, {"kt2", &P::kt2}, {"u0", &P::u0}, {"ua", &P::ua}, {"ub", &P::ub},
        {"uc", &P::uc}, {"ud", &P::ud}, {"up", &P::up}, {"lp", &P::lp}, {"eu", &P::eu}, {"ucs", &P::ucs},
        {"ucste", &P::ucste}, {"voff", &P::voff}, {"voffl", &P::voffl}, {"tvoff", &P::tvoff}, {"delta", &P::delta},
        {"rsh", &P::rsh}, {"rshg", &P::rshg}, {"xrcrg1", &P::xrcrg1}, {"xrcrg2", &P::xrcrg2}, {"xgl", &P::xgl},
        {"rdsw", &P::rdsw}, {"rdswmin", &P::rdswmin}, {"rswmin", &P::rswmin}, {"rdwmin", &P::rdwmin},
        {"rsw", &P::rsw}, {"rdw", &P::rdw}, {"prwg", &P::prwg}, {"prwb", &P::prwb}, {"prt", &P::prt},
        {"eta0", &P::eta0}, {"teta0", &P::teta0}, {"etab", &P::etab}, {"pdits", &P::pdits}, {"pditsd", &P::pditsd},
        {"pditsl", &P::pditsl}, {"pclm", &P::pclm}, {"pdiblc1", &P::pdiblc1}, {"pdiblc2", &P::pdiblc2},
        {"pdiblcb", &P::pdiblcb}, {"pscbe1", &P::pscbe1}, {"pscbe2", &P::pscbe2}, {"pvag", &P::pvag}, {"fprout", &P::fprout}, {"alpha0", &P::alpha0},
        {"alpha1", &P::alpha1}, {"beta0", &P::beta0}, {"dwg", &P::dwg}, {"dwb", &P::dwb}, {"lambda", &P::lambda},
        {"vtl", &P::vtl}, {"xn", &P::xn}, {"lc", &P::lc}, {"ketac", &P::ketac},
        {"saref", &P::saref}, {"sbref", &P::sbref}, {"wlod", &P::wlod}, {"ku0", &P::ku0}, {"kvsat", &P::kvsat},
        {"kvth0", &P::kvth0}, {"tku0", &P::tku0}, {"lku0", &P::lku0}, {"wku0", &P::wku0}, {"pku0", &P::pku0},
        {"llodku0", &P::llodku0}, {"wlodku0", &P::wlodku0}, {"lkvth0", &P::lkvth0}, {"wkvth0", &P::wkvth0},
        {"pkvth0", &P::pkvth0}, {"llodvth", &P::llodvth}, {"wlodvth", &P::wlodvth}, {"stk2", &P::stk2},
        {"lodk2", &P::lodk2}, {"steta0", &P::steta0}, {"lodeta0", &P::lodeta0}, {"web", &P::web}, {"wec", &P::wec},
        {"kvth0we", &P::kvth0we}, {"k2we", &P::k2we}, {"ku0we", &P::ku0we}, {"scref", &P::scref}, {"wr", &P::wr},
        {"b0", &P::b0}, {"b1", &P::b1}, {"ute", &P::ute}, {"ua1", &P::ua1}, {"ub1", &P::ub1}, {"uc1", &P::uc1},
        {"ud1", &P::ud1}, {"cgso", &P::cgso}, {"cgdo", &P::cgdo}, {"cgbo", &P::cgbo}, {"cgsl", &P::cgsl},
        {"cgdl", &P::cgdl}, {"ckappas", &P::ckappas}, {"ckappad", &P::ckappad}, {"cf", &P::cf}, {"lint", &P::lint},
        {"wint", &P::wint}, {"ll", &P::ll}, {"lw", &P::lw}, {"lwl", &P::lwl}, {"lln", &P::lln}, {"lwn", &P::lwn},
        {"llc", &P::llc}, {"lwc", &P::lwc}, {"lwlc", &P::lwlc}, {"wl", &P::wl}, {"ww", &P::ww}, {"wwl", &P::wwl},
        {"wln", &P::wln}, {"wwn", &P::wwn}, {"wlc", &P::wlc}, {"wwc", &P::wwc}, {"wwlc", &P::wwlc}, {"xl", &P::xl},
        {"xw", &P::xw}, {"xpart", &P::xpart}, {"clc", &P::clc}, {"cle", &P::cle}, {"acde", &P::acde},
        {"moin", &P::moin}, {"vfbcv", &P::vfbcv}, {"noff", &P::noff}, {"voffcv", &P::voffcv},
        {"tvoffcv", &P::tvoffcv}, {"minv", &P::minv}, {"minvcv", &P::minvcv}, {"voffcvl", &P::voffcvl},
        {"dlc", &P::dlc}, {"dwc", &P::dwc}, {"dmcg", &P::dmcg}, {"dmci", &P::dmci}, {"dmdg", &P::dmdg},
        {"dmcgt", &P::dmcgt}, {"dwj", &P::dwj}, {"tcj", &P::tcj}, {"tcjsw", &P::tcjsw}, {"tcjswg", &P::tcjswg},
        {"tpb", &P::tpb}, {"tpbsw", &P::tpbsw}, {"tpbswg", &P::tpbswg}, {"jtweff", &P::jtweff},
        {"noia", &P::noia}, {"noib", &P::noib}, {"noic", &P::noic}, {"em", &P::em}, {"lintnoi", &P::lintnoi},
        {"af", &P::af}, {"ef", &P::ef}, {"kf", &P::kf}, {"rnoia", &P::rnoia}, {"rnoib", &P::rnoib},
        {"rnoic", &P::rnoic}, {"tnoia", &P::tnoia}, {"tnoib", &P::tnoib}, {"tnoic", &P::tnoic}, {"ntnoi", &P::ntnoi},
        {"gidlclamp", &P::gidlclamp}, {"agidl", &P::agidl}, {"bgidl", &P::bgidl}, {"cgidl", &P::cgidl},
        {"egidl", &P::egidl}, {"rgidl", &P::rgidl}, {"kgidl", &P::kgidl}, {"fgidl", &P::fgidl}, {"agisl", &P::agisl},
        {"bgisl", &P::bgisl}, {"cgisl", &P::cgisl}, {"egisl", &P::egisl}, {"rgisl", &P::rgisl}, {"kgisl", &P::kgisl},
        {"fgisl", &P::fgisl}, {"aigc", &P::aigc}, {"bigc", &P::bigc}, {"cigc", &P::cigc}, {"aigs", &P::aigs},
        {"bigs", &P::bigs}, {"cigs", &P::cigs}, {"aigd", &P::aigd}, {"bigd", &P::bigd}, {"cigd", &P::cigd},
        {"aigbacc", &P::aigbacc}, {"bigbacc", &P::bigbacc}, {"cigbacc", &P::cigbacc}, {"nigbacc", &P::nigbacc},
        {"aigbinv", &P::aigbinv}, {"bigbinv", &P::bigbinv}, {"cigbinv", &P::cigbinv}, {"eigbinv", &P::eigbinv},
        {"nigbinv", &P::nigbinv}, {"nigc", &P::nigc}, {"poxedge", &P::poxedge}, {"pigcd", &P::pigcd},
        {"ntox", &P::ntox}, {"toxref", &P::toxref}, {"vfbsdoff", &P::vfbsdoff}, {"tvfbsdoff", &P::tvfbsdoff},
        {"gbmin", &P::gbmin}, {"rbps0", &P::rbps0}, {"rbpsl", &P::rbpsl}, {"rbpsw", &P::rbpsw},
        {"rbpsnf", &P::rbpsnf}, {"rbpd0", &P::rbpd0}, {"rbpdl", &P::rbpdl}, {"rbpdw", &P::rbpdw},
        {"rbpdnf", &P::rbpdnf}, {"rbpbx0", &P::rbpbx0}, {"rbpbxl", &P::rbpbxl}, {"rbpbxw", &P::rbpbxw},
        {"rbpbxnf", &P::rbpbxnf}, {"rbpby0", &P::rbpby0}, {"rbpbyl", &P::rbpbyl}, {"rbpbyw", &P::rbpbyw},
        {"rbpbynf", &P::rbpbynf}, {"rbsbx0", &P::rbsbx0}, {"rbsby0", &P::rbsby0}, {"rbdbx0", &P::rbdbx0},
        {"rbdby0", &P::rbdby0}, {"rbsdbxl", &P::rbsdbxl}, {"rbsdbxw", &P::rbsdbxw}, {"rbsdbxnf", &P::rbsdbxnf},
        {"rbsdbyl", &P::rbsdbyl}, {"rbsdbyw", &P::rbsdbyw}, {"rbsdbynf", &P::rbsdbynf},
    };
    return parameters;
}

// The parameters P that may have the binning terms LP, WP and PP: those that
// b4temp.c of the BSIM4 4.8.3 code bins
bool can_be_binned(const std::string& name) {
    static const std::set<std::string> names = {
        "a0", "a1", "a2", "acde", "agidl", "agisl", "ags", "aigbacc", "aigbinv", "aigc", "aigd", "aigs", "aigsd",
        "alpha0", "alpha1", "at", "b0", "b1", "beta0", "bgidl", "bgisl", "bigbacc", "bigbinv", "bigc", "bigd", "bigs", "bigsd", "cdsc", "cdscb",
        "cdscd", "cf", "cgdl", "cgidl", "cgisl", "cgsl", "cigbacc", "cigbinv", "cigc", "cigd", "cigs", "cigsd",
        "cit", "ckappad", "ckappas", "clc", "cle", "delta", "drout", "dsub", "dvt0", "dvt0w", "dvt1", "dvt1w",
        "dvt2", "dvt2w", "dwb", "dwg", "dvtp0", "dvtp1", "dvtp2", "dvtp3", "dvtp4", "dvtp5", "egidl", "egisl", "eigbinv", "eta0",
        "etab", "eu", "fgidl", "fgisl", "fprout", "gamma1", "gamma2", "k1", "k2", "k2we", "k3", "k3b", "keta", "ketac", "kgidl",
        "kgisl", "kt1", "kt1l", "kt2", "ku0we", "kvth0we", "lambda", "lp", "lpe0", "lpeb", "minv", "minvcv", "moin", "ndep", "nfactor", "ngate",
        "nigbacc", "nigbinv", "nigc", "noff", "nsd", "nsub", "ntox", "pclm", "pdiblc1", "pdiblc2", "pdiblcb",
        "pdits", "pditsd", "phin", "pigcd", "poxedge", "prt", "prwb", "prwg", "pscbe1", "pscbe2", "pvag", "rdsw",
        "rdw", "rgidl", "rgisl", "rsw", "teta0", "tnfactor", "tvfbsdoff", "tvoff", "tvoffcv", "u0", "ua", "ua1",
        "ub", "ub1", "uc", "uc1", "ucs", "ucste", "ud", "ud1", "up", "ute", "vbm", "vbx", "vfb", "vfbcv",
        "vfbsdoff", "voff", "voffcv", "vsat", "vth0", "vtho", "vtl", "w0", "wr", "xj", "xn", "xrcrg1", "xrcrg2", "xt"
    };
    return names.contains(name);
}

}  // namespace

bool set_bsim4_instance_parameter(BSIM4Params& p, const std::string& key, Real value) {
    if (key == "w") p.w = value;
    else if (key == "l") p.l = value;
    else if (key == "nf") p.nf = value;
    else if (key == "min") p.min = value;
    else if (key == "rgatemod" && value >= 0.0 && value <= 3.0 && value == std::trunc(value))
        p.rgatemod = static_cast<int>(value);
    else if (key == "rgeomod" && value >= 0.0 && value <= 8.0 && value == std::trunc(value))
        p.rgeomod = static_cast<int>(value);
    else if (key == "rbodymod" && (value == 0.0 || value == 1.0 || value == 2.0)) p.rbodymod = static_cast<int>(value);
    else if (key == "acnqsmod" && (value == 0.0 || value == 1.0)) p.acnqsmod = static_cast<int>(value);
    else if (key == "trnqsmod" && (value == 0.0 || value == 1.0)) p.trnqsmod = static_cast<int>(value);
    else if (key == "rbpb") p.rbpb = value;
    else if (key == "rbps") p.rbps = value;
    else if (key == "rbpd") p.rbpd = value;
    else if (key == "rbsb") p.rbsb = value;
    else if (key == "rbdb") p.rbdb = value;
    else if (key == "ngcon") p.ngcon = value;
    else if (key == "xgw") p.xgw = value;
    else if (key == "geomod" && value >= 0.0 && value <= 10.0 && value == std::trunc(value))
        p.geomod = static_cast<int>(value);
    else if (key == "m") p.m = value;
    else if (key == "mult_i") p.mult_i = value;
    else if (key == "mult_fn") p.mult_fn = value;
    else if (key == "mult_q") p.mult_q = value;
    else if (key == "as") p.as = value;
    else if (key == "ad") p.ad = value;
    else if (key == "ps") p.ps = value;
    else if (key == "pd") p.pd = value;
    else if (key == "nrd") p.nrd = value;
    else if (key == "nrs") p.nrs = value;
    else if (key == "sa") p.sa = value;
    else if (key == "sb") p.sb = value;
    else if (key == "sd") p.sd = value;
    else if (key == "sca") p.sca = value;
    else if (key == "scb") p.scb = value;
    else if (key == "scc") p.scc = value;
    else if (key == "sc") p.sc = value;
    else if (key == "delvto" || key == "delvt0") p.delvto = value;
    else if (key == "mulu0") p.mulu0 = value;
    else return false;
    return true;
}

// The parameters of MTRLMOD = 1, which do nothing without it
static const std::map<std::string, Real BSIM4Params::*>& material_parameters() {
    using P = BSIM4Params;
    static const std::map<std::string, Real P::*> names = {
        {"eot", &P::eot}, {"vddeot", &P::vddeot}, {"tempeot", &P::tempeot}, {"leffeot", &P::leffeot},
        {"weffeot", &P::weffeot}, {"phig", &P::phig}, {"epsrgate", &P::epsrgate}, {"easub", &P::easub},
        {"epsrsub", &P::epsrsub}, {"ni0sub", &P::ni0sub}, {"bg0sub", &P::bg0sub}, {"tbgasub", &P::tbgasub},
        {"tbgbsub", &P::tbgbsub},
    };
    return names;
}

// With MTRLMOD = 1 the thickness of the oxide is EOT. TOXE is only the default
// of TOXM, and TOXP follows from EOT later. With MTRLCOMPATMOD = 1,
// EOT EPSROX / 3.9 = TOXP + DTOX, and of EOT and TOXP the one that the card
// leaves out follows from the other (b4temp.c).
static void read_equivalent_oxide(BSIM4Params& p, const std::map<std::string, Real>& card,
                                  std::vector<std::string>* unused) {
    const auto name_unused = [&](const char* name) {
        if (unused && card.contains(name)) unused->push_back(name);
    };
    if (card.contains("toxm")) {
        name_unused("tox");
        name_unused("toxe");
    }
    if (p.mtrlcompatmod == 0) {
        for (const char* name : {"toxp", "dtox", "epsrox"}) name_unused(name);
        return;
    }
    const auto found = card.find("dtox");
    const Real dtox = found != card.end() ? found->second : 0.0, ratio = p.epsrox / 3.9;
    if (card.contains("eot") && card.contains("toxp")) {
        if (std::abs(p.eot * ratio - p.toxp - dtox) > 1e-20) name_unused("dtox");
    } else if (card.contains("eot")) {
        p.toxp = ratio * p.eot - dtox;
    } else if (card.contains("toxp")) {
        p.eot = (p.toxp + dtox) / ratio;
        if (!card.contains("toxm")) p.toxm = p.eot;
    }
}

BSIM4Params bsim4_params_from_model(const std::map<std::string, Real>& model_params,
                                    const std::string& model_name,
                                    std::vector<std::string>* unused,
                                    const std::string& version) {
    BSIM4Params bsim4_params;

    // Which of the parameters that change the computation of others were
    // given on the card (BSIM4 manual, appendix A.18: K1 and K2 from
    // GAMMA1, GAMMA2, VBX and VBM when neither K1 nor K2 is given)
    bsim4_params.k1_given = model_params.count("k1") > 0;
    bsim4_params.k2_given = model_params.count("k2") > 0;
    bsim4_params.gamma1_given = model_params.count("gamma1") > 0;
    bsim4_params.gamma2_given = model_params.count("gamma2") > 0;
    bsim4_params.vbx_given = model_params.count("vbx") > 0;
    bsim4_params.u0_given = model_params.count("u0") > 0;
    bsim4_params.eu_given = model_params.count("eu") > 0;
    bsim4_params.ucs_given = model_params.count("ucs") > 0;
    bsim4_params.vth0_given = model_params.count("vth0") > 0 || model_params.count("vto") > 0 ||
                              model_params.count("vtho") > 0;
    bsim4_params.vfb_given = model_params.count("vfb") > 0;
    bsim4_params.ndep_given = model_params.count("ndep") > 0 || model_params.count("nch") > 0;
    const bool toxe_given = model_params.count("toxe") > 0 || model_params.count("tox") > 0;
    const bool toxp_given = model_params.count("toxp") > 0;
    const auto material_model = model_params.find("mtrlmod");
    const bool new_materials = material_model != model_params.end() && material_model->second == 1.0;
    bsim4_params.mtrlmod = new_materials ? 1 : 0;
    bsim4_params.work_functions_given = model_params.contains("phig") && model_params.contains("nsub");

    // Dopings are per cm^3. As in the BSIM4 4.8.3 code (b4mpar.c), a value
    // above the largest plausible one is per m^3.
    auto per_cm3 = [](Real doping, Real largest) { return doping > largest ? doping * 1e-6 : doping; };

    // A value for source and drain together goes before their own values, as
    // in the BSIM4 4.8.3 code (b4set.c)
    struct SharedValue {
        std::string source_name;
        Real BSIM4Params::*source;
        std::string drain_name;
        Real BSIM4Params::*drain;
    };
    static const std::map<std::string, SharedValue> source_and_drain = {
        {"aigsd", {"aigs", &BSIM4Params::aigs, "aigd", &BSIM4Params::aigd}},
        {"bigsd", {"bigs", &BSIM4Params::bigs, "bigd", &BSIM4Params::bigd}},
        {"cigsd", {"cigs", &BSIM4Params::cigs, "cigd", &BSIM4Params::cigd}},
    };

    // A term LP, WP or PP of a parameter P, with the unit of P
    auto add_binning_terms = [&](const std::string& key, Real value) {
        using P = BSIM4Params;
        const std::string base = key.substr(1);
        if (std::string_view("lwp").find(key[0]) == std::string_view::npos || !can_be_binned(base)) return false;
        auto add = [&](Real P::* parameter, Real term) { bsim4_params.binning.push_back({parameter, key[0], term}); };
        auto given = [&](const std::string& name) { return model_params.contains(name); };

        if (base == "ndep") add(&P::ndep, per_cm3(value, 1e20));
        else if (base == "nsd") add(&P::nsd, per_cm3(value, 1e23));
        else if (base == "ngate") add(&P::ngate, per_cm3(value, 1e23));
        else if (const auto shared = source_and_drain.find(base); shared != source_and_drain.end()) {
            // The terms of AIGSD count, for source and drain, unless the card
            // gives AIGS or AIGD without AIGSD (b4set.c); so do BIGSD's and CIGSD's
            if (!given(base) && (given(shared->second.source_name) || given(shared->second.drain_name))) return false;
            add(shared->second.source, value);
            add(shared->second.drain, value);
        } else {
            for (const auto& [name, both] : source_and_drain) {
                // ... and those of AIGS and AIGD in that case only
                if ((base == both.source_name || base == both.drain_name) &&
                    (given(name) || !(given(both.source_name) || given(both.drain_name)))) return false;
            }
            const auto parameter = card_parameters().at(base);
            add(parameter, value);
            // A term of GISL or KETAC that the card does not give is that of
            // GIDL or KETA (b4set.c)
            for (const auto& [own, other_name, other] : {std::tuple{&P::agidl, "agisl", &P::agisl},
                                                        {&P::bgidl, "bgisl", &P::bgisl},
                                                        {&P::cgidl, "cgisl", &P::cgisl},
                                                        {&P::egidl, "egisl", &P::egisl},
                                                        {&P::rgidl, "rgisl", &P::rgisl},
                                                        {&P::kgidl, "kgisl", &P::kgisl},
                                                        {&P::fgidl, "fgisl", &P::fgisl},
                                                        {&P::keta, "ketac", &P::ketac}}) {
                if (parameter == own && !given(key[0] + std::string(other_name))) add(other, value);
            }
        }
        return true;
    };

    for (const auto& [key, value] : model_params) {
        if (const auto it = card_parameters().find(key); it != card_parameters().end()) {
            bsim4_params.*it->second = value;
        }
        else if (key == "ndep" || key == "nch") bsim4_params.ndep = per_cm3(value, 1e20);  // two names of one
        else if (key == "nsd") bsim4_params.nsd = per_cm3(value, 1e23);
        else if (key == "ngate") bsim4_params.ngate = per_cm3(value, 1e23);
        else if (key == "tnom") bsim4_params.tnom = core::celsius_to_kelvin(value);
        else if (key == "idovvds" || key == "idovvdsc") bsim4_params.idovvdsc = value;
        // Instance parameters on the card; the element line overrides them
        // RGEOMOD is instance-only (BSIM4 appendix A).
        else if (key != "rgeomod" && set_bsim4_instance_parameter(bsim4_params, key, value)) {}
        // Model selection flags
        else if (key == "mobmod") bsim4_params.mobmod = static_cast<int>(value);
        else if (key == "rdsmod" && (value == 0.0 || value == 1.0)) bsim4_params.rdsmod = static_cast<int>(value);
        else if (key == "cvchargemod") bsim4_params.cvchargemod = static_cast<int>(value);
        else if (key == "capmod") bsim4_params.capmod = static_cast<int>(value);
        else if (key == "tempmod" && value >= 0.0 && value <= 3.0 && value == std::trunc(value))
            bsim4_params.tempmod = static_cast<int>(value);
        else if (key == "diomod" && (value == 0.0 || value == 1.0 || value == 2.0))
            bsim4_params.diomod = static_cast<int>(value);
        else if (key == "fnoimod" && (value == 0.0 || value == 1.0)) bsim4_params.fnoimod = static_cast<int>(value);
        else if (key == "tnoimod" && (value == 0.0 || value == 1.0 || value == 2.0)) bsim4_params.tnoimod = static_cast<int>(value);
        else if (key == "permod") bsim4_params.permod = static_cast<int>(value);
        else if (key == "gidlmod") bsim4_params.gidlmod = static_cast<int>(value);
        else if (key == "igbmod") bsim4_params.igbmod = static_cast<int>(value);
        else if (key == "igcmod") bsim4_params.igcmod = static_cast<int>(value);
        else if (source_and_drain.contains(key) || key == "dlcig" || key == "dlcigd") {}  // below
        else if (key == "dtox") {}  // below
        else if (key == "paramchk") bsim4_params.paramchk = value == 1.0;
        // Effects that the model does not compute, switched off
        else if (key == "mtrlmod" && (value == 0.0 || value == 1.0)) {}  // read above
        else if (key == "mtrlcompatmod" && (value == 0.0 || (value == 1.0 && new_materials)))
            bsim4_params.mtrlcompatmod = static_cast<int>(value);
        else if (const auto it = material_parameters().find(key); new_materials && it != material_parameters().end()) {
            bsim4_params.*it->second = value;
        }
        else if (key == "wpemod" && (value == 0.0 || value == 1.0)) bsim4_params.wpemod = static_cast<int>(value);
        else if (key == "binunit") bsim4_params.binunit = static_cast<int>(value);
        // The size that a card is for: the element line's choice among cards
        else if (key == "lmin" || key == "lmax" || key == "wmin" || key == "wmax") {}
        else if (add_binning_terms(key, value)) {}
        // Every other name is not used and is named in a warning, also the
        // names of effects that the model does not compute
        else if (key != "level" && unused) {
            unused->push_back(key);
        }
    }

    // The card's own values select these, not those with the binning terms (b4ld.c)
    bsim4_params.velocity_overshoot = bsim4_params.lambda > 0.0;
    bsim4_params.source_velocity_limit = model_params.contains("vtl") && bsim4_params.vtl > 0.0;

    // TOXE = TOXP + DTOX (BSIM4 manual, section 1.2): of TOXE and TOXP the one
    // that the card leaves out follows from the other (b4temp.c)
    const auto dtox = model_params.find("dtox");
    if (new_materials) {
        read_equivalent_oxide(bsim4_params, model_params, unused);
    } else if (dtox != model_params.end()) {
        if (toxe_given && !toxp_given) {
            bsim4_params.toxp = bsim4_params.toxe - dtox->second;
        } else if (toxp_given && !toxe_given) {
            bsim4_params.toxe = bsim4_params.toxp + dtox->second;
        } else if (std::abs(bsim4_params.toxe - bsim4_params.toxp - dtox->second) > 1e-15 * bsim4_params.toxe && unused) {
            unused->push_back("dtox");
        }
    } else if (toxp_given && !toxe_given) {
        bsim4_params.toxe = bsim4_params.toxp;
    }

    // UA, UC and UC1 that the card does not give take the defaults of its
    // MOBMOD (BSIM4 manual, appendix A; the BSIM4 4.8.3 code): UC and UC1
    // are per volt for MOBMOD 1 and 5 and in m/V^2 otherwise, and UA is
    // 1.0e-15 m/V for MOBMOD 2 and 6 and 1.0e-9 m/V otherwise.
    // A selector out of its range is 0 (b4set.c).
    if (bsim4_params.mobmod < 0 || bsim4_params.mobmod > 6) {
        spdlog::warn("BSIM4 model {}: MOBMOD {} is not one of 0 to 6; 0 is used", model_name, bsim4_params.mobmod);
        bsim4_params.mobmod = 0;
    }
    const int mobmod = bsim4_params.mobmod;
    const bool uc_per_volt = mobmod == 1 || mobmod == 5;
    if (model_params.count("ua") == 0) {
        bsim4_params.ua = (mobmod == 2 || mobmod == 6) ? 1.0e-15 : 1.0e-9;
    }
    if (model_params.count("uc") == 0) {
        bsim4_params.uc = uc_per_volt ? -0.0465 : -0.0465e-9;
    }
    if (model_params.count("uc1") == 0) {
        bsim4_params.uc1 = uc_per_volt ? -0.056 : -0.056e-9;
    }

    // DSUB that the card does not give takes the value of DROUT, as in the
    // BSIM4 4.8.3 code (b4set.c)
    if (model_params.count("dsub") == 0) {
        bsim4_params.dsub = bsim4_params.drout;
    }

    // The junctions: each drain parameter that the card does not give takes
    // the value of its source parameter (ngspice-47 does so: a card with
    // only CJS, MJS and PBS gives the drain junction the same capacitance)
    struct Junction {
        const char* source_key;
        Real BSIM4Params::*source;
        const char* drain_key;
        Real BSIM4Params::*drain;
        Real BSIM4Params::*source_default = nullptr;
    };
    static const Junction junctions[] = {
        {"jss", &BSIM4Params::jss, "jsd", &BSIM4Params::jsd},
        {"jsws", &BSIM4Params::jsws, "jswd", &BSIM4Params::jswd},
        {"jswgs", &BSIM4Params::jswgs, "jswgd", &BSIM4Params::jswgd},
        {"njs", &BSIM4Params::njs, "njd", &BSIM4Params::njd},
        {"xtis", &BSIM4Params::xtis, "xtid", &BSIM4Params::xtid},
        {"bvs", &BSIM4Params::bvs, "bvd", &BSIM4Params::bvd},
        {"xjbvs", &BSIM4Params::xjbvs, "xjbvd", &BSIM4Params::xjbvd},
        {"ijthsrev", &BSIM4Params::ijthsrev, "ijthdrev", &BSIM4Params::ijthdrev},
        {"ijthsfwd", &BSIM4Params::ijthsfwd, "ijthdfwd", &BSIM4Params::ijthdfwd},
        {"jtss", &BSIM4Params::jtss, "jtsd", &BSIM4Params::jtsd},
        {"jtssws", &BSIM4Params::jtssws, "jtsswd", &BSIM4Params::jtsswd},
        {"jtsswgs", &BSIM4Params::jtsswgs, "jtsswgd", &BSIM4Params::jtsswgd},
        {"njts", &BSIM4Params::njts, "njtsd", &BSIM4Params::njtsd},
        {"njtssw", &BSIM4Params::njtssw, "njtsswd", &BSIM4Params::njtsswd},
        {"njtsswg", &BSIM4Params::njtsswg, "njtsswgd", &BSIM4Params::njtsswgd},
        {"vtss", &BSIM4Params::vtss, "vtsd", &BSIM4Params::vtsd},
        {"vtssws", &BSIM4Params::vtssws, "vtsswd", &BSIM4Params::vtsswd},
        {"vtsswgs", &BSIM4Params::vtsswgs, "vtsswgd", &BSIM4Params::vtsswgd},
        {"xtss", &BSIM4Params::xtss, "xtsd", &BSIM4Params::xtsd},
        {"xtssws", &BSIM4Params::xtssws, "xtsswd", &BSIM4Params::xtsswd},
        {"xtsswgs", &BSIM4Params::xtsswgs, "xtsswgd", &BSIM4Params::xtsswgd},
        {"tnjts", &BSIM4Params::tnjts, "tnjtsd", &BSIM4Params::tnjtsd},
        {"tnjtssw", &BSIM4Params::tnjtssw, "tnjtsswd", &BSIM4Params::tnjtsswd},
        {"tnjtsswg", &BSIM4Params::tnjtsswg, "tnjtsswgd", &BSIM4Params::tnjtsswgd},
        {"cjs", &BSIM4Params::cjs, "cjd", &BSIM4Params::cjd},
        {"mjs", &BSIM4Params::mjs, "mjd", &BSIM4Params::mjd},
        {"pbs", &BSIM4Params::pbs, "pbd", &BSIM4Params::pbd},
        {"cjsws", &BSIM4Params::cjsws, "cjswd", &BSIM4Params::cjswd},
        {"mjsws", &BSIM4Params::mjsws, "mjswd", &BSIM4Params::mjswd},
        {"pbsws", &BSIM4Params::pbsws, "pbswd", &BSIM4Params::pbswd},
        {"cjswgs", &BSIM4Params::cjswgs, "cjswgd", &BSIM4Params::cjswgd, &BSIM4Params::cjsws},
        {"mjswgs", &BSIM4Params::mjswgs, "mjswgd", &BSIM4Params::mjswgd, &BSIM4Params::mjsws},
        {"pbswgs", &BSIM4Params::pbswgs, "pbswgd", &BSIM4Params::pbswgd, &BSIM4Params::pbsws},
    };
    for (const auto& j : junctions) {
        // Appendix A: the source gate-edge values default to the source
        // isolation-edge values, before the drain inherits the source.
        if (auto it = model_params.find(j.source_key); it != model_params.end()) {
            bsim4_params.*j.source = it->second;
        } else if (j.source_default) {
            bsim4_params.*j.source = bsim4_params.*j.source_default;
        }
        if (auto it = model_params.find(j.drain_key); it != model_params.end()) {
            bsim4_params.*j.drain = it->second;
        } else {
            bsim4_params.*j.drain = bsim4_params.*j.source;
        }
        // Read here, so not among the names the card gives in vain
        if (unused) {
            std::erase_if(*unused, [&](const std::string& name) {
                return name == j.source_key || name == j.drain_key;
            });
        }
    }

    const Real target_bsim4_version = 4.83;
    if (!version.empty()) {
        // The VERSION of a card is text: 4.8.3 is the version followed, and
        // so is the number 4.83 (BSIM4Params::version), as before; anything
        // else is named with the text as written (4.8.1, not 4.8)
        bool followed = version == "4.8.3";
        try {
            const Real number = util::parse_value_with_unit(version);
            bsim4_params.version = number;
            followed = followed || std::abs(number - target_bsim4_version) <= 1e-3;
        } catch (const std::runtime_error&) {
            // not a number, such as 4.8.1
        }
        if (!followed) {
            spdlog::warn("BSIM4 model {} targets version {}; KirimaSpice currently follows 4.8.3. "
                         "Results may differ.",
                         model_name, version);
        }
    } else if (bsim4_params.version <= 0.0) {
        spdlog::warn("BSIM4 model {} declared non-positive version {:.3f}; defaulting to {:.2f}",
                     model_name, bsim4_params.version, target_bsim4_version);
        bsim4_params.version = target_bsim4_version;
    } else if (std::abs(bsim4_params.version - target_bsim4_version) > 1e-3) {
        spdlog::warn("BSIM4 model {} targets version {:.3f}; KirimaSpice currently follows {:.2f}. Results may differ.",
                     model_name, bsim4_params.version, target_bsim4_version);
    }

    // The gate tunnelling current: as in the BSIM4 4.8.3 code (b4set.c,
    // b4temp.c), a selector out of its range is 0, DLCIG defaults to LINT and
    // DLCIGD to DLCIG, and a negative length of an overlap is 0.
    for (const auto& [name, selector, last] : {std::tuple{"IGCMOD", &BSIM4Params::igcmod, 2},
                                               std::tuple{"IGBMOD", &BSIM4Params::igbmod, 1}}) {
        if (bsim4_params.*selector < 0 || bsim4_params.*selector > last) {
            spdlog::warn("BSIM4 model {}: {} {} is not one of 0 to {}; 0 is used", model_name, name,
                         bsim4_params.*selector, last);
            bsim4_params.*selector = 0;
        }
    }
    for (const auto& [name, shared] : source_and_drain) {
        if (const auto it = model_params.find(name); it != model_params.end()) {
            bsim4_params.*shared.source = bsim4_params.*shared.drain = it->second;
        }
    }
    auto overlap_length = [&](const char* name, Real fallback) {
        const auto it = model_params.find(name);
        const Real length = it != model_params.end() ? it->second : fallback;
        if (length < 0.0 && bsim4_params.igcmod != 0) {
            spdlog::warn("BSIM4 model {}: {}={}{} is negative; 0 is used", model_name, name, length,
                         it != model_params.end() ? "" : " (the value of LINT)");
        }
        return std::max(length, 0.0);
    };
    bsim4_params.dlcig = overlap_length("dlcig", bsim4_params.lint);
    bsim4_params.dlcigd = overlap_length("dlcigd", bsim4_params.dlcig);

    // A U0 above 1 on the card is in cm^2/Vs (the BSIM4 4.8.3 code divides
    // it by 1e4)
    if (bsim4_params.u0_given && bsim4_params.u0 > 1.0) {
        Real original_u0 = bsim4_params.u0;
        bsim4_params.u0 *= 1e-4;
        for (auto& term : bsim4_params.binning) {
            if (term.parameter == &BSIM4Params::u0) term.value *= 1e-4;
        }
        spdlog::warn("BSIM4 model {}: u0={} interpreted as cm^2/Vs. Converted to {:.3e} m^2/Vs (×1e-4).",
                     model_name, original_u0, bsim4_params.u0);
    }

    if (bsim4_params.gidlclamp >= 0.0) {
        spdlog::warn("BSIM4 model {}: gidlclamp={} must be negative. Resetting to -1e-5.",
                     model_name, bsim4_params.gidlclamp);
        bsim4_params.gidlclamp = -1e-5;
    }
    if (bsim4_params.idovvdsc <= 0.0) {
        spdlog::warn("BSIM4 model {}: idovvdsc={} must be positive. Resetting to 1e-9.",
                     model_name, bsim4_params.idovvdsc);
        bsim4_params.idovvdsc = 1e-9;
    }

    return bsim4_params;
}

} // namespace kirimaspice::devices
