#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""The commands option and set of a .control block that change the settings of
the analyses. The values are those of a voltage divider whose upper resistor
follows the temperature, computed here; what stays and what goes back is as in
ngspice-47 (run 2026-12-27)."""

import argparse
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

BINARY = ""

# R1 is 1k at 27 °C and 2k at 127 °C
DIVIDER = "Divider\nV1 a 0 dc 1 ac 1\nR1 a b 1k TC1=0.01\nR2 b 0 1k\n"


def divided(celsius, lower=1.0, nominal=27.0):
    return lower / (1.0 + 0.01 * (celsius - nominal) + lower)


class ControlOption(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)

    def run_deck(self, circuit, commands, *options):
        """The values of v(b) that print and echo have written, and the warnings"""
        (self.folder / "deck.cir").write_text(circuit + ".control\n" + commands + "\n.endc\n.end\n", encoding="utf-8")
        result = subprocess.run([BINARY, "deck.cir", "--log-level", "warning", *options], cwd=self.folder,
                                capture_output=True, text=True, timeout=60, check=False)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.output = result.stdout
        return ([float(x) for x in re.findall(r"^v\(b\) = (\S+)$", result.stdout, re.MULTILINE)],
                re.findall(r"(?:warning|error): (.*)", result.stderr))

    def assert_voltages(self, circuit, commands, expected, messages=()):
        voltages, found = self.run_deck(circuit, commands)
        self.assertEqual(found, list(messages))
        self.assertEqual(len(voltages), len(expected), self.output)
        for value, exact in zip(voltages, expected):
            self.assertAlmostEqual(value, exact, delta=1e-5)

    def test_from_the_next_analysis_until_a_reset(self):
        commands = ("op\nprint v(b)\noption temp=127\nprint v(b)\nop\nprint v(b)\nop\nprint v(b)\nset temp = 77\nop\nprint v(b)\n"
                    "options temp=227 reltol=1e-4\nop\nprint v(b)\nreset\nop\nprint v(b)")
        for lines, own in (("", 27), (".options temp=47\n", 47), (".temp 67\n", 67), (".temp 67\n.options temp=47\n", 67)):
            with self.subTest(lines):
                self.assert_voltages(DIVIDER + lines, commands, [divided(t) for t in (own, own, 127, 127, 77, 227, own)])

    def test_lines_run_after_the_block(self):
        self.assert_voltages(DIVIDER + ".op\n.print op v(b)\n", "option temp=127", [divided(127)])
        self.run_deck(DIVIDER + ".dc V1 0 2 1\n.print dc v(b)\n", "op\nset temp=77")
        rows = re.findall(r"^([012])\t(\S+)$", self.output, re.MULTILINE)
        self.assertEqual([float(v) for v, _ in rows], [0.0, 1.0, 2.0])
        for v, value in rows:
            self.assertAlmostEqual(float(value), float(v) * divided(77), delta=1e-5)

    def test_what_the_other_commands_have_changed_stays(self):
        # alter stays until a reset; alterparam waits for one
        self.assert_voltages("t\n.param lower=1k\n" + DIVIDER.split("\n", 1)[1].replace("R2 b 0 1k", "R2 b 0 {lower}"),
                             "alter R2 = 3k\nalter V1 = 2\noption temp=127\nop\nprint v(b)\nalter V1 = 1\nalterparam lower=2k\n"
                             "option temp=77\nop\nprint v(b)\nreset\nop\nprint v(b)\noption temp=77\nop\nprint v(b)",
                             [2.0 * divided(127, 3.0), divided(77, 3.0), divided(27, 2.0), divided(77, 2.0)])

    def test_values_of_variables(self):
        self.assert_voltages(DIVIDER, "let t0 = 77\noption temp=$&t0\nop\nprint v(b)\nlet x = v(b)\noption temp={t0 + 50}\nop\nprint v(b)\n"
                             "foreach t 27 77\nset temp=$t\nop\nprint v(b)\nend\noption temp={100*x+87}\nop\nprint v(b)",
                             [divided(t) for t in (77, 127, 27, 77, 127)])

    def test_plots_and_measures_from_before(self):
        voltages, messages = self.run_deck(DIVIDER, "tran 1u 2u\noption temp=127\nmeas tran first max v(b)\ntran 1u 2u\n"
                                           "meas tran second max v(b)\nlet ratio = tran1.v(b)[1]/v(b)[1]\necho ratio $&ratio\n"
                                           "write both.raw v(b) tran1.v(b)")
        self.assertEqual((voltages, messages), ([], []))
        found = {name: float(value) for name, value in re.findall(r"^(first|second|ratio)\s+=?\s*(\S+)", self.output, re.MULTILINE)}
        self.assertEqual(sorted(found), ["first", "ratio", "second"], self.output)
        for name, exact in (("first", 0.5), ("second", 1.0 / 3.0), ("ratio", 1.5)):
            self.assertAlmostEqual(found[name], exact, delta=1e-5)
        self.assertEqual((self.folder / "both.raw").read_bytes().count(b"Plotname: Transient Analysis"), 2)

    def test_options_of_the_solvers_and_the_models(self):
        # A diode in reverse has its saturation current and that of GMIN
        voltages, messages = self.run_deck("t\nV1 a 0 -1\nR1 a b 1\nD1 b 0 dd\n.model dd d(is=1e-14)\n",
                                           "op\necho i1 $&i(V1)\nlet i1 = i(V1)\necho i1 $&i1\noption gmin=1e-3\nop\nlet i2 = i(V1)\necho i2 $&i2\n"
                                           "set gmin=2e-3\nop\nlet i3 = i(V1)\necho i3 $&i3")
        found = dict(re.findall(r"^(i[123]) (\S+)$", self.output, re.MULTILINE))
        self.assertLess(abs(float(found["i1"])), 1e-11)
        self.assertAlmostEqual(float(found["i2"]), 1e-3 / 1.001, delta=1e-8)
        self.assertAlmostEqual(float(found["i3"]), 2e-3 / 1.002, delta=1e-8)
        del voltages, messages
        # TNOM acts where the elements are read
        self.assert_voltages(DIVIDER, "option tnom=77 temp=127\nop\nprint v(b)\noption tnom=127\nop\nprint v(b)",
                             [divided(127, nominal=77), 0.5])

    def test_values_that_read_the_temperature(self):
        circuit = ("t\nV1 a 0 1\n.param upper={1k*(1+0.01*(TEMPER-27))}\nR1 a b {upper}\n.if (temper > 100)\nR2 b 0 3k\n.else\nR2 b 0 1k\n"
                   ".endif\n")
        self.assert_voltages(circuit, "op\nprint v(b)\nlet x = v(b)\noption temp=127\nop\nprint v(b)\nlet y = v(b)\nalter V1 = {x/y}\nop\nprint v(b)\n"
                             "reset\nop\nprint v(b)", [0.5, 0.6, 0.5, 0.5])
        # A sweep of the temperature after the option, of a circuit that alter has changed
        voltages, messages = self.run_deck(circuit, "op\nlet x = v(b)\noption temp=127\nalter V1 = {2*x*2}\ndc temp 27 127 100\nprint v(b)")
        rows = re.findall(r"^(27|127)\t(\S+)$", self.output, re.MULTILINE)
        self.assertEqual((voltages, messages, [t for t, _ in rows]), ([], [], ["27", "127"]), self.output)
        for (_, value), exact in zip(rows, (1.0, 1.2)):
            self.assertAlmostEqual(float(value), exact, delta=1e-5)

    def test_a_list_of_temperatures(self):
        # Those of .TEMP are for the analyses before the option
        voltages, messages = self.run_deck(DIVIDER + ".temp 27 77\n", "op\nprint v(b)\nwrite list.raw v(b)\noption temp=127\nop\nprint v(b)\nwrite one.raw v(b)")
        self.assertEqual(messages, [])
        self.assertEqual(sorted(path.name for path in self.folder.glob("*.raw")), ["list_27C.raw", "list_77C.raw", "one.raw"])
        for value, t in zip(voltages, (27, 77, 127), strict=True):
            self.assertAlmostEqual(value, divided(t), delta=1e-5)

    def test_messages(self):
        for command, message in [
                ("option", "option: it lists no options here; it changes them, option reltol=1e-4"),
                ("option temp 77", None), ("option nosuch=3", "option nosuch=3: unknown option nosuch"),
                ("option temp=warm", None), ("option autostop", None), ("option temp={nosuch}", None)]:
            with self.subTest(command):
                voltages, messages = self.run_deck(DIVIDER, f"option temp=127\n{command}\nop\nprint v(b)")
                self.assertGreaterEqual(len(messages), 1)
                self.assertAlmostEqual(voltages[0], divided(127), delta=1e-5)
                if message:
                    self.assertEqual(messages, [message])
        # One message, though the netlist is read again; none for the other variables of set
        self.assert_voltages(DIVIDER + ".options nosuch=1\n", "set color0=white noaskquit\noption temp=127\nset temp=77\nop\nprint v(b)",
                             [divided(77)], ["Unknown .OPTION parameter: nosuch"])

    def test_the_form_of_files(self):
        self.assert_voltages(DIVIDER, "op\noption numdgt=3 temp=77\nset wr_singlescale wr_vecnames\nwrdata t.txt v(b)", [])
        self.assertEqual((self.folder / "t.txt").read_text(encoding="utf-8").split(), ["op", "v(b)", "0.000e+00", "5.000e-01"])

    def test_steps(self):
        circuit = DIVIDER.replace("R2 b 0 1k", "R2 b 0 {lower}") + ".step param lower list 1k 3k\n"
        self.assert_voltages(circuit, "op\nprint v(b)\noption temp=127\nop\nprint v(b)",
                             [divided(t, lower) for lower in (1.0, 3.0) for t in (27, 127)])


if __name__ == "__main__":
    arguments = argparse.ArgumentParser()
    arguments.add_argument("--binary", required=True)
    known, rest = arguments.parse_known_args()
    BINARY = str(Path(known.binary).resolve())
    unittest.main(argv=[sys.argv[0], *rest])
