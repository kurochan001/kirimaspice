#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""The plots of --raw-out and --raw-binary-out hold the same: both swept values
of a nested DC sweep, and the two plots of a noise analysis, with the names of
ngspice-47 (run 2026-12-28)."""
import argparse
import math
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

BINARY = None


def plots(path):
    """Read real and complex plots in order, with each variable's quantity and values."""
    data, at, found = path.read_bytes(), 0, []
    while data[at:].strip():
        end = min(k for k in (data.find(mark, at) for mark in (b"\nBinary:\n", b"\nValues:\n")) if k >= 0)
        head, variables = data[at:end].decode().split("\nVariables:\n")
        fields = dict(line.split(": ", 1) for line in head.strip().splitlines())
        names = [line.split("\t")[1:4] for line in variables.splitlines()]
        points, width = int(fields["No. Points"]), len(names)
        binary, at = data[end:].startswith(b"\nBinary:\n"), end + 9
        pairs = "complex" in fields["Flags"].split()
        if binary:
            count = points * width * (2 if pairs else 1)
            values = struct.unpack_from(f"={count}d", data, at)
            if pairs:
                values = list(map(complex, values[::2], values[1::2]))
            at += 8 * count
        else:
            stop = data.find(b"\nTitle: ", at)
            words = data[at:stop if stop >= 0 else len(data)].split()
            if len(words) != points * (width + 1):
                raise ValueError("Unexpected ASCII raw point count")
            samples = [word for k, word in enumerate(words) if k % (width + 1)]
            values = [complex(*map(float, word.split(b","))) if pairs else float(word) for word in samples]
            at = stop + 1 if stop >= 0 else len(data)
        found.append((fields["Plotname"], {name: (quantity, list(values[k::width])) for k, (_, name, quantity) in enumerate(names)}))
    return found


class RawPlots(unittest.TestCase):
    def both(self, deck):
        with tempfile.TemporaryDirectory() as tmp:
            directory = Path(tmp)
            (directory / "deck.cir").write_text(deck)
            result = subprocess.run([str(BINARY), "deck.cir", "--raw-out", "a.raw", "--raw-binary-out", "b.raw"],
                                    cwd=directory, capture_output=True, text=True, timeout=60)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.stdout = result.stdout
            return plots(directory / "a.raw"), plots(directory / "b.raw")

    def test_a_nested_sweep_has_both_swept_values(self):
        deck = "t\nV1 a 0 1\nV2 b 0 1\nR1 a c 1k\nR2 b c 1k\nR3 c 0 1k\n.dc V1 0 2 1 V2 0 1 0.5\n.end\n"
        for found in self.both(deck):
            [(name, signals)] = found
            self.assertEqual(name, "DC Sweep (2D)")
            self.assertEqual(list(signals), ["V1", "V2", "v(a)", "v(b)", "v(c)", "i(v1)", "i(v2)"])
            self.assertEqual(signals["V1"], ("sweep", [0, 1, 2] * 3))
            self.assertEqual(signals["V2"], ("sweep", [0, 0, 0, 0.5, 0.5, 0.5, 1, 1, 1]))
            for first, second, middle in zip(signals["V1"][1], signals["V2"][1], signals["v(c)"][1]):
                self.assertAlmostEqual(middle, (first + second) / 3, delta=1e-9)

    # Two noisy resistors into 1 nF: 4kT(R1 || R2)/(1 + (2 pi f (R1 || R2) C)^2) V^2/Hz
    NOISE = "t\nV1 in 0 DC 0 AC 1\nR1 in b 1k\nR2 b 0 2k\nC1 b 0 1n\n.save v(b)\n.options temp=27\n"

    def test_the_two_plots_of_a_noise(self):
        for found in self.both(self.NOISE + ".op\n.noise v(b) V1 dec 2 1k 100k\n.end\n"):
            self.assertEqual([name for name, _ in found], ["DC Operating Point", "Noise Spectral Density Curves", "Integrated Noise"])
            self.assertEqual({k: v[0] for k, v in found[1][1].items()},
                             {"frequency": "frequency", "onoise_spectrum": "voltage-density", "inoise_spectrum": "voltage-density"})
            density = {name: values for name, (_, values) in found[1][1].items()}
            self.assertEqual(len(density["frequency"]), 5)
            together = 4 * 1.380649e-23 * 300.15 * 2000 / 3
            for f, output, referred in zip(*density.values()):
                gain = 2 / 3 / math.hypot(1, 2 * math.pi * f * 2000 / 3 * 1e-9)
                expected = math.sqrt(together) / math.hypot(1, 2 * math.pi * f * 2000 / 3 * 1e-9)
                self.assertAlmostEqual(output / expected, 1, delta=1e-5)
                self.assertAlmostEqual(referred / (expected / gain), 1, delta=1e-5)
            self.assertEqual({k: v[0] for k, v in found[2][1].items()}, {"v(onoise_total)": "voltage", "v(inoise_total)": "voltage"})
            # The input-referred noise is white here
            [total] = found[2][1]["v(inoise_total)"][1]
            self.assertAlmostEqual(total / math.sqrt(together * 1.5**2 * 99e3), 1, delta=1e-5)

    def test_the_parts_of_a_noise_and_the_plots_of_a_step(self):
        deck = self.NOISE.replace("R1 in b 1k", "R1 in b {r}") + ".step param r list 1k 2k\n.noise v(b) V1 dec 2 1k 100k 1\n.end\n"
        for found in self.both(deck):
            self.assertEqual([name for name, _ in found], ["Noise Spectral Density Curves", "Integrated Noise"] * 2)
            for _, signals in found[::2]:
                self.assertEqual(set(signals), {"frequency", "onoise_spectrum", "inoise_spectrum", "onoise_r1", "onoise_r1_thermal",
                                                "onoise_r2", "onoise_r2_thermal"})
                for whole, first, second in zip(*(signals[name][1] for name in ("onoise_spectrum", "onoise_r1", "onoise_r2"))):
                    self.assertAlmostEqual(math.hypot(first, second) / whole, 1, delta=1e-12)
            for _, signals in found[1::2]:
                self.assertIn("v(inoise_total_r2_thermal)", signals)

    def test_ac_phasors_and_selection_between_real_plots(self):
        cutoff = 1 / (2 * math.pi * 1e-3)
        circuit = ("AC response\nV1 in 0 DC 0 AC 1\nR1 in out 1k\nC1 out 0 1u\n"
                   ".save v(out) i(V1)\n.control\nop\n"
                   f"ac lin 3 {0.5 * cutoff} {1.5 * cutoff}\n"
                   "tran 1u 2u\nac lin 1 1k 1k\n.endc\n.end\n")
        for found in self.both(circuit):
            self.assertEqual([title for title, _ in found],
                             ["DC Operating Point", "AC Analysis", "Transient Analysis", "AC Analysis"])
            self.assertEqual(found[2][1]["time"][1], [0.0, 1e-6, 2e-6])
            for i, grid in ((1, [0.5 * cutoff, cutoff, 1.5 * cutoff]), (3, [1e3])):
                columns = found[i][1]
                self.assertEqual({k: q for k, (q, _) in columns.items()},
                                 {"frequency": "frequency", "v(out)": "voltage", "i(v1)": "current"})
                for k, f in enumerate(grid):
                    frequency = columns["frequency"][1][k]
                    self.assertIsInstance(frequency, complex)
                    self.assertEqual(frequency.imag, 0)
                    self.assertAlmostEqual(frequency.real, f, delta=1e-9)
                    voltage = 1 / (1 + 1j * f / cutoff)
                    self.assertAlmostEqual(columns["v(out)"][1][k], voltage, delta=1e-10)
                    self.assertAlmostEqual(columns["i(v1)"][1][k], (voltage - 1) / 1000, delta=1e-13)

    def test_ac_frequency_alone(self):
        deck = "Scale only\nV1 in 0 AC 1\nR1 in 0 1k\n.save none\n.ac lin 2 5 10\n.end\n"
        for found in self.both(deck):
            self.assertEqual(found, [("AC Analysis", {"frequency": ("frequency", [5 + 0j, 10 + 0j])})])

    def test_integrate_thermal_and_flicker_power_separately(self):
        # Unity gain. A 1 mA bias through 1 kOhm gives an independent
        # 1/f term KF * I * R^2 / f in addition to 4 k T R.
        white = math.sqrt(4 * 1.380649e-23 * 300 * 1000 * (1e6 - 1))
        flicker = math.sqrt(1e-16 * 1e-3 * 1000**2 * math.log(1e6))
        total = math.hypot(white, flicker)
        for per_decade in (1, 10):
            for extra in (False, True):
                series = "R2 mid out 2k\n" if extra else ""
                first = "mid" if extra else "out"
                deck = ("Mixed noise\nV1 in 0 DC 0 AC 1\nI1 0 out DC 1m\n"
                        f"R1 in {first} 1k mixed L=1 W=1\n{series}"
                        ".model mixed R(KF=1e-16 AF=1 EF=1)\n"
                        f".temp 26.85\n.noise v(out) V1 dec {per_decade} 1 1meg 1\n.end\n")
                circuit = math.hypot(total, math.sqrt(2) * white) if extra else total
                for (_, spectrum), (_, totals) in self.both(deck):
                    self.assertEqual(len(spectrum["frequency"][1]), per_decade * 6 + 1)
                    for side in ("onoise", "inoise"):
                        for part, expected in (("", circuit), ("_r1", total),
                                               ("_r1_thermal", white), ("_r1_1overf", flicker)):
                            (actual,) = totals[f"v({side}_total{part})"][1]
                            self.assertAlmostEqual(actual / expected, 1, delta=1e-9)
                for side in ("onoise", "inoise"):
                    (printed,) = [line for line in self.stdout.splitlines() if line.startswith(side + "_total =")]
                    self.assertAlmostEqual(float(printed.split()[2]) / circuit, 1, delta=1e-5)

    def test_a_current_source_as_the_input(self):
        deck = "t\nI1 0 b AC 1\nR1 b 0 1k\n.noise v(b) I1 lin 1 1k 1k\n.end\n"
        for found in self.both(deck):
            self.assertEqual(found[0][1]["inoise_spectrum"][0], "current-density")
            self.assertIn("i(inoise_total)", found[1][1])


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", required=True)
    args, rest = parser.parse_known_args()
    BINARY = Path(args.binary).resolve()
    unittest.main(argv=[sys.argv[0], *rest])
