#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""The commands load and wrs2p of a .control block. The raw files are written
here in the forms of ngspice-47 (run 2026-12-27), and by the command write. The
values of the S-parameters are those of a resistor between two ports."""

import argparse
import re
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

BINARY = ""

CIRCUIT = "t\nV1 a 0 1\nR1 a b 1k\nR2 b 0 1k\n"
PORTS = "t\nV1 a 0 ac 1 portnum 1 z0 50\nV2 b 0 portnum 2 z0 {z0}\nR1 a b 100\n"


def raw_plot(name, variables, points, binary=False, title="reference"):
    """points: the values of each point; complex ones make the plot complex"""
    is_complex = any(isinstance(value, complex) for point in points for value in point)
    head = (f"Title: {title}\nDate: Sun Dec 27 12:00:00 2026\nCommand: ngspice-47, Build \nPlotname: {name}\n"
            f"Flags: {'complex' if is_complex else 'real'}\nNo. Variables: {len(variables)}\nNo. Points: {len(points)}\nVariables:\n")
    head += "".join(f"\t{k}\t{signal}\t{quantity}\n" for k, (signal, quantity) in enumerate(variables))
    if binary:
        numbers = [part for point in points for value in point for part in ((value.real, value.imag) if is_complex else (value,))]
        return (head + "Binary:\n").encode() + struct.pack(f"<{len(numbers)}d", *numbers)
    text = "Values:\n"
    for k, point in enumerate(points):
        words = [f"{value.real:.15e},{value.imag:.15e}" if is_complex else f"{value:.15e}" for value in point]
        text += f" {k}\t" + "\n\t".join(words) + "\n\n"
    return (head + text).encode()


TRAN = [("time", "time"), ("v(out)", "voltage"), ("v(in)", "voltage"), ("i(v1)", "current")]
TRAN_POINTS = [[0.0, 0.0, 1.0, 0.5], [1e-3, 2.0, 5.0, 0.25], [2e-3, 4.0, 5.0, 0.0]]
SWEEP = [("v(v-sweep)", "voltage"), ("v(b)", "voltage")]


class ControlLoad(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)

    def run_deck(self, commands, circuit=CIRCUIT):
        (self.folder / "deck.cir").write_text(circuit + ".control\n" + commands + "\n.endc\n.end\n", encoding="utf-8")
        result = subprocess.run([BINARY, "deck.cir", "--log-level", "warning"], cwd=self.folder, capture_output=True, text=True, timeout=60, check=False)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.warnings = re.findall(r"warning: (.*)", result.stderr)
        return result.stdout

    def write(self, name, *plots):
        (self.folder / name).write_bytes(b"".join(plots))

    def test_a_transient_of_a_file(self):
        """Its signals have the names of the file, whatever the circuit has"""
        for binary in (False, True):
            self.write("ref.raw", raw_plot("Transient Analysis", TRAN, TRAN_POINTS, binary))
            text = self.run_deck("load ref.raw\nprint v(out) out v(in,out) v(in,0) 2*v(OUT)\nprint length(time) deriv(v(out))[1] v1[1]\n"
                                 "meas tran m1 when v(out)=3\nmeas tran m2 max v(in)\nprint m1 m2\necho $curplot $curplottitle")
            self.assertEqual(self.warnings, [])
            self.assertIn("load ref.raw: tran1 is Transient Analysis, 3 points\n", text)
            self.assertIn("\n=== Transient Analysis ===\nTime (s)\tv(out)\tv(out)\tv(in,out)\tv(in,0)\t2*v(OUT)\n"
                          "0\t0\t0\t1\t1\t0\n0.001\t2\t2\t3\t5\t4\n0.002\t4\t4\t1\t5\t8\n", text)
            for line in ("length(time) = 3", "deriv(v(out))[1] = 2000", "v1[1] = 0.25", "m1 = 0.0015", "m2 = 5", "tran1 reference"):
                self.assertIn(line + "\n", text)
            # No analysis of the netlist is asked for
            self.assertNotIn("Operating Point", text)

    def test_a_comparison_with_the_circuit(self):
        """The use of it: the difference between a reference and this circuit"""
        self.write("ref.raw", raw_plot("DC transfer characteristic", SWEEP, [[0.0, 0.0], [1.0, 0.6], [2.0, 1.0]]))
        text = self.run_deck("dc V1 0 2 1\nload ref.raw\nsetplot dc1\nlet d = v(b)-dc2.v(b)\nprint d\nlet worst = vecmax(abs(d))\n"
                             "setplot dc2\nmeas dc m when v(b)=0.8\nprint worst m\nwrdata out.txt v(b)\nwrite out.raw")
        self.assertEqual(self.warnings, [])
        self.assertIn("V1\td\n0\t0\n1\t-0.1\n2\t0\n", text)
        self.assertIn("worst = 0.1\nm = 1.5\n", text)
        self.assertEqual([list(map(float, line.split())) for line in (self.folder / "out.txt").read_text().splitlines()],
                         [[0.0, 0.0], [1.0, 0.6], [2.0, 1.0]])
        # A file of it has the names of the first one
        head = (self.folder / "out.raw").read_bytes().split(b"Binary:")[0].decode()
        self.assertIn("Title: reference\n", head)
        self.assertIn("Plotname: DC transfer characteristic\n", head)
        self.assertIn("\t0\tv(v-sweep)\tvoltage\n\t1\tv(b)\tvoltage\n", head)

    def test_several_plots(self):
        """Each has the name of its analysis, and the last is the current one"""
        ac = raw_plot("AC Analysis", [("frequency", "frequency"), ("v(b)", "voltage")], [[1e3 + 0j, 3 + 4j], [2e3 + 0j, 6 + 8j]], True)
        noise = raw_plot("Integrated Noise", [("v(onoise_total)", "voltage")], [[2.0]])
        own = raw_plot("My results", [("x", "length"), ("y", "notype")], [[1.0, 2.0], [3.0, 8.0]])
        self.write("ref.raw", ac, noise, own)
        text = self.run_deck("load ref.raw\ndisplay\nprint deriv(y)[1]\nsetplot noise1\nprint onoise_total\nsetplot ac1\nprint vm(b) vdb(b)[1]\n"
                             "meas ac m max vm(b)\nprint m")
        self.assertEqual(self.warnings, [])
        for line in ("ac1 is AC Analysis, 2 points", "noise1 is Integrated Noise, 1 point", "unknown1 is My results, 2 points",
                     "    x                   : length, real, 2 long [default scale]", "    y                   : notype, real, 2 long",
                     "deriv(y)[1] = 3", "onoise_total = 2", "Frequency (Hz)\tvm(b)", "1000\t5", "2000\t10", "vdb(b)[1] = 20", "m = 10"):
            self.assertIn(line + "\n", text)

    def test_the_names_of_the_plots(self):
        """By a word in the kind, the first of several, as ngspice-47 names them (run 2026-12-27)"""
        kinds = {"Operating Point": "op", "DC Operating Point": "op", "DC Sweep": "dc", "DC transfer characteristic": "dc", "Transfer Function": "tf",
                 "My transient": "tran", "Function and Transient": "tran", "AC and DC": "dc", "AC Noise": "ac", "Integrated Noise": "noise",
                 "Pole-Zero Analysis": "pz", "Harmonic Balance": "harm", "Corners": "unknown"}
        self.write("ref.raw", *(raw_plot(kind, TRAN, TRAN_POINTS, title=f"plot {k}") for k, kind in enumerate(kinds)))
        named = re.findall(r"([a-z]+)\d+\tplot (\d+) ", self.run_deck("load ref.raw\nsetplot"))
        self.assertEqual({list(kinds)[int(k)]: word for word, k in named}, kinds)
        self.assertEqual(self.warnings, [])

    def test_the_spectrum_of_a_file(self):
        """fft takes even times of a file, and linearize a transient of the netlist"""
        self.write("ref.raw", raw_plot("Transient Analysis", TRAN[:2], [[k * 1e-3, 3.0] for k in range(4)]))
        text = self.run_deck("set specwindow=none\nload ref.raw\nlinearize\nfft v(out)\nprint vm(out)")
        self.assertEqual(len(self.warnings), 1)
        self.assertIn("linearize: tran1 is of a file, and linearize takes a transient of the netlist", self.warnings[0])
        self.assertIn("Frequency (Hz)\tvm(out)\n0\t3\n250\t0\n500\t0\n", text)

    def test_the_file_of_this_run(self):
        """The program writes it behind all commands: one of that name from before is not meant"""
        self.write("ref.raw", raw_plot("DC transfer characteristic", SWEEP, [[0.0, 0.0], [1.0, 0.6]]))
        self.run_deck("dc V1 0 2 1\nwrite ref.raw\nload ./ref.raw")
        self.assertEqual(self.warnings, ["load ./ref.raw: this run writes the file, behind all commands: its signals are those of dc1, "
                                         "as in setplot dc1; left out"])
        self.run_deck("load ref.raw\nprint v(b)[2]\nwrite ref.raw")  # the other way round it is no question
        self.assertEqual(self.warnings, [])

    def test_what_is_no_raw_file(self):
        good = raw_plot("Transient Analysis", TRAN, TRAN_POINTS)
        for name, data, reason in (
                ("a", b"", "it has no values"),
                ("b", b"hello\n", "it is no raw file of SPICE3"),
                ("c", raw_plot("Transient Analysis", TRAN, TRAN_POINTS, True)[:-1], "it ends within its values"),
                ("d", good.replace(b"Points: 3", b"Points: 99999999999999999"), "it ends within its values"),
                ("e", good.replace(b"Points: 3", b"Points: -3"), '"-3" is no number'),
                ("f", good.replace(b"Variables: 4", b"Variables: 5"), '"Values:" is no variable'),
                ("g", good.replace(b"Flags: real", b"Flags: real fastaccess"), "its flag fastaccess is not supported"),
                ("h", good.replace(b"5.000000000000000e+00", b"5.0e+zz"), '"5.0e+zz" is no number')):
            with self.subTest(reason=reason):
                self.write(name + ".raw", data)
                text = self.run_deck(f"load {name}.raw")
                self.assertEqual(self.warnings, [f"load {name}.raw: {reason}; left out"])
                self.assertIn("Operating Point", text)  # as without a command
        self.run_deck("load nosuch.raw\nload .\nload")
        self.assertEqual(self.warnings, ["load nosuch.raw: there is no such file; left out", "load .: it is no regular file; left out",
                                         "load takes raw files, as in load ref.raw"])
        # Lines that end as on Windows, and a number that a double does not reach
        self.write("w.raw", good.replace(b"\n", b"\r\n").replace(b"2.500000000000000e-01", b"1e-400"))
        self.assertIn("i(v1)[1] = 0\n", self.run_deck("load w.raw\nprint i(v1)[1]"))
        self.assertEqual(self.warnings, [])

    def test_touchstone(self):
        """100 ohms between ports of 50 ohms: S11 = 100/200 and S21 = 100/200"""
        self.run_deck("sp lin 2 1Meg 2Meg\nwrs2p out.s2p\nwrs2p\nalter R1=50\nsp lin 1 1Meg 1Meg\nwrs2p other.s2p", PORTS.format(z0=50))
        self.assertEqual(self.warnings, [])
        text = (self.folder / "out.s2p").read_text()
        self.assertEqual((self.folder / "s_param.s2p").read_text(), text)
        self.assertEqual(text.splitlines()[0], "# Hz S RI R 50")
        rows = [list(map(float, line.split())) for line in text.splitlines() if line[0] not in "#!"]
        self.assertEqual([row[0] for row in rows], [1e6, 2e6])
        for row in rows:
            for value, exact in zip(row[1:], [0.5, 0.0] * 4):
                self.assertAlmostEqual(value, exact, delta=1e-9)
        [row] = [line.split() for line in (self.folder / "other.s2p").read_text().splitlines() if line[0] not in "#!"]
        for value, exact in zip(map(float, row[1:]), [1 / 3, 0.0, 2 / 3, 0.0, 2 / 3, 0.0, 1 / 3, 0.0]):
            self.assertAlmostEqual(value, exact, delta=1e-6)

    def test_no_touchstone(self):
        self.run_deck("wrs2p a.s2p\nsp lin 1 1Meg 1Meg\nop\nwrs2p b.s2p", PORTS.format(z0=50))
        self.assertEqual(self.warnings, ["wrs2p a.s2p: it takes the results of sp, and there is no analysis before it; not written",
                                         "wrs2p b.s2p: it takes the results of sp, and the current plot is op1; not written"])
        self.run_deck("sp lin 1 1Meg 1Meg\nwrs2p c.s3p", PORTS.format(z0=50) + "V3 c 0 portnum 3 z0 50\nR3 c 0 1k\n")
        self.assertEqual(self.warnings, ["wrs2p c.s3p: it takes two ports, and the netlist has 3: --touchstone writes a file of any number; not written"])
        self.run_deck("sp lin 1 1Meg 1Meg\nwrs2p ../d.s2p", PORTS.format(z0=50))
        self.assertEqual(self.warnings, ["wrs2p ../d.s2p is not written: it leaves the folder where the program was started"])
        self.assertEqual([name for name in ("a.s2p", "b.s2p", "c.s3p") if (self.folder / name).exists()], [])

    def test_an_unknown_command_has_one_warning(self):
        self.run_deck("op\nfoo bar\nprint v(b)")
        self.assertEqual(self.warnings, ["Unknown .CONTROL command: FOO"])


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", required=True)
    options, rest = parser.parse_known_args()
    BINARY = str(Path(options.binary).resolve())
    unittest.main(argv=[sys.argv[0], *rest])
