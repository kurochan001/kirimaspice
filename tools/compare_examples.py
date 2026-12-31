#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
"""Compare numerical outputs from two kirimaspice builds on the same host.

    python3 tools/compare_examples.py build-23/kirimaspice build-26/kirimaspice

Binary raw comparisons include axes and both components of complex values.
Other results are compared at their published precision. CTest checks the
underlying physics independently. The OSDI example needs an external model.
"""

import argparse
import csv
import json
import math
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

EXAMPLES = Path(__file__).resolve().parents[1] / "examples"

# Number of raw plots, number of .MEASURE results (including repeated steps),
# and additional output files. Missing results must fail even on both sides.
CASES = {
    "bandgap_reference": (1, 2),
    "bjt_distortion": (0, 0, "out_disto.csv"),
    "buck_converter": (1, 10),
    "cmos_inverter": (2, 3),
    "diode_iv": (1, 0),
    "divider_worst_case": (1, 0),
    "gm_over_id": (1, 5),
    "lowpass_sparam": (0, 0, "out.s2p"),
    "mos_amplifier": (4, 0, "out_ac.csv"),
    "params_subckt": (1, 0),
    "periodic_rc": (1, 0),
    "rc_discharge": (1, 0),
    "rc_lowpass_ac": (1, 0, "out_ac.csv"),
    "rc_monte_carlo": (1, 1, "out_ac.csv", "out_mc.csv"),
    "rc_noise": (2, 0),
    "rc_step": (1, 0),
    "rc_step_param": (3, 3),
    "rlc_step": (1, 1),
    "square_fourier": (1, 0),
    "test_simple_divider": (1, 0),
    "tline_reflection": (1, 0),
}


def raw_plots(data):
    """Split the concatenated SPICE3 plots using each header's byte count."""
    offset = 0
    while offset < len(data):
        end = data.index(b"\nBinary:\n", offset)
        header, variables = data[offset:end].decode().split("\nVariables:\n")
        fields = dict(line.split(": ", 1) for line in header.splitlines())
        del fields["Date"]
        width, points = int(fields["No. Variables"]), int(fields["No. Points"])
        if width <= 0 or points <= 0 or len(variables.splitlines()) != width:
            raise ValueError("invalid raw plot dimensions")
        parts = {"real": 1, "complex": 2}[fields["Flags"]]
        start = end + len(b"\nBinary:\n")
        offset = start + 8 * points * width * parts
        if offset > len(data):
            raise ValueError("truncated raw plot")
        payload = memoryview(data)[start:offset]
        if not all(map(math.isfinite, payload.cast("d"))):
            raise ValueError(f"non-finite sample in {fields['Plotname']}")
        yield fields, variables, payload


def compare_raw(left, right, count):
    total = 0
    for number, (a, b) in enumerate(zip(left, right, strict=True), 1):
        if a[:2] != b[:2]:
            raise ValueError(f"raw plot {number} headers differ")
        if a[2] != b[2]:
            # Locate the first different double, including a change of sign at zero.
            index = next(k for k, (x, y) in enumerate(zip(a[2], b[2])) if x != y) // 8
            x, y = a[2].cast("d")[index], b[2].cast("d")[index]
            raise ValueError(f"raw plot {number} ({a[0]['Plotname']}), double {index}: {x!r} vs {y!r}")
        total += len(a[2]) // 8
    if len(left) != count:
        raise ValueError(f"expected {count} raw plots, found {len(left)}")
    return total


def table(path):
    """Keep the exact text. Validate numerical rows before comparing them."""
    lines = [line for line in path.read_text().splitlines()
             if not line.startswith(("# Date:", "# Total Time:"))]
    if path.suffix == ".s2p":
        rows = [line.split() for line in lines if not line.startswith(("#", "!"))]
        names = [f"column {k}" for k in range(9)]  # frequency and four complex S-parameters
    else:
        names, *rows = csv.reader(line for line in lines if not line.startswith("#"))
    if not names or len(set(names)) != len(names) or not rows:
        raise ValueError(f"empty table or duplicate columns in {path.name}")
    for row in rows:
        values = dict(zip(names, map(float, row), strict=True))
        for name, value in values.items():
            if math.isfinite(value):
                continue
            # A zero phasor gives -inf dB. Its distortion ratio to a zero
            # fundamental is 0/0. These derived cells must still match as text.
            prefix = name.removesuffix("_mag_dB").removesuffix("_percent")
            if (values.get(prefix + "_real"), values.get(prefix + "_imag")) == (0, 0):
                if name.endswith("_mag_dB") and value == -math.inf:
                    continue
                fundamental = "f1:" + prefix.partition(":")[2]
                if (name.endswith("_percent") and math.isnan(value)
                        and values.get(fundamental + "_real") == values.get(fundamental + "_imag") == 0):
                    continue
            raise ValueError(f"{path.name}: non-finite {name}")
    return lines


def run(binary, deck, directory):
    directory.mkdir()
    job = subprocess.run([binary, deck, "--raw-binary-out", "out.raw", "--result", "result.json",
                          "-o", "out", "--log-level", "warning"], cwd=directory,
                         env=dict(os.environ, LC_ALL="C", OMP_NUM_THREADS="1"),
                         capture_output=True, text=True, timeout=300)
    if job.returncode:
        raise ValueError(f"{binary} exited {job.returncode}: {job.stderr.strip()}")
    plots, measures, *tables = CASES[deck.stem]
    summary = json.loads((directory / "result.json").read_text())
    if summary["exitCode"] != 0 or len(summary["measures"]) != measures:
        raise ValueError(f"{binary}: incomplete result or missing measurements")
    for measure in summary["measures"]:
        if "error" in measure or measure["value"] is None or not math.isfinite(measure["value"]):
            raise ValueError(f"{binary}: invalid measurement {measure['name']}")
    if re.search(r"\b(?:nan|inf|infinity)\b|failed: [1-9]|status=PARTIAL", job.stdout, re.I):
        raise ValueError(f"{binary}: non-finite or incomplete results on stdout")
    raw = directory / "out.raw"
    waves = list(raw_plots(raw.read_bytes())) if plots or raw.exists() else []
    text = {name: table(directory / name) for name in tables}
    text["measures"] = json.dumps(summary["measures"], allow_nan=False, sort_keys=True)
    text["stdout"] = re.sub(r", [0-9.e+-]+ s elapsed$", "", job.stdout, flags=re.M)
    return waves, text


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("first", type=Path)
    parser.add_argument("second", type=Path)
    args = parser.parse_args()
    first, second = args.first.resolve(), args.second.resolve()
    if not first.is_file() or not second.is_file() or first.samefile(second):
        parser.error("supply two distinct kirimaspice executables")
    passed = doubles = plots = measures = tables = 0
    for name, (count, measured, *files) in CASES.items():
        deck = EXAMPLES / f"{name}.sp"
        try:
            with tempfile.TemporaryDirectory() as tmp:
                left, a = run(first, deck, Path(tmp) / "first")
                right, b = run(second, deck, Path(tmp) / "second")
                samples = compare_raw(left, right, count)
                for key in a:
                    if a[key] != b[key]:
                        raise ValueError(f"{key} differs")
        except (OSError, ValueError, TypeError, KeyError, csv.Error, subprocess.TimeoutExpired) as error:
            print(f"FAIL {name}: {error}", file=sys.stderr)
            continue
        passed += 1
        doubles += samples
        plots += count
        measures += measured
        tables += len(files)
        print(f"ok   {name}: {samples} raw doubles, {measured} measures, {len(files)} tables")
    print(f"{passed}/{len(CASES)} examples matched: {doubles} bitwise equal doubles in {plots} plots, "
          f"{measures} measures and {tables} CSV/Touchstone tables")
    return int(passed != len(CASES))


if __name__ == "__main__":
    sys.exit(main())
