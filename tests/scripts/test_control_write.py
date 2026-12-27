#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""The raw files of the command write of a .control block. The values are those
of voltage dividers and of one RC element, computed here; the names, the
quantities and the plots are those of ngspice-47 (run 2026-12-27)."""

import argparse
import math
import re
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

BINARY = ""

DIVIDER = "My divider\nV1 A 0 dc 1 ac 1\nR1 A b 1k\nR2 b 0 3k\n"


def plots_of(path):
    """The plots of a raw file: (name, flags, [(signal, quantity)], [values of each point], title)"""
    data, plots = path.read_bytes(), []
    while data:
        head, mark, data = re.split(rb"^(Binary|Values):\n", data, maxsplit=1, flags=re.MULTILINE)
        field = dict(re.findall(r"^([A-Z][\w. ]*): *(.*)$", head.decode(), re.MULTILINE))
        lines = head.decode().split("Variables:\n")[-1].splitlines()
        signals = [tuple(line.split("\t")[2:]) for line in lines]
        count, points = len(signals), int(field["No. Points"])
        assert count == int(field["No. Variables"])
        is_complex = field["Flags"] == "complex"
        if mark == b"Binary":
            numbers = count * points * (2 if is_complex else 1)
            values, data = list(struct.unpack(f"<{numbers}d", data[:8 * numbers])), data[8 * numbers:]
            if is_complex:
                values = [complex(*values[k:k + 2]) for k in range(0, numbers, 2)]
        else:
            text, *rest = data.split(b"Title:", 1)
            data = b"Title:" + rest[0] if rest else b""
            words = [line.split("\t")[-1] for line in text.decode().splitlines() if line]
            values = [complex(*map(float, w.split(","))) if is_complex else float(w) for w in words]
        assert len(values) == count * points
        plots.append((field["Plotname"], field["Flags"], signals,
                      [values[k * count:(k + 1) * count] for k in range(points)], field["Title"]))
    return plots


class ControlWrite(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)

    def run_deck(self, circuit, commands, *options):
        (self.folder / "deck.cir").write_text(circuit + ".control\n" + commands + "\n.endc\n.end\n", encoding="utf-8")
        result = subprocess.run([BINARY, "deck.cir", "--log-level", "warning", *options], cwd=self.folder,
                                capture_output=True, text=True, timeout=60, check=False)
        self.assertEqual(result.returncode, 0, result.stderr)
        return re.findall(r"warning: (.*)", result.stderr)

    def plots(self, name):
        return plots_of(self.folder / name)

    def assert_values(self, points, expected):
        self.assertEqual([len(point) for point in points], [len(point) for point in expected])
        for point, exact in zip(points, expected):
            for value, number in zip(point, exact):
                self.assertAlmostEqual(value, number, delta=1e-8)

    def test_all_signals_of_each_analysis(self):
        self.assertEqual(self.run_deck(DIVIDER, "op\nwrite op.raw\ndc V1 0 4 2\nwrite dc.raw\nac lin 2 1k 2k\nwrite ac.raw\n"
                                       "tran 1u 2u\nwrite tran.raw"), [])
        nodes = [("v(a)", "voltage"), ("v(b)", "voltage"), ("i(v1)", "current")]
        point = [1.0, 0.75, -0.25e-3]
        for name, plot, flags, scale, values in [
                ("op", "Operating Point", "real", [], [point]),
                ("dc", "DC transfer characteristic", "real", [("v(v-sweep)", "voltage")],
                 [[v] + [v * x for x in point] for v in (0.0, 2.0, 4.0)]),
                ("ac", "AC Analysis", "complex", [("frequency", "frequency")], [[f] + point for f in (1e3, 2e3)]),
                ("tran", "Transient Analysis", "real", [("time", "time")], [[t] + point for t in (0.0, 1e-6, 2e-6)])]:
            with self.subTest(name):
                (found,) = self.plots(name + ".raw")
                self.assertEqual((*found[:3], found[4]), (plot, flags, scale + nodes, "My divider"))
                self.assert_values(found[3], values)

    def test_the_text_has_the_values_of_the_binary_file(self):
        circuit = "rc\nV1 a 0 PULSE(0 1 0 1u) ac 1\nR1 a b 1k\nC1 b 0 1n\n"
        self.assertEqual(self.run_deck(circuit, "tran 0.1u 5u\nwrite t.raw\nset filetype=ascii\nwrite t.txt\nac dec 3 1k 1meg\n"
                                       "write a.txt v(b) vdb(b)\nset filetype=binary\nwrite a.raw v(b) vdb(b)"), [])
        for name in "ta":
            (binary,), (text,) = self.plots(name + ".raw"), self.plots(name + ".txt")
            self.assertEqual((*binary[:3], len(binary[3])), (*text[:3], len(text[3])))
            for point, written in zip(binary[3], text[3]):
                for value, number in zip(point, written):
                    self.assertAlmostEqual(value, number, delta=1e-15 * abs(value))
        self.assertIn(b"\nValues:\n 0\t1.000000000000000e+03,0.000000000000000e+00\n\t", (self.folder / "a.txt").read_bytes())
        for frequency, v, decibel in binary[3]:
            exact = 1.0 / (1.0 + 2j * 3.141592653589793 * frequency * 1e-6)
            self.assertAlmostEqual(v, exact, delta=1e-9)
            self.assertAlmostEqual(10 ** (decibel.real / 20.0), abs(exact), delta=1e-9)

    def test_named_signals_expressions_and_variables(self):
        self.assertEqual(self.run_deck(DIVIDER, "dc V1 0 2 1\nlet P = v(a)*v(b)\nwrite e.raw V(B) v(A) - v(b) P i(V1) v(a, b)\n"
                                       "write r.raw v(b)[1,2] v(a)[1,2]\ntran 1u 2u\nwrite s.raw time v(b)\n"
                                       "ac lin 1 1k 1k\nwrite p.raw vp(b) vdb(b) vm(b) im(v1) mag(v(b))"), [])
        (e,), (r,), (s,), (p,) = (self.plots(name + ".raw") for name in "ersp")
        self.assertEqual(e[2], [("v(v-sweep)", "voltage"), ("v(b)", "voltage"), ("v(a)-v(b)", "notype"), ("p", "notype"),
                                ("i(v1)", "current"), ("v(a,b)", "voltage")])
        self.assert_values(e[3], [[v, 0.75 * v, 0.25 * v, 0.75 * v * v, -0.25e-3 * v, 0.25 * v] for v in (0.0, 1.0, 2.0)])
        # Points of a waveform have their own scale; ngspice-47 fills the others with zeros
        self.assertEqual(r[2], [("v(v-sweep)", "voltage"), ("v(b)[1,2]", "voltage"), ("v(a)[1,2]", "voltage")])
        self.assert_values(r[3], [[1.0, 0.75, 1.0], [2.0, 1.5, 2.0]])
        self.assertEqual(s[2], [("time", "time"), ("v(b)", "voltage")])
        self.assertEqual([quantity for _, quantity in p[2]], ["frequency", "phase", "decibel", "voltage", "current", "voltage"])

    def test_the_scale_of_a_sweep(self):
        circuit = "d\n.param g=1\nI1 0 a 1m\nR1 a 0 {g*1k}\n"
        commands = [("I1 0 1m 1m", ("i(i-sweep)", "current")), ("R1 1k 2k 1k", ("res-sweep", "res-sweep")),
                    ("temp 0 10 10", ("temp-sweep", "temp-sweep")), ("param g 1 2 1", ("g", "notype"))]
        self.assertEqual(self.run_deck(circuit, "\n".join(f"dc {sweep}\nwrite {k}.raw v(a)" for k, (sweep, _) in enumerate(commands))), [])
        for k, (sweep, scale) in enumerate(commands):
            self.assertEqual(self.plots(f"{k}.raw")[0][2][0], scale, sweep)

    def test_noise_has_two_plots(self):
        circuit = "n\nI1 0 a ac 1\nR1 a 0 1k\n"
        self.assertEqual(self.run_deck(circuit, "noise v(a) I1 lin 2 1k 2k\nwrite total.raw\nsetplot noise1\nwrite density.raw"), [])
        (total,), (density,) = self.plots("total.raw"), self.plots("density.raw")
        root = (4.0 * 1.380649e-23 * 300.15 * 1e3) ** 0.5
        self.assertEqual(total[:3], ("Integrated Noise", "real", [("v(onoise_total)", "voltage"), ("i(inoise_total)", "current")]))
        self.assertAlmostEqual(total[3][0][0] / (root * 1e3 ** 0.5), 1.0, delta=1e-5)
        self.assertEqual(density[:3], ("Noise Spectral Density Curves", "real",
                                       [("frequency", "frequency"), ("onoise_spectrum", "voltage-density"),
                                        ("inoise_spectrum", "current-density")]))
        for frequency, out, into in density[3]:
            self.assertIn(frequency, (1e3, 2e3))
            self.assertAlmostEqual(out / root, 1.0, delta=1e-5)
            self.assertAlmostEqual(into / (root / 1e3), 1.0, delta=1e-5)

    def test_results_with_names_of_their_own(self):
        # The plots, names and quantities of ngspice-47 (run 2026-12-27), but the quantities
        # of tf, pz and sens, which are all voltages there
        ports = "p\nV1 a 0 ac 1 portnum 1 z0 50\nV2 b 0 portnum 2 z0 50\nR1 a b 100\n"
        self.assertEqual(self.run_deck(ports, "tf v(b) V1\nwrite tf.raw\npz a 0 b 0 vol pz\nsp lin 2 1k 2k\nwrite sp.raw S_2_1 Y_1_1\n"
                                       "let gain = db(S_2_1)\nwrdata sp.txt S_2_1 gain\nprint S_2_1 gain > sp.out"), [])
        (tf,), (sp,) = self.plots("tf.raw"), self.plots("sp.raw")
        self.assertEqual(tf[:3], ("Transfer Function", "real", [("transfer_function", "notype"), ("output_impedance_at_v(b)", "impedance"),
                                                                ("v1#input_impedance", "impedance")]))
        self.assert_values(tf[3], [[0.25, 37.5, 200.0]])  # the ports have their 50 ohms in series
        self.assertEqual(sp[:3], ("SP Analysis", "complex", [("frequency", "frequency"), ("s_2_1", "s-param"), ("y_1_1", "admittance")]))
        self.assert_values(sp[3], [[1e3, 0.5, 0.01], [2e3, 0.5, 0.01]])
        for row, frequency in zip((self.folder / "sp.txt").read_text().splitlines(), (1e3, 2e3), strict=True):
            for value, exact in zip(map(float, row.split()), (frequency, 0.5, 0.0, frequency, -20.0 * math.log10(2.0)), strict=True):
                self.assertAlmostEqual(value, exact, delta=1e-7 * max(abs(exact), 1.0))
        self.assertEqual((self.folder / "sp.out").read_text().split("\n")[1:4],
                         ["=== SP Analysis ===", "Frequency (Hz)\tS_2_1_real\tS_2_1_imag\tgain", "1000\t0.5\t0\t-6.0206"])

    def test_sensitivities_and_poles(self):
        circuit = "s\nV1 a 0 1 ac 1\nR1 a b 1k\nR2 b 0 1k\nC1 b 0 1n\n"
        self.assertEqual(self.run_deck(circuit, "sens v(b)\nwrite dc.raw\nsens v(b) ac lin 1 1k 1k\nwrite ac.raw v1_acmag r1\n"
                                       "pz a 0 b 0 vol pz\nwrite pz.raw\nwrdata pz.txt pole(1)"), [])
        (dc,), (ac,), (pz,) = (self.plots(name + ".raw") for name in ("dc", "ac", "pz"))
        self.assertEqual((dc[0], dc[1], [name for name, _ in dc[2]]), ("Sensitivity Analysis", "real", ["v1", "r1", "r2", "c1"]))
        for value, exact in zip(dc[3][0], (0.5, -0.25e-3, 0.25e-3, 0.0), strict=True):
            self.assertAlmostEqual(value, exact, delta=1e-9)
        self.assertEqual((ac[1], [name for name, _ in ac[2]]), ("complex", ["frequency", "v1_acmag", "r1"]))
        exact = 1.0 / (2.0 + 2e-6j * math.pi * 1e3 * 1e3 * 1e-9 * 1e6)
        self.assertAlmostEqual(abs(ac[3][0][1] - exact), 0.0, delta=1e-9)
        self.assertEqual(pz[:3], ("Pole-Zero Analysis", "complex", [("pole(1)", "notype")]))
        self.assertAlmostEqual(pz[3][0][0] / -2e6, 1.0, delta=1e-9)
        self.assertAlmostEqual(float((self.folder / "pz.txt").read_text().split()[1]) / -2e6, 1.0, delta=1e-7)

    def test_the_parts_of_a_noise(self):
        circuit = "n\nV1 a 0 ac 1\nR1 a b 1k\nR2 b 0 1k\n"
        self.assertEqual(self.run_deck(circuit, "noise v(b) V1 lin 2 1k 2k 1\nwrite all.raw\nwrite two.raw onoise_r1 onoise_total\n"
                                       "wrdata one.txt onoise_r1 db(onoise_r1)\nwrdata no.txt onoise_r1 onoise_total"),
                         ["wrdata no.txt is not written: onoise_r1 is of noise1 and onoise_total of noise2: write them in files of their own"])
        self.assertEqual([name for name, _ in self.plots("all.raw")[0][2]],
                         [f"v({name}{part})" for part in
                          ("", "_r1", "_r1_thermal", "_r2", "_r2_thermal") for name in ("onoise_total", "inoise_total")])
        densities, totals = self.plots("two.raw")
        self.assertEqual((densities[2][1], totals[2]), (("onoise_r1", "voltage-density"), [("v(onoise_total)", "voltage")]))
        root = (4.0 * 1.380649e-23 * 300.15 * 250.0) ** 0.5
        for frequency, part in densities[3]:
            self.assertAlmostEqual(part / root, 1.0, delta=1e-6, msg=frequency)
        for row in (self.folder / "one.txt").read_text().splitlines():
            self.assertAlmostEqual(float(row.split()[3]), 20.0 * math.log10(root), delta=1e-5)
        self.assertFalse((self.folder / "no.txt").exists())

    def test_the_products_of_a_distortion(self):
        # i = 1m v + 1m v^2 at 0.01 V: 1e-4 V at f1+f2 and f1-f2, and half of it at 2f1
        circuit = "d\nV1 a 0 0 distof1 0.01 distof2 0.01\nB1 0 b I=1m*v(a)+1m*v(a)^2\nR1 b 0 1k\n"
        self.assertEqual(self.run_deck(circuit, "disto lin 1 1k 1k\nwrite one.raw v(b)\nsetplot disto1\nwrite one.raw v(b)\n"
                                       "disto lin 1 1k 1k 0.9\nwrite two.raw disto3.v(b) disto4.v(b) disto5.v(b)\nwrdata d.txt v(b)"), [])
        (one,), two = self.plots("one.raw"), self.plots("two.raw")
        self.assertEqual(one[:3], ("DISTORTION - 2nd harmonic", "complex", [("frequency", "frequency"), ("v(b)", "voltage")]))
        self.assertAlmostEqual(abs(one[3][0][1]), 0.5e-4, delta=1e-12)
        self.assertEqual([plot[0] for plot in two], ["DISTORTION - IM: f1+f2", "DISTORTION - IM: f1-f2", "DISTORTION - IM: 2f1-f2"])
        for plot, exact in zip(two, (1e-4, 1e-4, 0.0), strict=True):
            self.assertAlmostEqual(abs(plot[3][0][1]), exact, delta=1e-12, msg=plot[0])
        self.assertAlmostEqual(float((self.folder / "d.txt").read_text().split()[1]), 0.0, delta=1e-12)

    def test_the_scale_of_setscale(self):
        """Its signal is the first one, and that of the analysis is among all"""
        self.assertEqual(self.run_deck(DIVIDER, "dc V1 0 4 2\nsetscale v(b)\nsettype power v(A)\nwrite dc.raw v(A) v(A)*2\nwrdata dc.txt v(A)\n"
                                       "tran 1u 2u uic\nlet ms=time*1e3\nsetscale ms\nwrite tran.raw\n"
                                       "ac lin 2 1k 2k\nlet k=frequency/1k\nsettype frequency k\nsetscale k\nwrite ac.raw v(b)\n"
                                       "setplot new\nlet a=vector(3)+1\nlet y=a^2\nlet z=a^3\nsetscale a\nwrite own.raw y z"), [])
        [(_, _, signals, values, _)] = self.plots("dc.raw")
        self.assertEqual(signals, [("v(b)", "voltage"), ("v(a)", "power"), ("v(a)*2", "notype")])
        self.assert_values(values, [[0.0, 0.0, 0.0], [1.5, 2.0, 4.0], [3.0, 4.0, 8.0]])
        self.assertEqual([list(map(float, line.split())) for line in (self.folder / "dc.txt").read_text().splitlines()],
                         [[0.0, 0.0], [1.5, 2.0], [3.0, 4.0]])
        [(_, _, signals, values, _)] = self.plots("tran.raw")
        self.assertEqual(signals, [("ms", "notype"), ("time", "time"), ("v(a)", "voltage"), ("v(b)", "voltage"), ("i(v1)", "current")])
        for ms, time, *_ in values:
            self.assertAlmostEqual(ms, 1e3 * time, delta=1e-15)
        [(_, flags, signals, values, _)] = self.plots("ac.raw")
        self.assertEqual((flags, signals), ("complex", [("k", "frequency"), ("v(b)", "voltage")]))
        self.assert_values(values, [[1.0, 0.75], [2.0, 0.75]])
        [(_, _, signals, values, _)] = self.plots("own.raw")
        self.assertEqual(signals, [("a", "notype"), ("y", "notype"), ("z", "notype")])
        self.assert_values(values, [[1.0, 1.0, 1.0], [2.0, 4.0, 8.0], [3.0, 9.0, 27.0]])

    def test_signals_of_several_plots(self):
        self.assertEqual(self.run_deck(DIVIDER, "tran 1u 2u\nlet p = 2*v(b)\nac lin 2 1k 2k\nwrite two.raw v(b) tran1.v(b) tran1.p\n"
                                       "write other.raw tran1.all"), [])
        first, second = self.plots("two.raw")  # in the order of the analyses
        self.assertEqual((first[0], first[2]), ("Transient Analysis", [("time", "time"), ("v(b)", "voltage"), ("p", "notype")]))
        self.assert_values(first[3], [[t, 0.75, 1.5] for t in (0.0, 1e-6, 2e-6)])
        self.assertEqual((second[0], second[2]), ("AC Analysis", [("frequency", "frequency"), ("v(b)", "voltage")]))
        self.assertEqual([len(plot[2]) for plot in self.plots("other.raw")], [4])

    def test_a_file_has_what_the_commands_wrote_last(self):
        # The analyses write in their order, whatever that of the commands
        write = ("ac lin 1 1k 1k\ntran 1u 2u\n{0} new v(a)\nset appendwrite\n{0} new v(b)\nsetplot ac1\n{0} new v(b)\n"
                 "unset appendwrite\n{0} old v(a)\nsetplot tran1\n{0} old v(b)\n{0} same v(b)\n{0} ./same v(a)\nset appendwrite\n{0} log v(b)")
        for command in ("write", "wrdata"):
            (self.folder / "new").write_text("from before\n", encoding="utf-8")
            (self.folder / "log").write_text("", encoding="utf-8")
            for runs in (1, 2):
                with self.subTest(command, runs=runs):
                    self.assertEqual(self.run_deck(DIVIDER, write.format(command)), [])
                    if command == "write":
                        self.assertEqual([(plot[0][:2], plot[2][1][0]) for plot in self.plots("new")],
                                         [("AC", "v(b)"), ("Tr", "v(a)"), ("Tr", "v(b)")])
                        self.assertEqual([(plot[0][:2], plot[2][1][0]) for plot in self.plots("old")], [("Tr", "v(b)")])
                        self.assertEqual([plot[2][1][0] for plot in self.plots("same")], ["v(a)"])
                        self.assertEqual(len(self.plots("log")), runs)
                    else:
                        lines = {name: (self.folder / name).read_text(encoding="utf-8").splitlines() for name in ("new", "old", "same", "log")}
                        self.assertEqual({name: len(text) for name, text in lines.items()}, {"new": 7, "old": 3, "same": 3, "log": 3 * runs})
                        self.assertEqual({float(line.split()[1]) for line in lines["same"]}, {1.0})

    def test_a_command_that_fails_leaves_the_file(self):
        for command in ("write", "wrdata"):
            with self.subTest(command):
                self.assertEqual(self.run_deck(DIVIDER, f"op\n{command} kept v(b)\n{command} kept v(zz)"),
                                 [f"{command} kept is not written: v(zz): no such node, element or value"])
                self.assertIn(b"v(b)" if command == "write" else b"7.5", (self.folder / "kept").read_bytes())

    def test_what_is_not_written(self):
        messages = self.run_deck(DIVIDER, "write early.raw\ndc V1 0 2 1\nlet x = 5\nwrite a.raw v(b) v(zz)\nwrite b.raw v(b) x\n"
                                 "write c.raw v(b) v(b)[0,1]\nwrite ../d.raw\nwrite deck.cir\nwrite out.raw\nset filetype=text\ntf v(b) V1\nwrite e.raw",
                                 "--raw-out", "out.raw")
        self.assertEqual(sorted(messages), sorted([
            "write early.raw: there is no analysis to write from; not written",
            "write a.raw is not written: v(zz): no such node, element or value",
            "write b.raw is not written: x: it is one number, which print writes",
            "write c.raw is not written: v(b) and v(b)[0,1] do not have the same points, as the signals of one plot of a raw file have",
            "write ../d.raw is not written: it leaves the folder where the program was started",
            "write deck.cir is not written: it is the netlist",
            "write out.raw is not written: it is the file of --raw-out",
            "set filetype=text: the type of a raw file is ascii or binary"]))
        self.assertEqual(sorted(path.name for path in self.folder.iterdir()), ["deck.cir", "e.raw", "out.raw"])

    def test_names_of_the_files(self):
        self.assertEqual(self.run_deck(DIVIDER + ".temp 0 50\n.save v(b)\n", "foreach r 1k 3k\nalter R2 = $r\nop\nwrite r{$r}.raw\nend\nwrite"), [])
        self.assertEqual(sorted(path.name for path in self.folder.glob("*.raw")),
                         sorted(f"{name}_{t}C.raw" for name in ("r1k", "r3k", "rawspice") for t in (0, 50)))
        for name, value in (("r1k_0C", 0.5), ("r3k_50C", 0.75), ("rawspice_50C", 0.75)):
            self.assertEqual(self.plots(name + ".raw")[0][2], [("v(b)", "voltage")])
            self.assert_values(self.plots(name + ".raw")[0][3], [[value]])

    def test_the_current_of_an_element(self):
        # As print and wrdata do, write puts the probe of a current into the circuit
        self.assertEqual(self.run_deck(DIVIDER, "op\nwrite i.raw i(R2) @r1[i]"), [])
        (plot,) = self.plots("i.raw")
        self.assert_values(plot[3], [[0.25e-3, 0.25e-3]])
        self.assertEqual({quantity for _, quantity in plot[2]}, {"current"})


if __name__ == "__main__":
    arguments = argparse.ArgumentParser()
    arguments.add_argument("--binary", required=True)
    known, rest = arguments.parse_known_args()
    BINARY = str(Path(known.binary).resolve())
    unittest.main(argv=[sys.argv[0], *rest])
