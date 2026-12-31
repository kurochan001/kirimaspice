#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Compare two trusted kirimaspice C libraries on both mixed-signal bridge decks.

    python3 tools/compare_bridges.py build-23/libkirimaspice_c.so build-26/libkirimaspice_c.so

Use a separate process per session. The host loops A/D outputs back to D/A
inputs of the same name with transport delay, at committed time points.
"""
import ctypes as c
import heapq
import json
import math
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile

DECKS = Path(__file__).resolve().parents[1] / "tests/validation/ngspice"


class Point(c.Structure):
    _fields_ = [("time", c.c_double), ("v", c.POINTER(c.c_double)), ("nv", c.c_size_t),
                ("i", c.POINTER(c.c_double)), ("ni", c.c_size_t)]


class Sample(c.Structure):
    _fields_ = [("logic", c.c_int), ("time", c.c_double), ("delay", c.c_double)]


class Drive(c.Structure):
    _fields_ = [("name", c.c_char_p), ("logic", c.c_int)]


def capture(library, deck):
    # One independent library per process. Use the original .control tran command.
    lib = c.CDLL(str(library))
    s = c.c_void_p()
    err = c.create_string_buffer(256)
    # Signatures follow include/kirimaspice/transient.h.
    handle, name, size = c.c_void_p, c.c_char_p, c.c_size_t
    signatures = {
        "begin_file": [name, c.POINTER(handle), name],
        "begin_file_with_inputs": [name, c.POINTER(Drive), size, c.POINTER(handle), name],
        "sample": [handle, size, c.POINTER(Sample)],
        "point": [handle, c.POINTER(Point)],
        "drive": [handle, name, c.c_int, name],
        "stop_time": [handle, c.POINTER(c.c_double)],
        "advance": [handle, c.c_double, name],
        "commit": [handle, name],
        "end": [handle],
    }
    for kind in ("node", "branch", "input", "output"):
        signatures[kind + "_name"] = [handle, size]
    for function, params in signatures.items():
        getattr(lib, "kirimaspice_transient_" + function).argtypes = params

    def api(func, *args, result=c.c_int):
        fn = getattr(lib, "kirimaspice_transient_" + func)
        fn.restype = result
        rc = fn(*args)
        if result == c.c_int and rc:
            raise RuntimeError(f"{func} {rc}: {err.value!r}")
        return rc

    def names(kind):
        values = []
        while (v := api(kind + "_name", s, c.c_size_t(len(values)), result=c.c_char_p)) is not None:
            values.append(v.decode())
        return values

    def samples():
        readings = {}
        for k, name in enumerate(outputs):
            value = Sample()
            api("sample", s, c.c_size_t(k), c.byref(value))
            readings[name] = value
        return readings

    # The A/D nodes are independent of the D/A drives in these two decks.
    # Feed the operating point logic back to like-named D/A signals at t=0.
    api("begin_file", deck.encode(), c.byref(s), err)
    try:
        inputs, outputs = names("input"), names("output")
        initial = samples()
    finally:
        api("end", s, result=None)
    if not inputs or not outputs or not set(inputs) <= set(outputs):
        raise ValueError("cannot connect ADC and DAC signals")
    drives = (Drive * len(inputs))(*(Drive(n.encode(), initial[n].logic) for n in inputs))
    api("begin_file_with_inputs", deck.encode(), drives, c.c_size_t(len(inputs)), c.byref(s), err)
    try:
        stop, point = c.c_double(), Point()
        api("stop_time", s, c.byref(stop))
        nodes, branches = names("node"), names("branch")
        if any(initial[n].logic != v.logic for n, v in samples().items()):
            raise ValueError("initial logic did not settle")
        prev = {k: v.logic for k, v in initial.items()}
        events, changes = [], []
        last = -1.0
        with open("analog.bin", "wb") as analog, open("logic.bin", "wb") as logic:
            for k in range(100_000):
                api("point", s, c.byref(point))
                now = point.time
                if now <= last or now > stop.value or (k == 0 and now != 0.0):
                    raise ValueError(f"invalid time {now} after {last}")
                if len(nodes) != point.nv or len(branches) != point.ni:
                    raise ValueError("point dimensions changed")
                values = [now, *point.v[:point.nv], *point.i[:point.ni]]
                for name, sample in samples().items():
                    values.extend([sample.time, sample.delay])
                    logic.write(bytes([sample.logic]))
                    if sample.logic != prev[name]:
                        prev[name] = sample.logic
                        due = sample.time + sample.delay
                        changes.append((name, sample.logic, sample.time, sample.delay))
                        if name in inputs:
                            heapq.heappush(events, (due, name, sample.logic))
                if not all(map(math.isfinite, values)):
                    raise ValueError("non-finite sample")
                analog.write(struct.pack(f"={len(values)}d", *values))
                while events and events[0][0] <= now:
                    _, name, value = heapq.heappop(events)
                    api("drive", s, name.encode(), c.c_int(value), err)
                if now == stop.value:
                    break
                last = now
                limit = min(stop.value, events[0][0]) if events else stop.value
                api("advance", s, c.c_double(limit), err)
                api("commit", s, err)
            else:
                raise ValueError("did not reach stop time")
        if not changes:
            raise ValueError("missing ADC changes")
        Path("details.json").write_text(json.dumps(dict(
            deck=deck, inputs=inputs, outputs=outputs, nodes=nodes, branches=branches, points=k + 1,
            changes=changes, doubles=(k + 1) * len(values), logic=(k + 1) * len(outputs))))
    finally:
        api("end", s, result=None)


def compare(libraries):
    counts = dict(points=0, doubles=0, logic=0)
    if libraries[0].samefile(libraries[1]):
        raise ValueError("supply two distinct shared libraries")
    decks = sorted(DECKS.glob("bridge*.cir"))
    if len(decks) != 2:
        raise ValueError("expected two bridge decks")
    for deck in decks:
        with tempfile.TemporaryDirectory() as tmp:
            runs = []
            for index, library in enumerate(libraries):
                root = Path(tmp) / str(index)
                root.mkdir()
                shutil.copyfile(deck, root / deck.name)
                cmd = [sys.executable, "-B", Path(__file__).resolve(), "--capture", library, deck.name]
                run = subprocess.run(cmd, cwd=root, capture_output=True, timeout=90)
                if run.returncode:
                    raise RuntimeError(f"{run.returncode}: {run.stdout[-400:]} {run.stderr[-1000:]}")
                runs.append(root)
            for name in ("analog.bin", "logic.bin", "details.json"):
                if (runs[0] / name).read_bytes() != (runs[1] / name).read_bytes():
                    raise ValueError(f"{deck.name}: {name} differs")
            data = json.loads((runs[0] / "details.json").read_text())
            for key in counts:
                counts[key] += data[key]
            print("OK", json.dumps(data))
    print("Total", json.dumps(counts))


if __name__ == "__main__":
    if len(sys.argv) == 4 and sys.argv[1] == "--capture":
        capture(sys.argv[2], sys.argv[3])
    elif len(sys.argv) == 3:
        compare([Path(a).resolve() for a in sys.argv[1:]])
    else:
        raise SystemExit(f"usage: {sys.argv[0]} BUILD23/libkirimaspice_c.so BUILD26/libkirimaspice_c.so")
