#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Inspect a kirimaspice waveform archive or print one signal and its axes as CSV."""

import argparse
import csv
import sys


def read_plots(archive):
    """Validate the archive structure without loading waveform samples."""
    root = archive.attrs
    if root.get("format") != "kirimaspice.waveforms":
        raise ValueError("not a kirimaspice waveform archive")
    if root.get("schema_major") != 1:
        raise ValueError("unsupported schema major version")
    if "schema_minor" not in root or "generator" not in root:
        raise ValueError("missing archive metadata")
    plots = archive["plots"]
    if root.get("plot_count") != len(plots) or len(plots) == 0:
        raise ValueError("inconsistent plot count")
    result = []
    for index in range(len(plots)):
        group = plots[str(index)]
        meta = group.attrs
        kind = meta.get("kind")
        allowed = {"op": (0,), "dc": (1, 2), "tran": (1,), "noise_density": (1,), "noise_total": (0,)}
        if kind not in allowed or meta.get("axis_count") not in allowed[kind]:
            raise ValueError(f"invalid axes for plot {index}")
        if any(key not in meta for key in ("title", "run_index", "temperature_C")):
            raise ValueError(f"incomplete plot {index}")
        if ("step_name" in meta) != ("step_value" in meta):
            raise ValueError(f"incomplete step information for plot {index}")
        values = group["values"]
        if values.ndim != 2 or values.dtype.str != "<f8":
            raise ValueError(f"invalid values array for plot {index}")
        rows, points = values.shape
        if rows < meta["axis_count"] or points == 0 or (not meta["axis_count"] and points != 1):
            raise ValueError(f"invalid plot dimensions for plot {index}")
        for key in ("names", "quantities", "units"):
            if key not in group or group[key].shape != (rows,):
                raise ValueError(f"missing or invalid {key} in plot {index}")
        result.append(group)
    return result


def extract(group, signal, start, count):
    """Read just the requested range of one signal and the coordinates."""
    values = group["values"]
    names = list(group["names"].asstr()[:])
    if names.count(signal) != 1:
        raise ValueError(f"expected exactly one signal named {signal}")
    indices = list(range(int(group.attrs["axis_count"])))
    row = names.index(signal)
    if row not in indices:
        indices.append(row)
    if start < 0 or count < 1 or start >= values.shape[1]:
        raise ValueError("invalid sample range")
    stop = min(values.shape[1], start + count)
    return [names[i] for i in indices], values[indices, start:stop].T


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("file")
    parser.add_argument("--plot", type=int, default=0)
    parser.add_argument("--signal", help="exact row name, for example 'v(out)'")
    parser.add_argument("--start", type=int, default=0)
    parser.add_argument("--count", type=int, default=1024)
    args = parser.parse_args()
    try:
        import h5py
    except ImportError:
        parser.error("this optional reader requires h5py")
    try:
        with h5py.File(args.file, "r") as h:
            plots = read_plots(h)
            if args.signal is None:
                for i, group in enumerate(plots):
                    print(i, group.attrs["kind"], group["values"].shape[1], *group["names"].asstr()[:])
                return
            if not 0 <= args.plot < len(plots):
                raise ValueError("plot index out of range")
            names, rows = extract(plots[args.plot], args.signal, args.start, args.count)
            writer = csv.writer(sys.stdout)
            writer.writerow(names)
            writer.writerows(rows)
    except (OSError, KeyError, ValueError, TypeError, AttributeError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
