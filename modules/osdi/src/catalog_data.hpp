// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include "kirimaspice/osdi/catalog.hpp"
#include "abi.hpp"
#include "native.hpp"

#include <unordered_map>

namespace kirimaspice::osdi {

struct Catalog::Data {
    explicit Data(const std::filesystem::path& path);
    std::size_t index(std::string_view name) const;

    detail::NativeLibrary library;
    std::vector<abi::Descriptor> descriptors;
    std::vector<Model> models;
    std::unordered_map<std::string, std::size_t> indices;
    // Position in the native fields table for each public parameter.
    std::vector<std::vector<abi::Word>> field_ids;
};

namespace detail {
std::string identifier(std::string_view name);
}

}  // namespace kirimaspice::osdi
