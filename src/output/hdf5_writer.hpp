// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include "kirimaspice/output/output_error.hpp"
#include "kirimaspice/output/raw_plot_writer.hpp"
#include "kirimaspice/output/saved_signals.hpp"

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace kirimaspice::output {

/// One batch invocation, shared by all temperatures, steps and resets.
/// Only the enabled CLI needs the HDF5 library or its headers.
class Hdf5Writer {
public:
    using Step = std::optional<std::pair<std::string, Real>>;
    virtual ~Hdf5Writer() = default;
    virtual void begin_run(Real temperature_c, Step step) = 0;
    virtual void operating_point(const SavedSignals&, const DCSweepPoint&) = 0;
    virtual void sweep(const SavedSignals&, const DCSweepConfig&, const DCSweepResult&) = 0;
    virtual void transient(const SavedSignals&, const solvers::TransientResult&) = 0;
    virtual void noise(const RawPlotKind&, const DataTable&) = 0;
    virtual void finish() = 0;

    void check_other_path(const std::string& path) const {
        std::error_code error;
        const auto file = std::filesystem::weakly_canonical(std::filesystem::absolute(path), error);
        if (error || file == destination)
            throw OutputFileError("--hdf5-out conflicts with another output file: " + path);
    }

protected:
    std::filesystem::path destination;
};

#ifdef KIRIMASPICE_WITH_HDF5
std::unique_ptr<Hdf5Writer> open_hdf5(const std::string& path);
#else
inline std::unique_ptr<Hdf5Writer> open_hdf5(const std::string&) {
    throw OutputFileError("--hdf5-out requires a build with KIRIMASPICE_WITH_HDF5=ON");
}
#endif

}  // namespace kirimaspice::output
