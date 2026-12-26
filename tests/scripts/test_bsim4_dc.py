#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""BSIM4 drain current of the program against ngspice-47 (stored, and live when installed)."""
from __future__ import annotations

import argparse
import json
import os
import shutil
import subprocess
import tempfile
from pathlib import Path
from typing import Dict, List, Tuple

from tools.kirimaspice_pyapi import KirimaspiceSession, parse_ascii_raw


# i(VDS) of tests/netlists/bsim4_qa_dc.template.sp at VDS = 1 V, by VGS:
# ngspice-47, run 2026-12-24 with RELTOL = 1e-9
NGSPICE_47 = {0.45: -8.24565258e-10, 0.60: -2.0190834e-07, 0.85: -6.44264801e-04, 1.00: -3.59662627e-03}
REL_TOL = 1e-5
ABS_TOL = 1e-13  # of the current of the gmin shunts and the printed digits


def extract_ids(samples: List[Dict[str, float]]) -> float:
    for key in samples[0].keys():
        if key.startswith("i(") and "vds" in key:
            ids_key = key
            break
    else:
        raise RuntimeError("Unable to locate i(VDS) in RAW output")
    return samples[-1][ids_key]


def run_ngspice(deck_text: str, ngspice_bin: Path) -> float:
    with tempfile.TemporaryDirectory() as tmpdir:
        deck_path = Path(tmpdir) / "bsim4.sp"
        raw_path = Path(tmpdir) / "ngspice.raw"
        log_path = Path(tmpdir) / "ngspice.log"
        # Replace @RAWFILE@ placeholder with actual RAW file path for .control block
        deck_text = deck_text.replace("@RAWFILE@", str(raw_path))
        deck_path.write_text(deck_text)
        env = os.environ.copy()
        env.setdefault("HOME", tmpdir)
        cmd = [str(ngspice_bin), "-b", "-o", str(log_path), str(deck_path)]
        completed = subprocess.run(cmd, env=env, text=True, capture_output=False)
        if completed.returncode != 0:
            raise RuntimeError(f"ngspice exited with code {completed.returncode}")
        samples = parse_ascii_raw(raw_path)
        # i(VDS) flows into the positive terminal in both programs: it is
        # negative for a conducting NMOS
        return extract_ids(samples)


def render_template(template_path: Path, vgs: float) -> str:
    text = template_path.read_text()
    return text.replace("@VGS@", f"{vgs:.3f}")


def main() -> None:
    parser = argparse.ArgumentParser(description="BSIM4 DC regression test")
    parser.add_argument("--binary", required=True, help="Path to kirimaspice binary")
    parser.add_argument("--ngspice", help="Path to ngspice binary (optional)")
    parser.add_argument(
        "--template",
        default="tests/netlists/bsim4_qa_dc.template.sp",
        help="Template SPICE deck containing @VGS@ placeholder",
    )
    parser.add_argument(
        "--json-out",
        help="Optional JSON file storing Kirimaspice/Ngspice Ids for later analysis",
    )
    args = parser.parse_args()

    session = KirimaspiceSession(Path(args.binary))
    ngspice_bin = Path(args.ngspice) if args.ngspice else shutil.which("ngspice")
    if ngspice_bin:
        ngspice_bin = Path(ngspice_bin)

    template_path = Path(args.template)
    if not template_path.exists():
        raise FileNotFoundError(f"Template not found: {template_path}")

    ids_results: List[Tuple[float, float]] = []
    summary: List[Dict[str, float]] = []
    for vgs in NGSPICE_47:
        deck_text = render_template(template_path, vgs)
        # Its raw file is that of --raw-out; the deck's own is for ngspice
        raw = session.run_netlist(deck_text.replace("write @RAWFILE@\n", ""))
        ids = extract_ids(raw.samples)
        ids_results.append((vgs, ids))

        if ngspice_bin:
            ids_ng = run_ngspice(deck_text, ngspice_bin)
            rel_err = abs(ids - ids_ng) / abs(ids_ng)
            print(
                f"[info] VGS={vgs:.2f} -> Id_kirimaspice={ids:.6e} A, "
                f"Id_ngspice={ids_ng:.6e} A, rel_err={rel_err:.2e}"
            )
            summary.append(
                {
                    "vgs": vgs,
                    "ids_kirimaspice": ids,
                    "ids_ngspice": ids_ng,
                    "rel_err": rel_err,
                }
            )
        else:
            summary.append({"vgs": vgs, "ids_kirimaspice": ids})

    for vgs, ids in ids_results:
        expected = NGSPICE_47[vgs]
        if not abs(ids - expected) <= REL_TOL * abs(expected) + ABS_TOL:
            raise AssertionError(f"i(VDS) at VGS={vgs}: {ids:.8e} A, ngspice-47 has {expected:.8e} A")

    if args.json_out:
        out_path = Path(args.json_out)
        out_path.parent.mkdir(parents=True, exist_ok=True)
        out_path.write_text(json.dumps(summary, indent=2))


if __name__ == "__main__":
    main()
