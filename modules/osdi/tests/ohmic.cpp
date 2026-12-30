// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// A small native fixture for hosts that do not have a Verilog-A compiler.
#include "abi.hpp"

#include <cstddef>
#include <limits>

namespace {
using namespace kirimaspice::osdi::abi;
constexpr Word absent = std::numeric_limits<Word>::max();

struct Model {
    double ohms, kf;
};

struct Resistor {
    Word pins[2];
    double* matrix[4];
    double scale;
    double g;
    double current;
    double kelvin;
    bool noise;
};

void* access_value(void* data, void* model, Word id, Word flags) {
    if (id == 0 && flags == 5) return &static_cast<Resistor*>(data)->scale;
    if (id == 1 && flags == 1) return &static_cast<Model*>(model)->ohms;
    if (id == 2 && flags == 1) return &static_cast<Model*>(model)->kf;
    return nullptr;
}

void setup(void*, void* model, Parameters*, Setup*) {
    auto& ohms = static_cast<Model*>(model)->ohms;
    if (!ohms) ohms = 1000;
}

void initialize(void*, void* data, void* model, double temperature, Word, Parameters*, Setup*) {
    auto& r = *static_cast<Resistor*>(data);
    r.kelvin = temperature;
    r.g = 1.0 / (static_cast<Model*>(model)->ohms * (r.scale ? r.scale : 1.0));
}

Word evaluate(void*, void* data, void*, Simulation* info) {
    auto& r = *static_cast<Resistor*>(data);
    constexpr Word flags = 16 | 1024;
    r.noise = (info->flags & flags) == flags;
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
constexpr const char* flicker[] = {"kf"};
constexpr Field fields[] = {
    {scale, 0, nullptr, nullptr, 1u << 30, 0},
    {ohms, 0, nullptr, "Ohm", 0, 0},
    {flicker, 0, nullptr, nullptr, 0, 0},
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
    d.model_bytes = sizeof(Model);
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
// Repeated labels must still provide two distinct contributions.
constexpr Noise sources[] = {{"same", {0, 1}}, {"same", {0, 1}}};
constexpr Noise invalid[] = {{nullptr, {0, 2}}, {nullptr, {0, 1}}};
constexpr Noise ground[] = {{nullptr, {0, absent}}, {nullptr, {1, absent}}};

void load_noise(void* data, void* model, double frequency, double* powers, double*) {
    const auto& r = *static_cast<Resistor*>(data);
    if (!r.noise) return;
    powers[0] = 4 * 1.380649e-23 * r.kelvin * r.g;
    powers[1] = static_cast<Model*>(model)->kf / frequency;
}

constexpr Descriptor noisy(const char* name, const Noise* table, decltype(Descriptor::noise_density) load) {
    auto d = descriptor();
    d.name = name;
    d.parameter_count = 3;
    d.noise_count = 2;
    d.noise = table;
    d.noise_density = load;
    return d;
}
}  // namespace

extern "C" {
Word OSDI_VERSION_MAJOR = 0;
Word OSDI_VERSION_MINOR = 5;
Word OSDI_DESCRIPTOR_SIZE = sizeof(Descriptor);
Descriptor OSDI_DESCRIPTORS[] = {
    descriptor(),
    noisy("k_thermal", sources, load_noise),
    noisy("grounded", ground, load_noise),
    noisy("bad_index", invalid, load_noise),
    noisy("no_callback", sources, nullptr),
    noisy("unwritten", sources, [](void*, void*, double, double*, double*) {}),
};
Word OSDI_NUM_DESCRIPTORS = sizeof(OSDI_DESCRIPTORS) / sizeof(Descriptor);
}
