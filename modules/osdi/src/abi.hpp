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

struct Descriptor {
    const char* name;
    Word node_count, terminal_count;
    const Node* nodes;
    Word entry_count;
    const void* entries;
    Word collapse_count;
    const void* pairs;
    Word collapsed_offset;
    const void* noise;
    Word noise_count;
    Word parameter_count, instance_count, output_count;
    const Field* fields;
    Word mapping_offset, conductance_offset;
    Word state_count, state_offset, bound_step_offset;
    Word instance_bytes, model_bytes;
};

}  // namespace kirimaspice::osdi::abi
