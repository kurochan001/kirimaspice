// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// A small native fixture for hosts that do not have a Verilog-A compiler.
#include "abi.hpp"

#include <cstddef>
#include <limits>

namespace {
using namespace kirimaspice::osdi::abi;
constexpr Word absent = std::numeric_limits<Word>::max();

struct Resistor {
    Word pins[2];
    double* matrix[4];
    double scale;
    double g;
    double current;
};

void* access_value(void* data, void* model, Word id, Word flags) {
    if (id == 0 && flags == 5) return &static_cast<Resistor*>(data)->scale;
    if (id == 1 && flags == 1) return model;
    return nullptr;
}

void setup(void*, void* model, Parameters*, Setup*) {
    auto& ohms = *static_cast<double*>(model);
    if (!ohms) ohms = 1000;
}

void initialize(void*, void* data, void* model, double, Word, Parameters*, Setup*) {
    auto& r = *static_cast<Resistor*>(data);
    r.g = 1.0 / (*static_cast<double*>(model) * (r.scale ? r.scale : 1.0));
}

Word evaluate(void*, void* data, void*, Simulation* info) {
    auto& r = *static_cast<Resistor*>(data);
    r.current = r.g * (info->solution[r.pins[0]] - info->solution[r.pins[1]]);
    return 0;
}

void currents(void* data, void*, double* out) {
    auto& r = *static_cast<Resistor*>(data);
    out[r.pins[0]] += r.current;
    out[r.pins[1]] -= r.current;
}

void conductance(void* data, void*) {
    auto& r = *static_cast<Resistor*>(data);
    *r.matrix[0] += r.g;
    *r.matrix[1] -= r.g;
    *r.matrix[2] -= r.g;
    *r.matrix[3] += r.g;
}

constexpr Node pins[] = {{"p", "V", "A", {}, false}, {"n", "V", "A", {}, false}};
constexpr const char* scale[] = {"scale"};
constexpr const char* ohms[] = {"r"};
constexpr Field fields[] = {
    {scale, 0, nullptr, nullptr, 1u << 30, 0},
    {ohms, 0, nullptr, "Ohm", 0, 0},
};
constexpr Entry entries[] = {
    {{0, 0}, absent, 5}, {{0, 1}, absent, 5}, {{1, 0}, absent, 5}, {{1, 1}, absent, 5},
};

constexpr Descriptor descriptor() {
    Descriptor d{};
    d.name = "k_resistor";
    d.node_count = d.terminal_count = 2;
    d.nodes = pins;
    d.entry_count = 4;
    d.entries = entries;
    d.parameter_count = 2;
    d.instance_count = 1;
    d.fields = fields;
    d.mapping_offset = offsetof(Resistor, pins);
    d.conductance_offset = offsetof(Resistor, matrix);
    d.bound_step_offset = absent;
    d.instance_bytes = sizeof(Resistor);
    d.model_bytes = sizeof(double);
    d.access = access_value;
    d.setup_model = setup;
    d.setup_instance = initialize;
    d.evaluate = evaluate;
    d.currents = currents;
    d.charges = [](void*, void*, double*) {};
    d.conductance = conductance;
    d.capacitance = [](void*, void*, double) {};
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
