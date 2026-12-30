// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "kirimaspice/osdi/instance.hpp"
#include "catalog_data.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <mutex>
#include <unordered_set>

namespace kirimaspice::osdi {
namespace {

// The same image can be opened through distinct paths and catalogs.
// Serialize native calls across them until concurrency is verified.
std::mutex native_calls;

using abi::Word;
constexpr Word absent = std::numeric_limits<Word>::max();
constexpr Word set_value = 1, set_instance = 4;
constexpr Word limited = 1, fatal = 2, finish = 4, stop = 8;
constexpr Word residuals = 1 | 2, derivatives = 4 | 8, calc_noise = 16;
constexpr Word noise = 1024, dc = 2048, ac = 4096, transient = 8192, static_point = 32768;

struct Release {
    void operator()(void* p) const { std::free(p); }
};
using Storage = std::unique_ptr<void, Release>;

Storage allocate(Word bytes) {
    Storage block(std::calloc(1, bytes ? bytes : 1));
    if (!block) throw std::bad_alloc();
    return block;
}

// The library owns the log slot. Every instance uses the same stateless
// callback. Section 4.1.1 transfers ownership except for format errors.
void log_message(void*, char* message, Word level) noexcept {
    constexpr Word format_error = 16;
    if (message) std::fprintf(stderr, "OSDI: %s\n", message);
    if (!(level & format_error)) std::free(message);
}

void prepare_callbacks(const detail::NativeLibrary& library) {
    if (const auto* count = static_cast<const Word*>(library.optional("OSDI_LIM_TABLE_LEN"));
        count && *count) {
        throw std::runtime_error("OSDI built-in limit callbacks are unsupported");
    }
    if (auto* slot = static_cast<abi::Log*>(library.optional("osdi_log"))) {
        if (*slot && *slot != log_message) {
            throw std::runtime_error("OSDI log callback belongs to another host");
        }
        *slot = log_message;
    }
}

void check_setup(abi::Setup setup, const char* stage) {
    Storage errors(setup.errors);
    if (setup.flags || setup.error_count) {
        throw std::runtime_error(std::string("OSDI ") + stage + " setup failed (flags " +
                                 std::to_string(setup.flags) + ", errors " +
                                 std::to_string(setup.error_count) + ")");
    }
}

void check_finite(std::span<const double> values) {
    for (double value : values) {
        if (!std::isfinite(value)) throw std::runtime_error("Nonfinite OSDI value");
    }
}

std::size_t parameter_index(const Model& model, const Setting& setting) {
    const auto key = detail::identifier(setting.name);
    const auto matches = [&](const std::string& name) { return detail::identifier(name) == key; };
    for (std::size_t i = 0; i < model.parameters.size(); ++i) {
        const auto& p = model.parameters[i];
        if (!matches(p.name) && !std::ranges::any_of(p.aliases, matches)) continue;
        if ((setting.scope && *setting.scope != p.scope) || p.type != ParameterType::real || p.length ||
            !std::isfinite(setting.value)) {
            throw std::invalid_argument("Invalid OSDI setting for " + setting.name);
        }
        return i;
    }
    throw std::invalid_argument("Unknown OSDI parameter " + setting.name);
}

}  // namespace

struct Instance::Data {
    std::shared_ptr<const Catalog::Data> owner;
    const abi::Descriptor& d;
    Storage model;
    Storage instance;
    std::vector<double> solution;
    Evaluation result{};
    std::vector<double> powers, log_powers;
    std::vector<Collapse> collapsed;
    // Empty, null-terminated lists for the $simparam callbacks.
    char* end = nullptr;
    abi::Parameters parameters{&end, nullptr, &end, nullptr};

    Data(std::shared_ptr<const Catalog::Data> catalog, std::size_t index, double kelvin,
         const std::vector<Setting>& settings)
        : owner(std::move(catalog)), d(owner->descriptors[index]),
          model(allocate(d.model_bytes)), instance(allocate(d.instance_bytes)) {
        if (!std::isfinite(kelvin) || kelvin <= 0.0) {
            throw std::invalid_argument("OSDI requires a positive temperature in kelvin");
        }
        if (!d.access || !d.setup_model || !d.setup_instance || !d.evaluate ||
            !d.currents || !d.charges || !d.conductance || !d.capacitance) {
            throw std::runtime_error("Missing OSDI evaluation function");
        }
        if (d.state_count || !d.node_count) {
            throw std::runtime_error("Unsupported OSDI state or node layout");
        }
        for (Word i = 0; i < d.node_count; ++i) {
            if (d.nodes[i].flow) throw std::runtime_error("OSDI flow unknowns are unsupported");
        }

        const std::lock_guard lock(native_calls);
        prepare_callbacks(owner->library);
        std::unordered_set<Word> seen;
        for (const auto& setting : settings) {
            const auto i = parameter_index(owner->models[index], setting);
            const auto id = owner->field_ids[index][i];
            if (!seen.insert(id).second) {
                throw std::invalid_argument("Duplicate OSDI setting " + setting.name);
            }
            const auto scope = owner->models[index].parameters[i].scope;
            const Word flags = set_value | (scope == Scope::instance ? set_instance : 0);
            void* target = d.access(instance.get(), model.get(), id, flags);
            if (!target) throw std::runtime_error("Cannot set OSDI parameter " + setting.name);
            std::memcpy(target, &setting.value, sizeof(double));
        }
        abi::Setup model_setup{}, instance_setup{};
        d.setup_model(this, model.get(), &parameters, &model_setup);
        check_setup(model_setup, "model");
        d.setup_instance(this, instance.get(), model.get(), kelvin, d.terminal_count,
                         &parameters, &instance_setup);
        check_setup(instance_setup, "instance");
        read_connections();
        connect();
    }

    void read_connections() {
        if (d.collapse_count == 0) return;
        if (!d.pairs || d.collapsed_offset >= d.instance_bytes ||
            d.collapse_count > d.instance_bytes - d.collapsed_offset) {
            throw std::runtime_error("Invalid OSDI collapse table");
        }
        const auto* active = static_cast<const unsigned char*>(instance.get()) + d.collapsed_offset;
        for (Word i = 0; i < d.collapse_count; ++i) {
            const auto pair = d.pairs[i];
            if (pair.first >= d.node_count || (pair.second != absent && pair.second >= d.node_count)) {
                throw std::runtime_error("Invalid OSDI node pair");
            }
            if (active[i]) {
                Collapse connection{pair.first, {}};
                if (pair.second != absent) connection.second = pair.second;
                collapsed.push_back(connection);
            }
        }
    }

    template<class T>
    void write(Word offset, Word index, T value) {
        if (offset > d.instance_bytes || index >= (d.instance_bytes - offset) / sizeof(T)) {
            throw std::runtime_error("Invalid OSDI instance offset");
        }
        auto* base = static_cast<std::byte*>(instance.get()) + offset;
        std::memcpy(base + sizeof(T) * index, &value, sizeof(T));
    }

    void connect() {
        solution.resize(d.node_count);
        result.currents.resize(d.node_count);
        result.charges.resize(d.node_count);
        for (Word i = 0; i < d.node_count; ++i) write(d.mapping_offset, i, i);
        if (d.entry_count && !d.entries) throw std::runtime_error("Missing OSDI Jacobian table");
        // Allocate once. Native pointers always target our own scratch space,
        // independent of the host matrix's lifetime and sparsity pattern.
        result.jacobian.resize(d.entry_count);
        for (Word i = 0; i < d.entry_count; ++i) {
            const auto& entry = d.entries[i];
            if (entry.nodes.first >= d.node_count || entry.nodes.second >= d.node_count) {
                throw std::runtime_error("Invalid OSDI Jacobian coordinate");
            }
            auto& out = result.jacobian[i];
            out.row = entry.nodes.first;
            out.column = entry.nodes.second;
            write(d.conductance_offset, i, &out.conductance);
            if (entry.capacitance_offset != absent) {
                write(entry.capacitance_offset, 0, &out.capacitance);
            }
        }
    }

    void load_noise(double frequency) {
        if (!d.noise_count) return;
        if (!d.noise || !d.noise_density) throw std::runtime_error("Missing OSDI noise table or callback");
        for (Word i = 0; i < d.noise_count; ++i) {
            const auto [p, n] = d.noise[i].nodes;
            if (p >= d.node_count || (n != absent && n >= d.node_count)) {
                throw std::runtime_error("Invalid OSDI noise terminal");
            }
            result.noise.push_back({p, n == absent ? std::nullopt : std::optional{n}, 0.0});
        }
        // A missing write must not return the value from an earlier frequency.
        powers.assign(d.noise_count, std::numeric_limits<double>::quiet_NaN());
        log_powers.resize(d.noise_count);
        d.noise_density(instance.get(), model.get(), frequency, powers.data(), log_powers.data());
        for (Word i = 0; i < d.noise_count; ++i) {
            if (!std::isfinite(powers[i]) || powers[i] < 0.0) {
                throw std::runtime_error("Invalid OSDI noise density");
            }
            result.noise[i].power = powers[i];
        }
    }

    const Evaluation& evaluate(std::span<const double> potentials, Analysis analysis, double time,
                               std::optional<double> frequency = {}) {
        if (potentials.size() != d.node_count) throw std::invalid_argument("OSDI node count mismatch");
        check_finite(potentials);
        std::ranges::copy(potentials, solution.begin());
        if (!std::isfinite(time)) throw std::invalid_argument("Invalid OSDI time");
        Word mode = dc | static_point;
        if (analysis == Analysis::ac) mode = ac;
        if (analysis == Analysis::transient) {
            if (d.bound_step_offset != absent) throw std::runtime_error("OSDI $bound_step is unsupported");
            mode = transient;
        }
        if (frequency) mode = noise | calc_noise;
        abi::Simulation info{parameters, time, solution.data(), nullptr, nullptr,
                             residuals | derivatives | mode};
        void* inst = instance.get();
        void* mod = model.get();
        const std::lock_guard lock(native_calls);
        const auto flags = d.evaluate(this, inst, mod, &info);
        if (flags & fatal) throw std::runtime_error("Fatal OSDI evaluation error");
        result.limited = flags & limited;
        result.finish_requested = flags & finish;
        result.stop_requested = flags & stop;
        result.noise.clear();
        if (frequency && !result.limited && !result.finish_requested && !result.stop_requested) {
            load_noise(*frequency);
        }

        std::ranges::fill(result.currents, 0.0);
        std::ranges::fill(result.charges, 0.0);
        for (auto& entry : result.jacobian) entry.conductance = entry.capacitance = 0.0;
        d.currents(inst, mod, result.currents.data());
        d.charges(inst, mod, result.charges.data());
        d.conductance(inst, mod);
        d.capacitance(inst, mod, 1.0);
        check_finite(result.currents);
        check_finite(result.charges);
        for (const auto& entry : result.jacobian) {
            if (!std::isfinite(entry.conductance) || !std::isfinite(entry.capacitance)) {
                throw std::runtime_error("Nonfinite OSDI derivative");
            }
        }
        return result;
    }
};

Instance::Instance(const Catalog& catalog, std::string_view name, double kelvin,
                   const std::vector<Setting>& settings)
    : data_(std::make_unique<Data>(catalog.data_, catalog.data_->index(name), kelvin, settings)) {}

Instance::~Instance() = default;
Instance::Instance(Instance&&) noexcept = default;
Instance& Instance::operator=(Instance&&) noexcept = default;

std::size_t Instance::node_count() const noexcept { return data_->d.node_count; }

const std::vector<Collapse>& Instance::collapsed() const noexcept { return data_->collapsed; }

const Evaluation& Instance::evaluate(std::span<const double> potentials, Analysis analysis, double time) {
    return data_->evaluate(potentials, analysis, time);
}

const Evaluation& Instance::evaluate_noise(std::span<const double> potentials, double frequency) {
    if (!std::isfinite(frequency) || frequency <= 0.0) {
        throw std::invalid_argument("Invalid OSDI noise frequency");
    }
    return data_->evaluate(potentials, Analysis::ac, 0.0, frequency);
}

}  // namespace kirimaspice::osdi
