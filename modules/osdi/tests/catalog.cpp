// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "kirimaspice/osdi/catalog.hpp"

#include <iostream>

namespace {
using namespace kirimaspice::osdi;

void check(bool ok, const char* detail) {
    if (!ok) throw std::runtime_error(detail);
}

void expect_failure(ProbeFailure reason, auto action) {
    try {
        action();
    } catch (const ProbeError& error) {
        if (error.reason() == reason) return;
        throw;
    }
    throw std::runtime_error("Expected an OSDI error");
}
}  // namespace

int main(int argc, char** argv) try {
    using namespace kirimaspice::osdi;
    if (argc != 9) return 2;
    const auto catalog = Catalog::open_trusted(argv[1]);
    check(catalog.models().size() == 2, "model count");
    check(catalog.models().front().name == "first", "first name");
    const auto& model = catalog.find("SeCond");
    check(model.name == "second", "second name");
    check(model.terminals == std::vector<std::string>{"a", "b"}, "terminal order");
    check(model.parameters.size() == 2, "skip outputs");
    const auto& a = model.parameters.front();
    check(a.name == "width" && a.aliases == std::vector<std::string>{"w"} &&
          a.type == ParameterType::real && a.length == 0 && a.scope == Scope::instance &&
          a.units == "m", "instance metadata");
    const auto& b = model.parameters.back();
    check(b.name == "bins" && b.units.empty() && b.type == ParameterType::integer &&
          b.length == 4 && b.scope == Scope::model, "model metadata");
    expect_failure(ProbeFailure::unknown_model, [&] { (void)catalog.find("missing"); });
    auto reject = [&](int i, ProbeFailure failure) {
        expect_failure(failure, [&] { (void)Catalog::open_trusted(argv[i]); });
    };
    reject(2, ProbeFailure::unsupported_version);  // 0.3 opaque placeholder
    reject(3, ProbeFailure::missing_symbol);       // 0.5 without a stride
    reject(4, ProbeFailure::invalid_descriptor);
    reject(5, ProbeFailure::invalid_descriptor);
    reject(6, ProbeFailure::missing_symbol);
    reject(7, ProbeFailure::duplicate_name);
    reject(8, ProbeFailure::invalid_descriptor);
    check(catalog.find("first").name == "first", "existing catalog changed");
    check(Catalog::open_trusted(argv[1]).models().size() == 2, "reopen");
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
