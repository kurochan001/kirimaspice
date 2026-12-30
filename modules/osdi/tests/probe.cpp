// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "kirimaspice/osdi/probe.hpp"

#include <iostream>
#include <string_view>

namespace {
using namespace kirimaspice::osdi;

void expect_error(const std::filesystem::path& path, ProbeFailure failure, std::string_view detail = {}) {
    try {
        (void)inspect_trusted_library(path);
    } catch (const ProbeError& error) {
        if (error.reason() == failure && std::string_view(error.what()).contains(detail)) return;
        throw;
    }
    throw std::runtime_error("Expected an error for " + path.string());
}

void check_pair(const std::filesystem::path& path) {
    const auto info = inspect_trusted_library(path);
    if (info.version_major != 0 || info.version_minor != 3 || info.descriptor_count != 2) {
        throw std::runtime_error("Incorrect version or model count");
    }
}
}  // namespace

int main(int argc, char** argv) try {
    using namespace kirimaspice::osdi;
    if (argc != 8) return 2;
    const std::filesystem::path pair(argv[1]);
    expect_error(pair.filename(), ProbeFailure::invalid_path);
    expect_error(pair.parent_path(), ProbeFailure::invalid_path);
    expect_error(pair / "missing", ProbeFailure::invalid_path);
    expect_error(pair.string() + '\0' + "extra", ProbeFailure::invalid_path);
    expect_error(argv[7], ProbeFailure::open_failed);
    check_pair(pair);
    // A version mismatch must precede any descriptor lookup.
    expect_error(argv[2], ProbeFailure::unsupported_version, "0.5");
    expect_error(argv[3], ProbeFailure::missing_symbol, "OSDI_VERSION_MINOR");
    expect_error(argv[4], ProbeFailure::missing_symbol, "OSDI_NUM_DESCRIPTORS");
    expect_error(argv[5], ProbeFailure::no_models);
    expect_error(argv[6], ProbeFailure::missing_symbol, "OSDI_DESCRIPTORS");
    check_pair(pair);
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
