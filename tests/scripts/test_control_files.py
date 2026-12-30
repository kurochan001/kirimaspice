#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""The files of echo, print and display with > and >> in a .control block, and
those of a plot of setplot new. The order in one file is that of the commands,
as in ngspice-47 (run 2026-12-27)."""

import argparse
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

BINARY = ""

DIVIDER = "My divider\nV1 a 0 dc 1 ac 1\nR1 a b 1k\nR2 b 0 3k\n"


class ControlFiles(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name) / "run"
        self.folder.mkdir()

    def run_deck(self, circuit, commands):
        (self.folder / "deck.cir").write_text(circuit + ".control\n" + commands + "\n.endc\n.end\n", encoding="utf-8")
        result = subprocess.run([BINARY, "deck.cir", "--log-level", "warning"], cwd=self.folder,
                                capture_output=True, text=True, timeout=60, check=False)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.output = result.stdout
        return [line.split("warning: ", 1)[-1] for line in result.stderr.splitlines()]

    def text(self, name):
        return (self.folder / name).read_text(encoding="utf-8")

    def test_scalar_columns_alongside_real_and_complex_waveforms(self):
        # V(b) = 3/4 V1. The scalar has its own one-row index scale.
        commands = ("let offset = 1.25\nprint col offset > pre.txt\nop\nprint col v(b) offset > op.txt\n"
                    "dc V1 0 3 1\nprint line offset v(b) i(v1) > line.txt\n"
                    "ac lin 3 10 100\nprint col offset v(b) > ac.txt")
        self.assertEqual(self.run_deck(DIVIDER, commands), [])
        index = "\n=== Values by Index ===\nIndex\toffset\n0\t1.25\n"
        self.assertEqual(self.text("pre.txt"), index)
        self.assertEqual(self.text("op.txt"), "\n=== Values by Index ===\nIndex\tv(b)\toffset\n0\t0.75\t1.25\n")
        self.assertEqual(self.text("line.txt"), "offset = 1.25\nv(b) = ( 0 0.75 1.5 2.25 )\n"
                                              "i(v1) = ( 0 -0.00025 -0.0005 -0.00075 )\n")
        self.assertEqual(self.text("ac.txt"), index + "\n=== AC Analysis ===\nFrequency (Hz)\tv(b)_real\tv(b)_imag\n"
                                                      "10\t0.75\t0\n55\t0.75\t0\n100\t0.75\t0\n")

    def test_one_file_of_several_commands(self):
        # Before the first analysis, behind several, and with a table of wrdata between them
        self.assertEqual(self.run_deck(DIVIDER, "echo head > f.txt\nprint 2*3 >> f.txt\nop\nset appendwrite\nset numdgt = 3\n"
                                                "wrdata f.txt v(b)\nprint v(b) i(R2) >> f.txt\ntf v(b) V1\necho tail >> f.txt\necho shown"), [])
        self.assertEqual(self.text("f.txt"), "head\n2*3 = 6\n 0.000e+00  7.500e-01 \nv(b) = 0.75\ni(R2) = 0.00025\ntail\n")
        self.assertIn("shown\n", self.output)
        self.assertNotIn("tail", self.output)

    def test_begun_anew_and_added_to(self):
        (self.folder / "old.txt").write_text("before\n", encoding="utf-8")
        (self.folder / "new.txt").write_text("before\n", encoding="utf-8")
        self.assertEqual(self.run_deck(DIVIDER, "op\necho one >> old.txt\necho one > new.txt\nop\necho two > new.txt\necho three >> new.txt"), [])
        self.assertEqual(self.text("old.txt"), "before\none\n")
        self.assertEqual(self.text("new.txt"), "two\nthree\n")

    def test_tables(self):
        self.assertEqual(self.run_deck(DIVIDER, "dc V1 0 4 4\nprint v(b) > {$curplot}.txt\nac lin 1 1k 1k\nprint all > ac.txt\nnoise v(b) V1 lin 1 1 1\n"
                                                "display dc1.v(b) > names"), [])
        self.assertEqual(self.text("dc1.txt"), "\n=== DC transfer characteristic ===\nV1\tv(b)\n0\t0\n4\t3\n")
        self.assertEqual(self.text("ac.txt"), "v(a) = 1,0\nv(b) = 0.75,0\ni(V1) = -0.00025,0\n")
        self.assertRegex(self.text("names"), r"^ +dc1\.v\(b\) +: voltage, real, 2 long\n$")

    def test_where_a_file_may_be(self):
        messages = self.run_deck(DIVIDER, "echo x > ../up\nop\necho x > /up\necho x > deck.cir\necho x > .hidden")
        self.assertEqual(messages, ["> ../up is not written: it leaves the folder where the program was started",
                                    "> /up is not written: it is an absolute path",
                                    "> deck.cir is not written: it is the netlist",
                                    "> .hidden is not written: a part of it is hidden"])
        self.assertEqual([path.name for path in self.folder.iterdir()], ["deck.cir"])
        self.assertEqual([path.name for path in self.folder.parent.iterdir()], ["run"])

    def test_each_step_and_temperature(self):
        self.assertEqual(self.run_deck(DIVIDER + ".param r=1k\n.step param r list 1k 2k\n", "echo {r} > a.txt\nop\necho b > b.txt"), [])
        self.assertEqual(len(list(self.folder.glob("a_r_*.txt"))), 2)
        self.assertEqual(len(list(self.folder.glob("b_r_*.txt"))), 2)

    def test_waveforms_of_several_runs(self):
        self.assertEqual(self.run_deck(DIVIDER, "setplot new\nset curplottitle = \"All runs\"\nset all = $curplot\nset k = 1\nforeach r 1k 3k\n"
                                                "alter R1 = $r\ndc V1 0 4 2\nset one = $curplot\nsetplot $all\nlet v{$k} = {$one}.v(b)\nlet n = $k+1\n"
                                                "set k = $&n\ndestroy $one\nend\nset filetype = ascii\nwrite runs.raw\nset wr_singlescale\nwrdata runs.txt v1 v2"), [])
        raw = self.text("runs.raw")
        self.assertEqual(re.findall(r"^Title: (.*)$", raw, re.MULTILINE), ["All runs", "All runs"])
        self.assertEqual(re.findall(r"^Plotname: (.*)$", raw, re.MULTILINE), ["unknown", "unknown"])
        self.assertEqual(re.findall(r"^\t\d\t(\S+)\t", raw, re.MULTILINE), ["index", "n", "v-sweep", "v1", "v2"])
        rows = [[float(x) for x in line.split()] for line in self.text("runs.txt").splitlines()]
        self.assertEqual(rows, [[0.0, 0.0, 0.0], [2.0, 1.5, 1.0], [4.0, 3.0, 2.0]])


if __name__ == "__main__":
    arguments = argparse.ArgumentParser()
    arguments.add_argument("--binary", required=True)
    known, rest = arguments.parse_known_args()
    BINARY = str(Path(known.binary).resolve())
    unittest.main(argv=[sys.argv[0], *rest])
