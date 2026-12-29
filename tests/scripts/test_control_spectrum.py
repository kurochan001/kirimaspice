#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""The commands linearize, fft, fourier and save of a .control block. The values
are those of sines, of a divider and of one RC element, computed here; the plots, the
points and the scaling are those of ngspice-47 (run 2026-12-27)."""

import argparse
import cmath
import math
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
from test_control_write import plots_of  # noqa: E402

BINARY = ""

# v(b) is half of v(a)
SINE = "s\nV1 a 0 SIN(0.5 1 1k)\nR1 a b 1k\nR2 b 0 1k\n"
# Its edges stand between the steps
PULSE = "p\nV1 a 0 PULSE(0 1 0.13m 1u 1u 0.3m 1m)\nR1 a b 1k\nR2 b 0 1k\n"


class ControlSpectrum(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)

    def run_deck(self, circuit, commands, *options):
        """The standard output, and the warnings and errors"""
        (self.folder / "deck.cir").write_text(circuit + ".control\n" + commands + "\n.endc\n.end\n", encoding="utf-8")
        result = subprocess.run([BINARY, "deck.cir", "--log-level", "warning", *options], cwd=self.folder,
                                capture_output=True, text=True, timeout=60, check=False)
        self.assertEqual(result.returncode, 0, result.stderr)
        return result.stdout, re.findall(r"(?:warning|error): (.*)", result.stderr)

    def rows(self, name):
        return [[float(word) for word in line.split()] for line in (self.folder / name).read_text().splitlines()]

    def plots(self, name):
        return plots_of(self.folder / name)

    def value(self, output, name):
        return float(re.search(rf"^{re.escape(name)} = (\S+)$", output, re.MULTILINE).group(1))

    def test_a_sine_keeps_its_amplitude_and_its_phase(self):
        # 40 points of one period each are 4 whole periods: every line but these is 0
        commands = "tran 25u 3.975m\nset specwindow=none\nfft v(a) v(b)-0.25\nset numdgt=12\nset wr_singlescale\nwrdata f.txt v(a) v(b)-0.25"
        self.assertEqual(self.run_deck(SINE, commands)[1], [])
        rows = self.rows("f.txt")
        self.assertEqual(len(rows), 81)
        for k, row in enumerate(rows):
            self.assertAlmostEqual(row[0], 250.0 * k, delta=1e-6)
            sine = -1j if k == 4 else 0.0  # sin x = cos(x - 90 degrees)
            for value, exact in ((complex(*row[1:3]), sine + (0.5 if k == 0 else 0.0)), (complex(*row[3:5]), 0.5 * sine)):
                self.assertAlmostEqual(abs(value - exact), 0.0, delta=2e-9, msg=str(row))

    def test_the_power_density(self):
        # 40 points of 25 us: lines at 250 Hz, and the squares of 0.5 V and 1 V sin have the means 0.25 and 0.5 V^2
        commands = "tran 25u 3.975m\nset specwindow=none\npsd 1 v(a) v(b)*2\nsetplot\nset numdgt=12\nset wr_singlescale\nwrdata p.txt v(a) v(b)*2"
        output, messages = self.run_deck(SINE, commands)
        self.assertEqual(messages, [])
        self.assertIn("sp1\ts (PSD)", output)
        self.assertIn("psd v(a): total power up to 20000 Hz = 0.75 V^2, its root 0.866025 V\n", output)
        self.assertIn("psd v(b)*2: total power up to 20000 Hz = 0.75, its root 0.866025\n", output)
        rows = self.rows("p.txt")
        self.assertEqual(len(rows), 81)
        for k, row in enumerate(rows):
            exact = {0: 0.25 / 250.0, 4: 0.5 / 250.0}.get(k, 0.0)
            for value, expected in zip(row, (250.0 * k, exact, exact), strict=True):
                self.assertAlmostEqual(value, expected, delta=2e-9 * max(1.0, expected))

    def test_the_mean_of_a_power_density(self):
        # A line of 1 mV^2/Hz at 0 Hz, and 2 mV^2/Hz at the line 4: the means of 5 and of 4 lines around each
        for count, expected in ((5, [1 / 3, 1 / 4, 3 / 5, 2 / 5, 2 / 5, 2 / 5, 2 / 5, 0]), (4, [1 / 2, 1 / 3, 1 / 4, 2 / 4, 2 / 4, 2 / 4, 2 / 4, 0])):
            commands = f"tran 25u 3.975m\nset specwindow=none\npsd {count} v(a)\nset numdgt=12\nwrdata m.txt v(a)"
            self.assertEqual(self.run_deck(SINE, commands)[1], [])
            for row, mean in zip(self.rows("m.txt"), expected):
                self.assertAlmostEqual(row[1], 1e-3 * mean, delta=1e-10, msg=f"{count}: {row}")

    def test_a_spectrum_at_given_frequencies(self):
        # Four whole periods from the first point to the last. The mean stands at 0 Hz alone, also
        # with a window: hanning gives half of the sine to its neighbours
        for window, near in (("none", 0.0), ("hanning", 0.5), ("hamming", 0.46 / 0.54 / 2.0)):
            commands = (f"tran 25u 4m\nset specwindow={window}\nspec 0 1500 250 v(a)\nset numdgt=12\nwrdata s.txt v(a)\n"
                        "setplot tran1\nspec 300 1200 300 v(a)-0.5\nprint frequency[0] length(frequency)")
            output, messages = self.run_deck(SINE, commands)
            self.assertEqual(messages, [])
            rows = self.rows("s.txt")
            self.assertEqual([row[0] for row in rows], [250.0 * k for k in range(7)])
            for row, exact in zip(rows, (0.5, 0.0, 0.0, 1j * near, -1j, 1j * near, 0.0), strict=True):
                self.assertAlmostEqual(abs(complex(*row[1:]) - exact), 0.0, delta=1e-9, msg=f"{window} {row}")
            self.assertEqual((self.value(output, "frequency[0]"), self.value(output, "length(frequency)")), (300.0, 4.0))

    def test_what_psd_and_spec_refuse(self):
        sine = "tran 25u 4m\n"
        for commands, message in (
                (sine + "psd v(a)", "psd v(a): psd takes the number of frequencies to average over and signals, as in psd 5 v(b); left out"),
                (sine + "spec 0 1k v(a)", "spec 0 1k v(a): spec takes the first and the last frequency, their step and signals, "
                                          "as in spec 0 10k 100 v(b); left out"),
                (sine + "spec 0 1k 100 v(a)", "spec 0 1k 100 v(a): the time of 0.004 s tells frequencies apart that are 250 Hz apart or more, "
                                              "and not 100 Hz; left out"),
                (sine + "spec 0 30k 1k v(a)", "spec 0 30k 1k v(a): 30000 Hz is above 20000 Hz, half the rate of the points; left out"),
                (sine + "spec 2k 1k 500 v(a)", "spec 2k 1k 500 v(a): no frequencies rise from 2000 to 1000 Hz; left out"),
                ("op\npsd 1 v(a)", "psd 1 v(a): it takes the results of a transient, and the current plot is op1; left out")):
            self.assertEqual(self.run_deck(SINE, commands)[1], [message])
        for command in ("psd 1 v(a)", "spec 0 10k 1k v(a)"):  # the edges stand between the steps
            (message,) = self.run_deck(PULSE, "tran 0.1m 1m\n" + command)[1]
            self.assertIn("are not evenly spaced, so that it gives no spectrum: write linearize before it; left out", message)

    def test_the_window(self):
        # A sine that lies on a line: hanning gives half of it to each neighbour
        commands = "tran 25u 3.975m\n{}\nfft a\nprint mag(v(a))[3] mag(v(a))[4] mag(v(a))[5] vm(a)[6] mag(v(a))[7]"
        for setting, near, next_one in [("", 0.5, 0.0), ("set specwindow=hamming", 0.46 / 0.54 / 2.0, 0.0),
                                        ("set specwindow=blackman", 0.25 / 0.42, 0.04 / 0.42),
                                        ("set specwindow=blackman\nunset specwindow", 0.5, 0.0)]:
            output, messages = self.run_deck(SINE, commands.format(setting))
            self.assertEqual(messages, [], setting)
            values = [float(number) for number in re.findall(r"^\S+\[\d\] = (\S+)$", output, re.MULTILINE)]
            for value, exact in zip(values, (near, 1.0, near, next_one, 0.0), strict=True):
                self.assertAlmostEqual(value, exact, delta=1e-5, msg=setting)
        messages = self.run_deck(SINE, "set specwindow=rect\nset specwindoworder=1\ntran 25u 1m")[1]
        self.assertEqual(len(messages), 2)
        self.assertRegex(messages[0], "^set specwindow=rect: there is no such window of fft, but none, .*, gaussian; hanning stays$")
        self.assertEqual(messages[1], "set specwindoworder=1: it takes a number from 2 on")

    def test_uneven_times_give_no_spectrum(self):
        output, messages = self.run_deck(PULSE, "tran 0.1m 2m\nlet n = length(time)\nfft v(b)\nprint n length(time)\nlinearize\nfft v(b)\n"
                                         "print length(tran2.time) length(frequency) frequency[1]")
        self.assertEqual(messages, ["fft v(b): the times of tran1 are not evenly spaced, so that it gives no spectrum: write linearize "
                                    "before it; left out"])
        self.assertGreater(self.value(output, "n"), 21)
        self.assertEqual(self.value(output, "n"), self.value(output, "length(time)"))
        self.assertEqual(self.value(output, "length(tran2.time)"), 21)
        self.assertEqual(self.value(output, "length(frequency)"), 11)
        self.assertAlmostEqual(self.value(output, "frequency[1]"), 1.0 / (21 * 0.1e-3), delta=1e-2)

    def test_the_points_of_linearize(self):
        commands = ("set numdgt=12\ntran 0.1m 2m\nlet P = 2*v(b)\nwrdata raw.txt v(b)\nlinearize\nwrdata even.txt v(b) p\nprint v(b)\n"
                    "meas tran top max v(b)\nwrite even.raw")
        output, messages = self.run_deck(PULSE + ".print tran v(a)\n.meas tran first max v(a)\n", commands)
        self.assertEqual(messages, [])
        raw, even = self.rows("raw.txt"), self.rows("even.txt")
        self.assertEqual(len(even), 21)
        for k, (time, value, _, double) in enumerate(even):
            self.assertAlmostEqual(time, k * 0.1e-3, delta=1e-12)
            after = next(j for j in range(1, len(raw)) if raw[j][0] >= time - 1e-12)
            (t0, v0), (t1, v1) = raw[after - 1], raw[after]
            self.assertAlmostEqual(value, v0 + (v1 - v0) * (time - t0) / (t1 - t0), delta=1e-7)
            self.assertAlmostEqual(double, 2.0 * value, delta=1e-9)
        # The lines of the netlist are for the analysis itself
        tables = re.findall(r"=== (Transient.*) ===\n(.*)", output)
        self.assertEqual(tables, [("Transient Analysis Results", "Time (s)\tv(a)"), ("Transient Analysis Results (linearized)", "Time (s)\tv(b)")])
        self.assertEqual(re.findall(r"^(\w+) = 0?\.?\d", output, re.MULTILINE), ["first", "top"])
        (plot,) = self.plots("even.raw")
        self.assertEqual(plot[:3], ("Transient Analysis (linearized)", "real",
                                    [("time", "time"), ("v(a)", "voltage"), ("v(b)", "voltage"), ("i(v1)", "current")]))

    def test_named_signals_and_times_of_linearize(self):
        commands = ("tran 0.1m 2m\nlet p = v(a)^2\nlet lin-tstart = 0.5m\nlet lin-tstop = 1.24m\nlet lin-tstep = 0.05m\nlinearize b p zz v(a)*2\n"
                    "write part.raw\nprint time[0] length(time) time[length(time)-1]\ntran 0.3m 1m\nlinearize\nprint length(v(b))\n"
                    "op\nlinearize\nac lin 1 1k 1k\nfft v(b)\nfourier 1k v(b)")
        output, messages = self.run_deck(PULSE, commands)
        reason = "it is no signal and no waveform of let; left out"
        kind = "it takes the results of a transient, and the current plot is"
        self.assertEqual(messages, [f"linearize zz: {reason}", f"linearize v(a)*2: {reason}", f"linearize: {kind} op4; left out",
                                    f"fft v(b): {kind} ac4; left out", f"fourier 1k v(b): {kind} ac4; left out"])
        self.assertEqual(self.plots("part.raw")[0][2], [("time", "time"), ("v(b)", "voltage"), ("p", "notype")])
        self.assertEqual([self.value(output, name) for name in ("time[0]", "length(time)", "time[length(time)-1]")], [0.5e-3, 15, 1.2e-3])
        # 0, 0.3, 0.6 and 0.9 ms; ngspice-47 rounds the number of steps, which may give one behind TSTOP
        self.assertEqual(self.value(output, "length(v(b))"), 4)
        messages = self.run_deck(PULSE, "tran 0.1m 2m\nlet lin-tstop = 3m\nlinearize\nlet lin-tstop = 2m\nlet lin-tstep = 0\nlinearize")[1]
        self.assertEqual(messages, ["linearize: the transient has the times from 0 to 0.002, and not those from 0 to 0.003; left out",
                                    "linearize: the step 0 is not above 0; left out"])
        # A linearized transient ends at its last point: 1.95 ms, and not 2 ms
        output, messages = self.run_deck(PULSE, "tran 0.1m 2m\nlet lin-tstep = 0.15m\nlinearize\nlinearize\nprint length(b) time[13]")
        self.assertEqual((messages, self.value(output, "length(b)"), self.value(output, "time[13]")), ([], 14, 1.95e-3))

    def test_the_plot_of_a_spectrum(self):
        commands = ("tran 25u 3.975m\nlet p = v(a)*2\nset specwindow=none\nfft p v(a) v(a)*3 i(V1)\nwrite s.raw\nprint v(a)*3 mag(p)\n"
                    "let q = db(v(a))\nprint q[4] sp1.v(a)[4] vecmax(mag(p))\nsetplot tran1\nfft b\nwrite t.raw tran1.v(b) sp1.p sp2.v(b)\n"
                    "print v(a) vdb(b)[4]\nprint v(b)>1")
        output, messages = self.run_deck(SINE, commands)
        self.assertEqual(messages, ["print v(a): v(a) is not in the spectrum sp2, which has v(b); left out",
                                    "print v(b)>1: complex numbers are computed with + - * / ^ and functions, and here stands >; left out"])
        (spectrum,) = self.plots("s.raw")
        self.assertEqual(spectrum[:3], ("Spectrum", "complex", [("frequency", "frequency"), ("p", "notype"), ("v(a)", "notype"),
                                                                 ("v(a)*3", "notype"), ("i(v1)", "notype")]))
        for value, exact in zip(spectrum[3][4], (1000.0, -2j, -1j, -3j, 0.5e-3j), strict=True):
            self.assertAlmostEqual(value, exact, delta=1e-6)
        table = output.split("=== Spectrum ===\n")[1].splitlines()
        self.assertEqual((table[0], len(table[1:82])), ("Frequency (Hz)\tv(a)*3_real\tv(a)*3_imag\tmag(p)", 81))
        line = [float(word) for word in table[5].split("\t")]
        self.assertAlmostEqual(line[2], -3.0, delta=1e-5)
        self.assertAlmostEqual(line[3], 2.0, delta=1e-5)
        self.assertAlmostEqual(self.value(output, "q[4]"), 0.0, delta=1e-5)
        self.assertAlmostEqual(self.value(output, "vecmax(mag(p))"), 2.0, delta=1e-5)
        self.assertAlmostEqual(self.value(output, "vdb(b)[4]"), 20.0 * math.log10(0.5), delta=1e-4)
        self.assertEqual([plot[0] for plot in self.plots("t.raw")], ["Transient Analysis", "Spectrum", "Spectrum"])

    def test_the_spectrum_of_an_rc_element(self):
        # The ratio of the lines of two signals is the transfer function
        circuit = "rc\nV1 a 0 SIN(0 1 1k)\nR1 a b 1k\nC1 b 0 100n\n"
        output, messages = self.run_deck(circuit, "tran 2u 5.998m 4m\nset specwindow=none\nfft v(a) v(b)\nlet h = v(b)/v(a)\nprint real(h)[2] imag(h)[2]")
        self.assertEqual(messages, [])
        exact = 1.0 / (1.0 + 2j * math.pi * 1e3 * 1e-4)
        found = complex(self.value(output, "real(h)[2]"), self.value(output, "imag(h)[2]"))
        self.assertAlmostEqual(abs(found - exact), 0.0, delta=2e-4)
        self.assertAlmostEqual(cmath.phase(found), cmath.phase(exact), delta=2e-4)

    def test_fourier_prints_the_table_of_the_line(self):
        circuit = "f\nV1 a 0 SIN(0 1 1k)\nB1 c 0 V=0.5+V(a)*V(a)\n"
        table = r"(\nFourier Analysis Results\n.*?Distortion \(THD\).*?\n\n)"
        (line,) = re.findall(table, self.run_deck(circuit + ".four 1k v(c)\n.tran 10u 2m\n", "echo x")[0], re.DOTALL)
        output, messages = self.run_deck(circuit, "tran 10u 2m\nfourier 1k v(c)\nset nfreqs=4\nlet p = v(a)\nfourier {500*2} p v(c) zz\necho end\n"
                                         "fourier 1k\nset nfreqs=1\nfourier 0 v(c)")
        tables = re.findall(table, output, re.DOTALL)
        self.assertRegex(messages.pop(0), "^fourier zz: .*Undefined symbol: 'zz'; left out$")
        self.assertEqual(messages, ["fourier 1k: fourier takes a frequency and signals, as in fourier 1k v(b)",
                                    "set nfreqs=1: it takes a number from 2 on",
                                    "Fourier analysis of v(c): invalid fundamental frequency: 0 Hz"])
        self.assertEqual(tables[0], line)
        self.assertEqual([re.search("Signal: (.*)", text).group(1) for text in tables], ["v(c)", "p", "v(c)"])
        self.assertEqual(len(re.findall(r"^ +\d+ \d", tables[0], re.MULTILINE)), 9)
        self.assertEqual(len(re.findall(r"^ +\d+ \d", tables[2], re.MULTILINE)), 3)
        self.assertTrue(output.endswith("end\n\nFourier analysis FAILED for v(c)\n"))
        # 0.5 + sin^2 = 1 - 0.5 cos 2x
        second = re.search(r"^ +2 \S+ (\S+)", tables[0], re.MULTILINE).group(1)
        self.assertAlmostEqual(float(second), 0.5, delta=1e-3)

    def test_save_counts_from_the_next_analysis_on(self):
        commands = ("op\nwrite 0.raw\nsave b\nop\nwrite 1.raw\nwrite 2.raw v(a)\nsave V1#branch @r1[i]\noption reltol=1e-4\ndc V1 0 2 1\nwrite 3.raw\n"
                    "print v(a)[2]\nsave all\nop\nwrite 4.raw\nreset\nop\nwrite 5.raw")
        output, messages = self.run_deck(SINE.replace("SIN", "dc 1 SIN"), commands, "--raw-out", "all.raw")
        self.assertEqual(messages, [])
        a, b, v1, r1 = ("v(a)", "voltage"), ("v(b)", "voltage"), ("i(v1)", "current"), ("i(r1)", "current")
        expected = [[a, b, v1, r1], [b], [a], [("v(v-sweep)", "voltage"), b, v1, r1], [a, b, v1, r1], [a, b, v1, r1]]
        self.assertEqual([self.plots(f"{k}.raw")[0][2] for k in range(6)], expected)
        self.assertEqual(self.value(output, "v(a)[2]"), 2.0)
        counts = re.findall(r"^No\. Variables: (\d+)", (self.folder / "all.raw").read_text(), re.MULTILINE)
        self.assertEqual([int(count) for count in counts], [4, 1, 4, 4, 4])

    def test_save_adds_to_the_lines(self):
        circuit = "l\nV1 a 0 1\nR1 a b 1k\nR2 b c 1k\nR3 c 0 1k\n.save v(a)\n.op\n"
        self.assertEqual(self.run_deck(circuit, "save v(c)", "--raw-out", "x.raw")[1], [])
        self.assertEqual(re.findall(r"\tv\((\w)\)\t", (self.folder / "x.raw").read_text()), ["a", "c"])
        messages = self.run_deck(circuit.replace(".save v(a)\n", ""), "save none\nsave v(b) v(zz)\nsave", "--raw-out", "y.raw")[1]
        self.assertEqual(messages, ["save takes signals, all or none", ".SAVE v(zz): no such node, element or value; left out"])
        self.assertEqual(re.findall(r"\tv\((\w)\)\t", (self.folder / "y.raw").read_text()), ["b"])

    def test_each_value_of_a_step_has_its_own(self):
        circuit = SINE.replace("R2 b 0 1k", "R2 b 0 {r}") + ".param r=1k\n.step param r list 1k 3k\n.tran 25u 3.975m\n"
        output, messages = self.run_deck(circuit, "run\nfft b\nprint vm(b)[4]\nlinearize\nlet n = 3", "--raw-out", "s.raw")
        self.assertEqual(messages, ["linearize: it takes the results of a transient, and the current plot is sp1; left out"] * 2)
        values = [float(value) for value in re.findall(r"^vm\(b\)\[4\] = (\S+)$", output, re.MULTILINE)]
        self.assertEqual(len(values), 2)
        for value, exact in zip(values, (0.5, 0.75)):
            self.assertAlmostEqual(value, exact, delta=1e-5)
        # The output files of the program have the analyses only
        self.assertEqual((self.folder / "s.raw").read_text().count("Plotname: Transient Analysis"), 2)

    def test_the_wave_file_holds_the_analysis(self):
        for name, more in (("one", ""), ("two", "\nlinearize v(b)\nfft v(b)")):
            self.assertEqual(self.run_deck(PULSE, "tran 10u 2m" + more, "--raw-binary-out", name + ".raw")[1], [])
        # Drop only the timestamp in the header. Compare the entire binary body.
        one, two = (re.subn(rb"(?m)^Date: [^\n]*", b"", (self.folder / name).read_bytes(), count=1)
                    for name in ("one.raw", "two.raw"))
        self.assertEqual(one, two)
        self.assertEqual(one[1], 1)


if __name__ == "__main__":
    arguments = argparse.ArgumentParser()
    arguments.add_argument("--binary", required=True)
    known, rest = arguments.parse_known_args()
    BINARY = str(Path(known.binary).resolve())
    unittest.main(argv=[sys.argv[0], *rest])
