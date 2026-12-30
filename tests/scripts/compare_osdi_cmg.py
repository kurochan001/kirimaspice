#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Manual BSIM-CMG 112.1.0 comparison. Both simulators execute a trusted native library."""

import argparse
import bisect
import csv
import math
from pathlib import Path
import struct
import subprocess
import tempfile

from test_raw_plots import plots


def compare(label, axis, actual, expected, absolute, relative):
    if not axis or len(axis) != len(actual) or len(axis) != len(expected):
        raise ValueError(f"{label}: mismatched or missing samples")
    peak, location, first = -1, None, None
    for x, a, b in zip(axis, actual, expected):
        error = abs(a - b)
        if not math.isfinite(x) or not math.isfinite(error):
            raise ValueError(f"{label}: nonfinite value at {x}")
        if error > peak:
            peak, location = error, x
        if first is None and error > absolute + relative * abs(b):
            first = f"{x:.9g} ({a} vs {b})"
    print(f"{label} ({len(axis)}): max {peak:.6g} at {location:.9g}, first outside {first}")
    if first is not None:
        raise ValueError(f"{label} outside tolerance")


def real_plot(path, noise=False):
    if noise:
        plot, integrated = plots(path)
        if "v(onoise_total)" not in integrated[1]:
            raise ValueError("Missing integrated noise plot")
    else:
        (plot,) = plots(path)
    return {key.lower(): column[1] for key, column in plot[1].items()}


def complex_plot(path):
    header, body = path.read_bytes().split(b"\nBinary:\n", 1)
    fields, variables = header.decode().split("\nVariables:\n")
    if "Flags: complex" not in fields:
        raise ValueError("Expected one complex ngspice AC plot")
    names = [line.split()[1].lower() for line in variables.splitlines()]
    width = len(names)
    data = [complex(*z) for z in struct.iter_unpack("=dd", body)]
    if len(data) != width * 25:
        raise ValueError("Unexpected AC plot size")
    return {key: data[i::width] for i, key in enumerate(names)}


def interpolate(times, values, grid):
    if (len(times) < 2 or not all(map(math.isfinite, times))
            or any(a >= b for a, b in zip(times, times[1:]))):
        raise ValueError("Non-increasing reference times")
    if grid[0] < times[0] - 1e-20 or grid[-1] > times[-1] + 1e-20:
        raise ValueError("Reference does not span the output grid")
    for t in grid:
        i = max(1, min(bisect.bisect_left(times, t), len(times) - 1))
        f = (t - times[i - 1]) / (times[i] - times[i - 1])
        yield values[i - 1] + f * (values[i] - values[i - 1])


def run(args, circuit, ac=False, noise=False):
    with tempfile.TemporaryDirectory() as folder:
        work = Path(folder)
        # Keep user-supplied paths out of ngspice control syntax.
        (work / "trusted.osdi").symlink_to(args.library)
        model = "N1 drain gate 0 0 0 bsimcmg_va l=30n nfin=2\n"
        options = ".options reltol=1e-8 vntol=1e-11 abstol=1e-14\n"
        deck = "Common multi-gate device\n" + model + options + circuit + ".end\n"
        prefix = ".control\npre_osdi ./trusted.osdi\n.endc\n.model external bsimcmg_va\n"
        reference = deck.replace(model, prefix + model.replace("bsimcmg_va", "external"))
        (work / "deck.sp").write_text(deck)
        (work / "reference.cir").write_text(reference)
        output = [] if ac else ["--raw-binary-out", "deck.raw"]
        for command in ([args.binary, "--osdi", args.library, "deck.sp", *output],
                        [args.ngspice, "-n", "-b", "-r", "ref.raw", "reference.cir"]):
            proc = subprocess.run(command, cwd=work, stdin=subprocess.DEVNULL, text=True,
                                  capture_output=True, timeout=60)
            if proc.returncode or "Error:" in proc.stderr:
                raise RuntimeError(proc.stdout + proc.stderr)
        if ac:
            with (work / "deck_ac.csv").open() as data:
                rows = list(csv.DictReader(line for line in data if not line.startswith("#")))
            return rows, complex_plot(work / "ref.raw")
        return real_plot(work / "deck.raw", noise), real_plot(work / "ref.raw", noise)


def dc(args):
    for temp in (26.85, 100):
        for bias in (0.05, 0.5):
            stage = f"Vd drain 0 {bias}\nVg gate 0 0\n.temp {temp}\n.dc Vg 0 0.8 0.05\n"
            actual, reference = run(args, stage)
            grid = [i / 20 for i in range(17)]
            name = f"DC {temp} C, {bias} V"
            for data in (actual, reference):
                compare(name + " gate V", grid, data["v(gate)"], grid, 1e-10, 0)
                if not data["i(vd)"][-1] < data["i(vd)"][0] <= 0:
                    raise ValueError("Expected increasing drain current")
            for key in ("i(vd)", "i(vg)"):
                compare(name + " " + key, grid, actual[key], reference[key], 1e-11, 1e-6)


STAGE = "Vd supply 0 0.8\nR1 supply drain 1k\nC1 drain 0 1p\n.temp 26.85\n"


def ac(args):
    actual, ref = run(args, STAGE + "Vg gate 0 DC 0.5 AC 1\n.ac dec 4 1k 1g\n", ac=True)
    grid = [float(row["frequency"]) for row in actual]
    compare("AC sweep", grid, grid, [1e3 * 10 ** (i / 4) for i in range(25)], 0, 1e-10)
    compare("AC Hz", grid, grid, [x.real for x in ref["frequency"]], 0, 1e-10)
    gain = [complex(float(r["v(drain)_real"]), float(r["v(drain)_imag"])) for r in actual]
    compare("AC gain", grid, gain, ref["v(drain)"], 1e-8, 1e-6)


def transient(args):
    actual, ref = run(args, STAGE + "Vg gate 0 DC 0.5 SIN(0.5 0.15 100meg)\n"
                      ".options method=trap\n.tran 5p 10n 0 5p\n")
    grid = actual["time"]
    compare("TRAN time", grid, grid, [k * 5e-12 for k in range(2001)], 1e-20, 0)
    print(f"Reference transient: {len(ref['time'])} points")
    for key, atol in (("v(drain)", 1e-5), ("i(vd)", 1e-8)):
        expected = list(interpolate(ref["time"], ref[key], grid))
        compare("TRAN " + key, grid, actual[key], expected, atol, 1e-4)


def noise(args):
    actual, ref = run(args, STAGE + "Vg gate 0 DC 0.5 AC 1\n.noise v(drain) Vg dec 4 1 1meg\n", noise=True)
    grid = actual["frequency"]
    compare("NOISE sweep", grid, grid, [10 ** (i / 4) for i in range(25)], 0, 1e-10)
    compare("NOISE Hz", grid, grid, ref["frequency"], 0, 1e-10)
    for key in ("onoise_spectrum", "inoise_spectrum"):
        compare(key, grid, actual[key], ref[key], 1e-16, 1e-4)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", type=Path, required=True)
    parser.add_argument("--library", type=Path, required=True, help="locally compiled, trusted BSIM-CMG 112.1.0")
    parser.add_argument("--ngspice", type=Path, required=True)
    args = parser.parse_args()
    args.binary = args.binary.resolve(strict=True)
    args.library = args.library.resolve(strict=True)
    args.ngspice = args.ngspice.resolve(strict=True)
    subprocess.run([args.ngspice, "--version"], check=True, timeout=20)
    failed = []
    for check in (dc, ac, transient, noise):
        try:
            check(args)
        except (RuntimeError, ValueError) as error:
            print(error)
            failed.append(check.__name__)
    if failed:
        raise SystemExit("Failed: " + ", ".join(failed))
