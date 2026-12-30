// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <cstdint>

// Private wire layout based on sections 5 and 6 of the public OSDI 0.3
// draft. ABI 0.5 extends the descriptor. Never use sizeof as its stride.
namespace kirimaspice::osdi::abi {

using Word = std::uint32_t;

struct Node {
    const char* name;
    const char* units;
    const char* residual_units;
    Word residual_offsets[4];
    bool flow;
};

struct Field {
    const char* const* names;
    Word alias_count;
    const char* description;
    const char* units;
    Word flags;
    Word length;
};

struct Pair {
    Word first, second;
};

struct Noise {
    const char* name;
    Pair nodes;
};

struct Entry {
    Pair nodes;
    Word capacitance_offset, flags;
};

struct Setup {
    Word flags;
    Word error_count;
    void* errors;
};

struct Parameters {
    char** names;
    double* values;
    char** string_names;
    char** strings;
};

struct Simulation {
    Parameters parameters;
    double time;
    double* solution;
    double* previous_state;
    double* next_state;
    Word flags;
};

using Log = void (*)(void*, char*, Word);
using LoadVector = void (*)(void*, void*, double*);
using LoadScaled = void (*)(void*, void*, double);

struct Descriptor {
    const char* name;
    Word node_count, terminal_count;
    const Node* nodes;
    Word entry_count;
    const Entry* entries;
    Word collapse_count;
    const Pair* pairs;
    Word collapsed_offset;
    const Noise* noise;
    Word noise_count;
    Word parameter_count, instance_count, output_count;
    const Field* fields;
    Word mapping_offset, conductance_offset;
    Word state_count, state_offset, bound_step_offset;
    Word instance_bytes, model_bytes;

    void* (*access)(void*, void*, Word, Word);
    void (*setup_model)(void*, void*, Parameters*, Setup*);
    void (*setup_instance)(void*, void*, void*, double, Word, Parameters*, Setup*);
    Word (*evaluate)(void*, void*, void*, Simulation*);
    void (*noise_density)(void*, void*, double, double*, double*);
    LoadVector currents, charges, limit_currents, limit_charges;
    void (*dc_rhs)(void*, void*, double*, double*);
    void (*transient_rhs)(void*, void*, double*, double*, double);
    void (*conductance)(void*, void*);
    LoadScaled capacitance, transient_matrix;
};

}  // namespace kirimaspice::osdi::abi
