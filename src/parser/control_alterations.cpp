// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "kirimaspice/parser/control_alterations.hpp"
#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/devices/device.hpp"
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>

namespace kirimaspice::parser {

bool ControlAlterations::assign(const std::shared_ptr<devices::Device>& device,
                                const std::string& parameter, Real value) {
    auto undo = device->parameter_checkpoint(parameter);
    if (!undo || !device->set_parameter(parameter, value)) return false;
    changes_.push_back({device, parameter, value, std::move(undo)});
    ++applied_;
    return true;
}

void ControlAlterations::seek(std::size_t target) {
    while (applied_ > target) {
        changes_[applied_ - 1].undo();
        --applied_;
    }
    while (applied_ < target) {
        const auto& change = changes_[applied_];
        if (!change.device->set_parameter(change.parameter, change.value))
            throw std::runtime_error("cannot replay ALTER parameter on " + change.device->name());
        ++applied_;
    }
}

void ControlAlterations::repeat_in(const circuit::CircuitGraph& circuit) const {
    std::unordered_map<std::string, devices::Device*> devices;
    for (const auto& device : circuit.get_devices()) devices[device->name()] = device.get();
    for (std::size_t k = 0; k < applied_; ++k) {
        const auto& change = changes_[k];
        const auto same = devices.find(change.device->name());
        if (same != devices.end() && !same->second->set_parameter(change.parameter, change.value)) {
            throw std::runtime_error("cannot repeat ALTER parameter on " + change.device->name());
        }
    }
}

} // namespace kirimaspice::parser
