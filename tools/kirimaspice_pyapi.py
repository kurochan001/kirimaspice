#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Lightweight Python API for running KirimaSpice and accessing waveforms."""
from __future__ import annotations

import argparse
import os
import subprocess
import tempfile
from dataclasses import dataclass
from pathlib import Path
from typing import Dict, Iterable, List, Optional

try:
    import pandas as pd  # type: ignore
    HAS_PANDAS = True
except Exception:  # pragma: no cover
    HAS_PANDAS = False


def parse_ascii_raw(path: Path) -> List[Dict[str, float]]:
    # Try to read as text first, handle binary RAW files gracefully
    try:
        text = path.read_text(encoding='utf-8', errors='strict').splitlines()
    except UnicodeDecodeError:
        # File is binary, try to read header in binary mode
        try:
            with open(path, 'rb') as f:
                header_bytes = f.read(4096)  # Read first 4KB for header
                header = header_bytes.decode('utf-8', errors='ignore')
                if 'Binary:' in header or 'binary' in header.lower():
                    raise ValueError(
                        f"Binary RAW file detected: {path}\n"
                        f"ngspice produced binary format. Please use 'set wr_singlescale' and "
                        f"'set wr_vecnames' options to force ASCII output, or implement binary RAW parser."
                    )
                else:
                    raise ValueError(f"Unknown binary file format: {path}")
        except Exception as e:
            raise ValueError(f"Failed to read RAW file {path}: {e}")

    names: List[str] = []
    values: List[float] = []
    nvars = None
    npts = None
    in_vars = False
    in_values = False
    for line in text:
        stripped = line.strip()
        lower = line.lower()
        if lower.startswith("no. variables"):
            nvars = int(line.split(":")[1])
        elif lower.startswith("no. points"):
            npts = int(line.split(":")[1])
        elif line.startswith("Variables:"):
            in_vars = True
            continue
        elif line.startswith("Values:"):
            in_vars = False
            in_values = True
            continue
        if in_vars:
            if not stripped:
                continue
            parts = stripped.split()
            if len(parts) >= 2:
                names.append(parts[1].lower())
        elif in_values:
            if not stripped:
                continue
            parts = stripped.replace("\t", " ").split()
            if not parts:
                continue
            token = parts[-1]
            if "," in token:
                raise ValueError("Complex RAW values are not supported by the real-valued API")
            try:
                values.append(float(token))
            except ValueError as exc:
                raise ValueError("RAW file contains an invalid sample") from exc
            if nvars and npts and len(values) >= nvars * npts:
                break
    if not names:
        raise ValueError("RAW file contains no variable metadata")
    if nvars != len(names) or npts is None or npts < 0:
        raise ValueError("RAW header counts do not match variable metadata")
    if len(values) != nvars * npts:
        raise ValueError("RAW value count does not match declared point count")
    step = len(names)
    rows: List[Dict[str, float]] = []
    for idx in range(0, len(values), step):
        row = {names[offset]: values[idx + offset] for offset in range(step)}
        rows.append(row)
    return rows


@dataclass
class RawResult:
    """Structured access to RAW samples."""

    samples: List[Dict[str, float]]

    def signals(self) -> Iterable[str]:
        if not self.samples:
            return []
        return self.samples[0].keys()

    def series(self, name: str) -> List[float]:
        if not self.samples or name not in self.samples[0]:
            raise KeyError(f"signal '{name}' not present in RAW")
        return [row[name] for row in self.samples]

    def to_dataframe(self):  # pragma: no cover - optional dependency
        if not HAS_PANDAS:
            raise RuntimeError("pandas is required for DataFrame conversion")
        return pd.DataFrame(self.samples)


class KirimaspiceSession:
    """Helper to run KirimaSpice from Python and capture RAW output."""

    def __init__(self, binary: Optional[Path] = None):
        if binary is None:
            binary = Path(__file__).resolve().parents[1] / "build" / "kirimaspice"
        self.binary = Path(binary)
        if not self.binary.exists():
            raise FileNotFoundError(f"kirimaspice binary not found at {self.binary}")

    def run_file(self, netlist_path, extra_args: Optional[List[str]] = None) -> RawResult:
        """Run a netlist file where it is.

        The program reads the relative paths of .include and .lib lines from
        the directory of the file that holds them, so they hold here. As
        when the program runs alone, an AC analysis leaves its CSV file
        beside the netlist.
        """
        with tempfile.TemporaryDirectory() as tmpdir:
            return self._run(Path(netlist_path), Path(tmpdir) / "out.raw", extra_args or [])

    def run_netlist(self, netlist_text: str, extra_args: Optional[List[str]] = None,
                    base_dir=None) -> RawResult:
        """Run a netlist given as text.

        base_dir is the directory that the relative paths of the text's
        .include and .lib lines start from: the text is written to a file
        there for the run, and the file is removed after it, with the CSV
        file an AC analysis writes beside it. Without base_dir the text is
        run from a temporary directory, where such paths find nothing.
        """
        extra_args = extra_args or []
        with tempfile.TemporaryDirectory() as tmpdir:
            raw_path = Path(tmpdir) / "out.raw"
            if base_dir is None:
                deck = Path(tmpdir) / "circuit.sp"
                deck.write_text(netlist_text)
                return self._run(deck, raw_path, extra_args)
            handle, name = tempfile.mkstemp(prefix="kirimaspice_", suffix=".sp", dir=base_dir, text=True)
            deck = Path(name)
            try:
                with os.fdopen(handle, "w") as stream:
                    stream.write(netlist_text)
                return self._run(deck, raw_path, extra_args)
            finally:
                # The program names its AC CSV after the netlist, <stem>_ac...csv
                for written in [deck, *deck.parent.glob(deck.stem + "_ac*.csv")]:
                    written.unlink(missing_ok=True)

    def _run(self, deck: Path, raw_path: Path, extra_args: List[str]) -> RawResult:
        cmd = [str(self.binary), str(deck), "--raw-out", str(raw_path)] + extra_args
        env = os.environ.copy()
        env.setdefault("OMP_NUM_THREADS", "1")
        completed = subprocess.run(cmd, env=env, text=True)
        if completed.returncode != 0:
            raise RuntimeError(f"kirimaspice exited with code {completed.returncode}")
        if not raw_path.exists():
            raise FileNotFoundError("RAW output was not generated")
        samples = parse_ascii_raw(raw_path)
        return RawResult(samples)


def main() -> None:
    parser = argparse.ArgumentParser(description="Run kirimaspice and preview the first ASCII raw plot or export it as CSV")
    parser.add_argument("netlist", help="path to SPICE deck")
    parser.add_argument("--binary", default=str((Path(__file__).resolve().parents[1] / "build" / "kirimaspice")),
                        help="path to the kirimaspice executable")
    parser.add_argument("--csv", help="write the first plot to this CSV file (requires pandas)")
    args = parser.parse_args()

    session = KirimaspiceSession(Path(args.binary))
    data = session.run_file(Path(args.netlist))
    if args.csv:
        if not HAS_PANDAS:
            raise RuntimeError("pandas is required for CSV export")
        df = data.to_dataframe()
        df.to_csv(args.csv, index=False)
        print(f"Wrote {args.csv} with columns: {', '.join(df.columns)}")
    else:
        print("Signals:", ", ".join(data.signals()))
        time_key = next((k for k in data.signals() if k in {"time", "frequency", "v(v-sweep)"}), None)
        if not time_key:
            time_key = next(iter(data.signals()))
        first_sig = next(iter(data.signals()))
        times = data.series(time_key)
        vals = data.series(first_sig)
        print("First 10 samples:")
        for t, v in list(zip(times, vals))[:10]:
            print(f"  {time_key}={t:.6g}\t{first_sig}={v:.6g}")


if __name__ == "__main__":
    main()
