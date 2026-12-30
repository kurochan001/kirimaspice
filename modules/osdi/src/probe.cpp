// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "native.hpp"

namespace kirimaspice::osdi {

LibraryInfo inspect_trusted_library(const std::filesystem::path& path) {
    const detail::NativeLibrary library(path);
    library.require_version(3);
    const auto count = library.model_count();
    library.symbol("OSDI_DESCRIPTORS");
    return {0, 3, count};
}

}  // namespace kirimaspice::osdi
