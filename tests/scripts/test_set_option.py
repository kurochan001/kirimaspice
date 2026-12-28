#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""--set NAME=VALUE and --probe SIGNAL: a run with them writes what the netlist writes
with that value or that .PROBE line in it, bit for bit."""

import argparse
import itertools
import re
import subprocess
import sys
import tempfile
import unittest
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

BINARY = ""

# A diode, so that the tolerances matter, and a resistor in a subcircuit
CIRCUIT = """A rectifier with a load
.param level=2
V1 in 0 SIN(0 5 1k)
V2 bias 0 {level}
I1 0 out 1m
R1 in a 100
D1 a out dd
X1 out bias load
.subckt load p q
R1 p q 1k
C1 p q 1u
.ends
.model dd d(is=1e-14 rs=1 cjo=2p tt=5n)
"""
TRAN = ".tran 20u 1m\n"
ADAPTIVE = ".options adaptive_step=1\n"


class SetOption(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder, self.numbers = Path(folder.name), itertools.count()

    def run_deck(self, text, *values, code=0):
        """What it prints, its warnings and errors, and the raw file without its date"""
        folder = self.folder / str(next(self.numbers))
        folder.mkdir()
        (folder / "x.sp").write_text(text + ".end\n", encoding="utf-8")
        result = subprocess.run([BINARY, "--log-level=warning", "--raw-binary-out=x.raw", *(f"--set={value}" for value in values), "x.sp"], cwd=folder,
                                stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=120, check=False)
        self.assertEqual(result.returncode, code, result.stderr)
        raw = folder / "x.raw"
        return (result.stdout, re.findall(r"(?:warning|error): (.*)", result.stderr), re.sub(rb"(?m)^Date: .*$", b"", raw.read_bytes()) if raw.exists() else None)

    def assert_same(self, cases):
        """`cases`: the netlist, the given values, and the netlist that has them"""
        with ThreadPoolExecutor(4) as pool:
            runs = [[pool.submit(self.run_deck, *deck) for deck in ((text, *values), (written,), (text,))] for text, values, written in cases]
        for (_, values, _), (given, written, plain) in zip(cases, runs):
            with self.subTest(values):
                self.assertEqual(given.result(), written.result())
                self.assertNotEqual(given.result()[2], plain.result()[2], "the value matters")

    def test_settings_are_those_of_the_options(self):
        fixed, adaptive = CIRCUIT + TRAN, CIRCUIT + ADAPTIVE + TRAN
        self.assert_same([(text, values, text + ".options " + " ".join(values) + "\n") for text, values in (
            (fixed, ["METHOD=be"]), (fixed, ["method=Gear2"]), (fixed, ["ADAPTIVE_STEP=1"]), (fixed, ["RELTOL=0.2", "VNTOL=0.1"]), (fixed, ["ABSTOL=1u", "VNTOL=1m"]),
            (adaptive, ["ADAPTIVE_STEP=0"]), (adaptive, ["TRTOL=1"]), (adaptive, ["LTE_RELTOL=1e-4"]), (adaptive, ["LTE_ABSTOL=0.01"]), (adaptive, ["CHGTOL=1n"]),
            (adaptive, ["MAXORD=1"]), (adaptive, ["ERROR_EST=combined"]))])
        # They count more than the lines of the netlist, also at another place of it.
        self.assert_same([(".options method=trap\n".join([CIRCUIT, TRAN]) + ".options method=gear2\n", ["METHOD=be"], CIRCUIT + ".options method=be\n" + TRAN)])

    def test_the_times_stand_in_the_line_tran(self):
        def tran(old, new, options=""):
            return (f"{CIRCUIT}{options}.tran {old}\n", f"{CIRCUIT}{options}.tran {new}\n")
        self.assert_same([(text, values, written) for values, (text, written) in (
            (["TSTEP=10u"], tran("20u 1m", "10u 1m")), (["TSTEP=10u"], tran("20u 1m", "10u 1m", ADAPTIVE)), (["TSTEP=40u"], tran("20u 1m 0 30u", "40u 1m 0 30u")),
            (["TSTOP=2m"], tran("20u 1m", "20u 2m")), (["tstop=2m"], tran("0 1m 0.5m", "0 2m 0.5m")), (["TMAX=5u"], tran("20u 1m", "20u 1m 0 5u", ADAPTIVE)),
            (["TMAX=5u", "TSTOP=0.5m", "TSTEP=10u"], tran("20u 1m 0.1m 15u uic", "10u 0.5m 0.1m 5u uic")))])
        # A source whose times follow those of the analysis
        pulse = "A pulse\nV1 a 0 PULSE(0 1)\nR1 a 0 1k\n"
        self.assert_same([(pulse + ".tran 1u 20u\n", ["TSTEP=2u", "TSTOP=50u"], pulse + ".tran 2u 50u\n")])
        self.assertIn("TSTART", self.run_deck(CIRCUIT + ".tran 20u 1m 0.5m\n", "TSTOP=0.4m", code=2)[1][0])

    def test_sources_and_resistors(self):
        text = CIRCUIT + TRAN
        self.assert_same([(text, values, text.replace(old, new)) for values, old, new in (
            (["V2=-1.5"], "0 {level}", "0 -1.5"), (["i1=2m"], "out 1m", "out 2m"), (["R1=4.7k"], "in a 100", "in a 4.7k"), (["x1.r1=2k"], "p q 1k", "p q 2k"))])
        warm = CIRCUIT.replace("a 100", "a 100 tc1=0.01") + ".temp 127\n" + TRAN
        self.assert_same([(warm, ["R1=200"], warm.replace("a 100 ", "a 200 "))])
        self.assert_same([(text, ["X1.R1=2k", "R1=200", "METHOD=be", "TSTOP=2m"], text.replace("p q 1k", "p q 2k").replace("a 100", "a 200").replace("20u 1m", "20u 2m") + ".options method=be\n")])

    def test_every_analysis_has_them(self):
        divider = "Divider\n.param r=1k\nV1 a 0 dc 1 ac 1\nR1 a b {r} tc1=0.01\nR2 b 0 1k\n"
        other = divider.replace("b 0 1k", "b 0 3k")
        lines = [".op\n.print op v(b)\n", ".dc V1 0 2 1\n.print dc v(b)\n", ".ac dec 2 1 100\n.print ac vm(b)\n", ".tf v(b) V1\n.op\n", ".op\n.print op v(b)\n.step param r list 1k 2k\n",
                 ".op\n.print op v(b)\n.temp 27 127\n", "R3 b 0 {agauss(1k,100,1)}\n.dc V1 1 2 1\n.measure dc m find v(b) at=1\n.mc 4 dc seed=3\n",
                 ".op\n.wcase dc v(b) max var=r:10%\n", ".op\n.optimize cobyla objective=v(b) target=0.4 param=r:1k:100:10k\n", ".control\nop\nprint v(b)\nalter r1=5k\nop\nprint v(b)\nreset\nop\nprint v(b)\n.endc\n"]
        with ThreadPoolExecutor(4) as pool:
            runs = [[pool.submit(self.run_deck, deck + more, *values) for deck, values in ((divider, ["R2=3k"]), (other, []), (divider, []))] for more in lines]
        for more, (given, written, plain) in zip(lines, runs):
            with self.subTest(more):
                self.assertEqual(given.result(), written.result())
                self.assertNotEqual(given.result()[0], plain.result()[0], "the value matters")

    def test_the_commands_of_a_control_block(self):
        rc = "RC\nV1 a 0 1\nR1 a b 1k\nX1 b s\n.subckt s b\nR1 b 0 1k\nC1 b 0 1u ic=0\n.ends\n"
        block = ".control\n{}tran 0.1m 2m uic\nprint v(b)[length(v(b))-1] length(v(b))\nalter V1 = 3\ntran 0.1m 2m uic\nprint v(b)[length(v(b))-1]\nreset\n{}op\nprint v(b)\n.endc\n"
        written = rc.replace("b 0 1k", "b 0 3k")
        self.assert_prints(rc + block.format("", ""), ["X1.R1=3k", "METHOD=be", "TSTOP=1m"], written + ".options method=be\n" + block.format("", "").replace("0.1m 2m", "0.1m 1m"))
        # What a command says comes later, and counts.
        self.assert_prints(rc + block.format("option method=trap\nalter V1=2\n", ""), ["X1.R1=3k", "METHOD=be", "V1=7"],
                           written.replace("a 0 1", "a 0 7") + ".options method=be\n" + block.format("option method=trap\nalter V1=2\n", ""))

    def assert_prints(self, text, values, written):
        given = self.run_deck(text, *values)
        self.assertEqual(given[:2], self.run_deck(written)[:2])
        self.assertNotEqual(given[0], self.run_deck(text)[0], "the values matter")

    def test_what_cannot_be_given(self):
        text = CIRCUIT + TRAN
        for values, reason in (
                (["METHOD"], "'METHOD' is not NAME=VALUE"), (["=1"], "'=1' is not NAME=VALUE"), (["R1="], "'R1=' is not NAME=VALUE"), (["METHOD=heun"], "METHOD must be one of auto, "),
                (["RELTOL=much"], "RELTOL must be a number, not 'much'"), (["RELTOL=1"], "RELTOL must lie between 0 and 1"), (["ITL4=1.5"], "ITL4 must be an integer"), (["MAXORD=7"], "MAXORD must lie"),
                (["ADAPTIVE_STEP=true"], "ADAPTIVE_STEP must be 0 or 1, not 'true'"), (["TSTOP=0"], "TSTOP must be a positive number"), (["TSTEP=-1u"], "TSTEP must be a positive number"),
                (["R1=1k", "r1=2k"], "r1 is given twice"), (["Method=be", "METHOD=trap"], "METHOD is given twice"),
                (["R1=0"], "R1 must be a positive number"), (["R9=1k"], "the circuit has no element R9"), (["X1.C1=1u"], "X1.C1 is neither a source nor a resistor"), (["V1=3"], "V1 has a waveform")):
            with self.subTest(values):
                output, messages, raw = self.run_deck(text, *values, code=2)
                self.assertTrue(any(reason in message for message in messages), messages)
                self.assertEqual((output, raw), ("", None))
        self.assertEqual(self.run_deck(CIRCUIT + ".op\n", "TSTOP=1m")[1], ["a time of .TRAN is given, but the netlist has no transient analysis"])


class ProbeOption(unittest.TestCase):
    CIRCUIT = """A transistor in a subcircuit
VD d 0 3
VG g 0 1
X1 d g cell
R1 d b 1k
R2 b 0 1k
.subckt cell d g
Ma d m 0 0 n W=10u L=1u
Rg g m 1k
.ends
.model n nmos(vto=0.5 kp=100u)
"""
    NODES, SOURCES = ["v(d)", "v(g)", "v(b)", "v(x1.m)"], ["i(vd)", "i(vg)"]

    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder, self.numbers = Path(folder.name), itertools.count()

    def run_deck(self, text, *signals, code=0):
        """What it prints, its warnings and errors, the names in the raw file, and its rows"""
        folder = self.folder / str(next(self.numbers))
        folder.mkdir()
        (folder / "x.sp").write_text(text + ".end\n", encoding="utf-8")
        result = subprocess.run([BINARY, "--log-level=warning", "--raw-out=x.raw", *(f"--probe={signal}" for signal in signals), "x.sp"], cwd=folder,
                                stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=120, check=False)
        self.assertEqual(result.returncode, code, result.stderr)
        raw = folder / "x.raw"
        plots = re.sub(r"(?m)^Date: .*$", "", raw.read_text(encoding="utf-8")) if raw.exists() else ""
        names = re.findall(r"(?m)^\s*\d+\s+(\S+)\s+[a-z-]+\s*$", plots)
        return result.stdout, re.findall(r"(?:warning|error): (.*)", result.stderr), names, plots.partition("Values:")[2]

    def test_signals_are_those_of_a_probe_line(self):
        sweep = self.CIRCUIT + ".dc VG 1 1.5 0.5\n"
        channel = ["i(x1.ma:d)", "i(x1.ma:g)", "i(x1.ma:s)", "i(x1.ma:b)"]
        for signals, more in ((["i(R1)"], ["i(r1)"]), (["@m.x1.ma[gm]"], ["@x1.ma[gm]"]), (["i(X1.Ma)"], channel), (["id(x1.ma)", "I(R1)"], ["i(r1)", "i(x1.ma:d)"]),
                              (["v(b)"], []), (["alli"], ["i(x1:d)", "i(x1:g)", "i(r1)", "i(r2)"])):
            for saved, kept in (("", self.NODES + self.SOURCES), (".save v(b)\n", ["v(b)"])):
                with self.subTest(signals=signals, saved=saved):
                    given = self.run_deck(sweep + saved, *signals)
                    self.assertEqual(given, self.run_deck(f"{sweep}{saved}.probe {' '.join(signals)}\n"))
                    self.assertEqual(given[1], [])
                    with_all = signals == ["alli"] and saved != ""
                    self.assertCountEqual([name for name in given[2] if name != "VG"], kept + (self.SOURCES if with_all else []) + more)

    def test_the_values(self):
        # In saturation gm = KP W/L (VGS - VTO); half of VD stands at each of two equal resistors
        _, _, names, values = self.run_deck(self.CIRCUIT + ".op\n", "@x1.ma[gm]", "i(R1)")
        numbers = [float(number) for number in values.split()[1:]]
        self.assertEqual(len(numbers), len(names))
        found = dict(zip(names, numbers))
        self.assertAlmostEqual(found["@x1.ma[gm]"], 5e-4, delta=1e-9)
        self.assertAlmostEqual(found["i(r1)"], 1.5e-3, delta=1e-9)

    def test_an_operating_value_changes_nothing_else(self):
        sweep = self.CIRCUIT + ".op\n.tran 1u 5u\n"
        plain, given = self.run_deck(sweep), self.run_deck(sweep, "@x1.ma[gm]")
        self.assertEqual((given[0], given[2][:6]), (plain[0], plain[2][:6]))

    def test_every_run_has_them(self):
        for lines in (".op\n.param r=1\n.step param r list 1 2\n", ".op\n.temp 27 127\n",
                      ".control\nop\nsave v(b)\ntran 1u 2u\nreset\nop\n.endc\n"):
            with self.subTest(lines):
                given = self.run_deck(self.CIRCUIT + lines, "i(R1)", "@x1.ma[gm]")
                self.assertEqual(given, self.run_deck(f"{self.CIRCUIT}{lines}.probe i(R1) @x1.ma[gm]\n"))
                self.assertEqual(given[1], [])

    def test_what_is_no_signal(self):
        sweep = self.CIRCUIT + ".op\n"
        for signal in ("b", "v(b", "v()", "v(b) v(d)", "i(R1)\n.end", "@x1.ma", "@x1.ma[gm]*2", "v(b);", "v({b})", "vdb(b)", "p(R1)"):
            with self.subTest(signal):
                _, messages, names, _ = self.run_deck(sweep, signal, code=2)
                self.assertTrue(messages[0].startswith("Invalid command-line option: --probe takes v(<node>), i(<element>)"), messages)
                self.assertEqual(names, [])
        _, messages, names, _ = self.run_deck(sweep, "i(nix)", "v(nix)", "@m1[gm]", "i(X1.nix)", "@x1.ma[nix]", "i(R1)")
        self.assertEqual(messages, [".PROBE i(nix): no such element or terminal; left out"]
                         + [f".PROBE {signal}: no such node, element or value; left out" for signal in ("v(nix)", "@m1[gm]", "i(X1.nix)", "@x1.ma[nix]")])
        self.assertEqual(names, self.NODES + self.SOURCES + ["i(r1)"])


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", required=True)
    arguments, rest = parser.parse_known_args()
    BINARY = str(Path(arguments.binary).resolve())
    unittest.main(argv=[sys.argv[0], *rest])
