// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "hdf5_writer.hpp"
#include <hdf5.h>

#include <algorithm>
#include <cstdint>
#include <functional>
#include <random>
#include <span>
#include <vector>

namespace kirimaspice::output {
namespace {
namespace fs = std::filesystem;

void check(herr_t status) {
    if (status < 0) throw OutputFileError("HDF5 operation failed");
}

// Release every identifier on exceptions. Close datasets and the file
// explicitly before publishing so late write errors are reported.
struct Handle {
    Handle(hid_t id, herr_t (*release)(hid_t)) : id(id), release(release) {
        if (id < 0) throw OutputFileError("Cannot create HDF5 object");
    }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    ~Handle() { try_close(); }
    operator hid_t() const { return id; }
    herr_t try_close() {
        if (id >= 0) status = release(std::exchange(id, -1));
        return status;
    }
    void close() { check(try_close()); }
    hid_t id;
    herr_t (*release)(hid_t);
    herr_t status = 0;
};

struct TextType : Handle {
    TextType() : Handle(H5Tcopy(H5T_C_S1), H5Tclose) {
        check(H5Tset_size(id, H5T_VARIABLE));
        check(H5Tset_cset(id, H5T_CSET_UTF8));
    }
};

void attribute(hid_t group, const char* name, hid_t type, hid_t memory, const void* value) {
    Handle scalar(H5Screate(H5S_SCALAR), H5Sclose);
    Handle attr(H5Acreate2(group, name, type, scalar, H5P_DEFAULT, H5P_DEFAULT), H5Aclose);
    check(H5Awrite(attr, memory, value));
    attr.close();
}

void text(hid_t group, const char* name, const std::string& value) {
    TextType type;
    const auto* bytes = value.c_str();
    attribute(group, name, type, type, &bytes);
}

void number(hid_t group, const char* name, std::uint64_t value) {
    attribute(group, name, H5T_STD_U64LE, H5T_NATIVE_UINT64, &value);
}

void count(hid_t group, const char* name, std::uint16_t value) {
    attribute(group, name, H5T_STD_U16LE, H5T_NATIVE_UINT16, &value);
}

void real(hid_t group, const char* name, Real value) {
    attribute(group, name, H5T_IEEE_F64LE, H5T_NATIVE_DOUBLE, &value);
}

// The functions borrow a solver result until the plot is written.
struct Row {
    FileSignal signal;
    std::function<Real(std::size_t)> at;
};
using Rows = std::vector<Row>;

void labels(hid_t group, const char* name, const Rows& rows, std::string FileSignal::*field) {
    std::vector<const char*> labels;
    for (const auto& row : rows) labels.push_back((row.signal.*field).c_str());
    TextType type;
    const hsize_t length = labels.size();
    Handle space(H5Screate_simple(1, &length, nullptr), H5Sclose);
    Handle dataset(H5Dcreate2(group, name, type, space, H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT), H5Dclose);
    if (length) check(H5Dwrite(dataset, type, H5S_ALL, H5S_ALL, H5P_DEFAULT, labels.data()));
    dataset.close();
}

// Transpose one chunk at a time, independent of the signal and point counts.
void values(hid_t group, const Rows& rows, hsize_t points) {
    const hsize_t shape[]{rows.size(), points};
    Handle space(H5Screate_simple(2, shape, nullptr), H5Sclose);
    Handle options(H5Pcreate(H5P_DATASET_CREATE), H5Pclose);
    const hsize_t width = std::min<hsize_t>(points, 4096);
    if (width && !rows.empty()) {
        const hsize_t chunk[]{1, width};
        check(H5Pset_chunk(options, 2, chunk));
        check(H5Pset_shuffle(options));
        check(H5Pset_deflate(options, 1));
    }
    Handle data(H5Dcreate2(group, "values", H5T_IEEE_F64LE, space, H5P_DEFAULT, options, H5P_DEFAULT), H5Dclose);
    DenseVector buffer(width);
    for (hsize_t row = 0; row < rows.size(); ++row) {
        for (hsize_t start = 0; start < points; start += width) {
            const hsize_t length = std::min(width, points - start);
            for (hsize_t i = 0; i < length; ++i) buffer[i] = rows[row].at(start + i);
            const hsize_t offset[]{row, start}, size[]{1, length};
            check(H5Sselect_hyperslab(space, H5S_SELECT_SET, offset, nullptr, size, nullptr));
            Handle slice(H5Screate_simple(1, &length, nullptr), H5Sclose);
            check(H5Dwrite(data, H5T_NATIVE_DOUBLE, slice, space, H5P_DEFAULT, buffer.data()));
        }
    }
    if (data.try_close() < 0) throw OutputFileError("HDF5 could not flush waveform data");
}

template<class Point>
void signals(Rows& rows, const SavedSignals& saved, std::span<const Point> points) {
    const auto nodes = saved.node_names();
    for (std::size_t i = 1; i < nodes.size(); ++i) {
        rows.push_back({{voltage_signal(nodes[i]), "voltage", "V"}, [points, k = i - 1](std::size_t p) {
            const auto& v = points[p].node_voltages;
            return k < v.size() ? v[k] : 0.0;
        }});
    }
    const auto branches = saved.branch_names();
    for (std::size_t i = 0; i < branches.size(); ++i) {
        rows.push_back({branch_signal(branches[i]), [points, i](std::size_t p) {
            const auto& v = points[p].branch_currents;
            return i < v.size() ? v[i] : 0.0;
        }});
    }
}

FileSignal swept(const DCSweepConfig& sweep) {
    const auto name = lower_case(sweep.source_name);
    std::string unit;
    if (!sweep.parameter) {
        if (name.starts_with('v')) unit = "V";
        else if (name.starts_with('i')) unit = "A";
        else if (name.starts_with('r')) unit = "ohm";
        else if (name == "temp") unit = "degC";
    }
    return {sweep.source_name, "sweep", unit};
}

class Archive final : public Hdf5Writer {
public:
    explicit Archive(const std::string& path) {
        const auto file = fs::absolute(path);
        if (fs::symlink_status(file).type() != fs::file_type::not_found || file.filename().empty())
            throw OutputFileError("--hdf5-out needs an unused file name: " + path);
        destination = fs::canonical(file.parent_path()) / file.filename();
        // This batch executable is the sole HDF5 user. Own the shutdown:
        // after a failed file close the default exit handler in 1.14.6
        // repeatedly tries to flush the same unwritable file.
        check(H5dont_atexit());
        check(H5Eset_auto2(H5E_DEFAULT, nullptr, nullptr));
        for (auto filter : {H5Z_FILTER_SHUFFLE, H5Z_FILTER_DEFLATE}) {
            unsigned flags = 0;
            if (H5Zfilter_avail(filter) <= 0 || H5Zget_filter_info(filter, &flags) < 0 ||
                !(flags & H5Z_FILTER_CONFIG_ENCODE_ENABLED))
                throw OutputFileError("HDF5 needs Shuffle and DEFLATE encoders");
        }
    }
    ~Archive() override {
        const bool closed = !file_ || file_->try_close() >= 0;
        if (!temporary_.empty()) {
            std::error_code ignored;
            fs::remove(temporary_, ignored);
            fs::remove(temporary_.parent_path(), ignored);
        }
        if (closed) H5close();
    }

    void begin_run(Real temperature_c, Step step) override {
        if (run_) ++*run_;
        else run_ = 0;
        temperature_ = temperature_c;
        step_ = std::move(step);
    }

    void operating_point(const SavedSignals& saved, const DCSweepPoint& point) override {
        DCSweepPoint kept{};
        kept.node_voltages = saved.nodes(point.node_voltages);
        kept.branch_currents = saved.branches(point.branch_currents, point.device_values);
        Rows rows;
        signals(rows, saved, std::span<const DCSweepPoint>(&kept, 1));
        plot("op", "DC Operating Point", 0, rows, 1);
    }

    void sweep(const SavedSignals& saved, const DCSweepConfig& sweep, const DCSweepResult& result) override {
        const auto& points = result.points;
        if (points.empty()) return;
        Rows rows{{swept(sweep), [&](std::size_t i) { return points[i].sweep_value; }}};
        if (sweep.nested_sweep)
            rows.push_back({swept(*sweep.nested_sweep), [&](std::size_t i) { return points[i].nested_sweep_value.value_or(0.0); }});
        signals(rows, saved, std::span(points));
        plot("dc", sweep.nested_sweep ? "DC Sweep (2D)" : "DC Sweep", sweep.nested_sweep ? 2 : 1, rows, points.size());
    }

    void transient(const SavedSignals& saved, const solvers::TransientResult& result) override {
        if (result.timepoints.empty()) return;
        Rows rows{{{"time", "time", "s"}, [&](std::size_t i) { return result.timepoints[i].time; }}};
        signals(rows, saved, std::span(result.timepoints));
        plot("tran", "Transient Analysis", 1, rows, result.timepoints.size());
    }

    void noise(const RawPlotKind& kind, const DataTable& table) override {
        Rows rows;
        const bool density = !kind.scale.empty();
        if (density)
            rows.push_back({{kind.scale, kind.scale_quantity, "Hz"}, [&](std::size_t i) { return table.scale[i]; }});
        for (const auto& column : table.columns) {
            if (util::equals_icase(column.name, table.scale_name)) continue;
            if (column.values.size() != table.scale.size()) throw OutputFileError("Inconsistent noise plot length");
            rows.push_back({plot_signal(column), [&column](std::size_t i) { return column.values[i]; }});
        }
        plot(density ? "noise_density" : "noise_total", kind.name, density ? 1 : 0, rows, table.scale.size());
    }

    void finish() override {
        if (!file_) throw OutputFileError("--hdf5-out requires an operating point, DC sweep, transient or noise analysis");
        number(*file_, "plot_count", plots_);
        check(H5Fflush(*file_, H5F_SCOPE_LOCAL));
        file_->close();
        // Publish a closed file without replacing a name claimed during the run.
        std::error_code error;
        fs::create_hard_link(temporary_, destination, error);
        if (error) throw OutputFileError("Cannot publish HDF5 file " + destination.string() + ": " + error.message());
    }

private:
    void start() {
        // H5Fcreate can leave a partial file even when it returns no
        // handle. Reserve a fresh directory first so that file is ours.
        const auto directory = destination.parent_path() / (".kirimaspice-" + std::to_string(std::random_device{}()) + ".tmp");
        std::error_code error;
        if (!fs::create_directory(directory, error))
            throw OutputFileError("Cannot create temporary directory for " + destination.string());
        temporary_ = directory / "waveforms.h5";
        file_.emplace(H5Fcreate(temporary_.string().c_str(), H5F_ACC_EXCL, H5P_DEFAULT, H5P_DEFAULT), H5Fclose);
        text(*file_, "format", "kirimaspice.waveforms");
        count(*file_, "schema_major", 1);
        count(*file_, "schema_minor", 0);
        text(*file_, "generator", "kirimaspice " KIRIMASPICE_VERSION);
        Handle group(H5Gcreate2(*file_, "plots", H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT), H5Gclose);
    }

    void plot(const std::string& kind, const std::string& title, std::uint16_t axes,
              const Rows& rows, std::size_t points) {
        if (!file_) start();
        const auto path = "plots/" + std::to_string(plots_);
        Handle group(H5Gcreate2(*file_, path.c_str(), H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT), H5Gclose);
        text(group, "kind", kind);
        text(group, "title", title);
        number(group, "run_index", *run_);
        real(group, "temperature_C", temperature_);
        count(group, "axis_count", axes);
        if (step_) {
            text(group, "step_name", step_->first);
            real(group, "step_value", step_->second);
        }
        labels(group, "names", rows, &FileSignal::name);
        labels(group, "quantities", rows, &FileSignal::quantity);
        labels(group, "units", rows, &FileSignal::unit);
        values(group, rows, points);
        group.close();
        ++plots_;
    }

    fs::path temporary_;
    std::optional<Handle> file_;
    std::optional<std::uint64_t> run_;
    std::uint64_t plots_ = 0;
    Real temperature_ = 0;
    Step step_;
};

}  // namespace

std::unique_ptr<Hdf5Writer> open_hdf5(const std::string& path) {
    return std::make_unique<Archive>(path);
}

}  // namespace kirimaspice::output
