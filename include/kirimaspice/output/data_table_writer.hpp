// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/output/data_table_writer.hpp
#pragma once

#include "kirimaspice/core/types.hpp"

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace kirimaspice::output {

/// Signals of one analysis against its scale: the time, the frequency or the
/// swept value
struct DataTable {
    struct Column {
        std::string name;
        std::vector<Real> values;
        std::vector<Real> imaginary = {};  ///< as many, for a complex signal, or none
        /// In place of the scale of the table: that of v(b)[2,4]
        std::shared_ptr<const WaveformScale> scale = {};
        std::string quantity = {};  ///< for a raw file, when the name does not tell it
    };
    std::string scale_name;
    std::vector<Real> scale;
    std::vector<Column> columns;
};

/// Writes `request.text`, at the end of the file when request.append is set
/// @throws OutputFileError when the file cannot be opened
void write_text_file(const std::string& path, const DataFileRequest& request);

/// Why the wrdata command may not write to a path, or nothing when it may. A
/// netlist names this file, not the person who runs it, so it must lie in the
/// folder where the program was started, or below it, with symbolic links
/// followed, and no part of the path may be hidden (begin with a point). It may
/// not be the netlist itself.
std::optional<std::string> refused_data_file(const std::string& path, const std::string& netlist);

/// Writes the file of a wrdata command, in the form of ngspice-47 (run
/// 2026-12-25): a line for each point and in it, for each column, the scale and
/// the value, or the scale, the real and the imaginary part. With `one_scale`
/// the scale stands in the first column only, and with `with_names` the first
/// line holds the names. Throws OutputFileError when `path`, which takes the
/// place of request.path, cannot be written, and std::runtime_error when the
/// columns have not as many values, or with `one_scale` not the same scale.
void write_data_table(const std::string& path, const DataFileRequest& request, const DataTable& table);

}  // namespace kirimaspice::output
