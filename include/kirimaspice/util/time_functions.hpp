// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/util/time_functions.hpp
#pragma once
#include <array>
#include <cstddef>
#include <string_view>

namespace kirimaspice::util {

/// What a function of an element's expression does with the values that its
/// argument x has at other times
enum class TimeFunction { DERIVATIVE, INTEGRAL, DELAY };

/// The arguments of these functions: x; of an integral its value at the start,
/// the condition that takes it back there, and the width and the lower end of
/// the range it is folded into; of a delay its time and the longest it can be
enum class TimeArgument { X, INITIAL, RESET, MODULUS, OFFSET, DELAY, LONGEST };
inline constexpr std::size_t kTimeArguments = 7;

/// A value for each TimeArgument
template <typename T>
class ByTimeArgument {
public:
    T& operator[](TimeArgument which) { return values_[static_cast<std::size_t>(which)]; }
    const T& operator[](TimeArgument which) const { return values_[static_cast<std::size_t>(which)]; }
    auto begin() { return values_.begin(); }
    auto end() { return values_.end(); }

private:
    std::array<T, kTimeArguments> values_{};
};

/// The name of such a function and the arguments it takes, in their order
struct TimeFunctionForm {
    std::string_view name;
    TimeFunction function;
    std::size_t least;  ///< arguments of a call
    std::size_t most;
    std::array<TimeArgument, 4> arguments;
};

/// The one list of them: a .FUNC of the same name takes the place of one
inline constexpr std::array<TimeFunctionForm, 6> kTimeFunctions{{
    {"ddt", TimeFunction::DERIVATIVE, 1, 1, {TimeArgument::X}},
    {"sdt", TimeFunction::INTEGRAL, 1, 3, {TimeArgument::X, TimeArgument::INITIAL, TimeArgument::RESET}},
    {"idt", TimeFunction::INTEGRAL, 1, 3, {TimeArgument::X, TimeArgument::INITIAL, TimeArgument::RESET}},
    {"idtmod", TimeFunction::INTEGRAL, 1, 4,
     {TimeArgument::X, TimeArgument::INITIAL, TimeArgument::MODULUS, TimeArgument::OFFSET}},
    {"delay", TimeFunction::DELAY, 2, 3, {TimeArgument::X, TimeArgument::DELAY, TimeArgument::LONGEST}},
    {"absdelay", TimeFunction::DELAY, 2, 3, {TimeArgument::X, TimeArgument::DELAY, TimeArgument::LONGEST}},
}};

}  // namespace kirimaspice::util
