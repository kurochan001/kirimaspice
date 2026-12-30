// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/output/raw_plot_writer.hpp
#pragma once

#include "kirimaspice/output/data_table_writer.hpp"
#include "kirimaspice/output/signal_names.hpp"

#include <string>

namespace kirimaspice::output {

/// What a raw file says of a plot besides its signals, in the words of
/// ngspice-47 (run 2026-12-27)
struct RawPlotKind {
    std::string name;            ///< Transient Analysis
    std::string scale;           ///< time, v(v-sweep); empty for a plot without a scale, as an operating point
    std::string scale_quantity;  ///< time, voltage
    bool complex = false;        ///< that of AC, also when every signal is real
};

/// Signal spelling and quantity shared by raw plots and waveform archives.
FileSignal plot_signal(const DataTable::Column& column);

/// The Date: line of a raw file, for now
std::string raw_file_date();

/// Writes the plot of a write command to a SPICE3 raw file, in the form of
/// ngspice-47: the scale and the columns of the table, binary, or as text with
/// 15 digits behind the point (request.ascii), behind what the file holds or in
/// its place (request.append). A column with the name of the scale is not written
/// again. Columns with one scale of their own, v(b)[2,4], have it in place of
/// that of the table. Throws OutputFileError when `path`, which takes the place
/// of request.path, cannot be written, and std::runtime_error when the columns
/// have not all the same scale.
void write_raw_plot(const std::string& path, const DataFileRequest& request, const std::string& title,
                    const RawPlotKind& kind, const DataTable& table);

}  // namespace kirimaspice::output
