#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Interactive shell for KirimaSpice with lightweight plotting support."""
from __future__ import annotations

import argparse
import os
import readline
import shlex
import subprocess
import sys
import tempfile
from dataclasses import dataclass
from pathlib import Path
from typing import Dict, List, Optional

try:
    import matplotlib.pyplot as plt  # type: ignore
    HAS_MATPLOTLIB = True
except Exception:  # pragma: no cover - optional dependency
    HAS_MATPLOTLIB = False

try:
    import numpy as np  # type: ignore
    HAS_NUMPY = True
except Exception:  # pragma: no cover
    HAS_NUMPY = False

HISTORY_FILE = Path.home() / ".kirimaspice_history"
DEFAULT_SESSION_DIR = Path("bench_out") / "repl"
DEFAULT_RAW = DEFAULT_SESSION_DIR / "session.raw"
PROMPT = "kirimaspice> "


def load_history() -> bool:
    """Allow saving only if the old history is absent, empty or loaded."""
    try:
        readline.read_history_file(HISTORY_FILE)
    except FileNotFoundError:
        return True
    except OSError:
        # libedit may reject its own empty history (a header with no entries).
        # Leave any unreadable or unrecognized history untouched.
        try:
            with HISTORY_FILE.open("rb") as history:
                header = b"_HiStOrY_V2_\n"
                return history.read(len(header) + 1) in (b"", header)
        except OSError:
            return False
    return True


def save_history() -> None:
    try:
        readline.write_history_file(HISTORY_FILE)
    except Exception:
        pass


if __package__:
    from .kirimaspice_pyapi import parse_ascii_raw
else:
    from kirimaspice_pyapi import parse_ascii_raw


@dataclass
class SessionState:
    netlist: Optional[Path] = None
    raw_path: Path = DEFAULT_RAW
    last_results: Optional[List[Dict[str, float]]] = None
    derived: Dict[str, List[float]] = None  # type: ignore

    def __post_init__(self) -> None:
        if self.derived is None:
            self.derived = {}


class KirimaspiceRepl:
    def __init__(self, binary: Path):
        self.binary = binary
        self.state = SessionState()
        self.vars: Dict[str, str] = {}
        DEFAULT_SESSION_DIR.mkdir(parents=True, exist_ok=True)

    # --------------------- Helpers ---------------------
    def substitute(self, text: str) -> str:
        for key, value in self.vars.items():
            text = text.replace(f"{{{key}}}", value)
        return text

    def run_command(self, extra: str) -> None:
        if not self.state.netlist:
            print("[warn] load a netlist first with: load <path>")
            return
        self.state.last_results = None
        self.state.derived.clear()
        cmd = [str(self.binary), str(self.state.netlist)]
        try:
            args = shlex.split(self.substitute(extra))
            raw = self.state.raw_path
            raw_specified = False
            for index, token in enumerate(args):
                if token == "--raw-out":
                    if index + 1 == len(args) or args[index + 1].startswith("--"):
                        raise ValueError("--raw-out requires a path")
                    raw = Path(args[index + 1])
                    raw_specified = True
                elif token.startswith("--raw-out="):
                    value = token.split("=", 1)[1]
                    if not value:
                        raise ValueError("--raw-out requires a path")
                    raw = Path(value)
                    raw_specified = True
            if not raw_specified:
                cmd.extend(["--raw-out", str(raw)])
            cmd.extend(args)
            previous_stat = raw.stat() if raw.exists() else None
        except (ValueError, OSError) as exc:
            print(f"[error] {exc}")
            return
        print(f"[info] running: {' '.join(cmd)}")
        try:
            completed = subprocess.run(cmd, text=True)
            if completed.returncode != 0:
                print(f"[error] kirimaspice exited with code {completed.returncode}")
                return
        except FileNotFoundError:
            print(f"[error] simulator binary not found: {self.binary}")
            return
        if not raw.exists():
            print(f"[warn] RAW file not found at {raw}; cannot plot.")
            return
        try:
            if previous_stat is not None:
                updated = raw.stat()
                if (updated.st_ino, updated.st_size, updated.st_mtime_ns, updated.st_ctime_ns) == (
                        previous_stat.st_ino, previous_stat.st_size,
                        previous_stat.st_mtime_ns, previous_stat.st_ctime_ns):
                    print(f"[warn] RAW file was not updated at {raw}; cannot plot.")
                    return
            data = parse_ascii_raw(raw)
            self.state.last_results = data
            self.state.derived.clear()
            print(f"[info] loaded {len(data)} points from {raw}")
        except Exception as exc:
            print(f"[warn] failed to parse RAW file: {exc}")

    def ensure_results(self) -> bool:
        if not self.state.last_results:
            print("[warn] no simulation results loaded yet; run a simulation first")
            return False
        return True

    def available_signals(self) -> List[str]:
        if not self.state.last_results:
            return []
        keys = list(self.state.last_results[0].keys())
        keys.extend(sorted(self.state.derived.keys()))
        return keys

    def get_series(self, name: str) -> Optional[List[float]]:
        if self.state.derived and name in self.state.derived:
            return self.state.derived[name]
        if not self.state.last_results:
            return None
        if name not in self.state.last_results[0]:
            return None
        return [point[name] for point in self.state.last_results]

    # --------------------- Commands ---------------------
    def cmd_load(self, arg: str) -> None:
        if not arg:
            print("usage: load <netlist.cir>")
            return
        path = Path(arg).expanduser().resolve()
        if not path.exists():
            print(f"[error] netlist not found: {path}")
            return
        self.state.netlist = path
        self.state.last_results = None
        self.state.derived.clear()
        print(f"[info] netlist set to {path}")

    def cmd_run(self, arg: str) -> None:
        self.run_command(arg)

    def cmd_plot(self, arg: str) -> None:
        if not self.ensure_results():
            return
        tokens = shlex.split(arg)
        if not tokens:
            print("usage: plot <signal1> [signal2 ...] [--x axis]")
            return
        x_name = None
        signals: List[str] = []
        i = 0
        while i < len(tokens):
            if tokens[i] == "--x" and i + 1 < len(tokens):
                x_name = tokens[i + 1]
                i += 2
            else:
                signals.append(tokens[i])
                i += 1
        if not signals:
            print("[warn] specify at least one signal to plot")
            return
        if not x_name:
            candidates = ["time", "frequency", "v(v-sweep)"]
            for cand in candidates:
                if cand in self.state.last_results[0]:
                    x_name = cand
                    break
            if not x_name:
                x_name = next(iter(self.state.last_results[0].keys()))
        x_series = self.get_series(x_name)
        if x_series is None:
            print(f"[warn] x-axis '{x_name}' not found in dataset")
            return
        plotted = False
        if HAS_MATPLOTLIB:
            for sig in signals:
                y = self.get_series(sig)
                if y is None:
                    print(f"[warn] signal '{sig}' not found")
                    continue
                plt.plot(x_series, y, label=sig)
                plotted = True
            if plotted:
                plt.xlabel(x_name)
                plt.ylabel("value")
                plt.legend()
                plt.grid(True, linestyle='--', alpha=0.4)
                plt.show()
                return
        # fallback ASCII summary
        print("[info] matplotlib unavailable; showing first 10 samples")
        for sig in signals:
            y = self.get_series(sig)
            if y is None:
                print(f"  - missing signal: {sig}")
                continue
            print(f"  {sig} (first 10 points):")
            for xs, ys in list(zip(x_series, y))[:10]:
                print(f"    {x_name}={xs:.6g}\t{sig}={ys:.6g}")

    def cmd_list(self, _arg: str) -> None:
        signals = self.available_signals()
        if not signals:
            print("[info] no signals available yet")
            return
        print("Available signals:")
        for name in signals:
            print(f"  - {name}")

    def cmd_let(self, arg: str) -> None:
        if not arg:
            print("usage: let <name> <value>")
            return
        parts = arg.split(None, 1)
        if len(parts) != 2:
            print("usage: let <name> <value>")
            return
        key, value = parts
        self.vars[key] = value
        print(f"[info] set {key} = {value}")

    def cmd_vars(self, _arg: str) -> None:
        if not self.vars:
            print("[info] no variables defined")
            return
        for key, value in self.vars.items():
            print(f"  {key} = {value}")

    def cmd_shell(self, arg: str) -> None:
        if not arg:
            print("usage: shell <command>")
            return
        subprocess.run(arg, shell=True)

    def cmd_open(self, _arg: str) -> None:
        if not self.state.netlist:
            print("[warn] load a netlist first")
            return
        editor = os.environ.get("EDITOR", "nano")
        subprocess.run([editor, str(self.state.netlist)])

    def cmd_recent(self, _arg: str) -> None:
        print(f"netlist: {self.state.netlist or '-'}")
        print(f"raw: {self.state.raw_path}")

    def cmd_expr(self, arg: str) -> None:
        if not HAS_NUMPY:
            print("[warn] numpy is required for expr command")
            return
        if not self.ensure_results():
            return
        if "=" not in arg:
            print("usage: expr <name> = <python expression>")
            return
        name, expr = arg.split("=", 1)
        name = name.strip()
        expr = expr.strip()
        context: Dict[str, np.ndarray] = {}
        for key in self.available_signals():
            series = self.get_series(key)
            if series is not None:
                context[key.replace("(", "_").replace(")", "")] = np.array(series)
        try:
            result = eval(expr, {"np": np, "__builtins__": {}}, context)
        except Exception as exc:
            print(f"[error] failed to evaluate expression: {exc}")
            return
        if isinstance(result, np.ndarray):
            self.state.derived[name] = result.tolist()
            print(f"[info] stored derived signal '{name}' with {len(result)} samples")
        else:
            print(f"[info] expression value: {result}")

    def cmd_help(self, _arg: str) -> None:
        print("""
Commands:
  load <file>          load a SPICE netlist
  run [args]           run kirimaspice (args appended, variables {var} expanded)
  plot [--x name] s..  plot one or more signals from last RAW
  list                 list available signals
  expr name = EXPR     define derived waveform using numpy syntax
  let k v              set scalar variable for substitution
  vars                 list variables
  shell <cmd>          run external shell command
  open                 open current netlist in $EDITOR (default nano)
  recent               show current netlist/raw paths
  help / ?             show this message
  quit / exit          leave the shell
""")

    # --------------------- Loop ---------------------
    def loop(self) -> None:
        commands = {
            "load": self.cmd_load,
            "run": self.cmd_run,
            "plot": self.cmd_plot,
            "list": self.cmd_list,
            "let": self.cmd_let,
            "vars": self.cmd_vars,
            "shell": self.cmd_shell,
            "open": self.cmd_open,
            "recent": self.cmd_recent,
            "expr": self.cmd_expr,
            "help": self.cmd_help,
            "?": self.cmd_help,
        }
        can_save = load_history()
        print("Type 'help' for available commands. Use {var} inside commands for substitution.")
        try:
            while True:
                try:
                    line = input(PROMPT)
                except EOFError:
                    print()
                    break
                text = line.strip()
                if not text:
                    continue
                if text in {"quit", "exit"}:
                    break
                tokens = shlex.split(text)
                cmd = tokens[0]
                arg = text[len(cmd):].strip()
                handler = commands.get(cmd)
                if handler:
                    handler(arg)
                else:
                    print(f"[warn] unknown command: {cmd}")
        finally:
            if can_save and readline.get_current_history_length():
                save_history()


def main() -> None:
    parser = argparse.ArgumentParser(description="Interactive kirimaspice shell")
    parser.add_argument("netlist", nargs="?", help="optional netlist to load at startup")
    parser.add_argument("--binary", default=str((Path(__file__).resolve().parents[1] / "build" / "kirimaspice")),
                        help="path to kirimaspice executable")
    args = parser.parse_args()
    repl = KirimaspiceRepl(Path(args.binary).resolve())
    if args.netlist:
        repl.cmd_load(args.netlist)
    repl.loop()


if __name__ == "__main__":
    main()
