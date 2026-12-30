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
from typing import Dict, Iterable, Iterator, List, Optional, Union, cast

try:
    import pandas as pd  # type: ignore
    HAS_PANDAS = True
except Exception:  # pragma: no cover
    HAS_PANDAS = False


Value = Union[float, complex]


@dataclass
class RawResult:
    """Structured access to RAW samples."""

    samples: List[Dict[str, Value]]
    plotname: str = ""
    is_complex: bool = False

    def signals(self) -> Iterable[str]:
        if not self.samples:
            return []
        return self.samples[0].keys()

    def series(self, name: str) -> List[Value]:
        if not self.samples or name not in self.samples[0]:
            raise KeyError(f"signal '{name}' not present in RAW")
        return [row[name] for row in self.samples]

    def to_dataframe(self):  # pragma: no cover - optional dependency
        if not HAS_PANDAS:
            raise RuntimeError("pandas is required for DataFrame conversion")
        return pd.DataFrame(self.samples)


def iter_ascii_raw(path: Path) -> Iterator[RawResult]:
    """Yield the plots of a KirimaSpice ASCII raw file in execution order."""
    # Stop at a binary marker before trying to decode the payload.
    with path.open("rb") as stream:
        lines = (line.strip().decode("utf-8") for line in stream if line.strip())
        for first in lines:
            fields = {}
            line = first
            while line.lower() != "variables:":
                key, colon, value = line.partition(":")
                if not colon:
                    raise ValueError("Invalid RAW plot header")
                fields[key.lower()] = value.strip()
                line = next(lines, "")
            count = int(fields.get("no. variables", "-1"))
            points = int(fields.get("no. points", "-1"))
            if count <= 0 or points < 0:
                raise ValueError("Invalid RAW header counts")
            names = []
            for index in range(count):
                parts = next(lines, "").split()
                if len(parts) < 2 or parts[0] != str(index):
                    raise ValueError("RAW header counts do not match variable metadata")
                names.append(parts[1].lower())
            marker = next(lines, "").lower()
            if marker == "binary:":
                raise ValueError("Binary RAW file detected. Use --raw-out for ASCII.")
            if marker != "values:":
                raise ValueError("Missing RAW values")
            flags = fields.get("flags", "real").lower().split()
            if ("complex" in flags) == ("real" in flags):
                raise ValueError("Invalid RAW plot flags")
            pairs = "complex" in flags
            rows = []
            for point in range(points):
                row = {}
                for index, name in enumerate(names):
                    words = next(lines, "").split()
                    if len(words) != (1 if index else 2) or (index == 0 and words[0] != str(point)):
                        raise ValueError("RAW value count or point index does not match the header")
                    parts = words[-1].split(",")
                    if len(parts) != (2 if pairs else 1):
                        raise ValueError("RAW sample does not match its plot flags")
                    row[name] = complex(float(parts[0]), float(parts[1])) if pairs else float(parts[0])
                rows.append(row)
            yield RawResult(rows, fields.get("plotname", ""), pairs)


def read_ascii_plot(path: Path, plot: int = 0) -> RawResult:
    """Select one plot by its zero-based index, including complex AC plots."""
    if plot < 0:
        raise IndexError("RAW plot indices start at zero")
    for index, result in enumerate(iter_ascii_raw(path)):
        if index == plot:
            return result
    raise IndexError(f"RAW plot {plot} not found")


def parse_ascii_raw(path: Path) -> List[Dict[str, float]]:
    """Read the first real plot for the REPL and the figure tools."""
    for result in iter_ascii_raw(path):
        if not result.is_complex:
            return cast(List[Dict[str, float]], result.samples)
    raise ValueError("No real RAW plot. Use read_ascii_plot for complex AC data.")


class KirimaspiceSession:
    """Helper to run KirimaSpice from Python and capture RAW output."""

    def __init__(self, binary: Optional[Path] = None):
        if binary is None:
            binary = Path(__file__).resolve().parents[1] / "build" / "kirimaspice"
        self.binary = Path(binary)
        if not self.binary.exists():
            raise FileNotFoundError(f"kirimaspice binary not found at {self.binary}")

    def run_file(self, netlist_path, extra_args: Optional[List[str]] = None, *, plot: int = 0) -> RawResult:
        """Run a netlist file where it is.

        The program reads the relative paths of .include and .lib lines from
        the directory of the file that holds them, so they hold here. As
        when the program runs alone, an AC analysis leaves its CSV file
        beside the netlist.
        """
        with tempfile.TemporaryDirectory() as tmpdir:
            return self._run(Path(netlist_path), Path(tmpdir) / "out.raw", extra_args or [], plot)

    def run_netlist(self, netlist_text: str, extra_args: Optional[List[str]] = None,
                    base_dir=None, *, plot: int = 0) -> RawResult:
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
                return self._run(deck, raw_path, extra_args, plot)
            handle, name = tempfile.mkstemp(prefix="kirimaspice_", suffix=".sp", dir=base_dir, text=True)
            deck = Path(name)
            try:
                with os.fdopen(handle, "w") as stream:
                    stream.write(netlist_text)
                return self._run(deck, raw_path, extra_args, plot)
            finally:
                # The program names its AC CSV after the netlist, <stem>_ac...csv
                for written in [deck, *deck.parent.glob(deck.stem + "_ac*.csv")]:
                    written.unlink(missing_ok=True)

    def _run(self, deck: Path, raw_path: Path, extra_args: List[str], plot: int) -> RawResult:
        cmd = [str(self.binary), str(deck), "--raw-out", str(raw_path)] + extra_args
        env = os.environ.copy()
        env.setdefault("OMP_NUM_THREADS", "1")
        completed = subprocess.run(cmd, env=env, text=True)
        if completed.returncode != 0:
            raise RuntimeError(f"kirimaspice exited with code {completed.returncode}")
        if not raw_path.exists():
            raise FileNotFoundError("RAW output was not generated")
        return read_ascii_plot(raw_path, plot)


def main() -> None:
    parser = argparse.ArgumentParser(description="Run kirimaspice and preview an ASCII raw plot or export it as CSV")
    parser.add_argument("netlist", help="path to SPICE deck")
    parser.add_argument("--binary", default=str((Path(__file__).resolve().parents[1] / "build" / "kirimaspice")),
                        help="path to the kirimaspice executable")
    parser.add_argument("--plot", type=int, default=0, help="zero-based raw plot index (default 0)")
    parser.add_argument("--csv", help="write the selected plot to this CSV file (requires pandas)")
    args = parser.parse_args()

    session = KirimaspiceSession(Path(args.binary))
    try:
        data = session.run_file(Path(args.netlist), plot=args.plot)
    except IndexError as exc:
        parser.error(str(exc))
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
        first_sig = next((k for k in data.signals() if k != time_key), time_key)
        times = data.series(time_key)
        vals = data.series(first_sig)
        print("First 10 samples:")
        for t, v in list(zip(times, vals))[:10]:
            print(f"  {time_key}={t:.6g}\t{first_sig}={v:.6g}")


if __name__ == "__main__":
    main()
