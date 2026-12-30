#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Independent voltage and current checks for each sample of four analyses.

Pass --ngspice ngspice to repeat the analytic checks on a reference run.
The reference uses its own adaptive time grid. No reference file is needed.
"""

import argparse
import cmath
import math
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from test_raw_plots import plots

SOURCES = """Resistive divider with current injection
V1 in 0 DC 3 AC 1 90
I1 0 out DC 1m AC 2m 0
{network}
.save v(in) v(out) i(V1)
.op
.dc I1 -2m 2m 1m
.ac lin 3 1 3
.tran 1u 4u
.end
"""

SERIES = """Series RLC charging
V1 in 0 DC 0 PULSE(0 1 0 1n 1n 1 2) AC 1
R1 in a 20
L1 a out 1m
C1 out 0 1u
.save v(out) i(V1) i(L1)
.op
.dc V1 -1 1 .5
.ac dec 3 100 100k
.tran .1u 300u
.end
"""

OP, DC, AC, TRAN = "DC Operating Point", "DC Sweep", "AC Analysis", "Transient Analysis"


def ramp(t):
    # Average the unit step response 1 - Re(k exp(p t)) over the
    # 1 ns rise. Its change divided by the rise time gives dV/dt.
    rise = 1e-9
    p, k = complex(-1e4, 3e4), complex(1, -1 / 3)
    start = max(0, t - rise)
    width = t - start
    change = k * cmath.exp(p * start) * (cmath.exp(p * width) - 1)
    return (width - (change / p).real) / rise, -1e-6 * change.real / rise


class LinearRaw(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.work = Path(folder.name)
        self.deck = self.work / "input" / "deck.cir"
        self.deck.parent.mkdir()

    def run_program(self, *cmd):
        result = subprocess.run(cmd, cwd=self.work, capture_output=True, text=True, timeout=60)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertNotIn("Error:", result.stderr)

    def outputs(self, text, steps=1):
        self.deck.write_text(text)
        self.run_program(BINARY, self.deck, "--raw-out", "a.raw", "--raw-binary-out", "b.raw")
        for file in ("a.raw", "b.raw"):
            found = plots(self.work / file)
            self.assertEqual([name for name, _ in found], [DC, OP, TRAN, AC] * steps)
            for start in range(0, len(found), 4):
                run = dict(found[start:start + 4])
                self.assertEqual(run[TRAN]["time"][0], "time")
                self.assertEqual(run[AC]["frequency"][0], "frequency")
                self.assertTrue(all(x.imag == 0 for x in run[AC]["frequency"][1]))
                self.assertEqual(next(iter(run[DC].values()))[0], "sweep")
                yield run
        if REFERENCE and steps == 1:
            self.run_program(REFERENCE, "-n", "-b", "-r", "ref.raw", self.deck)
            names = {"DC transfer characteristic": DC, "Operating Point": OP}
            found = plots(self.work / "ref.raw")
            self.assertEqual(len(found), 4)
            run = {names.get(name, name): data for name, data in found}
            for axis, source in (("i(i-sweep)", "I1"), ("v(v-sweep)", "V1")):
                if axis in run[DC]:
                    run[DC][source] = run[DC].pop(axis)
            yield run

    def single_run(self, run, sweep, grid, frequencies, stop, step, signals):
        self.assertEqual(set(run), {OP, DC, AC, TRAN})
        for name, data in run.items():
            self.assertEqual(len(data), len(signals) + (name != OP))
            count = len(data["v(out)"][1])
            for signal in signals:
                unit, values = data[signal]
                self.assertEqual(unit, "current" if signal.startswith("i(") else "voltage")
                self.assertEqual(len(values), count)
                self.assertTrue(all(isinstance(value, complex) == (name == AC) for value in values))
        self.assertEqual(len(run[OP]["v(out)"][1]), 1)
        for name, axis, expected in ((DC, sweep, grid), (AC, "frequency", frequencies)):
            data = run[name]
            actual = data[axis][1]
            self.assertEqual(len(actual), len(expected))
            for x, y in zip(actual, expected):
                self.assertAlmostEqual(x.real, y, delta=1e-11 * max(1, abs(y)))
        times = run[TRAN]["time"][1]
        self.assertGreaterEqual(len(times), 1 + round(stop / step))
        self.assertEqual(times[0], 0)
        self.assertAlmostEqual(times[-1], stop, delta=1e-14)
        self.assertTrue(all(0 < b - a <= 1.000001 * step for a, b in zip(times, times[1:])))

    def check_divider(self, run, r):
        grid = [1e-3 * n for n in range(-2, 3)]
        self.single_run(run, "I1", grid, [1, 2, 3], 4e-6, 1e-6, ("v(in)", "v(out)", "i(v1)"))
        for name, data in run.items():
            drive = 1j if name == AC else 3
            for j, value in enumerate(data["v(out)"][1]):
                injected = grid[j] if name == DC else 2e-3 if name == AC else 1e-3
                out = (drive / r + injected) / (1 / r + 1 / 2000)
                self.assertAlmostEqual(data["v(in)"][1][j], drive, delta=1e-10)
                self.assertAlmostEqual(value, out, delta=1e-10)
                self.assertAlmostEqual(data["i(v1)"][1][j], (out - drive) / r, delta=1e-13)

    def test_flat_and_included_parameter_sweep(self):
        for r in (1000, 2000):
            network = f"R1 in out {r}\nR2 out 0 2k"
            for run in self.outputs(SOURCES.format(network=network)):
                self.check_divider(run, r)
        (self.deck.parent / "leg.inc").write_text(".subckt leg p q r=1k\nR1 p q {r}\nR2 q 0 2k\n.ends\n")
        network = ".include leg.inc\nX1 in out leg r={res}\n.step param res list 1k 2k"
        for index, run in enumerate(self.outputs(SOURCES.format(network=network), steps=2)):
            self.check_divider(run, (1000, 2000)[index % 2])

    def test_series_rlc(self):
        grid = [-1, -0.5, 0, 0.5, 1]
        frequencies = [100 * 10 ** (n / 3) for n in range(10)]
        for run in self.outputs(SERIES):
            self.single_run(run, "V1", grid, frequencies, 300e-6, 1e-7, ("v(out)", "i(v1)", "i(l1)"))
            for name, data in run.items():
                for j, value in enumerate(data["v(out)"][1]):
                    if name == TRAN:
                        voltage, current = ramp(data["time"][1][j])
                    elif name == AC:
                        s = 2j * math.pi * frequencies[j]
                        voltage = 1 / (1 + 20 * 1e-6 * s + 1e-9 * s**2)
                        current = 1e-6 * s * voltage
                    else:
                        voltage, current = grid[j] if name == DC else 0, 0
                    il, iv = data["i(l1)"][1][j], data["i(v1)"][1][j]
                    # A backward Euler start at the 1 ns edge can add
                    # 0.5 uA. The characteristic impedance is 31.6 ohm.
                    self.assertAlmostEqual(value, voltage, delta=2e-5 if name == TRAN else 1e-10)
                    self.assertAlmostEqual(il, current, delta=1e-6 if name == TRAN else 1e-12)
                    self.assertAlmostEqual(iv, -current, delta=1e-6 if name == TRAN else 1e-12)
                    self.assertAlmostEqual(il + iv, 0, delta=1e-13)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", required=True)
    parser.add_argument("--ngspice")
    args, rest = parser.parse_known_args()
    BINARY = Path(args.binary).resolve()
    REFERENCE = args.ngspice
    if REFERENCE:
        print(subprocess.check_output([REFERENCE, "--version"], text=True))
    unittest.main(argv=[sys.argv[0], *rest])
