// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "catalog_data.hpp"

#include <cstddef>
#include <cstring>
#include <limits>
#include <unordered_set>

namespace kirimaspice::osdi {

std::string detail::identifier(std::string_view name) {
    std::string key(name);
    for (char& c : key) {
        if ('A' <= c && c <= 'Z') c += 'a' - 'A';
    }
    return key;
}

namespace {

[[noreturn]] void invalid(const std::string& message) {
    throw ProbeError(ProbeFailure::invalid_descriptor, "Invalid OSDI descriptor: " + message);
}

std::string checked_name(const char* name) {
    if (!name || !*name) invalid("empty name");
    return name;
}

void insert_name(std::unordered_set<std::string>& names, const std::string& name) {
    if (!names.insert(detail::identifier(name)).second) {
        throw ProbeError(ProbeFailure::duplicate_name, "Duplicate OSDI name " + name);
    }
}

Model describe(const abi::Descriptor& d, std::vector<abi::Word>& ids) {
    Model model;
    model.name = checked_name(d.name);
    if (d.terminal_count > d.node_count || (d.node_count && !d.nodes)) invalid("node table");
    std::unordered_set<std::string> terminals;
    for (abi::Word i = 0; i < d.terminal_count; ++i) {
        auto& name = model.terminals.emplace_back(checked_name(d.nodes[i].name));
        insert_name(terminals, name);
    }

    if (d.instance_count > d.parameter_count ||
        d.output_count > std::numeric_limits<abi::Word>::max() - d.parameter_count ||
        ((d.parameter_count || d.output_count) && !d.fields)) {
        invalid("parameter table");
    }
    std::unordered_set<std::string> parameters;
    abi::Word instance_count = 0;
    for (abi::Word i = 0; i < d.parameter_count + d.output_count; ++i) {
        const auto& field = d.fields[i];
        const auto kind = field.flags >> 30;
        if (kind == 2) continue;  // Operating-point outputs have no writable parameter.
        const auto type = field.flags & 3u;
        if (kind > 1 || type > 2 || !field.names) invalid("parameter metadata");
        if (kind == 1) ++instance_count;
        Parameter parameter{checked_name(field.names[0]), {}, field.units ? field.units : "",
                            static_cast<ParameterType>(type), kind == 1 ? Scope::instance : Scope::model,
                            field.length};
        insert_name(parameters, parameter.name);
        for (abi::Word alias = 0; alias < field.alias_count; ++alias) {
            auto& name = parameter.aliases.emplace_back(checked_name(field.names[1 + alias]));
            insert_name(parameters, name);
        }
        model.parameters.push_back(std::move(parameter));
        ids.push_back(i);
    }
    if (model.parameters.size() != d.parameter_count || instance_count != d.instance_count) {
        invalid("inconsistent parameter counts");
    }
    return model;
}

}  // namespace

Catalog::Data::Data(const std::filesystem::path& path) : library(path) {
    library.require_version(5);
    const auto count = library.model_count();
    const std::size_t stride = library.integer("OSDI_DESCRIPTOR_SIZE");
    if (stride < sizeof(abi::Descriptor) || stride % alignof(abi::Descriptor) ||
        count > std::numeric_limits<std::size_t>::max() / stride) {
        invalid("OSDI_DESCRIPTOR_SIZE");
    }
    const auto* table = static_cast<const std::byte*>(library.symbol("OSDI_DESCRIPTORS"));
    for (abi::Word i = 0; i < count; ++i) {
        auto& d = descriptors.emplace_back();
        std::memcpy(&d, table + i * stride, sizeof d);
        auto& model = models.emplace_back(describe(d, field_ids.emplace_back()));
        if (!indices.emplace(detail::identifier(model.name), i).second) {
            throw ProbeError(ProbeFailure::duplicate_name, "Duplicate OSDI model " + model.name);
        }
    }
}

std::size_t Catalog::Data::index(std::string_view name) const {
    const auto it = indices.find(detail::identifier(name));
    if (it == indices.end()) {
        throw ProbeError(ProbeFailure::unknown_model, "Unknown OSDI model " + std::string(name));
    }
    return it->second;
}

Catalog::Catalog(const std::filesystem::path& path) : data_(std::make_shared<Data>(path)) {}

Catalog Catalog::open_trusted(const std::filesystem::path& path) { return Catalog(path); }

const std::vector<Model>& Catalog::models() const noexcept { return data_->models; }

const Model& Catalog::find(std::string_view name) const {
    return data_->models[data_->index(name)];
}

}  // namespace kirimaspice::osdi
