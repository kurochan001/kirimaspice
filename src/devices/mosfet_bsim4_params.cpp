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
#include "kirimaspice/core/constants.hpp"
#include "kirimaspice/core/device_utils.hpp"
#include "kirimaspice/util/units.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <tuple>
#include <spdlog/spdlog.h>

namespace kirimaspice::devices {

static constexpr Real qElectron = kBsim4Charge;
static constexpr Real epsSi = kBsim4EpsSi;
static constexpr Real eps0 = kBsim4Eps0;

namespace {

// Intrinsic silicon density for the default material model, in cm^-3.
Real intrinsic_density(Real T) {
    const Real vt = bsim4_thermal_voltage(T);
    return 1.45e10 * std::pow(T / 300.15, 1.5) *
           std::exp(21.5565981 - core::silicon_band_gap(T) / (2.0 * vt));
}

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
        const Real exponent = core::silicon_band_gap(tnom) / vt * temperature_ratio * density_exponent;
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

    const Real energy = core::silicon_band_gap(tnom) / bsim4_thermal_voltage(tnom)
                      - core::silicon_band_gap(temperature) / vt;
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

Real BSIM4Params::saturation_velocity(Real temperature) const {
    // BSIM4 4.8.3, section 13.3. Modes 1–3 use AT per kelvin.
    if (uses_nondefault_temperature_model()) {
        const Real velocity = vsat * (1.0 - at * (temperature - tnom));
        if (!(velocity > 0.0) || !std::isfinite(velocity)) {
            throw std::domain_error("BSIM4 TEMPMOD=" + std::to_string(tempmod) +
                                    " requires positive finite VSAT at the operating temperature");
        }
        return velocity;
    }
    return std::max(vsat - at * (temperature / tnom - 1.0), 1e4);
}

Real BSIM4Params::diffusion_flat_band() const {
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

void BSIM4Params::compute_derived_params(Real temp) {
    if (pdits < 0.0 || pditsl < 0.0) {
        throw std::domain_error("BSIM4 PDITS and PDITSL must be nonnegative");
    }
    const Real T = (temp > 0) ? temp : tnom;
    const Real Vt = bsim4_thermal_voltage(T);  // Thermal voltage at operating temperature
    const Real Vtm0 = bsim4_thermal_voltage(tnom);  // Thermal voltage at NOMINAL temperature (for phi/vbi)
    // The intrinsic carrier density at TNOM, which phi and Vbi take [cm^-3]
    const Real ni = intrinsic_density(tnom);

    // U0, EU and UCS that the card does not give take the defaults of its TYPE
    // (BSIM4 manual, appendix A; the BSIM4 4.8.3 code): U0 = 0.067 m^2/Vs and
    // EU = UCS = 1.67 for NMOS, 0.025 m^2/Vs and 1.0 for PMOS
    if (!u0_given) {
        u0 = (type > 0.0) ? 0.067 : 0.025;
    }
    if (!eu_given) {
        eu = (type > 0.0) ? 1.67 : 1.0;
    }
    if (!ucs_given) {
        ucs = (type > 0.0) ? 1.67 : 1.0;
    }
    // A negative exponent is 0 (b4temp.c)
    eu = std::max(eu, 0.0);
    ucs = std::max(ucs, 0.0);

    // ngspice compatibility: if toxm is not specified (<=0), use toxe
    // From ngspice b4ld.c: if (model->BSIM4toxm <= 0.0) model->BSIM4toxm = model->BSIM4toxe;
    if (toxm <= 0.0) {
        toxm = toxe;
        spdlog::debug("BSIM4: toxm not specified, using toxm = toxe = {:.6e} m", toxm);
    }

    // ngspice compatibility: if toxp is not specified (<=0), use toxe
    // From ngspice b4temp.c: if (model->BSIM4toxp <= 0.0) model->BSIM4toxp = model->BSIM4toxe;
    // This is critical for Coxeff quantum correction (Tcen calculation uses toxp)
    if (toxp <= 0.0) {
        toxp = toxe;
        spdlog::debug("BSIM4: toxp not specified, using toxp = toxe = {:.6e} m", toxp);
    }

    // DEBUG: Print input parameters
    spdlog::debug("BSIM4Params::compute_derived_params:");
    spdlog::debug("  ndep = {:.6e} cm⁻³", ndep);
    spdlog::debug("  toxe = {:.6e} m", toxe);
    spdlog::debug("  toxm = {:.6e} m", toxm);
    spdlog::debug("  toxp = {:.6e} m", toxp);
    spdlog::debug("  xj   = {:.6e} m", xj);
    spdlog::debug("  T    = {:.3f} K", T);
    spdlog::debug("  Vt   = {:.6e} V", Vt);

    // =========================================================================
    // Poly Depletion Correction (phin)
    // =========================================================================
    // BSIM4.8.3: phin is a MODEL PARAMETER (not calculated from ngate)
    // ngspice b4temp.c uses: pParam->BSIM4phin = model->BSIM4phin + size scalings
    // The default value is 0.0 (set in mosfet_bsim4_params.hpp)
    // NOTE: Previous incorrect implementation computed phin from ngate, causing
    // phi to be wrong (~0.2V instead of ~0.82V) which cascaded to incorrect
    // Xdep0, lt1, Theta0, and Delt_vth values.
    spdlog::debug("BSIM4: phin = {:.6e} V (model parameter, default=0)", phin);

    // Calculate surface potential phi
    // BSIM4.8.3 formula (from ngspice b4temp.c line 1300-1301):
    // phi = Vtm0 * log(ndep / ni) + phin + 0.4
    // NOTE: ndep is stored in cm⁻³ (as parsed from NCH parameter)
    // NOTE: This differs from the textbook formula (2*Vt*ln(NA/ni)) due to BSIM4-specific extensions
    // Surface potential phi (include phin per ngspice)
    // phi = Vtm0 * log(ndep / ni) + phin + 0.4
    if (ndep > 0.0) {
        phi = Vtm0 * std::log(ndep / ni) + phin + 0.4;
        sqrtPhi = std::sqrt(std::max(phi, 0.01));  // Guard against negative/zero phi
        spdlog::debug("  phi = Vtm0*ln(ndep/ni)+phin+0.4 = {:.6e} V (phin={:.3e})", phi, phin);
        spdlog::debug("  sqrtPhi = {:.6e}", sqrtPhi);
    } else {
        spdlog::warn("BSIM4: ndep <= 0, using default phi = 0.7V");
        phi = 0.7;
        sqrtPhi = std::sqrt(phi);
    }

    // Calculate zero-bias depletion depth Xdep0
    // Xdep0 = sqrt(2 * epsSi / (q * ndep)) * sqrtPhi
    // NOTE: ndep must be converted from cm⁻³ to m⁻³ for this formula
    if (ndep > 0.0) {
        const Real ndep_m3 = ndep * 1e6;  // Convert from cm⁻³ to m⁻³
        const Real term1 = 2.0 * epsSi;
        const Real term2 = qElectron * ndep_m3;
        const Real ratio = term1 / term2;
        const Real sqrt_ratio = std::sqrt(ratio);
        Xdep0 = sqrt_ratio * sqrtPhi;
        spdlog::debug("  Xdep0 calculation:");
        spdlog::debug("    ndep_m3 = {:.6e} m⁻³", ndep_m3);
        spdlog::debug("    2*epsSi = {:.6e}", term1);
        spdlog::debug("    q*ndep_m3 = {:.6e}", term2);
        spdlog::debug("    ratio = {:.6e}", ratio);
        spdlog::debug("    sqrt(ratio) = {:.6e}", sqrt_ratio);
        spdlog::debug("    Xdep0 = sqrt(ratio)*sqrtPhi = {:.6e} m", Xdep0);
    } else {
        Xdep0 = 1e-7;  // Default fallback
        spdlog::warn("BSIM4: Using default Xdep0 = 1e-7 m");
    }

    // factor1 uses model epsrox (supports high-k)
    if (toxe > 0.0) {
        const Real epsrox_model = epsrox;  // relative permittivity from params
        const Real eps_ratio = epsSi / (epsrox_model * eps0);
        factor1 = std::sqrt(std::max(eps_ratio, 1e-12) * toxe);
        spdlog::trace("BSIM4: factor1 = sqrt((epsSi/(epsrox*eps0))*toxe) = {:.6e}", factor1);
    } else {
        factor1 = 1.0;
        spdlog::warn("BSIM4: toxe <= 0, using default factor1 = 1.0");
    }

    // litl, the characteristic length of channel-length modulation and of
    // the substrate current (BSIM4 manual, eq. 5.40):
    // sqrt(epsSi TOXE XJ / EPSROX), with epsSi/3.9 written as 3, as in the
    // BSIM4 4.8.3 code: sqrt(3 * 3.9 / EPSROX * XJ * TOXE)
    litl = std::sqrt(3.0 * 3.9 / std::max(epsrox, 1e-12) * xj * toxe);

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
    } else if (toxe > 0.0) {
        const Real coxe = epsrox * eps0 / toxe;
        Real vbx_eff = vbx_given ? vbx : phi - 7.7348e-4 * ndep * xt * xt;
        if (vbx_eff > 0.0) {
            vbx_eff = -vbx_eff;
        }
        const Real vbm_eff = (vbm > 0.0) ? -vbm : vbm;
        const Real g1 = gamma1_given ? gamma1 : 5.753e-12 * std::sqrt(ndep) / coxe;
        const Real g2 = gamma2_given ? gamma2 : 5.753e-12 * std::sqrt(nsub) / coxe;
        const Real t0 = g1 - g2;
        const Real t1 = std::sqrt(phi - vbx_eff) - sqrtPhi;
        const Real t2 = std::sqrt(phi * (phi - vbm_eff)) - phi;
        k2 = t0 * t1 / (2.0 * t2 + vbm_eff);
        k1 = g2 - 2.0 * k2 * std::sqrt(phi - vbm_eff);
    }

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

    // Calculate k1ox (oxide-thickness corrected body-effect coefficient)
    // From ngspice b4temp.c line 1516-1517:
    //   pParam->BSIM4k1ox = pParam->BSIM4k1 * toxe / model->BSIM4toxm;
    spdlog::debug("BSIM4: k1ox calculation inputs:");
    spdlog::debug("  k1   = {:.6e}", k1);
    spdlog::debug("  toxe = {:.6e} m", toxe);
    spdlog::debug("  toxm = {:.6e} m", toxm);
    if (toxm > 0.0) {
        k1ox = k1 * toxe / toxm;
        spdlog::debug("BSIM4: k1ox = k1 * toxe / toxm = {:.6e} * {:.6e} / {:.6e} = {:.6e}",
                      k1, toxe, toxm, k1ox);
    } else {
        k1ox = k1;  // Fallback if toxm is zero
        spdlog::warn("BSIM4: toxm <= 0, using k1ox = k1 = {:.6e}", k1ox);
    }

    // Calculate k2ox (oxide-thickness corrected k2 coefficient)
    // From ngspice b4temp.c: similar to k1ox calculation
    //   pParam->BSIM4k2ox = pParam->BSIM4k2 * toxe / model->BSIM4toxm;
    spdlog::debug("BSIM4: k2ox calculation inputs:");
    spdlog::debug("  k2   = {:.6e}", k2);
    spdlog::debug("  toxe = {:.6e} m", toxe);
    spdlog::debug("  toxm = {:.6e} m", toxm);
    if (toxm > 0.0) {
        k2ox = k2 * toxe / toxm;
        spdlog::debug("BSIM4: k2ox = k2 * toxe / toxm = {:.6e} * {:.6e} / {:.6e} = {:.6e}",
                      k2, toxe, toxm, k2ox);
    } else {
        k2ox = k2;  // Fallback if toxm is zero
        spdlog::warn("BSIM4: toxm <= 0, using k2ox = k2 = {:.6e}", k2ox);
    }

    // Calculate theta0vb0 (DIBL coefficient at Vbs=0)
    // From ngspice b4temp.c lines 1519-1529:
    //   tmp = sqrt(epssub / (epsrox * EPS0) * toxe * pParam->BSIM4Xdep0);
    //   T0 = pParam->BSIM4dsub * pParam->BSIM4leff / tmp;
    //   if (T0 < EXP_THRESHOLD) {
    //       T1 = exp(T0);
    //       T2 = T1 - 1.0;
    //       T3 = T2 * T2;
    //       T4 = T3 + 2.0 * T1 * MIN_EXP;
    //       pParam->BSIM4theta0vb0 = T1 / T4;
    //   }
    // ===================================================================
    // theta0vb0 moved to instance-specific calculation
    // ===================================================================
    // theta0vb0 is now calculated in MOSFET_BSIM4_N/P constructors
    // because it depends on the device's effective channel length (leff),
    // which varies per device instance.
    // Reference: ngspice b4temp.c, BSIM4temp() function
    //
    // OLD MODEL-LEVEL CALCULATION (REMOVED):
    // if (Xdep0 > 0.0 && factor1 > 0.0) {
    //     const Real tmp = factor1 * std::sqrt(Xdep0);
    //     const Real T0 = dsub * leff / tmp;
    //     theta0vb0 = exp(T0) / ((exp(T0) - 1)^2 + 2*exp(T0)*MIN_EXP);
    // }
    //
    // This was causing a critical bug where all devices shared the same
    // theta0vb0 value calculated with a hardcoded leff=45nm, resulting in
    // incorrect DIBL modeling and V(col) errors (~79.8% deviation from ngspice).
    // ===================================================================

    // Calculate vbi (built-in voltage)
    // From ngspice b4temp.c line 1316:
    //   pParam->BSIM4vbi = Vtm0 * log(pParam->BSIM4nsd * pParam->BSIM4ndep / (ni * ni));
    // Note: ndep is stored in cm⁻³, nsd defaults to 1e20 cm⁻³
    // CRITICAL FIX: Use Vtm0 (nominal temp) not Vt (operating temp)
    if (ndep > 0.0 && nsd > 0.0) {
        vbi = Vtm0 * std::log(nsd * ndep / (ni * ni));
        spdlog::debug("BSIM4: vbi = Vtm0 * log(nsd * ndep / (ni * ni))");
        spdlog::debug("  Vtm0 = {:.6e} V", Vtm0);
        spdlog::debug("  nsd  = {:.6e} cm⁻³", nsd);
        spdlog::debug("  ndep = {:.6e} cm⁻³", ndep);
        spdlog::debug("  ni   = {:.6e} cm⁻³", ni);
        spdlog::debug("  vbi  = {:.6e} V", vbi);
    } else {
        vbi = 0.7;  // Default value
        spdlog::warn("BSIM4: Cannot calculate vbi (ndep or nsd <= 0), using default vbi = {:.3f}V", vbi);
    }

    // Calculate other derived parameters (Cox) using model epsrox (for high-k dielectrics)
    if (toxe > 0.0) {
        const Real cox = epsrox * eps0 / toxe;  // Oxide capacitance per area [F/m²]
        spdlog::trace("BSIM4: Cox = epsrox*eps0/toxe = {:.6e} F/m² (epsrox={:.3f})", cox, epsrox);
    }

    // Quantum Correction Parameters (Coxeff support)

    // Step 1: VTH0 from the flat-band voltage when the card does not give it
    // (see vth0_given): ngspice-47's current for a card without parameters
    // is that of this VTH0 (run 2026-11-21). Then the flat-band voltage,
    // the card's or TYPE * VTH0 - phi - K1 sqrt(phi) (BSIM4 4.8.3
    // b4temp.c), with VTH0 signed as on the card
    if (!vth0_given) {
        vth0 = type * (vfb + phi + k1 * sqrtPhi);
    }
    const Real vfb = vfb_given ? this->vfb : type * vth0 - phi - k1 * sqrtPhi;
    poly_onset = vfb + phi;

    // Step 2: Calculate vtfbphi2 (ENABLED)
    // Formula from ngspice b4temp.c lines 1786-1788:
    // T3 = type * vth0 - vfb - phi;
    // vtfbphi2 = 4.0 * T3;
    // if (vtfbphi2 < 0.0) vtfbphi2 = 0.0;
    const Real T3 = type * vth0 - vfb - phi;
    // vtfbphi1, the field term of MOBMOD 2: 2 T3 for NMOS, 2.5 T3 for PMOS,
    // not below 0 (b4temp.c)
    vtfbphi1 = std::max((type > 0.0 ? 2.0 : 2.5) * T3, 0.0);
    vtfbphi2 = 4.0 * T3;
    if (vtfbphi2 < 0.0) {
        vtfbphi2 = 0.0;
        spdlog::debug("BSIM4: vtfbphi2 clamped to 0 (T3={:.6e} was negative)", T3);
    }

    spdlog::trace("BSIM4 vtfbphi2 calculation:");
    spdlog::trace("  vfb  = {:.6e} V", vfb);
    spdlog::trace("  phi  = {:.6e} V", phi);
    spdlog::trace("  vth0 = {:.6e} V", vth0);
    spdlog::trace("  type = {:.1f}", type);
    spdlog::trace("  vtfbphi2 = 4.0 * ({:.1f} * {:.6e} - {:.6e} - {:.6e}) = {:.6e} V",
                  type, vth0, vfb, phi, vtfbphi2);

    // Step 3: the substrate is silicon (MTRLMOD=0)
    epssub = epsSi;

    // Step 4: Calculate physical oxide capacitance (coxp) based on toxp
    // coxp = epsrox * eps0 / toxp
    if (toxp > 0.0) {
        coxp = epsrox * eps0 / toxp;
    } else {
        // Fallback to toxe if toxp is not set
        coxp = epsrox * eps0 / toxe;
        spdlog::trace("BSIM4: toxp not set, using toxe for coxp calculation");
    }

    spdlog::trace("BSIM4 Quantum Correction Params:");
    spdlog::trace("  vfb      = {:.6e} V", vfb);
    spdlog::trace("  vtfbphi2 = {:.6e} V", vtfbphi2);
    spdlog::trace("  epssub   = {:.6e} F/m", epssub);
    spdlog::trace("  coxp     = {:.6e} F/m²", coxp);

    // theta0vb0 is now instance-specific, not model-level
    spdlog::debug("BSIM4 derived params: phi={:.3f}V, sqrtPhi={:.3f}, Xdep0={:.3e}m, factor1={:.3e}, k1ox={:.3f}, vbi={:.3f}V (theta0vb0 now per-instance)",
                  phi, sqrtPhi, Xdep0, factor1, k1ox, vbi);
}


bool set_bsim4_instance_parameter(BSIM4Params& p, const std::string& key, Real value) {
    if (key == "w") p.w = value;
    else if (key == "l") p.l = value;
    else if (key == "nf") p.nf = value;
    else if (key == "min") p.min = value;
    else if (key == "rgatemod" && value >= 0.0 && value <= 3.0 && value == std::trunc(value))
        p.rgatemod = static_cast<int>(value);
    else if (key == "rgeomod" && value >= 0.0 && value <= 8.0 && value == std::trunc(value))
        p.rgeomod = static_cast<int>(value);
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
    else return false;
    return true;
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
    bsim4_params.vth0_given = model_params.count("vth0") > 0 || model_params.count("vto") > 0;
    bsim4_params.vfb_given = model_params.count("vfb") > 0;

    // Dopings are per cm^3. As in the BSIM4 4.8.3 code (b4mpar.c), a value
    // above the largest plausible one is per m^3.
    auto per_cm3 = [](Real doping, Real largest) { return doping > largest ? doping * 1e-6 : doping; };

    // The parameters of the gate tunnelling current
    static const std::map<std::string, Real BSIM4Params::*> gate_tunnelling = {
        {"aigc", &BSIM4Params::aigc}, {"bigc", &BSIM4Params::bigc}, {"cigc", &BSIM4Params::cigc},
        {"aigs", &BSIM4Params::aigs}, {"bigs", &BSIM4Params::bigs}, {"cigs", &BSIM4Params::cigs},
        {"aigd", &BSIM4Params::aigd}, {"bigd", &BSIM4Params::bigd}, {"cigd", &BSIM4Params::cigd},
        {"aigbacc", &BSIM4Params::aigbacc}, {"bigbacc", &BSIM4Params::bigbacc},
        {"cigbacc", &BSIM4Params::cigbacc}, {"nigbacc", &BSIM4Params::nigbacc},
        {"aigbinv", &BSIM4Params::aigbinv}, {"bigbinv", &BSIM4Params::bigbinv},
        {"cigbinv", &BSIM4Params::cigbinv}, {"eigbinv", &BSIM4Params::eigbinv},
        {"nigbinv", &BSIM4Params::nigbinv}, {"nigc", &BSIM4Params::nigc},
        {"poxedge", &BSIM4Params::poxedge}, {"pigcd", &BSIM4Params::pigcd},
        {"ntox", &BSIM4Params::ntox}, {"toxref", &BSIM4Params::toxref},
        {"vfbsdoff", &BSIM4Params::vfbsdoff}, {"tvfbsdoff", &BSIM4Params::tvfbsdoff},
    };
    // A value for source and drain together goes before their own values, as
    // in the BSIM4 4.8.3 code (b4set.c)
    struct SharedValue {
        Real BSIM4Params::*source;
        Real BSIM4Params::*drain;
    };
    static const std::map<std::string, SharedValue> source_and_drain = {
        {"aigsd", {&BSIM4Params::aigs, &BSIM4Params::aigd}},
        {"bigsd", {&BSIM4Params::bigs, &BSIM4Params::bigd}},
        {"cigsd", {&BSIM4Params::cigs, &BSIM4Params::cigd}},
    };

    for (const auto& [key, value] : model_params) {
        // Process Parameters
        if (key == "version") bsim4_params.version = value;
        else if (key == "tox") bsim4_params.toxe = value;  // TOX is alias for TOXE in BSIM4
        else if (key == "toxe") bsim4_params.toxe = value;
        else if (key == "toxp") bsim4_params.toxp = value;
        else if (key == "toxm") bsim4_params.toxm = value;
        else if (key == "dtox") bsim4_params.dtox = value;
        else if (key == "epsrox") bsim4_params.epsrox = value;
        else if (key == "eot") bsim4_params.eot = value;
        else if (key == "vddeot") bsim4_params.vddeot = value;
        else if (key == "tempeot") bsim4_params.tempeot = value;
        else if (key == "leffeot") bsim4_params.leffeot = value;
        else if (key == "weffeot") bsim4_params.weffeot = value;
        else if (key == "phieot") bsim4_params.phieot = value;
        else if (key == "ados") bsim4_params.ados = value;
        else if (key == "bdos") bsim4_params.bdos = value;
        else if (key == "cdsc") bsim4_params.cdsc = value;
        else if (key == "cdscb") bsim4_params.cdscb = value;
        else if (key == "cdscd") bsim4_params.cdscd = value;
        else if (key == "cit") bsim4_params.cit = value;
        else if (key == "nfactor") bsim4_params.nfactor = value;
        else if (key == "tnfactor") bsim4_params.tnfactor = value;
        else if (key == "xj") bsim4_params.xj = value;
        else if (key == "vsat") bsim4_params.vsat = value;
        else if (key == "at") bsim4_params.at = value;
        else if (key == "a0") bsim4_params.a0 = value;
        else if (key == "ags") bsim4_params.ags = value;
        else if (key == "a1") bsim4_params.a1 = value;
        else if (key == "a2") bsim4_params.a2 = value;
        else if (key == "keta") bsim4_params.keta = value;
        else if (key == "nsub") bsim4_params.nsub = value;
        else if (key == "ndep") bsim4_params.ndep = per_cm3(value, 1e20);
        else if (key == "nch") bsim4_params.ndep = per_cm3(value, 1e20);  // NCH is alias for NDEP in BSIM4
        else if (key == "nsd") bsim4_params.nsd = per_cm3(value, 1e23);
        else if (key == "phi") bsim4_params.phi = value;
        else if (key == "phin") bsim4_params.phin = value;
        else if (key == "gamma1") bsim4_params.gamma1 = value;
        else if (key == "gamma2") bsim4_params.gamma2 = value;
        else if (key == "vbx") bsim4_params.vbx = value;
        else if (key == "vbm") bsim4_params.vbm = value;
        else if (key == "xt") bsim4_params.xt = value;
        // Threshold Voltage Parameters
        else if (key == "vth0") bsim4_params.vth0 = value;
        else if (key == "vfb") bsim4_params.vfb = value;
        else if (key == "vto") bsim4_params.vth0 = value;  // Alias
        else if (key == "k1") bsim4_params.k1 = value;
        else if (key == "k2") bsim4_params.k2 = value;
        else if (key == "k3") bsim4_params.k3 = value;
        else if (key == "k3b") bsim4_params.k3b = value;
        else if (key == "w0") bsim4_params.w0 = value;
        else if (key == "dvt0") bsim4_params.dvt0 = value;
        else if (key == "dvt1") bsim4_params.dvt1 = value;
        else if (key == "dvt2") bsim4_params.dvt2 = value;
        else if (key == "dvt0w") bsim4_params.dvt0w = value;
        else if (key == "dvt1w") bsim4_params.dvt1w = value;
        else if (key == "dvt2w") bsim4_params.dvt2w = value;
        else if (key == "dvtp0") bsim4_params.dvtp0 = value;
        else if (key == "dvtp1") bsim4_params.dvtp1 = value;
        else if (key == "dvtp2") bsim4_params.dvtp2 = value;
        else if (key == "dvtp3") bsim4_params.dvtp3 = value;
        else if (key == "dvtp4") bsim4_params.dvtp4 = value;
        else if (key == "dvtp5") bsim4_params.dvtp5 = value;
        else if (key == "drout") bsim4_params.drout = value;
        else if (key == "dsub") bsim4_params.dsub = value;
        else if (key == "lpe0") bsim4_params.lpe0 = value;
        else if (key == "lpeb") bsim4_params.lpeb = value;
        else if (key == "kt1") bsim4_params.kt1 = value;
        else if (key == "kt1l") bsim4_params.kt1l = value;
        else if (key == "kt2") bsim4_params.kt2 = value;
        // Mobility Parameters
        else if (key == "u0") bsim4_params.u0 = value;
        else if (key == "ua") bsim4_params.ua = value;
        else if (key == "ub") bsim4_params.ub = value;
        else if (key == "uc") bsim4_params.uc = value;
        else if (key == "ud") bsim4_params.ud = value;
        else if (key == "up") bsim4_params.up = value;
        else if (key == "lp") bsim4_params.lp = value;
        else if (key == "eu") bsim4_params.eu = value;
        else if (key == "ucs") bsim4_params.ucs = value;
        else if (key == "ucste") bsim4_params.ucste = value;
        else if (key == "voff") bsim4_params.voff = value;
        else if (key == "voffl") bsim4_params.voffl = value;
        else if (key == "tvoff") bsim4_params.tvoff = value;
        else if (key == "delta") bsim4_params.delta = value;
        else if (key == "rsh") bsim4_params.rsh = value;
        else if (key == "rshg") bsim4_params.rshg = value;
        else if (key == "xrcrg1") bsim4_params.xrcrg1 = value;
        else if (key == "xrcrg2") bsim4_params.xrcrg2 = value;
        else if (key == "xgl") bsim4_params.xgl = value;
        else if (key == "rdsw") bsim4_params.rdsw = value;
        else if (key == "rdswmin") bsim4_params.rdswmin = value;
        else if (key == "rdsmod" && (value == 0.0 || value == 1.0)) bsim4_params.rdsmod = static_cast<int>(value);
        else if (key == "rswmin") bsim4_params.rswmin = value;
        else if (key == "rdwmin") bsim4_params.rdwmin = value;
        else if (key == "ngate") bsim4_params.ngate = per_cm3(value, 1e23);
        else if (key == "rsw") bsim4_params.rsw = value;
        else if (key == "rdw") bsim4_params.rdw = value;
        else if (key == "prwg") bsim4_params.prwg = value;
        else if (key == "prwb") bsim4_params.prwb = value;
        else if (key == "prt") bsim4_params.prt = value;
        else if (key == "eta0") bsim4_params.eta0 = value;
        else if (key == "teta0") bsim4_params.teta0 = value;
        else if (key == "etab") bsim4_params.etab = value;
        // Channel Length Modulation & DIBL
        // A negative FPROUT retains the existing unused-card diagnostic.
        else if (key == "fprout" && value >= 0.0) bsim4_params.fprout = value;
        else if (key == "pdits") bsim4_params.pdits = value;
        else if (key == "pditsd") bsim4_params.pditsd = value;
        else if (key == "pditsl") bsim4_params.pditsl = value;
        else if (key == "pclm") bsim4_params.pclm = value;
        else if (key == "pdiblc1") bsim4_params.pdiblc1 = value;
        else if (key == "pdiblc2") bsim4_params.pdiblc2 = value;
        else if (key == "pdiblcb") bsim4_params.pdiblcb = value;
        else if (key == "pscbe1") bsim4_params.pscbe1 = value;
        else if (key == "pscbe2") bsim4_params.pscbe2 = value;
        else if (key == "pvag") bsim4_params.pvag = value;
        else if (key == "wr") bsim4_params.wr = value;
        else if (key == "b0") bsim4_params.b0 = value;
        else if (key == "b1") bsim4_params.b1 = value;
        // Temperature Parameters
        else if (key == "tnom") bsim4_params.tnom = core::celsius_to_kelvin(value);
        else if (key == "kt1") bsim4_params.kt1 = value;
        else if (key == "kt1l") bsim4_params.kt1l = value;
        else if (key == "kt2") bsim4_params.kt2 = value;
        else if (key == "ute") bsim4_params.ute = value;
        else if (key == "ua1") bsim4_params.ua1 = value;
        else if (key == "ub1") bsim4_params.ub1 = value;
        else if (key == "uc1") bsim4_params.uc1 = value;
        else if (key == "ud1") bsim4_params.ud1 = value;
        // Gate Overlap Capacitance
        else if (key == "cgso") bsim4_params.cgso = value;
        else if (key == "cgdo") bsim4_params.cgdo = value;
        else if (key == "cgbo") bsim4_params.cgbo = value;
        else if (key == "cgsl") bsim4_params.cgsl = value;
        else if (key == "cgdl") bsim4_params.cgdl = value;
        else if (key == "ckappas") bsim4_params.ckappas = value;
        else if (key == "ckappad") bsim4_params.ckappad = value;
        else if (key == "cf") bsim4_params.cf = value;
        // Geometry Scaling
        else if (key == "lint") bsim4_params.lint = value;
        else if (key == "wint") bsim4_params.wint = value;
        else if (key == "ll") bsim4_params.ll = value;
        else if (key == "lw") bsim4_params.lw = value;
        else if (key == "lwl") bsim4_params.lwl = value;
        else if (key == "lln") bsim4_params.lln = value;
        else if (key == "lwn") bsim4_params.lwn = value;
        else if (key == "llc") bsim4_params.llc = value;
        else if (key == "lwc") bsim4_params.lwc = value;
        else if (key == "lwlc") bsim4_params.lwlc = value;
        else if (key == "wl") bsim4_params.wl = value;
        else if (key == "ww") bsim4_params.ww = value;
        else if (key == "wwl") bsim4_params.wwl = value;
        else if (key == "wln") bsim4_params.wln = value;
        else if (key == "wwn") bsim4_params.wwn = value;
        else if (key == "wlc") bsim4_params.wlc = value;
        else if (key == "wwc") bsim4_params.wwc = value;
        else if (key == "wwlc") bsim4_params.wwlc = value;
        else if (key == "xl") bsim4_params.xl = value;
        else if (key == "xw") bsim4_params.xw = value;
        // Instance parameters on the card; the element line overrides them
        // RGEOMOD is instance-only (BSIM4 appendix A).
        else if (key != "rgeomod" && set_bsim4_instance_parameter(bsim4_params, key, value)) {}
        // Level parameter (already processed)
        else if (key == "level") {
            // Already handled, skip
        }
        // Model selection flags
        else if (key == "mobmod") bsim4_params.mobmod = static_cast<int>(value);
        else if (key == "xpart") bsim4_params.xpart = value;
        else if (key == "clc") bsim4_params.clc = value;
        else if (key == "cle") bsim4_params.cle = value;
        else if (key == "acde") bsim4_params.acde = value;
        else if (key == "moin") bsim4_params.moin = value;
        else if (key == "vfbcv") bsim4_params.vfbcv = value;
        else if (key == "noff") bsim4_params.noff = value;
        else if (key == "voffcv") bsim4_params.voffcv = value;
        else if (key == "tvoffcv") bsim4_params.tvoffcv = value;
        else if (key == "minv") bsim4_params.minv = value;
        else if (key == "minvcv") bsim4_params.minvcv = value;
        else if (key == "voffcvl") bsim4_params.voffcvl = value;
        else if (key == "dlc") bsim4_params.dlc = value;
        else if (key == "dwc") bsim4_params.dwc = value;
        else if (key == "dmcg") bsim4_params.dmcg = value;
        else if (key == "dmci") bsim4_params.dmci = value;
        else if (key == "dmdg") bsim4_params.dmdg = value;
        else if (key == "dmcgt") bsim4_params.dmcgt = value;
        else if (key == "dwj") bsim4_params.dwj = value;
        else if (key == "cvchargemod") bsim4_params.cvchargemod = static_cast<int>(value);
        else if (key == "capmod") bsim4_params.capmod = static_cast<int>(value);
        else if (key == "tempmod" && value >= 0.0 && value <= 3.0 && value == std::trunc(value))
            bsim4_params.tempmod = static_cast<int>(value);
        else if (key == "diomod" && (value == 0.0 || value == 1.0 || value == 2.0))
            bsim4_params.diomod = static_cast<int>(value);
        else if (key == "tcj") bsim4_params.tcj = value;
        else if (key == "tcjsw") bsim4_params.tcjsw = value;
        else if (key == "tcjswg") bsim4_params.tcjswg = value;
        else if (key == "tpb") bsim4_params.tpb = value;
        else if (key == "tpbsw") bsim4_params.tpbsw = value;
        else if (key == "tpbswg") bsim4_params.tpbswg = value;
        else if (key == "jtweff") bsim4_params.jtweff = value;
        else if (key == "jsd") bsim4_params.jsd = value;
        else if (key == "fnoimod" && (value == 0.0 || value == 1.0)) bsim4_params.fnoimod = static_cast<int>(value);
        else if (key == "noia") bsim4_params.noia = value;
        else if (key == "noib") bsim4_params.noib = value;
        else if (key == "noic") bsim4_params.noic = value;
        else if (key == "em") bsim4_params.em = value;
        else if (key == "lintnoi") bsim4_params.lintnoi = value;
        else if (key == "af") bsim4_params.af = value;
        else if (key == "ef") bsim4_params.ef = value;
        else if (key == "kf") bsim4_params.kf = value;
        else if (key == "tnoimod" && (value == 0.0 || value == 1.0 || value == 2.0)) bsim4_params.tnoimod = static_cast<int>(value);
        else if (key == "rnoia") bsim4_params.rnoia = value;
        else if (key == "rnoib") bsim4_params.rnoib = value;
        else if (key == "rnoic") bsim4_params.rnoic = value;
        else if (key == "tnoia") bsim4_params.tnoia = value;
        else if (key == "tnoib") bsim4_params.tnoib = value;
        else if (key == "tnoic") bsim4_params.tnoic = value;
        else if (key == "ntnoi") bsim4_params.ntnoi = value;
        else if (key == "permod") bsim4_params.permod = static_cast<int>(value);
        else if (key == "gidlmod") bsim4_params.gidlmod = static_cast<int>(value);
        else if (key == "gidlclamp") bsim4_params.gidlclamp = value;
        else if (key == "agidl") bsim4_params.agidl = value;
        else if (key == "bgidl") bsim4_params.bgidl = value;
        else if (key == "cgidl") bsim4_params.cgidl = value;
        else if (key == "egidl") bsim4_params.egidl = value;
        else if (key == "rgidl") bsim4_params.rgidl = value;
        else if (key == "kgidl") bsim4_params.kgidl = value;
        else if (key == "fgidl") bsim4_params.fgidl = value;
        else if (key == "agisl") bsim4_params.agisl = value;
        else if (key == "bgisl") bsim4_params.bgisl = value;
        else if (key == "cgisl") bsim4_params.cgisl = value;
        else if (key == "egisl") bsim4_params.egisl = value;
        else if (key == "rgisl") bsim4_params.rgisl = value;
        else if (key == "kgisl") bsim4_params.kgisl = value;
        else if (key == "fgisl") bsim4_params.fgisl = value;
        else if (key == "idovvds" || key == "idovvdsc") bsim4_params.idovvdsc = value;
        else if (key == "igbmod") bsim4_params.igbmod = static_cast<int>(value);
        else if (key == "igcmod") bsim4_params.igcmod = static_cast<int>(value);
        else if (const auto it = gate_tunnelling.find(key); it != gate_tunnelling.end()) {
            bsim4_params.*it->second = value;
        }
        else if (source_and_drain.contains(key) || key == "dlcig" || key == "dlcigd") {}  // below
        // Every other name is not used and is named in a warning, also the
        // names of effects that the model does not compute: the bias
        // dependence of Weff (DWG, DWB), the impact-ionization current
        // (ALPHA0, ALPHA1, BETA0) and MULT_Q, which is the instance's
        // (set_bsim4_instance_parameter)
        else if (key != "level" && unused) {
            unused->push_back(key);
        }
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
        spdlog::warn("BSIM4 model {}: u0={} interpreted as cm^2/Vs. Converted to {:.3e} m^2/Vs (×1e-4).",
                     model_name, original_u0, bsim4_params.u0);
    }

    auto ensure_positive = [&](const char* param, Real min_value, Real& target) {
        if (target <= min_value) {
            spdlog::warn("BSIM4 model {}: {}={} is <= {}. Clamping to {}.",
                         model_name, param, target, min_value, min_value);
            target = min_value;
        }
    };
    ensure_positive("phi", 1e-3, bsim4_params.phi);
    ensure_positive("phieot", 1e-3, bsim4_params.phieot);
    ensure_positive("tempeot", 1.0, bsim4_params.tempeot);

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

    // Compute BSIM4 derived parameters before creating device

    return bsim4_params;
}

} // namespace kirimaspice::devices
