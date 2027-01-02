#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""What the program prints and writes of a .DC over a parameter of the netlist:
tables, measures, files, and the runs of .STEP and .WCASE. The expected values
are those of a voltage divider with the load R2 = rl."""

import argparse
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

BINARY = ""

DIVIDER = "load\n.param rl=1k rs=1k\nV1 a 0 5\nR1 a b {rs}\nR2 b 0 {rl}\n"


def voltage(load, source=1e3):
    return 5 * load / (source + load)


class ParameterSweep(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)

    def run_deck(self, lines, *options, code=0):
        deck = self.folder / "deck.cir"
        deck.write_text(DIVIDER + lines + "\n.end\n", encoding="utf-8")
        result = subprocess.run([BINARY, str(deck), *options], cwd=self.folder, capture_output=True, text=True,
                                timeout=60, check=False)
        self.assertEqual(result.returncode, code, result.stderr)
        return result.stdout if code == 0 else result.stderr

    def tables(self, text):
        """The header and the rows of each table of .PRINT DC"""
        found = []
        for block in re.findall(r"=== DC Sweep Table ===\n(.*?)(?:\n\n|\Z)", text, re.DOTALL):
            header, *rows = block.strip().split("\n")
            found.append((header.split("\t"), [[float(x) for x in row.split("\t")] for row in rows]))
        return found

    def check_rows(self, rows, expected):
        self.assertEqual(len(rows), len(expected), rows)
        for row, wanted in zip(rows, expected):
            self.assertEqual(len(row), len(wanted), row)
            for value, exact in zip(row, wanted):
                self.assertAlmostEqual(value, exact, delta=1e-5 * abs(exact))

    def measure(self, text, name):
        return float(re.search(rf"^{name} = (\S+)", text, re.MULTILINE).group(1))

    def test_table_and_measures(self):
        """The load that takes the most power is as large as R1"""
        out = self.run_deck(".dc param rl 100 10k 100\n.print dc v(b) par('v(b)^2/rl')\n"
                            ".meas dc pmax MAX par('v(b)^2/rl')\n.meas dc best MAX_AT par('v(b)^2/rl')\n"
                            ".meas dc half WHEN v(b)=2.5\n.meas dc last FIND v(b) AT=10k")
        self.assertIn("Parameter rl swept from 100 to 10000 (step=100)", out)
        (header, rows), = self.tables(out)
        self.assertEqual(header, ["rl", "v(b)", "par('v(b)^2/rl')"])
        self.check_rows(rows, [[r, voltage(r), voltage(r) ** 2 / r] for r in range(100, 10001, 100)])
        for name, exact in (("pmax", 6.25e-3), ("best", 1e3), ("half", 1e3), ("last", voltage(1e4))):
            self.assertAlmostEqual(self.measure(out, name), exact, delta=1e-5 * exact)

    def test_nested(self):
        out = self.run_deck(".dc v1 list 5 10 param rl list 1k 4k\n.print dc v(b) v(b)/rl\n.meas dc top MAX v(b)",
                            "--raw-out", "out.raw")
        self.assertIn("Source v1 swept over 2 values", out)
        self.assertIn("Nested parameter rl swept over 2 values", out)
        (header, rows), = self.tables(out)
        self.assertEqual(header[:2], ["v1", "rl"])
        self.check_rows(rows, [[5 * k, r, k * voltage(r), k * voltage(r) / r] for r in (1e3, 4e3) for k in (1, 2)])
        self.assertRegex(out, r"rl = 1000:\s*top = 5 at= 10\s*rl = 4000:\s*top = 8 at= 10\s")
        raw = (self.folder / "out.raw").read_text(encoding="utf-8")
        self.assertRegex(raw, r"\t0\tv1\t\S+\n\t1\trl\t")

    def test_logarithmic(self):
        out = self.run_deck(".dc dec param rl 10 1k 1\n.print dc v(b)")
        self.assertIn("Parameter rl swept from 10 to 1000 (1 points per decade)", out)
        self.check_rows(self.tables(out)[0][1], [[r, voltage(r)] for r in (10, 100, 1000)])

    def test_command_and_table_file(self):
        """The command dc in a loop, over what alterparam and alter have set"""
        out = self.run_deck(".control\nset wr_vecnames\nset wr_singlescale\nforeach s 1k 3k\nalterparam rs=$s\n"
                            "alterparam rl=77\nreset\ndc param rl list 1k 3k\nprint v(b)\nwrdata d{$s}.txt v(b) v(b)/rl\n"
                            "op\nprint v(b)\nend\nalter r1=9k\ndc param rl 1k 3k 2k\nprint v(b)\n.endc")
        rows = [table[1] for table in self.tables(out)]
        self.assertEqual(len(rows), 3, out)
        for found, source in zip(rows, (1e3, 3e3, 9e3)):
            self.check_rows(found, [[r, voltage(r, source)] for r in (1e3, 3e3)])
        points = [float(x) for x in re.findall(r"^v\(b\) = (\S+)$", out, re.MULTILINE)]
        self.check_rows([points], [[voltage(77, 1e3), voltage(77, 3e3)]])
        names, *lines = (self.folder / "d3k.txt").read_text(encoding="utf-8").splitlines()
        self.assertEqual(names.split()[0], "rl")
        self.check_rows([[float(x) for x in line.split()] for line in lines],
                        [[r, voltage(r, 3e3), voltage(r, 3e3) / r] for r in (1e3, 3e3)])

    def test_step(self):
        """Another parameter by .STEP, and the same, to which the sweep gives its own values"""
        for step, sources in (("rs list 1k 4k", (1e3, 4e3)), ("rl list 5k 6k", (1e3, 1e3))):
            out = self.run_deck(f".step param {step}\n.dc param rl list 1k 2k\n.print dc v(b)")
            for (_, rows), source in zip(self.tables(out), sources, strict=True):
                self.check_rows(rows, [[r, voltage(r, source)] for r in (1e3, 2e3)])

    def test_worst_case(self):
        """A resistance that the sweep moves has its deviation from the moved value"""
        out = self.run_deck(".dc param rl list 1k 2k 4k\n.meas dc m FIND v(b) AT=4k\n"
                            ".wcase dc m max var=rs:10%,R2.resistance:10%")
        table = {row.split("\t")[0]: float(row.split("\t")[1])
                 for row in out.splitlines() if re.match(r"(Nominal|Worst|Best)\t", row)}
        self.assertAlmostEqual(table["Nominal"], self.measure(out, "m"), delta=1e-5)
        for name, exact in (("Nominal", voltage(4e3)), ("Worst", voltage(4.4e3, 900)), ("Best", voltage(3.6e3, 1100))):
            self.assertAlmostEqual(table[name], exact, delta=1e-4)

    def test_errors(self):
        self.assertIn("the netlist has no .PARAM rx", self.run_deck(".dc param rx 1 2 1", code=2))
        self.assertIn("rl = 0", self.run_deck("R9 b 0 1k SCALE={rl}\n.dc param rl 0 2 1", code=2))
        self.assertIn(".DC PARAM rl", self.run_deck(".dc rl 1k 2k 1k", code=1))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", required=True, help="the program to test")
    options, rest = parser.parse_known_args()
    BINARY = str(Path(options.binary).resolve())
    unittest.main(argv=[sys.argv[0], *rest])
