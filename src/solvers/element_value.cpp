// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/solvers/element_value.cpp
#include "kirimaspice/solvers/element_value.hpp"

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/devices/bridge.hpp"
#include "kirimaspice/devices/current_source.hpp"
#include "kirimaspice/devices/resistor.hpp"
#include "kirimaspice/devices/voltage_source.hpp"
#include "kirimaspice/util/string_utils.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace kirimaspice::solvers {

std::optional<ElementValue> element_value(const circuit::CircuitGraph& circuit, const std::string& name) {
    for (const auto& device : circuit.get_devices()) {
        if (!util::equals_icase(device->name(), name)) continue;
        const auto source = [&](auto* own) {
            return ElementValue{[own](Real value) { own->set_dc_value(value); },
                                [own, before = own->dc_setting()] { own->restore_dc_setting(before); },
                                -std::numeric_limits<Real>::infinity(), own->dc_value(),
                                own->waveform() || dynamic_cast<const devices::DacBridge*>(device.get())};
        };
        if (auto* voltage = dynamic_cast<devices::VoltageSource*>(device.get())) return source(voltage);
        if (auto* current = dynamic_cast<devices::CurrentSource*>(device.get())) return source(current);
        if (auto* resistor = dynamic_cast<devices::Resistor*>(device.get())) {
            const Real before = resistor->get_parameter("resistance").value();
            return ElementValue{[resistor](Real value) { resistor->set_parameter("resistance", value); },
                                [resistor, before] { resistor->set_parameter("resistance", before); },
                                resistor->own_branch() ? -std::numeric_limits<Real>::infinity() : 0.0, before};
        }
    }
    return std::nullopt;
}

ElementValue constant_element(const circuit::CircuitGraph& circuit, const std::string& name) {
    auto value = element_value(circuit, name);
    if (value && !value->driven) return *value;
    const auto& devices = circuit.get_devices();
    if (std::ranges::none_of(devices, [&](const auto& device) { return util::equals_icase(device->name(), name); })) {
        throw std::invalid_argument(fmt::format("the circuit has no element {}", name));
    }
    throw std::invalid_argument(value ? fmt::format("{} has a waveform", name)
                                      : fmt::format("{} is neither a source nor a resistor", name));
}

void check_element_value(const ElementValue& element, const std::string& name, Real value) {
    if (std::isfinite(value) && value > element.above) return;
    throw std::invalid_argument(fmt::format("{} must be {}", name, element.above == 0.0 ? "a positive number" : "a finite number"));
}

}  // namespace kirimaspice::solvers
