#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""The program with commands of a .control block that compute with results: the
order of its output, the files, and the runs of .STEP and .TEMP. The values are
those of voltage dividers, computed here. The commands themselves are tested in
tests/unit/test_control_results.cpp."""

import argparse
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

BINARY = ""

DIVIDER = "divider\n.param r=1k\nV1 a 0 dc 1 ac 1\nR1 a b 1k\nR2 b 0 {r}\n"


class ControlResults(unittest.TestCase):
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

    def test_the_lines_stand_behind_their_analysis(self):
        result = self.run_deck(DIVIDER, "echo start\ndc V1 0 4 1\nprint v(b) v(b)[2]\nlet x = v(b)[3]\n"
                               "alter R2 = 1k*x*2\nop\nprint v(b)\nprint v(b)[0]\nlet y = x + v(b)\necho y is $&y", "--log-level", "warning")
        self.assertEqual(result.stderr, "")
        # In the order of the commands; the table has no column more
        parts = ["start\n", "=== DC Sweep Results ===", "V1\tv(b)\n0\t0\n1\t0.5\n2\t1\n3\t1.5\n4\t2\n", "v(b)[2] = 1\n",
                 "=== DC Operating Point ===", "V(b) = 0.75 V\n", "v(b) = 0.75\n", "v(b)[0] = 0.75\ny is 2.25\n"]
        places = [result.stdout.find(part) for part in parts]
        self.assertNotIn(-1, places, result.stdout)
        self.assertEqual(places, sorted(places), result.stdout)

    def test_the_output_is_that_without_the_commands(self):
        # A command that reads a result runs the analysis before the program does
        circuit = ("rc\nV1 a 0 PULSE(0 1 0 1u) ac 1\nR1 a b 1k\nC1 b 0 1n\nD1 b 0 dm\n.model dm d(is=1f)\n"
                   ".save v(b) @d1[id]\n.four 100k v(b)\n.param q=1k\nR2 b 0 {q}\n")
        commands = ["dc V1 0 1 0.5\nmeas dc m max v(b)\n", "dc param q 1k 3k 1k\nprint v(b)\n", "op\nprint v(b)\n",
                    "tran 0.1u 20u\nmeas tran t when v(b)=0.2\nprint v(b)\nwrdata t.txt v(b)\n", "alter R1 = 2k\ntran 0.1u 10u\n",
                    "ac dec 3 1k 1meg\nprint vm(b)\n"]
        outputs = []
        for more in ("", "let x = length(time)\n"):
            for name in ("out.raw", "t.txt", "deck_ac.csv"):
                (self.folder / name).unlink(missing_ok=True)
            block = "".join(c + (more.replace("time", "v(b)")) for c in commands)
            result = self.run_deck(circuit, block, "--log-level", "warning", "--raw-out", "out.raw")
            self.assertEqual(result.stderr, "")
            files = [(self.folder / name).read_text() for name in ("out.raw", "t.txt", "deck_ac.csv")]
            # The two runs have another date, and may take another time
            files = [re.sub(r"^(?:Date|# Date|# Total Time):.*$", "", text, flags=re.MULTILINE) for text in files]
            outputs.append([result.stdout, *files])
        self.assertIn("Fourier", outputs[0][0])
        self.assertEqual(outputs[0], outputs[1])

    def test_waveforms_of_the_commands(self):
        result = self.run_deck(DIVIDER, "dc V1 0 2 1\nlet p = v(a)*v(b)\nprint v(b) p p-v(b)\nwrdata power p v(b)\n"
                               "ac lin 2 1k 2k\nlet h = v(b)/v(a)\nprint h mag(h)\nwrdata gain h",
                               "--log-level", "warning", "--raw-out", "out.raw")
        self.assertEqual(result.stderr, "")
        self.assertIn("V1\tv(b)\tp\tp-v(b)\n0\t0\t0\t0\n1\t0.5\t0.5\t0\n2\t1\t2\t1\n", result.stdout)
        self.assertIn("Frequency (Hz)\th_real\th_imag\tmag(h)\n1000\t0.5\t0\t0.5\n2000\t0.5\t0\t0.5\n", result.stdout)
        numbers = lambda name: [[float(x) for x in line.split()] for line in (self.folder / name).read_text().splitlines()]
        self.assertEqual(numbers("power"), [[0, 0, 0, 0], [1, 0.5, 1, 0.5], [2, 2, 2, 1]])
        self.assertEqual(numbers("gain"), [[1000, 0.5, 0], [2000, 0.5, 0]])
        # The raw file has the signals of the circuit
        self.assertNotIn("@#", (self.folder / "out.raw").read_text())
        self.assertNotIn("@#", result.stdout)

    def test_ranges_and_rows(self):
        # In the files each has its own scale; those of another length need another file
        result = self.run_deck(DIVIDER, "let r = vector(3)\ndc V1 0 4 1\nlet w = v(b)[3,1]\nprint v(b) w v(a)[1,2]\nprint r\nwrdata own v(b)[2,4] w\n"
                               "wrdata mixed w v(b)\nset wr_vecnames\nwrdata named r w\nset wr_singlescale\nwrdata one v(b)[2,4] v(a)[2,4]\n"
                               "wrdata two r w\nac lin 3 1k 3k\nwrdata gain v(b)[[2k,3k]]\nnoise v(b) V1 lin 1 1k 1k\nlet r[1] = 9\nwrdata row r",
                               "--log-level", "warning")
        self.assertEqual(re.findall(r"wrdata .*", result.stderr),
                         ["wrdata mixed is not written: w has 3 points and v(b) has 5: the columns of a file need the same number",
                          "wrdata two is not written: r and w have different scales, and set wr_singlescale asks for one"])
        parts = ["=== DC Sweep Table ===\nV1\tv(b)\n0\t0\n1\t0.5\n2\t1\n3\t1.5\n4\t2\n", "=== Selected Points ===\nV1\tw\n3\t1.5\n2\t1\n1\t0.5\n",
                 "=== Selected Points ===\nV1\tv(a)[1,2]\n1\t1\n2\t2\n", "=== Values by Index ===\nIndex\tr\n0\t0\n1\t1\n2\t2\n", "=== Noise Analysis"]
        places = [result.stdout.find(part) for part in parts]
        self.assertNotIn(-1, places, result.stdout)
        self.assertEqual(places, sorted(places), result.stdout)
        lines = lambda name: (self.folder / name).read_text().splitlines()
        numbers = lambda rows: [[float(x) for x in line.split()] for line in rows]
        self.assertEqual(numbers(lines("own")), [[2, 1, 3, 1.5], [3, 1.5, 2, 1], [4, 2, 1, 0.5]])
        self.assertEqual((lines("named")[0].split(), numbers(lines("named")[1:])),
                         (["index", "r", "v-sweep", "w"], [[0, 0, 3, 1.5], [1, 1, 2, 1], [2, 2, 1, 0.5]]))
        self.assertEqual((lines("one")[0].split(), numbers(lines("one")[1:])),
                         (["v-sweep", "v(b)[2,4]", "v(a)[2,4]"], [[2, 1, 2], [3, 1.5, 3], [4, 2, 4]]))
        self.assertEqual(numbers(lines("gain")[1:]), [[2000, 0.5, 0], [3000, 0.5, 0]])
        self.assertEqual(numbers(lines("row")[1:]), [[0, 0], [1, 9], [2, 2]])
        self.assertEqual([(self.folder / name).exists() for name in ("mixed", "two")], [False, False])

    def test_complex_waveforms_outside_ac(self):
        # h is 0.5/(1 + j f/f0) with f0 = 1/(2 pi 500 1n), so that its parts at f0 are 0.25 and -0.25
        circuit = DIVIDER.replace("R2", "C1 b 0 {1/(2*pi*500*100k)}\nR2")
        result = self.run_deck(circuit, "ac lin 3 100k 100.0000001k\nlet h = v(b)/v(a)\ndc V1 0 2 1\nlet q = v(a)*ac1.h\n"
                               "print q v(a) mag(q)\nwrdata parts q v(a)", "--log-level", "warning")
        self.assertEqual(result.stderr, "")
        self.assertIn("V1\tq_real\tq_imag\tv(a)\tmag(q)\n0\t0\t0\t0\t0\n1\t0.25\t-0.25\t1\t0.353553\n"
                      "2\t0.5\t-0.5\t2\t0.707107\n", result.stdout.replace("\t-0\t", "\t0\t"))
        rows = [[float(x) for x in line.split()] for line in (self.folder / "parts").read_text().splitlines()]
        for row, v in zip(rows, (0, 1, 2), strict=True):
            for value, expected in zip(row, (v, v / 4, -v / 4, v, v), strict=True):
                self.assertAlmostEqual(value, expected, 6)

    def test_one_frequency(self):
        # h is 0.5/(1 + j) there
        circuit = DIVIDER.replace("R2", "C1 b 0 {1/(2*pi*500*100k)}\nR2")
        result = self.run_deck(circuit, "ac lin 1 100k 100k\nlet h = v(b)/v(a)\nprint h\necho h is $&h\nwrdata one h\nop\nlet y = v(a)*h\nprint y",
                               "--log-level", "warning")
        self.assertEqual(result.stderr, "")
        self.assertTrue(result.stdout.startswith("h = 0.25,-0.25\nh is 0.25,-0.25\n"), result.stdout)
        self.assertTrue(result.stdout.endswith("\ny = 0.25,-0.25\n"), result.stdout)
        values = [float(x) for x in (self.folder / "one").read_text().split()]
        for value, expected in zip(values, (1e5, 0.25, -0.25), strict=True):
            self.assertAlmostEqual(value, expected, 6)

    def test_each_table_has_the_lines_behind_its_setplot(self):
        result = self.run_deck(DIVIDER, "dc V1 0 1 1\nlet p = v(b)*4\ndc V1 0 2 2\nprint v(b)\nmeas dc second max v(b)\nsetplot dc1\nprint p\n"
                               "meas dc first max p\nprint first", "--log-level", "warning")
        self.assertEqual(result.stderr, "")
        parts = ["V1\tp\n0\t0\n1\t2\n", "first = 2 at= 1\n", "V1\tv(b)\n0\t0\n2\t1\n", "second = 1 at= 2\nfirst = 2\n"]
        places = [result.stdout.find(part) for part in parts]
        self.assertNotIn(-1, places, result.stdout)
        self.assertEqual(places, sorted(places), result.stdout)

    def test_powers_in_a_row(self):
        # In a bare expression from the right, as in the commands, and in par('...') and .MEASURE from the left
        deck = self.folder / "lines.cir"
        deck.write_text(DIVIDER + ".dc V1 2 3 1\n.print dc par('v(a)^3^2') v(a)^3^2 (v(a)^3)^2\n.meas dc m param='2^3^2'\n"
                        ".meas dc p max par('v(a)^3^2')\n.end\n", encoding="utf-8")
        result = subprocess.run([BINARY, str(deck), "--log-level", "warning"], cwd=self.folder, capture_output=True, text=True,
                                timeout=60, check=False)
        self.assertEqual((result.returncode, result.stderr), (0, ""))
        self.assertIn("V1\tpar('v(a)^3^2')\tv(a)^3^2\t(v(a)^3)^2\n2\t64\t512\t64\n3\t729\t19683\t729\n", result.stdout)
        self.assertIn("m = 64\n", result.stdout)
        self.assertIn("p = 729 at= 3\n", result.stdout)
        result = self.run_deck(DIVIDER, "dc V1 2 3 1\nprint v(a)^3^2 par('v(a)^3^2')\nwrdata powers v(a)^3^2 par('v(a)^3^2')", "--log-level", "warning")
        self.assertEqual(result.stderr, "")
        self.assertIn("V1\tv(a)^3^2\tpar('v(a)^3^2')\n2\t512\t64\n3\t19683\t729\n", result.stdout)
        rows = [[float(x) for x in line.split()] for line in (self.folder / "powers").read_text().splitlines()]
        self.assertEqual(rows, [[2, 512, 2, 64], [3, 19683, 3, 729]])

    def test_each_value_of_step_and_temp_has_its_results(self):
        block = "op\nlet x = v(b)\nif x > 0.6\necho above $&x\nelse\necho below $&x\nend"
        result = self.run_deck(DIVIDER.replace("V1", ".step param r list 1k 3k 4k\nV1"), block, "--log-level", "warning")
        self.assertEqual(result.stderr, "")
        self.assertEqual(re.findall(r"^(?:above|below) .*$", result.stdout, re.MULTILINE), ["below 0.5", "above 0.75", "above 0.8"])
        # R1 is 1 kOhm at 27 C and grows by 10 Ohm for each degree
        circuit = "t\nV1 a 0 1\nR1 a b 1k tc1=0.01\nR2 b 0 1k\n.temp 27 77 127\n"
        result = self.run_deck(circuit, block, "--log-level", "warning")
        self.assertEqual(result.stderr, "")
        self.assertEqual(re.findall(r"^(?:above|below) .*$", result.stdout, re.MULTILINE), ["below 0.5", "below 0.4", "below 0.333333"])

    def test_waveforms_of_each_value_of_step(self):
        result = self.run_deck(DIVIDER.replace("V1", ".step param r list 1k 3k\nV1"), "dc V1 0 1 1\nlet p = 2*v(b)\nprint p\nprint vecmax(p)",
                               "--log-level", "warning")
        self.assertEqual(result.stderr, "")
        self.assertEqual(re.findall(r"^V1\tp\n0\t0\n1\t(\S+)$", result.stdout, re.MULTILINE), ["1", "1.5"])
        self.assertEqual(re.findall(r"^vecmax\(p\) = (\S+)$", result.stdout, re.MULTILINE), ["1", "1.5"])

    def test_values_that_read_the_temperature(self):
        # R2 is 1 kOhm at 27 C and 2 kOhm at 127 C, also in a sweep of the temperature
        circuit = "t\nV1 a 0 1\nR1 a b 1k\nR2 b 0 {1k*(1+(temper-27)/100)}\n.temp 127\n"
        result = self.run_deck(circuit, "op\nprint v(b)[0]\ndc temp 27 127 50\nprint v(b)[0] v(b)[2]", "--log-level", "warning")
        self.assertEqual(result.stderr, "")
        self.assertEqual(re.findall(r"^v\(b\)\[\d\] = (\S+)$", result.stdout, re.MULTILINE), ["0.666667", "0.5", "0.666667"])

    def test_an_analysis_that_fails_ends_the_run_once(self):
        circuit = "t\nV1 a 0 1\nV2 a 0 2\nR1 a 0 1k\n"
        plain = self.run_deck(circuit, "op", "--log-level", "error", code=1)
        read = self.run_deck(circuit, "echo before\nop\nlet x = v(a)\necho behind", "--log-level", "error", code=1)
        self.assertEqual(read.stderr, plain.stderr)
        self.assertEqual(read.stdout, "before\n" + plain.stdout)

    def test_a_line_of_comment_is_no_command(self):
        plain = self.run_deck(DIVIDER, "foreach r 1k 3k\nalter R2 = $r\nop\nend\nprint v(b)", "--log-level", "warning")
        read = self.run_deck(DIVIDER, "* first\nforeach r 1k 3k\n  * of the loop\nalter R2 = $r\n*op\nop\nend\nprint v(b)\n*",
                             "--log-level", "warning")
        self.assertIn("v(b) = 0.75", plain.stdout)
        self.assertEqual((read.stdout, read.stderr), (plain.stdout, ""))

    def test_echo_is_on_standard_output(self):
        result = self.run_deck(DIVIDER, "let x = 2\necho x is $&x\nop\necho after op")
        self.assertTrue(result.stdout.startswith("x is 2\n\n=== DC Operating Point ==="), result.stdout)
        self.assertTrue(result.stdout.endswith("\nafter op\n"), result.stdout)
        self.assertNotIn("after op", result.stderr)


if __name__ == "__main__":
    arguments = argparse.ArgumentParser()
    arguments.add_argument("--binary", required=True)
    known, rest = arguments.parse_known_args()
    BINARY = str(Path(known.binary).resolve())
    unittest.main(argv=[sys.argv[0], *rest])
