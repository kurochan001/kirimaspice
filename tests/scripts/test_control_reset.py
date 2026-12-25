#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""The commands alterparam and reset of a .control block. The expected values are
those of the voltage dividers, computed here; that a command acts at all, and on
what, is the behaviour of ngspice-47 (run 2026-12-26)."""

import argparse
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

BINARY = ""

GLOBALS = ("parameters\n.param r=1k g={2*r} q=3 h={q*1k}\nV1 a 0 dc 1 ac 1\nR1 a b {r}\nR2 b 0 {g}\nR3 b 0 {h}\n")
SUBCIRCUIT = ("subcircuit\nV1 a 0 1\nR1 a b 10k\nX1 b sub k=3\nX2 b sub\n"
              ".subckt sub n k=1 z=5k\n.param w=2\nR9 n 0 {k*z*w}\n.ends\n")


def divider(r, q=3.0):
    """v(b) of GLOBALS: R1 = r against 2 r and q kOhm in parallel"""
    below = 1 / (1 / (2 * r) + 1 / (q * 1e3))
    return below / (r + below)


def two_instances(first, second):
    """v(b) of SUBCIRCUIT: 10 kOhm against the resistors of X1 and X2"""
    below = 1 / (1 / first + 1 / second)
    return below / (10e3 + below)


class ControlReset(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)

    def run_deck(self, circuit, commands, *options, code=0):
        deck = self.folder / "deck.cir"
        deck.write_text(circuit + ".control\n" + commands + "\n.endc\n.end\n", encoding="utf-8")
        result = subprocess.run([BINARY, str(deck), *options], cwd=self.folder, capture_output=True, text=True,
                                timeout=60, check=False)
        self.assertEqual(result.returncode, code, result.stderr)
        return result

    def voltages(self, result):
        """What `print v(b)` wrote"""
        return [float(value) for value in re.findall(r"^v\(b\) = (\S+)$", result.stdout, re.MULTILINE)]

    def check(self, circuit, commands, expected):
        result = self.run_deck(circuit, commands)
        found = self.voltages(result)
        self.assertEqual(len(found), len(expected), result.stdout)
        for value, wanted in zip(found, expected):
            self.assertAlmostEqual(value, wanted, delta=1e-5 * abs(wanted), msg=result.stdout)
        return result

    def test_a_parameter_changes_at_the_reset_with_all_that_it_gives(self):
        point = "op\nprint v(b)\n"
        self.check(GLOBALS, point + "alterparam r=2k\n" + point + "reset\n" + point +
                   "alterparam Q = 5\nreset\n" + point,
                   [divider(1e3), divider(1e3), divider(2e3), divider(2e3, 5)])

    def test_the_value_is_evaluated_by_the_reset(self):
        point = "reset\nop\nprint v(b)\n"
        # q of a later command counts in r, as on the lines of .PARAM
        self.check(GLOBALS, "alterparam r={q*1k}\nalterparam q=4\n" + point +
                   "alterparam r='1k * 3'\n" + point +
                   "let x = 9k\nalterparam r=$&x $ from a variable\n" + point,
                   [divider(4e3, 4), divider(3e3, 4), divider(9e3, 4)])
        # g of line 2 is written with r, but the fault is that of the command
        failed = self.run_deck(GLOBALS, "op\nalterparam r={nosuch*2}\nreset\nop", code=2)
        self.assertRegex(failed.stderr, r"line 9: Error evaluating .PARAM r .*nosuch")

    def test_reset_ends_alter_and_keeps_alterparam(self):
        point = "op\nprint v(b)\n"
        ohms = 1 / (1 / 2e3 + 1 / 3e3)
        self.check(GLOBALS, "alter r1=3k\n" + point + "reset\n" + point + "alterparam r=2k\nalter r1=4k\n" + point +
                   "reset\n" + point + "reset\nreset\n" + point,
                   [ohms / (3e3 + ohms), divider(1e3), ohms / (4e3 + ohms), divider(2e3), divider(2e3)])

    def test_loops_go_on_after_a_reset(self):
        self.check(GLOBALS, "let n = 1\nwhile n < 4\nlet x = n*1k\nalterparam r = $&x\nreset\nop\nprint v(b)\n"
                   "let n = n + 1\nend\nforeach r 5k 7k\nrepeat 2\nalterparam r=$r\nreset\nop\nprint v(b)\nend\nend",
                   [divider(r) for r in (1e3, 2e3, 3e3, 5e3, 5e3, 7e3, 7e3)])

    def test_a_parameter_of_a_subcircuit_changes_in_every_instance(self):
        point = "op\nprint v(b)\n"
        self.check(SUBCIRCUIT, point + "alterparam sub z=1k\nreset\n" + point + "alterparam SUB W={z*1m}\nreset\n" + point +
                   "alterparam sub k=10\nreset\n" + point,  # X1 gives k=3 itself
                   [two_instances(30e3, 10e3), two_instances(6e3, 2e3), two_instances(3e3, 1e3),
                    two_instances(10e3, 10e3)])

    def test_what_the_netlist_does_not_have_is_named_and_skipped(self):
        for circuit, command, named, expected in (
                (GLOBALS, "alterparam nosuch=3", "no .PARAM nosuch", divider(1e3)),
                (GLOBALS, "alterparam nosub r=3", "no .SUBCKT nosub", divider(1e3)),
                (GLOBALS, "alterparam r 4k", "expected alterparam", divider(1e3)),
                (GLOBALS, "alterparam r=", "expected alterparam", divider(1e3)),
                (GLOBALS, "alterparam r={2", "no closing }", divider(1e3)),
                (GLOBALS, "alterparam r=2k g=1", "not read: g=1", divider(2e3)),
                (SUBCIRCUIT, "alterparam sub R9=3", "sub has no parameter R9", two_instances(30e3, 10e3)),
                (SUBCIRCUIT, "alterparam k=3", "no .PARAM k", two_instances(30e3, 10e3))):
            with self.subTest(command=command):
                result = self.check(circuit, command + "\nreset\nop\nprint v(b)", [expected])
                self.assertIn(named, result.stderr)

    def test_lines_of_the_netlist_follow_the_parameters(self):
        # The branch of .IF, the times of .TRAN and the temperature
        circuit = ("lines\n.param kind=2 stop=4u hot=50\nV1 a 0 1\nR2 b 0 1k\n.model warm r(tc1=1m)\n"
                   ".if (kind==1)\nR1 a b 3k\n.else\nR1 a b warm 1k\n.endif\n.temp {hot}\n.tran 1u {stop}\n")
        result = self.run_deck(circuit, "run\nprint v(b)\nalterparam stop=6u\nalterparam hot=127\nreset\nrun\n"
                               "print v(b)\nalterparam kind=1\nreset\nrun\nprint v(b)")
        tables = result.stdout.split("=== Transient")[1:]
        ends = [table.strip().split("\n") for table in tables]
        last = [[float(word) for word in re.findall(r"^\S+\s+\S+$", table, re.MULTILINE)[-1].split()] for table in tables]
        self.assertEqual(len(ends), 3)
        for (time, value), stop, ohms in zip(last, (4e-6, 6e-6, 6e-6), (1023.0, 1100.0, 3e3)):
            self.assertAlmostEqual(time, stop, delta=1e-12)
            self.assertAlmostEqual(value, 1e3 / (1e3 + ohms), delta=1e-5)

    def test_results_outlast_a_reset(self):
        # print, meas and wrdata after it belong to the analysis before it
        circuit = GLOBALS + "C1 b 0 1p\n"
        result = self.run_deck(circuit, "tran 1u 3u\nalterparam r=2k\nreset\nprint v(b)\nmeas tran before avg v(b)\n"
                               "wrdata first.txt v(b)\ntran 1u 5u\nmeas tran after avg v(b)\nwrdata second.txt v(b)\n"
                               "setplot tran1\nwrdata again.txt v(b)")
        measures = dict(re.findall(r"^(before|after)\s*=\s*(\S+)", result.stdout, re.MULTILINE))
        self.assertAlmostEqual(float(measures["before"]), divider(1e3), delta=1e-5)
        self.assertAlmostEqual(float(measures["after"]), divider(2e3), delta=1e-5)
        files = {name: [[float(word) for word in line.split()] for line in
                        (self.folder / name).read_text(encoding="utf-8").splitlines()]
                 for name in ("first.txt", "second.txt", "again.txt")}
        self.assertEqual(files["first.txt"], files["again.txt"])
        for name, stop, ohms in (("first.txt", 3e-6, 1e3), ("second.txt", 5e-6, 2e3)):
            self.assertAlmostEqual(files[name][-1][0], stop, delta=1e-12)
            self.assertAlmostEqual(files[name][-1][1], divider(ohms), delta=1e-5)

    def test_lines_without_run_follow_the_block_once(self):
        # with the values of the last reset; an analysis of a command is not repeated
        circuit = GLOBALS + ".op\n.ac lin 1 1k 1k\n.print ac v(b)\n"
        result = self.check(circuit, "op\nprint v(b)\nalterparam r=2k\nreset\nalterparam r=4k\nreset",
                            [divider(1e3)])
        self.assertEqual(result.stdout.count("=== DC Operating Point ==="), 1)
        rows = re.findall(r"^1000\s+(\S+)", result.stdout, re.MULTILINE)
        self.assertEqual(len(rows), 1, result.stdout)
        self.assertAlmostEqual(float(rows[0]), divider(4e3), delta=1e-5)

    def test_files_hold_every_reading(self):
        # The raw file has each plot, the SSF file the last transient, although an
        # operating point of another reading follows it
        self.run_deck(GLOBALS + "C1 b 0 1p\n", "op\nalterparam r=2k\nreset\ntran 1u 3u\nreset\nop",
                      "--raw-out", "out.raw", "-o", "out.ssf")
        raw = (self.folder / "out.raw").read_text(encoding="utf-8")
        self.assertEqual(re.findall(r"^Plotname: (.*)$", raw, re.MULTILINE),
                         ["DC Operating Point", "Transient Analysis", "DC Operating Point"])
        self.assertRegex((self.folder / "out.ssf").read_bytes(), rb"file\.analysis[^A-Za-z]*TRAN")

    def test_alterparam_stands_above_step(self):
        result = self.run_deck(GLOBALS + ".step param r list 1k 5k\n",
                               "op\nprint v(b)\nalterparam q=9\nreset\nop\nprint v(b)\nalterparam r=2k\nreset\nop\nprint v(b)")
        expected = [divider(1e3), divider(1e3, 9), divider(2e3, 9), divider(5e3), divider(5e3, 9), divider(2e3, 9)]
        for value, wanted in zip(self.voltages(result), expected, strict=True):
            self.assertAlmostEqual(value, wanted, delta=1e-5)

    def test_values_that_read_the_temperature(self):
        # 10 Ohm per degree: each reading at the temperatures of its own .TEMP line
        circuit = "temper\n.param slope=10 t=50\nV1 a 0 1\nR1 a b 1k\nR2 b 0 {slope*temper}\n.temp {t}\n"
        self.check(circuit, "op\nprint v(b)\nalterparam slope=20\nreset\nop\nprint v(b)\nalterparam t=100\nreset\nop\nprint v(b)",
                   [500 / 1500, 1000 / 2000, 2000 / 3000])
        swept = self.run_deck(circuit, "alterparam slope=20\nreset\ndc temp 25 75 25\nprint v(b)")
        rows = re.findall(r"^(25|50|75)\s+(\S+)$", swept.stdout, re.MULTILINE)
        self.assertEqual([row[0] for row in rows], ["25", "50", "75"], swept.stdout)
        for degrees, value in rows:
            ohms = 20 * float(degrees)
            self.assertAlmostEqual(float(value), ohms / (1000 + ohms), delta=1e-5)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", required=True)
    known, rest = parser.parse_known_args()
    BINARY = str(Path(known.binary).resolve())
    unittest.main(argv=[sys.argv[0], *rest])
