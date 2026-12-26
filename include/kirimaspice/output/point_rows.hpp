// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include "kirimaspice/core/matrix_types.hpp"

#include <algorithm>
#include <cstddef>
#include <fstream>
#include <vector>

namespace kirimaspice::output {

/// Collects what a writer has for each point and hands it to the file in large
/// parts: a stream takes its time for every call and every small part.
/// @tparam Buffer a contiguous container of characters or numbers
template <class Buffer>
class CollectedOutput {
public:
    explicit CollectedOutput(std::ofstream& out) : out_(out) {}

    Buffer& buffer() { return buffer_; }

    /// After each point
    void end_point() {
        if (buffer_.size() * sizeof(*buffer_.data()) >= kPart) write();
    }

    /// After the last one
    void write() {
        out_.write(reinterpret_cast<const char*>(buffer_.data()),
                   static_cast<std::streamsize>(buffer_.size() * sizeof(*buffer_.data())));
        buffer_.clear();
    }

private:
    static constexpr std::size_t kPart = std::size_t{1} << 16;  // bytes
    std::ofstream& out_;
    Buffer buffer_;
};

/// Calls `use` for the values of a point in the order of the variables: `nodes`
/// voltages and `branches` currents, 0 for those that the point does not have
template <class Point, class Use>
void for_each_value(const Point& point, std::size_t nodes, std::size_t branches, Use use) {
    const auto part = [&](const DenseVector& values, std::size_t count) {
        const std::size_t present = std::min(count, values.size());
        for (std::size_t i = 0; i < present; ++i) use(values[i]);
        for (std::size_t i = present; i < count; ++i) use(Real{0.0});
    };
    part(point.node_voltages, nodes);
    part(point.branch_currents, branches);
}

}  // namespace kirimaspice::output
