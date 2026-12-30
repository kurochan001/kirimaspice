// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include "kirimaspice/osdi/probe.hpp"

#include <dlfcn.h>
#include <system_error>

namespace kirimaspice::osdi::detail {

class NativeLibrary {
public:
    explicit NativeLibrary(const std::filesystem::path& path) {
        std::error_code error;
        if (!path.is_absolute() || path.native().find('\0') != std::string::npos ||
            !std::filesystem::is_regular_file(path, error)) {
            throw ProbeError(ProbeFailure::invalid_path, "OSDI requires an absolute path to a regular file");
        }
        int flags = RTLD_NOW | RTLD_LOCAL;
#ifdef RTLD_FIRST
        flags |= RTLD_FIRST;
#endif
        handle_ = dlopen(path.c_str(), flags);
        if (!handle_) {
            const char* detail = dlerror();
            throw ProbeError(ProbeFailure::open_failed, "Cannot open " + path.string() +
                             (detail ? std::string(" (") + detail + ")" : ""));
        }
    }
    ~NativeLibrary() { dlclose(handle_); }
    NativeLibrary(const NativeLibrary&) = delete;
    NativeLibrary& operator=(const NativeLibrary&) = delete;

    void require_version(std::uint32_t minor) const {
        const auto major_version = integer("OSDI_VERSION_MAJOR");
        const auto minor_version = integer("OSDI_VERSION_MINOR");
        if (major_version != 0 || minor_version != minor) {
            throw ProbeError(ProbeFailure::unsupported_version, "Unsupported OSDI version " +
                             std::to_string(major_version) + "." + std::to_string(minor_version));
        }
    }

    std::uint32_t model_count() const {
        const auto count = integer("OSDI_NUM_DESCRIPTORS");
        if (count == 0) throw ProbeError(ProbeFailure::no_models, "OSDI library declares no models");
        return count;
    }

    void* optional(const char* name) const { return dlsym(handle_, name); }

    const void* symbol(const char* name) const {
        const void* address = optional(name);
        if (!address) {
            throw ProbeError(ProbeFailure::missing_symbol, std::string("Missing OSDI symbol ") + name);
        }
        return address;
    }

    std::uint32_t integer(const char* name) const {
        return *static_cast<const std::uint32_t*>(symbol(name));
    }

private:
    void* handle_;
};

}  // namespace kirimaspice::osdi::detail
