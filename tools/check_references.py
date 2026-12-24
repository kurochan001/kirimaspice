#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
"""Run the decks of the reference data with the installed ngspice and compare.

validation/README.md lists the files, their decks and the tests that read
them. The decks run in a temporary directory, so the stored files stay as
they are; --write replaces those that differ by more than --tolerance.

usage: tools/check_references.py [--tolerance 1e-4] [--write] [NAME ...]
NAME selects the decks whose path contains it. The exit code is 1 when a file
differs by more than the tolerance, relative to the largest value of a column.
"""

import argparse
import bisect
import re
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
RESULTS = "tests/validation/results"

# deck, stored file. A deck writes the file with wrdata, or prints a table or
# an operating point, which is the file or, for a .csv, its content.
PRINTED = [
    *((f"tests/validation/ngspice/tline_{end}.cir", f"{RESULTS}/tline_{end}_ngspice.txt")
      for end in ("matched", "open", "short")),
    *((f"tests/validation/resistor_mesh_{n}x{n}.cir", f"validation/resistor_mesh_{n}x{n}_dc.csv")
      for n in (10, 13, 22, 39)),
]


def written():
    """The decks that name their file in a wrdata command, with that file"""
    for deck in sorted([*(ROOT / "validation").glob("*.cir"), *(ROOT / "tests/validation").glob("*.cir")]):
        m = re.search(r"^\s*wrdata\s+(\S+)", deck.read_text(), re.M)
        if m:
            yield str(deck.relative_to(ROOT)), m.group(1)


def table(text):
    """The rows of numbers of a file of wrdata, or of the table that a deck
    prints after its operating point (there without the index)"""
    printed = text.find("\nIndex")
    rows = []
    for line in text[max(printed, 0):].splitlines():
        try:
            rows.append([float(x) for x in line.replace(",", " ").split()][printed >= 0:])
        except ValueError:
            continue
    return [row for row in rows if len(row) > 1]


def nodes(text):
    """The node voltages of a printed operating point or of a node,voltage file"""
    return {m[1]: float(m[2]) for m in re.finditer(r"^\s*(n_\w+)\s*[=,]\s*(\S+)\s*$", text, re.M)}


def difference(new, old):
    """The largest difference over the largest value of its column. The rows are
    compared at the first column of the old ones, on straight lines"""
    new = sorted(new)
    x = [row[0] for row in new]
    worst = 0.0
    top = [max(abs(row[k]) for row in old) or 1.0 for k in range(len(old[0]))]
    for row in old:
        i = min(max(bisect.bisect_left(x, row[0]), 1), len(x) - 1)
        a, b = new[i - 1], new[i]
        u = min(max((row[0] - a[0]) / (b[0] - a[0]), 0.0), 1.0) if b[0] > a[0] else 1.0
        for k in range(1, len(row)):
            worst = max(worst, abs(row[k] - a[k] - u * (b[k] - a[k])) / top[k])
    return worst


def check(deck, stored, write, tolerance):
    with tempfile.TemporaryDirectory() as tmp:
        for folder in ("validation", RESULTS):
            (Path(tmp) / folder).mkdir(parents=True)
        run = subprocess.run(["ngspice", "-b", str(ROOT / deck)], cwd=tmp, capture_output=True, text=True, timeout=300)
        file = Path(tmp) / stored
        raw = Path(tmp) / f"{Path(stored).stem}_raw.txt"  # of the resistor meshes
        new = file.read_text() if file.exists() else raw.read_text() if raw.exists() else run.stdout
        old = (ROOT / stored).read_text() if (ROOT / stored).exists() else ""
        if "_mesh_" in stored:
            a, b = nodes(new), nodes(old)
            worst = max((abs(a[n] - b[n]) for n in b), default=1.0) if b.keys() <= a.keys() else float("inf")
        else:
            a, b = table(new), table(old)
            same = a and b and len(a[0]) == len(b[0])
            worst = difference(a, b) if same else float("inf")
        if worst > tolerance and write and file.exists():
            shutil.copy(file, ROOT / stored)
        return worst, len(b)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("names", nargs="*", metavar="NAME")
    parser.add_argument("--tolerance", type=float, default=1e-4)
    parser.add_argument("--write", action="store_true")
    args = parser.parse_args()
    if not shutil.which("ngspice"):
        sys.exit("ngspice is not installed")
    version = re.search(r"ngspice-\S+", subprocess.run(["ngspice", "--version"], capture_output=True, text=True).stdout)
    print(version[0] if version else "ngspice of an unknown version")
    cases = [c for c in [*written(), *PRINTED] if not args.names or any(n in c[0] for n in args.names)]
    with ThreadPoolExecutor(4) as pool:
        results = list(pool.map(lambda c: check(*c, args.write, args.tolerance), cases))
    for (deck, stored), (worst, count) in zip(cases, results):
        print(f"{'ok  ' if worst <= args.tolerance else 'DIFF'} {worst:8.1e}  {count:6d} rows  {stored}  ({deck})")
    sys.exit(any(worst > args.tolerance for worst, _ in results))


if __name__ == "__main__":
    main()
