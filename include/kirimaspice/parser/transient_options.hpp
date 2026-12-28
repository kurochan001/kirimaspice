// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/parser/transient_options.hpp
#pragma once

#include "kirimaspice/core/types.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace kirimaspice::parser {

/// An option of .OPTIONS that is one number, or one switch, of the transient
struct TransientNumber {
    using Settings = SimulationConfig::Transient;
    std::string_view name;  ///< in lower case
    std::variant<Real Settings::*, std::uint32_t Settings::*, std::optional<std::uint32_t> Settings::*, bool Settings::*> field;
};

inline constexpr std::array kTransientNumbers{
    TransientNumber{"adaptive_step", &TransientNumber::Settings::use_adaptive_timestep},
    TransientNumber{"maxord", &TransientNumber::Settings::max_order},
    TransientNumber{"trtol", &TransientNumber::Settings::trtol},
    TransientNumber{"chgtol", &TransientNumber::Settings::chgtol},
    TransientNumber{"lte_reltol", &TransientNumber::Settings::lte_reltol},
    TransientNumber{"lte_abstol", &TransientNumber::Settings::lte_abstol},
    TransientNumber{"reltol", &TransientNumber::Settings::reltol},
    TransientNumber{"abstol", &TransientNumber::Settings::abstol},
    TransientNumber{"vntol", &TransientNumber::Settings::vntol},
    TransientNumber{"itl4", &TransientNumber::Settings::max_iterations},
    TransientNumber{"itl5", &TransientNumber::Settings::max_timesteps},
};

/// The options METHOD and ERROR_EST, whose value is a word
struct TransientWord {
    using Settings = SimulationConfig::Transient;
    std::string_view name;  ///< in lower case
    /// Takes a word, in lower case. @return false when it is none of the option's
    bool (*set)(Settings& settings, std::string_view word);
    /// The word for the present setting
    std::string (*get)(const Settings& settings);
    /// One word for each setting, of the several that some have
    std::vector<std::string> (*words)();
};
extern const std::array<TransientWord, 2> kTransientWords;

/// A time of the line .TRAN
struct TransientTime {
    using Settings = SimulationConfig::Transient;
    std::string_view name;  ///< in lower case
    Real Settings::*field;
};

inline constexpr std::array kTransientTimes{
    TransientTime{"tstep", &TransientTime::Settings::initial_step},
    TransientTime{"tmax", &TransientTime::Settings::max_step},
    TransientTime{"tstop", &TransientTime::Settings::end_time},
};

/// @throws std::invalid_argument for settings with which no transient can run
void check_transient_settings(const SimulationConfig::Transient& settings);

}  // namespace kirimaspice::parser
