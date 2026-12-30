#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Trusted OSDI inputs. Supply only libraries compiled locally from the indicated tests."""

import argparse
import csv
import json
import math
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from test_raw_plots import plots

DIVIDER = """V1 high 0 3.3
N1 high out k_resistor r=1k
R2 out 0 1k
"""


class Circuit(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.work = Path(temp.name)

    def run_deck(self, circuit, *options, code=0):
        (self.work / "deck.sp").write_text("OSDI test\n" + circuit + ".end\n")
        run = subprocess.run([BINARY, "deck.sp", *options], cwd=self.work, stdin=subprocess.DEVNULL,
                             capture_output=True, text=True, timeout=20)
        log = run.stdout + run.stderr
        self.assertEqual(run.returncode, code, log)
        return log

    def data(self, deck, library):
        self.run_deck(deck, "--osdi", library, "--raw-out", "a.raw", "--raw-binary-out", "b.raw")
        for file in ("a.raw", "b.raw"):
            (plot,) = plots(self.work / file)
            yield {name.lower(): column[1] for name, column in plot[1].items()}

    def near(self, actual, expected, absolute):
        self.assertAlmostEqual(actual, expected, delta=absolute + 1e-6 * abs(expected))

    def divider(self, deck, library, internal=None):
        for values in self.data(deck + ".op\n", library):
            self.near(values["v(out)"][0], 1.65, 1e-8)
            self.near(values["i(v1)"][0], -1.65e-3, 1e-11)
            if internal is None:
                self.assertEqual(len(values), 3)
            else:
                self.near(values["v(n1#osdi2)"][0], internal, 1e-8)

    def test_explicit_trust(self):
        self.assertIn("Unknown element letter", self.run_deck(DIVIDER, code=2))
        log = self.run_deck(DIVIDER, "--osdi", "relative.osdi", code=2)
        self.assertIn("absolute path" if LIBRARY else "OSDI is disabled", log)
        self.assertIn("only one --osdi", self.run_deck(DIVIDER, "--osdi=a", "--osdi=b", code=2))

    def test_inspection(self):
        # Inspection can describe external pins without loading native code.
        deck = ("External pins\n.subckt cell a b\nN1 a b absent x=1\n.ends\n"
                "X1 p 0 cell\nN2 p 0 c missing y=2\n.end\n")
        result = subprocess.run([BINARY, "inspect", "--stdin", "--format=json", "deck.sp"],
                                cwd=self.work, input=deck, capture_output=True, text=True, timeout=20)
        self.assertEqual(result.returncode, 0, result.stderr)
        circuits = json.loads(result.stdout)["circuits"]
        elements = {e["name"]: e for c in circuits for e in c["elements"]}
        for name, module, pins in (("N1", "absent", ["a", "b"]), ("N2", "missing", ["p", "0", "c"])):
            element = elements[name]
            self.assertEqual(element["kind"], "osdi")
            self.assertEqual(element["model"]["name"], module)
            self.assertEqual([t["net"] for t in element["terminals"]], pins)
            self.assertEqual([t["name"] for t in element["terminals"]],
                             [str(i + 1) for i in range(len(pins))])

    def test_models(self):
        self.divider(DIVIDER, LIBRARY)
        self.divider(DIVIDER.replace("R2 out 0 1k", "N2 0 out K_RESISTOR R=500 scale=2"), LIBRARY)
        body = ".subckt cell p n params: x=500\nN1 p n k_resistor r={x} scale=2\n.ends\n"
        self.divider(body + DIVIDER.replace("N1 high out k_resistor r=1k", "X1 high out cell"), LIBRARY)
        for values in self.data(DIVIDER + ".dc V1 -1 1 0.2\n", LIBRARY):
            self.assertEqual(len(values["v(out)"]), 11)
            for k in range(11):
                voltage = (k - 5) * 0.1
                self.near(values["v(out)"][k], voltage, 1e-8)
                self.near(values["i(v1)"][k], -voltage / 1000, 1e-11)

    def test_rejections(self):
        for model, message in (("missing", "Unknown OSDI model"),
                               ("k_resistor bad=1", "Unknown OSDI parameter"),
                               ("k_resistor r=1 R=2", "Duplicate OSDI setting"),
                               ("extra k_resistor", "terminal count")):
            with self.subTest(model=model):
                log = self.run_deck(DIVIDER.replace("k_resistor r=1k", model), "--osdi", LIBRARY, code=2)
                self.assertIn(message, log)
        for directive in (".tf v(out) V1", ".dc R2 1 2 1", ".control\nop\n.endc",
                          ".tran 1u 3u uic"):
            with self.subTest(directive=directive):
                log = self.run_deck(DIVIDER + directive + "\n", "--osdi", LIBRARY, code=2)
                self.assertIn("OSDI", log)
        # Test on a private copy so a regression cannot overwrite a build input.
        path = self.work / "trusted.osdi"
        original = LIBRARY.read_bytes()
        path.write_bytes(original)
        log = self.run_deck(DIVIDER, "--osdi", path, "--raw-out", path, code=2)
        self.assertIn("overwrite", log)
        self.assertEqual(path.read_bytes(), original)

    def test_callbacks(self):
        # In callbacks.cpp the voltage supplies the execution flags.
        for flag, code, message in ((1, 1, "failed to converge"), (2, 1, "Fatal OSDI"),
                                    (4, 0, "requested $finish"), (8, 0, "requested $stop")):
            with self.subTest(flag=flag):
                deck = f"V1 a 0 {flag}\nN1 a 0 sample gain=1\n.op\n"
                log = self.run_deck(deck, "--osdi", CALLBACKS, code=code)
                self.assertIn(message, log)
                if not code:
                    self.assertLess(log.index("converged"), log.index(message))

    def ac(self, circuit, sweep):
        self.run_deck(circuit + sweep + "\n", "--osdi", LIBRARY)
        with (self.work / "deck_ac.csv").open() as data:
            return [{key: float(value) for key, value in row.items()}
                    for row in csv.DictReader(line for line in data if not line.startswith("#"))]

    def test_ac(self):
        deck = ("V1 in 0 DC 0 AC 1\nN1 in out k_resistor r=1k\n"
                "N2 out 0 k_capacitor c=1u\n")
        fc = 1 / (2 * math.pi * 1e-3)
        data = self.ac(deck, f".ac lin 101 {fc / 2} {1.5 * fc}")
        self.assertEqual(len(data), 101)
        for row in data:
            expected = 1 / (1 + 1j * row["frequency"] / fc)
            self.assertAlmostEqual(row["v(out)_real"], expected.real, delta=1e-6)
            self.assertAlmostEqual(row["v(out)_imag"], expected.imag, delta=1e-6)
        self.assertAlmostEqual(data[50]["frequency"], fc, delta=1e-10)
        self.assertAlmostEqual(data[50]["v(out)_mag_dB"], -10 * math.log10(2), delta=1e-5)
        self.assertAlmostEqual(data[50]["v(out)_phase_deg"], -45.0, delta=1e-4)

        diode = "V1 in 0 DC 0.55 AC 1\nR1 in out 1k\nN1 out 0 k_diode\n"
        # The finite difference divides voltage errors by 20 uV. Resolve the
        # two operating points more tightly than the default Newton tolerance.
        diode += ".options reltol=1e-9 vntol=1e-12 abstol=1e-15\n"
        (row,) = self.ac(diode, ".ac lin 1 1 1")
        for values in self.data(diode + ".dc V1 0.54999 0.55001 0.00001\n", LIBRARY):
            low, _, high = values["v(out)"]
            slope = (high - low) / 2e-5
            self.assertGreater(slope, 0.01)
            self.assertLess(slope, 0.99)
            self.assertAlmostEqual(row["v(out)_real"], slope, delta=1e-5)
            self.assertAlmostEqual(row["v(out)_imag"], 0.0, delta=1e-8)

    def low_pass(self, method, step, pins=None):
        if step:
            source = "PULSE(0 1 0 1n 1n 1 2)"
            options = "adaptive_step=0"
        else:
            source = "PWL(0 0 0.2m 0 0.4m 1 1m 0 3m 1)"
            options = "adaptive_step=1 reltol=1e-4"
        cap = f"N1 {pins} k_capacitor c=1u" if pins else "C1 out 0 1u"
        library = ("--osdi", REACTIVE) if pins else ()
        deck = (f"V1 in 0 DC 0 {source}\nR1 in out 1k\n{cap}\n"
                f".options method={method} {options}\n.tran {step or 100}u 5m\n")
        self.run_deck(deck, *library, "--raw-binary-out", "rc.raw")
        (plot,) = plots(self.work / "rc.raw")
        return tuple(plot[1][key][1] for key in ("time", "v(out)", "i(v1)"))

    def test_transient(self):
        for method in ("be", "trap", "gear2", "gear3", "ndf2", "tr_bdf2"):
            reference = {h: self.low_pass(method, h) for h in (10, 5, None)}
            for pins in ("out 0", "0 out"):
                errors = []
                for step, expected in reference.items():
                    with self.subTest(method=method, pins=pins, step=step):
                        times, volts, amps = self.low_pass(method, step, pins)
                        self.assertEqual(len(times), len(expected[0]))
                        self.assertAlmostEqual(times[-1], 5e-3, delta=1e-12)
                        for actual, target in zip(times, expected[0]):
                            self.assertAlmostEqual(actual, target, delta=1e-12)
                        for actual, target in zip(volts, expected[1]):
                            self.near(actual, target, 1e-7)
                        for actual, target in zip(amps, expected[2]):
                            self.near(actual, target, 1e-10)
                        if step:
                            errors.append(max(abs(v + math.expm1(-t / 1e-3))
                                              for t, v in zip(times, volts) if t > 1e-9))
                        else:
                            for edge in (0.2e-3, 0.4e-3, 1e-3, 3e-3):
                                self.assertLess(min(abs(t - edge) for t in times), 1e-12)
                if len(errors) == 2:
                    self.assertLess(errors[1], errors[0], (method, pins))

    def test_noise(self):
        for temp in (26.85, 100):
            for kf in (0.0, 1e-20):
                for pins in ("in out", "out in"):
                    with self.subTest(temp=temp, kf=kf, pins=pins):
                        deck = (f"V1 in 0 DC 0 AC 1\nN1 {pins} k_thermal r=1k kf={kf}\n"
                                f"C1 out 0 1n\n.temp {temp}\n.noise v(out) V1 dec 4 1 1meg 1\n")
                        self.run_deck(deck, "--osdi", NOISE, "--raw-binary-out", "noise.raw")
                        (_, spectrum), (_, totals) = plots(self.work / "noise.raw")
                        self.assertEqual(len(spectrum["frequency"][1]), 25)
                        white = 4 * 1.380649e-23 * (temp + 273.15) / 1000
                        for i, f in enumerate(spectrum["frequency"][1]):
                            self.assertAlmostEqual(f / 10**(i / 4), 1, delta=1e-12)
                            gain = 1 / math.hypot(1, 2 * math.pi * f * 1e-6)
                            referred = 1000 * math.sqrt(white + kf / f)
                            self.near(spectrum["inoise_spectrum"][1][i], referred, 1e-16)
                            self.near(spectrum["onoise_spectrum"][1][i], gain * referred, 1e-16)
                            self.near(spectrum["onoise_n1"][1][i], gain * referred, 1e-16)
                            parts = [spectrum[f"onoise_n1_osdi{j}"][1][i] for j in (0, 1)]
                            self.near(math.hypot(*parts), gain * referred, 1e-16)
                        expected = 1000 * math.sqrt(white * (1e6 - 1) + kf * math.log(1e6))
                        self.near(totals["v(inoise_total)"][1][0], expected, 1e-16)

    def test_invalid_noise(self):
        for model, reason in (("k_thermal kf=-1", "density"), ("unwritten", "density"),
                              ("bad_index", "terminal"), ("no_callback", "callback")):
            with self.subTest(model=model):
                deck = f"V1 in 0 AC 1\nN1 in out {model}\n.noise v(out) V1 dec 4 1 1meg\n"
                log = self.run_deck(deck, "--osdi", NOISE, code=1)
                self.assertIn("N1:", log)
                self.assertIn(reason, log)
                self.assertNotIn("onoise_total =", log)

    def test_ground_noise(self):
        deck = "I1 0 out DC 0 AC 1\nN1 out k_ground\n.noise v(out) I1 dec 2 1 1meg\n"
        self.run_deck(deck, "--osdi", NOISE, "--raw-binary-out", "noise.raw")
        (_, spectrum), _ = plots(self.work / "noise.raw")
        self.assertEqual(len(spectrum["frequency"][1]), 13)
        for value in spectrum["onoise_spectrum"][1]:
            self.near(value, 1e-7, 1e-16)
        for value in spectrum["inoise_spectrum"][1]:
            self.near(value, 1e-10, 1e-19)

    def test_compiler_output(self):
        self.divider(DIVIDER.replace("k_resistor", "k_series"), SERIES)
        self.divider(DIVIDER.replace("k_resistor r=1k", "k_series r=800 lead=200"), SERIES, 2.97)
        for temp in (26.85, 100.0):
            deck = f"V1 a 0 0\nN1 a 0 k_diode\n.temp {temp}\n.dc V1 -0.2 0.6 0.1\n"
            vt = 1.380649e-23 * (temp + 273.15) / 1.602176634e-19
            for values in self.data(deck, LIBRARY):
                self.assertEqual(len(values["v(a)"]), 9)
                for k in range(9):
                    v = (k - 2) / 10
                    self.near(values["v(a)"][k], v, 1e-8)
                    current = values["i(v1)"][k]
                    self.near(current, -1e-12 * math.expm1(v / vt), 1e-11)
                    if v:
                        self.assertLess(current * v, 0)


def load_tests(loader, tests, pattern):
    cases = ["test_explicit_trust", "test_inspection"]
    if LIBRARY:
        cases += ["test_models", "test_rejections"]
    if SERIES:
        cases += ["test_compiler_output", "test_ac"]
    if NOISE:
        cases.append("test_noise")
        if SERIES:
            cases.append("test_ground_noise")
        elif NOISE == LIBRARY:
            cases.append("test_invalid_noise")
    if REACTIVE:
        cases.append("test_transient")
    if CALLBACKS:
        cases.append("test_callbacks")
    return unittest.TestSuite(Circuit(case) for case in cases)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", required=True, type=Path)
    parser.add_argument("--library", type=Path, help="trusted output of ohmic.cpp or devices.va")
    parser.add_argument("--series", type=Path, help="trusted output of internal.va, with devices.va")
    parser.add_argument("--callbacks", type=Path, help="trusted output of callbacks.cpp")
    parser.add_argument("--reactive", type=Path, help="trusted output of reactive.cpp")
    parser.add_argument("--noise", type=Path, help="trusted output of ohmic.cpp, or noise.va with --series")
    args, rest = parser.parse_known_args()
    if (args.callbacks or args.series) and not args.library:
        parser.error("--callbacks and --series require --library")
    NOISE = args.noise.resolve() if args.noise else None
    CALLBACKS = args.callbacks.resolve() if args.callbacks else None
    BINARY = args.binary.resolve()
    LIBRARY = args.library.resolve() if args.library else None
    SERIES = args.series.resolve() if args.series else None
    REACTIVE = args.reactive.resolve() if args.reactive else LIBRARY if SERIES else None
    unittest.main(argv=[sys.argv[0], *rest])
