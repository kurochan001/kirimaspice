// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <new>
#include <optional>
#include <type_traits>
#include <utility>

namespace kirimaspice::core {

/// Keeps the result of a costly function at its last argument. An analysis
/// evaluates a device several times at the same voltages: the current and the
/// charges of one stamp, the check of Kirchhoff's current law at the solution
/// of an iteration and the next iteration, which starts there, and the accepted
/// solution and the first iteration of the next time step.
///
/// The function must depend on nothing else; call reset() when it changes.
/// Not for calls from several threads at the same time.
template <typename Argument, typename Result>
class LastResult {
public:
    /// The result at the argument, from compute() unless it is the last one
    template <typename Compute>
    const Result& at(const Argument& argument, Compute&& compute) {
        if (!argument_ || !(*argument_ == argument)) {
            argument_.reset();  // compute() may throw
            // Built in its place, not copied to it
            ::new (static_cast<void*>(&result_)) Result(std::forward<Compute>(compute)());
            argument_ = argument;
        }
        return result_;
    }
    /// The last result if it is that at the argument, or none
    const Result* known(const Argument& argument) const {
        return argument_ && *argument_ == argument ? &result_ : nullptr;
    }
    void reset() { argument_.reset(); }

private:
    static_assert(std::is_trivially_destructible_v<Result>);  // for at()
    std::optional<Argument> argument_;
    Result result_{};
};

}  // namespace kirimaspice::core
