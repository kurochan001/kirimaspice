// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include "kirimaspice/osdi/probe.hpp"

#include <memory>
#include <string_view>
#include <vector>

namespace kirimaspice::osdi {

enum class ParameterType { real, integer, string };
enum class Scope { model, instance };

struct Parameter {
    std::string name;
    std::vector<std::string> aliases;
    std::string units;
    ParameterType type;
    Scope scope;
    std::uint32_t length;  // Zero for a scalar.
};

struct Model {
    std::string name;
    std::vector<std::string> terminals;
    std::vector<Parameter> parameters;
};

/// OSDI 0.5. Opening a native library may immediately execute arbitrary code.
/// Only pass an explicitly trusted absolute path, never input from a deck.
/// Metadata references live as long as a copy of this catalog remains alive.
class Catalog {
public:
    [[nodiscard]] static Catalog open_trusted(const std::filesystem::path& path);
    [[nodiscard]] const std::vector<Model>& models() const noexcept;
    [[nodiscard]] const Model& find(std::string_view name) const;

private:
    friend class Instance;
    struct Data;
    explicit Catalog(const std::filesystem::path& path);
    std::shared_ptr<const Data> data_;
};

}  // namespace kirimaspice::osdi
