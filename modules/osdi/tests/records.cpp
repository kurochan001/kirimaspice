// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "abi.hpp"

namespace {
using namespace kirimaspice::osdi::abi;

constexpr Node pins[] = {{"a", "V", "A", {}, false}, {"b", "V", "A", {}, false}};
constexpr const char* width[] = {"width", "w"};
constexpr const char* bins[] = {"bins"};
constexpr const char* power[] = {"power"};
constexpr Field fields[] = {
    {power, 0, nullptr, "W", 2u << 30, 0},
    {width, 1, nullptr, "m", 1u << 30, 0},
    {bins, 0, nullptr, nullptr, 1, 4},
};

struct Record {
    Descriptor prefix;
    Word extension[10];
};

constexpr Record make_record(const char* name) {
    Record r{};
    r.prefix.name = name;
    r.prefix.nodes = pins;
    r.prefix.node_count = r.prefix.terminal_count = 2;
    r.prefix.fields = fields;
    r.prefix.parameter_count = 2;
    r.prefix.instance_count = r.prefix.output_count = 1;
    r.extension[0] = 123;
    return r;
}

[[maybe_unused]] constexpr Record second() {
#if defined(COLLISION)
    return make_record("FIRST");
#else
    auto r = make_record("second");
#if defined(BAD_PINS)
    r.prefix.terminal_count = 3;
#endif
    return r;
#endif
}
}  // namespace

extern "C" {
Word OSDI_VERSION_MAJOR = 0;
Word OSDI_VERSION_MINOR = 5;
Word OSDI_NUM_DESCRIPTORS = 2;
#if defined(SHORT_RECORD)
Word OSDI_DESCRIPTOR_SIZE = sizeof(Descriptor) - 1;
#elif defined(ODD_STRIDE)
Word OSDI_DESCRIPTOR_SIZE = sizeof(Record) + 1;
#else
Word OSDI_DESCRIPTOR_SIZE = sizeof(Record);
#endif
#if !defined(OMIT_TABLE)
Record OSDI_DESCRIPTORS[] = {make_record("first"), second()};
#endif
}
