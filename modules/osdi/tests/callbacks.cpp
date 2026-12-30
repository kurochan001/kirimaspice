// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "abi.hpp"

#include <cstddef>
#include <cstdlib>
#include <limits>

namespace {
using namespace kirimaspice::osdi::abi;

struct Sample {
    Word indices[2];
    double* g;
    double* c;
    double scale;
    double voltage;
    double temperature;
};

void* access_value(void* data, void*, Word id, Word flags) {
    if (id != 1 || flags != 5) return nullptr;
    return &static_cast<Sample*>(data)->scale;
}

void setup(void*, void*, Parameters*, Setup*) {}

void initialize(void*, void* data, void*, double temperature, Word pins, Parameters*, Setup* status) {
    auto& s = *static_cast<Sample*>(data);
    if (pins != 2 || s.scale < 0) {
        status->error_count = 1;
        status->errors = std::calloc(1, 8);
    }
    s.temperature = temperature;
}

Word evaluate(void*, void* data, void*, Simulation* info) {
    auto& s = *static_cast<Sample*>(data);
    if ((info->flags & 15) != 15 || !info->parameters.names || info->parameters.names[0]) return 2;
    s.voltage = info->solution[s.indices[0]] - info->solution[s.indices[1]];
    // Encode the requested return flags as a small input value.
    return static_cast<Word>(s.voltage);
}

void currents(void* data, void*, double* out) {
    auto& s = *static_cast<Sample*>(data);
    out[s.indices[0]] += s.scale * s.voltage;
}

void charges(void* data, void*, double* out) {
    auto& s = *static_cast<Sample*>(data);
    out[s.indices[1]] -= s.temperature * s.voltage;
}

void conductance(void* data, void*) {
    auto& s = *static_cast<Sample*>(data);
    *s.g += s.scale;
}

void capacitance(void* data, void*, double factor) {
    auto& s = *static_cast<Sample*>(data);
    *s.c += factor * s.temperature;
}

constexpr Node pins[] = {{"a", "V", "A", {}, false}, {"b", "V", "A", {}, false}};
constexpr const char* names[] = {"gain", "k"};
constexpr Field fields[] = {
    {nullptr, 0, nullptr, nullptr, 2u << 30, 0},
    {names, 1, nullptr, nullptr, 1u << 30, 0},
};
constexpr Entry entries[] = {{{0, 1}, offsetof(Sample, c), 12}};

constexpr Descriptor descriptor() {
    Descriptor d{};
    d.name = "sample";
    d.node_count = d.terminal_count = 2;
    d.nodes = pins;
    d.entry_count = 1;
    d.entries = entries;
    d.parameter_count = d.instance_count = d.output_count = 1;
    d.fields = fields;
    d.mapping_offset = offsetof(Sample, indices);
    d.conductance_offset = offsetof(Sample, g);
    d.bound_step_offset = std::numeric_limits<Word>::max();
    d.instance_bytes = sizeof(Sample);
    d.access = access_value;
    d.setup_model = setup;
    d.setup_instance = initialize;
    d.evaluate = evaluate;
    d.currents = currents;
    d.charges = charges;
    d.conductance = conductance;
    d.capacitance = capacitance;
    return d;
}
}  // namespace

extern "C" {
Word OSDI_VERSION_MAJOR = 0;
Word OSDI_VERSION_MINOR = 5;
Word OSDI_NUM_DESCRIPTORS = 1;
Word OSDI_DESCRIPTOR_SIZE = sizeof(Descriptor);
Descriptor OSDI_DESCRIPTORS[] = {descriptor()};
}
