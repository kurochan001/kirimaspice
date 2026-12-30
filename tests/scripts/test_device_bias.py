#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Check charge-free device cards at 27 C from their closed-form currents.

Use --ngspice ngspice to check the same decks and equations on ngspice 47.
The two sets of physical constants are recorded in docs/VALIDATION_PLAN.md.
"""

import argparse
import math
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from test_raw_plots import plots

THERMAL_VOLTAGE = 1.380649e-23 * 300.15 / 1.602176634e-19
THERMAL_VOLTAGE_47 = 1.38064852e-23 * 300.15 / 1.6021766208e-19
GMIN = 1e-12
BIAS = """
.temp 27
.options tnom=27 gmin=1e-12 reltol=1e-9 abstol=1e-15 vntol=1e-12
.op
.ac lin 3 1k 10k
.tran 1u 2u
.end
"""


def junctions(v, vt, ac, kind):
    # For AC, multiply dI/dV by the 1 mV quadrature excitation.
    def branch(x):
        if ac:
            return 1e-3j * 1e-14 * math.exp(x / vt) / vt
        return 1e-14 * math.expm1(x / vt)

    forward = branch(v)
    be = GMIN * (1e-3j if ac else v)
    if kind == "D":
        return {"i(vb)": forward + be}
    reverse = branch(v - 0.7)
    bc = GMIN * (1e-3j if ac else v - 0.7)
    # With BF=100 and BR=1 the reverse term enters Ic twice.
    base = forward / 100 + reverse + be + bc
    collector = forward - 2 * reverse - bc
    # The grounded substrate meets the collector for vertical NPN and
    # the base for lateral PNP. Only its capacitance enters AC.
    if not ac:
        if kind == "NPN":
            collector += GMIN * 0.7
        else:
            base += GMIN * v
    return {"i(vb)": base, "i(vc)": collector}


def channel(v, vt, ac):
    # Level 1 with Vds=0.6 V, W/L=10 and zero body bias.
    overdrive = max(v - 0.6, 0)
    drop = min(overdrive, 0.6)
    gm = 100e-6 * 10 * (1 + 0.02 * 0.6) * drop
    leakage = 1e-14 * -math.expm1(-0.6 / vt) + GMIN * 0.6
    drain = gm * 1e-3j if ac else gm * (overdrive - drop / 2) + leakage
    return {"i(vg)": 0.0, "i(vd)": drain}


def deck(kind, sign):
    if kind in ("NMOS", "PMOS"):
        return f"""Level 1 at fixed drain voltage
Vg g 0 DC {sign * 1.5} AC 1m {sign * 90}
Vd d 0 DC {sign * 0.6}
M1 d g 0 0 m W=10u L=1u
.model m {kind}(LEVEL=1 VTO={sign * 0.6} KP=100u GAMMA=0 LAMBDA=0.02 IS=1e-14)
.dc Vg {sign * 0.4} {sign * 1.6} {sign * 0.2}""" + BIAS
    device = "D1 b 0 m\n.model m D(IS=1e-14 N=1 CJO=0 TT=0)" if kind == "D" else f"""Vc c 0 DC {sign * 0.7}
Q1 c b 0 m
.model m {kind}(IS=1e-14 BF=100 BR=1 CJE=0 CJC=0 TF=0 TR=0)"""
    return f"""Forward junctions
Vb b 0 DC {sign * 0.625} AC 1m {sign * 90}
{device}
.dc Vb {sign * 0.45} {sign * 0.70} {sign * 0.05}""" + BIAS


class DeviceBias(unittest.TestCase):
    def check_plot(self, title, data, vt, kind, sign):
        mos = kind in ("NMOS", "PMOS")
        control = "v(g)" if mos else "v(b)"
        ac = title == "AC Analysis"
        bias = 1.5 if mos else 0.625
        if title in ("DC Sweep", "DC transfer characteristic"):
            grid = [0.4 + 0.2 * n for n in range(7)] if mos else [0.45 + 0.05 * n for n in range(6)]
        elif ac:
            grid = [bias] * 3
            self.assertEqual([x.real for x in data["frequency"][1]], [1000, 5500, 10000])
        elif title == "Transient Analysis":
            times = data["time"][1]
            self.assertGreaterEqual(len(times), 3)
            self.assertEqual(times[0], 0)
            self.assertAlmostEqual(times[-1], 2e-6, delta=1e-15)
            grid = [bias] * len(times)
        else:
            self.assertIn(title, ("Operating Point", "DC Operating Point"))
            grid = [bias]
        for _, values in data.values():
            self.assertEqual(len(values), len(grid))
        for j, v in enumerate(grid):
            self.assertAlmostEqual(data[control][1][j], sign * (1e-3j if ac else v), delta=1e-11)
            currents = channel(v, vt, ac) if mos else junctions(v, vt, ac, kind)
            for name, current in currents.items():
                # A voltage source supplying a device has negative current.
                self.assertEqual(data[name][0], "current")
                self.assertAlmostEqual(data[name][1][j], -sign * current, delta=1e-16 if ac else 1e-15,
                                       msg=f"{kind}, {title}, {name}, bias {v} V")

    def check_card(self, kind, sign, two_points=False):
        with tempfile.TemporaryDirectory() as folder:
            work = Path(folder)
            text = deck(kind, sign)
            if two_points:
                text = text.replace("lin 3", "lin 2")
            (work / "bias.cir").write_text(text)
            commands = [([BINARY, "--raw-binary-out"], THERMAL_VOLTAGE)]
            if REFERENCE:
                commands.append(([REFERENCE, "-n", "-b", "-r"], THERMAL_VOLTAGE_47))
            for index, (command, vt) in enumerate(commands):
                raw = f"run{index}.raw"
                result = subprocess.run([*command, raw, "bias.cir"], cwd=work, capture_output=True, text=True, timeout=60)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertNotIn("Error:", result.stderr)
                found = plots(work / raw)
                self.assertCountEqual([name for name, _ in found], [
                    "Operating Point" if index else "DC Operating Point",
                    "DC transfer characteristic" if index else "DC Sweep",
                    "AC Analysis", "Transient Analysis"])
                for title, data in found:
                    if two_points and title == "AC Analysis":
                        # KNOWN_ISSUES.md documents the ngspice 47 endpoint difference.
                        expected = [1000] if index else [1000, 10000]
                        self.assertEqual([x.real for x in data["frequency"][1]], expected)
                    else:
                        self.check_plot(title, data, vt, kind, sign)

    def test_two_point_linear_sweep(self):
        self.check_card("D", 1, two_points=True)

    def test_diode(self):
        self.check_card("D", 1)

    def test_bipolar(self):
        self.check_card("NPN", 1)
        self.check_card("PNP", -1)

    def test_level_one(self):
        self.check_card("NMOS", 1)
        self.check_card("PMOS", -1)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", required=True)
    parser.add_argument("--ngspice")
    args, rest = parser.parse_known_args()
    BINARY = Path(args.binary).resolve()
    REFERENCE = args.ngspice
    if REFERENCE:
        version = subprocess.check_output([REFERENCE, "--version"], text=True)
        print(version)
        if "ngspice-47 " not in version:
            parser.error("The reference thermal voltage is for ngspice 47")
    unittest.main(argv=[sys.argv[0], *rest])
