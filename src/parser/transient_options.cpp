// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/parser/transient_options.cpp
#include "kirimaspice/parser/transient_options.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <stdexcept>

namespace kirimaspice::parser {

using Settings = SimulationConfig::Transient;

// Of the words for one setting, the first is the one that is shown

struct MethodWord {
    std::string_view word;
    IntegrationMethod method;
    bool automatic = false;  // the order of the formula, with adaptive steps
};
static constexpr MethodWord kMethods[] = {
    {"auto", IntegrationMethod::TRAPEZOIDAL, true},
    {"trap", IntegrationMethod::TRAPEZOIDAL},
    {"trapezoidal", IntegrationMethod::TRAPEZOIDAL},
    {"euler", IntegrationMethod::BACKWARD_EULER},
    {"be", IntegrationMethod::BACKWARD_EULER},
    {"bdf1", IntegrationMethod::BACKWARD_EULER},
    {"gear2", IntegrationMethod::GEAR2},
    {"gear", IntegrationMethod::GEAR2},
    {"bdf2", IntegrationMethod::GEAR2},
    {"gear3", IntegrationMethod::GEAR3},
    {"bdf3", IntegrationMethod::GEAR3},
    {"tr_bdf2", IntegrationMethod::TR_BDF2},
    {"trbdf2", IntegrationMethod::TR_BDF2},
    {"tr-bdf2", IntegrationMethod::TR_BDF2},
    {"ndf2", IntegrationMethod::NDF2},
};

struct ErrorWord {
    std::string_view word;
    ErrorEstimation estimation;
};
static constexpr ErrorWord kErrors[] = {
    {"predictor_corrector", ErrorEstimation::PREDICTOR_CORRECTOR},
    {"pc", ErrorEstimation::PREDICTOR_CORRECTOR},
    {"dvdt", ErrorEstimation::PREDICTOR_CORRECTOR},
    {"physical", ErrorEstimation::PHYSICAL},
    {"charge", ErrorEstimation::PHYSICAL},
    {"embedded", ErrorEstimation::PHYSICAL},
    {"combined", ErrorEstimation::COMBINED},
    {"both", ErrorEstimation::COMBINED},
};

static bool same(const MethodWord& a, const MethodWord& b) { return a.method == b.method && a.automatic == b.automatic; }
static bool same(const ErrorWord& a, const ErrorWord& b) { return a.estimation == b.estimation; }

template <class Entry, std::size_t N>
static std::vector<std::string> first_words(const Entry (&table)[N]) {
    std::vector<std::string> words;
    for (std::size_t k = 0; k < N; ++k) {
        if (std::none_of(table, table + k, [&](const Entry& before) { return same(before, table[k]); })) {
            words.emplace_back(table[k].word);
        }
    }
    return words;
}

const std::array<TransientWord, 2> kTransientWords{
    TransientWord{"method",
                  [](Settings& settings, std::string_view word) {
                      const auto found = std::ranges::find(kMethods, word, &MethodWord::word);
                      if (found == std::end(kMethods)) return false;
                      // ADAPTIVE_STEP controls the step size independently of METHOD.
                      // A named formula opts out of automatic order even when it is
                      // the fixed-step default (trap).
                      settings.method = found->method;
                      settings.adaptive_order = found->automatic;
                      return true;
                  },
                  [](const Settings& settings) {
                      return std::string(std::ranges::find_if(kMethods, [&](const MethodWord& entry) {
                          return settings.adaptive_order ? entry.automatic : !entry.automatic && entry.method == settings.method;
                      })->word);
                  },
                  [] { return first_words(kMethods); }},
    TransientWord{"error_est",
                  [](Settings& settings, std::string_view word) {
                      const auto found = std::ranges::find(kErrors, word, &ErrorWord::word);
                      if (found == std::end(kErrors)) return false;
                      settings.error_est = found->estimation;
                      return true;
                  },
                  [](const Settings& settings) {
                      return std::string(std::ranges::find(kErrors, settings.error_est, &ErrorWord::estimation)->word);
                  },
                  [] { return first_words(kErrors); }},
};

void check_transient_settings(const Settings& settings) {
    const auto refuse = [](const std::string& reason) { throw std::invalid_argument(reason); };
    const auto positive = [&](Real value, const char* name) {
        if (!(value > 0.0) || !std::isfinite(value)) refuse(fmt::format("{} must be a positive number", name));
    };
    positive(settings.initial_step, "TSTEP");
    positive(settings.max_step, "TMAX");
    positive(settings.end_time, "TSTOP");
    positive(settings.trtol, "TRTOL");
    positive(settings.chgtol, "CHGTOL");
    positive(settings.lte_reltol, "LTE_RELTOL");
    positive(settings.lte_abstol, "LTE_ABSTOL");
    positive(settings.abstol, "ABSTOL");
    positive(settings.vntol, "VNTOL");
    if (!(settings.reltol > 0.0 && settings.reltol < 1.0)) refuse("RELTOL must lie between 0 and 1");
    if (std::min(settings.initial_step, settings.max_step) < settings.min_step) {
        refuse(fmt::format("the step must not be shorter than {:g} s", settings.min_step));
    }
    if (settings.max_order < 1 || settings.max_order > 6) refuse("MAXORD must lie between 1 and 6");
    if (settings.max_iterations < 1) refuse("ITL4 must be at least 1");
}

}  // namespace kirimaspice::parser
