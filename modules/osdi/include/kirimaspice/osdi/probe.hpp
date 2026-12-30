// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <cstdint>
#include <filesystem>
#include <stdexcept>
#include <string>

namespace kirimaspice::osdi {

struct LibraryInfo {
    std::uint32_t version_major;
    std::uint32_t version_minor;
    std::uint32_t descriptor_count;
};

enum class ProbeFailure {
    invalid_path, open_failed, missing_symbol, unsupported_version, no_models,
    invalid_descriptor, duplicate_name, unknown_model
};

class ProbeError : public std::runtime_error {
public:
    ProbeError(ProbeFailure reason, const std::string& message)
        : std::runtime_error(message), reason_(reason) {}
    ProbeFailure reason() const noexcept { return reason_; }

private:
    ProbeFailure reason_;
};

/// OSDI 0.3 only. Opens native code, which may execute immediately. The caller must select
/// a trusted file by absolute path, independently of any netlist. Reports
/// the declared ABI and count only. No descriptors are read or registered.
/// Throws ProbeError if the file cannot be inspected or the ABI is unsupported.
[[nodiscard]] LibraryInfo inspect_trusted_library(const std::filesystem::path& path);

}  // namespace kirimaspice::osdi
