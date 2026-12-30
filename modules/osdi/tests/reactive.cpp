// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// A charge-only model. The optional cubic term exercises the difference
// between terminal charge and differential capacitance times voltage.
#include "abi.hpp"

#include <cstddef>
#include <limits>

namespace {
using namespace kirimaspice::osdi::abi;

struct Card {
    double c, cubic, stop_at;
};

struct Sample {
    Word pins[2];
    double* g[4];
    double* c[4];
    double charge, derivative;
};

void* access_value(void*, void* model, Word id, Word flags) {
    auto& card = *static_cast<Card*>(model);
    if (flags != 1) return nullptr;
    if (!id) return &card.c;
    return id == 1 ? &card.cubic : &card.stop_at;
}

void setup(void*, void* model, Parameters*, Setup*) {
    auto& card = *static_cast<Card*>(model);
    if (!card.c) card.c = 1e-6;
}

Word evaluate(void*, void* data, void* model, Simulation* info) {
    auto& s = *static_cast<Sample*>(data);
    const auto& card = *static_cast<const Card*>(model);
    const double v = info->solution[s.pins[0]] - info->solution[s.pins[1]];
    s.charge = card.c * v + card.cubic * v * v * v;
    s.derivative = card.c + 3 * card.cubic * v * v;
    constexpr Word transient = 8192;
    if ((info->flags & transient) && card.stop_at > 0 && info->time >= card.stop_at) return 8;
    return 0;
}

void charges(void* data, void*, double* out) {
    auto& s = *static_cast<Sample*>(data);
    out[s.pins[0]] += s.charge;
    out[s.pins[1]] -= s.charge;
}

void capacitance(void* data, void*, double alpha) {
    auto& s = *static_cast<Sample*>(data);
    *s.c[0] += alpha * s.derivative;
    *s.c[1] -= alpha * s.derivative;
    *s.c[2] -= alpha * s.derivative;
    *s.c[3] += alpha * s.derivative;
}

constexpr Node pins[] = {{"p", "V", "A", {}, false}, {"n", "V", "A", {}, false}};
constexpr const char* capacitance_name[] = {"c"};
constexpr const char* cubic[] = {"cubic"};
constexpr const char* stop_at[] = {"stop_at"};
constexpr Field fields[] = {
    {capacitance_name, 0, nullptr, "F", 0, 0},
    {cubic, 0, nullptr, nullptr, 0, 0},
    {stop_at, 0, nullptr, "s", 0, 0},
};
constexpr Entry entry(Word i) {
    return {{i / 2, i % 2}, static_cast<Word>(offsetof(Sample, c) + i * sizeof(double*)), 8};
}
constexpr Entry entries[] = {entry(0), entry(1), entry(2), entry(3)};

constexpr Descriptor descriptor() {
    Descriptor d{};
    d.name = "k_capacitor";
    d.node_count = d.terminal_count = 2;
    d.nodes = pins;
    d.entry_count = 4;
    d.entries = entries;
    d.parameter_count = 3;
    d.fields = fields;
    d.mapping_offset = offsetof(Sample, pins);
    d.conductance_offset = offsetof(Sample, g);
    d.bound_step_offset = std::numeric_limits<Word>::max();
    d.instance_bytes = sizeof(Sample);
    d.model_bytes = sizeof(Card);
    d.access = access_value;
    d.setup_model = setup;
    d.setup_instance = [](void*, void*, void*, double, Word, Parameters*, Setup*) {};
    d.evaluate = evaluate;
    d.currents = [](void*, void*, double*) {};
    d.charges = charges;
    d.conductance = [](void*, void*) {};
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
