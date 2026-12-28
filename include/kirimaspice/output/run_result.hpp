// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/output/run_result.hpp
#pragma once

#include "kirimaspice/core/matrix_types.hpp"
#include "kirimaspice/core/types.hpp"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace kirimaspice::output {

/// The file of --result: what a run read, measured and reported, and how it
/// ended, as one JSON object for another program (docs/RUN_RESULT.md)
class RunResult {
public:
    /// Writes the file at once, without an exit code, so that the result of an
    /// earlier run is not taken for that of this one, and a file that cannot be
    /// written is found before the analyses.
    /// @throws OutputFileError if the file cannot be written, or holds something
    ///         else than such a result
    RunResult(std::string path, const std::vector<std::string>& arguments);
    ~RunResult();

    const std::string& path() const { return path_; }

    /// A file that was read; one that is known already counts once
    void read(const std::string& path, const std::string& sha256);

    /// What the measures from here on belong to: the value of .STEP, and the
    /// temperature in °C where a netlist has several
    void at(std::optional<std::pair<std::string, Real>> step, std::optional<Real> celsius);

    /// The measures of an analysis, `dc`, `tran`, `ac` and so on, or `param`
    /// for those of several; and the outer source of a nested sweep
    void measured(const std::string& analysis, const std::vector<MeasureResult>& measures, const std::string& outer_source = "");

    /// The final failure, including the last accepted time and trial width for a transient step.
    void nonconvergence(const std::string& analysis, const std::vector<std::string>& nodes,
                        std::optional<std::pair<Real, Real>> failed_step = std::nullopt);

    /// A message on standard error, `warning` or `error`
    void message(const std::string& level, const std::string& text);

    /// Writes the file with the exit code.
    /// @throws OutputFileError
    void finish(int exit_code);

private:
    struct Document;
    void write() const;
    std::string path_;
    std::unique_ptr<Document> document_;
};

}  // namespace kirimaspice::output
