// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <fstream>
#include <stdexcept>
#include <string>

namespace kirimaspice::output {

/// A file the writers cannot open, write or close: an error of the command
/// line or of the environment, not of an analysis, so the program ends with
/// the exit code of an input error (2)
class OutputFileError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

/// Closes `out` and throws an OutputFileError when a write to it, or the last
/// flush, failed (a full disk). A stream only records such a failure, so a
/// writer that does not ask leaves a file cut short without a message.
inline void close_output(std::ofstream& out, const std::string& filepath) {
    out.close();
    if (out.fail()) {
        throw OutputFileError("Failed to write output file: " + filepath);
    }
}

}  // namespace kirimaspice::output
