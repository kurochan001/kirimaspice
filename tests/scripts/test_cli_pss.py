#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Check that .PSS saves exactly one verified period in both raw formats."""

import argparse
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from test_raw_plots import plots

BINARY = None

# Two independent loads. RC = L/R = 1 ms, with the same square wave.
DECK = """Driven RC and RL
.param cycle=100u
V1 in 0 PULSE(0 1 0 0 0 50u 100u)
R1 in out 1k
C1 out 0 1u
R2 in coil 1k
L1 coil 0 1
"""
PSS = ".Pss {cycle} {cycle/100} MaXiTeR=12\n"


class PeriodicPlots(unittest.TestCase):
    def run_deck(self, text, code=0, *options):
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            (work / "test.sp").write_text(text + ".end\n")
            files = [work / "text.raw", work / "binary.raw"]
            run = subprocess.run([str(BINARY), "test.sp", "--raw-out", files[0], "--raw-binary-out", files[1],
                                  "--log-level", "warning", *options],
                                 cwd=work, capture_output=True, text=True, timeout=30)
            log = run.stdout + run.stderr
            self.assertEqual(run.returncode, code, log)
            if code:
                for file in files:
                    self.assertFalse(file.exists(), log)
                self.assertNotIn("PSS verified", log)
                return log
            self.assertIn("PSS verified", log)
            self.assertIn("transient Newton iterations", log)
            results = []
            for file in files:
                result = plots(file)
                # plots() collects signals by name. Check the raw header too
                # so two columns with the same name cannot hide in the map.
                [(_, signals)] = result
                header = file.read_bytes().split(b"Variables:\n", 1)[0].decode()
                self.assertIn(f"No. Variables: {len(signals)}\n", header)
                results.append(result)
            return results

    def test_one_period_with_selected_voltage_and_current(self):
        # docs/spec/PSS.md. Each backward Euler step multiplies the
        # distance from the final value by a, for both state variables.
        a = 1 / (1 + 1e-6 / 1e-3)
        high = 1 / (1 + a**50)
        deck = DECK + ".options adaptive_step=1\n.save v(out) i(L1)\n" + PSS
        for result in self.run_deck(deck):
            [(title, signals)] = result
            self.assertEqual(title, "Periodic Steady-State Analysis")
            self.assertEqual(list(signals), ["time", "v(out)", "i(l1)"])
            self.assertEqual([quantity for quantity, _ in signals.values()], ["time", "voltage", "current"])
            t, v, i = [values for _, values in signals.values()]
            self.assertEqual(len(t), 101)
            for k in range(101):
                expected = 1 - high * a**k if k <= 50 else high * a**(k - 50)
                self.assertAlmostEqual(t[k], k * 1e-6, delta=1e-17)
                self.assertAlmostEqual(v[k], expected, delta=1e-8)
                self.assertAlmostEqual(i[k], expected / 1000, delta=1e-11)

    def test_zero_corrections_can_verify_an_already_periodic_drive(self):
        deck = "Resistive load\nV1 in 0 SIN(0 1 10k)\nR1 in 0 1k\n.pss 100u 1u maxiter=0\n"
        for result in self.run_deck(deck):
            [(_, signals)] = result
            self.assertEqual(list(signals), ["time", "v(in)", "i(v1)"])
            self.assertAlmostEqual(signals["v(in)"][1][25], 1, delta=1e-10)
            self.assertAlmostEqual(signals["i(v1)"][1][25], -1e-3, delta=1e-11)

    def test_invalid_input_and_failure_leave_no_plot(self):
        for args in ["", "100u", "0 1u", "100u 0", "100u 100u", "100u 1u junk", "100u 1u maxiter=-1",
                     "100u 1u maxiter=3.5", "100u 1u maxiter=4294967296", "100u 1u maxiter=1 maxiter=2"]:
            with self.subTest(args=args):
                self.assertIn("PSS", self.run_deck(DECK + ".pss " + args + "\n", 2))
        self.assertIn("does not repeat", self.run_deck(DECK + ".pss 50u 1u\n", 2))
        self.assertIn("correction limit", self.run_deck(DECK + ".pss 100u 1u maxiter=0\n", 1))
        self.assertIn("transient failed", self.run_deck(DECK + ".options itl5=1\n" + PSS, 1))

    def test_incompatible_requests_in_either_order(self):
        for other in [PSS, ".op\n", ".tran 1u 100u\n", ".temp 10 20\n", ".step param r list 1 2\n",
                      ".control\nop\n.endc\n", ".print tran v(out)\n", ".meas tran y avg v(out)\n"]:
            for lines in [PSS + other, other + PSS]:
                with self.subTest(lines=lines):
                    self.assertIn("PSS", self.run_deck(DECK + lines, 2))
        self.assertIn("PSS", self.run_deck(DECK + PSS, 2, "--wav-out", "file.wav"))


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", required=True)
    args, rest = parser.parse_known_args()
    BINARY = Path(args.binary).resolve()
    unittest.main(argv=[sys.argv[0], *rest])
