#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Compare analysis::run_netlist with the program on a shared input."""

import argparse
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from test_raw_plots import plots

FLAT = "R1 in out {rv}\nR2 out 0 2k"
NESTED = ".include leg.inc\nX1 in out leg"
DECK = """Divider
.param rv=1k
{network}
V1 in 0 DC 3 AC 1
.save v(out) i(V1)
.op
.dc V1 0 6 1
.ac lin 3 10 100
.tran 1u 5u
.measure dc top max v(out)
.measure ac gain find vm(out) at=10
.measure tran mean avg v(out) from=1u to=4u
.step param rv list 1k 2k
.end
"""


class LibraryAndCli(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.work = Path(folder.name)
        self.deck = self.work / "input" / "deck.cir"
        self.deck.parent.mkdir()
        (self.deck.parent / "leg.inc").write_text(f".subckt leg in out\n{FLAT}\n.ends\n")

    def execute(self, *args, code=0):
        result = subprocess.run(args, cwd=self.work, capture_output=True, text=True, timeout=60)
        self.assertEqual(result.returncode, code, result.stdout + result.stderr)
        return result

    def cli(self, code=0):
        result = self.execute(BINARY, self.deck, "--result", "result.json", "--raw-binary-out", "out.raw", code=code)
        summary = json.loads((self.work / "result.json").read_text())
        self.assertEqual(summary["exitCode"], code, result.stderr)
        return summary["measures"]

    def compare(self, network):
        self.deck.write_text(DECK.format(network=network))
        measures = self.cli()
        self.assertEqual(len(measures), 6)
        points = [data for name, data in plots(self.work / "out.raw") if name == "DC Operating Point"]
        self.assertEqual(len(points), 2)
        for r, op in zip((1000, 2000), points):
            run = self.execute(LIBRARY, self.deck, "rv", str(r))
            library = {name.lower(): float(value) for name, value in
                       (line.split("\t") for line in run.stdout.splitlines())}
            cli = {key: values[0] for key, (_, values) in op.items()}
            cli.update({m["name"]: m["value"] for m in measures if m["step"]["value"] == r})
            gain = 2000 / (2000 + r)
            expected = {"v(out)": 3 * gain, "i(v1)": -3 / (r + 2000),
                        "top": 6 * gain, "mean": 3 * gain, "gain": gain}
            self.assertEqual(set(cli), set(expected))
            self.assertEqual(set(library), set(expected))
            for key, value in expected.items():
                self.assertAlmostEqual(cli[key], value, delta=1e-12, msg=key)
                self.assertAlmostEqual(library[key], value, delta=1e-12, msg=key)
                self.assertAlmostEqual(library[key], cli[key], delta=1e-14, msg=key)

    def test_named_scalars_at_each_step(self):
        for network in (FLAT, NESTED):
            with self.subTest(network=network):
                self.compare(network)

    def test_missing_source_does_not_return_successful_results(self):
        self.deck.write_text(DECK.format(network=NESTED).replace(".dc V1", ".dc missing"))
        self.assertEqual(self.cli(code=1), [])
        self.assertFalse((self.work / "out.raw").exists())
        run = self.execute(LIBRARY, self.deck, "rv", "1000", code=1)
        self.assertIn("DC sweep", run.stderr)
        self.assertEqual(run.stdout, "")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", required=True)
    parser.add_argument("--library-driver", required=True)
    args, rest = parser.parse_known_args()
    BINARY = Path(args.binary).resolve()
    LIBRARY = Path(args.library_driver).resolve()
    unittest.main(argv=[sys.argv[0], *rest])
