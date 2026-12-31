#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Compare the CLI results for the validation and test decks of two builds.

    python3 tools/compare_validation.py build-23/kirimaspice build-26/kirimaspice

The .control commands can overwrite reference files, so stage the decks and
run each program in a separate temporary directory. The mixed-signal decks
are tested with compare_bridges.py through the C interface.
"""

import argparse
import csv
from collections import Counter
import hashlib
import json
import math
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

from compare_examples import raw_plots, compare_raw, table

REPO = Path(__file__).resolve().parents[1]

DECKS = sorted(p.relative_to(REPO) for name in ("validation", "tests")
               for p in (REPO / name).rglob("*") if p.suffix in (".cir", ".sp")
               and not p.match("tests/validation/ngspice/bridge*.cir"))
VGS = ("0.450", "0.600", "0.850", "1.000")  # tests/scripts/test_bsim4_dc.py
ENV = dict(os.environ, LC_ALL="C", OMP_NUM_THREADS="1")


def prepare(root, deck, vgs):
    root.mkdir()
    folder = root / deck.parent
    folder.mkdir(parents=True, exist_ok=True)
    (root / "validation").mkdir(exist_ok=True)
    if deck.parent == Path("tests/integration"):
        shutil.copytree(REPO / "tests/models", root / "tests/models")
    dst = root / deck
    if vgs:
        # Request binary raw via the command line instead of the template's ASCII write.
        text = (REPO / deck).read_text()
        if text.count("@VGS@") != 1 or text.count("write @RAWFILE@\n") != 1:
            raise ValueError("unexpected BSIM4 test template")
        dst.write_text(text.replace("@VGS@", vgs).replace("write @RAWFILE@\n", ""))
    else:
        shutil.copyfile(REPO / deck, dst)
    return {p.relative_to(root) for p in root.rglob("*") if p.is_file()}


def run(binary, root, deck, vgs):
    inputs = prepare(root, deck, vgs)
    result = subprocess.run([binary, deck, "--raw-binary-out", "wave.raw", "--result", "result.json",
                             "-o", "wave", "--log-level", "warning"],
                            cwd=root, env=ENV, capture_output=True, text=True, timeout=150)
    data = json.loads((root / "result.json").read_text())
    if data["exitCode"] != result.returncode:
        raise ValueError("result exit status mismatch")
    if not data["files"]:
        raise ValueError("result did not record any input files")
    for item in data["files"]:
        relative = (root / item["path"]).resolve().relative_to(root.resolve())
        if relative not in inputs or hashlib.sha256((root / relative).read_bytes()).hexdigest() != item["sha256"]:
            raise ValueError("simulator input hash mismatch")
        item["path"] = str(relative)
    raw = root / "wave.raw"
    plots = list(raw_plots(raw.read_bytes())) if raw.is_file() else []
    if any(m["value"] is None or not math.isfinite(m["value"]) for m in data["measures"]):
        raise ValueError(f"invalid measurement {data['measures']}")
    outputs = {}
    for p in sorted(root.rglob("*")):
        if not p.is_file():
            continue
        name = p.relative_to(root)
        if name in inputs or str(name) in ("result.json", "wave.raw"):
            continue
        if name == Path("wave_ac.csv"):
            outputs[str(name)] = table(p)
        else:
            content = p.read_text()
            if not content.strip() or re.search(r"\b(?:nan|inf|infinity)\b", content, re.I):
                raise ValueError(f"invalid text data {name}")
            outputs[str(name)] = content
    if re.search(r"\b(?:nan|inf|infinity)\b|failed: [1-9]|status=PARTIAL", result.stdout, re.I):
        raise ValueError("incomplete or non-finite results on stdout")
    return result, data, plots, outputs


def compare(a, b):
    ja, da, pa, oa = a
    jb, db, pb, ob = b
    if ja.returncode != jb.returncode:
        raise ValueError(f"return codes {ja.returncode} vs {jb.returncode}")
    for field in ("measures", "messages", "files"):
        if json.dumps(da[field], allow_nan=False, sort_keys=True) != json.dumps(db[field], allow_nan=False, sort_keys=True):
            raise ValueError(f"different {field}")
    if ja.stdout != jb.stdout or ja.stderr != jb.stderr:
        raise ValueError("different stdout/stderr")
    if oa != ob:
        raise ValueError(f"different auxiliary files: {sorted(k for k in oa.keys() | ob.keys() if oa.get(k) != ob.get(k))}")
    if ja.returncode or not pa:
        raise ValueError(f"unexpected exit or no raw plot (rc={ja.returncode}): {ja.stderr}")
    doubles = compare_raw(pa, pb, 1)  # These decks each request one analysis.
    return Counter(runs=1, plots=len(pa), doubles=doubles, measures=len(da["measures"]), outputs=len(oa),
                   ac_csv=int("wave_ac.csv" in oa), wrdata=sum(name.startswith("validation/") for name in oa),
                   warnings=len(da["messages"]))


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("first", type=Path)
    ap.add_argument("second", type=Path)
    opts = ap.parse_args()
    first, second = opts.first.resolve(), opts.second.resolve()
    if not first.is_file() or not second.is_file() or first.samefile(second):
        ap.error("two different binaries required")
    if not DECKS:
        ap.error("no validation inputs found")
    matched, failed, total, kinds = set(), set(), Counter(), Counter()
    for deck in DECKS:
        prior_failures = len(failed)
        for vgs in VGS if deck.name == "bsim4_qa_dc.template.sp" else (None,):
            label = str(deck) + (f" VGS={vgs}" if vgs else "")
            try:
                with tempfile.TemporaryDirectory() as tmp:
                    a = run(first, Path(tmp) / "a", deck, vgs)
                    b = run(second, Path(tmp) / "b", deck, vgs)
                    stats = compare(a, b)
                    ja, da, pa, oa = a
                    total.update(stats)
                    kinds.update(fields["Plotname"] for fields, _, _ in pa)
                    print(f"OK {label} plots={stats['plots']} doubles={stats['doubles']} "
                          f"measures={stats['measures']} outputs={','.join(oa)}", flush=True)
                    if da["messages"]:
                        print("  NOTE: " + ja.stderr.strip()[:600].replace("\n", " / "))
            except (ValueError, TypeError, OSError, KeyError, csv.Error, subprocess.TimeoutExpired) as error:
                failed.add(label)
                print(f"FAIL {label}: {error}", flush=True)
        if len(failed) == prior_failures:
            matched.add(deck)
    print(f"matched source files {len(matched)}/{len(DECKS)}, failures {len(failed)}")
    print(json.dumps(dict(totals=total, plots=kinds, failed=sorted(failed)), sort_keys=True))
    return int(bool(failed))


if __name__ == "__main__":
    raise SystemExit(main())
