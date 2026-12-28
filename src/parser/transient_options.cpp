// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/parser/transient_options.cpp
#include "kirimaspice/parser/transient_options.hpp"

#include <algorithm>
#include <iterator>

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

}  // namespace kirimaspice::parser
