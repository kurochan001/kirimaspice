#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""The program runs the analyses the parser read, and the operating point,
as for .OP, when the netlist has no analysis line (main.cpp's run_analyses).
ngspice-47 runs the transient of the continued .TRAN below (run on
2026-11-20)."""
import argparse
import cmath
import itertools
import math
import csv
from pathlib import Path
import re
import statistics
import subprocess
import sys
import tempfile
import unittest

BINARY = None
CIRCUIT = "t\nV1 in 0 PULSE(0 1 0 1u 1u 1m 2m)\nR1 in out 1k\nC1 out 0 1n\n"


class CliAnalyses(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.directory = Path(self.tmp.name)

    def run_deck(self, text):
        deck = self.directory / "circuit.cir"
        deck.write_text(text)
        raw = self.directory / "out.raw"
        result = subprocess.run([str(BINARY), str(deck), "--raw-out", str(raw)],
                                cwd=self.directory, capture_output=True, text=True, timeout=60)
        plots = []
        if raw.exists():
            plots = [line.split(":", 1)[1].strip() for line in raw.read_text().splitlines()
                     if line.startswith("Plotname:")]
        return result, plots

    def test_a_fixed_step_too_long_is_told_once(self):
        # 1 uH and 1 nF ring behind the step of V1 with a period of 199 ns
        circuit = (".param c=1n\nV1 in 0 PULSE(0 1 1u 1n 1n 1 2)\nR1 in a 1\nL1 a b 1u\n"
                   "C1 b 0 {c}\nR2 b 0 5k\n")
        loop = ".control\nforeach r 4k 5k\nalter r2=$r\ntran 50n 10u\nend\n.endc\n"
        for lines, steps in ((".tran 50n 10u\n", ["50 ns"]),
                             (".tran 50n 10u\n.step param c list 0.9n 1n 1.1n\n", ["50 ns"]),
                             (".tran 50n 10u\n.temp 0 27 100\n", ["50 ns"]),
                             (".tran 50n 10u\n.mc 3 tran\n.param d=agauss(1,0.01,3)\nR3 b 0 {10k*d}\n", ["50 ns"]),
                             (loop, ["50 ns"]),
                             (".tran 50n 10u\n.tran 40n 10u\n", ["50 ns", "40 ns"]),
                             (".tran 5n 10u\n", []),
                             (".tran 50n 10u 0 5n\n", []),
                             (".tran 50n 10u\n.options adaptive_step=1\n", [])):
            with self.subTest(lines=lines):
                result, _ = self.run_deck("Ringing\n" + circuit + lines + ".end\n")
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(re.findall(r"warning: the fixed step of (.*?) is too long for V\(b\): "
                                            r"from \S+ us on, \d+ swings take fewer than 5 steps each; give a shorter TSTEP, "
                                            r"or \.OPTIONS ADAPTIVE_STEP=1", result.stderr), steps)
                self.assertEqual(result.stderr.count("the fixed step of"), len(steps), result.stderr)

    def test_control_end_comments_keep_variables(self):
        result, plots = self.run_deck(
            "Divider\nV1 in 0 6\nR1 in out 1k\nR2 out 0 1k\n.control $ begin\n"
            "op $ note\nalter r1=2k $ R1=3k\nop // note\n"
            "foreach r 3k 5k\nalter r1=$r $ next\nop\nend\n"
            "let load=1k\nalter r1 = $&load // restore\nop\n.endc $ end\n.end\n")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertNotIn("ALTER command failed", result.stderr)
        self.assertEqual(plots, ["DC Operating Point"] * 5)
        self.assertEqual(re.findall(r"(?m)^V\(out\) = (\S+) V$", result.stdout),
                         ["3", "2", "1.5", "1", "3"])

    def rows_of_file(self, name):
        return [[float(word) for word in line.split()] for line in (self.directory / name).read_text().splitlines()]

    def test_wrdata_writes_the_signals_of_its_analysis(self):
        # The columns and the form of the numbers are those of ngspice-47 (run 2026-12-25)
        circuit = "t\nV1 a 0 DC 1 AC 1 PWL(0 0 1m 1)\nV2 c 0 1\nR1 a b 1k\nR2 b 0 3k\nR3 c 0 1k\n"
        result, _ = self.run_deck(
            circuit + ".control\nop\nwrdata op.txt v(b) i(V1)\ndc v1 0 2 1 v2 0 1 1\nwrdata sweep.txt v(b) v(c)\n"
            "tran 0.5m 1m\nwrdata tran.txt v(b) v(a) - v(b) -v(a)*2 time\nwrdata 'two words' i(R2)\n"
            "ac dec 1 1k 10k\nwrdata ac.txt v(b) db(v(b)) vm(b)\n"
            "set wr_singlescale\nset wr_vecnames\nset numdgt=3\nwrdata named.txt v(b) vm(b)\n"
            "unset wr_vecnames\nunset numdgt\nset appendwrite\nwrdata named.txt vm(b)\nunset appendwrite\nunset wr_singlescale\n"
            "noise v(b) v1 dec 1 1k 10k\nwrdata noise.txt onoise_spectrum inoise_spectrum\nwrdata total.txt onoise_total\n"
            "setplot tran1\nwrdata late.txt v(b)\n"
            "foreach r 1k 3k\nalter r1=$r\nop\nwrdata r{$r}.txt v(b)\nend\n.endc\n.end\n")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertNotIn("warning", result.stderr)
        self.assertEqual((self.directory / "op.txt").read_text(),
                         " 0.00000000e+00  7.50000000e-01  0.00000000e+00 -2.50000000e-04 \n")
        self.assertEqual(self.rows_of_file("sweep.txt"),
                         [[x, 0.75 * x, x, y] for y in (0, 1) for x in (0, 1, 2)])
        tran = self.rows_of_file("tran.txt")
        self.assertEqual([row[0] for row in tran], [0, 0.5e-3, 1e-3])
        for t, b, _, rest, _, time in tran:
            self.assertAlmostEqual(b, 750 * t)
            self.assertAlmostEqual(rest, 250 * t - 2000 * t)  # one column, as ngspice reads the line
            self.assertEqual(time, t)
        self.assertEqual(len((self.directory / "two words").read_text().splitlines()), 3)
        decibels = 20 * math.log10(0.75)
        self.assertEqual(self.rows_of_file("ac.txt"), [[f, 0.75, 0, f, float(f"{decibels:.8e}"), f, 0.75] for f in (1e3, 1e4)])
        self.assertEqual((self.directory / "named.txt").read_text().splitlines(), [
            " frequency  v(b)       v(b)       vm(b)     ",
            " 1.000e+03  7.500e-01  0.000e+00  7.500e-01 ",
            " 1.000e+04  7.500e-01  0.000e+00  7.500e-01 ",
            " 1.00000000e+03  7.50000000e-01 ",
            " 1.00000000e+04  7.50000000e-01 "])
        noise = self.rows_of_file("noise.txt")
        self.assertEqual([len(row) for row in noise], [4, 4])
        self.assertAlmostEqual(noise[0][1] / math.sqrt(4 * 1.380649e-23 * 300.15 * 750), 1, delta=1e-5)
        self.assertAlmostEqual(self.rows_of_file("total.txt")[0][1] / (noise[0][1] * math.sqrt(9e3)), 1, delta=1e-5)
        self.assertEqual(self.rows_of_file("late.txt"), [row[:2] for row in tran])
        self.assertEqual([self.rows_of_file(f"r{r}.txt")[0][1] for r in ("1k", "3k")], [0.75, 0.5])

    def test_print_takes_an_expression_without_par(self):
        circuit = "t\nV1 a 0 DC 1 AC 1 PWL(0 0 1m 1)\nR1 a b 1k\nR2 b 0 3k\n"
        result, _ = self.run_deck(circuit + ".op\n.tran 0.5m 1m\n.ac dec 1 1k 10k\n.print tran v(a)-v(b) -v(a)*2 v(b)\n"
                                            ".print op v(a)*i(R2)\n.print ac v(a)-v(b) v(b)\n.print tran v(a)-v(x)\n.end\n")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("Time (s)\tv(a)-v(b)\t-v(a)*2\tv(b)\n0\t0\t-0\t0\n0.0005\t0.125\t-1\t0.375\n", result.stdout)
        self.assertIn("\nv(a)*i(R2) = 0.00025\n", result.stdout)
        self.assertIn("Frequency (Hz)\tv(b)_real\tv(b)_imag\n", result.stdout)
        self.assertIn(".PRINT AC v(a)-v(b): in AC an expression of signals stands in par('...'); left out", result.stderr)
        self.assertRegex(result.stderr, r"\.PRINT TRAN v\(a\)-v\(x\): [^\n]*x[^\n]*; left out")

    def test_wrdata_takes_the_last_analysis_of_run(self):
        # ngspice-47 runs AC, DC, the operating point and the transient in this order
        circuit = "t\nV1 a 0 DC 2 AC 1 PWL(0 0 1m 1)\nR1 a 0 1k\n.op\n.tran 0.5m 1m\n.ac dec 1 1k 10k\n"
        result, _ = self.run_deck(circuit + ".control\nrun\nwrdata last.txt v(a)\nsetplot ac1\nwrdata ac.txt v(a)\n"
                                            "setplot op1\nwrdata op.txt v(a)\nsetplot dc1\nwrdata none.txt v(a)\n.endc\n.end\n")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.rows_of_file("last.txt"), [[0, 0], [0.5e-3, 0.5], [1e-3, 1]])
        self.assertEqual(self.rows_of_file("ac.txt"), [[1e3, 1, 0], [1e4, 1, 0]])
        self.assertEqual(self.rows_of_file("op.txt"), [[0, 2]])
        self.assertIn("setplot dc1: no analysis before it has that plot (ac1, op1, tran1)", result.stderr)
        self.assertFalse((self.directory / "none.txt").exists())
        # Each temperature has its file
        result, _ = self.run_deck("t\nV1 a 0 1\nR1 a b 1k tc1=1e-3\nR2 b 0 1k\n.temp 27 127\n"
                                  ".control\nop\nwrdata t.txt v(b)\n.endc\n.end\n")
        self.assertEqual(result.returncode, 0, result.stderr)
        for name, value in (("t_27C.txt", 0.5), ("t_127C.txt", 1 / 2.1)):
            self.assertAlmostEqual(self.rows_of_file(name)[0][1], value, delta=1e-8)

    def test_a_header_before_the_analysis_stands_in_the_file_of_each_temperature(self):
        control = ".control\necho HEADER > data.txt\nop\necho ROW >> data.txt\nreset\nop\necho AGAIN >> data.txt\n.endc\n.end\n"
        circuit = "t\nV1 a 0 1\nR1 a 0 1k\n"
        for lines, names in ((".temp 27 127\n", ["data_127C.txt", "data_27C.txt"]), (".temp 27\n", ["data.txt"]),
                             (".step param x list 1 2\n.param x=1\n.temp 27 127\n",
                              [f"data_x_{x}_{t}C.txt" for x in (1, 2) for t in (127, 27)])):
            with self.subTest(lines=lines):
                for path in self.directory.glob("data*"):
                    path.unlink()
                result, _ = self.run_deck(f"{circuit}{lines}{control}")
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(sorted(path.name for path in self.directory.glob("data*")), sorted(names))
                for name in names:
                    self.assertEqual((self.directory / name).read_text(), "HEADER\nROW\nAGAIN\n")

    def test_wrdata_stays_in_the_folder_of_the_run(self):
        # The netlist names the file, so it must not reach what lies elsewhere
        outside = self.directory / "outside"
        inside = self.directory / "work"
        for folder in (outside, inside, inside / "sub"):
            folder.mkdir()
        (outside / "kept.txt").write_text("kept")
        (inside / "link").symlink_to(outside)
        (inside / "kept_link.txt").symlink_to(outside / "kept.txt")
        deck = inside / "deck.cir"
        refused = {
            str(outside / "kept.txt"): "an absolute path", "../outside/kept.txt": "it leaves the folder",
            "sub/../../outside/kept.txt": "it leaves the folder", "link/kept.txt": "a symbolic link leads out",
            "kept_link.txt": "a symbolic link leads out", ".profile": "hidden", "sub/.x": "hidden",
            "deck.cir": "it is the netlist", "sub": "no regular file", "sub/": "it names no file"}
        commands = "".join(f"wrdata {name} v(a)\n" for name in refused)
        text = f"t\nV1 a 0 1\nR1 a 0 1\n.control\nop\n{commands}wrdata sub/ok.txt v(a)\nwrdata bad.txt v(a) v(b)\n.endc\n.end\n"
        deck.write_text(text)
        run = lambda: subprocess.run([str(BINARY), "deck.cir"], cwd=inside, capture_output=True, text=True, timeout=60)
        result = run()
        self.assertEqual(result.returncode, 0, result.stderr)
        for name, reason in refused.items():
            self.assertRegex(result.stderr, rf"wrdata {re.escape(name)} is not written: [^\n]*{reason}")
        self.assertIn("wrdata bad.txt is not written: v(b): no such node", result.stderr)
        self.assertEqual((outside / "kept.txt").read_text(), "kept")
        self.assertEqual(deck.read_text(), text)
        self.assertEqual([path.name for path in (inside / "sub").iterdir()], ["ok.txt"])
        self.assertEqual(sorted(path.name for path in inside.iterdir()), ["deck.cir", "kept_link.txt", "link", "sub"])
        # A folder that is not there is a file that cannot be written: exit code 2
        deck.write_text("t\nV1 a 0 1\nR1 a 0 1\n.control\nop\nwrdata nowhere/x.txt v(a)\n.endc\n.end\n")
        self.assertEqual(run().returncode, 2)

    def test_quit_ends_the_control_block(self):
        # ngspice-42 leaves at quit (one operating point, run 2026-12-18).
        # Before, the commands after it ran. The requests before it and the
        # directives of the netlist run; an unselected quit does nothing, and
        # one in nested loops leaves them all.
        divider = "t\nV1 in 0 2\nR1 in out 1k\nR2 out 0 1k\n"
        for leave in ("quit", "exit", "QUIT"):
            result, plots = self.run_deck(
                f"{divider}.control\nop\n{leave}\nalter r2=3k\nop\n.endc\n.dc V1 0 1 1\n.end\n")
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertEqual(plots, ["DC Operating Point", "DC Sweep"])
            self.assertEqual(re.findall(r"(?m)^V\(out\) = (\S+) V$", result.stdout), ["1"])
        result, plots = self.run_deck(
            divider + ".control\nforeach r 1k 2k\nrepeat 2\nalter r2=$r\nop\n"
            "if $r > 1000\nquit\nend\nend\nend\nop\n.endc\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(re.findall(r"(?m)^V\(out\) = (\S+) V$", result.stdout),
                         ["1", "1", "1.33333"])

    def test_comparison_words_of_the_control_language(self):
        # ngspice-42 selects these branches (run 2026-12-18). Before, a word
        # was a parse error, and the branch was not taken. A parameter may
        # have the name of a word.
        conditions = {"x gt y": True, "x lt y": False, "x ge 3": True, "x le 3": True,
                      "x eq 3": True, "x ne 3": False, "(x gt 1) and (y gt 1)": True,
                      "(x gt 9) or (y gt 1)": True, "not (x gt 9)": True, "x GT -1": True}
        blocks = "".join(f"if {condition}\necho taken {i}\nend\n"
                         for i, condition in enumerate(conditions))
        result, _ = self.run_deck(
            "t\n.param ne=5\nV1 in 0 1\nR1 in 0 1k\n.control\nlet x = 3\nlet y = 2\n" + blocks +
            "let z = 2*ne\nif z eq 10\necho name\nend\nlet n = 0\nwhile n lt 2\nlet n = n + 1\n"
            "echo pass\nend\n.endc\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertNotIn("error", result.stderr)
        self.assertEqual([int(i) for i in re.findall(r"^taken (\d+)$", result.stdout, re.MULTILINE)],
                         [i for i, taken in enumerate(conditions.values()) if taken])
        self.assertEqual(result.stdout.count("name\n"), 1)
        self.assertEqual(result.stdout.count("pass\n"), 2)

    @unittest.skipUnless(Path("/dev/full").exists(), "no /dev/full on this system")
    def test_a_file_that_cannot_be_written_in_full_is_an_error(self):
        # Writes to /dev/full fail as on a full disk: exit code 2, as for a
        # file that cannot be opened (REFERENCE_MANUAL, Exit codes).
        deck = self.directory / "circuit.cir"
        deck.write_text("t\nV1 in 0 SIN(0 1 1k) AC 1\nR1 in out 1k\nC1 out 0 1u\n.op\n"
                        ".dc V1 0 1 0.5\n.tran 10u 1m\n.ac dec 5 10 1k\n.end\n")
        (self.directory / "full_ac.csv").symlink_to("/dev/full")
        for option in (["--raw-out", "/dev/full"], ["--raw-binary-out", "/dev/full"],
                       ["--wav-out", "/dev/full"], ["-o", "full"]):
            with self.subTest(option=option):
                result = subprocess.run([str(BINARY), str(deck), *option], cwd=self.directory,
                                        capture_output=True, text=True, timeout=60)
                self.assertEqual(result.returncode, 2, result.stderr)
                self.assertRegex(result.stderr, r"(?m)^kirimaspice: error: .*[Ff]ailed to")
        with open("/dev/full", "w", encoding="utf-8") as full:
            result = subprocess.run([str(BINARY), str(deck)], cwd=self.directory, stdout=full,
                                    stderr=subprocess.PIPE, text=True, timeout=60)
        self.assertEqual(result.returncode, 2, result.stderr)
        self.assertIn("standard output", result.stderr)

    def test_misspelt_parameters_of_an_instance_are_named(self):
        # A name on an X line acts when the .SUBCKT line or a .PARAM line of
        # the body declares it or the body, a default or a .FUNC body reads
        # it. Any other changed nothing without a message.
        body = (".func f(x) {x*fk}\n.param fk=2\n"
                ".subckt a in params: r=1k r2={2*rr}\n.param q=2k\nR1 in m {r}\nR2 m 0 {q}\n"
                "R3 m 0 {f(1k)}\nR4 m 0 {r2}\nR5 m 0 {w==1 ? 1k : 2k} l=1u\n.ends\n")
        for given, unused in (("R=2k rr=1k Q=3k fk=3 w=1 m=2", []),
                              ("rr=1k w=1 rq=2k l=2u", ["L", "RQ"])):
            with self.subTest(given=given):
                result, _ = self.run_deck(f"t\nV1 a 0 1\n{body}X1 a a {given}\n.op\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertEqual(re.findall(r"X1: (\w+) is not used: subcircuit a has no parameter",
                                            result.stderr), unused)

    def test_errors_of_control_commands_have_their_line(self):
        for command in ("dc V1 0 1 0", "ac dec 0 1 10", "noise v(a)", "pz a",
                        "if 1 eq 1\ndc V1 0 1 0"):
            with self.subTest(command=command):
                run, _ = self.run_deck("t\nV1 a 0 1\nR1 a 0\n+ 1k\n.control\n\nop $ note\n" + command +
                                       "\nend\n.endc\n.end\n")
                self.assertEqual(run.returncode, 2, run.stderr)
                self.assertIn(f"Parse error at line {8 + command.count(chr(10))}: ", run.stderr)

    def test_sweeps_of_too_many_values_are_errors(self):
        # They filled the memory, or ended with "Internal error: std::bad_alloc"
        for line in (".dc V1 0 1 1e-12", ".dc V1 0 1 1 V1 0 1e10 1", ".op\n.step param q 1 99999999999 1",
                     ".op\n.step dec param q 1 1meg 1e10"):
            with self.subTest(line=line):
                run, _ = self.run_deck("t\n.param q=1\nV1 a 0 1\nR1 a 0 {q}\n" + line + "\n.end\n")
                self.assertEqual(run.returncode, 2, run.stderr)
                self.assertRegex(run.stderr, r"Parse error at line \d: Invalid \.(DC|STEP): the sweep has "
                                             r"\d.* values, more than 4294967295")

    def test_messages_have_the_line_of_the_file(self):
        # Continuations, .IF and .CONTROL lines are taken out before the
        # lines are read, and the lines of a body are read with its instances
        before = {"none": "", "continuation": "R1 a 0\n+ 1k\n* note\n+ tc1=0\n",
                  "comments": "* note\n\nR1 a 0 1k ; note\n",
                  "if": ".if (0)\nR1 a 0 1k\n+ tc1=0\n\n.elif (1)\nR1 a 0 2k\n.else\nR1 a 0 3k\n.endif\n",
                  "control": ".control\n\nop\nprint v(a)\n.endc\n"}
        for name, lines in before.items():
            for title in ("t\n", "\n+ more of the title\n"):
                head = title + "V1 a 0 1\n" + lines
                bad = head.count("\n") + 1
                top = head + "R9 a 0 1k typo=1\n.op\n.end\n"
                body = title + "V1 a 0 1\nX1 a s\n.subckt s a\n" + lines.replace(".control\n", ".if (1)\n").replace(
                    "op\nprint v(a)\n.endc", "\n\n.endif") + "R9 a 0 1k typo=1\n.ends\n.op\n.end\n"
                for deck, line in ((top, bad), (body, bad + 2)):
                    with self.subTest(before=name, deck=deck):
                        result, _ = self.run_deck(deck)
                        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                        self.assertEqual(deck.split("\n")[line - 1], "R9 a 0 1k typo=1")
                        self.assertRegex(result.stderr, rf"Line {line}: (X1\.)?R9: 'typo=1' is not used")

    def test_a_line_of_a_subcircuit_warns_once(self):
        # Once for each line and card, and not for each instance
        deck = ("t\nV1 a 0 1\n.model dg d is=1e-14 foo=1\n.subckt in b\nR1 b 0 1k typo=1\n.ends\n"
                ".subckt out b\nR1 b 0 1k typo=1\nD1 b 0 dg\nD2 b 0 dl\n.model dl d is=1e-14 bar=1\n"
                "Xi b in none=1\n.ends\nD0 a 0 dg\nX1 a out\nX2 a out\nX3 a out\n.op\n.end\n")
        result, _ = self.run_deck(deck)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(sorted(re.findall(r"warning: (?:Line \d+: )?(.*)", result.stderr)),
                         ["Diode model DG: foo is not used", "Diode model DL: bar is not used",
                          "X1.R1: 'typo=1' is not used", "X1.Xi.R1: 'typo=1' is not used",
                          "X1.Xi: NONE is not used: subcircuit in has no parameter of this name"])

    def test_unused_words_on_a_transmission_line_are_named(self):
        result, _ = self.run_deck("t\nV1 a 0 1\nT1 a 0 b 0 Z0=50 TD=1n foo LEN=2\nR1 b 0 50\n.op\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(re.findall(r"T1: '(\S+)' is not used", result.stderr), ["foo", "LEN=2"])

    def test_unused_words_on_scr_and_triac_lines_are_named(self):
        # As on the lines of the other devices; before, VFB for VBF was
        # ignored without a message
        result, _ = self.run_deck("t\nV1 a 0 5\nR1 a b 100\nR2 a c 100\nS1 b 0 0 VFB=3 foo=1\n"
                                  "Y1 c 0 0 VBF=3 VBO=400\n.op\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(re.findall(r"(\w+): '(\S+)' is not used", result.stderr),
                         [("S1", "VFB=3"), ("S1", "foo=1"), ("Y1", "VBF=3")])

    def test_four_failure_keeps_the_transient_and_stops_later_analyses(self):
        # A 1 kHz sine needs 1 ms. The divider still gives 0.5 V at 250 us.
        result, plots = self.run_deck(
            "Half period\nV1 in 0 SIN(0 1 1k) AC 1\nR1 in out 1k\nR2 out 0 1k\n"
            ".temp 27 100\n.tran 1u 0.5m\n.print tran v(out)\n"
            ".meas tran peak find v(out) at=250u\n.four 1k v(out)\n"
            ".ac lin 2 1 2\n.print ac vr(out)\n.end\n")
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertRegex(result.stderr, r"error: .*v\(out\).*insufficient data")
        self.assertIn("=== Transient Analysis Results ===", result.stdout)
        self.assertRegex(result.stdout, r"(?m)^peak = 0\.5$")
        self.assertEqual(plots, ["Transient Analysis"])
        self.assertNotIn("Running AC analysis", result.stderr)
        self.assertNotIn("AC Analysis Results", result.stdout)
        self.assertNotIn("=== Temperature 100", result.stdout)

    def test_four_checks_all_signals_and_reports_any_failure(self):
        for signals in ("v(nosuch)", "v(nosuch) v(out)", "v(out) v(nosuch)", "v(out)"):
            for duration in ("1m", "2m"):
                with self.subTest(signals=signals, duration=duration):
                    result, _ = self.run_deck(
                        "Full periods\nV1 out 0 SIN(0 1 1k)\nR1 out 0 1k\n"
                        f".tran 1u {duration}\n.four 1k {signals}\n.end\n")
                    missing = "v(nosuch)" in signals
                    self.assertEqual(result.returncode, 1 if missing else 0, result.stderr)
                    if missing:
                        self.assertIn("Unknown Fourier signal: v(nosuch)", result.stderr)
                    if "v(out)" in signals:
                        self.assertIn("Signal: v(out)", result.stdout)
                        self.assertIn("Total Harmonic", result.stdout)

    def test_failed_measure_alone_is_not_an_analysis_failure(self):
        result, plots = self.run_deck(
            "No crossing\nV1 out 0 1\nR1 out 0 1k\n.tran 1u 10u\n"
            ".meas tran never when v(out)=2\n.end\n")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("never failed", result.stdout)
        self.assertEqual(plots, ["Transient Analysis"])

    def test_four_after_a_transient_of_one_period(self):
        # 60m - 1/50 rounds below 40m. Before, .FOUR then had "insufficient
        # data" for its one period; the fundamental of 1 V is 1 V.
        result, _ = self.run_deck("t\nV1 in 0 SIN(0 1 50)\nR1 in 0 1k\n.tran 20u 60m 40m\n"
                                  ".four 50 v(in)\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        fundamental = re.search(r"(?m)^\s+1\s+\S+\s+(\S+)", result.stdout)
        self.assertIsNotNone(fundamental, result.stdout)
        self.assertAlmostEqual(float(fundamental.group(1)), 1.0, places=4)

    def test_run_asks_for_the_analyses_of_the_lines_where_it_stands(self):
        # As in ngspice-47 (run 2026-12-24), but that it runs the lines once
        # more after the block. The divider gives 2/(1+R1/1k) V.
        divider = ("t\nV1 in 0 2\nR1 in out 1k\nR2 out 0 1k\n.tran 1u 2u\n.op\n.tran 1u 3u\n.tf v(out) V1\n"
                   ".meas tran level find v(out) at=1u\n")
        result, plots = self.run_deck(
            divider + ".control\nrun\nalter R1=3k\ntran 1u 5u\nprint v(out)\nforeach r 4k 7k\nalter R1=$r\nrun\nend\n"
            "print tran v(in)\nalter R1=9k\nop\nalter R1=19k\n.endc\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        lines = ["DC Operating Point"] + ["Transient Analysis"] * 2
        self.assertEqual(plots, lines + ["Transient Analysis"] + lines * 2 + ["DC Operating Point"])
        for label, expected in ((r"V\(out\)", [1, .4, .25, .2]), ("level", [1, 1, .5, .4, .4, .25, .25]),
                                (r"Transfer function v\(out\)/V1", [.5, .2, .125])):
            values = re.findall(rf"^{label} = (\S+)", result.stdout, re.M)
            self.assertEqual(list(map(float, values)), expected, label)
        # print belongs to the transient before it
        tables = re.findall(r"=== Transient Analysis Results ===\nTime \(s\)(.*)\n((?:\d.*\n)+)", result.stdout)
        self.assertEqual([names.split() for names, _ in tables], [["v(out)"], ["v(in)"]])
        self.assertEqual([len(rows.splitlines()) for _, rows in tables], [6, 4])

        # Without run the lines follow the block, with its last settings, but
        # for those of a kind that it names
        result, plots = self.run_deck(
            divider + ".control\ntran 1u 1u\nalter R1=3k\nac lin 1 1k 1k\n.endc\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(plots, ["Transient Analysis", "AC Analysis", "DC Operating Point"])
        self.assertEqual(re.findall(r"^(?:V\(out\)|level|Transfer \S+ \S+) = (\S+)", result.stdout, re.M),
                         ["1", "0.5", "0.25"])

        # Without a line there is nothing to run
        result, plots = self.run_deck("t\nV1 in 0 2\nR1 in 0 1k\n.control\nrun\ntran 1u 2u\n.endc\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(plots, ["Transient Analysis"])
        self.assertIn("run: the netlist has no analysis line", result.stderr)

    def test_output_base_preserves_existing_files_and_only_names_tables(self):
        deck = self.directory / "circuit.cir"
        deck.write_text("t\nV1 in 0 DC 1 AC 1\nR1 in 0 20g\n.op\n.tran 0.3n 3n\n.ac lin 3 1 3\n.end\n")
        old = self.directory / "waves.ssf"
        old.write_bytes(b"existing file")
        result = subprocess.run([str(BINARY), str(deck), "--raw-binary-out=waves.raw", "-o", old.name],
                                cwd=self.directory, capture_output=True, text=True, timeout=60)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(old.read_bytes(), b"existing file")
        self.assertTrue((self.directory / "waves_ac.csv").is_file())
        self.assertEqual((self.directory / "waves.raw").read_bytes().count(b"Plotname: "), 3)
        self.assertNotIn("SSF", result.stderr)
        result = subprocess.run([str(BINARY), str(deck), "-o", "legacy.SSF"], cwd=self.directory,
                                capture_output=True, text=True, timeout=60)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("--raw-binary-out", result.stderr)
        self.assertFalse((self.directory / "legacy.SSF").exists())

    def test_each_selected_control_op_produces_an_operating_point(self):
        # A 1:2 divider has 1 V at the tap. ngspice-47 emits one plot per
        # selected op, including repeats; an unselected branch emits none.
        result, plots = self.run_deck(
            "Operating points inside control flow\nV1 in 0 1.5\nR1 in out 1k\nR2 out 0 2k\n"
            ".control\nop\nforeach n 0 1\nif $n > 0\nrepeat 3\nop\nend\nend\nend\n.endc\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(plots, ["DC Operating Point"] * 4)
        self.assertEqual(re.findall(r"(?m)^V\(out\) = (\S+) V$", result.stdout), ["1"] * 4)

    def test_nested_control_analyses_keep_their_print_and_measure_requests(self):
        # ngspice-47. The divider's DC output is 2/3 of its input, and
        # H(f) = 1/(1.5 + j*2*pi*f*R1*C). Each loop form selects the same body.
        for start, finish in (("repeat 1", "end"), ("foreach k 1", "end"),
                              ("let k = 0\nwhile k < 1", "let k = k + 1\nend")):
            with self.subTest(start=start):
                result, plots = self.run_deck(
                    "Analyses in a control loop\nV1 in 0 DC 1.5 AC 1\n"
                    "R1 in out 1k\nR2 out 0 2k\nC1 out 0 2u\n.control\n" + start +
                    "\nif 0\nac lin 1 555 555\nelse\nop\ndc V1 0 2 1\nprint v(out)\n"
                    "meas dc peak max v(out)\ntran 1u 5u\nprint v(in,out)\n"
                    "meas tran level find v(out) at=4u\nac lin 1 150 150\nprint vr(out)\nend\n" +
                    finish + "\nprint vi(out)\n.endc\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertEqual(plots, ["DC Operating Point", "DC Sweep", "Transient Analysis", "AC Analysis"])
                self.assertEqual(self.table(result.stdout, "DC Sweep Table")[0], ["V1", "v(out)"])
                self.assertIn("Time (s)\tv(in,out)\n", result.stdout)
                self.assertRegex(result.stdout, r"(?m)^peak = 1\.33333 ")
                self.assertRegex(result.stdout, r"(?m)^level = 1$")
                names, rows = self.table(result.stdout, "AC Analysis Table")
                self.assertEqual(names, ["Frequency (Hz)", "vr(out)", "vi(out)"])
                self.assertEqual(len(rows), 1)
                freq, real, imag = rows[0]
                self.assertEqual(freq, 150)
                gain = 1 / (1.5 + 2j * math.pi * freq * 1e3 * 2e-6)
                self.assertAlmostEqual(real, gain.real, places=6)
                self.assertAlmostEqual(imag, gain.imag, places=6)

    def test_control_dc_sweeps_restore_sources_and_keep_their_outputs(self):
        # ngspice-47. VA and VB drive the output through 1 and 2 kOhm and
        # the load is 1 kOhm. Their gains are therefore 0.4 and 0.2.
        result, plots = self.run_deck(
            "Two DC plots\nVA a 0 .3\nVB b 0 -.2\nRa a out 1k\nRb b out 2k\nRL out 0 1k\n"
            ".print dc v(out)\n.control\ndc VA 0 1 .5\nprint v(b)\nmeas dc level max v(out)\n"
            "dc VB 0 2 1\nprint v(a)\nmeas dc level max v(out)\n.endc\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(plots, ["DC Sweep", "DC Sweep"])
        tables = result.stdout.split("=== DC Sweep Table ===")[1:]
        self.assertEqual(len(tables), 2)
        for i, (source, fixed, maximum, voltage) in enumerate((("VA", "b", 1, -0.2), ("VB", "a", 2, 0.3))):
            with self.subTest(source=source):
                headers, rows = self.table("=== DC Sweep Table ===" + tables[i], "DC Sweep Table")
                self.assertEqual(headers, [source, "v(out)", f"v({fixed})"])
                self.assertEqual([row[0] for row in rows], [0, maximum / 2, maximum])
                self.assertEqual([row[2] for row in rows], [voltage] * 3)
        measures = re.findall(r"(?m)^level = (\S+)", result.stdout)
        self.assertEqual(list(map(float, measures)), [0.36, 0.52])

    def test_alter_keeps_the_settings_of_each_control_plot(self):
        # The tap is Vin*R2/(R1+R2). A sweep ending at 4 V must not
        # change the DC bias of 2 V used by op and tran. The plots stand in
        # the order of the commands.
        result, plots = self.run_deck(
            "Divider in a loop\nVin in 0 DC 2 AC 4\nR1 in out 1k\nR2 out 0 1k\n.control\n"
            "foreach r 1k 3k 7k\nalter @R1[r]=$r\nop\n"
            "dc Vin 0 4 2\nmeas dc peak max v(out)\n"
            "tran 1u 3u\nmeas tran bias find v(out) at=2u\n"
            "ac lin 3 1 3\nmeas ac gain find vr(out) at=2\n"
            "tf v(out) Vin\nend\nalter R1=9k\n.endc\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(plots, ["DC Operating Point", "DC Sweep", "Transient Analysis", "AC Analysis"] * 3)
        for label, expected in ((r"V\(out\)", [1, .5, .25]), ("peak", [2, 1, .5]),
                                ("bias", [1, .5, .25]), ("gain", [2, 1, .5]),
                                (r"Transfer function v\(out\)/Vin", [.5, .25, .125])):
            with self.subTest(label=label):
                values = re.findall(rf"^{label} = (\S+)", result.stdout, re.M)
                self.assertEqual(list(map(float, values)), expected)

    def test_alter_restores_implicit_dc_and_replays_each_temperature(self):
        # With no explicit DC value, op uses the waveform at t=0. The
        # 1 kOhm load converts each mA from I1 to one additional volt.
        result, plots = self.run_deck(
            "Source settings\nV1 in 0 PULSE(2 5 1u 1n 1n 2u 4u)\n"
            "R1 in out 1k\nI1 0 out 1m\n.temp 20 40\n.control\nop\n"
            "alter V1=3\nop\nalter @I1[dc]=2m\nop\nalter V1=7\n.endc\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(plots, ["DC Operating Point"] * 6)
        values = re.findall(r"^V\(out\) = (\S+) V$", result.stdout, re.M)
        self.assertEqual(list(map(float, values)), [3, 4, 5] * 2)

    def test_every_line_of_an_analysis_is_run(self):
        # As in ngspice-47, here in the order of the lines (it takes the last
        # first), each with every .PRINT and .MEASURE of its analysis
        result, plots = self.run_deck(
            "t\nV1 a 0 DC 1 AC 1 PWL(0 0 10n 10)\nR1 a b 1k\nR2 b 0 1k\n.meas dc top max v(b)\n.meas tran end find v(b) at=4n\n"
            ".dc V1 0 2 1\n.dc R2 1k 3k 2k\n.tran 1n 8n 3n\n.tran 1n 4n\n.ac lin 1 1k 1k\n.ac lin 2 2k 3k\n"
            ".print dc v(b)\n.print tran v(b)\n.print ac vm(b)\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(plots, ["DC Sweep"] * 2 + ["Transient Analysis"] * 2 + ["AC Analysis"] * 2)
        self.assertEqual(re.findall(r"^(top|end) = (\S+)", result.stdout, re.M),
                         [("top", "1"), ("top", "0.75"), ("end", "2"), ("end", "2")])
        tables = [[line.split("\t")[0] for line in table.splitlines()[1:]]
                  for table in re.findall(r"=== (?:DC Sweep Table|Transient Analysis Results|AC Analysis Table) ===\n"
                                          r"((?:.+\n)+)", "\n" + result.stdout)]
        self.assertEqual([len(table) for table in tables], [3, 2, 6, 5, 1, 2])
        self.assertEqual(tables[2][0], "3e-09")

    def test_every_search_line_is_run(self):
        result, _ = self.run_deck(
            "t\nV1 a 0 1\nR1 a b 1k\nR2 b 0 1k\n.dc V1 0 1 1\n.dc V1 0 2 1\n.meas dc top max v(b)\n"
            ".wcase DC v(b) MIN VAR=R2.resistance:50%\n.wcase DC top MAX VAR=V1.dc:0%\n"
            ".optimize BOBYQA OBJECTIVE=v(b) TARGET=0.25 PARAM=R2.resistance:1k:100:5k\n"
            ".optimize BOBYQA OBJECTIVE=v(b) TARGET=0.75 PARAM=R2.resistance:1k:100:5k\n.mc 2 dc\n.mc 3 dc\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(re.findall(r"^Nominal\t(\S+)", result.stdout, re.M), ["0.5", "1"])
        found = [float(v) for v in re.findall(r"^R2\.resistance\t(\S+)", result.stdout, re.M)]
        self.assertEqual(len(found), 2, result.stdout)
        self.assertAlmostEqual(found[0], 1000 / 3, delta=1)
        self.assertAlmostEqual(found[1], 3000, delta=10)
        self.assertIn("only the last .MC line is run", result.stderr)
        self.assertIn("repeat only the last .DC line", result.stderr)
        self.assertIn("Runs: 3,", result.stdout)

    def test_values_read_the_temperature_of_each_run(self):
        # 1 mA through 100 Ohm per degree and what .STEP and alter give. The
        # netlist is read again for each temperature, its messages once.
        deck = ("t\n.param k=1 r={k*temper} temper=5\nI1 0 a 1m\nR1 a b {r*100}\nR2 b 0 1\n"
                ".step param k list 1 2\n.temp 20 40\n.control\nop\nalter R2=1k\nop\n"
                "dc temp 10 30 20\nprint dc v(a)\n.endc\n.end\n")
        result, plots = self.run_deck(deck)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(len(plots), 12)
        values = [float(v) for v in re.findall(r"^V\(a\) = (\S+) V$", result.stdout, re.M)]
        expected = [k * t / 10 + r for k in (1, 2) for t in (20, 40) for r in (0.001, 1)]
        self.assertEqual(len(values), len(expected))
        for value, exact in zip(values, expected):
            self.assertAlmostEqual(value, exact, delta=1e-4)
        swept = [float(v) for v in re.findall(r"^(?:10|30)\t(\S+)$", result.stdout, re.M)]
        self.assertEqual(swept, [2, 4, 2, 4, 3, 7, 3, 7])
        # The netlist as it is, then one for each value of .STEP
        self.assertEqual(result.stderr.count(".PARAM temper is not used"), 3)

    def test_a_sweep_of_the_temperature_with_other_nodes_is_an_error(self):
        result, _ = self.run_deck("t\nV1 a 0 1\n.if (temper > 50)\nR1 a b 1k\nR2 b 0 1k\n.else\nR1 a 0 1k\n.endif\n"
                                  ".dc temp 0 100 100\n.end\n")
        self.assertEqual(result.returncode, 1)
        self.assertIn("reads TEMPER gives the circuit other nodes or sources at 100 C", result.stderr)

    def test_alter_preserves_both_components_of_each_ac_source(self):
        # A 1 Ohm resistor converts a current phasor to the same voltage.
        for source in ("V1 out 0", "I1 0 out"):
            name = source.split()[0]
            sweep = "ac lin 3 1 3\nmeas ac level find vr(out) at=2\n"
            with self.subTest(source=source):
                result, _ = self.run_deck(
                    f"Phasors\n{source} DC 0 AC 2 0\nR1 out 0 1\n.control\n" + sweep +
                    f"alter @{name}[ac] = [ 4 180 ]\n" + sweep +
                    f"alter {name} acmag=6\n" + sweep + f"alter {name} acphase=0\n.endc\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                levels = re.findall(r"^level = (\S+)", result.stdout, re.M)
                self.assertEqual(list(map(float, levels)), [2, -4, -6])

    def test_alter_keeps_single_requests_and_skips_rejected_changes(self):
        # Each kind occurs only once, and the rejected infinite resistance
        # cannot change the 1:3 division. The final assignment has no plot.
        result, _ = self.run_deck(
            "Single requests\nVin in 0 4 AC 4\nR1 in out 1k\nR2 out 0 1k\n.control\n"
            "op\nalter R1=3k\nalter R1=1/0\nac lin 3 1 3\nmeas ac tap find vr(out) at=2\n"
            "if 0\nalter R1=1k\nend\ntran 1u 3u\nmeas tran bias find v(out) at=2u\n"
            "alter R1=7k\n.endc\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertRegex(result.stdout, r"(?m)^V\(out\) = 2 V$")
        self.assertRegex(result.stdout, r"(?m)^tap = 1\b")
        self.assertRegex(result.stdout, r"(?m)^bias = 1\b")

    def test_alter_selects_the_circuit_for_poles_and_sensitivity(self):
        # The capacitor sees R1 || R2. Its pole is -1/(Req*C), and the
        # derivative of AC output w.r.t. unit input magnitude is the gain.
        result, _ = self.run_deck(
            "RC divider\nVin in 0 4 AC 1\nR1 in out 1k\nR2 out 0 1k\nC1 out 0 1u\n"
            ".control\nforeach r 1k 3k\nalter R1=$r\npz out 0 Vin pol\n"
            "sens v(out) dc\nsens v(out) ac lin 1 100 100\nend\n.endc\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        poles = re.findall(r"Poles \(s-plane\):.*?^\s*1\s+(\S+)", result.stdout, re.M | re.S)
        self.assertEqual(len(poles), 2)
        for pole, req in zip(poles, (500, 750)):
            self.assertAlmostEqual(float(pole), -1e6 / req, delta=.001)
        outputs = re.findall(r"^v\(out\) = (\S+)", result.stdout, re.M)
        self.assertEqual(list(map(float, outputs)), [2, 1])
        gains = re.findall(r"^100\tVin\tACMAG\t\S+\t(\S+)\t(\S+)", result.stdout, re.M)
        self.assertEqual(len(gains), 2)
        for (re_part, im_part), r in zip(gains, (1000, 3000)):
            gain = 1 / (1 + r / 1000 + 2j * math.pi * 100 * r * 1e-6)
            self.assertLess(abs(complex(float(re_part), float(im_part)) - gain), 1e-6)

    def test_alter_recomputes_noise_for_each_load(self):
        # The output noise of a divider is sqrt(4*k*T*(R1 || R2)).
        # The input-referred noise divides this by the voltage gain.
        result, _ = self.run_deck(
            "Resistor noise\nVin in 0 1 AC 1\nR1 in out 1k\nR2 out 0 1k\n.control\n"
            "noise v(out) Vin lin 1 100 100\nalter R1=3k\nnoise v(out) Vin lin 1 100 100\n"
            ".endc\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        rows = re.findall(r"^100\t(\S+)\t(\S+)", result.stdout, re.M)
        self.assertEqual(len(rows), 2)
        for (onoise, inoise), req, gain in zip(rows, (500, 750), (.5, .25)):
            expected = math.sqrt(4 * 1.380649e-23 * 300.15 * req)
            self.assertAlmostEqual(float(onoise) / expected, 1, delta=1e-5)
            self.assertAlmostEqual(float(inoise) * gain / expected, 1, delta=1e-5)

    def test_alter_preserves_derived_level_three_defaults(self):
        # With NSUB, a missing GAMMA and VTO are derived from the card.
        # Each op must equal a fresh run stopped at the same command.
        circuit = ("Derived parameters\nVdd dd 0 4\nRd dd d 1k\nVg g 0 1.6\nVb b 0 -0.3\n"
                   "M1 d g 0 b qm L=1u W=10u\n"
                   ".model qm NMOS(LEVEL=3 KAPPA=0 KP=100u TOX=30n NSUB=1e16 PHI=.7 THETA=.1)\n")
        def voltages(commands):
            result, _ = self.run_deck(circuit + ".control\n" + commands + ".endc\n.end\n")
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            return re.findall(r"^V\(d\) = (\S+) V$", result.stdout, re.M)

        gamma, vto = "alter @m1[gamma]=.5\n", "alter @m1[vto]=.6\n"
        expected = [voltages(prefix + "op\n")[0] for prefix in ("", gamma, gamma + vto)]
        self.assertEqual(len(set(expected)), 3)
        self.assertEqual(voltages("op\n" + gamma + "op\n" + vto + "op\n"), expected)

    def test_control_alter_assigns_the_selected_instance_and_scalar_expression(self):
        # ngspice-47 accepts both a primary instance value and @device[param].
        # The DC divider H=R2/(R1+R2) checks which resistor changed.
        for assignment in ("alter R1=3k", "alter R1 3k", "alter R1 = rz * 2",
                           "alter @r1[resistance] = $&rz * 2",
                           "foreach part R1\nalter @$part[r]=3k\nend"):
            with self.subTest(assignment=assignment):
                result, _ = self.run_deck(
                    "Control instance value\nVin in 0 1\nR1 in out 1k\nR2 out 0 2k\n.control\n"
                    "let rz=1.5k\n" + assignment + "\ntf v(out) Vin\n.endc\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertRegex(result.stdout, r"(?m)^Transfer function v\(out\)/Vin = 0\.4$")

    def test_control_alter_changes_the_dc_value_of_both_source_types(self):
        # The two equal resistors give Vout=(Vdrive+Idrive*1k)/2.
        result, _ = self.run_deck(
            "Change two sources\nVdrive in 0 1\nIdrive 0 out .1m\nRa in out 1k\nRb out 0 1k\n"
            "Vsweep x 0 0\nRx x 0 2k\n.control\nlet volts=3\nalter Vdrive=$&volts\n"
            "alter @idrive[dc] = 2m\ndc Vsweep 0 1 .5\nmeas dc observed max v(out)\n.endc\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertRegex(result.stdout, r"(?m)^observed = 2\.5\b")

    def test_control_alter_selects_source_ac_magnitude_and_phase(self):
        # ngspice-47 preserves the other phasor component on a scalar change.
        for source, load in (("Vdrive in 0", "R1 in out 1k\nR2 out 0 3k"),
                             ("Idrive 0 out", "R1 out 0 .75")):
            with self.subTest(source=source):
                name = source.split()[0]
                result, _ = self.run_deck(
                    f"Change source phasor\n{source} DC 0 AC 1.3 31\n{load}\n.control\n"
                    f"alter @{name}[ac] = -2\nalter {name} acphase=60\n"
                    "ac lin 3 1k 3k\nmeas ac re_out find vr(out) at=2k\n"
                    "meas ac im_out find vi(out) at=2k\n.endc\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                values = [float(v) for v in re.findall(r"(?m)^(?:re_out|im_out) = (\S+)", result.stdout)]
                self.assertEqual(len(values), 2)
                self.assertAlmostEqual(values[0], -0.75, places=6)
                self.assertAlmostEqual(values[1], -1.5 * math.sin(math.pi / 3), delta=5e-6)

    def test_control_alter_sets_the_source_phasor_from_a_list(self):
        # ngspice-47 uses degrees and retains the phase for a one-value list.
        for name, network in (("Vx", "Vx out 0"), ("Ix", "Ix 0 out")):
            for command, degrees in (("alter @{}[ac] = [ $&amp, -60 ]", -60),
                                     ("alter {} ac = [ $&amp ]", 30)):
                with self.subTest(name=name, command=command):
                    result, _ = self.run_deck(
                        f"Source phasor list\n{network} DC 0 AC 1 30\nR1 out 0 1\n.control\n"
                        "let amp=2\n" + command.format(name) + "\nac lin 3 1 3\n"
                        "meas ac quadrature find vi(out) at=2\n.endc\n.end\n")
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    match = re.search(r"(?m)^quadrature = (\S+)", result.stdout)
                    self.assertIsNotNone(match, result.stdout)
                    self.assertAlmostEqual(float(match[1]), 2 * math.sin(math.radians(degrees)), delta=5e-6)

    def test_control_source_defaults_use_the_step_and_stop_of_each_transient(self):
        # ngspice-47. PULSE rise time and EXP time constants follow TSTEP,
        # SIN frequency follows 1/TSTOP. TMAX limits the integration step.
        for source, element in (("Vsrc out 0", "R1 out 0 1k"), ("Isrc 0 out", "R1 out 0 1")):
            for shape in ("PULSE(0 1 2n)", "SIN(0 1)", "EXP(0 1 2n)", "SFFM(0 1)"):
                with self.subTest(source=source, shape=shape):
                    result, _ = self.run_deck(
                        f"Implicit waveform times\n{source} {shape}\n{element}\n.control\n"
                        "tran 8n .7u 0 .1n\nmeas tran level find v(out) at=6n\n"
                        "tran 50n 2.3u 0 .1n\nmeas tran level find v(out) at=27n\n.endc\n.end\n")
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    values = [float(v) for v in re.findall(r"(?m)^level = (\S+)", result.stdout)]
                    self.assertEqual(len(values), 2)
                    for actual, t, stop in zip(values, (6e-9, 27e-9), (0.7e-6, 2.3e-6)):
                        phase = 2 * math.pi * t / stop
                        expected = {"PULSE": 0.5, "SIN": math.sin(phase), "EXP": -math.expm1(-0.5),
                                    "SFFM": math.sin(5 * phase + 0.01 * math.sin(500 * phase))}
                        self.assertAlmostEqual(actual, expected[shape.split("(")[0]], delta=4e-4)

    def test_control_tran_restarts_each_plot_and_selects_uic_per_request(self):
        # ngspice-47. The UIC run charges an initially empty capacitor toward
        # 1 V. A fresh operating point starts the other run at 1 V.
        result, plots = self.run_deck(
            "Restart transient plots\nVin in 0 1\nR1 in out 1k\nC1 out 0 1n ic=0\n.control\n"
            "tran 1n .8u 0 1n uic\nprint v(out)\nmeas tran level find v(out) at=.5u\n"
            "tran 1n .7u 0 1n\nprint v(in)\nmeas tran level find v(out) at=.5u\n"
            ".endc\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(plots, ["Transient Analysis", "Transient Analysis"])
        tables = result.stdout.split("=== Transient Analysis Results ===")[1:]
        self.assertEqual(len(tables), 2)
        for table, name, stop in zip(tables, ("v(out)", "v(in)"), (0.8e-6, 0.7e-6)):
            cols, rows = self.table("=== Transient Analysis Results ===" + table, "Transient Analysis Results")
            self.assertEqual(cols, ["Time (s)", name])
            self.assertAlmostEqual(rows[-1][0], stop, delta=1e-15)
        values = [float(v) for v in re.findall(r"(?m)^level = (\S+)", result.stdout)]
        self.assertEqual(len(values), 2)
        self.assertAlmostEqual(values[0], -math.expm1(-0.5), delta=1e-3)
        self.assertAlmostEqual(values[1], 1.0, delta=1e-6)

    def test_control_ac_measures_and_prints_each_selected_sweep(self):
        # ngspice-47 computes each measurement on the sweep just requested.
        # A divider loaded with C has H(f) = 1/(1+R1/R2+j*2*pi*f*R1*C).
        result, _ = self.run_deck(
            "Two AC plots\nVin in 0 AC 1\nR1 in out 1200\nR2 out 0 2300\nC1 out 0 47n\n"
            ".print ac vr(in)\n.control\nforeach freq 1200 48k\n"
            "let lo=$freq * 0.5\nlet hi=$freq * 1.5\nac lin 3 $&lo $&hi\n"
            "if $freq < 2k\nprint vr(out)\nelse\nprint vi(out)\nend\n"
            "meas ac level find vm(out) at=$freq\nend\n.endc\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        tables = result.stdout.split("=== AC Analysis Table ===")[1:]
        self.assertEqual(len(tables), 2)
        measures = re.findall(r"(?m)^level = (\S+)", result.stdout)
        self.assertEqual(len(measures), 2)
        for i, (freq, component) in enumerate(((1200, "vr(out)"), (48000, "vi(out)"))):
            with self.subTest(freq=freq):
                headers, rows = self.table("=== AC Analysis Table ===" + tables[i], "AC Analysis Table")
                self.assertEqual(headers, ["Frequency (Hz)", "vr(in)", component])
                self.assertEqual([row[0] for row in rows], [freq / 2, freq, 1.5 * freq])
                gain = 1 / (1 + 1200 / 2300 + 2j * math.pi * freq * 1200 * 47e-9)
                self.assertAlmostEqual(float(measures[i]), abs(gain), places=6)
                self.assertAlmostEqual(rows[1][-1], (gain.real, gain.imag)[i], places=6)

    def test_control_let_reads_assignment_with_or_without_spaces(self):
        # ngspice-47 reassigns the initialized scalar for every spacing.
        for equals in ("=", " = ", "= ", " ="):
            with self.subTest(equals=equals):
                result, _ = self.run_deck(
                    "Control assignment\nVin in 0 1\nR1 in a 1k\nR2 a 0 1k\n.control\n"
                    "let value = -1234\nlet count = -8\n"
                    f"let value{equals}2k + 500\nlet count{equals}0\nrepeat 2\n"
                    f"let count{equals}count+1\nend\nif value > 2499\nif count > 1.5\n"
                    "tf v(a) Vin\nend\nend\n.endc\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertIn("Transfer function v(a)/Vin = 0.5", result.stdout)

    def test_control_if_follows_else_when_the_condition_cannot_be_evaluated(self):
        # ngspice-47 diagnoses the condition, takes the false branch and
        # continues with commands after the matching end.
        for condition in ("missing", "missing + 1", "1 +", ""):
            with self.subTest(condition=condition):
                result, _ = self.run_deck(
                    "Invalid control condition\nVin in 0 1\nR1 in a 1k\nR2 a b 2k\nR3 b 0 1k\n"
                    f".control\nrepeat 1\nif {condition}\ntf v(in) Vin\nelse\ntf v(b) Vin\nend\nend\n"
                    "tf v(a) Vin\n.endc\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                gains = re.findall(r"^Transfer function [^=]+ = (\S+)", result.stdout, re.M)
                self.assertEqual([float(gain) for gain in gains], [.25, .75])
                self.assertIn("condition", result.stderr.lower())

    def test_control_foreach_word_selects_nodes_and_sources(self):
        # ngspice-47. The two divider taps have gains 3/4 and 1/4. The
        # name of a node and the name of a source use independent words.
        result, _ = self.run_deck(
            "Select circuit ports\nVin in 0 1\nR1 in a 1k\nR2 a b 2k\nR3 b 0 1k\n.control\n"
            "foreach Name a b\nforeach source Vin\ntf v($NAME) $source\nend\nend\n"
            "tf v($name) Vin\n.endc\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        gains = re.findall(r"^Transfer function .*? = (\S+)", result.stdout, re.M)
        self.assertEqual(list(map(float, gains)), [0.75, 0.25, 0.25])

    def test_control_text_word_preserves_the_scalar_of_the_same_name(self):
        # ngspice-47 keeps the shell word distinct from the expression scalar.
        result, _ = self.run_deck(
            "Word and scalar scope\nVin in 0 1\nR1 in a 1k\nR2 a 0 3k\n.control\n"
            "let Pin=3\nlet pin=7\nforeach PIN 2 a\nend\nif Pin = 7\ntf v($pin) Vin\nend\n"
            "foreach next 1 a\nend\nif next = 1\ntf v(in) Vin\nelse\ntf v(a) Vin\nend\n"
            ".endc\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        gains = re.findall(r"^Transfer function .*? = (\S+)", result.stdout, re.M)
        self.assertEqual(list(map(float, gains)), [0.75, 0.75])

    def test_control_print_expands_each_selected_port(self):
        # ngspice-47 prints both components of each divider voltage.
        result, _ = self.run_deck(
            "Print selected ports\nVin in 0 AC 1\nR1 in a 1k\nR2 a 0 3k\n.control\n"
            "ac lin 1 2k 2k\nforeach pin a in\nprint vr($pin) vi($pin)\nend\n"
            ".endc\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        names, rows = self.table(result.stdout, "AC Analysis Table")
        self.assertEqual(names, ["Frequency (Hz)", "vr(a)", "vi(a)", "vr(in)", "vi(in)"])
        self.assertEqual(rows, [[2000, 0.75, 0, 1, 0]])

    def test_control_flow_uses_current_shell_words_and_scalar_values(self):
        # ngspice-47 expands a foreach list on entry and a while/dowhile
        # condition on each test. The divider gives gains of 0.75 and 1.
        for loop in ("while", "dowhile"):
            with self.subTest(loop=loop):
                result, _ = self.run_deck(
                    "Control expression arguments\nVin in 0 1\nR1 in a 1k\nR2 a 0 3k\n.control\n"
                    "let Count=0\nlet limit=2\nlet factor=3\n"
                    f"{loop} $&Count < $&limit\nforeach step 2 $&factor\n"
                    "let product=$step * 2\nif $&product > 5\ntf v(a) Vin\nelse\ntf v(in) Vin\n"
                    "end\nend\nlet Count=$&Count + 1\nend\n.endc\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                gains = re.findall(r"^Transfer function .*? = (\S+)", result.stdout, re.M)
                self.assertEqual(list(map(float, gains)), [1, 0.75, 1, 0.75])

    def test_control_repeat_captures_variable_counts_before_the_compound_runs(self):
        # ngspice-47 reads the counts of a compound command together. A new
        # top-level repeat sees the updated value. An undefined count means one.
        result, _ = self.run_deck(
            "Capture repeat counts\nVin in 0 1\nR1 in a 1k\nR2 a 0 3k\n.control\n"
            "let size=2\nrepeat 2\nlet size=3\nrepeat $&size\ntf v(a) Vin\nend\nend\n"
            "repeat $&size\ntf v(in) Vin\nend\n"
            "foreach count 2 4\nrepeat $count\ntf v(a) Vin\nend\nend\n.endc\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        gains = re.findall(r"^Transfer function .*? = (\S+)", result.stdout, re.M)
        self.assertEqual(list(map(float, gains)), [0.75] * 4 + [1] * 3 + [0.75] * 2)
        self.assertIn("$count", result.stdout + result.stderr)

    def test_control_dowhile_checks_condition_after_the_body(self):
        # ngspice-47: even a false initial condition selects one iteration.
        for limit, expected in ((0, "ababc"), (1, "ababc"), (3, "aac")):
            with self.subTest(limit=limit):
                result, _ = self.run_deck(
                    "Post-test control loop\nVin in 0 1\nR1 in a 1k\nR2 a b 1k\n"
                    "R3 b c 1k\nR4 c 0 1k\n.control\nlet k = 0\nif 0\n"
                    "dowhile 1\ntf v(in) Vin\nbreak\nend\nelse\n"
                    f"repeat 2\nlet k = 0\ndowhile k < {limit}\ntf v(a) Vin\n"
                    "let k = k + 1\nif k > 1\nbreak 2\nend\nend\ntf v(b) Vin\nend\n"
                    "end\ntf v(c) Vin\n.endc\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                nodes = re.findall(r"^Transfer function v\(([^)]+)\)/Vin =", result.stdout, re.M)
                self.assertEqual("".join(nodes), expected)

    def test_control_break_unwinds_only_the_selected_loops(self):
        # ngspice-47. The six-resistor string identifies each command by its gain.
        for outer, inner in (("repeat 3", "repeat 2"), ("foreach x 1 2 3", "repeat 2"),
                             ("let j = 0\nwhile j < 3\nlet j = j + 1", "foreach x 1 2")):
            for stop, expected in (("break", "abdabdabde"), ("break 2", "abe"),
                                   ("break 3", "abe"), ("if 0\nbreak\nend", "abcbcdabcbcdabcbcde")):
                with self.subTest(outer=outer, stop=stop):
                    result, _ = self.run_deck(
                        "Selected loop exits\nVin in 0 1\nR1 in a 1k\nR2 a b 1k\nR3 b c 1k\n"
                        "R4 c d 1k\nR5 d e 1k\nR6 e 0 1k\n.control\n" + outer + "\ntf v(a) Vin\n" +
                        inner + "\ntf v(b) Vin\nif 1\n" + stop + "\nend\ntf v(c) Vin\nend\n"
                        "tf v(d) Vin\nend\ntf v(e) Vin\n.endc\n.end\n")
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    rows = re.findall(r"^Transfer function v\(([a-e])\)/Vin = (\S+)", result.stdout, re.M)
                    self.assertEqual("".join(node for node, value in rows), expected)
                    for node, value in rows:
                        self.assertAlmostEqual(float(value), (5 - "abcde".index(node)) / 6, places=6)
                    if stop == "break 3":
                        self.assertIn("break", result.stderr.lower())
                        self.assertIn("level", result.stderr.lower())

    def test_empty_repeat_skips_its_body_and_continues_after_end(self):
        # ngspice-47 also skips the body for a negative or nonintegral count.
        for count in ("0", "-2", "2.7"):
            with self.subTest(count=count):
                result, _ = self.run_deck(
                    "Skipped repeat body\nV1 in 0 1\nR1 in out 1k\nR2 out 0 2k\n.control\n"
                    f"repeat 1\nrepeat {count}\ntf v(in) V1\nend\ntf v(out) V1\nend\n.endc\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                gains = re.findall(r"^Transfer function [^=]+ = (\S+)", result.stdout, re.M)
                self.assertEqual(len(gains), 1, result.stdout)
                self.assertAlmostEqual(float(gains[0]), 2/3, places=6)

    def test_continued_tran_runs_the_transient(self):
        result, plots = self.run_deck(CIRCUIT + ".tran\n+ 10u 1m\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(plots, ["Transient Analysis"])

    def test_bridge_requires_a_session_and_names_the_element(self):
        result, plots = self.run_deck(
            "host required\nAread [v] [q] adc\nV1 v 0 1\n.model adc adc_bridge\n.tran 1n 2n\n.end\n")
        self.assertEqual(result.returncode, 2, result.stdout + result.stderr)
        self.assertIn("aread requires a mixed-signal session", (result.stdout + result.stderr).lower())
        self.assertFalse(plots)

    def test_tran_in_a_comment_runs_nothing(self):
        result, plots = self.run_deck(CIRCUIT + "* it ran .tran 1n 1u once\n.op\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(plots, ["DC Operating Point"])

    def test_no_analysis_line_runs_the_operating_point_as_op(self):
        # The output files are written, and the currents printed, as for .OP
        result, plots = self.run_deck("t\nV1 in 0 1\nR1 in out 1k\nR2 out 0 1k\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(plots, ["DC Operating Point"])
        self.assertIn("I(V1) = -0.0005 A", result.stdout)

    def test_op_with_dc_runs_both(self):
        # ngspice-45.2 runs both and writes the DC transfer characteristic,
        # then the operating point, to its raw file, in either order of the
        # lines (run on 2026-11-28); before, .OP with .DC gave the sweep alone
        for lines in (".op\n.dc V1 0 2 1\n", ".dc V1 0 2 1\n.op\n"):
            with self.subTest(lines=lines):
                result, plots = self.run_deck("t\nV1 a 0 1\nR1 a b 1k\nR2 b 0 1k\n" + lines + ".end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertEqual(plots, ["DC Sweep", "DC Operating Point"])
                self.assertIn("V(b) = 0.5 V", result.stdout)

    def table(self, stdout, heading):
        lines = stdout.split("=== " + heading + " ===\n", 1)[1].split("\n\n", 1)[0].splitlines()
        return lines[0].split("\t"), [[float(v) for v in line.split("\t")] for line in lines[1:] if line]

    def test_print_dc_and_ac_tables(self):
        # ngspice-45.2 prints these values for the same .PRINT lines (run on
        # 2026-11-28): v(b) and i(v1) at each value of V1, and in AC v(b) as
        # its real and imaginary parts, vm, vp in radians, vdb, vr and vi
        result, _ = self.run_deck(
            "t\nV1 a 0 DC 1 AC 1\nR1 a b 1k\nR2 b 0 1k\nC1 b 0 1u\n.dc V1 0 2 1\n.print dc v(b) i(v1)\n"
            ".ac dec 1 10 1k\n.print ac v(b) vm(b) vp(b) vdb(b) vr(b) vi(b)\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertNotIn("is read, but this program does not run it", result.stderr)
        titles, rows = self.table(result.stdout, "DC Sweep Table")
        self.assertEqual(titles, ["V1", "v(b)", "i(v1)"])
        for row, expected in zip(rows, [[0, 0, 0], [1, 0.5, -5e-4], [2, 1, -1e-3]]):
            for value, reference in zip(row, expected):
                self.assertAlmostEqual(value, reference, places=9)
        titles, rows = self.table(result.stdout, "AC Analysis Table")
        self.assertEqual(titles, ["Frequency (Hz)", "v(b)_real", "v(b)_imag", "vm(b)", "vp(b)", "vdb(b)",
                                  "vr(b)", "vi(b)"])
        reference = [[10, 4.995070e-01, -1.56925e-02, 4.997534e-01, -3.14056e-02],
                     [100, 4.550849e-01, -1.42969e-01, 4.770141e-01, -3.04396e-01],
                     [1000, 4.599983e-02, -1.44513e-01, 1.516572e-01, -1.26263e+00]]
        for row, expected in zip(rows, reference):
            for value, ref in zip(row, expected):
                self.assertAlmostEqual(value / ref, 1.0, places=5)
            self.assertAlmostEqual(row[5], 20 * __import__("math").log10(expected[3]), places=4)
            self.assertAlmostEqual(row[6], expected[1], places=5)
            self.assertAlmostEqual(row[7], expected[2], places=5)

    def raw_variables(self, raw):
        plots, current, inside = [], [], False
        for line in raw.read_text(errors="replace").splitlines():
            if line.startswith("Variables:"):
                inside, current = True, []
            elif line.startswith("Values:") or line.startswith("Binary:"):
                inside = False
                plots.append(current)
            elif inside and line.strip():
                current.append(line.split()[1])
        return plots

    def test_save_keeps_its_signals_in_every_file(self):
        # ngspice-45.2 keeps the scale and the .save vectors of each analysis
        # in its raw file, the lines of several .save together, a node's name
        # as its voltage, and everything for .save all (run on 2026-11-28);
        # a name that is nothing is left out with a warning
        circuit = ("t\nV1 a 0 PULSE(0 1 0 1u 1u 1m 2m)\nR1 a b 1k\nC1 b 0 1n\nR2 b c 1k\nR3 c 0 1k\n"
                   ".op\n.dc V1 0 1 1\n.tran 1u 5u\n")
        cases = [(".save v(b) i(v1)\n", ["v(b)", "i(v1)"]), (".save v(b)\n.save C\n", ["v(b)", "v(c)"]),
                 (".save v(zz) b\n", ["v(b)"]), (".save all\n", ["v(a)", "v(b)", "v(c)", "i(v1)"]),
                 ("", ["v(a)", "v(b)", "v(c)", "i(v1)"])]
        for lines, kept in cases:
            with self.subTest(lines=lines):
                result, _ = self.run_deck(circuit + lines + ".end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertNotIn(".SAVE is read", result.stderr)
                plots = self.raw_variables(self.directory / "out.raw")
                self.assertEqual(plots, [["V1"] + kept, kept, ["time"] + kept])
                self.assertEqual("no such node" in result.stderr, "zz" in lines)
        # The print command of a .control block keeps every signal, as in
        # ngspice-45.2
        result, _ = self.run_deck(circuit + ".control\nprint v(b)\n.endc\n.end\n")
        self.assertEqual(self.raw_variables(self.directory / "out.raw")[2],
                         ["time", "v(a)", "v(b)", "v(c)", "i(v1)"])
        deck = self.directory / "circuit.cir"
        deck.write_text(circuit + ".save v(b) i(v1)\n.end\n")
        binary = self.directory / "out_binary.raw"
        result = subprocess.run([str(BINARY), str(deck), "--raw-binary-out", str(binary)],
                                cwd=self.directory, capture_output=True, text=True, timeout=60)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(self.raw_variables(binary), [["V1", "v(b)", "i(v1)"], ["v(b)", "i(v1)"],
                                                     ["time", "v(b)", "i(v1)"]])

    def test_currents_of_elements_stand_in_every_output(self):
        # 2 V across 1k and 3k: 0.5 mA. The sources that read the currents, and
        # their nodes, are in no output
        circuit = ("t\nV1 a 0 DC 2 AC 1\nX1 a b half\nR2 b 0 3k\n.subckt half p n\nR1 p n 1k\n.ends\n"
                   ".op\n.dc V1 0 2 2\n.tran 1u 2u\n.ac lin 1 1k 1k\n")
        result, _ = self.run_deck(
            circuit + ".print dc i(X1.R1) i(R2,2)\n.print ac im(x1.r1) ix(X1:n)\n.print tran @r2[i]\n"
            ".meas dc top max i(R2)\n.meas tran q integ ix(x1:n) from=0 to=2u\n.tf i(R2) V1\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        for line in ("I(X1.R1) = 0.0005 A", "I(X1:n) = -0.0005 A", "I(R2:2) = -0.0005 A", "2\t0.0005\t-0.0005",
                     "Frequency (Hz)\tim(x1.r1)\ti(X1:n)_real\ti(X1:n)_imag", "top = 0.0005 at= 2",
                     "q = -1e-09 from= 0 to= 2e-06", "Transfer function i(R2)/V1 = 0.00025"):
            self.assertIn(line + "\n", result.stdout)
        self.assertNotIn("#", result.stdout)
        kept = ["v(a)", "v(b)", "i(v1)", "i(x1:n)", "i(r2)", "i(r2:2)", "i(x1.r1)"]
        self.assertEqual([sorted(plot) for plot in self.raw_variables(self.directory / "out.raw")],
                         [sorted(["V1"] + kept), sorted(kept), sorted(["time"] + kept), sorted(["frequency"] + kept)])
        titles = next(line for line in (self.directory / "circuit_ac.csv").read_text().splitlines()
                      if line.startswith("frequency"))
        self.assertEqual([t for t in titles.split(",") if t.endswith("_real")], ["v(a)_real", "v(b)_real"])
        # .PROBE adds to the signals of .SAVE
        result, _ = self.run_deck(circuit + ".save v(b)\n.probe i(X1) i(X1.R1) p(R2)\n.end\n")
        self.assertIn(".PROBE p(R2)", result.stderr)
        self.assertEqual(self.raw_variables(self.directory / "out.raw")[1],
                         ["v(b)", "i(x1:p)", "i(x1:n)", "i(x1.r1)"])

    def test_savecurrents_puts_every_current_in_the_raw_file(self):
        # 2 V across 1k and 3k: 0.5 mA, in each of the three plots
        circuit = ("t\nV1 a 0 2\nX1 a b half\nR2 b 0 3k\n.subckt half p n\nR1 p n 1k\n.ends\n"
                   ".op\n.dc V1 0 2 2\n.tran 1u 2u\n.print dc v(b)\n")
        plain, _ = self.run_deck(circuit + ".end\n")
        currents = ["i(v1)", "i(r2)", "i(x1.r1)"]
        for more, nodes in ((".options savecurrents", ["v(a)", "v(b)"]), (".options savecurrents\n.save v(b)", ["v(b)"])):
            result, _ = self.run_deck(circuit + more + "\n.end\n")
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertNotIn("warning", result.stderr)
            self.assertEqual(self.raw_variables(self.directory / "out.raw"),
                             [["V1"] + nodes + currents, nodes + currents, ["time"] + nodes + currents])
            self.assertIn("I(X1.R1) = 0.0005 A\n", result.stdout)
            # The tables of .PRINT do not change
            title = "=== DC Sweep Table ==="
            self.assertEqual(result.stdout.split(title)[1].split("===")[0], plain.stdout.split(title)[1].split("===")[0])

    def test_print_and_four_take_expressions_of_signals(self):
        # ngspice-47 prints these values for the .PRINT AC line (run on
        # 2026-12-25), the response of the expression at the operating point
        circuit = "t\nV1 in 0 DC 1 AC 1 SIN(0 2 1k)\nR1 in out 1k\nC1 out 0 0.1u\n.param k=2\n"
        result, _ = self.run_deck(
            circuit + ".ac dec 1 100 10k\n.print ac par('v(in)*i(v1)') par({v(in) - v(out)})\n"
            ".tran 1u 3m\n.print tran par('k*v(in) + time*1k') par('v(zz)')\n"
            ".four 1k par('v(in)*v(in)') par('k*v(in)')\n.print disto par('v(in)')\n"
            ".dc V1 0 2 2\n.print dc par('v(in) * i(R1)') par('v(in)^k')\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        titles, rows = self.table(result.stdout, "AC Analysis Table")
        self.assertEqual(titles[1:], ["par('v(in)*i(v1)')_real", "par('v(in)*i(v1)')_imag",
                                      "par({v(in) - v(out)})_real", "par({v(in) - v(out)})_imag"])
        for value, reference in zip(rows[1], [1e3, -2.83043e-4, -4.50477e-4, 2.830432e-1, 4.504772e-1]):
            self.assertAlmostEqual(value, reference, delta=1e-5 * abs(reference))
        titles, rows = self.table(result.stdout, "Transient Analysis Results")
        self.assertEqual(titles, ["Time (s)", "par('k*v(in) + time*1k')"])
        self.assertAlmostEqual(rows[-1][1], 3.0, places=5)
        self.assertIn(".PRINT TRAN par('v(zz)'): the analysis has no signal v(zz); left out", result.stderr)
        titles, rows = self.table(result.stdout, "DC Sweep Table")
        self.assertEqual((titles[2], rows[1][2]), ("par('v(in)^k')", 4))
        # sin^2 has the constant 2 and the second harmonic 2; the other is a sine of 4 V
        fourier = result.stdout.split("Signal: par(")[1:]
        self.assertRegex(fourier[0], r"DC component: 2\.0000\d\de\+00")
        self.assertRegex(fourier[0], r"(?m)^ +2 2\.000000e\+03 2\.0000\d\de\+00")
        self.assertRegex(fourier[1], r"(?m)^ +1 1\.000000e\+03 (4\.0000\d\d|3\.9999\d\d)e\+00")
        result, _ = self.run_deck(circuit + ".tran 1u 1m\n.four 1k par('v(zz)')\n.end\n")
        self.assertEqual(result.returncode, 1)
        self.assertIn("the analysis has no signal v(zz)", result.stderr)

    def test_save_shares_filtered_results_and_keeps_wav_channels(self):
        deck = self.directory / "multi.cir"
        wav = self.directory / "all.wav"
        raw = self.directory / "selected.raw"
        command = [str(BINARY), str(deck), "--wav-out", str(wav), "--raw-out", str(raw),
                   "--raw-binary-out", str(self.directory / "selected.bin")]
        circuit = CIRCUIT + ".tran 10u 1m\n"
        deck.write_text(circuit + ".end\n")
        subprocess.run(command, cwd=self.directory, check=True, capture_output=True, timeout=60)
        all_channels = wav.read_bytes()
        deck.write_text(circuit + ".save v(out)\n.end\n")
        subprocess.run(command, cwd=self.directory, check=True, capture_output=True, timeout=60)
        self.assertEqual(self.raw_variables(raw), [["time", "v(out)"]])
        self.assertEqual(wav.read_bytes(), all_channels)

    def test_step_runs_every_analysis_for_each_value(self):
        # .STEP param reads the netlist again with each value given and runs
        # its analyses (main.cpp); V(b) of the divider is rl/(1k + rl), the
        # analytic value. Each step adds its plots to the raw file and puts
        # _<name>_<value> in the AC CSV name; a second .STEP line is not run
        result, plots = self.run_deck(
            "t\n.param rl=1k\nV1 a 0 1\nR1 a b 1k\nR2 b 0 {rl}\n.step param rl list 1k 3k\n"
            ".step param x 1 2 1\n.op\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertNotIn(".STEP is read", result.stderr)
        self.assertIn("only the first .STEP line is run", result.stderr)
        self.assertEqual(plots, ["DC Operating Point", "DC Operating Point"])
        steps = result.stdout.split("=== Step rl = ")[1:]
        self.assertEqual([step.split(" ===")[0] for step in steps], ["1000", "3000"])
        self.assertIn("V(b) = 0.5 V", steps[0])
        self.assertIn("V(b) = 0.75 V", steps[1])
        deck = self.directory / "circuit.cir"
        deck.write_text(deck.read_text().replace(".op\n", ".op\n.ac lin 3 1 3\n"))
        result = subprocess.run([str(BINARY), str(deck), "-o", "out.dat"],
                                cwd=self.directory, capture_output=True, text=True, timeout=60)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertTrue((self.directory / "out_ac_rl_1000.csv").exists())
        self.assertTrue((self.directory / "out_ac_rl_3000.csv").exists())
        self.assertFalse((self.directory / "out.dat").exists())

    def test_step_can_supply_the_parameter_without_a_param_default(self):
        # The unused branch must not seed the sweep. The active parameter
        # also has to be available while resolving other global definitions.
        result, plots = self.run_deck(
            "t\n.if 0\n.step param unused list 5\n.endif\n.param bias={2*p}\n"
            "V1 out 0 {bias}\nR1 out 0 1k\n.step param p list 1 3\n.op\n.end\n")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(plots, ["DC Operating Point"] * 2)
        self.assertIn("V(out) = 2 V", result.stdout)
        self.assertIn("V(out) = 6 V", result.stdout)

    def test_step_in_an_inactive_branch_cannot_define_a_parameter(self):
        result, _ = self.run_deck("t\n.if 0\n.step param p list 2\n.endif\n"
                                  "V1 out 0 {p}\nR1 out 0 1k\n.op\n.end\n")
        self.assertEqual(result.returncode, 2, result.stderr)

    def test_log_step_with_one_point_uses_the_start(self):
        for kind in ("dec", "oct"):
            for stop in ("2", "2.1"):
                with self.subTest(kind=kind, stop=stop):
                    result, plots = self.run_deck(
                        f"t\n.param p=1\nV1 out 0 {{p}}\nR1 out 0 1k\n"
                        f".step {kind} param p 2 {stop} 1\n.op\n.end\n")
                    self.assertEqual(result.returncode, 0, result.stderr)
                    self.assertEqual(plots, ["DC Operating Point"])
                    self.assertIn("=== Step p = 2 ===", result.stdout)
                    self.assertIn("V(out) = 2 V", result.stdout)

    def test_close_step_values_each_keep_their_ac_csv(self):
        result, _ = self.run_deck(
            "t\n.param p=1\nV1 out 0 DC 0 AC {p}\nR1 out 0 1k\n"
            ".step param p list 1.0000001 1.0000002\n.ac lin 1 1k 1k\n.end\n")
        self.assertEqual(result.returncode, 0, result.stderr)
        for value in ("1.0000001", "1.0000002"):
            self.assertIn(f"=== Step p = {value} ===", result.stdout)
            with (self.directory / f"circuit_ac_p_{value}.csv").open() as f:
                row = next(csv.DictReader(line for line in f if not line.startswith("#")))
            self.assertAlmostEqual(float(row["v(out)_real"]), float(value), places=12)

    def test_close_temperatures_each_keep_their_ac_csv(self):
        result, _ = self.run_deck("t\nV1 out 0 AC 1\nR1 out 0 1k\n"
                                  ".temp 25.1 25.000001 25.000002\n.ac lin 1 1k 1k\n.end\n")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(sorted(p.name for p in self.directory.glob("circuit_ac_*.csv")),
                         ["circuit_ac_25.000001C.csv", "circuit_ac_25.000002C.csv", "circuit_ac_25.1C.csv"])

    def test_ac_from_zero_hertz_is_run_and_fails(self):
        # A decade sweep from 0 Hz has no points (log 0); the .AC line is
        # still an analysis line, so the program reports the failure
        result, plots = self.run_deck(CIRCUIT + ".ac dec 10 0 1k\n.end\n")
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertNotIn("No analysis specified", result.stdout)

    def test_failing_b_expression_stops_the_run(self):
        # A function that calls itself only where V(a) > 0 passes the check
        # of the B line (V(a) = 0 there) and fails in the operating point at
        # V(a) = 200 V: the program stops with exit code 1, as a person
        # decided on 2026-12-06, and names the source
        result, plots = self.run_deck("t\n.func f(x) {x > 0 ? f(x-1) : 0}\nV1 a 0 200\n"
                                      "B1 b 0 V={f(V(a))}\nR1 b 0 1k\n.op\n.end\n")
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("b1: the expression failed", result.stderr.lower())

    def test_tf_prints_the_transfer_function(self):
        # ngspice-45.2 gives transfer_function = 0.75, input impedance 4000
        # and output impedance 750 for this divider (run on 2026-11-28); a
        # netlist with .TF alone runs no operating point of its own
        result, plots = self.run_deck("t\nV1 in 0 1\nR1 in out 1k\nR2 out 0 3k\n.tf v(out) V1\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("=== Transfer Function ===\nTransfer function v(out)/V1 = 0.75\n"
                      "Input resistance at V1 = 4000 Ohm\nOutput resistance at v(out) = 750 Ohm\n", result.stdout)
        self.assertNotIn("No analysis specified", result.stdout)
        self.assertEqual(plots, [])

    def test_each_control_tf_selects_its_input_and_output_port(self):
        # ngspice-47. Suppressing Vin leaves a two-node admittance matrix;
        # its inverse gives the branch transfer and the port resistances. The
        # line of the netlist follows the .CONTROL block.
        result, plots = self.run_deck(
            "transfer requests\nVdrive in 0 1.2\nIexc 0 b .11m\nR1 in a 390\n"
            "R2 a 0 1250\nR3 a b 710\nR4 b 0 2200\n.tf i(Vdrive) Vdrive\n"
            ".control\ntf v(a, b) Vdrive\nrepeat 2\nif 0\ntf broken\nelse\ntf v(b) Iexc\n"
            "end\nend\ntf i(Vdrive) Iexc\n.endc\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(plots, [])
        blocks = result.stdout.split("=== Transfer Function ===")[1:]
        current = (690.9218806, 690.9218806, 690.9218806)
        expected = ((.1687294435, 1264.399038, 552.8251488), current, current,
                    (.5228236278, 690.9218806, 1e20),
                    (-.000790889561, 1264.399038, 1264.399038))
        for block, values in zip(blocks, expected, strict=True):
            actual = re.findall(r"^(?:Transfer function|Input resistance|Output resistance).*? = (\S+)", block, re.M)
            for value, ref in zip(actual, values, strict=True):
                self.assertAlmostEqual(float(value), ref, delta=abs(ref) * 5e-6)

    def test_tf_reports_the_resistance_when_measuring_its_input_current(self):
        # At the input port, gain is minus its admittance. Cancel and then
        # exceed the passive conductance with a parallel voltage-controlled current.
        for gm, gain, resistance in ((0, -.001, 1000), (-.001, 0, 1e20), (-.0025, .0015, -1/.0015)):
            with self.subTest(gm=gm):
                result, _ = self.run_deck(
                    f"self port\nVdr a 0 .03\nRload a 0 1k\nGfb a 0 a 0 {gm}\n.tf i(vdr) VDR\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                for label, ref in (("Transfer function", gain), ("Input resistance", resistance),
                                   ("Output resistance", resistance)):
                    value = re.search(rf"^{label} .*? = (\S+)", result.stdout, re.M)
                    self.assertIsNotNone(value, result.stdout)
                    self.assertAlmostEqual(float(value[1]), ref, delta=max(1e-15, abs(ref) * 5e-6))

    def test_tf_fails_when_its_gain_is_not_finite(self):
        # Two VCVS of gain 1e200 in a row: the gain to v(b) is beyond the
        # range of a double. The analysis fails with exit code 1 and prints
        # no result; ngspice-45.2 prints transfer_function = inf (run on
        # 2026-11-28)
        result, plots = self.run_deck("t\nV1 in 0 0\nRin in 0 1k\nE1 a 0 in 0 1e200\nRa a 0 1k\n"
                                      "E2 b 0 a 0 1e200\nRb b 0 1k\n.tf v(b) V1\n.end\n")
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertNotIn("=== Transfer Function ===", result.stdout)
        self.assertIn("is not finite", result.stderr)

    def test_sens_prints_a_table_for_each_output(self):
        # V(b) = (V1 R2 + I1 R1 R2) / (R1 + R2) = 2.25 V: its derivatives are
        # 0.75 by V1, 750 by I1 and 1.875e-4 by R1 and by R2, the rows in
        # the order of the normalized sensitivities 2/3, 1/3, 1/4 and 1/12;
        # i(V1) = (V(b) - V1) / R1 = 0.25 mA. A netlist with .SENS alone
        # runs no operating point of its own
        result, plots = self.run_deck("t\nV1 a 0 DC 2\nR1 a b 1k\nR2 b 0 3k\nI1 0 b 1m\n"
                                      ".sens v(b) i(V1)\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertNotIn("No analysis specified", result.stdout)
        self.assertNotIn("does not run it", result.stdout + result.stderr)
        table = result.stdout.split("=== Sensitivity of v(b) ===\n", 1)[1].split("\n\n", 1)[0].splitlines()
        self.assertEqual(table[0], "v(b) = 2.25")
        self.assertEqual(table[1].split("\t"), ["Element", "Parameter", "Value", "Sensitivity", "Normalized"])
        rows = [line.split("\t") for line in table[2:]]
        self.assertEqual([row[:2] for row in rows],
                         [["V1", "DC"], ["I1", "DC"], ["R2", "resistance"], ["R1", "resistance"]])
        expected = [(2, 0.75, 2 / 3), (1e-3, 750, 1 / 3), (3000, 1.875e-4, 1 / 4), (1000, 1.875e-4, 1 / 12)]
        for row, values in zip(rows, expected):
            for printed, value in zip(row[2:], values):
                self.assertAlmostEqual(float(printed) / value, 1.0, places=5)
        self.assertIn("=== Sensitivity of i(V1) ===\ni(V1) = 0.00025\n", result.stdout)

    def test_sens_control_uses_the_operating_point_derivatives(self):
        # V(out) = 3 Rb / (Ra + Rb). At 1k and 2k its derivatives are
        # -2/3000 and 1/3000 V/ohm. ngspice-47 gives these for both forms.
        circuit = "t\nV1 in 0 3\nRa in out 1k\nRb out 0 2k\n"
        for request in (".sens v(out) dc", ".control\nSeNs v(out)\n.endc",
                        ".control\nrepeat 1\nsens v(out) DC\nend\n.endc"):
            with self.subTest(request=request):
                result, _ = self.run_deck(circuit + request + "\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertIn("=== Sensitivity of v(out) ===", result.stdout)
                resistances = {cols[0]: float(cols[3]) for line in result.stdout.splitlines()
                               if len(cols := line.split("\t")) == 5 and cols[1] == "resistance"}
                self.assertAlmostEqual(resistances["Ra"], -2 / 3000, places=9)
                self.assertAlmostEqual(resistances["Rb"], 1 / 3000, places=9)

    def test_ac_sensitivities_of_rc_voltage_and_source_current(self):
        # H = 1 / (1 + jwRC) and I(Vin) = -jwC * H at unit excitation.
        # Independent single-frequency ngspice-47 runs also give these
        # complex derivatives at 100, 200 and 300 Hz.
        r, c = 1000.0, 1e-6
        circuit = "t\nVin in 0 0 AC 1\nRpath in out 1k\nCload out 0 1u\n"
        for request in (".sens v(out) i(Vin) AC LIN 3 100 300",
                        ".control\nsens v(out) i(Vin) ac lin 3 100 300\n.endc"):
            with self.subTest(request=request):
                result, plots = self.run_deck(circuit + request + "\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertEqual(plots, [])
                self.assertNotIn("=== DC Operating Point ===", result.stdout)
                for output in ("v(out)", "i(Vin)"):
                    rows = self.ac_sensitivity_rows(result.stdout, output)
                    self.assertEqual({key[0] for key in rows}, {100., 200., 300.})
                    for f in (100., 200., 300.):
                        jw = 2j * math.pi * f
                        h = 1 / (1 + jw*r*c)
                        if output == "v(out)":
                            dr, dc, gain = -jw*c*h*h, -jw*r*h*h, h
                        else:
                            dr, dc, gain = (jw*c*h)**2, -jw*h*h, -jw*c*h
                        for name, par, expected in (("Rpath", "resistance", dr),
                                                    ("Cload", "capacitance", dc),
                                                    ("Vin", "ACMAG", gain),
                                                    ("Vin", "ACPHASE", 1j * math.pi/180 * gain)):
                            self.assertLess(abs(rows[f, name, par] - expected), 1e-5*abs(expected))

    @staticmethod
    def ac_sensitivity_rows(stdout, output):
        table = stdout.split("=== AC sensitivity of " + output + " ===\n", 1)[1].split("\n\n", 1)[0]
        rows = {}
        for line in table.splitlines()[1:]:
            columns = line.split("\t")
            if len(columns) == 6:
                f, name, parameter, _, real, imag = columns
                rows[float(f), name, parameter] = complex(float(real), float(imag))
        return rows

    def test_ac_sensitivity_uses_only_the_selected_source_for_acmag(self):
        # Current flows from 0 into out through Idrive, then through the
        # 2k resistor to Vin. Superposition isolates each source's gain.
        deck = ("t\nVbias in 0 DC 0 AC 1 90\nR1 in out 2k\nIdrive 0 out DC 0 AC 2m -30\n"
                ".sens v(out) ac oct 1 100 200\n.ac lin 1 400 400\n.print ac vr(out)\n.end\n")
        result, plots = self.run_deck(deck)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(plots, ["AC Analysis"])
        _, ac_rows = self.table(result.stdout, "AC Analysis Table")
        self.assertEqual([row[0] for row in ac_rows], [400.])
        rows = self.ac_sensitivity_rows(result.stdout, "v(out)")
        self.assertEqual({key[0] for key in rows}, {100., 200.})
        gain = 2000 * cmath.exp(-1j * math.pi / 6)
        self.assertLess(abs(rows[100, "Idrive", "ACMAG"] - gain), 1e-5 * abs(gain))
        self.assertLess(abs(rows[100, "Idrive", "ACPHASE"] - gain * .002j * math.pi/180), 1e-6)
        self.assertLess(abs(rows[100, "Vbias", "ACMAG"] - 1j), 1e-6)

    def test_ac_sensitivity_includes_diode_bias_change(self):
        # With a 1k series resistor H = 1/(1 + R*g), where g is the diode
        # conductance at the DC operating point. A normal ngspice-47 AC
        # run at 0.6399 and 0.6401 V gives dH/dVin = -0.69428 / V.
        deck = ("t\nVin in 0 DC .64 AC 1\nR1 in out 1k\nD1 out 0 md\n.model md D(IS=1p)\n"
                ".sens v(out) ac dec 1 100 100\n.end\n")
        result, _ = self.run_deck(deck)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        rows = self.ac_sensitivity_rows(result.stdout, "v(out)")
        self.assertLess(abs(rows[100, "Vin", "DC"] + 0.69428), 2e-4)

    def test_level3_sheet_resistance_matches_explicit_contacts(self):
        # ngspice-47 gives the same DC, AC, and noise with separate resistors.
        # The two square counts default independently to one.
        for kind, sign, card, instance, rd, rs in (
                ("nmos", 1, "RSH=75", "NRD=3.2 NRS=1.5", 240, 112.5),
                ("pmos", -1, "RSH=115", "", 115, 115),
                ("nmos", 1, "RD=85 RSH=140", "NRD=7 NRS=2.2", 85, 308),
                ("pmos", -1, "RS=85 RSH=140", "NRD=2.2 NRS=7", 308, 85),
                ("nmos", 1, "RSH=80", "NRD=3 NRS=0", 240, 0)):
            with self.subTest(card=card, instance=instance):
                def simulate(external):
                    d = "di" if external and rd else "d"
                    s = "si" if external and rs else "s"
                    resistors = (f"Rd d di {rd}\n" if d == "di" else "") + (f"Rs s si {rs}\n" if s == "si" else "")
                    result, _ = self.run_deck(
                        f"Level 3 contacts\nVd d 0 {sign*.16}\nVg g 0 {sign*1.06} AC 1\n"
                        f"Vs s 0 {sign*.04}\nVb b 0 {-sign*.11}\nHout out 0 Vd 1\n{resistors}"
                        f"M1 {d} g {s} b ch W=4.3u L=.8u {'' if external else instance}\n"
                        f".model ch {kind} LEVEL=3 VTO={sign*.55} KP=90u GAMMA=.42 PHI=.68 "
                        f"KAPPA=0 TOX=1u CGSO=320p CGDO=450p CGBO=120p {'' if external else card}\n"
                        f".options tnom=27 temp=27 reltol=1e-9\n.dc Vd {sign*.16} {sign*.16} .01\n"
                        ".print dc i(Vd)\n.ac lin 1 1g 1g\n.print ac ir(Vd) ii(Vd)\n"
                        ".noise v(out) Vg lin 1 1g 1g\n.end\n")
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    rows = [list(map(float, ln.split())) for ln in result.stdout.splitlines()
                            if re.match(r"^[\d.eE+-]+\t", ln)]
                    return rows[0][1], rows[1][1], rows[1][2], rows[2][1]

                expected = simulate(True)
                for actual, reference in zip(simulate(False), expected, strict=True):
                    self.assertAlmostEqual(actual, reference, delta=8e-6 * abs(reference))

    def test_level_three_body_effect_and_mobility_sensitivities(self):
        # Central differences of fresh ngspice-47 model cards with a 1e-5 step.
        # Setting KAPPA=0 isolates the body effect and mobility from length modulation.
        # A derived VTO changes with GAMMA, whereas an explicit VTO stays fixed.
        for kind, sign, temp, threshold, gamma, theta in (
                ("NMOS", 1, 27, "VTO=.6", (.19326941, .27070472), (.28873630, .89035339)),
                ("PMOS", -1, 27, "", (-1.11776597, .83002025), (-.77705136, 1.64541016)),
                ("NMOS", 1, 60, "", (.95961431, .69500934), (.72477444, 1.48164471))):
            with self.subTest(kind=kind, temp=temp, threshold=threshold):
                deck = (f"level 3 sensitivity\nVdd dd 0 {4*sign}\nRd dd d 1k\n"
                        f"Vg g 0 DC {1.6*sign} AC 1\nVb b 0 {-0.3*sign}\nM1 d g 0 b qm L=1u W=10u\n"
                        f".model qm {kind}(LEVEL=3 KAPPA=0 KP=100u TOX=30n NSUB=1e16 {threshold} "
                        f"PHI=.7 GAMMA=.5 THETA=.1)\n.options temp={temp} reltol=1e-9\n"
                        ".sens v(d)\n.sens v(d) ac lin 1 1000 1000\n.end\n")
                result, _ = self.run_deck(deck)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                dc = {row[1]: float(row[3]) for line in result.stdout.splitlines()
                      if (row := line.split("\t"))[0] == "M1"}
                ac = self.ac_sensitivity_rows(result.stdout, "v(d)")
                for param, (expected_dc, expected_ac) in (("GAMMA", gamma), ("THETA", theta)):
                    self.assertAlmostEqual(dc[param], expected_dc, delta=abs(expected_dc) * 1e-5)
                    self.assertLess(abs(ac[1000, "M1", param] - expected_ac), abs(expected_ac) * .002)

    def test_ac_sensitivity_preserves_each_sweep_and_names_invalid_output(self):
        circuit = "t\nV1 in 0 AC 1\nR1 in out 1k\nR2 out 0 1k\n"
        result, _ = self.run_deck(circuit + ".sens v(out) ac lin 1 10 10\n"
                                  ".sens i(V1) ac dec 1 100 1k\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        for name, frequencies in (("v(out)", {10.}), ("i(V1)", {100., 1000.})):
            rows = self.ac_sensitivity_rows(result.stdout, name)
            self.assertEqual({key[0] for key in rows}, frequencies)
        bad, _ = self.run_deck(circuit + ".sens v(missing) ac lin 1 10 10\n.end\n")
        self.assertEqual(bad.returncode, 1)
        self.assertIn("v(missing)", bad.stderr)

    def test_invalid_sensitivity_inside_a_control_loop_is_an_input_error(self):
        circuit = "t\nV1 out 0 AC 1\nR1 out 0 1k\n.control\n"
        for loop in ("repeat 1", "foreach p 1", "while 1"):
            with self.subTest(loop=loop):
                deck = circuit + loop + "\nrepeat 1\nsens v(out) ac lin 1 bad 10\nend\nend\n.endc\n.end\n"
                result, _ = self.run_deck(deck)
                self.assertEqual(result.returncode, 2, result.stdout + result.stderr)
                self.assertIn("Parse error", result.stderr)
                self.assertNotIn("=== DC Operating Point ===", result.stdout)

    def test_sens_names_a_parameter_of_value_zero(self):
        # VAF is 0 on a card that does not give it: no step relative to it
        result, plots = self.run_deck("t\nVcc vcc 0 12\nRb vcc b 1meg\nRc vcc c 2.2k\nQ1 c b 0 qm\n"
                                      ".model qm NPN IS=1e-15 BF=120\n.sens v(c)\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        line = [l for l in result.stdout.splitlines() if l.startswith("Not computed (the value is 0):")]
        self.assertEqual(len(line), 1, result.stdout)
        self.assertIn(" Q1:VAF", line[0])

    def test_sens_names_a_parameter_that_takes_no_step(self):
        # The count of fins of a FinFET is an integer: no row, and the other
        # rows are printed
        result, plots = self.run_deck("t\nVdd vdd 0 5\nVg g 0 3\nRd vdd d 1k\nM1 d g 0 0 fm W=10u L=1u\n"
                                      ".model fm NMOS LEVEL=12\n.sens v(d)\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("Not computed (the device takes no step of the value): M1:NFIN\n", result.stdout)
        self.assertIn("\nRd\tresistance\t1000\t", result.stdout)

    def test_sens_fails_for_an_output_the_circuit_does_not_have(self):
        result, plots = self.run_deck("t\nV1 a 0 1\nR1 a b 1k\nR2 b 0 1k\n.sens v(nowhere)\n.end\n")
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertNotIn("=== Sensitivity", result.stdout)
        self.assertIn("v(nowhere)", result.stderr)

    def test_pole_zero_ports_compute_the_lead_network(self):
        # H(s)=(1+s*2ms)/(3+s*2ms). Both roots are finite and distinct.
        result, _ = self.run_deck(
            "lead network\nRtop in out 2k\nCff in out 1u\nRbot out 0 1k\n"
            ".pz in 0 out 0 vol pz\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertNotIn("=== DC Operating Point ===", result.stdout)
        self.assertIn("DC Gain: 3.333333e-01", result.stdout)
        self.assertRegex(result.stdout, r"(?s)Poles .*?1\s+-1.500000e\+03")
        self.assertRegex(result.stdout, r"(?s)Zeros .*?1\s+-5.000000e\+02")

    def test_pole_zero_keeps_each_directive_and_control_loop_request(self):
        # The two RC outputs have the same two natural poles. Changing the
        # observed branch changes which pole is cancelled by a zero. The
        # lines of the netlist follow the .CONTROL block.
        result, _ = self.run_deck(
            "two outputs\nR1 in a 1k\nC1 a 0 1u\nR2 in b 2k\nC2 b 0 1u\n"
            ".pz in 0 a 0 vol zer\n.pz in 0 b 0 vol zer\n"
            ".control\nrepeat 2\npz in 0 a 0 vol zer\nend\n.endc\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        blocks = result.stdout.split("Pole-Zero Analysis Results")[1:]
        self.assertEqual(len(blocks), 4, result.stdout + result.stderr)
        expected = (-500.0, -500.0, -500.0, -1000.0)
        for block, zero in zip(blocks, expected):
            match = re.search(r"Zeros \(s-plane\):.*?^\s*1\s+(\S+)", block, re.MULTILINE | re.DOTALL)
            self.assertIsNotNone(match, block)
            self.assertAlmostEqual(float(match[1]), zero)
            self.assertNotIn("Poles (s-plane)", block)

    def test_control_pole_zero_uses_only_the_selected_branch(self):
        # A current input at the output sees R/(1+sRC). With R=2k and
        # C=1u the only pole is -500/s. The other branch must never run.
        result, plots = self.run_deck(
            "selected port\nR1 out 0 2k\nC1 out 0 1u\n"
            ".control\nif 0\npz malformed\nelse\npz out 0 out 0 cur pol\n"
            "end\n.endc\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(result.stdout.count("Pole-Zero Analysis Results"), 1)
        self.assertRegex(result.stdout, r"(?s)Poles .*?1\s+-5.000000e\+02")
        self.assertIn("DC Gain: 2.000000e+03", result.stdout)
        self.assertNotIn("DC Operating Point", plots)

    def test_print_after_control_pole_zero_does_not_select_the_previous_dc_table(self):
        for command in ("pz out 0 Vin pol", "repeat 2\npz out 0 Vin pol\nend"):
            with self.subTest(command=command):
                result, _ = self.run_deck(
                    "print target\nVin in 0 0\nR1 in out 1k\nC1 out 0 1u\n"
                    ".control\ndc Vin 0 1 1\n" + command + "\nprint v(out)\n.endc\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertIn("Pole-Zero Analysis Results", result.stdout)
                self.assertNotIn("DC Sweep Table", result.stdout)

    def test_pole_zero_preserves_errors_from_earlier_requests_and_control(self):
        for commands, code, message in (
            (".pz missing 0 V1 pol\n.pz out 0 V1 pol", 1, "missing"),
            (".control\nrepeat 2\npz in 0 out 0 vol bad\nend\n.endc", 2, "analysis type"),
        ):
            with self.subTest(commands=commands):
                result, _ = self.run_deck("invalid request\nV1 in 0 0\nR1 in out 1k\n"
                                          "C1 out 0 1u\n" + commands + "\n.end\n")
                self.assertEqual(result.returncode, code, result.stdout + result.stderr)
                self.assertIn(message, result.stderr)
                self.assertNotIn("Pole-Zero Analysis Results", result.stdout)

    def test_pole_zero_three_storage_ladder_and_buffered_rlc(self):
        # The uniform RC ladder with a fixed input and an open output has
        # eigenvalues -2*(1-cos((2k-1)*pi/7))/(RC). The buffered RLC
        # transfer is the product of a series RLC and one RC low-pass.
        circuits = (
            ("R1 in a 1k\nR2 a b 1k\nR3 b out 1k\n"
             "C1 a 0 1u\nC2 b 0 1u\nC3 out 0 1u",
             [-2000 * (1 - math.cos((2 * k - 1) * math.pi / 7)) for k in (1, 2, 3)]),
            ("R1 in a 100\nL1 a mid 100m\nC1 mid 0 1u\n"
             "E1 buf 0 mid 0 1\nR2 buf out 4k\nC2 out 0 1u",
             [-250, complex(-500, math.sqrt(9750000)), complex(-500, -math.sqrt(9750000))]),
        )
        for network, expected in circuits:
            with self.subTest(network=network):
                result, _ = self.run_deck("three storage elements\n" + network +
                                          "\n.pz in 0 out 0 vol pz\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertIn("DC Gain: 1.000000e+00", result.stdout)
                self.assertNotIn("Zeros (s-plane)", result.stdout)
                roots = [complex(float(re_part), float(im_part)) for re_part, im_part in
                         re.findall(r"^\s*\d+\s+([-+\d.eE]+)\s+([-+\d.eE]+)\s+", result.stdout, re.M)]
                self.assertEqual(len(roots), len(expected), result.stdout)
                for root in expected:
                    match = min(roots, key=lambda z: abs(z - root))
                    self.assertLess(abs(match - root), 2e-6 * abs(root))
                    roots.remove(match)

    def test_finfet_poles_and_zeros_follow_the_biased_channel(self):
        # With the gate driven, H(s)=(s*Cgd-gm)/(1/R+gds+s*(Cl+Cgd)).
        # Reversing a saturated channel gives -gm at the gate and +gm at the drain.
        # The current of the reference manual, with Weff = 2*40n+7n, SS = 70m
        # for both polarities, and its derivatives by central differences.
        def current(vgs, vds):
            scale = 2 * .07 / math.log(10)
            source, drain = (scale * math.log1p(math.exp(v / scale)) for v in (vgs - .4, vgs - .4 - vds))
            velocity = .03 / (2 * .8e-6) * (source**2 - drain**2) / source
            return 3.9 * 8.854187817e-12 / 1e-9 * 87e-9 * source * velocity / (1 + velocity / 1e5)

        step = 1e-5
        gm = (current(.75 + step, .8) - current(.75 - step, .8)) / (2 * step)
        gds = (current(.75, .8 + step) - current(.75, .8 - step)) / (2 * step)
        for sign, model in ((1, "nmos"), (-1, "pmos")):
            for reverse in (False, True):
                with self.subTest(model=model, reverse=reverse):
                    d, s = (0, .8 * sign) if reverse else (.8 * sign, 0)
                    direction = -1 if reverse else 1
                    supply = d + 2000 * (sign * direction * current(.75, .8) + 1e-12 * (d - s))
                    gate = direction * gm
                    channel = gds + (gm if reverse else 0) + 1e-12
                    result, _ = self.run_deck(
                        f"FinFET transfer\nVdd supply 0 {supply:.17g}\nRd supply d 2k\nVs s 0 {s}\n"
                        f"Vb bias 0 {.75 * sign}\nRg bias g 1k\nM1 d g s ch L=.8u\n"
                        f".model ch {model} level=12 vth={.4 * sign} u0=.03 nfin=1 hfin=40n "
                        "tfin=7n vsat=1e5 ss=.07 tox=1n dibl=0 cgs=.4p cgd=.2p\nCl d 0 2p\n.pz g 0 d 0 vol pz\n.end\n")
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    roots = re.findall(r"^\s*\d+\s+([-+\d.eE]+)\s+([-+\d.eE]+)\s+", result.stdout, re.M)
                    self.assertEqual(len(roots), 2)
                    for (real, imag), expected in zip(roots, (-(1 / 2000 + channel) / 2.2e-12, gate / .2e-12)):
                        self.assertAlmostEqual(float(real) / expected, 1, delta=1e-5)
                        self.assertEqual(float(imag), 0)
                    gain = re.search(r"DC Gain: (\S+)", result.stdout)
                    self.assertIsNotNone(gain)
                    self.assertAlmostEqual(float(gain[1]) / (-gate / (1 / 2000 + channel)), 1, delta=1e-5)

    def test_jfet_doping_tail_sets_dc_current_and_ac_derivatives(self):
        # ngspice-47 drain supply current and the two derivatives of terminal
        # current, measured by driving the gate or the drain with a 1 V AC source.
        for model, vd, vg, vs, b, temp, current, gm, gds in (
                ("NJF", .15, -.6, 0, 0, 27, -2.82879048e-5, 4.26531686e-5, 1.67944287e-4),
                ("PJF", 0, .6, -.15, .55, 70, -2.69155423e-5, -2.93564015e-5, 1.94538121e-4),
                ("NJF", 2, -1, 0, 1.25, 70, -8.47825933e-5, 1.79041008e-4, 8.31202844e-7),
                ("PJF", -1, 1, 0, 0, 27, 3.60714306e-5, 1.08214285e-4, 3.57143857e-7)):
            for drive_gate, derivative in ((True, gm), (False, gds)):
                with self.subTest(model=model, b=b, temp=temp, drive_gate=drive_gate):
                    result, _ = self.run_deck(
                        f"JFET doping tail\nVd d 0 DC {vd} AC {int(not drive_gate)}\n"
                        f"Vg g 0 DC {vg} AC {int(drive_gate)}\nVs s 0 {vs}\nJ1 d g s jm\n"
                        f".model jm {model}(VTO=-2 PB=.8 BETA=100u B={b} LAMBDA=.01 VTOTC=.002 BEX=-1.2)\n"
                        f".options temp={temp} reltol=1e-8\n.op\n.ac lin 1 1 1\n.print ac ir(Vd)\n.end\n")
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    match = re.search(r"^I\(Vd\) = (\S+)", result.stdout, re.M)
                    self.assertIsNotNone(match, result.stdout)
                    self.assertAlmostEqual(float(match[1]) / current, 1, delta=6e-6)
                    _, rows = self.table(result.stdout, "AC Analysis Table")
                    self.assertAlmostEqual(-rows[0][1] / derivative, 1, delta=6e-6)

    def test_jfet_gate_ramp_transfers_each_junction_charge(self):
        # With both channel ends held at zero, the diffusion currents
        # integrate to the changes of the two gate junction charges.
        # For grading 1/2, Q/C0 = 2*v/(1+sqrt(1-v/PB)) below the knee.
        pb, fc = .8, .32
        knee = fc * pb
        base = math.sqrt(1 - fc)
        start = -.85
        stop = .58
        delta = (2*knee/(1 + base) - 2*start/(1 + math.sqrt(1 - start/pb))
                 + (stop - knee)/base * (1 + (stop - knee)/(4*(pb - knee))))
        for kind, sign in (("njf", 1), ("pjf", -1)):
            with self.subTest(kind=kind):
                result, _ = self.run_deck(
                    f"JFET gate ramp\nVg g 0 PWL(0 {sign*start} 20n {sign*start} "
                    f"40n {sign*stop} 80n {sign*stop})\nVd d 0 0\nVs s 0 0\nJ1 d g s ch 2.4\n"
                    f".model ch {kind} VTO=-2 BETA=.0001 IS=1e-30 CGD=21p CGS=37p PB={pb} FC={fc}\n"
                    ".options temp=27 tnom=27 reltol=1e-10 method=be\n.tran 4n 70n 0 4n\n"
                    ".meas tran qd integ i(Vd) from=10n to=60n\n"
                    ".meas tran qs integ i(Vs) from=10n to=60n\n"
                    ".meas tran qg integ i(Vg) from=10n to=60n\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                for name, cap in (("qd", 21e-12), ("qs", 37e-12), ("qg", -58e-12)):
                    value = re.search(rf"^{name}\s*=\s*(\S+)", result.stdout, re.M)
                    self.assertIsNotNone(value, result.stdout)
                    expected = sign * 2.4 * cap * delta
                    self.assertAlmostEqual(float(value[1]), expected, delta=5e-6 * abs(expected))

    def test_jfet_pole_zero_uses_the_dc_bias_for_both_polarities(self):
        # Saturated common-source stage, lambda=0. With an ideal gate drive,
        # H(s) = (s*Cgd-gm)/(1/Rload+s*(Cload+Cgd)), neglecting the
        # gate leakage. ngspice-47 agrees within the leakage correction.
        for model, sign in (("NJF", 1), ("PJF", -1)):
            for bias in (0.5, 1.0):
                with self.subTest(model=model, bias=bias):
                    overdrive = 2 - bias
                    gm = 2e-3 * overdrive
                    drain = 5 - overdrive**2
                    cgd = 10e-12 / math.sqrt(1 + bias + drain)
                    result, _ = self.run_deck(
                        f"JFET common-source\nVdd supply 0 {sign*5}\nVbias bias 0 {-sign*bias}\n"
                        f"Rbias bias gate 1meg\nRload supply drain 1k\nJ1 drain gate 0 jf\n"
                        f".model jf {model}(vto=-2 beta=1m lambda=0 is=1e-15 cgs=4p cgd=10p pb=1)\n"
                        "Cload drain 0 1n\n.pz gate 0 drain 0 vol pz\n.end\n")
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    sections = result.stdout.split("Zeros (s-plane):")
                    self.assertEqual(len(sections), 2, result.stdout)
                    for section, value in zip(sections, (-1e-3 / (1e-9 + cgd), gm / cgd)):
                        roots = re.findall(r"^\s*\d+\s+([-+\d.eE]+)\s+([-+\d.eE]+)\s+", section, re.M)
                        self.assertEqual(len(roots), 1, section)
                        self.assertAlmostEqual(float(roots[0][0]) / value, 1, delta=3e-5)
                        self.assertEqual(float(roots[0][1]), 0)
                    gain = re.search(r"DC Gain: (\S+)", result.stdout)
                    self.assertIsNotNone(gain, result.stdout)
                    self.assertAlmostEqual(float(gain[1]) / (-1000 * gm), 1, delta=3e-5)

    def test_statz_parallel_channel_and_flicker_noise(self):
        # ngspice-47. AREA scales the channel current of one copy, and
        # independent copies add their flicker powers even when AF differs from one.
        for sign, vg, vd, vs, area, copies, af, refs in (
                (1, -.87, 1.31, .04, .4, 2, 1.4, (-.001897496949, -.003052671336, 5.908171918e-12)),
                (-1, -1.13, -.62, .03, 2.3, .5, .7, (-.003725674266, .004228477771, 1.444766151e-11)),
                (1, -.87, 1.31, .04, 1, 0, 1, (0, 0, 0))):
            with self.subTest(sign=sign):
                kind = "NMF" if sign > 0 else "PMF"
                result, _ = self.run_deck(
                    f"Statz parallel noise\nVd d 0 {sign*vd}\nVg g 0 {sign*vg} AC 1\nVs s 0 {sign*vs}\n"
                    f"Hout out 0 Vd 1\nZ1 d g s ch AREA={area} M={copies}\n.model ch {kind} "
                    f"BETA=.0025 B=.3 ALPHA=2 LAMBDA=.05 KF=1e-17 AF={af}\n"
                    f".options gmin=1e-17\n.dc Vd {sign*vd} {sign*vd} 1\n.print dc i(Vd)\n"
                    ".ac lin 1 1k 1k\n.print ac ir(Vd)\n.noise v(out) Vg lin 1 1k 1k\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                values = [float(line.split()[1]) for line in result.stdout.splitlines()
                          if re.match(r"^[\d.eE+-]+\t", line)]
                for actual, expected in zip(values, refs, strict=True):
                    self.assertAlmostEqual(actual, expected, delta=abs(expected) * 1e-5)

    def test_statz_gate_capacitances_scale_with_area_and_copies(self):
        # A scaled pair of CGS and CGD on one device has the same gate
        # response as AREA times M unit pairs. Check AC and both pulse edges.
        def gate_response(area, copies, cap_scale):
            result, _ = self.run_deck(
                "Statz gate geometry\nVdrive in 0 .65 AC 1 PULSE(.65 .19 60p 110p 110p 280p 1n)\n"
                "Rg in g 1430\nVd d 0 -.55\nX1 d g 0 cell\n.subckt cell d g s\n"
                f"Z1 d g s ch AREA={area} M={copies}\n.model ch PMF BETA={.001*cap_scale} "
                f"CGS={.21e-12*cap_scale} CGD={.35e-12*cap_scale}\n.ends cell\n"
                ".options temp=75 gmin=0 reltol=1e-8\n.ac lin 1 1g 1g\n.print ac vr(g) vi(g)\n"
                ".tran 2p 960p 0 2p\n.meas tran rise find v(g) at=190p\n"
                ".meas tran fall find v(g) at=515p\n.end\n")
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            ac = next(line for line in result.stdout.splitlines() if re.match(r"^[\d.eE+-]+\t", line))
            return ([float(x) for x in ac.split()[1:]]
                    + [float(re.search(rf"^{name}\s*=\s*(\S+)", result.stdout, re.M)[1]) for name in ("rise", "fall")])
        response = gate_response(2.3, 2, 1)
        reference = gate_response(1, 1, 4.6)
        for actual, expected in zip(response, reference, strict=True):
            self.assertAlmostEqual(actual, expected, delta=2e-6)

    def test_statz_gate_capacitances_follow_the_bias(self):
        # ngspice-47 AC at 1 MHz: the currents of the source and the drain
        # over omega are CGS and CGD of Statz's gate charge at the bias, below
        # the threshold, above the 0.5 V limit and with VDS reversed.
        for sign, vg, vd, extra, area, copies, cgs, cgd in (
                (1, -0.5, 3, "", 1, 1, 1.02261034e-12, 4.05871989e-13),
                (1, 0, 0.1, "", 1, 1, 1.08230198e-12, 8.86428085e-13),
                (1, -2.5, 2, "", 1, 1, 2.34530160e-14, 3.92190943e-13),
                (1, 0.6, 1, "", 1, 1, 2.00075742e-12, 5.18699054e-13),
                (1, -0.2, -1.5, "", 1, 1, 4.59389474e-13, 2.06137616e-12),
                (-1, -0.5, 3, "", 2.3, 1, 2.35200378e-12, 9.33505575e-13),
                (-1, 0.3, 0.4, "", 0.4, 2, 1.31394555e-12, 5.98459461e-13),
                (1, -1, 0, "CGS=0", 1, 1, 2.00000000e-13, 2.00000000e-13)):
            with self.subTest(sign=sign, vg=vg, vd=vd):
                result, _ = self.run_deck(
                    f"Statz gate charge\nVg g 0 {sign*vg} AC 1\nVd d 0 {sign*vd}\nVs s 0 0\n"
                    f"Z1 d g s zm AREA={area} M={copies}\n.model zm {'NMF' if sign > 0 else 'PMF'} BETA=1m "
                    f"LAMBDA=.02 IS=0 PB=.8 ALPHA=1.7 VTO=-1.8 CGD=.4p {extra or 'CGS=1.3p'}\n"
                    ".ac lin 1 1meg 1meg\n.print ac ii(Vs) ii(Vd) ii(Vg)\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                _, rows = self.table(result.stdout, "AC Analysis Table")
                omega = 2e6 * math.pi
                for actual, expected in zip(rows[0][1:], (cgs, cgd, -cgs - cgd), strict=True):
                    self.assertAlmostEqual(actual / omega / expected, 1, delta=1e-5)

    def test_statz_gate_charge_in_the_transient(self):
        # ngspice-47 with GEAR and steps of 0.5 ps. A pass transistor whose
        # drain voltage changes its sign, and a P-channel inverter stage.
        card = "BETA=2m LAMBDA=.02 ALPHA=1.7 B=.3 VTO=-1.8 PB=.8 CGS=1.3p CGD=.4p"
        for circuit, points in (
                (f"Vin a 0 SIN(0 .8 300meg)\nRa a d 200\nVg gg 0 PULSE(-3 .2 1n .1n .1n 3n 10n)\n"
                 f"Rg gg g 800\nZ1 d g b zm\nRb b 0 400\nCb b 0 .5p\n.model zm NMF {card}\n",
                 {"1.2n": (-1.794890, .987371, .109932), "2n": (-1.030582, -.159402, .104171),
                  "3.5n": (.068355, .163122, .111148), "4.3n": (-.323455, .212316, -.017267),
                  "5n": (-1.850241, -.089829, -.347788)}),
                (f"Vdd b 0 -5\nRd b d 1.2k\nVin in 0 PULSE(2.5 -.3 .5n .2n .2n 3n 10n)\nRg in g 500\n"
                 f"Z1 d g 0 zm\nCl d 0 .2p\n.model zm PMF {card}\n",
                 {"1.2n": (.706854, -4.868690, -5), "2n": (.351091, -2.924400, -5),
                  "3.5n": (.005904, -.941453, -5), "4.3n": (1.084091, -1.292460, -5),
                  "5n": (1.726676, -3.146363, -5)})):
            for method in ("trap", "gear"):
                with self.subTest(method=method, circuit=circuit):
                    measures = "".join(f".meas tran {node}{i} find v({node}) at={at}\n"
                                       for i, at in enumerate(points) for node in "gdb")
                    result, _ = self.run_deck(f"Statz gate charge\n{circuit}.options method={method}\n"
                                              f".tran 2p 5.1n 0 2p\n{measures}.end\n")
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    for i, expected in enumerate(points.values()):
                        for node, value in zip("gdb", expected, strict=True):
                            actual = re.search(rf"^{node}{i}\s*=\s*(\S+)", result.stdout, re.M | re.I)
                            self.assertIsNotNone(actual, result.stdout)
                            self.assertAlmostEqual(float(actual[1]), value, delta=1e-3)

    def test_statz_gate_potential_must_exceed_the_limit_of_the_charge(self):
        result, _ = self.run_deck("t\nVd d 0 1\nZ1 d 0 0 zm\n.model zm NMF PB=.5 CGS=1p\n.op\n.end\n")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("PB must be finite and above 0.5 V", result.stdout + result.stderr)

    def monte_carlo(self, text, code=0):
        """The program's result, the rows of the table of statistics by their
        names, and the columns of the CSV file with a number or None per run."""
        result, _ = self.run_deck(text)
        self.assertEqual(result.returncode, code, result.stdout + result.stderr)
        table, columns = {}, {}
        if "=== Monte Carlo Analysis ===" in result.stdout:
            lines = result.stdout.split("=== Monte Carlo Analysis ===\n")[1].splitlines()
            self.assertEqual(lines[1].split("\t"),
                             ["Quantity", "Runs", "Mean", "Std dev", "Min", "5 %", "Median", "95 %", "Max"])
            for line in lines[2:]:
                name, count, *numbers = line.split("\t")
                table[name] = [int(count)] + [float(v) for v in numbers]
            columns = self.monte_carlo_csv("circuit_mc.csv")
        return result, table, columns

    def monte_carlo_csv(self, name):
        with (self.directory / name).open() as f:
            head, *rows = csv.reader(line for line in f if not line.startswith("#"))
        columns = {title: [float(row[k]) if row[k] else None for row in rows] for k, title in enumerate(head)}
        self.assertEqual(columns.pop("run"), [k + 1 for k in range(len(rows))])
        return columns

    def test_mc_draws_the_distributions_of_the_functions(self):
        # 1 A through each resistor: V is its value. gauss and agauss have the
        # standard deviation of the variation over sigma, unif and aunif are
        # uniform within it (standard deviation variation / sqrt(3)), and limit
        # is at one end or the other; ngspice-47 draws the same (400 resets
        # each, 2026-12-24). The bounds are 5 standard errors.
        functions = {"g": ("gauss(1k,0.1,2)", 50, None), "ag": ("agauss(1k,100,2)", 50, None),
                     "u": ("unif(1k,0.1)", 100 / math.sqrt(3), 100), "au": ("aunif(1k,100)", 100 / math.sqrt(3), 100),
                     "l": ("limit(1k,100)", 100, 100)}
        deck = "t\n" + "".join(f"I{n} 0 {n} 1\nR{n} {n} 0 {{{call}}}\n" for n, (call, _, _) in functions.items())
        runs = 2000
        result, table, columns = self.monte_carlo(f"{deck}.op\n.mc {runs} dc seed=7\n.end\n")
        self.assertIn(f"Runs: {runs}, failed: 0, seed: 7\n", result.stdout)
        for name, (_, deviation, reach) in functions.items():
            with self.subTest(function=name):
                self.assertIn(f"V({name}) = 1000 V\n", result.stdout)  # the nominal run
                values = columns[f"v({name})"]
                self.assertEqual(len(values), runs)
                self.assertAlmostEqual(statistics.mean(values), 1000, delta=5 * deviation / math.sqrt(runs))
                self.assertAlmostEqual(statistics.stdev(values), deviation, delta=5 * deviation / math.sqrt(2 * runs))
                count, mean, stdev, low, p5, median, p95, high = table[f"v({name})"]
                self.assertEqual(count, runs)
                for printed, value in ((mean, statistics.mean(values)), (stdev, statistics.stdev(values)),
                                       (low, min(values)), (median, statistics.median(values)), (high, max(values))):
                    self.assertAlmostEqual(printed, value, delta=1e-5 * abs(value))
                self.assertLessEqual(sum(v < p5 * (1 - 1e-5) for v in values), 0.05 * runs)
                self.assertLessEqual(sum(v > p95 * (1 + 1e-5) for v in values), 0.05 * runs)
                if reach:
                    self.assertLessEqual(max(abs(v - 1000) for v in values), reach + 1e-6)
                if name == "l":
                    self.assertEqual({round(abs(v - 1000), 6) for v in values}, {100})
        # The same seed gives the same runs, another one others
        self.assertEqual(self.monte_carlo(f"{deck}.op\n.mc 20 dc seed=7\n.end\n")[2]["v(g)"], columns["v(g)"][:20])
        self.assertNotEqual(self.monte_carlo(f"{deck}.op\n.mc 20 dc seed=8\n.end\n")[2]["v(g)"], columns["v(g)"][:20])

    def test_monte_carlo_runs_have_noise_of_their_own(self):
        # A sample of white noise of 10 mV on 1 V, and a random level of 0 to 2 V,
        # over the runs. The bounds are 5 standard errors.
        runs = 400
        deck = ("t\nV1 a 0 DC 1 TRNOISE(10m 1n)\nR1 a 0 1k\nI1 0 b TRRANDOM(1 20n 0 1m 1m)\nR2 b 0 1k\n"
                ".tran 1n 10n\n.meas tran noise find v(a) at=5n\n.meas tran level find v(b) at=5n\n")
        _, _, columns = self.monte_carlo(f"{deck}.mc {runs} tran seed=5\n.end\n")
        for name, mean, deviation in (("noise", 1, 0.01), ("level", 1, 1 / math.sqrt(3))):
            with self.subTest(measure=name):
                values = columns[name]
                self.assertEqual(len(set(values)), runs)
                self.assertAlmostEqual(statistics.mean(values), mean, delta=5 * deviation / math.sqrt(runs))
                self.assertAlmostEqual(statistics.stdev(values), deviation, delta=5 * deviation / math.sqrt(2 * runs))
        self.assertEqual(self.monte_carlo(f"{deck}.mc 20 tran seed=5\n.end\n")[2]["noise"], columns["noise"][:20])

    def test_a_parameter_alone_stands_for_its_value(self):
        # R1 a 0 rv for R1 a 0 {rv}: ngspice-47 gives the same values
        nmos = ".model nch nmos level=1 vto=0.7 kp=100u\n"
        cases = {
            "resistor": (".param rv=2k\nV1 a 0 1\nR1 a 0 rv\n", "I(V1)", -0.5e-3),
            "the parameter before the model": (".param rm=2k\nV1 a 0 1\nR1 a 0 rm\n.model rm r(r=500)\n", "I(V1)", -0.5e-3),
            "by name and TC": (".param rv=1k t1=1m t2=0\nV1 a 0 1\nR1 a 0 r=rv tc=t1 t2\n.temp 127\n", "I(V1)", -1e-3 / 1.1),
            "DC value": (".param vdd=2\nV1 a 0 vdd\nR1 a 0 1k\n", "V(a)", 2),
            "DC value by name": (".param Vdd=2\nV1 a 0 DC vDD AC 1\nR1 a 0 1k\n", "V(a)", 2),
            "current": (".param i0=2m\nI1 0 a i0\nR1 a 0 1k\n", "V(a)", 2),
            "waveform": (".param v0=0.5 tr=1n\nV1 a 0 pulse(v0 2 0 tr,tr 1u 2u)\nR1 a 0 1k\n", "V(a)", 0.5),
            "gain of E": (".param k=3\nV1 a 0 1\nE1 b 0 a 0 k\nR1 b 0 1k\n", "V(b)", 3),
            "gain of G": (".param g=3m\nV1 a 0 1\nG1 0 b a 0 g m=2\nR1 b 0 1k\n", "V(b)", 6),
            "gain of F": (".param k=3\nV1 a 0 1\nR2 a 0 1k\nF1 0 b V1 k\nR1 b 0 1k\n", "V(b)", -3),
            "expression of E": (".param k=3\nV1 a 0 1\nE1 b 0 VALUE={v(a)* k }\nR1 b 0 1k\n", "V(b)", 3),
            "transistor": (".param wn=2u lmin=1u\nV1 a 0 1.5\nM1 a a 0 0 nch W=wn L = lmin\n" + nmos, "I(V1)", -64e-6),
            "model": (".param v=0.5\nV1 a 0 1.5\nM1 a a 0 0 n1 W=1u L=1u\n.model n1 nmos (vto=v kp=1e-4)\n", "I(V1)", -50e-6),
            "subcircuit": (".param r=2k\nV1 a 0 1\nX1 a 0 s rr=r\n.subckt s a b rr=1k\nR1 a b rr\n.ends\n", "I(V1)", -0.5e-3),
            "default of a subcircuit": (".param r=2k\nV1 a 0 1\nX1 a 0 s\n.subckt s a b rr=r\nR1 a b rr\n.ends\n", "I(V1)", -0.5e-3),
            "own parameter first": (".param r=4k\nV1 a 0 1\nX1 a 0 s\n.subckt s a b r=2k\nR1 a b r\n.ends\n", "I(V1)", -0.5e-3),
            "own .param": ("V1 a 0 1\nX1 a 0 s\n.subckt s a b\nR1 a b rx\n.param rx=2k\n.ends\n", "I(V1)", -0.5e-3),
            "function on .param": (".param f(x, y)='x*y'\nV1 a 0 {f(2,3)}\nR1 a 0 1k\n", "V(a)", 6),
        }
        for name, (deck, signal, value) in cases.items():
            with self.subTest(form=name):
                result, _ = self.run_deck(f"t\n{deck}.op\n.end\n")
                self.assertEqual(result.returncode, 0, result.stderr)
                found = re.search(rf"^{re.escape(signal)} = (\S+)", result.stdout, re.M | re.I)
                self.assertIsNotNone(found, result.stdout)
                self.assertAlmostEqual(float(found.group(1)), value, delta=2e-6 * abs(value))

    def test_what_is_no_parameter_alone_stays_as_written(self):
        # A node and a model may have the name of a parameter; ac is a keyword; an
        # expression needs its braces, and the values of the directives do too
        result, _ = self.run_deck("t\n.param a=5 nch=3 ac=2\nV1 a 0 1.5 ac\nM1 a a 0 0 nch W=1u L=1u\n"
                                  ".model nch nmos level=1 vto=0.5 kp=1e-4\n.op\n.end\n")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("V(a) = 1.5 V", result.stdout)
        for line in ("R1 a 0 2*r", "R1 a 0 1k tc1=foo", "R1 a 0 1k\n.tran 1n r"):
            with self.subTest(line=line):
                result, _ = self.run_deck(f"t\n.param r=1k\nV1 a 0 1\n{line}\n.op\n.end\n")
                self.assertNotEqual(result.returncode, 0)
                self.assertRegex(result.stderr, r"line [45]: .*Invalid number format")

    def test_print_at_the_operating_point(self):
        # The signals of the netlist belong to every operating point, those of a
        # print command to the op before it
        result, _ = self.run_deck(
            "t\nV1 a 0 2\nR1 a b 1k\nR2 b 0 1k\nM1 a b 0 0 n W=1u L=1u\n.model n nmos level=1 vto=0.5 kp=1m\n"
            ".print op i(R1) par('v(a)*i(R1)') @m1[gm] v(nowhere)\n"
            ".control\nop\nprint v(b)\nalter R2=3k\nop\nprint op v(a,b)\n.endc\n.end\n")
        self.assertEqual(result.returncode, 0, result.stderr)
        tables = result.stdout.split("=== Operating Point Values ===\n")[1:]
        values = [dict(line.split(" = ") for line in table.split("\n\n")[0].strip().splitlines()) for table in tables]
        self.assertEqual(values, [
            {"i(R1)": "0.001", "par('v(a)*i(R1)')": "0.002", "@m1[gm]": "0.0005", "v(b)": "1"},
            {"i(R1)": "0.0005", "par('v(a)*i(R1)')": "0.001", "@m1[gm]": "0.001", "v(a,b)": "0.5"}])
        self.assertIn(".PRINT OP v(nowhere): no such node", result.stderr)

    def test_print_all(self):
        # Every node voltage and branch current, without the probe of I(R1)
        result, _ = self.run_deck("t\nV1 a 0 2 AC 1\nR1 a b 1k\nR2 b 0 1k\n.dc V1 0 2 2\n.ac lin 1 1 1\n.print dc all\n"
                                  ".print ac all\n.print tran i(R1)\n.end\n")
        self.assertEqual(result.returncode, 0, result.stderr)
        head, *rows = result.stdout.split("=== DC Sweep Table ===\n")[1].split("\n\n")[0].splitlines()
        self.assertEqual(head.split("\t")[:4], ["V1", "v(a)", "v(b)", "i(V1)"])
        self.assertEqual(rows[1].split("\t")[:4], ["2", "2", "1", "-0.001"])
        self.assertIn("v(a)_real\tv(a)_imag\tv(b)_real\tv(b)_imag\ti(V1)_real", result.stdout)

    def test_print_noise(self):
        # The table of .NOISE stands with or without the line
        deck = "t\nV1 a 0 AC 1\nR1 a b 1k\nC1 b 0 1n\n.noise v(b) V1 lin 1 1k 1k\n"
        without, _ = self.run_deck(f"{deck}.end\n")
        result, _ = self.run_deck(f"{deck}.print noise onoise_spectrum INOISE v(b)\n.end\n")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout, without.stdout)
        self.assertIn("Line 6: .PRINT NOISE v(b): .NOISE gives onoise and inoise; left out", result.stderr)
        self.assertNotIn("INOISE:", result.stderr)

    def test_pwl_points_from_a_file(self):
        # A path starts at the file that has the line, as that of .INCLUDE
        (self.directory / "sub").mkdir()
        (self.directory / "w.txt").write_text("* time, value\n0, 0\r\n1m 2\n# end\n2m,1\n")
        (self.directory / "sub" / "v 2.txt").write_text("0 5 1m 7")
        (self.directory / "sub" / "part.inc").write_text('I1 0 c PWL FILE="v 2.txt"\nR3 c 0 1\n')
        result, _ = self.run_deck("t\nV1 a 0 DC 3 PWL(file=w.txt) TD=1m\nR1 a 0 1\n.include sub/part.inc\n.tran 0.5m 3m\n"
                                  ".meas tran up find v(a) at=1.5m\n.meas tran top find v(a) at=2m\n"
                                  ".meas tran last find v(a) at=3m\n.meas tran c find v(c) at=0.5m\n.end\n")
        self.assertEqual(result.returncode, 0, result.stderr)
        for name, value in (("up", "1"), ("top", "2"), ("last", "1"), ("c", "6")):
            self.assertRegex(result.stdout, rf"(?m)^{name} = {value}$")
        for text, message in (("0 0 +1m 1", r"gives the time \+1m relative"), ("0 0 1m", "PWL takes pairs"), (None, "cannot open")):
            with self.subTest(file=text):
                if text:
                    (self.directory / "bad.txt").write_text(text)
                name = "bad.txt" if text else "missing.txt"
                result, _ = self.run_deck(f"t\nV1 a 0 PWL FILE={name}\nR1 a 0 1\n.tran 1u 1m\n.end\n")
                self.assertNotEqual(result.returncode, 0)
                self.assertRegex(result.stderr, "line 2: .*" + message)

    def test_series_and_parallel_elements_of_ltspice(self):
        # The impedances of the circuits that the help of LTspice draws for
        # RSER, LSER, RLSHUNT, RPAR and CPAR, at some frequencies, with M=2 and
        # in a subcircuit
        def of_capacitor(s):
            return 1 / (1 / 1e3 + s * 1e-8 + 1 / (10 + 1 / (s * 1e-6) + 1 / (1 / (s * 1e-3) + 1 / 50)))

        def of_inductor(s):
            return 1 / (1 / 1e3 + s * 1e-8 + 1 / (10 + s * 1e-3))

        cases = {
            "C1 a 0 1\u00b5 Rser=10 Lser = 1m RLshunt=50 Rpar=1k Cpar=10n": of_capacitor,
            "C1 a 0 1u Rser=10 Lser=1m RLshunt=50 Rpar=1k Cpar=10n m=2": lambda s: of_capacitor(s) / 2,
            "C1 a 0 1u Rser=0 Lser=0": lambda s: 1 / (s * 1e-6),
            "L1 a 0 1m Rser=10 Rpar=1k Cpar=10n": of_inductor,
            "X1 a 0 s r=10\n.subckt s p q r=1\nL1 p q 1m Rser=r Rpar={100*r} Cpar=10n\n.ends": of_inductor,
            "V1 a 0 2 Rser=10 Cpar=1u": lambda s: 1 / (1 / 10 + s * 1e-6),
        }
        for line, impedance in cases.items():
            with self.subTest(line=line):
                result, _ = self.run_deck(f"t\nI1 0 a AC 1\n{line}\nR9 a 0 1e12\n.ac dec 1 100 1meg\n.print ac v(a)\n.end\n")
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertNotIn("warning", result.stderr)
                rows = result.stdout.split("v(a)_imag\n")[1].split("\n\n")[0].strip().splitlines()
                self.assertEqual(len(rows), 5)
                for row in rows:
                    frequency, real, imaginary = map(float, row.split("\t"))
                    expected = impedance(2j * math.pi * frequency)
                    self.assertAlmostEqual(abs(complex(real, imaginary) - expected) / abs(expected), 0, delta=2e-5)

    def test_parts_of_ac_signals_as_functions(self):
        # db(v(b)) is vdb(b), as in ngspice-47, in .PRINT, .MEASURE and a .control block
        circuit = "t\nV1 a 0 AC 1\nR1 a b 1k\nC1 b 0 1u\n"
        names = "vdb(b) vm(b) vp(b) vr(b) vi(b) im(R1)"
        functions = "db(v(b)) mag(V(b)) ph( v(b) ) real(v(b)) imag(v(b)) mag(i(R1))"
        tables = []
        for lines in (f".ac dec 2 10 1k\n.print ac {names}", f".ac dec 2 10 1k\n.print ac {functions}",
                      f".control\nac dec 2 10 1k\nprint {functions}\n.endc"):
            result, _ = self.run_deck(f"{circuit}{lines}\n.end\n")
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertNotIn("warning", result.stderr)
            table = result.stdout.split("=== AC Analysis Table ===\n")[1].split("\n\n")[0].strip().splitlines()
            tables.append([table[0].lower(), *table[1:]])
        self.assertEqual(len(tables[0]), 6)
        self.assertEqual(tables[1], tables[0])
        self.assertEqual(tables[2], tables[0])
        result, _ = self.run_deck(f"{circuit}.ac dec 100 1 10k\n.meas top MAX mag(V(b))\n.meas ac corner WHEN dB(V(b))=-3.0103\n.end\n")
        self.assertRegex(result.stdout, r"(?m)^top = 0\.9999")
        self.assertAlmostEqual(float(re.search(r"^corner = (\S+)", result.stdout, re.M).group(1)), 159.155, delta=0.1)

    def test_measures_with_the_values_of_measures(self):
        # The bandwidth as the help of LTspice measures it, on a resonance of R, L
        # and C in series: the current falls to 1/sqrt(2) at two frequencies R/(2 pi L) apart
        result, _ = self.run_deck(
            "t\nV1 a 0 AC 1\nR1 a b 10\nL1 b c 1m\nC1 c 0 1u\n.ac lin 20001 3k 8k\n"
            ".meas ac top max mag(I(R1))\n"
            ".meas ac bw trig mag(I(R1))=top/sqrt(2) rise=1 targ mag(I(R1))=top/sqrt(2) fall=last\n"
            ".meas ac half param='top/sqrt(2)'\n.meas ac low when im(R1)=half rise=1\n"
            ".meas ac same trig im(R1) val={half} rise=1 targ im(R1) val='half' fall=1\n"
            ".meas ac back find im(R1) at=low\n.meas ac none when im(R1)=20*top\n.end\n")
        self.assertEqual(result.returncode, 0, result.stderr)
        width = 10 / (2 * math.pi * 1e-3)
        middle = 1 / (2 * math.pi * math.sqrt(1e-3 * 1e-6))
        for name, value in (("top", 0.1), ("bw", width), ("same", width), ("half", 0.1 / math.sqrt(2)),
                            ("low", math.sqrt(middle**2 + width**2 / 4) - width / 2), ("back", 0.1 / math.sqrt(2))):
            found = re.search(rf"^{name} = (\S+)", result.stdout, re.M)
            self.assertIsNotNone(found, name + result.stdout + result.stderr)
            self.assertAlmostEqual(float(found.group(1)) / value, 1, delta=1e-4)
        self.assertRegex(result.stdout, r"(?m)^none failed: ")
        # On a falling sweep, and with a measure that fails or stands behind
        result, _ = self.run_deck(
            "t\nV1 a 0 0\nR1 a 0 1\n.dc V1 4 0 -1\n.meas dc top max v(a)\n.meas dc x when v(a)=top/4\n"
            ".meas dc bad when v(a)=9\n.meas dc y when v(a)=bad/2\n.meas dc z when v(a)=later/2\n"
            ".meas dc later max v(a)\n.end\n")
        self.assertRegex(result.stdout, r"(?m)^x = 1$")
        self.assertRegex(result.stdout, r"(?m)^y failed: it uses the measure bad")
        self.assertIn("z when v(a)=later/2 is not evaluated", result.stderr)

    def test_sources_with_a_number_of_periods(self):
        # LTspice's word SINE and its NCYCLES, and the NP of PULSE, as in ngspice-47
        result, _ = self.run_deck(
            "t\nV1 a 0 SINE(1 2 1k 1m 0 90 2) AC 1\nV2 b 0 PULSE(0 1 0 1n 1n 5u 10u 3)\nV3 c 0 sine 0 1 1k\n"
            "R1 a 0 1k\nR2 b 0 1k\nR3 c 0 1k\n.tran 1u 5m\n"
            ".meas tran least min v(a)\n.meas tran early find v(a) at=0.5m\n.meas tran cycles rms v(a) from=1m to=3m\n"
            ".meas tran after pp v(a) from=3m to=5m\n.meas tran end find v(a) at=5m\n"
            ".meas tran third max v(b) from=20u to=26u\n.meas tran fourth max v(b) from=26u to=5m\n"
            ".meas tran on integ v(b)\n.meas tran runs rms v(c) from=4m to=5m\n.end\n")
        self.assertEqual(result.returncode, 0, result.stderr)
        for name, value in (("least", -1), ("early", 3), ("cycles", math.sqrt(3)), ("after", 0), ("end", 3), ("third", 1),
                            ("fourth", 0), ("on", 3 * 5.001e-6), ("runs", math.sqrt(0.5))):
            found = re.search(rf"^{name} = (\S+)", result.stdout, re.M)
            self.assertIsNotNone(found, name)
            self.assertAlmostEqual(float(found.group(1)), value, delta=1e-4 * max(abs(value), 1e-3))
        for line, message in (("PULSE(0 1 0 1n 1n 5u 10u 2.5)", "NP must be a whole number"),
                              ("SINE(0 1 1k 0 0 0 -1)", "NCYCLES of a SIN must not be negative")):
            result, _ = self.run_deck(f"t\nV1 a 0 {line}\nR1 a 0 1\n.tran 1u 1m\n.end\n")
            self.assertNotEqual(result.returncode, 0)
            self.assertIn(message, result.stderr)
        result, _ = self.run_deck("t\nV1 a 0 PWL(0 0 1m 1 +2m 0)\nR1 a 0 1\n.tran 10u 3m\n.end\n")
        self.assertIn("+2m is a time from 0, as in ngspice", result.stderr)

    def test_the_micro_sign_in_a_name_stays(self):
        result, _ = self.run_deck("t\nV1 a_1\u00b5 0 {2*5\u00b5}\nR1 a_1\u00b5 0 1.5\u03bcohm\n.op\n.print op v(a_1\u00b5)\n.end\n")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("v(a_1\u00b5) = 1e-05", result.stdout)
        self.assertIn("I(V1) = -6.66667 A", result.stdout)

    def test_currents_and_start_with_series_resistances(self):
        # The current of the whole element, and IC= of the capacitance behind RSER
        result, _ = self.run_deck("t\nV1 a 0 2 Rser=10\nL1 a 0 1m Rser=10 Rpar=20\n.print op v(a) i(L1) i(V1)\n.op\n.end\n")
        for name, value in (("v(a)", 0.8), ("i(L1)", 0.12), ("i(V1)", -0.12)):
            found = re.search(rf"^{re.escape(name)} = (\S+)$", result.stdout, re.M)
            self.assertAlmostEqual(float(found.group(1)), value, delta=1e-6)
        result, _ = self.run_deck("t\nC1 a 0 1u IC=3 Rser=1k\nR1 a 0 2k\n.tran 10u 3m UIC\n.print tran v(a)\n.end\n")
        self.assertEqual(result.returncode, 0, result.stderr)
        rows = result.stdout.split("Time (s)\tv(a)\n")[1].split("\n\n")[0].strip().splitlines()
        for row in rows:
            time, value = map(float, row.split("\t"))
            self.assertAlmostEqual(value, 2 * math.exp(-time / 3e-3), delta=2e-4)

    def test_data_of_parts_on_the_line(self):
        # What LTspice writes behind the values for the reader of a schematic
        result, _ = self.run_deck(
            't\nV1 a 0 1\nR1 a b 1k tol=1 pwr=0.1\nC1 b 0 10\u00b5 V=25 Irms=2.5 Rser=5m Lser=0 mfg="A B c" pn="1 2" type="Al x"\n'
            'L1 b c 1m Ipk=3 mfg="" pn="7"\nR2 c 0 3k\n.op\n.end\n')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertNotIn("warning", result.stderr)
        self.assertIn("V(b) = 0.75 V", result.stdout)
        for line, message in (("C1 a 0 1u Rser=-1", "RSER must not be negative"), ("L1 a 0 1u Rpar=0", "RPAR must be positive"),
                              ("I1 a 0 1 Rser=1", "RSER and CPAR belong to a voltage source"),
                              ("V1 a 0 PORTNUM=1 Rser=1", "takes no RSER")):
            result, _ = self.run_deck(f"t\nR1 a 0 1\n{line}\n.op\n.end\n")
            self.assertNotEqual(result.returncode, 0)
            self.assertIn(message, result.stderr)

    def test_data_of_parts_on_a_card(self):
        # The maker, the kind and the ratings on cards for LTspice change nothing
        cards = (".model dx D(Is=2.52n Rs=.568 N=1.752{0})", " Iave=200m Vpk=75 Ipk=1 Irms=.3 diss=.5 mfg=OnSemi type=silicon",
                 ".model qx NPN(Is=1f Bf=200{0})", ' Vceo=40 Icrating=200m mfg="Some Maker"')
        results = []
        for diode, transistor in (("", ""), (cards[1], cards[3])):
            result, _ = self.run_deck("t\nV1 a 0 5\nR1 a b 1k\nD1 b c dx\nQ1 a b c qx\nR2 c 0 1k\n"
                                      f"{cards[0].format(diode)}\n{cards[2].format(transistor)}\n.op\n.end\n")
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertNotIn("warning", result.stderr)
            results.append(result.stdout)
        self.assertEqual(*results)

    def test_functions_of_pspice(self):
        result, _ = self.run_deck(
            "t\nV1 a 0 0\nB1 b 0 V=limit(V(a),-1,0.5)\nB2 c 0 V=pwrs(V(a),2)\nB3 d 0 V=stp(V(a))+{pwrs(-2,3)+stp(1)}\n"
            "B4 e 0 V=f(V(a))\n.func f(x) {limit(2*x,0,1)}\nR1 b 0 1\nR2 c 0 1\nR3 d 0 1\nR4 e 0 1\n"
            ".dc V1 -2 2 1\n.print dc v(b) v(c) v(d) v(e)\n.end\n")
        self.assertEqual(result.returncode, 0, result.stderr)
        rows = [[float(x) for x in row.split("\t")]
                for row in result.stdout.split("v(e)\n")[1].split("\n\n")[0].strip().splitlines()]
        self.assertEqual(rows, [[-2, -1, -4, -7, 0], [-1, -1, -1, -7, 0], [0, 0, 0, -7, 0], [1, 0.5, 1, -6, 1],
                                [2, 0.5, 4, -6, 1]])
        # In braces it stays the random number, here without a run of .MC its nominal value
        result, _ = self.run_deck("t\nV1 a 0 {limit(3,1)}\nR1 a 0 1\n.op\n.end\n")
        self.assertIn("V(a) = 3 V", result.stdout)

    def test_as_many_steps_as_the_transient_asks_for(self):
        # More than the 100000 steps that are the least limit without ITL5
        deck = "t\nV1 a 0 PULSE(0 1 0 1n 1n 5u 10u)\nR1 a b 1k\nC1 b 0 1n\n.tran 10n 2m\n.meas tran mean avg v(b)\n"
        result, _ = self.run_deck(deck + ".end\n")
        self.assertEqual(result.returncode, 0, result.stderr)
        steps = int(re.search(r"Transient analysis completed: (\d+) timepoints", result.stderr).group(1))
        self.assertGreater(steps, 200000)
        self.assertAlmostEqual(float(re.search(r"^mean = (\S+)", result.stdout, re.M).group(1)), 0.5, delta=1e-3)
        result, _ = self.run_deck(deck + ".options itl5=1000\n.end\n")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("transient step 1001 at t=9.9", result.stderr)
        self.assertIn("ITL5 limit of 1000 steps reached", result.stderr)

    def test_transient_and_measures_as_ltspice_writes_them(self):
        deck = "t\nV1 a 0 SIN(0 2 1k)\nR1 a 0 1k\n"
        result, _ = self.run_deck(
            f"{deck}.tran 1m\n.meas top MAX V(a)\n.meas pmean AVG V(a)*-I(V1) FROM 0 TO 1m\n.meas tran twice PARAM top*2\n"
            ".meas both param top + twice\n.meas half FIND V(a)/2 WHEN V(a)=1 RISE=1\n"
            ".meas size AVG abs(V(a))\n.meas quarter FIND V(a) AT 0.25m\n.end\n")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertNotIn("not evaluated", result.stderr)
        self.assertIn("Transient analysis completed: 1001 timepoints", result.stderr)
        for name, value in (("top", 2), ("pmean", 2e-3), ("twice", 4), ("both", 6), ("half", 0.5),
                            ("size", 4 / math.pi), ("quarter", 2)):
            found = re.search(rf"^{name} = (\S+)", result.stdout, re.M)
            self.assertIsNotNone(found, result.stdout + result.stderr)
            self.assertAlmostEqual(float(found.group(1)), value, delta=1e-4 * value)
        # A TSTEP of 0 is a thousandth of TSTOP; it gave the point at 0 alone
        for times, points in (("0 1m", 1001), ("0 2m 0 1u", 2001)):
            result, _ = self.run_deck(f"{deck}.tran {times}\n.end\n")
            self.assertIn(f"Transient analysis completed: {points} timepoints", result.stderr)
        result, _ = self.run_deck(f"{deck}.tran -1u 1m\n.end\n")
        self.assertIn("TSTEP of a transient analysis must not be negative", result.stderr)
        # With two kinds of analysis the measure must name its own
        result, _ = self.run_deck(f"{deck}.tran 1m\n.dc V1 0 1 1\n.meas top MAX V(a)\n.end\n")
        self.assertIn("only .MEASURE TRAN, DC and AC are evaluated", result.stderr)
        result, _ = self.run_deck(f"{deck}.tran 0 1m 0 1u startup\n.end\n")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn(".TRAN: 'startup' is not used", result.stderr)

    def test_random_sources_with_too_short_an_interval(self):
        result, _ = self.run_deck("t\nV1 a 0 TRNOISE(1m 1f)\nR1 a 0 1k\n.tran 1u 1m\n.end\n")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("TRNOISE: the transient has more than 1e7 of its intervals", result.stderr)

    def test_mc_draws_a_number_at_each_use_of_a_random_parameter(self):
        # A parameter whose own definition calls a random function gives a new
        # number at each use, one defined by its name gives one number, and so
        # does a .FUNC; a .MODEL card has one number for all its elements. As
        # ngspice-47 draws them (run 2026-12-24), but for rv={x} on an X line,
        # which is one number per instance here.
        parts = {"r1": "R1 r1 0 {x}", "r2": "R2 r2 0 {x}", "r3": "R3 r3 0 {y}", "r4": "R4 r4 0 {y}",
                 "r5": "R5 r5 0 {v}", "r6": "R6 r6 0 {v}", "x1": "X1 x1 0 s", "x2": "X2 x2 0 s",
                 "x3": "X3 x3 0 s rv={x}", "x4": "X4 x4 0 t"}
        deck = ("t\n.param x=agauss(1k,100,1)\n.param y={x} v={f(1k)}\n.func f(q) {agauss(q,100,1)}\n"
                ".subckt s p n rv={agauss(1k,100,1)}\nRa p m {rv}\nRb m n {rv}\n.ends\n"
                ".subckt t p n\n.param u={agauss(1k,100,1)}\nRa p m {u}\nRb m k {u}\nRc k l {x}\nRd l n {x}\n.ends\n"
                ".model d D (is={agauss(1e-14,1e-15,1)})\nId1 0 d1 1u\nD1 d1 0 d\nId2 0 d2 1u\nD2 d2 0 d\n"
                + "".join(f"I{n} 0 {n} 1\n{line}\n" for n, line in parts.items()))
        _, _, columns = self.monte_carlo(f"{deck}.op\n.mc 3 dc seed=1\n.end\n")
        columns = {name.lower(): values for name, values in columns.items()}
        for run in range(3):
            v = {name: values[run] for name, values in columns.items() if name.startswith("v(")}
            with self.subTest(run=run + 1):
                self.assertNotEqual(v["v(r1)"], v["v(r2)"])
                self.assertEqual(v["v(r3)"], v["v(r4)"])
                self.assertEqual(v["v(r5)"], v["v(r6)"])
                self.assertEqual(v["v(d1)"], v["v(d2)"])
                halves = [abs(2 * v[f"v(x{k}.m)"] - v[f"v(x{k})"]) for k in (1, 2, 3)]
                self.assertGreater(halves[0], 1e-3)
                self.assertGreater(halves[1], 1e-3)
                self.assertLess(halves[2], 1e-6)
                self.assertNotAlmostEqual(v["v(x1)"], v["v(x2)"], places=3)
                chain = [v["v(x4)"], v["v(x4.m)"], v["v(x4.k)"], v["v(x4.l)"], 0]
                values = [round(a - b, 6) for a, b in zip(chain, chain[1:])]
                self.assertEqual(len(set(values)), 4)
        self.assertNotEqual(columns["v(r3)"][0], columns["v(r3)"][1])

    def test_mc_repeats_the_measures_of_the_analyses_it_names(self):
        # The RC low-pass: the operating point of the copy of R gives its value
        # in each run, and with it |H| at 1 kHz and the time to 1 - 1/e of the
        # step, RC (analytic)
        deck = ("t\n.param r={agauss(1k,100,1)}\n.param rr={r}\nI1 0 x 1\nRx x 0 {rr}\n"
                "V1 a 0 PWL(0 0 1n 1) AC 1\nR1 a b {rr}\nC1 b 0 100n\n.op\n.ac lin 1 1k 1k\n.tran 0.5u 600u\n"
                "V2 s 0 0\nRs s 0 {rr}\n.dc V2 0 1 0.5 I1 1 2 1\n"
                ".meas ac gain find vm(b) at=1k\n.meas tran tau when v(b)=0.63212056\n"
                ".meas dc top max v(x)\n")
        _, table, columns = self.monte_carlo(f"{deck}.options reltol=1e-6\n.mc 4 dc ac tran seed=2\n.end\n")
        self.assertEqual(set(table), set(columns))
        for run in range(4):
            r = columns["v(x)"][run]
            self.assertAlmostEqual(columns["gain"][run], 1 / math.hypot(1, 2e3 * math.pi * r * 100e-9), delta=1e-6)
            self.assertAlmostEqual(columns["tau"][run], r * 100e-9, delta=1e-3 * r * 100e-9)
            self.assertAlmostEqual(columns["top (I1 = 1)"][run], r, delta=1e-6 * r)
            self.assertAlmostEqual(columns["top (I1 = 2)"][run], 2 * r, delta=2e-6 * r)
        _, table, _ = self.monte_carlo(f"{deck}.mc 2 ac seed=2\n.end\n")
        self.assertEqual(list(table), ["gain"])
        # A PARAM of two analyses, where both are repeated
        both = f"{deck}.meas ac both param='gain/tau'\n"
        _, table, columns = self.monte_carlo(f"{both}.mc 3 tran ac seed=2\n.end\n")
        self.assertEqual(sorted(table), ["both", "gain", "tau"])
        for gain, tau, value in zip(columns["gain"], columns["tau"], columns["both"]):
            self.assertAlmostEqual(value, gain / tau, delta=1e-9 * value)
        _, table, _ = self.monte_carlo(f"{both}.mc 2 tran seed=2\n.end\n")
        self.assertEqual(list(table), ["tau"])

    def test_mc_runs_for_each_step_and_temperature(self):
        deck = "t\n.param rl=1k\nI1 0 a 1\nR1 a 0 {agauss(rl,10,1)} TC1=0.01\n.op\n.save v(a)\n.mc 5 dc seed=3\n"
        result, _ = self.run_deck(f"{deck}.step param rl list 1k 2k\n.temp 27 127\n.end\n")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout.count("=== Monte Carlo Analysis ==="), 4)
        cold = self.monte_carlo_csv("circuit_mc_rl_1000_27C.csv")
        self.assertEqual(list(cold), ["v(a)"])
        for name, factor, offset in (("rl_1000_127C", 2, 0), ("rl_2000_27C", 1, 1000), ("rl_2000_127C", 2, 1000)):
            for value, other in zip(cold["v(a)"], self.monte_carlo_csv(f"circuit_mc_{name}.csv")["v(a)"]):
                self.assertAlmostEqual(other, factor * (value + offset), delta=1e-6)

    def test_mc_names_the_runs_that_fail_and_what_it_cannot_do(self):
        # A SCALE of -1 is an error of the runs that draw it
        result, table, columns = self.monte_carlo(
            "t\nI1 0 a 1\nR1 a 0 1k SCALE={limit(1,2)}\n.op\n.mc 40 dc seed=1\n.end\n")
        failed = result.stderr.count("R1: SCALE must be positive")
        self.assertEqual(columns["v(a)"].count(None), failed)
        self.assertGreater(failed, 5)
        self.assertLess(failed, 35)
        self.assertIn(f"Runs: 40, failed: {failed}, seed: 1", result.stdout)
        self.assertEqual(table["v(a)"][:2], [40 - failed, 3000])
        divider = "t\nI1 0 a 1\nR1 a 0 {%s}\n"
        for deck, code, message in (
                ("t\nI1 0 a 1\nR1 a 0 1k SCALE={limit(-1,0.1)}\n.mc 3 dc\n", 2, "R1: SCALE must be positive"),
                (divider % "1k+0*limit(1,1)" + ".if (limit(0,1) != 0)\nR2 a 0 1 SCALE=-1\n.endif\n.mc 3 dc\n", 1,
                 "Monte Carlo analysis failed: no run succeeded"),
                (divider % "1k" + ".mc 3 dc\n", 0, "the netlist calls no random function"),
                (divider % "unif(1k,0.1)" + ".tran 1u 2u\n.mc 3 tran\n", 0, "has no result to give statistics of"),
                (divider % "unif(1k,0.1)" + ".mc 3 dc\n.control\nop\n.endc\n", 0,
                 ".MC is not run: the netlist has a .CONTROL block"),
                (divider % "agauss(1k,10,-1)", 2, "agauss: sigma must be positive"),
                (divider % "agauss(1k,10)", 2, "Expression parse error: agauss(1k,10)"),
                (divider % "1k" + ".mc 3 dc seed=x\n", 2, "Invalid .MC seed 'X'"),
                (divider % "1k" + ".mc 2.5 dc\n", 2, "Invalid .MC number of runs '2.5'"),
                (divider % "1k" + ".mc 3 seed=1\n", 2, "Invalid .MC syntax"),
                (divider % "1k" + ".mc 3 op\n", 2, "Invalid .MC argument 'op'")):
            with self.subTest(deck=deck):
                result, _ = self.run_deck(f"{deck}.end\n")
                self.assertEqual(result.returncode, code, result.stdout + result.stderr)
                self.assertIn(message, result.stderr)

    DIVIDER = "t\n.param r1=1k r2={r1}\nV1 in 0 5\nRa in out {r1}\nX1 out load\n.subckt load a\nRb a 0 1k\n.ends\n"
    LOWPASS = ("t\n.param w=1\nV1 in 0 PULSE(0 1 0 1p 1p 1 2) AC 1\nR1 in out {1k/w}\nC1 out 0 {1p*(1+w)}\n"
               ".ac dec 20 1meg 10g\n.measure ac fc when vdb(out)=-3.0103\n")

    def results_table(self, text, title, code=0):
        """The program's result, the line under the title of the analysis, and
        the rows of its table by their names."""
        result, _ = self.run_deck(text)
        self.assertEqual(result.returncode, code, result.stdout + result.stderr)
        self.assertIn(f"=== {title} ===\n", result.stdout)
        summary, _, *lines = result.stdout.split(f"=== {title} ===\n")[-1].splitlines()
        return summary, {name: [float(v) if v else None for v in values]
                         for name, *values in (line.split("\t") for line in lines)}

    def test_wcase_takes_every_combination_of_the_limits(self):
        # v(out) = 5 Rb / (Ra + Rb), which falls with Ra (a .PARAM) and rises
        # with Rb (a parameter of a device in a subcircuit): analytic
        for objective, worst, best in (("MAX", (900, 1100), (1100, 900)), ("min", (1100, 900), (900, 1100))):
            with self.subTest(objective=objective):
                summary, table = self.results_table(
                    f"{self.DIVIDER}.wcase DC v(out) {objective} VAR=R1:10%,X1.Rb.resistance:10%\n.end\n",
                    "Worst-Case Analysis")
                self.assertEqual(summary, "Cases: 9, failed: 0, worst: the "
                                 + ("maximum" if objective == "MAX" else "minimum"))
                for name, (ra, rb) in (("Nominal", (1000, 1000)), ("Worst", worst), ("Best", best)):
                    self.assertEqual(table[name][1:], [ra, rb])
                    self.assertAlmostEqual(table[name][0], 5 * rb / (ra + rb), delta=1e-5)

    def test_wcase_varies_sources_and_models_of_one_device(self):
        # The current source feeds two diodes of one card; IS changes for D1
        # alone: V = Vt ln(I / IS + 1), and v(b) stays (analytic, 27 C)
        thermal = 1.380649e-23 * 300.15 / 1.602176634e-19
        deck = "t\nI1 0 a dc 1m\nD1 a 0 d\nI2 0 b dc 1m\nD2 b 0 d\n.model d D(is=1e-14)\n.options reltol=1e-9 gmin=1e-20\n"
        _, table = self.results_table(f"{deck}.wcase DC v(a) MAX VAR=I1.dc:10%,D1.IS:50%\n.end\n", "Worst-Case Analysis")
        for name, current, saturation in (("Nominal", 1, 1), ("Worst", 1.1, 0.5), ("Best", 0.9, 1.5)):
            self.assertAlmostEqual(table[name][0], thermal * math.log(1e11 * current / saturation), delta=1e-5)
            self.assertAlmostEqual(table[name][1], 1e-3 * current, delta=1e-9)
            self.assertAlmostEqual(table[name][2], 1e-14 * saturation, delta=1e-20)
        _, table = self.results_table(f"{deck}.wcase DC v(b) MAX VAR=I1.dc:10%,D1.IS:50%\n.end\n", "Worst-Case Analysis")
        self.assertEqual(table["Worst"][0], table["Best"][0])

    def test_wcase_of_measures_and_of_the_last_point(self):
        # The corner frequency 1 / (2 pi R C) from AC, the time from 10 % to
        # 90 %, ln(9) R C, from a transient, and the last points of both
        def corner(r, c):
            return 1 / (2e3 * math.pi * r * 2e-12 * c)
        deck = (f"{self.LOWPASS}.tran 10p 8n\n.measure tran rise trig v(out) val=.1 rise=1 targ v(out) val=.9 rise=1\n"
                ".options reltol=1e-5\n")
        for analysis, output, objective, value in (
                ("AC", "fc", "MIN", corner),
                ("TRAN", "rise", "MAX", lambda r, c: math.log(9) * 2e-9 * r * c),
                ("AC", "v(out)", "MAX", lambda r, c: 1 / math.hypot(1, 1e10 / corner(r, c))),
                ("TRAN", "v(out)", "MIN", lambda r, c: 1 - math.exp(-8 / (2 * r * c)))):
            with self.subTest(analysis=analysis, output=output):
                _, table = self.results_table(
                    f"{deck}.wcase {analysis} {output} {objective} VAR=R1.resistance:10% VAR=C1.capacitance:20%\n.end\n",
                    "Worst-Case Analysis")
                worst, best = (1.1, 1.2), (0.9, 0.8)
                if output == "v(out)" and analysis == "AC":
                    worst, best = best, worst
                for name, (r, c) in (("Nominal", (1, 1)), ("Worst", worst), ("Best", best)):
                    self.assertAlmostEqual(table[name][1], 1e3 * r, delta=1e-2)
                    self.assertAlmostEqual(table[name][2], 2e-12 * c, delta=1e-17)
                    self.assertAlmostEqual(table[name][0], value(r, c), delta=2e-3 * value(r, c))

    def test_optimize_finds_the_maximum_inside_the_bounds(self):
        # The power in the load is the most, V^2 / (4 Rs) = 25 mW, where the
        # load has the resistance of the source (analytic)
        for algorithm in ("COBYLA", "bobyqa", "SLSQP", "NelderMead"):
            with self.subTest(algorithm=algorithm):
                summary, table = self.results_table(
                    "t\n.param rl=3k\nV1 in 0 10\nRs in out 1k\nRl out 0 {rl}\nB1 p 0 V={v(out)*v(out)/rl}\nR1 p 0 1\n"
                    f".optimize {algorithm} OBJECTIVE=v(p) MAX PARAM=RL:3k:100:10k TOL=1e-6\n.end\n", "Optimization")
                self.assertRegex(summary, r"^Maximized: v\(p\), evaluations: \d+, converged$")
                self.assertAlmostEqual(table["v(p)"][0], 0.025, delta=1e-6)
                self.assertAlmostEqual(table["RL"][0], 1000, delta=10)
                self.assertEqual(table["RL"][1:], [100, 10000])

    def test_optimize_meets_its_constraints(self):
        # The most of 10 V R2 / (R1 + R2) with a current within 1 mA, so that
        # R1 + R2 >= 10k, and R2 <= 8k: 8 V at R1 = 2k (analytic). The initial
        # values break the constraint.
        deck = ("t\n.param r1=5k r2=3k\nV1 in 0 10\nRa in out {r1}\nRb out 0 {r2}\n.op\n"
                ".optimize %s OBJECTIVE=v(out) MAX PARAM=r1:5k:1k:20k PARAM=r2:3k:1k:8k CONSTRAINT=i(V1):%s\n.end\n")
        for algorithm in ("COBYLA", "SLSQP"):
            with self.subTest(algorithm=algorithm):
                _, table = self.results_table(deck % (algorithm, "-1m:"), "Optimization")
                self.assertAlmostEqual(table["v(out)"][0], 8, delta=1e-3)
                self.assertAlmostEqual(table["r1"][0], 2000, delta=1)
                self.assertAlmostEqual(table["r2"][0], 8000, delta=1)
                self.assertAlmostEqual(table["i(V1)"][0], -1e-3, delta=1e-7)
                self.assertEqual(table["i(V1)"][1:], [-1e-3, None])
        # No R1 + R2 up to 28k holds the current within 0.1 mA
        summary, _ = self.results_table(deck % ("COBYLA", "-0.1m:0"), "Optimization", code=1)
        self.assertIn("no values within the bounds meet the constraints", summary)
        result, _ = self.run_deck(deck % ("BOBYQA", "-1m:"))
        self.assertEqual(result.returncode, 2)
        self.assertIn("constraints need the algorithm COBYLA or SLSQP", result.stderr)

    def test_optimize_of_measures(self):
        # fc = w / (1 + w) / (2 pi 1 ns). The delay 1 / (2 pi fc) falls with w
        # throughout, to 1.1 ns at 10: an objective of nanoseconds moves the
        # search as one of volts does. The target 130 MHz is at w = 4.4594,
        # and above w = 4.76 the sweep ends before fc: the measure fails there
        # and the search goes on.
        lowpass = f"{self.LOWPASS}.measure ac tau param='1/(6.283185307*fc)'\n"
        for algorithm in ("COBYLA", "BOBYQA", "SLSQP", "NELDERMEAD"):
            with self.subTest(algorithm=algorithm):
                _, table = self.results_table(
                    f"{lowpass}.optimize {algorithm} OBJECTIVE=tau MIN PARAM=w:1:0.2:10\n.end\n", "Optimization")
                self.assertAlmostEqual(table["w"][0], 10, delta=1e-3)
                self.assertAlmostEqual(table["tau"][0], 1.1e-9, delta=1e-12)
                target = 2 * math.pi * 1e-9 * 130e6
                _, table = self.results_table(
                    lowpass.replace("10g", "131.5meg") + ".measure ac err param='(fc/130meg-1)*(fc/130meg-1)'\n"
                    f".optimize {algorithm} OBJECTIVE=err MIN PARAM=w:4.5:0.2:10 TOL=1e-6\n.end\n", "Optimization")
                self.assertAlmostEqual(table["w"][0], target / (1 - target), delta=5e-3)

    def test_wcase_takes_the_measure_of_its_analysis(self):
        # v(b) = V1 / 2 has the maximum 1 in the sweep up to 2 V, and 0.5 in the
        # transient with 1 V, whichever .MEASURE line comes first
        measures = [".meas dc top max v(b)\n", ".meas tran top max v(b)\n"]
        deck = "t\nV1 a 0 1\nR1 a b 1k\nR2 b 0 1k\n.dc V1 0 2 1\n.tran 1u 2u\n"
        for lines in (measures, measures[::-1]):
            for analysis, nominal in (("DC", 1), ("TRAN", 0.5)):
                with self.subTest(lines=lines, analysis=analysis):
                    _, table = self.results_table(f"{deck}{''.join(lines)}.wcase {analysis} TOP MAX VAR=R1.resistance:10%\n.end\n",
                                                  "Worst-Case Analysis")
                    self.assertAlmostEqual(table["Nominal"][0], nominal, delta=1e-5)
                    self.assertAlmostEqual(table["Worst"][0], nominal * 2 / 1.9, delta=1e-5)
        # Nothing to choose by: another analysis, or two of the same
        for lines, analysis, message in (
                (measures, "AC", "2 .MEASURE lines have the name top, and none of them is of AC"),
                (measures + [".meas dc top min v(b)\n"], "DC", "3 .MEASURE lines have the name top, and 2 of them are of DC")):
            with self.subTest(lines=lines, analysis=analysis):
                result, _ = self.run_deck(f"{deck}{''.join(lines)}.ac lin 1 1 1\n.wcase {analysis} top MAX VAR=R1.resistance:10%\n.end\n")
                self.assertEqual(result.returncode, 2, result.stdout + result.stderr)
                self.assertIn(message, result.stderr)

    def test_monte_carlo_has_a_column_for_each_measure(self):
        # The same name in two analyses, close values of an outer sweep, and twice in one analysis
        deck = "t\nV1 a 0 1\nV2 b 0 1\nR1 a b {unif(1k,0.01)}\n"
        sweep = ".dc V1 0 2 1 V2 list 1.000001 1.000002\n"
        for lines, analyses, expected in (
                (".dc V1 0 2 1\n.tran 1u 2u\n.meas dc high max v(a)\n.meas tran high max v(a)\n", "dc tran",
                 {"high (DC)": 2, "high (TRAN)": 1}),
                (".dc V1 0 2 1\n.tran 1u 2u\n.meas dc high max v(a)\n.meas tran high max v(a)\n", "dc", {"high": 2}),
                (f"{sweep}.meas dc high max v(b)\n", "dc", {"high (V2 = 1.000001)": 1.000001, "high (V2 = 1.000002)": 1.000002}),
                (f"{sweep}.tran 1u 2u\n.meas dc high max v(b)\n.meas tran high max v(a)\n", "dc tran",
                 {"high (DC; V2 = 1.000001)": 1.000001, "high (DC; V2 = 1.000002)": 1.000002, "high (TRAN)": 1}),
                (".dc V1 0 2 1\n.meas dc high max v(a)\n.meas dc high min v(a)\n", "dc", {"high": 2, "high #2": 0})):
            with self.subTest(lines=lines, analyses=analyses):
                _, table, columns = self.monte_carlo(f"{deck}{lines}.mc 2 {analyses} seed=1\n.end\n")
                self.assertEqual(set(table), set(expected))
                for name, value in expected.items():
                    self.assertEqual(len(columns[name]), 2)
                    for run in columns[name]:
                        self.assertAlmostEqual(run, value, delta=1e-9)

    def test_wcase_of_a_measure_of_two_analyses(self):
        # The rise time ln(9) tau times the corner 1 / (2 pi tau) is the same
        # for every R and C
        deck = (f"{self.LOWPASS}.tran 10p 8n\n.measure tran rise trig v(out) val=.1 rise=1 targ v(out) val=.9 rise=1\n"
                ".options reltol=1e-5\n.measure tran product param='rise*fc'\n")
        _, table = self.results_table(
            f"{deck}.wcase TRAN product MAX VAR=R1.resistance:10% VAR=C1.capacitance:20%\n.end\n",
            "Worst-Case Analysis")
        for name in ("Nominal", "Worst", "Best"):
            self.assertAlmostEqual(table[name][0], math.log(9) / (2 * math.pi), delta=2e-3)

    def test_optimize_brings_an_output_to_its_target(self):
        # 5 V Rb / (Ra + Rb) = 3.3 V with Rb = 1k: Ra = 1k (5 / 3.3 - 1)
        for algorithm in ("COBYLA", "BOBYQA", "SLSQP", "NELDERMEAD"):
            with self.subTest(algorithm=algorithm):
                summary, table = self.results_table(
                    f"{self.DIVIDER}.optimize {algorithm} OBJECTIVE=v(out) TARGET=3.3 PARAM=r1:1k:100:10k TOL=1e-6\n.end\n",
                    "Optimization")
                self.assertRegex(summary, r"^Set to 3.3: v\(out\), evaluations: \d+, converged$")
                self.assertAlmostEqual(table["v(out)"][0], 3.3, delta=1e-4)
                self.assertAlmostEqual(table["r1"][0], 1e3 * (5 / 3.3 - 1), delta=0.05)

    def test_mc_wcase_and_optimize_of_values_that_read_the_temperature(self):
        # v(a) is 1 mA times 100 Ohm per degree, k and what .MC adds; `top` is
        # that at the end of the sweep, wherever the run's own temperature is.
        # The searched values move with the temperature as the netlist's do.
        for search, expected in (("MAX VAR=R1.resistance:10%", [12, 13.2, 10.8]), ("MIN VAR=rt:10%", [12, 10.8, 13.2]),
                                 ("MAX VAR=k:20%", [12, 14.4, 9.6])):
            result, _ = self.run_deck(
                "t\n.param k=1 rt={k*temper*100}\nI1 0 a 1m\nR1 a 0 {rt+agauss(0,30,1)}\n.dc temp 20 120 50\n"
                ".meas dc top find v(a) at=120\n.op\n.save v(a)\n.temp 20 70\n.mc 5 dc seed=3\n"
                f".wcase DC top {search}\n"
                ".optimize BOBYQA OBJECTIVE=top TARGET=6 PARAM=R1.resistance:3k:500:9k\n.end\n")
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            cases = [[float(v) for v in re.findall(rf"^{name}\t(\S+)", result.stdout, re.M)]
                     for name in ("Nominal", "Worst", "Best")]
            self.assertEqual(cases, [[value] * 2 for value in expected], search)
        best = [float(v) for v in re.findall(r"^R1\.resistance\t(\S+)", result.stdout, re.M)]
        self.assertEqual(len(best), 2, result.stdout)
        self.assertAlmostEqual(best[0], 1000, delta=1)
        self.assertAlmostEqual(best[1], 3500, delta=3.5)
        cold, warm = (self.monte_carlo_csv(f"circuit_mc_{t}C.csv") for t in (20, 70))
        for a, b, top, same in zip(cold["v(a)"], warm["v(a)"], cold["top"], warm["top"], strict=True):
            self.assertAlmostEqual(b - a, 5, delta=1e-5)
            self.assertAlmostEqual(top - a, 10, delta=1e-4)
            self.assertEqual(top, same)

    def test_wcase_and_optimize_run_for_each_step_and_temperature(self):
        result, _ = self.run_deck(
            f"{self.DIVIDER}.op\n.step param r1 list 1k 3k\n.temp 27 50\n.wcase DC v(out) MIN VAR=r1:10%\n"
            ".optimize BOBYQA OBJECTIVE=v(out) MAX PARAM=X1.Rb.resistance:1k:500:4k\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        nominal = [float(v) for v in re.findall(r"^Nominal\t(\S+)", result.stdout, re.M)]
        best = [float(v) for v in re.findall(r"^v\(out\)\t([\d.]+)$", result.stdout, re.M)]
        for values, expected in ((nominal, (2.5, 2.5, 1.25, 1.25)), (best, (4, 4, 20 / 7, 20 / 7))):
            self.assertEqual(len(values), 4)
            for value, reference in zip(values, expected, strict=True):
                self.assertAlmostEqual(value, reference, delta=1e-4)

    def test_wcase_and_optimize_name_what_they_cannot_use(self):
        optimize = ".optimize COBYLA OBJECTIVE=v(out) MAX PARAM=r1:1k:500:4k"
        for line, message in (
                (".wcase DC v(nix) MAX VAR=r1:10%", ".WCASE: v(nix) names no node or voltage source"),
                (".wcase DC nix MAX VAR=r1:10%", ".WCASE: nix is neither a .MEASURE nor"),
                (".wcase TRAN v(out) MAX VAR=r1:10%", ".WCASE: the netlist has no .TRAN for v(out)"),
                (".wcase DC v(out) MAX VAR=nix:10%", ".WCASE: nix is neither a .PARAM"),
                (".wcase DC v(out) MAX VAR=Rnix.resistance:10%", ".WCASE: Rnix.resistance: the netlist has no such device"),
                (".wcase DC v(out) MAX VAR=Ra.nix:10%", ".WCASE: Ra.nix: the device has no such parameter"),
                (".wcase DC v(out) MAX VAR=r1:10% nix", "Invalid .WCASE word: nix"),
                (optimize.replace("r1:", "nix:"), ".OPTIMIZE: nix is neither a .PARAM"),
                (optimize.replace("v(out)", "nix"), ".OPTIMIZE: the initial values give no objective: nix is neither"),
                (".wcase DC v(out) MAX VAR=r1:50%,R1:1%", "Invalid .WCASE VAR: R1 is given twice"),
                (".wcase DC v(out) MAX VAR=r1:50% VAR=r1:50%", "Invalid .WCASE VAR: r1 is given twice"),
                (f"{optimize} PARAM=R1:2k:1.9k:2.1k", "Invalid .OPTIMIZE PARAM: R1 is given twice"),
                (f"{optimize} nix", "Invalid .OPTIMIZE word: nix"),
                (f"{optimize} TOL=2", "Invalid .OPTIMIZE TOL: 2"),
                (f"{optimize} CONSTRAINT=v(out)::", "Invalid .OPTIMIZE CONSTRAINT format")):
            with self.subTest(line=line):
                result, _ = self.run_deck(f"{self.DIVIDER}{line}\n.end\n")
                self.assertEqual(result.returncode, 2, result.stdout + result.stderr)
                self.assertIn(message, result.stderr)
        result, _ = self.run_deck(f"{self.DIVIDER}.wcase DC v(out) MAX VAR=r1:10%\n{optimize}\n.control\nop\n.endc\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        for directive in (".WCASE", ".OPTIMIZE"):
            self.assertIn(f"{directive} is not run: the netlist has a .CONTROL block", result.stderr)

    def test_random_functions_give_nominal_values_without_mc(self):
        # ... and leave their names free: a .FUNC of one of them is used in its
        # place, and a parameter may have the name (limit(1,2) unif + agauss = 11)
        result, _ = self.run_deck(
            "t\n.param x=gauss(1,0.5,1)\n.func limit(a,b) {a+b}\n.param unif=3 agauss=2\n"
            "V1 a 0 {limit(1,2)*unif+agauss}\nR1 a 0 1k\nV2 b 0 {x+aunif(2,1)+agauss(3,1,1)}\nR2 b 0 1k\n.op\n.end\n")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("V(a) = 11 V\n", result.stdout)
        self.assertIn("V(b) = 6 V\n", result.stdout)

    def test_ac_of_a_linear_circuit_needs_no_operating_point(self):
        # A band-pass with two nodes between capacitors, which no direct
        # current fixes. With Z = 2 / (jwC) + jwL between 50 ohm at each side,
        # V(b) = 50 / (Z + 100) (analytic; ngspice-47 runs it too, 2026-12-24)
        band_pass = "t\nC1 a m 1p\nL1 m n 5n\nC2 n b 1p\n"
        result, _ = self.run_deck(
            f"{band_pass}V1 s 0 AC 1\nRs s a 50\nRl b 0 50\n.ac lin 2 2g 3g\n.print ac v(b)\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        _, rows = self.table(result.stdout, "AC Analysis Table")
        self.assertEqual(len(rows), 2)
        for f, real, imaginary in rows:
            z = 2 / (2j * math.pi * f * 1e-12) + 2j * math.pi * f * 5e-9
            self.assertLess(abs(complex(real, imaginary) - 50 / (z + 100)), 1e-5)
        # Nor does a current source that charges a capacitor; a nonlinear
        # circuit does need one
        charge = "t\nI1 0 b 1u AC 1\nC1 b 0 1p\n"
        result, _ = self.run_deck(f"{charge}.ac lin 1 1g 1g\n.print ac vm(b)\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("no operating point", result.stdout + result.stderr)
        _, rows = self.table(result.stdout, "AC Analysis Table")
        self.assertAlmostEqual(rows[0][1], 1 / (2 * math.pi * 1e9 * 1e-12), 3)
        result, _ = self.run_deck(f"{charge}D1 a 0 d\nR1 a 0 1k\n.model d D\n.ac lin 2 2g 3g\n.end\n")
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)

    def touchstone(self, name):
        """The lines before the data and {frequency: numbers after it} of a file."""
        head, data = [], {}
        for line in (self.directory / name).read_text().splitlines():
            if not line or line[0] in "!#[":
                head.append(line)
            elif line[0] == " " and data and len(line) - len(line.lstrip()) > 14:
                data[frequency] += [float(v) for v in line.split()]
            else:
                frequency, *numbers = (float(v) for v in line.split())
                data[frequency] = numbers
        return [line for line in head if line and line[0] != "!"], data

    def assert_s_matrix(self, numbers, rows, order=None):
        """rows[i][j] is S_ij; order lists the (i, j) of the file."""
        n = len(rows)
        order = order or [(i, j) for i in range(n) for j in range(n)]
        self.assertEqual(len(numbers), 2 * n * n)
        for k, (i, j) in enumerate(order):
            self.assertLess(abs(complex(*numbers[2 * k:2 * k + 2]) - rows[i][j]), 3e-6 * max(1, abs(rows[i][j])),
                            (i, j))

    def test_sp_writes_the_s_parameters_of_an_amplifier(self):
        # ngspice-47 .sp with the ports as voltage sources (run 2026-12-24);
        # a .PORT line is short for such a source
        expected = {
            1e8: ((.74002187190 - .3231845393j, 3.9440115156e-3 + 9.5088075663e-3j),
                  (-14.36489581 + 3.1456147514j, .64460778495 - .1357899553j)),
            1.1e9: ((-.2966912802 - .3702155400j, 3.4916420962e-2 + 8.8297223923e-3j),
                    (-1.205190333 + 4.5965357634j, .24469795139 - .2118648370j)),
            2.1e9: ((-.3822136326 - .2094752670j, 3.7133341231e-2 + 1.9754317264e-3j),
                    (-.1211031056 + 2.5675696332j, .20133813180 - .2126411384j))}
        amplifier = ("t\n.options reltol=1e-9\nVcc vcc 0 5\nRc vcc c 470\nRb c b 47k\nQ1 c b 0 qm\n"
                     "C1 in b 100p\nC2 c out 100p\n"
                     ".model qm NPN(IS=1e-15 BF=100 VAF=50 CJE=1p CJC=.3p TF=20p RB=20)\n")
        for ports, sweep in (("V1 in 0 portnum 1\nV2 out 0 DC 0 portnum=2 z0=75\n", ".sp lin 3 100meg 2.1g\n"),
                             (".port 2 out 0 z=75\n.PORT 1 in 0 Z={25*2}\n", ".SP LIN 3 100meg 2.1g 0\n"),
                             (".port 1 in 0\n.port 2 out 0 Z=75\n",
                              ".control\nsp lin 3 100meg 2.1g\n.endc\n")):
            with self.subTest(ports=ports):
                result, plots = self.run_deck(amplifier + ports + sweep + ".end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertEqual(plots, [])  # no operating point of its own
                head, data = self.touchstone("circuit.s2p")
                # Touchstone 1 has one reference resistance for all ports
                self.assertEqual(head, ["[Version] 2.0", "# Hz S RI R 50", "[Number of Ports] 2",
                                        "[Two-Port Data Order] 21_12", "[Number of Frequencies] 3",
                                        "[Reference] 50 75", "[Network Data]", "[End]"])
                self.assertEqual(sorted(data), sorted(expected))
                for frequency, rows in expected.items():
                    self.assert_s_matrix(data[frequency], rows, [(0, 0), (1, 0), (0, 1), (1, 1)])
                (self.directory / "circuit.s2p").unlink()

    def test_sp_takes_the_ports_in_the_order_of_their_numbers(self):
        # ngspice-47 (run 2026-12-24). The port sources carry the bias
        # through their resistances; their AC values excite nothing.
        result, _ = self.run_deck(
            "t\nV1 in 0 DC 0.8 portnum 1 z0 50\nV2 out 0 DC 2 AC 1 portnum 3 z0 75\nV3 e 0 portnum 2 z0 25\n"
            "Q1 out in e QN\n.model QN NPN(IS=1e-16 BF=100 VAF=50 CJE=1p CJC=0.5p TF=10p RB=20)\n"
            "C1 in out 0.2p\n.options reltol=1e-9\n.sp dec 1 1e8 1e10\n.op\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        for node, value in (("in", .799507065807), ("out", 1.92439608775), ("e", .0254477711332)):
            printed = float(re.search(rf"(?m)^V\({node}\) = (\S+) V$", result.stdout).group(1))
            self.assertAlmostEqual(printed, value, delta=1e-5)
        _, data = self.touchstone("circuit.s3p")
        self.assertEqual(sorted(data), [1e8, 1e9, 1e10])
        self.assert_s_matrix(data[1e9], (
            (.248758153421 - .57745613596j, .413527657072 + .304973494548j, .203828686389 + .179006853458j),
            (.812747766562 - .43239548136j, .329004463030 + .200795481071j, .166789702852 + .181786173065j),
            (-.48764082665 + 1.45616738366j, .655732484507 - .72130269850j, .461473622183 - .53410061358j)))

    def test_port_source_has_its_resistance_in_every_analysis(self):
        # ngspice-47 (run 2026-12-24); the resistance has no noise: 50 ohm
        # beside 150 ohm leave the noise of R1 and R2 alone
        result, _ = self.run_deck(
            "t\nV1 in 0 DC 1 AC 2 PULSE(1 3 1n 1n 1n 20n 100n) portnum 1 z0 50\nR1 in out 100\nR2 out 0 50\n"
            "C1 out 0 20p\n.op\n.dc V1 0 4 2\n.print dc v(in)\n.ac lin 1 100meg 100meg\n.print ac v(in)\n"
            ".noise v(out) V1 lin 1 1meg 1meg\n.tran .05n 20n 0 .05n\n"
            ".options reltol=1e-6\n.meas tran vm find v(out) at=2.5n\n.meas tran vl find v(out) at=20n\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertRegex(result.stdout, r"(?m)^V\(in\) = 0\.75 V$")
        _, rows = self.table(result.stdout, "DC Sweep Table")
        for row, expected in zip(rows, (0, 1.5, 3), strict=True):
            self.assertAlmostEqual(row[1], expected, delta=1e-6)
        _, rows = self.table(result.stdout, "AC Analysis Table")
        self.assertAlmostEqual(rows[0][1], 1.46971439063, delta=6e-6)
        self.assertAlmostEqual(rows[0][2], -.064268059152, delta=2e-6)
        for name, expected, delta in (("vm", .608147, 2e-4), ("vl", .75, 1e-5)):
            value = float(re.search(rf"(?m)^{name}\s*=\s*(\S+)", result.stdout).group(1))
            self.assertAlmostEqual(value, expected, delta=delta)
        onoise, inoise = map(float, re.search(r"(?m)^1e\+06\t(\S+)\t(\S+)$", result.stdout).groups())
        self.assertAlmostEqual(onoise / 7.54844103217e-10, 1, delta=1e-4)
        self.assertAlmostEqual(inoise / 3.01940993774e-9, 1, delta=1e-4)

    def test_sp_of_a_linear_circuit_needs_no_operating_point(self):
        # The same band-pass between two ports: S11 = Z / (Z + 100) and
        # S21 = 100 / (Z + 100) (analytic; ngspice-47 finds S11 =
        # .4812776955 - .499649352j at 2 GHz, run 2026-12-24)
        result, _ = self.run_deck("t\nC1 a m 1p\nL1 m n 5n\nC2 n b 1p\n.port 1 a 0\n.port 2 b 0\n"
                                  ".sp lin 2 2g 3g\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        head, data = self.touchstone("circuit.s2p")
        self.assertEqual(head, ["# Hz S RI R 50"])
        self.assertEqual(len(data), 2)
        for f, numbers in data.items():
            z = 2 / (2j * math.pi * f * 1e-12) + 2j * math.pi * f * 5e-9
            through, back = 100 / (z + 100), z / (z + 100)
            self.assert_s_matrix(numbers, ((back, through), (through, back)))

    def test_sp_names_what_it_cannot_run(self):
        divider = "t\nR1 a b 100\nR2 b 0 50\n"
        for lines, message in (
                (".sp lin 1 1g 1g\n", "the netlist has no port"),
                (".port 1 a 0\n.port 3 b 0\n.sp lin 1 1g 1g\n", "must have the numbers 1 to 2, each once"),
                (".port 1 a 0\n.port 1 b 0\n.sp lin 1 1g 1g\n", "Element 'vport1' is already defined"),
                (".port 1 a 0\nV1 b 0 portnum 1\n.sp lin 1 1g 1g\n", "must have the numbers 1 to 2, each once"),
                (".port 1.5 a 0\n", "The number of a port must be a whole number from 1"),
                (".port 1 a 0 z=-50\n", "The impedance of a port must be positive"),
                (".subckt s x\nR1 x 0 1\n.port 1 x 0\n.ends\n", ".PORT belongs outside of a .SUBCKT"),
                (".port 1 a 0\n.sp log 1 1g 1g\n", "Unknown AC sweep type"),
                (".port 1 a 0\n.sp lin 1 1g\n", "Invalid .SP syntax"),
                ("V1 a 0 portnum\n", "portnum needs a value"),
                ("V1 a 0 portnum 1.5\n", "The number of a port must be a whole number from 1"),
                ("V1 a 0 portnum 1 z0 0\n", "The impedance of a port must be positive"),
                ("I1 a 0 portnum 1\n", "PORTNUM and Z0 belong to a voltage source")):
            with self.subTest(lines=lines):
                result, _ = self.run_deck(divider + lines + ".end\n")
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(message, result.stdout + result.stderr)
                self.assertEqual(list(self.directory.glob("*.s*p")), [])
        for lines, message in (
                (".port 1 a 0\n.sp lin 1 1g 1g 1\n", ".SP does not compute the noise parameters"),
                ("V1 a 0 1 z0 50\n.op\n", "Z0 is not used without PORTNUM")):
            with self.subTest(lines=lines):
                result, _ = self.run_deck(divider + lines + ".end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertIn(message, result.stdout + result.stderr)

    def test_sp_writes_a_file_for_each_temperature(self):
        # S11 = (R - 50) / (R + 50) with R = 100 (1 + TC1 (T - 27)) ohm (analytic)
        result, _ = self.run_deck(
            "t\nR1 a 0 100 TC1=.01\n.port 1 a 0\n.sp lin 1 1g 1g\n.temp 27 77\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        files = sorted(self.directory.glob("*.s1p"))
        self.assertEqual(len(files), 2)
        values = sorted(self.touchstone(file.name)[1][1e9][0] for file in files)
        self.assertAlmostEqual(values[0], 1 / 3, delta=1e-6)
        self.assertAlmostEqual(values[1], .5, delta=1e-6)

    def test_statz_p_channel_model_threshold(self):
        # PMF uses the same model-card threshold as its mirrored NMF.
        # ngspice-47, both drain orientations and both threshold signs.
        for vg, vd, vs, vto, area, copies, temp, current, gm in (
                (.42, 1.3, .045, .25, 1, 1, 27, 2.520424255e-5, -.0003988309436),
                (-.42, .23, .02, -.65, 2.3, .5, 75, 3.100762698e-5, -.0002899326507),
                (-.88, -.44, .035, -2, .4, 2, 27, -.0017799073, .002031789416),
                (-.42, .23, .02, 1.2, 1, 1, 27, 1.95e-13, 3e-13)):
            with self.subTest(vto=vto, vd=vd):
                result, _ = self.run_deck(
                    f"PMF threshold\nVg g 0 {-vg} AC 1\nVd d 0 {-vd}\nVs s 0 {-vs}\n"
                    f"Z1 d g s zmod AREA={area} M={copies}\n.model zmod PMF LEVEL=1 "
                    f"BETA=.0016 LAMBDA=.025 ALPHA=2.2 B=.18 IS=1e-25 VTO={vto}\n"
                    f".options temp={temp} gmin=3e-13 reltol=1e-9\n.dc Vd {-vd} {-vd} 1\n"
                    ".print dc i(Vd)\n.ac lin 1 1k 1k\n.print ac ir(Vd)\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                _, dc = self.table(result.stdout, "DC Sweep Table")
                _, ac = self.table(result.stdout, "AC Analysis Table")
                self.assertAlmostEqual(dc[0][1], current, delta=max(2e-11, 1e-5 * abs(current)))
                self.assertAlmostEqual(ac[0][1], gm, delta=max(2e-11, 1e-5 * abs(gm)))

    def test_statz_p_channel_threshold_sensitivity(self):
        # ngspice-47 central differences at VTO=-.65 +/- 10 uV. An
        # instance VTO override uses signed Vgs and reverses both slopes.
        for override, value, sign in (("", -.65, 1), (" VTO=.65", .65, -1)):
            with self.subTest(override=override):
                result, _ = self.run_deck(
                    "PMF sensitivity\nVg g 0 .42 AC 1\nVd d 0 -.23\nVs s 0 -.02\n"
                    f"Z1 d g s zmod AREA=2.3 M=.5{override}\n.model zmod PMF VTO=-.65 "
                    "BETA=.0016 LAMBDA=.025 ALPHA=2.2 B=.18 IS=1e-25\n"
                    ".options gmin=3e-13 reltol=1e-9\n.sens i(Vd)\n"
                    ".sens i(Vd) ac lin 1 1k 1k\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                dc = next(line.split("\t") for line in result.stdout.splitlines() if line.startswith("Z1\tVTO\t"))
                self.assertEqual(float(dc[2]), value)
                self.assertAlmostEqual(float(dc[3]), sign * -.000289932651, delta=3e-9)
                ac = self.ac_sensitivity_rows(result.stdout, "i(Vd)")
                self.assertLess(abs(ac[1000, "Z1", "VTO"] - sign * .00130566753), 3e-8)

    def test_statz_series_contacts_in_a_subcircuit(self):
        # ngspice-47 with model RD/RS. Separate resistors of R/(AREA*M)
        # at the intrinsic terminals reproduce the DC, AC and noise results.
        for kind, vg, vd, vs, area, copies, temp, rd, rs, kf, expected in (
                ("PMF", 1.13, .42, -.035, 2.3, .5, 75, 260, 85, 1e-17,
                 (-.0008772665192, .0005589538320, 5.148339721e-12)),
                ("NMF", -.88, .91, .035, .4, 2, 27, 0, 190, 0,
                 (-.0009745103740, -.001217981142, 4.416100621e-12)),
                ("PMF", .62, -.20, -.03, 1, 1, 75, 270, 0, 0,
                 (.0003950046663, -.0001913997124, 5.302965072e-12))):
            with self.subTest(kind=kind, rd=rd, rs=rs):
                result, _ = self.run_deck(
                    f"Statz contacts\nVd d 0 {vd}\nVg g 0 {vg} AC 1\nVs s 0 {vs}\nHout out 0 Vd 1\n"
                    "Xz d g s cell\n.subckt cell d g s\n"
                    f"Z1 d g s ch AREA={area} M={copies}\n.model ch {kind} BETA=.0025 VTO=-2 "
                    f"ALPHA=2 B=.3 LAMBDA=.05 IS=1e-25 KF={kf} AF=1.3 RD={rd} RS={rs}\n.ends\n"
                    f".options temp={temp} reltol=1e-9 gmin=1e-15\n.dc Vd {vd} {vd} 1\n.print dc i(Vd)\n"
                    ".ac lin 1 75k 75k\n.print ac ir(Vd)\n.noise v(out) Vg lin 1 75k 75k\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                values = [float(line.split()[1]) for line in result.stdout.splitlines()
                          if re.match(r"^[\d.eE+-]+\t", line)]
                for actual, reference in zip(values, expected, strict=True):
                    self.assertAlmostEqual(actual, reference, delta=abs(reference) * 1e-5)

    def test_statz_mesfet_gate_junctions(self):
        # ngspice-47, gate excited at 1 Hz. Suppress channel transport to
        # measure the two Schottky branches independently in DC and AC.
        for sign, vgs, vgd, area, mult, temp, tnom, card, gmin, refs in (
                (1, .33, .49, 2.3, 2, 75, 27, "IS=2.1e-12", 3e-10,
                 (-.00163454498083, .00163118769063, 3.357290197e-6, .06306563525, .0001297942450)),
                (-1, -.43, -1.1, .4, .5, -20, 42, "", 3e-10,
                 (-2.295039994e-10, 1.650020000e-10, 6.450199941e-11, 1.500000001e-10, 1.500000041e-10)),
                (1, -.08, -.055, 2.3, .5, 27, 27, "IS=2.1e-12", 1e-15,
                 (4.432336087e-12, -2.127009761e-12, -2.305326326e-12, 1.113595962e-11, 4.114762791e-12)),
                (-1, .013, -.025, .4, 2, 75, 27, "IS=2.1e-12", 1e-15,
                 (5.612407705e-14, 1.040996071e-12, -1.097120148e-12, 2.470936439e-11, 1.073711498e-10))):
            with self.subTest(sign=sign, temperature=temp, area=area):
                kind = "NMF" if sign > 0 else "PMF"
                result, _ = self.run_deck(
                    f"Statz gate current\nVg g 0 0 AC 1\nVd d 0 {-sign*vgd}\nVs s 0 {-sign*vgs}\n"
                    f"Z1 d g s ch AREA={area} M={mult}\n.model ch {kind} LEVEL=1 BETA=1e-25 {card}\n"
                    f".options temp={temp} tnom={tnom} gmin={gmin} reltol=1e-9 abstol=1e-18\n"
                    ".dc Vg 0 0 1\n.print dc i(Vg) i(Vd) i(Vs)\n.ac lin 1 1 1\n.print ac ir(Vd) ir(Vs)\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                rows = [list(map(float, line.split())) for line in result.stdout.splitlines()
                        if re.match(r"^[\d.eE+-]+\t", line)]
                for actual, expected in zip(rows[0][1:] + rows[1][1:], refs, strict=True):
                    self.assertAlmostEqual(actual, expected, delta=abs(expected) * 3e-5)

    def test_statz_gate_in_loaded_transient(self):
        # ngspice-47 and an independent pair of Schottky branches, 1 ps maximum step.
        result, _ = self.run_deck(
            "Loaded Statz gate\nVin vin 0 PULSE(-.19 .72 50p 110p 110p 240p 1n)\nRgate vin g 1300\n"
            "Cg g 0 72f\nVd bias 0 .26\nRd bias d 980\nCd d 0 62f\nVs s 0 .035\n"
            "Z1 d g s ch AREA=2.3 M=2\n.model ch NMF BETA=1e-25 IS=2.1e-12\n"
            ".options method=trap temp=75 gmin=3e-10 reltol=1e-8 abstol=1e-15\n.tran 1p 930p 0 1p\n"
            ".meas tran peak find v(g) at=376p\n.meas tran fall find v(g) at=490p\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        for label, expected in (("peak", .469726), ("fall", .317318)):
            match = re.search(rf"^{label}\s*=\s*(\S+)", result.stdout, re.M)
            self.assertIsNotNone(match)
            self.assertAlmostEqual(float(match[1]), expected, delta=1e-4)

    def test_statz_gate_pole_scales_both_junctions_in_parallel(self):
        # At zero bias each copy has two shunts of IS/VT + GMIN.
        # ngspice-47 AC gives the same pole for both representations.
        junction = 1e-6 / .025864917 + 1e-5
        pole = -(1 / 1000 + 4 * junction) / 1e-12
        for devices in ("Z1 0 g 0 ch M=2", "Z1 0 g 0 ch\nZ2 0 g 0 ch"):
            with self.subTest(devices=devices):
                result, _ = self.run_deck(
                    "Two Statz gates at zero bias\nVin b 0 0 AC 1\nRb b in 170\n"
                    f"Rg in g 1k\nCg g 0 1p\n{devices}\n.model ch NMF IS=1u\n"
                    ".options gmin=1e-5\n.pz in 0 g 0 vol pol\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                poles = re.findall(r"^\s*\d+\s+([-+\d.eE]+)\s+([-+\d.eE]+)\s+",
                                   result.stdout, re.M)
                self.assertEqual(len(poles), 1, result.stdout)
                self.assertLess(abs(complex(*map(float, poles[0])) / pole - 1), 3e-6)

    def test_mesfet_pole_zero_tracks_bias_and_terminal_orientation(self):
        # ngspice-47 pole, zero and low-frequency AC gain with an external
        # 10 pF feedback capacitor and 1 nF load. Swapping drain and source
        # retains the response when the two gate junctions have zero capacitance.
        for model, sign in (("NMF", 1), ("PMF", -1)):
            for terminals in ("drain gate 0", "0 gate drain"):
                for vg, gain, pole, zero in ((-.6, -1.72346971, -1.00649840e6, 1.75201620e8),
                                            (-1.2, -1.22021804, -9.96231237e5, 1.22777553e8)):
                    with self.subTest(model=model, terminals=terminals, vg=vg):
                        result, _ = self.run_deck(
                            f"MESFET pole and zero\nVdd supply 0 {sign*5}\nVbias bias 0 {sign*vg}\n"
                            f"Rbias bias gate 1k\nRload supply drain 1k\nZ1 {terminals} qm\n"
                            f".model qm {model}(beta=1m lambda=.012 b=.3 alpha=2)\n"
                            "Cload drain 0 1n\nCfeed gate drain 10p\n.pz gate 0 drain 0 vol pz\n.end\n")
                        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                        actual = re.findall(r"^\s*\d+\s+([-+\d.eE]+)\s+([-+\d.eE]+)\s+",
                                            result.stdout, re.M)
                        self.assertEqual(len(actual), 2, result.stdout)
                        for (real, imag), ref in zip(actual, (pole, zero)):
                            self.assertAlmostEqual(float(real) / ref, 1, delta=1e-5)
                            self.assertEqual(float(imag), 0)
                        self.assertAlmostEqual(float(re.search(r"DC Gain: (\S+)", result.stdout)[1])
                                               / gain, 1, delta=1e-5)

    def test_bipolar_base_contact_in_dc_ac_and_noise(self):
        # ngspice-47 DC supply current, 1 MHz complex collector voltage and
        # output noise with fixed, charge-dependent and current-dependent RB.
        # TF=0 isolates the contact from the cross derivative of diffusion charge.
        # Where the resistance depends on the bias, ngspice has it as a B source
        # of the same equation (run 2027-01-02): of a B source it takes the
        # slopes by the junction voltages, which it leaves out of its RBM.
        for sign, vb, temp, params, ib, ac, noise in (
                (1, .72, 27, "", 1.10426424e-5, complex(-6.93661303, .53444113), 1.50399715e-8),
                (1, .72, 27, "RBM=0", 1.09782028e-5, complex(-6.89961375, .54189226), 1.54053600e-8),
                (-1, .72, 27, "RBM=30", 1.09859151e-5, complex(-6.90408615, .54100438), 1.53621429e-8),
                (-1, .76, 65, "RBM=30 IRB=15u", 2.22156103e-4, complex(-41.05408878, 3.15848649), 5.39738551e-8)):
            with self.subTest(sign=sign, temp=temp, params=params):
                kind = "NPN" if sign == 1 else "PNP"
                result, _ = self.run_deck(
                    f"base spreading resistance\nVcc supply 0 {sign*5}\nRc supply out 180\n"
                    f"Vb base 0 DC {sign*vb} AC 1\nQ1 out base 0 qm\n.model qm {kind}(IS=1e-15 BF=100 "
                    f"VAF=35 IKF=.02 CJE=5p CJC=2p TF=0 RB=250 {params})\nCout out 0 45p\n"
                    f".options temp={temp} reltol=1e-8\n.op\n.ac lin 1 1meg 1meg\n"
                    ".print ac vr(out) vi(out)\n.noise v(out) Vb lin 2 1meg 2meg\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                current = re.search(r"^I\(Vb\) = (\S+)", result.stdout, re.M)
                self.assertIsNotNone(current, result.stdout)
                self.assertAlmostEqual(float(current[1]) / (-sign*ib), 1, delta=1e-4)
                _, rows = self.table(result.stdout, "AC Analysis Table")
                self.assertLess(abs(complex(*rows[0][1:]) / ac - 1), 1e-4)
                spectrum = result.stdout.split("=== Noise Analysis ===\n")[1].splitlines()[1]
                self.assertAlmostEqual(float(spectrum.split()[1]) / noise, 1, delta=1e-4)

    def test_bipolar_collector_drive_changes_base_emitter_diffusion_charge(self):
        # All three terminals are voltage-clamped. With no CJC or TR, the
        # collector supplies no displacement current. Its small-signal
        # voltage still changes Qbe through the normalized base charge.
        # The following 1 MHz emitter currents are from ngspice-47.
        for model, sign, temp, vb, vc, params, emitter in (
                ("NPN", 1, 27, .72, 3, "VAF=25", 3.087926087e-6),
                ("PNP", -1, 65, .6, .1, "IKR=20u", 4.083688113e-5)):
            with self.subTest(model=model):
                result, _ = self.run_deck(f"collector drive\nVb b 0 {sign*vb}\nVc c 0 DC {sign*vc} AC 1\n"
                    f"Ve e 0 0\nQ1 c b e qm\n.model qm {model}(IS=1e-15 BF=100 TF=10n {params})\n"
                    f".options temp={temp} reltol=1e-8\n.ac lin 1 1meg 1meg\n"
                    ".print ac ii(Ve) ii(Vb) ii(Vc)\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                _, rows = self.table(result.stdout, "AC Analysis Table")
                _, ie, ib, ic = rows[0]
                self.assertAlmostEqual(ie / emitter, 1, delta=3e-5)
                self.assertAlmostEqual(ib / emitter, -1, delta=3e-5)
                self.assertLess(abs(ic), 1e-15)

    def test_bipolar_excess_phase_rotates_the_collector_transconductance(self):
        # ngspice-47 at 100 MHz. The saturated PNP also has reverse
        # transport, Early and high-injection effects and modulated TF.
        for model, sign, temp, vb, vc, phase, drive, extra, expected in (
                ("NPN", 1, 27, .66, 1.56, 45, "e", "", complex(.004112316957, -.002211878891)),
                ("PNP", -1, 65, .65, .05, 120, "b",
                 "VAF=25 VAR=8 IKF=2m IKR=20u XTF=1.5 VTF=.6 ITF=.5m ISE=1f ISC=1f",
                 complex(.004665462447, .009076729723))):
            with self.subTest(model=model):
                ac, _ = self.run_deck(f"excess phase\nVb b 0 DC {sign*vb} AC {int(drive=='b')}\n"
                    f"Vc c 0 {sign*vc}\nVe e 0 DC 0 AC {int(drive=='e')}\nQ1 c b e qm\n"
                    f".model qm {model}(IS=1e-15 BF=100 BR=2 TF=1n TR=.2n CJC=1p PTF={phase} {extra})\n"
                    f".options temp={temp}\n.ac lin 1 100meg 100meg\n.print ac ir(Vc) ii(Vc)\n.end\n")
                self.assertEqual(ac.returncode, 0, ac.stdout + ac.stderr)
                _, rows = self.table(ac.stdout, "AC Analysis Table")
                self.assertLess(abs(complex(*rows[0][1:]) / expected - 1), 4e-5)

    def test_bipolar_excess_phase_delays_forward_transport_on_a_ramp(self):
        # ngspice-47 sampled on its accepted 10 ps maximum steps. The
        # second circuit varies base charge by moving only the collector.
        for model, sign, b0, b1, c0, c1, phase, extra, first, last in (
                ("PNP", -1, .63, .68, 1.5, 1.5, 120, "", .0006439996521, .001908841634),
                ("NPN", 1, .68, .68, .05, .25, 45,
                 "VAF=25 VAR=8 IKF=2m IKR=20u XTF=1.5 VTF=.6 ITF=.5m", -.0009596340911, -.001268692486)):
            with self.subTest(model=model):
                def ramp(start, end):
                    return f"PWL(0 {sign*start} 4n {sign*start} 6n {sign*end} 20n {sign*end})"
                result, _ = self.run_deck(f"delayed collector current\nVb b 0 {ramp(b0,b1)}\n"
                    f"Vc c 0 {ramp(c0,c1)}\nVe e 0 0\nQ1 c b e qm\n"
                    f".model qm {model}(IS=1e-15 BF=100 BR=2 TF=2n PTF={phase} {extra})\n"
                    ".options temp=65 reltol=1e-9 method=trap\n.tran .01n 12n 0 .01n\n"
                    ".meas tran edge find i(Vc) at=6.5n\n.meas tran tail find i(Vc) at=11n\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                for name, expected in (("edge", first), ("tail", last)):
                    sample = re.search(r"^" + name + r"\s*=\s*(\S+)", result.stdout, re.M)
                    self.assertIsNotNone(sample, result.stdout)
                    self.assertAlmostEqual(float(sample[1]), expected, delta=6e-7)

    def test_bsim4_fractional_parallel_and_current_multipliers(self):
        # ngspice-47. M scales both channel current and terminal charge.
        # MULT_I changes the current, including the contact conductance.
        for sign, vg, vd, vb, nf, copies, mult_i, card, squares, expected in (
                (1, .95, .035, -.13, 1, .5, 1, "TNOIMOD=0 NTNOI=1 KF=0", "",
                 (-1.631112687e-5, -5.204921126e-5, -2.632454190e-8, 2.960096916e-12)),
                (-1, .78, -.26, -.39, 3, .125, .73, "TNOIMOD=0 NTNOI=0 KF=1.5e-21 AF=.85 EF=1.3",
                 "NRD=.8 NRS=1.6", (-1.604160408e-5, 5.316149402e-5, -5.795884177e-9, 5.372916627e-7)),
                (1, 1.08, .82, -.18, 3, 1, .0002, "TNOIMOD=0 NTNOI=1 KF=0", "",
                 (-5.411389805e-8, -1.895395493e-7, -4.436043257e-8, 5.775540409e-14)),
                (-1, 1.08, .82, -.18, 1, .4, .00025, "TNOIMOD=1 RNOIA=.65 RNOIB=.32 KF=0",
                 "NRD=.8 NRS=1.6", (2.781124958e-8, -9.115219819e-8, -1.721640949e-8, 3.428749730e-14))):
            with self.subTest(copies=copies, mult_i=mult_i):
                kind = "NMOS" if sign == 1 else "PMOS"
                result, _ = self.run_deck(
                    f"BSIM4 fractional multipliers\nVd d 0 {sign*vd}\nVg g 0 {sign*vg} AC 1\n"
                    f"Vs s 0 0\nVb b 0 {sign*vb}\nHprobe out 0 Vd 1\n"
                    f"M1 d g s b ch W=2.4u L=.25u NF={nf} M={copies} MULT_I={mult_i} {squares}\n"
                    f".model ch {kind} LEVEL=14 VTH0={sign*.49} U0=.064 TOXE=3n RDSW=180 RDSWMIN=30 "
                    f"RSH=25 CGSO=250p CGDO=160p CGBO=15p CAPMOD=1 XPART=.5 FNOIMOD=0 {card}\n"
                    ".options temp=55 tnom=27 reltol=1e-9 abstol=1e-18 gmin=1e-14\n"
                    ".op\n.ac lin 1 1meg 1meg\n.print ac ir(Vd) ii(Vg)\n.noise v(out) Vg dec 1 100 10k\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                dc = re.search(r"^I\(Vd\) = (\S+)", result.stdout, re.M)[1]
                ac = re.search(r"^(?:1e\+06|1000000)\t(\S+)\t(\S+)", result.stdout, re.M).groups()
                noise = re.search(r"^100\t(\S+)\t", result.stdout, re.M)[1]
                for value, ref in zip((dc, *ac, noise), expected, strict=True):
                    self.assertAlmostEqual(float(value), ref, delta=3e-5 * abs(ref))

    def test_bsim4_diffusion_sheet_resistance_at_each_terminal(self):
        # BSIM4 12.2.2, ngspice-47. Positive square counts produce physical
        # resistors including their Johnson noise. RGEOMOD=0 leaves an
        # unspecified terminal shorted even when RSH is positive.
        for sign, vg, vd, vb, nf, copies, mult, squares, expected in (
                (1, .99, .036, -.13, 1, 1, 1, "NRD=.75 NRS=2.25",
                 (-2.419745682e-5, -6.060943516e-5, 3.573383676e-12)),
                (-1, .71, -.28, -.4, 3, 2, 1.6, "NRS=2.25",
                 (-3.613004759e-4, 1.596097793e-3, 5.835381478e-12)),
                (1, 1.14, .82, -.2, 3, 2, 1, "NRD=.75",
                 (-5.049617632e-4, -1.573530873e-3, 5.511481393e-12)),
                (-1, .99, .036, -.13, 1, 2, 1.6, "",
                 (9.430409822e-5, -2.842864491e-4, 7.079623078e-12))):
            with self.subTest(sign=sign, squares=squares):
                kind = "NMOS" if sign == 1 else "PMOS"
                result, _ = self.run_deck(
                    f"BSIM4 diffusion sheet resistance\nVd d 0 {sign*vd}\nVg g 0 {sign*vg} AC 1\n"
                    f"Vs s 0 0\nVb b 0 {sign*vb}\nH1 out 0 Vd 1\n"
                    f"M1 d g s b ch W=1.8u L=.22u NF={nf} M={copies} MULT_I={mult} {squares}\n"
                    f".model ch {kind} LEVEL=14 VTH0={sign*.5} TOXE=3n U0=.065 RDSW=140 "
                    "RDSWMIN=30 RSH=88 FNOIMOD=0 KF=0 TNOIMOD=0\n"
                    ".options temp=60 tnom=27 gmin=1e-12\n.op\n.ac lin 1 1k 1k\n.print ac ir(Vd)\n"
                    ".noise v(out) Vg dec 1 10 1000\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertIsNone(re.search(r"(?i)'rsh' is not used", result.stderr))
                measured = [float(re.search(pattern, result.stdout, re.M)[1])
                            for pattern in (r"^I\(Vd\) = (\S+)", r"^1000\t(\S+)", r"^10\t(\S+)")]
                for value, ref in zip(measured, expected, strict=True):
                    self.assertAlmostEqual(value, ref, delta=3e-5 * abs(ref))

    def test_bsim4_junction_layout_cards_and_local_overrides(self):
        # BSIM4 table 12.1 and ngspice-47. Exercise model and instance
        # selection and overrides for only one area or one isolation edge.
        for sign, nf, mini, bias, model_geo, instance, offsets, expected in (
                (1, 2, 1, .28, 2, "", "DMDG=170n DMCGT=20n DMCI=80n",
                 (7.22322155e-08, 1.50552604e-07, 7.82089941e-08, 1.44309958e-07)),
                (-1, 4, 0, -.42, 3, "GEOMOD=10", "DMDG=170n DMCGT=20n DMCI=80n",
                 (1.85202107e-12, 2.81570379e-12, 5.89536793e-08, 8.36050362e-08)),
                (-1, 3, 1, .28, 4, "AS=.025p PD=4.15u", "DMDG=180n DMCGT=25n",
                 (-8.15870043e-08, -1.30744866e-07, 5.01538101e-08, 1.12318493e-07)),
                (1, 3, 1, .28, 8, "AS=0 PD=0", "DMDG=180n DMCGT=0 DMCI=0",
                 (7.45448787e-08, 1.01609095e-07, 4.21914813e-08, 9.74605733e-08))):
            with self.subTest(geometry=model_geo, instance=instance):
                kind = "NMOS" if sign == 1 else "PMOS"
                result, _ = self.run_deck(
                    f"BSIM4 junction layout\nVd d 0 0\nVs s 0 0\nVb b 0 {sign*bias} AC 1\n"
                    f"Vg g 0 {-sign}\nM1 d g s b ch L=.18u W=2.4u NF={nf} MIN={mini} {instance}\n"
                    f".model ch {kind} LEVEL=14 VTH0={sign*.5} XW=30n DWJ=50n CF=0 "
                    f"CGSO=0 CGDO=0 CGBO=0 XPART=-1 PERMOD=1 GEOMOD={model_geo} DMCG=120n "
                    f"{offsets} JSD=.16 JSWS=2e-7 JSWD=3e-7 "
                    "JSWGS=6e-7 JSWGD=9e-7 CJS=.023 CJD=.017 CJSWS=.8n CJSWD=1.6n "
                    "CJSWGS=2.5n CJSWGD=4n\n.options temp=27 tnom=27 gmin=1e-12 "
                    f"reltol=1e-9 abstol=1e-16\n.dc Vb {sign*bias} {sign*bias} 1\n.print dc i(Vs) i(Vd)\n"
                    ".ac lin 1 1meg 1meg\n.print ac ii(Vs) ii(Vd)\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                _, dc = self.table(result.stdout, "DC Sweep Table")
                _, ac = self.table(result.stdout, "AC Analysis Table")
                for got, ref in zip((*dc[0][1:], *ac[0][1:]), expected, strict=True):
                    self.assertAlmostEqual(got, ref, delta=2e-5 * abs(ref))

    def test_bsim4_size_dependent_iv_cv_and_diffusion_geometry(self):
        # ngspice-47, BSIM4 section 1.3. Gate and body excitation distinguish
        # the current, intrinsic charge and diffusion dimensions of each finger.
        transport = "LL=2.7e-15 LW=2.4e-15 LWL=3.6e-22 WL=2.7e-15 WW=2.4e-15 WWL=3.6e-22"
        charge = ("DLC=8n DWC=20n DWJ=30n LLC=1.62e-15 LWC=1.44e-15 LWLC=2.16e-22 "
                  "WLC=3.645e-15 WWC=3.24e-15 WWLC=4.86e-22")
        zero_charge = "LLC=0 LWC=0 LWLC=0 WLC=0 WWC=0 WWLC=0"
        for sign, length, width, nf, port, coeffs, expected in (
                (1, .16, 1.2, 3, "g", transport,
                 (-5.73971696e-5, -5.31659914e-4, -1.04366913e-8, 4.77203356e-9)),
                (-1, .16, 1.2, 3, "b", charge,
                 (5.06389358e-5, -4.82673549e-5, 8.97667453e-10, 4.23053304e-8)),
                (-1, .16, 1.8, 1, "g", transport + " " + zero_charge,
                 (1.01886269e-4, -8.18032117e-4, -2.12436865e-8, 9.73237771e-9)),
                (1, .44, 1.2, 3, "b", transport + " " + charge,
                 (-3.33839578e-5, -2.95244833e-5, 2.55671638e-9, 4.42809495e-8))):
            with self.subTest(sign=sign, length=length, port=port, coeffs=coeffs):
                kind = "NMOS" if sign == 1 else "PMOS"
                result, _ = self.run_deck(
                    f"BSIM4 size corrections\nVd d 0 {sign*.65}\nVg g 0 {sign*.86} AC {int(port == 'g')}\n"
                    f"Vs s 0 0\nVb b 0 {-sign*.2} AC {int(port == 'b')}\n"
                    f"M1 d g s b ch W={width}u L={length}u NF={nf} AD=1p AS=1p PS=3.1u PD=3.7u\n"
                    f".model ch {kind} LEVEL=14 VTH0={sign*.48} U0=.067 TOXE=3n CAPMOD=2 XPART=.5 "
                    "CF=0 CGSO=2e-10 CGDO=3e-10 CGBO=1e-10 RDSW=300 RDSWMIN=50 WR=.8 "
                    "CJS=0 CJD=0 CJSWS=.8n CJSWD=1.6n CJSWGS=2.5n CJSWGD=4n "
                    f"XL=30n XW=40n LINT=6n WINT=15n {coeffs}\n"
                    ".options temp=27 tnom=27 gmin=1e-12 reltol=1e-9 abstol=1e-16\n"
                    f".dc Vg {sign*.86} {sign*.86} 1\n.print dc i(Vd)\n"
                    ".ac lin 1 1meg 1meg\n.print ac ir(Vd) ii(Vg) ii(Vd)\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                _, dc = self.table(result.stdout, "DC Sweep Table")
                _, ac = self.table(result.stdout, "AC Analysis Table")
                for got, ref in zip((*dc[0][1:], *ac[0][1:]), expected, strict=True):
                    self.assertAlmostEqual(got, ref, delta=2e-5 * abs(ref))

    def test_bsim4_size_coefficients_cannot_collapse_effective_dimensions(self):
        # ngspice-47 accepts each isolated 20 nm dimension and rejects 0 or -20 nm.
        for formula, diagnostic in (
                ("LL={} LLC=0", "positive effective I-V"),
                ("WW={} WWC=0", "positive effective I-V"),
                ("LLC={}", "positive effective C-V"),
                ("WWC={} DWJ=-1u", "positive effective C-V"),
                ("WWC={} DWC=-1u DWJ=0", "positive effective junction width")):
            for magnitude, valid in (("4.9e-13", True), ("5e-13", False), ("5.1e-13", False)):
                with self.subTest(formula=formula, magnitude=magnitude):
                    result, _ = self.run_deck(
                        "BSIM4 geometry limit\nVd d 0 .2\nVg g 0 .8\n"
                        f"M1 d g 0 0 ch L=1u W=1u\n.model ch NMOS LEVEL=14 {formula.format(magnitude)}\n"
                        ".op\n.end\n")
                    if valid:
                        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    else:
                        self.assertGreater(result.returncode, 0)
                        self.assertIn(diagnostic, result.stderr)

    def test_bsim4_diffusion_width_of_junctions_and_series_resistance(self):
        # ngspice-47 bulk excitation. DWJ and its default DWC set the
        # physical gate edge and isolation perimeter of each finger.
        for sign, nf, bias, layout, edges, expected in (
                (1, 3, .24, "DWC=80n DWJ=115n", "PS=3.1u PD=3.7u",
                 (1.94109072e-8, 1.16552101e-8, 6.10332950e-8, 3.12508931e-8)),
                (-1, 2, -.6, "DWC=80n", "",
                 (1.96800000e-12, 1.81600000e-12, 3.08534559e-8, 2.54541011e-8))):
            with self.subTest(sign=sign, nf=nf):
                kind = "NMOS" if sign == 1 else "PMOS"
                result, _ = self.run_deck(
                    f"Diffusion width under body excitation\nVd d 0 0\nVs s 0 0\n"
                    f"Vb b 0 {sign*bias} AC 1\nVg g 0 {-sign*1.5}\n"
                    f"M1 d g s b ch W=1.8u L=.22u NF={nf} {edges} AS=.01p AD=.01p\n"
                    f".model ch {kind} LEVEL=14 VTH0={sign*.5} TOXE=3n XPART=-1 CF=0 "
                    f"CGSO=0 CGDO=0 CGBO=0 XW=20n WINT=30n PERMOD=1 {layout} "
                    "CJS=0 CJD=0 CJSWS=.8n CJSWD=1.6n CJSWGS=2.5n CJSWGD=4n "
                    "JSS=0 JSD=0 JSWS=2e-7 JSWD=3e-7 JSWGS=6e-7 JSWGD=9e-7 "
                    "MJS=.4 MJSWS=.4 MJSWGS=.4 PBS=.85 PBSWS=.85 PBSWGS=.85\n"
                    f".dc Vb {sign*bias} {sign*bias} 1\n.print dc i(Vd) i(Vs)\n"
                    ".ac lin 1 1meg 1meg\n.print ac ii(Vd) ii(Vs)\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                _, dc = self.table(result.stdout, "DC Sweep Table")
                _, ac = self.table(result.stdout, "AC Analysis Table")
                for got, ref in zip((*dc[0][1:], *ac[0][1:]), expected, strict=True):
                    self.assertAlmostEqual(got, ref, delta=2e-5 * abs(ref))

        # BSIM4 5.17. WR scales the internal diffusion resistance with WeffCJ.
        with self.subTest(effect="series resistance"):
            result, _ = self.run_deck(
                "PMOS diffusion resistance\nVg g 0 -1.3 AC 1\nVd d 0 -.9\nVb b 0 .1\n"
                "M1 d g 0 b ch W=1.8u L=.22u NF=3\n.model ch PMOS LEVEL=14 VTH0=-.5 "
                "TOXE=3n U0=.06 XW=20n WINT=30n DWC=80n DWJ=115n WR=1.4 RDSW=400 "
                "RDSWMIN=70 PRWG=.35 PRWB=.1 JSS=0 JSD=0\n"
                ".dc Vg -1.3 -1.3 1\n.print dc i(Vd)\n"
                ".ac lin 1 1meg 1meg\n.print ac ir(Vd)\n.end\n")
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            _, dc = self.table(result.stdout, "DC Sweep Table")
            _, ac = self.table(result.stdout, "AC Analysis Table")
            self.assertAlmostEqual(dc[0][1], 3.00299353e-4, delta=6e-9)
            self.assertAlmostEqual(ac[0][1], -5.92643443e-4, delta=1.2e-8)

    def test_bsim4_rejects_nonpositive_junction_width(self):
        # ngspice-47 stops device setup when WeffCJ reaches zero.
        for reduction in ("500n", "510n"):
            with self.subTest(reduction=reduction):
                result, _ = self.run_deck(
                    "BSIM4 diffusion width limit\nVd d 0 .3\nVg g 0 1\n"
                    f"M1 d g 0 0 ch W=1u L=.2u\n.model ch NMOS LEVEL=14 DWJ={reduction}\n"
                    ".op\n.end\n")
                self.assertGreater(result.returncode, 0)
                self.assertIn("positive effective junction width", result.stderr)

    def test_bsim4_pocket_implant_threshold_shift(self):
        # BSIM4 2.20–2.22, ngspice-47. With NFACTOR, CDSC and CIT zero
        # the swing factor is one, isolating the pocket and asymmetric terms.
        for sign, mode, temp, vg, vd, vb, length, pocket, expected in (
                (1, 0, -20, .67, .35, -.2, .5, "DVTP0=50n DVTP1=1.7",
                 (-3.82821167e-6, -7.79675377e-5, -3.47010520e-8)),
                (1, 2, -20, .82, 1.1, -.1, .18, "DVTP4=2.1 DVTP5=.055",
                 (-8.26089806e-5, -5.22996518e-4, -2.33372258e-8)),
                (-1, 2, 80, .33, -.35, -.55, .18,
                 "DVTP0=50n DVTP1=1.7 DVTP2=2e-4 DVTP3=.28 DVTP4=1.6 DVTP5=.02",
                 (-5.57629824e-6, 1.10690485e-4, -2.11554544e-8))):
            with self.subTest(pocket=pocket, sign=sign):
                kind = "NMOS" if sign == 1 else "PMOS"
                result, _ = self.run_deck(
                    f"BSIM4 pocket implant\nVg g 0 {sign*vg} AC 1\n"
                    f"Vd d 0 {sign*vd}\nVb b 0 {sign*vb}\nM1 d g 0 b ch W=1u L={length}u\n"
                    f".model ch {kind} LEVEL=14 TOXE=3n VTH0={sign*.45} U0=.06 TNOM=27 "
                    f"TEMPMOD={mode} AT=0 UA1=0 UB1=0 UC1=0 UD1=0 "
                    f"NFACTOR=0 CDSC=0 CDSCB=0 CDSCD=0 CIT=0 {pocket}\n"
                    f".options TEMP={temp} RELTOL=1e-9 ABSTOL=1e-16\n"
                    f".dc Vg {sign*vg} {sign*vg} 1\n.print dc i(Vd)\n"
                    ".ac lin 1 1meg 1meg\n.print ac ir(Vd) ii(Vg)\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                _, dc = self.table(result.stdout, "DC Sweep Table")
                _, ac = self.table(result.stdout, "AC Analysis Table")
                for got, ref in zip((dc[0][1], *ac[0][1:]), expected, strict=True):
                    self.assertAlmostEqual(got, ref, delta=3e-5 * abs(ref))

    def test_bsim4_threshold_and_offset_temperature_coefficients(self):
        # BSIM4 13.3, 13.4, 13.6 and 13.7. ngspice-47 at two
        # temperatures under unit gate excitation (DC I, AC gm and AC Igate).
        for sign, temp, vg, vd, vb, coefficients, expected in (
                (1, 80, .42, .65, -.2, "TVOFF=.008 TNFACTOR=1.2 TETA0=.16 TVOFFCV=.012",
                 (-1.43167010e-8, -4.05426938e-7, -1.53479244e-8)),
                (-1, -20, .42, .65, -.2, "TVOFF=.008 TNFACTOR=1.2 TETA0=.16 TVOFFCV=.012",
                 (2.78173720e-11, -1.12547512e-9, -1.53629633e-8)),
                (-1, 80, .65, .9, -.1, "TVOFFCV=.012",
                 (4.04750322e-6, -9.19572041e-5, -1.53586786e-8))):
            with self.subTest(sign=sign, temp=temp, coefficients=coefficients):
                kind = "NMOS" if sign == 1 else "PMOS"
                result, _ = self.run_deck(
                    f"BSIM4 threshold temperature\nVg g 0 {sign*vg} AC 1\n"
                    f"Vd d 0 {sign*vd}\nVb b 0 {sign*vb}\nM1 d g 0 b ch W=1u L=.1u\n"
                    f".model ch {kind} LEVEL=14 TOXE=3n VTH0={sign*.5} U0=.067 TNOM=27 "
                    f"VOFF=-.08 VOFFCV=.065 NFACTOR=1.1 ETA0=.09 {coefficients}\n"
                    f".options TEMP={temp} RELTOL=1e-9 ABSTOL=1e-16\n"
                    f".dc Vg {sign*vg} {sign*vg} 1\n.print dc i(Vd)\n"
                    ".ac lin 1 1meg 1meg\n.print ac ir(Vd) ii(Vg)\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                _, dc = self.table(result.stdout, "DC Sweep Table")
                _, ac = self.table(result.stdout, "AC Analysis Table")
                for got, ref in zip((dc[0][1], *ac[0][1:]), expected, strict=True):
                    self.assertAlmostEqual(got, ref, delta=3e-5 * abs(ref))

    def test_bsim4_junction_depletion_temperature_and_body_drive(self):
        # BSIM4 11.2, 13.6 and ngspice-47. The two diffusion areas and
        # perimeters differ, with separate bottom, isolation and gate edges.
        model = ("TOXE=3n XPART=-1 CF=0 CGSO=0 CGDO=0 CGBO=0 CJS=.006 CJD=.008 "
                 "CJSWS=7e-10 CJSWD=9e-10 CJSWGS=8e-10 CJSWGD=5e-10 PBS=.85 PBD=.95 "
                 "PBSWS=.72 PBSWD=.9 PBSWGS=.75 PBSWGD=.8 MJS=.45 MJD=.52 MJSWS=.28 "
                 "MJSWD=.35 MJSWGS=.38 MJSWGD=.42 TCJ=.003 TCJSW=.005 TCJSWG=.004 "
                 "TPB=.002 TPBSW=.001 TPBSWG=.0015")
        instance = "M1 d g s b ch W=2u L=.35u AD=4p AS=2p PD=6u PS=5u"
        for sign, temp, bias, nf, expected in (
                (1, 80, .2, 3, (47.94175082, 20.62895876, -68.57070958)),
                (-1, -20, -.6, 1, (24.67778856, 10.68189085, -35.35967941))):
            with self.subTest(sign=sign, temp=temp):
                kind = "NMOS" if sign == 1 else "PMOS"
                result, _ = self.run_deck(
                    f"BSIM4 body excitation\nVb b 0 0 AC 1\nVd d 0 {-sign*bias}\nVs s 0 {-sign*bias}\n"
                    f"Vg g 0 {-sign}\n{instance} NF={nf}\n.model ch {kind} LEVEL=14 VTH0={sign*.5} "
                    f"{model}\n.options TEMP={temp} TNOM=27\n.ac lin 1 1meg 1meg\n"
                    ".print ac ii(Vd) ii(Vs) ii(Vb)\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                _, rows = self.table(result.stdout, "AC Analysis Table")
                for current, capacitance in zip(rows[0][1:], expected, strict=True):
                    self.assertAlmostEqual(current * 1e15 / (2 * math.pi * 1e6), capacitance,
                                           delta=1e-4)
        with self.subTest(analysis="transient"):
            result, _ = self.run_deck(
                "BSIM4 resistive body drive\nVdrive in 0 PWL(0 -.9 .2n -.9 .8n .18 1.3n .18 "
                "1.9n -.8 2.6n -.8)\nRload in b 5k\nVd d 0 0\nVs s 0 0\nVg g 0 -1.2\n"
                f"{instance}\n.model ch NMOS LEVEL=14 VTH0=.5 {model}\n"
                ".options TEMP=80 TNOM=27 METHOD=trap RELTOL=1e-6 ABSTOL=1e-13 VNTOL=1e-9\n"
                ".tran 2p 2.6n 0 2p\n.meas tran rising find v(b) at=.98n\n"
                ".meas tran falling find v(b) at=1.76n\n.end\n")
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            for label, expected in (("rising", -.0382135), ("falling", -.207980)):
                sample = re.search(rf"^{label}\s*=\s*(\S+)", result.stdout, re.MULTILINE)
                self.assertIsNotNone(sample, result.stdout)
                self.assertAlmostEqual(float(sample[1]), expected, delta=8e-5)

    def test_bsim4_ldd_overlap_capacitance_at_bias(self):
        # ngspice-47, signed capacitance in fF under a unit gate excitation.
        for sign, vg, vd, vb, cap, extra, reference in (
                (1, .35, .7, -.15, 2, "CKAPPAS=.35 CKAPPAD=.8",
                 (2.558004921, -1.144581728, -1.058250345, -.355172848)),
                (-1, -.7, .6, -.15, 1, "CKAPPAS=.35",
                 (2.967779833, -.468634255, -.385810311, -2.113335268)),
                (1, 0, 0, 0, 2, "CKAPPAS=.01 CKAPPAD=.015",
                 (2.314750201, -1.123421528, -.674052917, -.517275756))):
            with self.subTest(sign=sign, cap=cap, extra=extra):
                kind = "NMOS" if sign == 1 else "PMOS"
                result, _ = self.run_deck(
                    f"BSIM4 bias-dependent overlaps\nVg g 0 {sign*vg} AC 1\n"
                    f"Vd d 0 {sign*vd}\nVs s 0 0\nVb b 0 {sign*vb}\nM1 d g s b ch W=1.2u L=.18u\n"
                    f".model ch {kind} LEVEL=14 TOXE=3n VTH0={sign*.5} U0=.067 CF=0 CAPMOD={cap} "
                    f"CGSO=0 CGDO=0 CGBO=0 CGSL=.9n CGDL=1.5n {extra}\n"
                    ".ac lin 1 1meg 1meg\n.print ac ii(Vg) ii(Vd) ii(Vs) ii(Vb)\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                _, rows = self.table(result.stdout, "AC Analysis Table")
                for current, expected in zip(rows[0][1:], reference, strict=True):
                    self.assertAlmostEqual(-current * 1e15 / (2 * math.pi * 1e6), expected, delta=2e-5)

    def test_bsim4_ldd_overlaps_charge_the_gate_through_a_resistor(self):
        # ngspice-47 at 0.5 ps maximum step, charging both LDD overlaps.
        for method in ("trap", "bdf2", "tr-bdf2"):
            with self.subTest(method=method):
                result, _ = self.run_deck(
                    "BSIM4 LDD overlap charge\n"
                    "Vin in 0 PWL(0 -.4 .2n -.4 .8n 1.1 1.6n 1.1 2.2n -.4 2.6n -.4)\n"
                    "Rg in g 80k\nVd d 0 .7\nVb b 0 -.2\nM1 d g 0 b ch W=2u L=.18u\n"
                    ".model ch NMOS LEVEL=14 TOXE=3n VTH0=.5 U0=.067 CAPMOD=2 CF=0 CGSO=.15n "
                    "CGDO=.3n CGBO=.1n CKAPPAS=.35 CKAPPAD=.8 CGSL=3n CGDL=1n\n"
                    f".options METHOD={method} RELTOL=1e-8 VNTOL=1e-12 ABSTOL=1e-15\n"
                    ".tran .5p 2.6n 0 .5p\n.meas tran rising find v(g) at=.9n\n"
                    ".meas tran falling find v(g) at=2.35n\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                for label, expected in (("rising", .299642), ("falling", .322416)):
                    sample = re.search(rf"^{label}\s*=\s*(\S+)", result.stdout, re.MULTILINE)
                    self.assertIsNotNone(sample, result.stdout)
                    self.assertAlmostEqual(float(sample[1]), expected, delta=1e-4)

    def test_bsim4_gate_overlap_defaults_and_cv_dimensions(self):
        # ngspice-47, a unit gate excitation at 1 MHz. The four terminal
        # capacitances are signed derivatives of terminal charge in fF.
        points = (
            ("NMOS", 1, -.6, .6, 1, 0, "",
             (3.105632557, -1.243126872, -1.243126872, -.619378813)),
            ("PMOS", -1, -.6, .6, 3, 2, "DLC=11n DWC=23n",
             (1.525137521, -.134464890, -.134464890, -1.256207742)),
            ("NMOS", 1, .5, .2, 1, 2, "DLC=4n DWC=9n CGSO=0 CGDO=1n",
             (1.529520428, -1.182571856, -.000847555, -.346101017)),
        )
        for kind, sign, vg, vd, nf, capmod, extra, expected in points:
            with self.subTest(kind=kind, extra=extra):
                result, _ = self.run_deck(
                    f"BSIM4 gate overlap\nVg g 0 {sign*vg} AC 1\nVd d 0 {sign*vd}\n"
                    f"Vs s 0 0\nVb b 0 {-sign*.15}\nM1 d g s b ch W=1.2u L=.18u NF={nf}\n"
                    f".model ch {kind} LEVEL=14 VTH0={sign*.5} U0=.067 TOXE=3n CF=0 "
                    f"CAPMOD={capmod} {extra}\n.ac lin 1 1meg 1meg\n"
                    ".print ac ii(Vg) ii(Vd) ii(Vs) ii(Vb)\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                _, rows = self.table(result.stdout, "AC Analysis Table")
                for current, capacitance in zip(rows[0][1:], expected, strict=True):
                    self.assertAlmostEqual(-current * 1e15 / (2 * math.pi * 1e6),
                                           capacitance, delta=2e-5)

    def test_bsim4_rejects_nonpositive_active_cv_geometry(self):
        # ngspice-47 rejects each card during device setup.
        for reduction in ("DLC=100n", "DWC=700n"):
            with self.subTest(reduction=reduction):
                result, _ = self.run_deck(
                    "BSIM4 active C-V geometry\nVg g 0 .5 AC 1\nVd d 0 .2\n"
                    "M1 d g 0 0 ch W=1.2u L=.18u\n"
                    f".model ch NMOS LEVEL=14 {reduction}\n.ac lin 1 1meg 1meg\n.end\n")
                self.assertGreater(result.returncode, 0)
                self.assertIn("positive effective C-V length and width", result.stderr)

    def test_bsim4_tempmod_two_and_three_transport(self):
        # ngspice-47 with explicit gate overlaps; unit AC gate excitation.
        for mode, kind, sign, temp, vg, vd, vb, current, gm in (
                (2, "NMOS", 1, 80, 1.3, 1.2, 0, -1.598963241e-4, -3.438683255e-4),
                (3, "NMOS", 1, 80, 1.3, 1.2, 0, -1.885183913e-4, -3.868158030e-4),
                (3, "PMOS", -1, -20, 1, .05, -.2, 1.902026581e-5, -7.460462770e-5)):
            with self.subTest(mode=mode, kind=kind, temp=temp):
                result, _ = self.run_deck(
                    f"BSIM4 transport temperature selectors\nVg g 0 {sign*vg} AC 1\n"
                    f"Vd d 0 {sign*vd}\nVb b 0 {sign*vb}\nM1 d g 0 b ch W=1u L=.18u\n"
                    f".model ch {kind} LEVEL=14 TOXE=3n VTH0={sign*.5} U0=.067 TEMPMOD={mode} "
                    "UA=1.4n UB=1.7e-18 UC=-3e-10 UD=3e17 UA1=.01 UB1=0 UC1=.02 UD1=.015 "
                    "VSAT=8e4 AT=.002 RDSW=150 RDSWMIN=40 PRT=.008 KT1=-.22 KT1L=1e-8 KT2=.07 "
                    f"CGSO=1n CGDO=1n\n.options temp={temp}\n.dc Vg {sign*vg} {sign*vg} 1\n"
                    ".print dc i(Vd)\n.ac lin 1 1meg 1meg\n.print ac ir(Vd)\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                for table, expected in (("DC Sweep Table", current), ("AC Analysis Table", gm)):
                    _, rows = self.table(result.stdout, table)
                    self.assertAlmostEqual(rows[0][1] / expected, 1.0, delta=4e-5)

    def test_bsim4_tempmod_one_transport_parameters(self):
        # ngspice-47 with a clamped drain. DC measures the device current,
        # and a unit gate excitation measures the real transconductance.
        for kind, sign, temp, vg, vd, vb, at, prt, ua1, uc1, ud1, current, gm in (
                ("NMOS", 1, 80, 1, 1, -.2, .002, 0, 0, 0, 0, -6.387306245e-5, -3.148564268e-4),
                ("PMOS", -1, -20, 1, .05, -.2, 0, .008, 0, 0, 0, 1.980925200e-5, -7.431629472e-5),
                ("NMOS", 1, 80, 1.3, 1.2, 0, .002, .008, .008, .015, .01, -1.616079862e-4, -3.494389765e-4)):
            with self.subTest(kind=kind, temp=temp, vg=vg):
                result, _ = self.run_deck(f"BSIM4 transport temperature\nVg g 0 {sign*vg} AC 1\n"
                    f"Vd d 0 {sign*vd}\nVb b 0 {sign*vb}\nM1 d g 0 b ch W=1u L=.18u\n"
                    f".model ch {kind} LEVEL=14 TOXE=3n VTH0={sign*.5} U0=.067 TNOM=27 TEMPMOD=1 "
                    f"UA=1.4n UB=1.7e-18 UC=-3e-10 UD=3e17 UA1={ua1} UB1=0 UC1={uc1} UD1={ud1} "
                    f"VSAT=8e4 AT={at} RDSW=150 RDSWMIN=40 PRT={prt}\n.options temp={temp}\n"
                    f".dc Vg {sign*vg} {sign*vg} 1\n.print dc i(Vd)\n.ac lin 1 1meg 1meg\n.print ac ir(Vd)\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                for table, expected in (("DC Sweep Table", current), ("AC Analysis Table", gm)):
                    _, rows = self.table(result.stdout, table)
                    self.assertAlmostEqual(rows[0][1] / expected, 1.0, delta=4e-5)

    def test_bsim4_ub1_of_tempmod_one_and_two(self):
        # UB (1 + UB1 (T - TNOM)), as in the BSIM4 4.8.3 code, and not the sum
        # of the manual (13.15). ngspice-47 (run 2026-12-24): the drain
        # current and the transconductance, with the default UB1 and others.
        for kind, sign, mode, temp, vg, vd, vb, card, current, gm in (
                ("NMOS", 1, 1, 110, 1.2, 1.2, 0, "", -1.19785963448e-4, -2.94763928146e-4),
                ("NMOS", 1, 2, -40, 1.2, 1.2, 0, "", -1.87164717280e-4, -4.94795353452e-4),
                ("PMOS", -1, 1, 110, 1.2, .05, -.3, "UB1=2e-3", 1.666277030025e-5, -2.61574162584e-5),
                ("PMOS", -1, 2, -40, 1, 1, 0, "UB1=2e-3", 9.122547808277e-5, -4.30350102049e-4),
                ("NMOS", 1, 2, 110, 1.2, .6, -.4, "UB1=-1.5e-3 MOBMOD=1 UC=-.03 UC1=1e-3",
                 -9.29686006320e-5, -2.51307565344e-4)):
            with self.subTest(kind=kind, mode=mode, temp=temp, card=card):
                result, _ = self.run_deck(
                    f"BSIM4 temperature coefficient of UB\nVg g 0 {sign*vg} AC 1\nVd d 0 {sign*vd}\n"
                    f"Vb b 0 {sign*vb}\nM1 d g 0 b ch W=1u L=.18u\n"
                    f".model ch {kind} LEVEL=14 TOXE=3n VTH0={sign*.5} U0=.05 TNOM=27 TEMPMOD={mode} "
                    f"UA=1.4n UB=1.7e-18 UC=-3e-10 UA1=1e-3 UC1=2e-3 VSAT=8e4 AT=1e-3 {card}\n"
                    f".options temp={temp} reltol=1e-9 abstol=1e-17\n"
                    f".dc Vg {sign*vg} {sign*vg} 1\n.print dc i(Vd)\n.ac lin 1 1meg 1meg\n.print ac ir(Vd)\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                for table, expected in (("DC Sweep Table", current), ("AC Analysis Table", gm)):
                    _, rows = self.table(result.stdout, table)
                    self.assertAlmostEqual(rows[0][1] / expected, 1.0, delta=1e-5)

    def test_bsim4_tempmod_one_saturation_velocity_at_selected_temperature(self):
        # ngspice-47. The first card gives VSAT(T) = 3680 m/s. For the
        # second, testing at 27 C before applying TEMP would reject the card.
        for nominal, temp, at, expected in ((27, 80, .018, -1.829487104e-5),
                                            (0, -20, .05, -1.297158006e-4),
                                            (27, 80, .02, None)):
            with self.subTest(nominal=nominal, temp=temp, at=at):
                result, _ = self.run_deck(
                    "BSIM4 selected operating temperature\nVg g 0 1\nVd d 0 1\nVb b 0 -.2\n"
                    "M1 d g 0 b ch W=1u L=.18u\n.model ch NMOS LEVEL=14 TOXE=3n VTH0=.5 "
                    f"U0=.067 TEMPMOD=1 VSAT=8e4 AT={at} UB1=0 TNOM={nominal}\n"
                    f".options TEMP={temp}\n.dc Vg 1 1 1\n.print dc i(Vd)\n.end\n")
                if expected is None:
                    self.assertGreater(result.returncode, 0)
                    self.assertIn("VSAT at the operating temperature", result.stderr)
                else:
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    _, rows = self.table(result.stdout, "DC Sweep Table")
                    self.assertAlmostEqual(rows[0][1] / expected, 1.0, delta=1e-5)

    def test_bsim4_tempmod_one_transient_loaded_drain(self):
        # ngspice-47, a 5 kohm load at 80 C. The samples cover a moving
        # operating point and the plateau. Both gate overlaps are explicit.
        result, _ = self.run_deck(
            "BSIM4 pulsed gate at 80 C\nVs rail 0 1.2\nRd rail d 5k\n"
            "Vg g 0 PWL(0 .45 1n .45 2n 1.2 4n 1.2 5n .45 6n .45)\nVb b 0 -.1\n"
            "M1 d g 0 b ch W=1u L=.18u\n.model ch NMOS LEVEL=14 VTH0=.5 TOXE=3n U0=.067 "
            "TEMPMOD=1 UA=1.4n UB=1.7e-18 UC=-3e-10 UD=3e17 UA1=.008 UB1=0 UC1=.015 "
            "UD1=.01 VSAT=8e4 AT=.002 RDSW=150 RDSWMIN=40 PRT=.008 CGSO=1n CGDO=1n CGBO=0\n"
            ".options TEMP=80 METHOD=trap RELTOL=1e-8 ABSTOL=1e-15 VNTOL=1e-12\n"
            ".tran 5p 6n 0 5p\n.meas tran ramp find v(d) at=1.6n\n"
            ".meas tran plateau find v(d) at=3n\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        for label, expected in (("ramp", 1.05614), ("plateau", .669238)):
            sample = re.search(rf"^{label}\s*=\s*(\S+)", result.stdout, re.MULTILINE)
            self.assertIsNotNone(sample, result.stdout)
            self.assertAlmostEqual(float(sample[1]), expected, delta=5e-5)

    def test_bsim4_capmod_zero_depletion_and_channel_partition(self):
        # ngspice-47, external gate and drain capacitance in fF for a
        # unit gate excitation. All extrinsic capacitances are disabled.
        for kind, sign, vg, vd, vb, temp, card, cgg, cdg in (
                ("NMOS", 1, -.35, .1, 0, 27, "", .4770710134, 0.0),
                ("NMOS", 1, .9, .9, 0, 27, "XPART=1", 1.691153111, 0.0),
                ("PMOS", -1, .85, -.15, -.25, 75, "XPART=.5", 2.056721071, -1.022336378),
                ("NMOS", 1, .4, .1, -.2, 27, "VFBCV=-.7", .3419024843, 0.0)):
            with self.subTest(kind=kind, card=card):
                result, _ = self.run_deck(f"piecewise intrinsic charges\nVg g 0 {sign*vg} AC 1\n"
                    f"Vd d 0 {sign*vd}\nVb b 0 {sign*vb}\nM1 d g 0 b ch W=1u L=.18u\n"
                    f".model ch {kind} LEVEL=14 VTH0={sign*.5} TOXE=3n U0=.067 VSAT=8e4 CAPMOD=0 "
                    f"CGSO=0 CGDO=0 CGBO=0 CF=0 CJS=0 CJSWS=0 CJSWGS=0 {card}\n"
                    f".options temp={temp}\n.ac lin 1 1meg 1meg\n.print ac ii(Vg) ii(Vd)\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                _, rows = self.table(result.stdout, "AC Analysis Table")
                for current, expected in zip(rows[0][1:], (cgg, cdg), strict=True):
                    self.assertAlmostEqual(-current * 1e15 / (2 * math.pi * 1e6), expected, delta=2e-5)

    def test_bsim4_capmod_zero_gate_voltage_across_threshold(self):
        # ngspice-47: a 100 kOhm gate load makes both edges sensitive to
        # the depletion and inversion charges. Maximum transient step 2 ps.
        result, _ = self.run_deck("gate charge across threshold\nRg in g 100k\n"
            "Vi in 0 PWL(0 .3 .2n .3 .7n -.9 1.35n -.9 1.85n .3 2.5n .3)\nVd d 0 -.1\n"
            "Vb b 0 .15\nM1 d g 0 b ch W=1u L=.18u\n.model ch PMOS LEVEL=14 TOXE=3n VTH0=-.5 "
            "U0=.067 VSAT=8e4 CAPMOD=0 XPART=.5 CGSO=0 CGDO=0 CGBO=0 CF=0 CJS=0 CJSWS=0 CJSWGS=0\n"
            ".options method=trap temp=75 reltol=1e-8 vntol=1e-12 abstol=1e-15\n.tran 2p 2.5n 0 2p\n"
            ".meas tran down find v(g) at=.55n\n.meas tran up find v(g) at=1.9n\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        for name, ref in (("down", -.304528), ("up", .243896)):
            sample = re.search(rf"^{name}\s*=\s*(\S+)", result.stdout, re.M)
            self.assertIsNotNone(sample, result.stdout)
            self.assertAlmostEqual(float(sample[1]), ref, delta=1e-4)

    def test_bsim4_capmod_one_terminal_capacitances(self):
        # ngspice-47 at 1 MHz. With the four terminal voltages clamped and
        # extrinsic capacitances set to zero, -Im(I)/omega is dQ/dV in F.
        for kind, sign, temp, vg, vd, vb, partition, cv, drive, expected in (
                ("NMOS", 1, 27, .9, .9, 0, 0, 0, "g", (1.69934921, -.55307418, -.82854849, -.31772653)),
                ("NMOS", 1, 27, .9, 0, -.15, 0, 0, "d", (-.87434680, 1.04334633, .52055361, -.68955314)),
                ("PMOS", -1, 27, .9, -1e-7, -.15, 0, 0, "d", (-1.05363378, .63035112, .10755842, .31572424)),
                ("PMOS", -1, 75, .85, -.15, -.25, .5, 1, "d", (-2.11349464, 1.07209126, 1.07209126, -.03068787)),
                ("NMOS", 1, 27, .5, .05, 0, 1, 0, "b", (-.40437456, -.00003234, -.00032842, .40473532))):
            with self.subTest(kind=kind, drive=drive):
                sources = "".join(f"V{t} {t} 0 {sign*v} AC {int(t == drive)}\n"
                                  for t, v in zip("gdsb", (vg, vd, 0, vb), strict=True))
                result, _ = self.run_deck("BSIM4 intrinsic capacitances\n" + sources +
                    "M1 d g s b ch W=1u L=.18u\n"
                    f".model ch {kind} LEVEL=14 VTH0={sign*.5} TOXE=3n U0=.067 VSAT=8e4 "
                    f"CAPMOD=1 XPART={partition} CVCHARGEMOD={cv} CGSO=0 CGDO=0 CGBO=0 "
                    "CF=0 CJS=0 CJSWS=0 CJSWGS=0\n"
                    f".options temp={temp}\n.ac lin 1 1meg 1meg\n.print ac ii(Vg) ii(Vd) ii(Vs) ii(Vb)\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                _, rows = self.table(result.stdout, "AC Analysis Table")
                for current, ref_ff in zip(rows[0][1:], expected, strict=True):
                    ff = -current * 1e15 / (2 * math.pi * 1e6)
                    self.assertAlmostEqual(ff, ref_ff, delta=max(2e-6, 2e-3 * abs(ref_ff)))

    def test_bsim4_capmod_one_gate_charging_through_a_resistor(self):
        # ngspice-47, 100 kOhm gate load, a 2 ps maximum step. The two
        # samples exercise charging and discharging at different biases.
        result, _ = self.run_deck("BSIM4 gate charging\n"
            "Vi in 0 PWL(0 .3 .2n .3 .7n -.9 1.35n -.9 1.85n .3 2.5n .3)\n"
            "Rg in g 100k\nVd d 0 -.1\nVb b 0 .15\nM1 d g 0 b ch W=1u L=.18u\n"
            ".model ch PMOS LEVEL=14 TOXE=3n VTH0=-.5 U0=.067 VSAT=8e4 CAPMOD=1 XPART=.5 "
            "CVCHARGEMOD=1 CGSO=0 CGDO=0 CGBO=0 CF=0 CJS=0 CJSWS=0 CJSWGS=0\n"
            ".options method=trap temp=75 reltol=1e-8 vntol=1e-12 abstol=1e-15\n"
            ".tran 2p 2.5n 0 2p\n.meas tran falling find v(g) at=.55n\n"
            ".meas tran rising find v(g) at=1.9n\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        for name, voltage in (("falling", -.442431), ("rising", .242289)):
            measured = re.search(rf"^{name}\s*=\s*(\S+)", result.stdout, re.M)
            self.assertIsNotNone(measured, result.stdout)
            self.assertAlmostEqual(float(measured[1]), voltage, delta=4e-5)

    def test_bsim4_junction_trap_currents_and_conductances(self):
        # ngspice-47 with clamped physical source and drain terminals. The
        # gate-edge case has no diffusion area or ordinary junction current.
        for kind, sign, temp, bias, geom, model, drain, source, gd, gs in (
                ("NMOS", 1, 27, -3, "NF=2", "JTSSWGS=2n JTSSWGD=4n NJTSSWG=7 NJTSSWGD=14 "
                 "VTSSWGS=1.1 VTSSWGD=2.2 JTWEFF=.45u", -3.251679074e-12, -3.328366723e-12,
                 1.128264165e-12, 1.132100420e-12),
                ("PMOS", -1, 75, -1, "AS=2p AD=5p", "JTSS=.1 JTSD=.21 XTSS=.5 XTSD=.13 "
                 "TNJTS=.8 TNJTSD=-.1 NJTS=6 NJTSD=9 VTSS=.8 VTSD=1.4", 2.821990567e-11,
                 4.676816601e-11, 4.412122696e-11, 5.684666789e-11),
                # VT and the applied bias put the denominator exactly at
                # 0.001 * VT. The derivative still uses the rational branch.
                ("NMOS", 1, 27, 999 * 2**-20, "AS=2p AD=5p", "JTSS=.1 JTSD=.21 NJTS=6 NJTSD=9 "
                 "VTSS=.00095367431640625 VTSD=.00095367431640625", 1.033445045e-12,
                 2.005289181e-13, 7.529362005e-8, 2.780314344e-9),
                # The drain emission coefficient vanishes at startup (27 C)
                # but is finite at the circuit's selected temperature.
                ("NMOS", 1, -50, -1, "AS=2p AD=5p", "JTSS=.1 JTSD=.21 XTSS=.5 XTSD=.13 "
                 "TNOM=-123.075 TNJTS=.8 TNJTSD=-1 NJTS=6 NJTSD=9 VTSS=.8 VTSD=1.4", -1.392589537e-2,
                 -5.594784458e-3, 4.567924290e-6, 4.608537680e-5),
                ("NMOS", 1, 27, -1, "AS=2p AD=5p PS=4u PD=7u", "JTSS=.1 JTSSWS=1n JTSSWGS=2n "
                 "NJTS=6 NJTSSW=8 NJTSSWG=7 VTSS=.8 VTSSWS=1.4 VTSSWGS=1.1", -9.394615789e-12,
                 -4.387765411e-12, 1.237739961e-11, 5.600327600e-12)):
            with self.subTest(kind=kind, model=model):
                result, _ = self.run_deck("junction trap currents\nVd d 0 0\nVs s 0 0\n"
                    f"Vg g 0 {-2*sign}\nVb b 0 {sign*bias} AC 1\nM1 d g s b ch W=1u L=.18u {geom}\n"
                    f".model ch {kind} LEVEL=14 VTH0={sign*.5} {model}\n.options temp={temp}\n"
                    f".dc Vb {sign*bias} {sign*bias} 1\n.print dc i(Vd) i(Vs)\n"
                    ".ac lin 1 1k 1k\n.print ac ir(Vd) ir(Vs)\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                for name, ref in (("DC Sweep Table", (drain, source)), ("AC Analysis Table", (gd, gs))):
                    _, rows = self.table(result.stdout, name)
                    for measured, expected in zip(rows[0][1:], ref, strict=True):
                        self.assertAlmostEqual(measured / expected, 1.0, delta=3e-5)

    def test_bsim4_tunneling_with_resistively_loaded_diffusions(self):
        # ngspice-47, 75 C. A rising PMOS bulk voltage drives different
        # physical drain and source currents through their two load resistors.
        result, _ = self.run_deck("loaded junctions\nRd d 0 20k\nRs s 0 10k\nVg g 0 2\n"
            "Vb b 0 PWL(0 .4 2u .4 3u 2.5 12u 2.5)\nM1 d g s b ch W=1u L=.18u AS=2p AD=5p PS=4u PD=6u NF=2\n"
            ".model ch PMOS LEVEL=14 TOXE=3n VTH0=-.5 U0=.067 VSAT=8e4 JTSSWS=1m JTSSWD=2m "
            "JTSSWGS=.5m JTSSWGD=.8m NJTSSW=7 NJTSSWD=9 NJTSSWG=7 NJTSSWGD=13 JTWEFF=.4u\n"
            ".options temp=75 reltol=1e-8 abstol=1e-15 vntol=1e-12\n.tran .05u 12u 0 .05u\n"
            ".meas tran ramp find v(d) at=2.5u\n.meas tran settled find v(s) at=8u\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        for name, voltage, tolerance in (("ramp", .0458583, 1e-5), ("settled", .479158, 1e-6)):
            measured = re.search(rf"^{name}\s*=\s*(\S+)", result.stdout, re.M)
            self.assertIsNotNone(measured, result.stdout)
            self.assertAlmostEqual(float(measured[1]), voltage, delta=tolerance)

    def test_bsim4_junctions_with_reverse_breakdown(self):
        # ngspice-47 with both diffusions clamped and distinct source and
        # drain breakdown voltages. Mode 2 reaches the reverse current limit.
        for kind, sign, mode, bias, extra, current, conductance in (
                ("NMOS", 1, 0, -1.1, "", -2.603214407e-7, 1.006489476e-5),
                ("PMOS", -1, 2, -1.8, "NJS=1.3 NJD=1.1 XJBVS=.2 XJBVD=3",
                 .03269993556, .07029727415)):
            with self.subTest(kind=kind, mode=mode):
                result, _ = self.run_deck("body diode breakdown\nVd d 0 0\nVs s 0 0\n"
                    f"Vg g 0 {-2*sign}\nVb b 0 {sign*bias} AC 1\nM1 d g s b ch W=1u L=.18u AS=2p AD=5p\n"
                    f".model ch {kind} LEVEL=14 VTH0={sign*.5} JSD=.01 DIOMOD={mode} "
                    f"BVS=.45 BVD=.7 IJTHSREV=.001 IJTHDREV=.002 IJTHSFWD=.003 IJTHDFWD=.005 {extra}\n"
                    f".dc Vb {sign*bias} {sign*bias} 1\n.print dc i(Vd)\n"
                    ".ac lin 1 1k 1k\n.print ac ir(Vd)\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                for name, expected in (("DC Sweep Table", current), ("AC Analysis Table", conductance)):
                    _, rows = self.table(result.stdout, name)
                    self.assertAlmostEqual(rows[0][1] / expected, 1.0, delta=3e-5)

    def test_bsim4_body_diodes_with_diffusion_areas(self):
        # ngspice-47 DC terminal currents and real AC currents with a unit
        # bulk drive. Clamping both diffusions to zero isolates the diodes.
        for kind, sign, temp, bias, drain, source, gdrain, gsource in (
                ("NMOS", 1, 27, -.25, -2.50500e-13, -2.50200e-13, 1.0000012e-12, 1.0000005e-12),
                ("NMOS", 1, 27, .6, 5.93987181e-6, 2.37594908e-6, 2.29656216e-4, 9.18624871e-5),
                ("PMOS", -1, 75, .6, -2.26598020e-4, -9.06392082e-5, 7.55316953e-3, 3.02126781e-3)):
            with self.subTest(kind=kind, temp=temp, bias=bias):
                result, _ = self.run_deck("body diodes\nVd d 0 0\nVs s 0 0\n"
                    f"Vg g 0 {-2*sign}\nVb b 0 {sign*bias} AC 1\nM1 d g s b ch W=1u L=.18u AS=2p AD=5p\n"
                    f".model ch {kind} LEVEL=14 TOXE=3n VTH0={sign*.5} U0=.067 VSAT=8e4\n"
                    f".options temp={temp}\n.dc Vb {sign*bias} {sign*bias} 1\n.print dc i(Vd) i(Vs) i(Vb)\n"
                    ".ac lin 1 1k 1k\n.print ac ir(Vd) ir(Vs) ir(Vb)\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                for table, first, second in (("DC Sweep Table", drain, source),
                                             ("AC Analysis Table", gdrain, gsource)):
                    _, rows = self.table(result.stdout, table)
                    for got, ref in zip(rows[0][1:], (first, second, -first-second), strict=True):
                        self.assertAlmostEqual(got / ref, 1.0, delta=3e-5)

    def test_bipolar_substrate_diode_current_and_small_signal_response(self):
        # ngspice-47 has a DC substrate diode current. A clamped terminal
        # has zero AC conductance when the substrate capacitance is zero.
        for model, geometry, temp, ns, voltage, expected in (
                ("NPN", 1, 27, 1, .4, -1.040830320e-7),
                ("NPN", -1, 27, 1.4, .1, -1.187361892e-13),
                ("PNP", 1, 65, 1, .8, -4.354404788e-12),
                ("PNP", -1, 65, 1.4, .57, -4.157599521e-6)):
            with self.subTest(model=model, geometry=geometry, temp=temp):
                result, _ = self.run_deck("substrate diode\nVc c 0 0\nVb b 0 0\nVe e 0 0\n"
                    f"Vs s 0 DC {voltage} AC 1\nQ1 c b e s qm\n"
                    f".model qm {model}(ISS=2e-14 NS={ns} SUBS={geometry})\n.options temp={temp}\n"
                    ".op\n.ac lin 1 1meg 1meg\n.print ac ir(Vs) ii(Vs)\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                current = re.search(r"I\(Vs\)\s*=\s*(\S+)", result.stdout, re.I)
                self.assertIsNotNone(current, result.stdout)
                self.assertAlmostEqual(float(current[1]) / expected, 1, delta=3e-5)
                _, rows = self.table(result.stdout, "AC Analysis Table")
                self.assertLess(abs(complex(*rows[0][1:])), 1e-15)

    def test_bipolar_substrate_diode_current_tracks_a_transient_ramp(self):
        # ngspice-47, with CJS=0 to isolate conduction rather than charge.
        result, _ = self.run_deck("lateral substrate diode\n"
            "Vs s 0 PWL(0 .2 5n .2 25n .55 60n .55)\nRload out 0 1k\nQ1 0 out 0 s qm\n"
            ".model qm PNP(IS=1e-16 ISS=2e-14 NS=1.4 SUBS=-1)\n.options temp=65 reltol=1e-8\n"
            ".tran .02n 40n 0 .02n\n.meas tran ramp find v(out) at=20n\n"
            ".meas tran steady find v(out) at=40n\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        for label, expected in (("ramp", .000295991), ("steady", .00240087)):
            sample = re.search(r"^" + label + r"\s*=\s*(\S+)", result.stdout, re.M)
            self.assertIsNotNone(sample, result.stdout)
            self.assertAlmostEqual(float(sample[1]) / expected, 1, delta=5e-5)

    def test_bipolar_substrate_capacitance_reaches_the_intrinsic_terminal(self):
        # ngspice-47, with the substrate driven in AC. A nested subcircuit
        # makes the fourth pin distinct from a new unconnected local node.
        for model, temp, bias, params, load, capacitance in (
                ("NPN", 27, .4, "", "Vc", 2.4e-11),
                ("PNP", 65, -.4, "", "Vb", 1.743689674e-11),
                ("PNP", 27, -.4, "SUBS=1", "Vc", 2.4e-11),
                ("NPN", 27, .4, "SUBS=-1", "Vb", 1.700566001e-11)):
            with self.subTest(model=model, temp=temp, params=params):
                result, _ = self.run_deck("four terminal bipolar transistor\n"
                    "Vc c 0 0\nVb b 0 0\nVe e 0 0\n"
                    f"Vs sub 0 DC {bias} AC 1\nX1 c b e sub cell\n"
                    ".subckt cell c b e s\nQ1 c b e s qm\n.ends cell\n"
                    f".model qm {model}(IS=1e-15 CJS=20p VJS=.8 MJS=.4 FC=.25 {params})\n"
                    f".options temp={temp}\n.ac lin 1 1meg 1meg\n"
                    ".print ac ii(Vs) ii(Vc) ii(Vb) ii(Ve)\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                _, rows = self.table(result.stdout, "AC Analysis Table")
                _, sub, collector, base, emitter = rows[0]
                self.assertAlmostEqual(-sub / (2 * math.pi * 1e6) / capacitance, 1, delta=2e-5)
                self.assertAlmostEqual((collector if load == "Vc" else base) / sub, -1, delta=2e-5)
                self.assertLess(abs(base if load == "Vc" else collector), 1e-15)
                self.assertLess(abs(emitter), 1e-15)

    def test_bipolar_omitted_substrate_is_ground_and_explicit_substrate_carries_gmin(self):
        # ngspice-47: with only CJS, MJS defaults to zero. Driving the
        # collector of this grounded NPN gives the full constant 20 pF.
        for substrate in ("", "0 "):
            with self.subTest(substrate=substrate):
                ac, _ = self.run_deck("grounded substrate\nVc c 0 DC .62 AC 1\n"
                    f"Q1 c 0 0 {substrate}qm\n.model qm NPN(CJS=20p)\n"
                    ".ac lin 1 1meg 1meg\n.print ac ii(Vc)\n.end\n")
                self.assertEqual(ac.returncode, 0, ac.stdout + ac.stderr)
                _, rows = self.table(ac.stdout, "AC Analysis Table")
                self.assertAlmostEqual(-rows[0][1] / (2 * math.pi * 1e6), 20e-12, delta=1e-16)
        dc, _ = self.run_deck("substrate leakage at default ISS=0\n"
            "Vc c 0 .068\nVs s 0 .4\nQ1 c 0 0 s qm\n.model qm NPN()\n.op\n.end\n")
        self.assertEqual(dc.returncode, 0, dc.stdout + dc.stderr)
        current = re.search(r"I\(Vs\)\s*=\s*(\S+)", dc.stdout, re.I)
        self.assertIsNotNone(current, dc.stdout)
        self.assertAlmostEqual(float(current[1]), -.332e-12, delta=1e-18)

    def test_bipolar_substrate_ramp_transfers_depletion_charge(self):
        # ngspice-47. The lateral PNP junction crosses zero bias during
        # the ramp. After the ramp the 300 Ω load discharges through RB.
        result, _ = self.run_deck("PNP substrate ramp\n"
            "Vs s 0 PWL(0 -.25 5n -.25 25n .25 100n .25)\nRload out 0 300\nQ1 0 out 0 s qm\n"
            ".model qm PNP(IS=1e-16 CJS=20p VJS=.8 MJS=.4 SUBS=-1 RC=170 RB=170)\n"
            ".options temp=65 reltol=1e-8 method=trap\n.tran .02n 50n 0 .02n\n"
            ".meas tran ramp find v(out) at=20n\n.meas tran tail find v(out) at=40n\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        for label, expected in (("ramp", .117471), ("tail", .0316945)):
            sample = re.search(r"^" + label + r"\s*=\s*(\S+)", result.stdout, re.M)
            self.assertIsNotNone(sample, result.stdout)
            self.assertAlmostEqual(float(sample[1]), expected, delta=2e-6)

    def test_bipolar_forward_transit_time_modulation(self):
        # ngspice-47. Separate emitter and collector excitations on clamped
        # terminals isolate the two partial derivatives of forward charge.
        for model, sign, temp, vbe, vbc, params, cbe, cross in (
                ("NPN", 1, 27, .68, -.8, "XTF=1.5 VTF=.6", 1.513698981e-11, 1.610322079e-13),
                ("PNP", -1, 65, .72, .42, "XTF=1.5 VTF=.6 ITF=.5m", 3.872086216e-10, 1.154281082e-11),
                ("NPN", 1, 27, .68, -.8, "XTF=-.2", 7.595808265e-12, -7.976522179e-15),
                ("NPN", 1, 27, .68, -.8, "XTF=1 VTF=-.6", 3.346147618e-11, -7.866820332e-13),
                ("NPN", 1, 27, .68, -.8, "XTF=1 ITF=-.5m", 7.127211979e-11, -2.199425505e-14),
                ("PNP", -1, 27, .56, -3, "XTF=1.5 VTF=0 ITF=0", 2.734612601e-13, -2.527366510e-16)):
            for emitter_drive, expected in ((1, cbe), (0, cross)):
                with self.subTest(model=model, params=params, emitter_drive=emitter_drive):
                    result, _ = self.run_deck(f"modulated transit time\nVb b 0 {sign*vbe}\n"
                        f"Vc c 0 DC {sign*(vbe-vbc)} AC {1-emitter_drive}\nVe e 0 DC 0 AC {emitter_drive}\n"
                        f"Q1 c b e qm\n.model qm {model}(IS=1e-15 BF=100 VAF=25 IKF=5m TF=1n {params})\n"
                        f".options temp={temp} reltol=1e-8\n.ac lin 1 1meg 1meg\n.print ac ii(Ve)\n.end\n")
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    _, rows = self.table(result.stdout, "AC Analysis Table")
                    measured = -rows[0][1] / (2 * math.pi * 1e6)
                    self.assertAlmostEqual(measured / expected, 1, delta=5e-5)

    def test_bipolar_modulated_transit_charge_tracks_a_collector_ramp(self):
        # ngspice-47, 65 °C. The collector ramps for 2 ns with a 50 Ω emitter load.
        result, _ = self.run_deck("PNP transit charge\nVb b 0 -.68\n"
            "Vc c 0 PWL(0 -.05 4n -.05 6n -.25 50n -.25)\nRe e 0 50\nQ1 c b e qm\n"
            ".model qm PNP(IS=1e-15 BF=100 TF=1n VAF=25 IKF=5m XTF=1.5 VTF=.6 ITF=.5m)\n"
            ".options temp=65 reltol=1e-8 method=trap\n.tran .01n 10n 0 .01n\n"
            ".meas tran ramp find v(e) at=6n\n.meas tran settle find v(e) at=8n\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        for label, expected in (("ramp", -.0286124), ("settle", -.0322736)):
            sample = re.search(r"^" + label + r"\s*=\s*(\S+)", result.stdout, re.M)
            self.assertIsNotNone(sample, result.stdout)
            self.assertAlmostEqual(float(sample[1]), expected, delta=2e-6)

    def test_bipolar_transit_charge_overflow_reports_an_analysis_failure(self):
        # Vbc/(1.44 VTF) exceeds 710. ngspice-47 prints a non-finite emitter current.
        result, _ = self.run_deck("transit charge overflow\nVb b 0 .72\nVc c 0 .3\n"
            "Ve e 0 DC 0 AC 1\nQ1 c b e qm\n.model qm NPN(IS=1e-15 TF=1n XTF=1.5 VTF=.4m)\n"
            ".ac lin 3 1meg 3meg\n.end\n")
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("forward transit charge", (result.stderr + result.stdout).lower())

    def test_bipolar_collector_ramp_changes_emitter_diffusion_current(self):
        # ngspice-47, 2 ns collector ramps with a finite emitter impedance.
        # The sampled emitter voltage exposes both the charge transfer during
        # the ramp and its relaxation after the collector has stopped moving.
        for model, sign, temp, vb, start, end, params, peak, later in (
                ("NPN", 1, 27, .7, 1, 3, "VAF=25", .0174459, .0170589),
                ("PNP", -1, 65, .68, .05, .25, "VAF=25 IKF=2m IKR=20u", -.0471472, -.0403437)):
            with self.subTest(model=model):
                result, _ = self.run_deck(f"collector ramp\nVb b 0 {sign*vb}\n"
                    f"Vc c 0 PWL(0 {sign*start} 4n {sign*start} 6n {sign*end} 50n {sign*end})\n"
                    f"Re e 0 50\nQ1 c b e qm\n.model qm {model}(IS=1e-15 BF=100 TF=10n {params})\n"
                    f".options temp={temp} reltol=1e-8 method=trap\n.tran .01n 15n 0 .01n\n"
                    ".meas tran ramp find v(e) at=6n\n.meas tran settle find v(e) at=8n\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                for label, expected in (("ramp", peak), ("settle", later)):
                    sample = re.search(r"^" + label + r"\s*=\s*(\S+)", result.stdout, re.M)
                    self.assertIsNotNone(sample, result.stdout)
                    self.assertAlmostEqual(float(sample[1]), expected, delta=1e-5)

    def test_bipolar_collector_capacitance_partition(self):
        # ngspice-47 at 100 MHz and 30 ns into a base-drive step. RC and RE
        # distinguish the intrinsic collector and emitter from their terminals.
        for sign, temp, fraction, gain, voltage in (
                (1, 27, 0, complex(.957482539, .259683810), 4.88336),
                (-1, 65, .35, complex(.384019213, .298252733), -4.76769)):
            with self.subTest(sign=sign, fraction=fraction):
                model = "NPN" if sign == 1 else "PNP"
                circuit = (f"collector charge partition\nVcc supply 0 {sign*5}\nRc supply out 180\n"
                           f"Q1 out base 0 qm\n.model qm {model}(IS=1e-15 BF=100 RB=250 RC=25 RE=10 "
                           f"CJE=5p CJC=100p VJC=.7 MJC=.4 FC=.45 TR=1n XCJC={fraction})\n"
                           f"Cload out 0 15p\n.options temp={temp} reltol=1e-8 method=trap\n")
                ac, _ = self.run_deck(circuit + f"Vb base 0 DC {sign*.72} AC 1\n"
                                      ".ac lin 1 100meg 100meg\n.print ac vr(out) vi(out)\n.end\n")
                self.assertEqual(ac.returncode, 0, ac.stdout + ac.stderr)
                _, rows = self.table(ac.stdout, "AC Analysis Table")
                self.assertLess(abs(complex(*rows[0][1:]) / gain - 1), 2e-5)
                tran, _ = self.run_deck(circuit + f"Vb base 0 PWL(0 {sign*.64} 5n {sign*.64} "
                                        f"7n {sign*.72} 200n {sign*.72})\n.tran .02n 32n 0 .02n\n"
                                        ".meas tran sample find v(out) at=30n\n.end\n")
                self.assertEqual(tran.returncode, 0, tran.stdout + tran.stderr)
                sample = re.search(r"^sample\s*=\s*(\S+)", tran.stdout, re.M)
                self.assertIsNotNone(sample, tran.stdout)
                self.assertAlmostEqual(float(sample[1]), voltage, delta=2e-4)

    def test_grounded_bipolar_base_contact_matches_an_external_transient_resistor(self):
        # A grounded base contact carries the same current as a 250 ohm
        # resistor to ground. Step the emitter so the junction charges move.
        result, _ = self.run_deck(
            "common-base transient\nVcc supply 0 5\nVe e 0 PWL(0 -.64 5n -.64 7n -.72 100n -.72)\n"
            ".subckt stage out e\nQ1 out 0 e contact\n.ends\nX1 c1 e stage\n"
            "Q2 c2 inner e intrinsic\nRb inner 0 250\nR1 supply c1 180\nR2 supply c2 180\n"
            "C1 c1 0 45p\nC2 c2 0 45p\n.model contact NPN(IS=1e-15 BF=100 RB=250 CJE=5p CJC=2p TF=100p)\n"
            ".model intrinsic NPN(IS=1e-15 BF=100 CJE=5p CJC=2p TF=100p)\n.options reltol=1e-8\n"
            ".tran .1n 60n\n.print tran v(c1) v(c2)\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        _, rows = self.table(result.stdout, "Transient Analysis Results")
        self.assertGreater(len(rows), 10)
        self.assertGreater(abs(rows[0][1] - rows[-1][1]), .1)
        for _, contact, explicit in rows:
            self.assertAlmostEqual(contact, explicit, delta=1e-5)

    def test_bipolar_pole_zero_tracks_base_bias_for_both_polarities(self):
        # The fixed base voltage clamps the base-emitter capacitance.
        # The base-collector capacitance gives the feedforward zero. These
        # values come from independent ngspice-47 PZ and low-frequency AC.
        for model, sign in (("NPN", 1), ("PNP", -1)):
            for vb, gain, pole, zero in ((0.60, -0.458998684, -998941.297, 4.33088698e8),
                                         (0.65, -3.17215927, -998933.005, 2.96980897e9)):
                for cjc, expected in (("2p", (pole, zero)), ("0", (-1e6,))):
                    with self.subTest(model=model, vb=vb, cjc=cjc):
                        result, _ = self.run_deck(
                            f"common emitter\nVdd supply 0 {5*sign}\nVbias bias 0 {sign*vb}\n"
                            "Rb bias b 1m\nRload supply c 1k\nCload c 0 1n\nQ1 c b 0 qm\n"
                            f".model qm {model}(IS=1e-15 BF=100 BR=1 CJE=5p CJC={cjc} "
                            "VJC=.75 MJC=.33 TF=100p)\n.options reltol=1e-8\n.pz b 0 c 0 vol pz\n.end\n")
                        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                        measured_gain = re.search(r"DC Gain: (\S+)", result.stdout)
                        self.assertIsNotNone(measured_gain, result.stdout)
                        self.assertAlmostEqual(float(measured_gain[1]) / gain, 1, delta=2e-5)
                        sections = result.stdout.split("Zeros (s-plane):")
                        self.assertEqual(len(sections), len(expected), result.stdout)
                        for section, value in zip(sections, expected):
                            roots = re.findall(r"^\s*\d+\s+([-+\d.eE]+)\s+([-+\d.eE]+)\s+", section, re.M)
                            self.assertEqual(len(roots), 1, section)
                            self.assertAlmostEqual(float(roots[0][0]) / value, 1, delta=2e-5)
                            self.assertEqual(float(roots[0][1]), 0)

    def test_level_one_mos_gate_bulk_overlap_in_ac_and_pole_zero(self):
        # CGBO × L = 2 pF feeds the bulk, loaded by 10 kΩ and 3 pF.
        # H(s) = s R Cgb / (1 + s R (Cgb + Cload)). ngspice-47 gives
        # 0.03593206338 + j0.1143753128 at 1 MHz for both polarities.
        for model, sign in (("NMOS", 1), ("PMOS", -1)):
            with self.subTest(model=model):
                result, _ = self.run_deck(
                    f"gate to bulk\nVd d 0 {5*sign}\nVg g 0 DC {1.3*sign} AC 1\n"
                    "Rbulk b 0 10k\nCload b 0 3p\nM1 d g 0 b qm W=10u L=1u\n"
                    f".model qm {model}(LEVEL=1 VTO={.6*sign} KP=100u CGBO=2u)\n"
                    ".ac lin 1 1e6 1e6\n.print ac vr(b) vi(b)\n.pz b 0 Vg pz\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                row = re.search(r"^1e\+06\s+(\S+)\s+(\S+)", result.stdout, re.M)
                self.assertIsNotNone(row, result.stdout)
                self.assertAlmostEqual(float(row[1]), 0.03593206338, delta=1e-6)
                self.assertAlmostEqual(float(row[2]), 0.1143753128, delta=1e-6)
                poles, zeros = result.stdout.split("Zeros (s-plane):")
                pattern = r"^\s*\d+\s+([-+\d.eE]+)\s+([-+\d.eE]+)\s+"
                self.assertEqual([(float(x), float(y)) for x, y in re.findall(pattern, poles, re.M)],
                                 [(-2e7, 0)])
                self.assertEqual([(float(x), float(y)) for x, y in re.findall(pattern, zeros, re.M)],
                                 [(0, 0)])

    def test_level_three_transient_overlaps_follow_their_physical_terminals(self):
        self.check_transient_overlaps(3)

    def test_level_one_transient_overlaps_follow_their_physical_terminals(self):
        self.check_transient_overlaps(1)

    def check_transient_overlaps(self, level):
        # A 0.4 V ramp on one terminal feeds the gate through 1 pF.
        # At one RC time after the ramp midpoint the excess gate voltage
        # is 0.4 exp(-1) sinh(x)/x, with x = rise_time / (2 RC) = .005.
        cases = (("NMOS", 1, "s", "CGSO=100n", "be"), ("PMOS", -1, "s", "CGSO=100n", "trap"),
                 ("NMOS", 1, "d", "CGDO=100n", "gear2"), ("PMOS", -1, "d", "CGDO=100n", "gear3"),
                 ("NMOS", 1, "b", "CGBO=1u", "tr_bdf2"), ("PMOS", -1, "b", "CGBO=1u", "ndf2"))
        for model, sign, driven, overlap, method in cases:
            with self.subTest(model=model, driven=driven, method=method):
                sources = []
                for node, bias in (("d", 3), ("s", 0), ("b", -.8)):
                    first, last = sign * bias, sign * (bias + .4)
                    value = f"PWL(0 {first} 10n {first} 11n {last})" if node == driven else str(first)
                    sources.append(f"V{node} {node} 0 {value}\n")
                values = []
                for external in (False, True):
                    card = "" if external else overlap
                    capacitor = f"Cov g {driven} 1p\n" if external else ""
                    result, _ = self.run_deck(f"level {level} overlap\nVbias bias 0 {sign*1.1}\nRg bias g 100k\n" +
                        "".join(sources) + f"M1 d g s b qm W=10u L=1u\n.model qm {model}(LEVEL={level} "
                        f"VTO={sign*.6} KP=100u {card})\n{capacitor}.options reltol=1e-7 method={method}\n"
                        ".tran .25n 150n 0 .25n\n.measure tran vgtest find v(g) at=110.5n\n.end\n")
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    sample = re.search(r"^vgtest = (\S+)", result.stdout, re.M)
                    self.assertIsNotNone(sample, result.stdout)
                    values.append(sign * float(sample[1]))
                expected = 1.1 + .4 * math.exp(-1) * math.sinh(.005) / .005
                self.assertAlmostEqual(values[0], expected, delta=6e-4)
                self.assertAlmostEqual(values[0], values[1], delta=1e-4)

    def test_pole_zero_reports_invalid_ports_and_unsupported_circuits(self):
        for body, expected_exit, message in (
            ("R1 in out 1k\n.pz in 0 out 0 other pz", 2, "VOL or CUR"),
            ("R1 in out 1k\n.pz in 0 missing 0 vol pz", 1, "missing"),
            ("Vbias x 0 0\nE1 in 0 x 0 1\nR1 in out 1k\n.pz in 0 out 0 vol pz", 1, "singular"),
            ("Vdrive in 0 0\nT1 in 0 out 0 Z0=50 TD=1n\nR1 out 0 50\n"
             ".pz out 0 Vdrive pz", 1, "unsupported device"),
        ):
            with self.subTest(message=message):
                result, _ = self.run_deck("invalid transfer\n" + body + "\n.end\n")
                self.assertEqual(result.returncode, expected_exit, result.stdout + result.stderr)
                self.assertIn(message, result.stderr)
                self.assertNotIn("=== DC Operating Point ===", result.stdout)

    def test_measure_tran_prints_each_measure(self):
        # v(out) is 0 until 1 ms, a ramp to 2 V at 2 ms, 2 V until 3 ms and
        # a ramp back to 0 at 4 ms, its corners on the time grid, so the
        # measures have closed forms; ngspice-45.2 prints d = 2.5e-03 with
        # targ= 3.75e-03 trig= 1.25e-03, w = 1.5e-03, f = 1.9, ig = 4e-03
        # and "measure  late  trig(TRIG) : out of interval" with exit code
        # 0 (run on 2026-11-28). v(out) is at its maximum of 2 V from 2 to
        # 3 ms: ngspice-45.2 prints last = 2 at= 3e-03, the last point of it.
        # The measures are printed after the table of .PRINT TRAN
        result, plots = self.run_deck(
            "t\nV1 in 0 PWL(0 0 1m 0 2m 4 3m 4 4m 0 5m 0)\nR1 in out 1k\nR2 out 0 1k\n"
            ".tran 0.1m 5m 0 0.1m\n.print tran v(out)\n"
            ".meas tran d trig v(out) val=0.5 rise=1 targ v(out) val=0.5 fall=1\n"
            ".meas tran w when v(out)=1\n"
            ".meas tran f find v(out) at=1.95m\n"
            ".meas tran mx max v(out) from=1m to=1.5m\n"
            ".meas tran ig integ v(out) from=1m to=4m\n"
            ".meas tran late trig v(out) val=0.5 rise=1 td=2m targ v(out) val=0.5 fall=1\n"
            ".meas tran last max v(out)\n"
            ".meas sp other max v(out)\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertLess(result.stdout.index("=== Transient Analysis Results ==="),
                        result.stdout.index("=== Measurements for Transient Analysis ==="))
        lines = result.stdout.split("=== Measurements for Transient Analysis ===\n", 1)[1].split("\n\n", 1)[0]
        self.assertEqual(lines.splitlines(), [
            "d = 0.0025 targ= 0.00375 trig= 0.00125",
            "w = 0.0015",
            "f = 1.9",
            "mx = 1 at= 0.0015",
            "ig = 0.004 from= 0.001 to= 0.004",
            "late failed: Trigger crossing not found",
            "last = 2 at= 0.003",
        ])
        self.assertIn(".meas sp other max v(out) is not evaluated", result.stderr)

    def test_measure_dc_and_ac_print_their_measures(self):
        # v(out) = V1 / 2: it is 0.6 V at V1 = 1.2 V and largest, 1 V, at
        # the end of the sweep; in AC it is 0.5 at every frequency, which is
        # 20 log10(0.5) = -6.0206 dB. Each block follows its analysis
        result, plots = self.run_deck(
            "t\nV1 in 0 DC 1 AC 1\nR1 in out 1k\nR2 out 0 1k\n"
            ".dc V1 0 2 0.1\n.ac dec 10 1 100k\n"
            ".meas dc w when v(out)=0.6\n.meas dc mx max v(out)\n"
            ".meas ac g find vdb(out) at=1k\n.meas ac m find vm(out) at=100k\n"
            ".meas ac bad max vxx(out)\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        dc = result.stdout.split("=== Measurements for DC Analysis ===\n", 1)[1].split("\n\n", 1)[0]
        self.assertEqual(dc.splitlines(), ["w = 1.2", "mx = 1 at= 2"])
        ac = result.stdout.split("=== Measurements for AC Analysis ===\n", 1)[1].split("\n\n", 1)[0]
        self.assertEqual(ac.splitlines(),
                         ["g = -6.0206", "m = 0.5", "bad failed: the analysis has no signal vxx(out)"])

    def test_measure_when_waveform_expression_in_dc_and_transient(self):
        # v(out) is half of v(in). It reaches v(in) - 0.25 at 0.5 V
        # on the sweep and at 0.5 ms on the 1 V/ms input ramp.
        result, _ = self.run_deck(
            "two linear ramps\nV1 in 0 PWL(0 0 1m 1)\nR1 in out 1k\nR2 out 0 1k\n"
            ".dc V1 0 1 .01\n.tran 10u 1m\n"
            ".meas dc bias when v(out)=par('v(in) - .25') fall=1\n"
            ".meas tran t when v(out)=par('v(in) - .25') fall=1\n"
            ".meas tran y find v(out) when v(out)=par('v(in) - .25')\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        for name, expected in (("bias", 0.5), ("t", 0.5e-3), ("y", 0.25)):
            match = re.search(rf"^{name} = (\S+)", result.stdout, re.MULTILINE)
            self.assertIsNotNone(match, result.stdout + result.stderr)
            self.assertAlmostEqual(float(match[1]), expected, delta=1e-8)

    def test_measure_par_uses_saved_signals_parameters_and_functions(self):
        result, _ = self.run_deck(
            "descending divider\n.param offset=0.25\n.func shift(x) {x-offset}\n"
            "V1 in 0 0\nR1 in out 1k\nR2 out 0 1k\n.dc V1 1 0 -.01\n"
            ".meas dc w when v(out)=PAR({shift(v(IN,0))}) rise=1\n"
            ".meas dc i when v(out)=par('-2k*i(v1)-OFFSET') rise=1\n"
            ".meas dc bad when v(out)=par('v(missing)+1')\n"
            ".meas dc badcurrent when v(out)=par('i(R9)')\n"
            ".meas dc invalid when v(out)=par('v(in)+')\n"
            ".meas dc nonfinite when v(out)=par('sqrt(-1)+v(in)')\n"
            ".meas dc maxout max v(out)\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertRegex(result.stdout, r"(?m)^w = 0\.5$")
        self.assertRegex(result.stdout, r"(?m)^i = 0\.5$")
        self.assertRegex(result.stdout, r"(?m)^bad failed: .*no signal v\(missing\)")
        self.assertRegex(result.stdout, r"(?m)^badcurrent failed: .*no branch current i\(R9\)")
        self.assertRegex(result.stdout, r"(?m)^invalid failed: .*cannot compile")
        self.assertRegex(result.stdout, r"(?m)^nonfinite failed: .*non-finite")
        self.assertRegex(result.stdout, r"(?m)^maxout = 0\.5 ")

    def test_control_measure_par_reads_transient_time_and_ground(self):
        result, _ = self.run_deck(
            "sampling time\nVin in 0 PWL(0 0 1m 1)\nR1 in 0 1k\n.tran 10u 1m\n"
            ".control\nmeas tran timed when v(in)=par('500*time + v(0) + 0.25')\n.endc\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertRegex(result.stdout, r"(?m)^timed = 0\.0005$")

    def test_measure_ac_par_uses_bias_derivatives_and_the_left_component(self):
        # The derivative of v(in)^2/8 at 2 V is 0.5. The constant contributes
        # no small-signal response. Magnitude crosses 0.5 at sqrt(3)*fc.
        # The second source fixes -10 degrees. The filter output starts at
        # 30 degrees, and its phase meets the reference at tan(40 deg)*fc.
        result, _ = self.run_deck(
            "small-signal measurement\nVin in 0 DC 2 AC 1 30\n"
            "Vref ref 0 AC 0.5 -10\nR1 in out 1k\nC1 out 0 1u\n.ac lin 401 1 401\n"
            ".meas ac gain when vm(out)=par('v(in)^2/8+0.4')\n"
            ".meas ac phase when vp(out)=par('v(ref)')\n"
            ".meas ac realpart when vr(out)=par('v(ref)')\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        fc = 1 / (2 * math.pi * 1e-3)
        target = 0.5 * math.cos(math.radians(10))
        # Re{exp(j*30)/(1+j*x)} = (cos(30)+x*sin(30))/(1+x*x).
        real_x = (0.5 + math.sqrt(0.25 + 4*target*(math.cos(math.radians(30))-target))) / (2*target)
        for name, expected in (("gain", math.sqrt(3)*fc),
                               ("phase", math.tan(math.radians(40))*fc), ("realpart", real_x*fc)):
            match = re.search(rf"^{name} = (\S+)", result.stdout, re.MULTILINE)
            self.assertIsNotNone(match, result.stdout + result.stderr)
            self.assertAlmostEqual(float(match[1]), expected, delta=0.01)

    def test_measure_when_of_two_signals_prints_where_they_cross(self):
        # Beside the wave of the tests above, v(ref) falls in a straight
        # line from 1.5 V to 0.5 V over the run: v(out) rises through it at
        # 3.5/2200 s and falls through it at 6.5/1800 s. ngspice-45.2
        # prints t1 = 1.59091e-03, t2 = 3.61111e-03 and f1 = 2.363636e+00
        # (run on 2026-11-29)
        result, plots = self.run_deck(
            "t\nV1 in 0 PWL(0 0 1m 0 2m 4 3m 4 4m 0 5m 0)\nR1 in out 1k\nR2 out 0 1k\n"
            "V2 ref 0 PWL(0 1.5 5m 0.5)\nR3 ref 0 1k\n"
            ".tran 0.1m 5m 0 0.1m\n"
            ".meas tran t1 when v(out)=v(ref)\n"
            ".meas tran t2 when v(out)=v(ref) fall=1\n"
            ".meas tran f1 find v(in) when v(out)=v(ref)\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        lines = result.stdout.split("=== Measurements for Transient Analysis ===\n", 1)[1].split("\n\n", 1)[0]
        self.assertEqual(lines.splitlines(), ["t1 = 0.00159091", "t2 = 0.00361111", "f1 = 2.36364"])

    def test_measure_dc_of_a_falling_sweep_follows_its_points(self):
        # v(out) = V1 / 2 with V1 from 2 V down to 0: 0.4 V at V1 = 0.8 V,
        # and from 0.8 V (at 1.6 V) to 0.2 V (at 0.4 V) the swept value goes
        # down by 1.2 V. ngspice-45.2 prints w = 8.00000e-01 and
        # d = -1.200000e+00 targ= 4.000000e-01 trig= 1.600000e+00 (run on
        # 2026-11-29)
        result, plots = self.run_deck(
            "t\nV1 in 0 DC 1\nR1 in out 1k\nR2 out 0 1k\n.dc V1 2 0 -0.1\n"
            ".meas dc w when v(out)=0.4\n"
            ".meas dc d trig v(out) val=0.8 fall=1 targ v(out) val=0.2 fall=1\n"
            ".meas dc mx max v(out)\n"
            ".meas dc up when v(out)=0.4 rise=1\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        lines = result.stdout.split("=== Measurements for DC Analysis ===\n", 1)[1].split("\n\n", 1)[0]
        self.assertEqual(lines.splitlines(), [
            "w = 0.8", "d = -1.2 targ= 0.4 trig= 1.6", "mx = 1 at= 2",
            "up failed: No crossing found matching criteria"])

    def test_measure_dc_of_a_nested_sweep_prints_each_inner_sweep(self):
        # v(out) = (V1 + V2) / 2: for V2 = 0 the largest value is 1 at
        # V1 = 2 and v(out) is 0.3 at V1 = 0.6; for V2 = 1 the largest is 1.5
        # and v(out) never is 0.3. Each inner sweep is measured on its own,
        # under the line of its value of V2, and a failed measure names that
        # value on standard error
        result, plots = self.run_deck(
            "t\nV1 in 0 DC 1\nV2 b 0 DC 0\nR1 in out 1k\nR2 out b 1k\n"
            ".dc V1 0 2 0.1 V2 0 1 1\n"
            ".meas dc mx max v(out)\n.meas dc w when v(out)=0.3\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        lines = result.stdout.split("=== Measurements for DC Analysis ===\n", 1)[1].split("\n\n", 1)[0]
        self.assertEqual(lines.splitlines(), [
            "V2 = 0:", "mx = 1 at= 2", "w = 0.6",
            "V2 = 1:", "mx = 1.5 at= 2", "w failed: No crossing found matching criteria"])
        self.assertIn(".MEASURE w failed for V2 = 1: No crossing found matching criteria",
                      result.stderr)

    def test_measure_dc_of_a_nested_sweep_in_a_control_block_and_a_step(self):
        # The same in a .control block and under .STEP: one block of groups
        # for each run
        result, _ = self.run_deck(
            "t\nV1 in 0 DC 1\nV2 b 0 DC 0\nR1 in out 1k\nR2 out b 1k\n"
            ".control\ndc V1 0 2 0.1 V2 0 1 1\nmeas dc mx max v(out)\n.endc\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        lines = result.stdout.split("=== Measurements for DC Analysis ===\n", 1)[1].split("\n\n", 1)[0]
        self.assertEqual(lines.splitlines(), ["V2 = 0:", "mx = 1 at= 2", "V2 = 1:", "mx = 1.5 at= 2"])
        result, _ = self.run_deck(
            "t\nV1 in 0 DC 1\nV2 b 0 DC 0\nR1 in out {r}\nR2 out b 1k\n.param r=1k\n"
            ".step param r list 1k 3k\n.dc V1 0 2 0.1 V2 0 1 1\n.meas dc mx max v(out)\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        blocks = result.stdout.split("=== Measurements for DC Analysis ===\n")[1:]
        self.assertEqual(len(blocks), 2)
        # With R1 = 3k: v(out) = (V1 + 3 V2) / 4, 0.5 and 1.25 at V1 = 2
        self.assertEqual(blocks[1].split("\n\n", 1)[0].splitlines(),
                         ["V2 = 0:", "mx = 0.5 at= 2", "V2 = 1:", "mx = 1.25 at= 2"])

    def test_measure_param_prints_its_value(self):
        # top = 2 V and w = 1.5 ms on the wave of the test above; a PARAM
        # is an expression of measures and parameters, printed with its
        # value alone, and one that names a failed measure fails
        result, plots = self.run_deck(
            "t\n.param k=3\nV1 in 0 PWL(0 0 1m 0 2m 4 3m 4 4m 0 5m 0)\nR1 in out 1k\nR2 out 0 1k\n"
            ".tran 0.1m 5m 0 0.1m\n"
            ".meas tran early param='top*k'\n"
            ".meas tran top max v(out)\n"
            ".meas tran w when v(out)=1\n"
            ".meas tran ratio param='top/w'\n"
            ".meas tran never when v(out)=3\n"
            ".meas tran usebad param='never*2'\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        lines = result.stdout.split("=== Measurements for Transient Analysis ===\n", 1)[1].split("\n\n", 1)[0]
        self.assertEqual(lines.splitlines(), [
            "early = 6",
            "top = 2 at= 0.003",
            "w = 0.0015",
            "ratio = 1333.33",
            "never failed: No crossing found matching criteria",
            "usebad failed: it uses the measure never, which has no value",
        ])

    def test_measure_param_of_several_analyses_comes_after_them(self):
        # The gain 0.75 from the sweep, the corner 1 / (2 pi 750 ohm C) from
        # AC and the time constant 750 ohm C from the transient (analytic)
        deck = ("t\n.param c=100n\nV1 in 0 DC 1 AC 1 PWL(0 0 1n 1)\nR1 in out 1k\nR2 out 0 3k\nC1 out 0 {c}\n"
                ".options reltol=1e-6\n.meas dc product param='6.283185307*corner*tau'\n"
                ".meas tran tau when v(out)={0.75*0.63212056}\n.meas ac corner when vm(out)={0.75/sqrt(2)}\n"
                ".meas dc gain find v(out) at=1\n.meas ac scaled param='corner*gain*c'\n")
        result, _ = self.run_deck(f"{deck}.dc V1 0 2 1\n.ac lin 201 2k 2.3k\n.tran 0.1u 200u\n.end\n")
        self.assertEqual(result.returncode, 0, result.stderr)
        for analysis, names in (("DC", ["gain"]), ("Transient", ["tau"]), ("AC", ["corner"])):
            block = result.stdout.split(f"=== Measurements for {analysis} Analysis ===\n")[1].split("\n\n")[0]
            self.assertEqual([line.split(" = ")[0] for line in block.splitlines()], names)
        last = result.stdout.split("=== Measurements of Several Analyses ===\n")[1].split("\n\n")[0]
        values = {name: float(value) for name, value in (line.split(" = ") for line in last.splitlines())}
        self.assertEqual(list(values), ["product", "scaled"])
        self.assertAlmostEqual(values["product"], 1, delta=1e-3)
        self.assertAlmostEqual(values["scaled"], 1 / (2e3 * math.pi), delta=1e-7)
        # Without the AC analysis both miss the corner
        result, _ = self.run_deck(f"{deck}.dc V1 0 2 1\n.tran 0.1u 200u\n.end\n")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout.count("failed: it uses the measure corner, which has no value"), 2)

    def test_measure_without_its_analysis_is_named(self):
        result, plots = self.run_deck("t\nV1 in 0 1\nR1 in 0 1k\n.op\n.meas dc a max v(in)\n"
                                      ".meas ac b max vm(in)\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(".MEASURE DC a is not evaluated: the netlist has no DC sweep analysis", result.stderr)
        self.assertIn(".MEASURE AC b is not evaluated: the netlist has no AC analysis", result.stderr)
        self.assertNotIn("=== Measurements", result.stdout)

    def test_measure_tran_without_a_transient_is_named(self):
        result, plots = self.run_deck("t\nV1 in 0 1\nR1 in 0 1k\n.op\n.meas tran x max v(in)\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(".MEASURE TRAN x is not evaluated: the netlist has no transient analysis", result.stderr)
        self.assertNotIn("Measurements for Transient Analysis", result.stdout)

    def test_control_analysis_expands_scalars_in_measure_arguments(self):
        # ngspice-47 updates a pre-analysis scalar across plots. A scalar
        # created on one DC plot is unavailable after AC starts another.
        result, _ = self.run_deck(
            "Control scalar scope\nVin in 0 1 AC 1\nR1 in out 1k\nR2 out 0 3k\n.control\n"
            "let Freq=125\ndc Vin 0 1 .25\nlet Freq=2k\nlet sample=.5\n"
            "meas dc half find v(out) at=$&sample\n"
            "ac lin 1 $&FREQ $&freq\nprint vr(out)\n"
            "noise v(out) Vin lin 1 $&sample $&sample\n"
            "noise v(out) Vin lin 1 $&freq $&freq\n.endc\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertRegex(result.stdout, r"(?m)^half = 0\.375$")
        self.assertEqual(self.table(result.stdout, "AC Analysis Table")[1], [[2000, 0.75]])
        self.assertIn("$&sample", result.stdout + result.stderr)
        self.assertEqual(len(re.findall(r"(?m)^2000\t[\d.eE+-]+\t[\d.eE+-]+$", result.stdout)), 1)

    def test_control_noise_uses_distinct_foreach_and_let_values(self):
        # ngspice-47. A shell loop word and a let scalar can share a name.
        result, _ = self.run_deck(
            "Per-request scalar substitution\nVin in 0 0 AC 1\nR1 in out 330\n"
            "R2 out 0 820\nC1 out 0 150n\n.options temp=27\n.control\n"
            "let f=2100\nforeach f 375 7.9k\nif 0\nnoise v(out) Vin lin 1 $absent $absent\n"
            "else\nnoise v(out) Vin lin 1 $f $f\nnoise v(out) Vin lin 1 $&f $&f\nend\nend\n.endc\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        rows = [list(map(float, row)) for row in
                re.findall(r"^([\d.eE+-]+)\t([\d.eE+-]+)\t([\d.eE+-]+)\s*$", result.stdout, re.M)]
        self.assertEqual([row[0] for row in rows], [375, 2100, 7900, 2100])
        req = 330 * 820 / (330 + 820)
        density = math.sqrt(4 * 1.380649e-23 * 300.15 * req)
        for freq, output, referred in rows:
            out_ref = density / math.hypot(1, 2 * math.pi * freq * req * 150e-9)
            in_ref = density * (330 + 820) / 820
            self.assertAlmostEqual(output, out_ref, delta=out_ref * 6e-6)
            self.assertAlmostEqual(referred, in_ref, delta=in_ref * 6e-6)

    def test_control_noise_runs_each_selected_request(self):
        # ngspice-47 RC bridge. Each input source sets its own input-referred
        # gain; the first output is differential. The repeat executes twice.
        result, plots = self.run_deck(
            "RC bridge noise\nVin in 0 0 AC 1\nIexc 0 b 0 AC 1\nR1 in a 253.5\n"
            "R2 a 0 812.5\nR3 a b 461.5\nR4 b 0 1430\nC1 a 0 22n\nC2 b 0 13.2n\n"
            ".options temp=27\n.control\nnoise v ( a , b ) Vin lin 3 1k 9k\nrepeat 2\nif 0\n"
            "noise malformed\nelse\nnoise v(a) Iexc lin 2 1k 8k\nend\nend\n"
            "noise v(b) Vin lin 2 1k 9k\n.endc\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(plots, ["Noise Spectral Density Curves", "Integrated Noise"] * 4)
        blocks = result.stdout.split("=== Noise Analysis ===")[1:]
        current = ((1000, 1.703572667e-9, 1.286895336e-11), (8000, 1.640564909e-9, 1.329824577e-11))
        expected = (((1000, 2.439639278e-9, 1.437531276e-8), (5000, 2.418117437e-9, 1.268975398e-8),
                     (9000, 2.373190278e-9, 1.051542441e-8)), current, current,
                    ((1000, 2.725807594e-9, 5.219822369e-9), (9000, 2.540759109e-9, 5.314180874e-9)))
        for block, rows, unit in zip(blocks, expected, ("V", "A", "A", "V"), strict=True):
            self.assertIn(f"inoise ({unit}/sqrt(Hz))", block)
            actual = [list(map(float, line.split())) for line in block.splitlines()
                      if re.match(r"^[\d.eE+-]+\t", line)]
            for sample, ref in zip(actual, rows, strict=True):
                for value, reference in zip(sample, ref, strict=True):
                    self.assertAlmostEqual(value, reference, delta=abs(reference) * 7e-6)

    def test_noise_preserves_earlier_requests_and_errors(self):
        circuit = "noise requests\nVin in 0 0 AC 1\nR1 in out 1k\nR2 out 0 1k\n"
        directive = ".noise v(out) Vin lin 1 1k 1k\n"
        command = ".control\nnoise v(out) Vin lin 1 8k 8k\nprint v(out)\n.endc\n"
        result, _ = self.run_deck(circuit + directive + directive + ".dc Vin 0 1 1\n" + command + ".end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(result.stdout.count("=== Noise Analysis ==="), 3)
        self.assertNotIn("DC Sweep Table", result.stdout)
        for requests, code, message in (
                (".noise v(missing) Vin lin 1 1k 1k\n" + command, 1, "missing"),
                (".noise v(a, b, c) Vin lin 1 1k 1k\n", 2, ".NOISE"),
                (".control\nrepeat 2\nnoise v(out) Vin lin\nend\n.endc\n", 2, ".NOISE")):
            with self.subTest(requests=requests):
                result, _ = self.run_deck(circuit + requests + ".end\n")
                self.assertEqual(result.returncode, code, result.stdout + result.stderr)
                self.assertIn(message, result.stderr)

    def test_noise_prints_the_spectra_and_totals(self):
        # ngspice-45.2 gives onoise_spectrum = 2.878894e-09 and
        # inoise_spectrum = 5.757789e-09 V/sqrt(Hz) at 1 and 10 kHz for this
        # divider, onoise_total = 2.731159e-07 and inoise_total =
        # 5.462318e-07 V (run on 2026-11-28); a netlist with .NOISE alone runs
        # no operating point of its own
        result, plots = self.run_deck("t\nV1 in 0 DC 0 AC 1\nR1 in out 1k\nR2 out 0 1k\n"
                                      ".noise v(out) V1 dec 1 1k 10k\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertNotIn("No analysis specified", result.stdout)
        lines = result.stdout.split("=== Noise Analysis ===\n", 1)[1].splitlines()
        self.assertEqual(lines[0].split("\t"), ["Frequency (Hz)", "onoise (V/sqrt(Hz))", "inoise (V/sqrt(Hz))"])
        rows = [[float(v) for v in line.split("\t")] for line in lines[1:] if line[:1].isdigit()]
        self.assertEqual(len(rows), 2)
        for row in rows:
            self.assertAlmostEqual(row[1] / 2.878894e-09, 1.0, places=5)
            self.assertAlmostEqual(row[2] / 5.757789e-09, 1.0, places=5)
        totals = dict(line.split(" = ") for line in result.stdout.splitlines() if "_total = " in line)
        self.assertAlmostEqual(float(totals["onoise_total"].split()[0]) / 2.731159e-07, 1.0, places=5)
        self.assertAlmostEqual(float(totals["inoise_total"].split()[0]) / 5.462318e-07, 1.0, places=5)

    @staticmethod
    def distributed_gate_model(sign, cap):
        kind = "NMOS" if sign == 1 else "PMOS"
        return (
            f".model ch {kind} LEVEL=14 CAPMOD={cap} VTH0={sign*.49} TOXE=3n TOXP=3n "
            "U0=.065 VSAT=90000 AT=0 ADOS=1 UTE=0 MOBMOD=0 UA=2e-10 UB=1e-18 UC=-3e-11 "
            "UD=0 UA1=0 UB1=0 UC1=0 UD1=0 A0=0 B0=0 KETA=0 K1=0 K2=0 RDSW=0 RDSWMIN=0 "
            "DWJ=18n WINT=12n LINT=9n XW=10n FNOIMOD=0 KF=0 TNOIMOD=0 NTNOI=0 "
            "NGCON=2 XGW=50n RSHG=11 XRCRG1=3.8 XRCRG2=.4 RGATEMOD=3 "
            "CGSO=550p CGDO=700p CGBO=140p CF=60p CGSL=1.1n CGDL=2.15n CKAPPAS=.34 CKAPPAD=.81\n")

    def test_bsim4_distributed_gate_overlap(self):
        # ngspice-47 at 100 GHz. Gate, drain and source excitations distinguish
        # overlaps at the electrode from charge at the intrinsic gate.
        for sign, vg, vd, vb, cap, drive, nf, copies, mi, ygate, ydrain, noise in (
                (1, .99, .036, -.18, 0, "g", 1, 1, 1, .00323131652+.00628697446j,
                 -.00154113066-.00334648331j, 2.90005196e-12),
                (-1, .69, -.29, -.41, 1, "d", 2, .5, 1.6, -.00112477715-.00446860806j,
                 .00145022770+.00391017227j, 1.58267281e-12),
                (-1, 1.1, .85, -.17, 2, "g", 1, 1, 1, .00314953707+.01161881625j,
                 -.000473152325-.00726243639j, 4.93879554e-12),
                (1, .23, .57, -.16, 1, "s", 2, .5, 1.6, -.000019759502-.00167475911j,
                 .0000108715828-.00000000767495j, 9.38314369e-13)):
            with self.subTest(capmod=cap, drive=drive, polarity=sign):
                sources = "".join(f"V{p} {p} 0 {sign*v} AC {int(p == drive)}\n"
                                  for p, v in zip("gdsb", (vg, vd, 0, vb)))
                result, _ = self.run_deck(
                    "Distributed gate resistance\n" + sources + "Hout out 0 Vg 1\n"
                    f"M1 d g s b ch W=2.4u L=.28u NF={nf} M={copies} MULT_I={mi} MULT_Q=1.35\n"
                    + self.distributed_gate_model(sign, cap)
                    + ".options temp=75 tnom=27 gmin=1e-12\n.ac lin 1 100g 100g\n"
                    ".print ac ir(Vg) ii(Vg) ir(Vd) ii(Vd)\n.noise v(out) Vg lin 1 100g 100g\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                ac, spectra = result.stdout.split("=== Noise")
                def at_frequency(table):
                    for line in table.splitlines():
                        fields = line.split("\t")
                        if len(fields) > 1 and re.fullmatch(r"[\d.eE+-]+", fields[0]) and float(fields[0]) == 1e11:
                            return list(map(float, fields[1:]))
                    self.fail("missing 100 GHz data row")
                gr, gi, dr, di = at_frequency(ac)
                for actual, expected in ((-complex(gr, gi), ygate), (-complex(dr, di), ydrain)):
                    self.assertLess(abs(actual - expected), 3e-5 * abs(expected))
                self.assertAlmostEqual(at_frequency(spectra)[0], noise, delta=3e-5 * noise)

    def test_bsim4_distributed_gate_transient_charge(self):
        # ngspice-47, 1 ps maximum step. Both edges drive the overlap at the
        # electrode while the intrinsic charge responds at the channel gate.
        for sign, cap, vd, vb, nf, copies, mi, method, refs in (
                (1, 1, .85, -.17, 1, 1, 1, "trap", (.810330, .861399, .380612, .766467)),
                (-1, 2, -.29, -.41, 2, .5, 1.6, "gear", (-.844073, .221507, -.359791, .262658))):
            with self.subTest(polarity=sign, method=method):
                result, _ = self.run_deck(
                    f"Gate overlap charge\nVin in 0 PULSE({sign*.23} {sign*1.19} 50p 90p 90p 300p 1n)\n"
                    f"Rin in g 240\nVdd dd 0 {sign*vd}\nRd dd d 320\nCd d 0 75f\nVb b 0 {sign*vb}\n"
                    f"M1 d g 0 b ch W=2.4u L=.28u NF={nf} M={copies} MULT_I={mi} MULT_Q=1.35\n"
                    + self.distributed_gate_model(sign, cap)
                    + f".options temp=75 tnom=27 gmin=1e-12 reltol=1e-7 method={method}\n.tran 1p 950p 0 1p\n"
                    + "".join(f".meas tran {node}{t} find v({node}) at={t}p\n"
                              for t in (110, 520) for node in ("g", "d")) + ".end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                for label, ref in zip(("g110", "d110", "g520", "d520"), refs, strict=True):
                    value = re.search(rf"^{label}\s*=\s*([^\s]+)", result.stdout, re.I | re.M)
                    self.assertIsNotNone(value, result.stdout)
                    self.assertAlmostEqual(float(value[1]), ref, delta=6e-5)

    def test_fourier_of_differential_voltage_and_branch_current(self):
        # ngspice-47 and a unity-gain differential VCVS. Reversing the
        # probes changes the sign of the DC term and adds 180 degrees.
        result, _ = self.run_deck(
            "Differential Fourier\nVleft left 0 SIN(1.2 .8 1k 0 0 -25)\n"
            "Vright right 0 SIN(-.35 .43 1k 0 0 73)\nEdiff ref 0 left right 1\n"
            "Rpair left right 2k\nRref ref 0 1k\n.tran 1u 2.25m 0 1u\n"
            ".four 1k V(left, right) V(right,left) I(Ediff) V(left,left) V(0) V(ref)\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        refs = (("V(left, right)", 1.55, .959502, 38.6543), ("V(right,left)", -1.55, .959502, -141.3457),
                ("I(Ediff)", -.00155, .000959502, -141.3457), ("V(left,left)", 0, 0, None),
                ("V(0)", 0, 0, None), ("V(ref)", 1.55, .959502, 38.6543))
        for signal, offset, magnitude, phase in refs:
            with self.subTest(signal=signal):
                table = re.search(rf"^Signal: {re.escape(signal)}\n(.*?)Total Harmonic", result.stdout, re.M | re.S)
                self.assertIsNotNone(table, result.stdout)
                dc = float(re.search(r"DC component:\s*(\S+)", table[1])[1])
                row = re.search(r"^\s*1\s+\S+\s+(\S+)\s+\S+\s+(\S+)", table[1], re.M)
                self.assertIsNotNone(row, table[1])
                self.assertAlmostEqual(dc, offset, delta=1e-8)
                self.assertAlmostEqual(float(row[1]), magnitude, delta=max(1e-12, magnitude * 1e-5))
                if phase is not None:
                    self.assertAlmostEqual(float(row[2]), phase, delta=.002)

    def test_print_differential_voltage_in_each_analysis(self):
        # ngspice-47, two independent complex AC drives. Resolve the pair
        # before taking its magnitude, phase or dB. I(Eref) follows the
        # dependent voltage source's branch in each solution.
        result, _ = self.run_deck(
            "Differential PRINT\nVa left 0 DC 1.7 AC 1.2 -25 SIN(1.7 1.2 1k 0 0 -25)\n"
            "Vb right 0 DC -.3 AC .65 42 SIN(-.3 .65 1k 0 0 42)\n"
            "Eref ref 0 left right 1\nRx ref 0 830\nRpair left right 2k\n"
            ".dc Va 1.7 1.7 1\n.print dc v(left, right) v(0,left) i(Eref)\n"
            ".ac lin 1 1k 1k\n.print ac v(left,right) vr(left,right) vi(left,right) "
            "vm(left, right) vp(left,right) vdb(left,right)\n.tran 5u 1m 0 5u\n"
            ".print tran v(left,right) v(ref) v(right,left) v(0) i(Eref)\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

        def table(heading):
            section = result.stdout.split("=== " + heading + " ===", 1)[1].split("===", 1)[0]
            return [list(map(float, line.split())) for line in section.splitlines()
                    if re.match(r"^[\d.eE+-]+\t", line)]

        def compare(actual, expected):
            self.assertEqual(len(actual), len(expected))
            for value, ref in zip(actual, expected, strict=True):
                self.assertAlmostEqual(value, ref, delta=max(3e-9, abs(ref) * 1e-5))

        compare(table("DC Sweep Table")[0], (1.7, 2, -1.7, -2/830))
        re_y, im_y = .604525207883674, -.942076808222097
        compare(table("AC Analysis Table")[0], (1000, re_y, im_y, re_y, im_y, 1.119356707916,
                                                 -1.000282170795, .979370123654))
        row = next(row for row in table("Transient Analysis Results") if abs(row[0] - .00025) < 1e-12)
        diff = 2 + 1.2 * math.cos(math.radians(-25)) - .65 * math.cos(math.radians(42))
        compare(row, (.00025, diff, diff, -diff, 0, -diff/830))

    def test_level1_diffusion_contact_resistance(self):
        # ngspice-47. The gate drives the loaded channel in both directions.
        # Hout measures the drain-source current noise with a 1-ohm gain.
        for sign, bias, copies, temp, card, instance, kf, refs in (
                (1, (1.42, .94, .02, -.13), 2.3, 27, "RD=140 RS=330", "", 0,
                 (-.00032865067328, .00075216287742, -.00003863167345, 3.05287345e-12)),
                (-1, (.88, -.33, .07, -.53), .5, 27, "RD=85 RSH=140", "NRS=2.2 NRD=7", 1e-23,
                 (-.00003809464613, -.00008532526340, -.00000523271098, 1.05862479e-12)),
                (-1, (1.06, .16, .04, -.11), 1, 75, "RSH=75", "NRD=3.2 NRS=1.5", 0,
                 (.00001988103364, .00004104635472, -.00001313135681, 8.67735103e-13)),
                (1, (1.06, .16, .04, -.11), 2.3, 75, "RSH=80", "NRD=3 NRS=0", 0,
                 (-.00004542422920, .00009866627423, -.00002991625794, 1.27033703e-12))):
            with self.subTest(card=card, instance=instance):
                vg, vd, vs, vb = (sign * v for v in bias)
                kind = "NMOS" if sign > 0 else "PMOS"
                result, _ = self.run_deck(
                    f"Level 1 contacts\nVg g 0 {vg} AC 1\nVd d 0 {vd}\nVs s 0 {vs}\nVb b 0 {vb}\n"
                    f"Hout out 0 Vd 1\nM1 d g s b ch W=4.3u L=.8u M={copies} {instance}\n"
                    f".model ch {kind} LEVEL=1 VTO={sign*.55} KP=90u GAMMA=.42 PHI=.68 LAMBDA=.04 "
                    f"CGSO=320p CGDO=450p CGBO=120p CBD=20f CBS=12f PB=.75 MJ=.4 KF={kf} {card}\n"
                    f".options tnom=27 temp={temp} reltol=1e-9\n.dc Vd {vd} {vd} .01\n.print dc i(Vd)\n"
                    ".ac lin 1 1g 1g\n.print ac ir(Vd) ii(Vd)\n.noise v(out) Vg lin 1 1g 1g\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                tables, noise = result.stdout.split("=== Noise")
                rows = [list(map(float, line.split())) for line in tables.splitlines()
                        if re.match(r"^[\d.eE+-]+\t", line)]
                spectrum = float(re.search(r"^[\d.eE+-]+\t([^\s]+)\t", noise, re.M)[1])
                for actual, expected in zip((rows[0][1], -rows[1][1], -rows[1][2], spectrum), refs, strict=True):
                    self.assertAlmostEqual(actual, expected, delta=3e-5 * abs(expected))

    def test_classic_mos_bulk_junction_current(self):
        # ngspice-47. Gate below threshold, with the source and drain each
        # independently clamped. Measure both junction currents and dI/dV.
        for sign, vbd, vbs, copies, temp, tnom, source_area, drain_area, card, refs in (
                (1, .29, .39, 1, 27, 27, 2, 6, "IS=3p JS=.17",
                 (7.5499984533e-8, 1.2020386699e-6, 2.9190507067e-6, 4.6473723817e-5)),
                (-1, -.065, -.08, 2.3, 75, 27, 2, 6, "IS=3p",
                 (3.6572119157e-9, 3.8434034581e-9, 1.5773340914e-8, 9.5672122697e-9)),
                (1, -.012, .042, 2.3, 80, 42, 0, 6, "IS=3p JS=.17",
                 (-2.6277982904e-10, 2.3993932646e-9, 1.7863854151e-8, 1.0534295869e-7)),
                (-1, .52, .45, 1, -20, 27, 2, 0, "IS=3p JS=.17",
                 (-1.3095177119e-5, -5.2909310835e-7, .00060028944011, 2.4253891565e-5))):
            with self.subTest(sign=sign, vbd=vbd, temperature=temp):
                kind = "nmos" if sign > 0 else "pmos"
                result, _ = self.run_deck(
                    f"MOS1 body current\nVb b 0 0 AC 1\nVg g 0 {-sign*2}\nVd d 0 {-sign*vbd}\nVs s 0 {-sign*vbs}\n"
                    f"M1 d g s b ch L=.8u W=3u AS={source_area}p AD={drain_area}p M={copies}\n"
                    f".model ch {kind} level=1 KP=.0002 VTO={sign*.55} {card}\n"
                    f".options temp={temp} tnom={tnom} gmin=1e-15 reltol=1e-10 abstol=1e-19\n"
                    ".dc Vb 0 0 .01\n.print dc i(Vd) i(Vs)\n.ac lin 1 1 1\n.print ac ir(Vd) ir(Vs)\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                rows = [list(map(float, ln.split())) for ln in result.stdout.splitlines()
                        if re.match(r"^[\d.eE+-]+\t", ln)]
                for actual, expected in zip((*rows[0][1:], *rows[1][1:]), refs, strict=True):
                    self.assertAlmostEqual(actual, expected, delta=2e-5 * abs(expected))

    def test_level1_bulk_junction_gmin_and_parallel_multiplier(self):
        # With the channel off and negligible IS, the bulk-to-drain branch
        # is GMIN in parallel with M * CBD. Its transmission zero is -GMIN/C.
        for model, sign, options, gmin in (("NMOS", 1, "", 1e-12),
                                           ("PMOS", -1, ".options gmin=1e-9\n", 1e-9)):
            with self.subTest(model=model):
                result, _ = self.run_deck(
                    f"bulk junction zero\nVg g 0 {-2*sign}\nRb b 0 1\nRout out 0 13k\nCload out 0 18p\n"
                    "M1 out g 0 b ch W=2u L=.5u M=2.3\n"
                    f".model ch {model} LEVEL=1 VTO={sign*.55} KP=.0001 IS=1e-30 CBD=12p\n"
                    f"{options}.pz b 0 out 0 vol pz\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                cap = 2.3 * 12e-12
                poles, zeros = result.stdout.split("Zeros (s-plane):")
                for table, expected in ((poles, -(1 / 13000 + gmin) / (cap + 18e-12)),
                                        (zeros, -gmin / cap)):
                    root = re.search(r"^\s*1\s+(\S+)\s+(\S+)", table, re.M)
                    self.assertIsNotNone(root, result.stdout)
                    self.assertAlmostEqual(float(root[1]), expected, delta=1e-6 * abs(expected))
                    self.assertEqual(float(root[2]), 0.0)

    def test_level1_bulk_depletion_capacitance(self):
        # ngspice-47. At 1 GHz excite the bulk and measure both diffusion
        # currents. CBD/CBS override only their bottom-plate contributions.
        for sign, vd, vs, vb, copies, temp, tnom, card, cd, cs in (
                (1, .42, .13, -.1, 1, 27, 27, "CBD=27f CBS=15f CJ=.004 CJSW=.3n",
                 2.5437172381e-14, 1.5575886112e-14),
                (-1, -.03, .18, .51, 2.3, 75, 27, "CJ=.004 CJSW=.3n",
                 9.8430509514e-14, 4.2474262701e-14),
                (1, -.08, .24, .248, 1, 80, 42, "CBD=0 CJ=.004 CJSW=.3n",
                 4.2256144788e-15, 1.4613449855e-14),
                (-1, .49, -.18, .16, 2.3, -20, 27, "CBS=42f CJ=.007 CJSW=.65n",
                 9.7790099743e-14, 1.2340830233e-13)):
            with self.subTest(card=card, temperature=temp):
                kind = "nmos" if sign > 0 else "pmos"
                result, _ = self.run_deck(
                    f"Level 1 junction capacitance\nVg g 0 {-2*sign}\nVd d 0 {sign*vd}\n"
                    f"Vs s 0 {sign*vs}\nVb b 0 {sign*vb} AC 1\n"
                    f"M1 d g s b ch W=2u L=.5u M={copies} AD=6p AS=3p PD=12u PS=7u\n"
                    f".model ch {kind} LEVEL=1 VTO={sign*.55} KP=.0004 {card} PB=.78 MJ=.38 MJSW=.23 FC=.42\n"
                    f".options temp={temp} tnom={tnom}\n.ac lin 1 1g 1g\n.print ac ii(Vd) ii(Vs) ii(Vb)\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                row = next(ln for ln in result.stdout.splitlines() if re.match(r"^[\d.eE+-]+\t", ln))
                _, id_, is_, ib = map(float, row.split())
                omega = 2 * math.pi * 1e9
                for actual, expected in zip((id_, is_, -ib), (cd, cs, cd + cs), strict=True):
                    self.assertAlmostEqual(actual / omega, expected, delta=8e-6 * expected)

    def test_level1_bulk_charge_crosses_the_forward_knee(self):
        # For a symmetric small ramp, the transferred charge is the span
        # times the knee capacitance, up to terms cubic in the span.
        for kind, sign, grading in (("nmos", 1, 1 - 1.1e-12), ("pmos", -1, 1 + 3e-12)):
            with self.subTest(kind=kind):
                fc, potential, half_span = .42, .78, 1e-7
                start = sign * (fc * potential - half_span)
                stop = sign * (fc * potential + half_span)
                result, _ = self.run_deck(
                    f"Bulk junction ramp\nVd d 0 0\nVg g 0 {-2*sign}\n"
                    f"Vb b 0 PWL(0 {start:.17g} 10n {start:.17g} 30n {stop:.17g} 50n {stop:.17g})\n"
                    "M1 d g 0 b ch W=2u L=.5u\n"
                    f".model ch {kind} level=1 VTO={sign*.7} IS=1e-32 CBD=2.7n CBS=0 "
                    f"PB={potential} MJ={grading:.17g} FC={fc}\n"
                    ".options temp=27 tnom=27 gmin=1e-20 reltol=1e-10 abstol=1e-18 method=gear\n"
                    ".tran 40p 50n 0 40p\n.meas tran total integ i(Vd) from=5n to=45n\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                value = re.search(r"^total\s*=\s*(\S+)", result.stdout, re.M)
                self.assertIsNotNone(value, result.stdout)
                expected = sign * 2 * half_span * 2.7e-9 / (1 - fc)**grading
                self.assertAlmostEqual(float(value[1]), expected, delta=2e-5 * abs(expected))

    def test_level1_bulk_charge_in_loaded_subcircuit(self):
        # ngspice-47, 1 ps maximum step. A body pulse excites two different
        # RC loads. Sample both the rising and falling charge trajectories.
        for method in ("trap", "bdf3", "tr-bdf2"):
            with self.subTest(method=method):
                result, _ = self.run_deck(
                    "PMOS bulk charge\nVg g 0 2\nVb b 0 PULSE(.07 -.43 100p 200p 200p 500p 2n)\n"
                    "Vdd vd 0 -.12\nRd vd d 7400\nVss vs 0 -.02\nRs vs s 12600\n"
                    "X1 d g s b cell\n.subckt cell d g s b\n"
                    "M1 d g s b ch W=2u L=.5u M=2.3 AD=6p AS=3p PD=12u PS=7u\n"
                    ".model ch PMOS LEVEL=1 VTO=-.55 KP=.0004 IS=1e-25 CJ=.004 CJSW=.3n "
                    "PB=.78 MJ=.38 MJSW=.23 FC=.42\n.ends cell\n"
                    f".options temp=75 tnom=27 reltol=1e-7 method={method}\n.tran 1p 1.65n 0 1p\n"
                    ".meas tran rise find v(d) at=247p\n.meas tran fall find v(s) at=1070p\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                for name, expected in (("rise", -.434043), ("fall", .256696)):
                    value = re.search(rf"^{name}\s*=\s*(\S+)", result.stdout, re.M)
                    self.assertIsNotNone(value, result.stdout)
                    self.assertAlmostEqual(float(value[1]), expected, delta=4e-5)

    def test_level1_parallel_multiplier(self):
        # ngspice-47, N/P and both drain directions. M scales current,
        # gate overlap and independent thermal/flicker noise powers.
        for sign, vg, vd, vb, mult, temp, kf, refs in (
                (-1, .94, .13, -.17, .15, 27, 1e-23,
                 (2.6940765525e-6, 9.48217725e-6, 3.2110218512e-12, 7.1036310294e-11)),
                (1, 1.42, 1.1, -.28, 2.3, 78, 0,
                 (-.00034861352192, .00080001109789, 4.9235668386e-11, 3.2160313542e-12)),
                (-1, .84, -.49, -.63, 4, -20, 0,
                 (-.00053535509163, -.0012480945884, 8.5627249366e-11, 3.4106617282e-12))):
            with self.subTest(mult=mult, temperature=temp):
                kind = "nmos" if sign > 0 else "pmos"
                result, _ = self.run_deck(
                    f"Level 1 parallel devices\nVg g 0 {sign*vg} AC 1\nVd d 0 {sign*vd}\n"
                    f"Vb b 0 {sign*vb}\nHout out 0 Vd 1\nM1 d g 0 b ch W=4.3u L=.8u M={mult}\n"
                    f".model ch {kind} LEVEL=1 VTO={sign*.55} KP=90u GAMMA=.42 PHI=.68 LAMBDA=.04 "
                    f"CGSO=320p CGDO=450p CGBO=120p KF={kf} AF=1\n"
                    f".options temp={temp} tnom=27 gmin=1e-12\n.dc Vd {sign*vd} {sign*vd} .01\n"
                    ".print dc i(Vd)\n.ac lin 1 1k 1k\n.print ac ir(Vd) ii(Vg)\n.noise v(out) Vg lin 1 1k 1k\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                tables, noise = result.stdout.split("=== Noise")
                rows = [list(map(float, line.split())) for line in tables.splitlines()
                        if re.match(r"^[\d.eE+-]+\t", line)]
                spectrum = float(re.search(r"^[\d.eE+-]+\t([^\s]+)\t", noise, re.M)[1])
                for actual, expected in zip((rows[0][1], -rows[1][1], -rows[1][2], spectrum), refs, strict=True):
                    self.assertAlmostEqual(actual, expected, delta=2e-5 * abs(expected))

    def test_bsim4_layout_contact_resistance(self):
        # ngspice-47, BSIM4 tables 12.1–12.2. The gate drive measures the
        # loaded DC/AC current and the independent diffusion resistor noise.
        for sign, nf, geom, rgeo, w, copies, mult_i, lengths, refs in (
                (1, 1, 0, 4, 2.4, 1, 1, (.15, .24, .35, .02),
                 (-.00030950982813, .00086976536190, -.00003006423071, 1.634057867e-12)),
                (-1, 2, 1, 3, 1.7, 1, 1, (.25, .19, .47, .035),
                 (.00024125227624, .00074437690216, -.00001818077539, 5.431189912e-13)),
                (1, 3, 8, 8, 3.8, 1.4, .8, (.15, .24, .35, .02),
                 (-.00062605437122, .0019090494149, -.00005634514746, 5.014497810e-13)),
                (-1, 2, 9, 4, 3.8, 1.4, .8, (.15, .24, .35, .02),
                 (.00064321387221, .0019274008587, -.00005623947152, 4.477953828e-13))):
            with self.subTest(geom=geom, rgeo=rgeo):
                dcg, dci, ddg, dgt = lengths
                kind = "NMOS" if sign > 0 else "PMOS"
                result, _ = self.run_deck(
                    f"Layout contacts\nVg g 0 {sign*1.2} AC 1\nVd d 0 {sign*.85}\n"
                    f"Vs s 0 {sign*.05}\nVb b 0 {sign*-.18}\nHout out 0 Vd 1\n"
                    f"M1 d g s b ch W={w}u L=.28u NF={nf} MIN=0 GEOMOD={geom} RGEOMOD={rgeo} "
                    f"M={copies} MULT_I={mult_i}\n.model ch {kind} level=14 CAPMOD=1 VTH0={sign*.48} "
                    f"TOXE=3n U0=.065 RDSW=0 RDSWMIN=0 NDEP=2e17 K1=.4 K2=-.04 RSH=68 "
                    f"DMCG={dcg}u DMCI={dci}u DMDG={ddg}u DMCGT={dgt}u DWJ=.04u "
                    "FNOIMOD=0 KF=0 TNOIMOD=0 NTNOI=0 CGSO=550p CGDO=700p CGBO=140p\n"
                    f".options temp=27 tnom=27 reltol=1e-9 gmin=1e-12\n.dc Vd {sign*.85} {sign*.85} .01\n"
                    ".print dc i(Vd)\n.ac lin 1 1g 1g\n.print ac ir(Vd) ii(Vd)\n.noise v(out) Vg lin 1 1g 1g\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                tables, noise = result.stdout.split("=== Noise")
                rows = [list(map(float, line.split())) for line in tables.splitlines()
                        if re.match(r"^[\d.eE+-]+\t", line)]
                _, real, imag = rows[1]
                spectrum = float(re.search(r"^[\d.eE+-]+\t([^\s]+)\t", noise, re.M)[1])
                for actual, expected in zip((rows[0][1], -real, -imag, spectrum), refs, strict=True):
                    self.assertAlmostEqual(actual, expected, delta=4e-5 * abs(expected))

    def test_bsim4_ideal_access_contact_at_nominal_temperature(self):
        # With zero nominal contact and sheet resistances, the contact
        # equation is an ideal short even if PRT makes it resistive later.
        for temp in (27, 75):
            with self.subTest(temp=temp):
                result, _ = self.run_deck(
                    "Zero LDD resistance\nVg g 0 1.3\nVd d 0 .8\nVs s 0 .05\n"
                    "M1 d g s 0 ch W=2u L=.28u\n.model ch nmos level=14 vth0=.48 toxe=3n "
                    "rdsmod=1 rsh=0 rsw=0 rdw=0 rswmin=0 rdwmin=0 prwg=0 prwb=0 prt=100\n"
                    "Edropd dropd 0 d M1#drain 1\nEdrops drops 0 s M1#source 1\n"
                    f".options temp={temp} tnom=27\n.dc Vd .8 .8 .01\n"
                    ".print dc v(dropd) v(drops) i(Vd) i(Vs)\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                row = next(line for line in result.stdout.splitlines() if re.match(r"^0\.8\t", line))
                _, drop_d, drop_s, vd_current, vs_current = map(float, row.split())
                resistance = 100 * (temp - 27) / 300.15 * (1 + .5 * (1 + math.sqrt(1.01))) / 2
                self.assertGreater(abs(vd_current), 1e-6)
                for drop, current in ((drop_d, vd_current), (drop_s, vs_current)):
                    self.assertAlmostEqual(-drop / current, resistance, delta=5e-6 * resistance + 1e-10)

    def test_bsim4_access_flat_band(self):
        # BSIM4 4.18 and 5.18, with the flat band of the BSIM4 4.8.3 code
        # (b4temp.c): that of TNOM, without VFBSDOFF. Recover the source
        # resistance from a measured DC drop and current.
        for sign, kind in ((1, "nmos"), (-1, "pmos")):
            for temp in (27, 75):
                with self.subTest(kind=kind, temperature=temp):
                    result, _ = self.run_deck(
                        f"LDD flat-band shift\nVg g 0 {sign*1.21}\nVd d 0 {sign*.8}\n"
                        f"Vs s 0 {sign*.06}\nVb b 0 {sign*-.2}\nM1 d g s b ch W=2u L=.28u NRS=2\n"
                        f".model ch {kind} level=14 vth0={sign*.48} toxe=3n rdsmod=1 rsh=10 "
                        "rsw=245 rswmin=30 prwg=.8 prwb=.2 prt=0 ngate=1e19 nsd=1e20 "
                        "vfbsdoff=.19 tvfbsdoff=.001\nEdrop drop 0 s M1#source 1\n"
                        f".options temp={temp} tnom=27\n.dc Vd {sign*.8} {sign*.8} .01\n"
                        ".print dc v(drop) i(Vs)\n.end\n")
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    row = next(line for line in result.stdout.splitlines() if re.match(r"^-?0\.8\t", line))
                    _, drop, current = map(float, row.split())
                    inner = .06 - sign * drop
                    flat_band = 8.617087e-5 * 300.15 * math.log(.1)
                    gate = 1.21 - inner - flat_band
                    overdrive = .5 * (gate + math.hypot(gate, .01))
                    bias = 1 / (1 + .8 * overdrive) - .2 * (-.2 - inner)
                    expected = 20 + (30 + 245 * .5 * (bias + math.hypot(bias, .1))) / 2
                    self.assertGreater(abs(current), 1e-6)
                    self.assertAlmostEqual(-drop / current, expected, delta=1e-5 * expected)

    def test_bsim4_access_flat_band_against_ngspice(self):
        # ngspice-47 (run 2026-12-23), drain current. As in the BSIM4 4.8.3
        # code (b4temp.c), the flat band of RDSMOD=1 is that of TNOM at every
        # temperature, and VFBSDOFF does not move it.
        offset = "vfbsdoff=.1 tvfbsdoff=.001"
        for sign, temp, ngate, extra, reference in (
                (1, -40, "1e19", "", -0.0001430827054),
                (1, 125, "1e19", "", -9.847200297e-05),
                (1, 27, "4e20", offset, -0.0002777930665),
                (1, 125, "4e20", offset, -0.0002199695013),
                (-1, -40, "4e20", offset, 0.0001651415167),
                (-1, 125, "1e19", "", 4.044785854e-05)):
            with self.subTest(sign=sign, temperature=temp, ngate=ngate):
                kind = "nmos" if sign > 0 else "pmos"
                result, _ = self.run_deck(
                    f"LDD flat band\nVg g 0 {sign*1.21}\nVd d 0 {sign*.8}\nVs s 0 {sign*.06}\n"
                    f"Vb b 0 {sign*-.2}\nM1 d g s b ch W=2u L=.28u NRS=2 NRD=1\n"
                    f".model ch {kind} level=14 version=4.8.3 vth0={sign*.48} toxe=3n rdsmod=1 rsh=10 "
                    f"rsw=245 rdw=310 rswmin=30 rdwmin=25 prwg=.8 prwb=.2 prt=0 ngate={ngate} nsd=1e20 {extra}\n"
                    f".options temp={temp} tnom=27 reltol=1e-9 gmin=1e-12\n.dc Vd {sign*.8} {sign*.8} .01\n"
                    ".print dc i(Vd)\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertNotIn("is not used", result.stderr)
                current = float(re.search(r"^-?0\.8\t(\S+)", result.stdout, re.M)[1])
                self.assertAlmostEqual(current, reference, delta=1e-5 * abs(reference))

    def test_bsim4_external_ldd_resistance(self):
        # ngspice-47. RDSMOD=1 places each LDD resistance in series with
        # its diffusion sheet. Test signed DC current, 1 GHz admittance and
        # the thermal noise of the contacts with the channel noise disabled.
        # UB1=0 isolates contact temperature scaling from mobility scaling.
        for sign, vg, vd, vs, vb, nf, m, mi, temp, drive, contact_model, refs in (
                (1, 1.19, .85, .05, -.19, 1, 1, 1, 27, "g",
                 "PRWG=.8 PRWB=.2 RSW=180 RDW=520 RSWMIN=10 RDWMIN=65 RSH=25 WR=1 PRT=0 TEMPMOD=0",
                 (-0.00029725323266, 0.00088897513672, -3.1502484771e-05, 1.5718872026e-12)),
                (-1, .77, -.27, .08, -.32, 3, 1.7, .8, 75, "d",
                 "PRWG=1.2 PRWB=.58 RSW=240 RDW=460 RSWMIN=50 RDWMIN=82 RSH=15 WR=1.35 PRT=120 TEMPMOD=0",
                 (-0.00024675293561, 0.0011874630283, 5.1412057432e-05, 2.0738675283e-12)),
                (1, .96, .14, .05, -.15, 3, 1.7, .8, 75, "b",
                 "PRWG=.64 PRWB=.4 RSW=250 RDW=410 RSWMIN=52 RDWMIN=34 RSH=33 WR=.87 PRT=.004 TEMPMOD=1 UB1=0",
                 (-6.2787163616e-05, 4.3794458335e-05, -2.0548501202e-05, 1.8359741308e-12)),
                (-1, 1.19, .85, .05, -.19, 1, 1, 1, 75, "s",
                 "PRWG=.4 PRWB=-.27 RSW=760 RDW=96 RSWMIN=64 RDWMIN=12 RSH=35 WR=.7 PRT=0 TEMPMOD=0",
                 (0.00024402530586, -0.00080017874895, 2.1685647853e-05, 2.2247271995e-12))):
            with self.subTest(polarity=sign, drive=drive):
                sources = "".join(f"V{p} {p} 0 {sign*v} AC {int(p == drive)}\n"
                                  for p, v in zip("gdsb", (vg, vd, vs, vb)))
                model = "NMOS" if sign > 0 else "PMOS"
                result, _ = self.run_deck(
                    "External LDD resistances\n" + sources + "Hout out 0 Vd 1\n"
                    f"M1 d g s b ch W=2.4u L=.28u NF={nf} M={m} MULT_I={mi} NRS=3 NRD=2\n"
                    f".model ch {model} LEVEL=14 CAPMOD=1 TOXE=3n VTH0={sign*.49} U0=.065 VSAT=90000 "
                    "AT=0 UTE=0 UA=1e-9 UB=1e-19 UC=-3e-11 NDEP=2e17 K1=.4 K2=-.04 "
                    f"XW=10n WINT=12n DWJ=45n RDSMOD=1 RDSW=580 RDSWMIN=120 {contact_model} "
                    "FNOIMOD=0 KF=0 TNOIMOD=0 NTNOI=0 CGSO=550p CGDO=700p CGBO=140p\n"
                    f".options temp={temp} tnom=27 reltol=1e-9 gmin=1e-12\n.dc Vd {sign*vd} {sign*vd} .01\n"
                    ".print dc i(Vd)\n.ac lin 1 1g 1g\n.print ac ir(Vd) ii(Vd)\n.noise v(out) Vd lin 1 1g 1g\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                tables, noise = result.stdout.split("=== Noise")
                rows = [list(map(float, line.split())) for line in tables.splitlines()
                        if re.match(r"^[\d.eE+-]+\t", line)]
                current = rows[0][1]
                _, real, imag = rows[1]
                spectrum = float(re.search(r"^[\d.eE+-]+\t([^\s]+)\t", noise, re.M)[1])
                for actual, expected in zip((current, -real, -imag, spectrum), refs, strict=True):
                    self.assertAlmostEqual(actual, expected, delta=3e-5 * abs(expected))

    def test_bsim4_pocket_implant_output_resistance(self):
        # BSIM4 eqs. 5.38, 5.39 and 5.48. ngspice-47 DC source current
        # and low-frequency gate, drain or bulk derivative at the same bias.
        for sign, vg, vd, vb, length, nf, temp, card, port, current, slope in (
                (1, 1.23, 0.85, -0.36, 0.23, 3, 85,
                 "FPROUT=440 PDITS=0.67 PDITSD=-2.5 PDITSL=4100000.0", "d", -0.001447500123, 0.001312856208),
                (-1, 0.69, -0.29, -0.41, 0.55, 1, 27,
                 "FPROUT=850 PDITS=0 PDITSD=0 PDITSL=0", "g", -0.0001174794708, -0.0006642338058),
                (-1, 0.76, 0.21, -0.12, 0.23, 3, 85,
                 "FPROUT=0 PDITS=0.5 PDITSD=-1.8 PDITSL=2700000.0", "b", 9.918298975e-06, 4.028192837e-05),
                (1, 1.23, 0.85, -0.36, 0.55, 3, 27,
                 "FPROUT=0 PDITS=0.9 PDITSD=2.3 PDITSL=0", "g", -0.0005599664061, 0.001897214497)):
            with self.subTest(sign=sign, length=length, port=port):
                kind = "NMOS" if sign > 0 else "PMOS"
                copies = 1 if nf == 1 else 1.7
                sources = "".join(f"V{p} {p} 0 {sign*v} AC {int(p == port)}\n"
                                  for p, v in zip("gdb", (vg, vd, vb)))
                result, _ = self.run_deck(
                    "Pocket implant output resistance\n" + sources +
                    f"M1 d g 0 b ch W=2.4u L={length}u NF={nf} M={copies}\n"
                    f".model ch {kind} LEVEL=14 MOBMOD=0 EU=1 CAPMOD=1 NDEP=2e17 NSD=1e20 K1=.42 K2=-.02 "
                    f"VTH0={sign*.57} VFB=-.81 PHIN=.02 TOXE=3n TOXP=3n U0=.065 VSAT=90000 AT=0 ADOS=0 "
                    f"UTE=0 UA=0 UB=0 UC=0 UD=0 UA1=0 UB1=0 UC1=0 UD1=0 RDSW=0 RDSWMIN=0 PCLM=1.1 {card}\n"
                    f".options temp={temp} tnom=27 gmin=1e-12 reltol=1e-9\n"
                    f".dc Vd {sign*vd} {sign*vd} .01\n.print dc i(Vd)\n.ac lin 1 1 1\n.print ac ir(Vd)\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                dc, ac = [float(v) for v in re.findall(r"^[\d.eE+-]+\t([\d.eE+-]+)\s*$", result.stdout, re.M)]
                self.assertAlmostEqual(dc, current, delta=3e-5 * abs(current))
                self.assertAlmostEqual(-ac, slope, delta=3e-5 * abs(slope))

    def test_bsim4_card_minv_controls_moderate_inversion(self):
        # ngspice-47, BSIM4 eq. 3.8. Exercise the transfer curve and three
        # terminal derivatives with both polarities and drain orientations.
        for sign, vg, vd, vb, nf, temp, minv, mode, port, current, slope in (
                (1, 0.99, 0.036, -0.18, 1, 27, 0.62, 5, "g",
                 -1.5186007497e-05, 7.1313951492e-05),
                (-1, 0.69, -0.29, -0.41, 3, 80, -1.15, 0, "d",
                 -0.00010479083305, 0.0007496699174),
                (1, 0.74, 0.19, -0.12, 3, 80, 2.1, 2, "b",
                 -2.9450350094e-06, 1.4266348255e-05),
                (-1, 1.23, 0.85, -0.36, 1, 27, 2.1, 5, "g",
                 0.00015536918391, 0.00059481889226)):
            with self.subTest(sign=sign, minv=minv, port=port):
                kind = "NMOS" if sign > 0 else "PMOS"
                copies = 1 if nf == 1 else 1.7
                sources = "".join(f"V{p} {p} 0 {sign*v} AC {int(p == port)}\n"
                                  for p, v in zip("gdb", (vg, vd, vb)))
                result, _ = self.run_deck(
                    "Moderate inversion\n" + sources + f"M1 d g 0 b ch W=2.4u L=.28u NF={nf} M={copies}\n"
                    f".model ch {kind} LEVEL=14 MOBMOD={mode} EU=1 CAPMOD=1 NDEP=2e17 NSD=1e20 K1=.42 K2=-.02 "
                    f"VTH0={sign*.57} VFB=-.79 PHIN=.02 TOXE=3n TOXP=3n U0=.065 VSAT=90000 AT=0 ADOS=0 "
                    f"UTE=0 UA={'.25n' if mode == 2 else '2.5n'} UB=1.3e-18 UC={'-.58' if mode == 5 else '-.24n'} UD=3.8e17 "
                    f"UA1=0 UB1=0 UC1=0 UD1=0 RDSW=0 RDSWMIN=0 NFACTOR=0 CDSC=0 CIT=0 MINV={minv} VOFF=-.08\n"
                    f".options temp={temp} tnom=27 gmin=1e-12 reltol=1e-9\n"
                    f".dc Vd {sign*vd} {sign*vd} .01\n.print dc i(Vd)\n.ac lin 1 1 1\n.print ac ir(Vd)\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                dc, ac = [float(v) for v in re.findall(r"^[\d.eE+-]+\t([\d.eE+-]+)\s*$", result.stdout, re.M)]
                self.assertAlmostEqual(dc, current, delta=3e-5 * abs(current) + 1e-16)
                self.assertAlmostEqual(-ac, slope, delta=3e-5 * abs(slope) + 1e-16)

    def test_bsim4_mobility_five_field_and_body_factor(self):
        # ngspice-47. DC source current and the low-frequency derivative
        # of the drain current with respect to the selected physical port.
        for sign, vg, vd, vb, nf, copies, temp, profile, drive, current, slope in (
                (1, .99, .036, -.18, 1, 1, 27, "UA=3n UB=0 UC=-.36 UD=0 VFB=-.82", "g",
                 -1.974434501e-5, 8.619837442e-5),
                (-1, .69, -.29, -.41, 3, 1.7, 80, "UA=2.5n UB=1.3e-18 UC=-.58 UD=3.8e17 VFB=-.79", "d",
                 -8.892247378e-5, 8.434944358e-4),
                (1, 1.23, .85, -.36, 3, 1.7, 80, "UA=.4n UB=3.7e-18 UC=.29 UD=0 VFB=-.74", "b",
                 -5.435804496e-4, 1.718397936e-4),
                (-1, .99, .036, -.18, 1, 1, 27, "UA=1.7n UB=3.8e-18 UC=-.14 UD=5e17 VFB=.95", "g",
                 3.998990069e-5, 1.656241809e-4)):
            with self.subTest(polarity=sign, drive=drive, profile=profile):
                sources = "".join(f"V{p} {p} 0 {sign*v} AC {int(p == drive)}\n"
                                  for p, v in zip("gdb", (vg, vd, vb)))
                kind = "NMOS" if sign == 1 else "PMOS"
                result, _ = self.run_deck(
                    "Variability mobility model\n" + sources + f"M1 d g 0 b ch W=2.4u L=.28u NF={nf} M={copies}\n"
                    f".model ch {kind} LEVEL=14 MOBMOD=5 EU=1 CAPMOD=1 NDEP=2e17 NSD=1e20 K1=.42 K2=-.02 "
                    f"VTH0={sign*.57} PHIN=.02 TOXE=3n TOXP=3n U0=.065 VSAT=90000 AT=0 ADOS=0 UTE=0 "
                    f"{profile} UA1=0 UB1=0 UC1=0 UD1=0 RDSW=0 RDSWMIN=0\n"
                    f".options temp={temp} tnom=27 gmin=1e-12 reltol=1e-9\n.dc Vd {sign*vd} {sign*vd} .01\n"
                    ".print dc i(Vd)\n.ac lin 1 1 1\n.print ac ir(Vd)\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                dc, ac = [float(v) for v in re.findall(r"^[\d.eE+-]+\t([\d.eE+-]+)\s*$", result.stdout, re.M)]
                self.assertAlmostEqual(dc, current, delta=3e-5 * abs(current))
                self.assertAlmostEqual(-ac, slope, delta=3e-5 * abs(slope))

    def check_bsim4_drain(self, card, biases, geometry, options, expected):
        # The drain supply's current, and its derivatives by AC at the ports
        for port, slope in zip("gdb", expected[1:]):
            sources = "".join(f"V{p} {p} 0 {v} AC {int(p == port)}\n" for p, v in zip("gdb", biases))
            result, _ = self.run_deck(
                f"BSIM4 drain\n{sources}M1 d g 0 b ch {geometry}\n{card}\n.options {options} gmin=1e-12 reltol=1e-9\n"
                f".dc Vd {biases[1]} {biases[1]} .01\n.print dc i(Vd)\n.ac lin 1 1 1\n.print ac ir(Vd)\n.end\n")
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertNotIn("is not", result.stderr)
            dc, ac = [float(v) for v in re.findall(r"^[\d.eE+-]+\t([\d.eE+-]+)\s*$", result.stdout, re.M)]
            self.assertAlmostEqual(dc, expected[0], delta=3e-5 * abs(expected[0]))
            self.assertAlmostEqual(ac, slope, delta=3e-5 * abs(slope) + 1e-16)

    def test_bsim4_mobility_modes_three_four_and_six(self):
        # ngspice-47: mode 3 for gates of high permittivity (EU, UCS and UCSTE
        # by the card and by default), and modes 4 and 6, which replace the
        # threshold of modes 0 and 2 by the flat-band field.
        for mode, extra, sign, vg, vd, vb, temp, expected in (
                (3, "EU=1.4 UA=.5 UC=-.02 UD=.35 UCS=1.3 UCSTE=-.3 NFACTOR=1.4 CDSC=3e-4 CIT=1e-4", 1, 0.45, 0.05, 0, 27,
                 (-4.43293254e-09, -1.42946777e-07, -3.40698151e-08, -2.60249002e-08)),
                (3, "EU=1.4 UA=.5 UC=-.02 UD=.35 UCS=1.3 UCSTE=-.3 NFACTOR=1.4 CDSC=3e-4 CIT=1e-4", 1, 1.1, 0.9, -0.4, 85,
                 (-6.57787924e-04, -2.14132641e-03, -2.58987016e-04, -2.49286202e-04)),
                (3, "EU=1.4 UA=.5 UC=-.02 UD=.35 UCS=1.3 UCSTE=-.3 NFACTOR=1.4 CDSC=3e-4 CIT=1e-4", -1, 0.8, 0.1, -0.2, 27,
                 (4.35985672e-05, -6.72438542e-04, -1.74375534e-04, -9.66688784e-05)),
                (3, "EU=1.4 UA=.5 UC=-.02 UD=.35 UCS=1.3 UCSTE=-.3 NFACTOR=1.4 CDSC=3e-4 CIT=1e-4", -1, 1.2, 1.0, 0, -20,
                 (1.14776655e-03, -2.60468884e-03, -3.51854219e-04, -4.09585990e-04)),
                (3, "UA=.4 UD=.2", 1, 1.1, 0.9, -0.4, 85,
                 (-6.95606050e-04, -2.21412285e-03, -2.70000715e-04, -2.54910271e-04)),
                (3, "UA=.4 UD=.2", -1, 0.8, 0.1, -0.2, 27,
                 (4.69054432e-05, -6.92951364e-04, -1.90131742e-04, -1.00439904e-04)),
                (4, "UA=2.5n UB=1.3e-18 UC=-.24n UD=3.8e17", 1, 1.1, 0.9, -0.4, 85,
                 (-3.51786140e-04, -1.23911643e-03, -1.47138121e-04, -1.50108843e-04)),
                (4, "UA=2.5n UB=1.3e-18 UC=-.24n UD=3.8e17", -1, 1.2, 1.0, 0, -20,
                 (6.68416089e-04, -1.66990187e-03, -2.33785151e-04, -2.67687165e-04)),
                (6, "EU=1.1 UA=.25n UC=-.05n UD=3.8e17", 1, 1.1, 0.9, -0.4, 85,
                 (-3.45623063e-04, -1.22139701e-03, -1.44518360e-04, -1.55954100e-04)),
                (6, "EU=1.1 UA=.25n UC=-.05n UD=3.8e17", -1, 1.2, 1.0, 0, -20,
                 (9.64536865e-04, -2.46980731e-03, -3.14696719e-04, -4.32039075e-04)),
                (6, "UD=1e17", 1, 1.1, 0.9, -0.4, 85,
                 (-1.98800488e-08, -6.29129863e-08, -3.93314306e-09, -1.17345804e-08)),
                (6, "UD=1e17", -1, 0.8, 0.1, -0.2, 27,
                 (5.11035088e-05, -7.43235712e-04, -2.06363437e-04, -1.08410436e-04)),
                (4, "", 1, 1.1, 0.9, -0.4, 85,
                 (-6.06206932e-04, -1.97126516e-03, -2.42503933e-04, -2.32513409e-04)),
                (4, "", -1, 0.8, 0.1, -0.2, 27,
                 (4.44731040e-05, -6.37801780e-04, -1.80529280e-04, -9.28674186e-05))):
            with self.subTest(mode=mode, extra=extra, sign=sign, vg=vg):
                self.check_bsim4_drain(
                    f".model ch {'NMOS' if sign > 0 else 'PMOS'} LEVEL=14 VERSION=4.8.3 MOBMOD={mode} VTH0={sign*.45} "
                    "VFB=-.85 PHIN=.02 TOXE=3n TOXP=3n NDEP=2e17 NSD=1e20 K1=.42 K2=-.02 U0=.065 VSAT=90000 AT=0 "
                    f"ADOS=0 UTE=-1.2 RDSW=0 RDSWMIN=0 CAPMOD=1 {extra}",
                    (sign * vg, sign * vd, sign * vb), "W=2.4u L=.12u", f"temp={temp} tnom=27", expected)

    def test_bsim4_limits_of_the_exponentials(self):
        # ngspice-47: short-channel factors at an exponent of 0 and beyond the
        # limit of 34, and drive and drain exponents beyond it
        for extra, sign, vg, vd, vb, temp, expected in (
                ("DROUT=0 DSUB=.5 PDIBLC1=1e-14", 1, 1.2, 1.0, 0, 27,
                 (-1.69392810e-03, -7.12699118e-04, -2.54852902e-03, -1.83254244e-04)),
                ("DROUT=0 DSUB=.5 PDIBLC1=0 PDIBLC2=.01", -1, 1.0, 0.6, -0.3, -40,
                 (1.10079725e-04, -6.21232282e-04, -6.35251474e-05, -7.84213306e-05)),
                ("DROUT=1e-3 DSUB=.5", 1, 0.3, 0.05, -0.5, 27,
                 (-4.46759652e-09, -1.56770513e-07, -1.84747844e-07, -1.99644230e-08)),
                ("DSUB=.01", -1, 1.0, 0.6, -0.3, -40,
                 (3.48909686e-03, -2.68407248e-04, 1.25803441e-03, -2.77913802e-03)),
                ("DSUB=1e-4 ETA0=0 ETAB=0", -1, 1.0, 0.6, -0.3, -40,
                 (4.38750095e-04, -4.99913451e-06, 2.96421764e-05, 8.05892011e-07)),
                ("DVT1=0 DVT0=1e-15", 1, 1.2, 1.0, 0, 27,
                 (-7.47629149e-07, -4.11064093e-18, -7.10248366e-07, -3.85713058e-08)),
                ("DVT1W=0 DVT0W=1e-15", 1, 1.2, 1.0, 0, 27,
                 (-3.21996123e-04, -6.79526698e-04, -1.35478094e-04, -1.02980009e-04)),
                ("DVT1W=0 DVT0W=1e-15", -1, 1.0, 0.6, -0.3, -40,
                 (1.56600167e-04, -6.61375289e-04, -1.19100963e-04, -8.62493725e-05)),
                ("DVT1=50", 1, 1.2, 1.0, 0, 27,
                 (-2.38842738e-04, -6.40741744e-04, -1.09164222e-04, -1.34797752e-04)),
                ("DROUT=60 PDIBLC2=0", 1, 1.2, 1.0, 0, 27,
                 (-2.43857545e-04, -6.57191373e-04, -5.79434027e-05, -1.04719813e-04)),
                ("PDITS=.1 PDITSD=60", 1, 1.2, 1.0, 0, 27,
                 (-2.84543170e-04, -6.63529355e-04, -1.23786772e-04, -1.00052998e-04)),
                ("VOFF=-3", 1, 0.3, 0.05, -0.5, 27,
                 (-9.51921184e-10, -1.66983826e-08, -8.24701911e-09, -2.17553129e-09)),
                ("MINV=-8", 1, 1.2, 1.0, 0, 27,
                 (-4.87937296e-04, -4.66343196e-04, -1.83624305e-04, -9.40210762e-05)),
                ("DVTP0=1e-7 DVTP1=30", -1, 1.0, 0.6, -0.3, -40,
                 (1.12259899e-04, -6.17588817e-04, -9.38813427e-05, -7.94757691e-05))):
            with self.subTest(extra=extra, sign=sign, vg=vg):
                self.check_bsim4_drain(
                    f".model ch {'NMOS' if sign > 0 else 'PMOS'} LEVEL=14 VERSION=4.8.3 VTH0={sign*.45} VFB=-.85 PHIN=.02 "
                    f"TOXE=3n NDEP=2e17 NSD=1e20 K1=.42 K2=-.02 U0=.04 VSAT=90000 UA=1.2n RDSW=150 {extra}",
                    (sign * vg, sign * vd, sign * vb), "W=1u L=.1u", f"temp={temp} tnom=27", expected)

    def test_bsim4_intrinsic_input_resistance(self):
        # BSIM4 9.6 and 9.10. ngspice-47 driving-point admittance at 1 and
        # 100 GHz. The gate branch includes the electrode and the channel's
        # bias-dependent input resistance, including its zero-VDS limit.
        for sign, vg, vd, vb, nf, copies, mult_i, temp, sheet, params, refs in (
                (1, .99, .036, -.18, 1, 1, 1, 27, 38, "",
                 (4.735169801e-7, 3.725470395e-3, 9.094994974e-5, 7.155632415e-3)),
                (-1, .69, -.29, -.41, 3, 2, 1, 75, 85,
                 "DWJ=70n DWC=20n XL=30n XGL=20n XRCRG1=3.2 XRCRG2=1.2",
                 (2.648724730e-6, 7.872083975e-3, 1.722166687e-4, 5.118327557e-3)),
                (1, .87, 0, -.1, 2, .5, 1.6, 27, 38, "RDSW=480 RDSWMIN=55 XRCRG1=1.5 XRCRG2=.7",
                 (1.026684113e-6, 1.684583651e-3, 4.547262024e-5, 7.461149118e-4)),
                (-1, .23, .57, -.16, 1, 1, 1, 75, 11,
                 "ADOS=1 MOBMOD=0 UA=2e-10 UB=1e-18 UC=-3e-11 XRCRG1=3.8 XRCRG2=.4",
                 (4.268013801e-6, 2.152003821e-4, 3.008030145e-5, 1.516699024e-5))):
            with self.subTest(vd=vd, sign=sign):
                kind = "NMOS" if sign == 1 else "PMOS"
                result, _ = self.run_deck(
                    f"BSIM4 gate input resistance\nVg g 0 {sign*vg} AC 1\nVd d 0 {sign*vd}\n"
                    f"Vb b 0 {sign*vb}\nM1 d g 0 b ch W=2.4u L=.28u NF={nf} M={copies} MULT_I={mult_i} MULT_Q=1.35\n"
                    f".model ch {kind} LEVEL=14 CAPMOD=1 VTH0={sign*.49} TOXE=3n TOXP=3n U0=.065 "
                    "VSAT=90000 AT=0 ADOS=0 UTE=0 UA=0 UB=0 UC=0 UD=0 UA1=0 UB1=0 UC1=0 UD1=0 "
                    "A0=0 B0=0 KETA=0 K1=0 K2=0 RDSW=0 RDSWMIN=0 DWJ=18n WINT=12n LINT=9n XW=10n "
                    f"CGSO=550p CGDO=700p CGBO=140p RGATEMOD=2 NGCON=2 XGW=50n RSHG={sheet} {params}\n"
                    f".options temp={temp} tnom=27 gmin=1e-12\n.ac dec 1 1g 100g\n.print ac ir(Vg) ii(Vg)\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                rows = {float(f): (-float(r), -float(i)) for f, r, i in re.findall(
                    r"^([\d.eE+-]+)\t([^\s]+)\t([^\s]+)", result.stdout, re.M)}
                for j, frequency in enumerate((1e9, 1e11)):
                    for actual, ref in zip(rows[frequency], (refs[j], refs[2+j]), strict=True):
                        self.assertAlmostEqual(actual, ref, delta=3e-5 * ref)

    def test_bsim4_gate_electrode_resistance_and_noise(self):
        # BSIM4 9.10 / 12.1. Gate displacement current also carries the
        # electrode's Johnson noise through a noiseless transimpedance.
        # Reference amplitudes are from ngspice-47.
        for sign, vg, vd, vb, nf, copies, mult_i, temp, model, instance, refs in (
                (1, 1.05, .84, -.12, 1, 1, 1, 27, "RGATEMOD=1 RSHG=75", "",
                 (1.381149361e-15, 1.380978404e-13, 7.407703595e-12)),
                (-1, .74, -.28, -.4, 3, 2, .6, 85,
                 "RGATEMOD=0 RSHG=120 NGCON=1 XGW=100n XGL=30n DWJ=60n",
                 "RGATEMOD=1 NGCON=2 XGW=220n",
                 (9.715500957e-16, 9.715449189e-14, 9.235784343e-12)),
                (1, .74, -.28, -.4, 1, 2, 1, 85,
                 "RGATEMOD=1 RSHG=75 NGCON=2 XGW=120n XGL=30n XL=55n DWJ=45n", "",
                 (1.300671755e-15, 1.300654431e-13, 1.155794125e-11)),
                (1, 1.05, .84, -.12, 3, 1, 1, 27,
                 "RGATEMOD=1 RSHG=75 NGCON=2 XGW=120n", "RGATEMOD=0", (0, 0, 0))):
            with self.subTest(sign=sign, nf=nf, instance=instance):
                kind = "NMOS" if sign == 1 else "PMOS"
                result, _ = self.run_deck(
                    f"BSIM4 gate electrode\nVg g 0 {sign*vg} AC 1\nVd d 0 {sign*vd}\n"
                    f"Vb b 0 {sign*vb}\nHout out 0 Vg 1\n"
                    f"M1 d g 0 b ch W=2.4u L=.28u NF={nf} M={copies} MULT_I={mult_i} MULT_Q=1.35 {instance}\n"
                    f".model ch {kind} LEVEL=14 VTH0={sign*.5} TOXE=3n U0=.065 VSAT=90000 RDSW=0 "
                    f"RDSWMIN=0 LINT=7n WINT=12n DWJ=0 XW=10n CGSO=550p CGDO=700p CGBO=140p "
                    f"FNOIMOD=0 KF=0 NTNOI=0 {model}\n.options temp={temp} tnom=27 gmin=1e-12\n"
                    ".noise v(out) Vg dec 1 10meg 100g\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                rows = {float(f): float(a) for f, a in re.findall(
                    r"^([\d.eE+-]+)\t([^\s]+)\t", result.stdout, re.M)}
                for frequency, ref in zip((1e7, 1e9, 1e11), refs, strict=True):
                    self.assertAlmostEqual(rows[frequency], ref, delta=2e-5 * ref)

    def test_bsim4_gate_contact_limits(self):
        for model, message in (("NGCON=.5", "NGCON >= 1"), ("XGL=.28u", "XGL < L + XL")):
            with self.subTest(model=model):
                result, _ = self.run_deck(
                    "BSIM4 gate contact limits\nVg g 0 1\nVd d 0 .8\nM1 d g 0 0 ch L=.28u W=2u\n"
                    f".model ch NMOS LEVEL=14 RGATEMOD=1 {model}\n.op\n.end\n")
                self.assertEqual(result.returncode, 2, result.stderr)
                self.assertIn(message, result.stderr)

    def test_bsim4_induced_gate_noise_and_drain_correlation(self):
        # A capacitor shifts the measured gate current by 90 degrees. Adding
        # it to the intrinsic drain current makes the sign of the imaginary
        # cross spectrum visible at the output. References from ngspice-47,
        # except RNOIB=0 (both spectra vanish per the condition above 10.22).
        length_model = "RNOIA=.68 RNOIB=.32 RNOIC=.3 TNOIA=1.4e6 TNOIB=2.1e6 TNOIC=1.9e6"
        for sign, vg, vd, vb, nf, model, gain, refs in (
                (1, 1.04, .84, -.2, 1, "ADOS=0 TOXP=3n", 100,
                 (5.206275924e-12, 5.202112951e-12, 5.253857489e-12, 1.828714965e-10)),
                (1, 1.04, .84, -.2, 1, "RNOIB=0", 100, (0, 0, 0, 0)),
                (1, 1.04, .84, -.2, 1, "RNOIC=0", 100,
                 (4.936931717e-12, 4.936976666e-12, 5.365794478e-12, 1.743561492e-10)),
                (1, 1.04, .84, -.2, 1, "RNOIC=8", 100,
                 (4.936721027e-12, 4.915863647e-12, 2.834919429e-12, 1.693493084e-10)),
                (-1, .71, -.28, -.4, 3, "RNOIC=8", -100,
                 (4.762257240e-12, 4.782109091e-12, 6.762851341e-12, 1.713399188e-10)),
                (-1, .93, .035, -.13, 3, length_model, 0,
                 (1.531275097e-15, 1.531271776e-14, 1.530939813e-13, 1.498795810e-12)),
                (1, 1, 0, -.13, 1, "", 0,
                 (1.745180955e-15, 1.745174766e-14, 1.744556157e-13, 1.685832158e-12))):
            with self.subTest(sign=sign, vd=vd, model=model):
                kind = "NMOS" if sign == 1 else "PMOS"
                probe = "Vs -1" if vd < 0 else "Vprobe 1"
                output = (f"Hd channel 0 {probe}\nHg image 0 Vg -1\nCphase image iq 1p\n"
                          f"Vq iq 0 0\nHsum out channel Vq {gain}\n") if gain else "Hg out 0 Vg -1\n"
                result, _ = self.run_deck(
                    f"BSIM4 induced gate noise\nVd dd 0 {sign*vd}\nVprobe dd d 0\n"
                    f"Vg g 0 {sign*vg} AC 1\nVs s 0 0\nVb b 0 {sign*vb}\n{output}"
                    f"M1 d g s b ch W=1.8u L=.22u NF={nf}\n"
                    f".model ch {kind} LEVEL=14 VTH0={sign*.5} TOXE=3n U0=.065 VSAT=90000 AT=0 "
                    "LINT=6n XL=8n WINT=8n XW=10n FNOIMOD=0 KF=0 TNOIMOD=2 RDSW=0 RDSWMIN=0 "
                    "MOBMOD=0 UA=0 UB=0 UC=0 UD=0 UTE=0 UA1=0 UB1=0 UC1=0 UD1=0 A0=0 AGS=0 "
                    f"B0=0 K1=0 K2=0 KETA=0 CLC=0 {model}\n"
                    ".options temp=27 tnom=27 gmin=1e-12\n.noise v(out) Vg dec 1 100meg 100g\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                rows = re.findall(r"^[\d.eE+-]+\t([^\s]+)\t", result.stdout, re.M)
                self.assertEqual(len(rows), len(refs))
                for value, ref in zip(rows, refs, strict=True):
                    self.assertAlmostEqual(float(value), ref, delta=3e-5 * ref)

    def test_bsim4_induced_gate_noise_partly_correlated(self):
        # The correlation between the limits 0 and 1, and a bulk bias with
        # KETA. The circuit is that of the test above. ngspice-47 (run
        # 2026-12-24).
        for kind, sign, vg, vd, vb, card, refs in (
                ("NMOS", 1, 1.04, .84, 0, "", (3.528540177908e-12, 3.751678395268e-12, 1.688065647549e-10)),
                ("NMOS", 1, .7, .9, -.8, "KETA=-.15",
                 (4.812135334004e-13, 1.659241516154e-12, 3.039985526198e-11)),
                ("PMOS", -1, .8, -.3, -.6, "RNOIC=.3 TNOIC=1e6",
                 (3.753686287334e-12, 4.819087114141e-12, 1.706793091708e-10)),
                ("PMOS", -1, 1.1, .6, -.5, "KETA=-.1 A0=1.2 AGS=.2",
                 (3.496759107172e-12, 3.770659739954e-12, 1.690884025282e-10))):
            with self.subTest(kind=kind, vd=vd, card=card):
                probe, gain = ("Vs -1", -100) if vd < 0 else ("Vprobe 1", 100)
                result, _ = self.run_deck(
                    f"BSIM4 partly correlated gate noise\nVd dd 0 {sign*vd}\nVprobe dd d 0\n"
                    f"Vg g 0 {sign*vg} AC 1\nVs s 0 0\nVb b 0 {sign*vb}\nHd channel 0 {probe}\n"
                    f"Hg image 0 Vg -1\nCphase image iq 1p\nVq iq 0 0\nHsum out channel Vq {gain}\n"
                    f"M1 d g s b ch W=1.8u L=.22u\n.model ch {kind} LEVEL=14 VTH0={sign*.5} TOXE=3n U0=.065 "
                    f"VSAT=90000 FNOIMOD=0 KF=0 TNOIMOD=2 RDSW=0 RDSWMIN=0 {card}\n"
                    ".options temp=27 tnom=27 reltol=1e-9 abstol=1e-17 gmin=1e-12\n"
                    ".noise v(out) Vg dec 1 1g 100g\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                rows = re.findall(r"^[\d.eE+-]+\t([^\s]+)\t", result.stdout, re.M)
                self.assertEqual(len(rows), len(refs))
                for value, ref in zip(rows, refs, strict=True):
                    self.assertAlmostEqual(float(value) / ref, 1.0, delta=2e-5)

    def test_bsim4_partitioned_thermal_noise_at_gate_and_diffusions(self):
        # BSIM4 10.11-10.14 and ngspice-47. A noiseless 1 ohm
        # transimpedance measures the named terminal's short-circuit current.
        for sign, vg, vd, vb, copies, sheet, probe, model, refs in (
                (1, 1.04, .84, -.2, 1, 0, "Vg", "",
                 (3.334891241e-18, 3.334891241e-15, 3.334891241e-12)),
                (-1, .71, -.28, -.4, 2, 5, "Vg", "RNOIA=.65 RNOIB=1.4",
                 (4.946687596e-18, 4.946687595e-15, 4.946052921e-12)),
                (1, .93, .035, -.13, 1, 5, "Vprobe", "RNOIA=.68 RNOIB=0",
                 (5.251134801e-12, 5.251134830e-12, 5.279871171e-12)),
                (-1, 1, 0, -.13, 1, 5, "Vs", "",
                 (6.185898308e-12, 6.185899154e-12, 6.980744914e-12))):
            with self.subTest(probe=probe, vd=vd):
                kind = "NMOS" if sign == 1 else "PMOS"
                result, _ = self.run_deck(
                    f"BSIM4 partitioned thermal noise\nVd dd 0 {sign*vd}\nVprobe dd d 0\n"
                    f"Vg g 0 {sign*vg} AC 1\nVs s 0 0\nVb b 0 {sign*vb}\nH1 out 0 {probe} 1\n"
                    f"M1 d g s b ch W=1.8u L=.22u M={copies} NRD=.75 NRS=2.25\n"
                    f".model ch {kind} LEVEL=14 VTH0={sign*.5} TOXE=3n U0=.065 VSAT=90000 AT=0 "
                    f"LINT=6n XL=8n WINT=8n XW=10n RSH={sheet} CGSO=350p CGDO=100p CGBO=30p "
                    "FNOIMOD=0 KF=0 TNOIMOD=1 RDSW=0 RDSWMIN=0 MOBMOD=0 UA=0 UB=0 UC=0 UD=0 "
                    f"UTE=0 UA1=0 UB1=0 UC1=0 UD1=0 A0=0 AGS=0 B0=0 K1=0 K2=0 KETA=0 CLC=0 {model}\n"
                    ".options temp=27 tnom=27 gmin=1e-12\n.noise v(out) Vg dec 1 100k 100g\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                rows = {float(f): float(a) for f, a in re.findall(
                    r"^([\d.eE+-]+)\t([^\s]+)\t", result.stdout, re.M)}
                for frequency, ref in zip((1e5, 1e8, 1e11), refs, strict=True):
                    self.assertAlmostEqual(rows[frequency], ref, delta=5e-5 * ref)

    def test_bsim4_partition_noise_with_loaded_gate_and_drain(self):
        # ngspice-47. The series voltage source drives currents with different
        # phases at the gate and drain, which are both loaded and measured.
        for sign, vg, vd, nf, model, expected in (
                (1, 1.04, .84, 3, "RNOIA=.63 RNOIB=.29 TNOIA=1.6e6 TNOIB=.85e6",
                 (2.864410021e-9, 2.134678341e-9, 3.450882096e-10, 5.100715407e-11)),
                (-1, .71, -.28, 1, "RNOIA=.65 RNOIB=1.4",
                 (2.329743956e-9, 1.865355514e-9, 3.474552667e-10, 6.367293797e-11))):
            with self.subTest(sign=sign):
                kind = "NMOS" if sign == 1 else "PMOS"
                vb = -.2 if sign == 1 else -.4
                result, _ = self.run_deck(
                    f"BSIM4 differential output noise\nVd dd 0 {sign*vd}\nRd dd d 120\n"
                    f"Vg gg 0 {sign*vg} AC 1\nRg gg g 280\nVs ss 0 0\nRs ss s 45\nVb b 0 {sign*vb}\n"
                    "Cgg g 0 .48p\nCdd d 0 .8p\nCsd s d .2p\n"
                    f"M1 d g s b ch W=1.8u L=.22u NF={nf} NRD=.75 NRS=2.25\n"
                    f".model ch {kind} LEVEL=14 VTH0={sign*.5} TOXE=3n U0=.065 VSAT=90000 AT=0 "
                    "LINT=6n XL=8n WINT=8n XW=10n RSH=4 CGSO=1.2n CGDO=1.9n CGBO=100p "
                    "FNOIMOD=0 KF=0 TNOIMOD=1 RDSW=0 RDSWMIN=0 MOBMOD=0 UA=0 UB=0 UC=0 UD=0 "
                    f"UTE=0 UA1=0 UB1=0 UC1=0 UD1=0 A0=0 AGS=0 B0=0 K1=0 K2=0 KETA=0 CLC=0 {model}\n"
                    ".options temp=27 tnom=27 gmin=1e-12 reltol=1e-9\n.noise v(g,d) Vg dec 1 100meg 100g\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                rows = re.findall(r"^[\d.eE+-]+\t([^\s]+)\t", result.stdout, re.M)
                self.assertEqual(len(rows), len(expected))
                for actual, ref in zip(rows, expected, strict=True):
                    self.assertAlmostEqual(float(actual), ref, delta=2e-5 * ref)

    def test_bsim4_thermal_noise_from_channel_charge_and_diffusion_resistance(self):
        # ngspice-47, BSIM4 10.9 and 10.10. The drain-current probe has a
        # noiseless 1 ohm transimpedance. Channel noise is white, even at VDS=0.
        for sign, vg, vd, vb, nf, copies, temp, transport, variability, ref in (
                (1, .98, .035, -.13, 1, 1, 27, "", "", 6.255684765e-12),
                (-1, 1, 0, -.13, 3, 2, 80, "RDSW=750 RDSWMIN=110 DWJ=65n WR=1.4 PRWG=.3 PRWB=.15",
                 "", 5.912242943e-12),
                (1, .75, -.27, -.35, 3, 1, 27, "DLC=42n DWC=95n", "", 3.914507801e-12),
                (-1, .34, .52, -.18, 1, 2, 80, "UA=6e-10 UB=2e-18 UC=-4e-11 UTE=-1.4",
                 "", 1.132016390e-13),
                (1, 1.1, .82, -.13, 3, 2, 27, "", "MULT_I=2.2 MULT_FN=3", 1.215283412e-11)):
            with self.subTest(sign=sign, vd=vd, transport=transport):
                kind = "NMOS" if sign == 1 else "PMOS"
                result, _ = self.run_deck(
                    f"BSIM4 channel thermal noise\nVd dd 0 {sign*vd}\nVprobe dd d 0\n"
                    f"Vg g 0 {sign*vg} AC 1\nVs s 0 0\nVb b 0 {sign*vb}\nH1 out 0 Vprobe 1\n"
                    f"M1 d g s b ch W=1.8u L=.22u NF={nf} M={copies} {variability}\n"
                    f".model ch {kind} LEVEL=14 VTH0={sign*.5} TOXE=3n U0=.065 LINT=6n XL=8n "
                    "WINT=8n XW=10n FNOIMOD=0 KF=0 TNOIMOD=0 NTNOI=1 RDSW=0 RDSWMIN=0 "
                    "MOBMOD=0 UA=0 UB=0 UC=0 UD=0 UTE=0 UA1=0 UB1=0 UC1=0 UD1=0 "
                    f"A0=0 AGS=0 B0=0 K1=0 K2=0 KETA=0 CLC=0 {transport}\n"
                    f".options temp={temp} tnom=27 gmin=1e-12\n.noise v(out) Vg dec 1 10 1000\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                rows = re.findall(r"^(10|100|1000)\t([^\t]+)\t", result.stdout, re.M)
                self.assertEqual(len(rows), 3)
                for _, density in rows:
                    self.assertAlmostEqual(float(density), ref, delta=3e-5 * ref)

    def test_bsim4_unified_flicker_noise_across_inversion(self):
        # BSIM4 10.2-10.8, against ngspice-47
        for sign, vg, vd, vb, nf, copies, mult_i, mult_fn, temp, model, refs in (
                (1, 1.14, .88, 0, 1, 1, 1, 1, 27, "NOIC=8.75",
                 (2.524950386e-8, 7.984594198e-9, 2.524950386e-9)),
                (-1, .93, .035, 0, 1, .5, 1, 1, 75, "FNOIMOD=1 NOIC=8.75",
                 (4.164173646e-10, 1.316827329e-10, 4.164173646e-11)),
                (1, .78, -.28, -.42, 3, 2, 1.7, 2.25, 75,
                 "NOIA=4.3e41 NOIB=2.4e26 NOIC=4 EM=9e7 LINTNOI=12n",
                 (3.478045529e-8, 1.099854568e-8, 3.478045529e-9)),
                (-1, .24, .55, 0, 3, 1, 1, 1, 27,
                 "NOIA=3.6e41 NOIC=8.75 CIT=1.4m K1=.61 K2=-.035 A0=1.15 KETA=-.025 AGS=.12",
                 (1.156922518e-16, 3.658510234e-17, 1.156922518e-17)),
                (1, 1.14, .88, 0, 3, 2, 1, 1, 75, "NOIA=4.3e41 NOIB=2.4e26 NOIC=4 EM=0 EF=1.35",
                 (1.860236735e-8, 3.931589951e-9, 8.309372271e-10))):
            with self.subTest(sign=sign, vg=vg, vd=vd):
                kind = "NMOS" if sign == 1 else "PMOS"
                result, _ = self.run_deck(
                    f"BSIM4 physical flicker spectrum\nVd dd 0 {sign*vd}\nVprobe dd d 0\n"
                    f"Vg g 0 {sign*vg} AC 1\nVs s 0 0\nVb b 0 {sign*vb}\nHprobe out 0 Vprobe 1\n"
                    f"M1 d g s b ch W=2.1u L=.25u NF={nf} M={copies} MULT_I={mult_i} MULT_FN={mult_fn}\n"
                    f".model ch {kind} LEVEL=14 VTH0={sign*.49} U0=.063 VSAT=92000 AT=0 TOXE=3n EPSROX=3.9 "
                    "NDEP=1.7e17 XJ=.12u LINT=7n XL=10n WINT=11n XW=6n RDSW=0 RDSWMIN=0 MOBMOD=0 "
                    "UA=0 UB=0 UC=0 UD=0 UTE=0 UA1=0 UB1=0 UC1=0 UD1=0 A0=0 AGS=0 B0=0 K1=0 K2=0 "
                    f"KETA=0 CIT=0 CF=0 TNOIMOD=0 NTNOI=0 {model}\n"
                    f".options temp={temp} tnom=27 reltol=1e-9 abstol=1e-17 gmin=1e-12\n"
                    ".noise v(out) Vg dec 1 10 1000\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                rows = re.findall(r"^(?:10|100|1000)\t([^\s]+)\t", result.stdout, re.M)
                self.assertEqual(len(rows), len(refs))
                for value, ref in zip(rows, refs, strict=True):
                    self.assertAlmostEqual(float(value), ref, delta=5e-5 * ref)

    def test_bsim4_default_trap_densities(self):
        # The defaults of NOIA, NOIB and NOIC are those of the BSIM4 4.8.3
        # code; the manual has 8.75 for NOIC, and not 8.75e9. ngspice-47 (run
        # 2026-12-24): the noise density at 1 kHz.
        for kind, sign, vg, vd, temp, expected in (
                ("NMOS", 1, 1.2, .3, 27, 2.611580850337e-9),
                ("PMOS", -1, 1.2, .3, 27, 1.396379672614e-9),
                ("NMOS", 1, 1.2, 1.2, 110, 3.191726835256e-9),
                ("PMOS", -1, .6, 1, 27, 1.025481503492e-11)):
            with self.subTest(kind=kind, vg=vg, vd=vd, temp=temp):
                result, _ = self.run_deck(
                    f"BSIM4 default trap densities\nVd dd 0 {sign*vd}\nVprobe dd d 0\nVg g 0 {sign*vg} AC 1\n"
                    "Hprobe out 0 Vprobe 1\nM1 d g 0 0 ch W=10u L=.25u\n"
                    f".model ch {kind} LEVEL=14 TOXE=3n VTH0={sign*.5} U0=.05 VSAT=8e4\n"
                    f".options temp={temp} tnom=27 reltol=1e-9 abstol=1e-17 gmin=1e-12\n"
                    ".noise v(out) Vg lin 1 1k 1k\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                row = re.search(r"^1000\t(\S+)\t", result.stdout, re.M)
                self.assertIsNotNone(row, result.stdout)
                self.assertAlmostEqual(float(row[1]) / expected, 1.0, delta=3e-5)

    def test_bsim4_flicker_noise_with_a_bulk_bias(self):
        # The bulk charge factor of the flicker noise has no body-bias factor
        # of KETA (b4ld.c and b4noi.c of BSIM4 4.8.3). ngspice-47 (run
        # 2026-12-24): the noise density at 1 kHz.
        for kind, sign, vg, vd, vb, temp, card, expected in (
                ("NMOS", 1, 1.2, 1.2, -.8, 27, "", 3.246838996080e-9),
                ("PMOS", -1, 1.2, .3, -.6, 110, "KETA=-.12", 9.152813568222e-10),
                ("NMOS", 1, 1, -.5, -1, 27, "KETA=-.2 A0=1.3 AGS=.2", 4.729866182704e-9)):
            with self.subTest(kind=kind, vd=vd, vb=vb, card=card):
                result, _ = self.run_deck(
                    f"BSIM4 flicker noise with a bulk bias\nVd dd 0 {sign*vd}\nVprobe dd d 0\nVg g 0 {sign*vg} AC 1\n"
                    f"Vb b 0 {sign*vb}\nHprobe out 0 Vprobe 1\nM1 d g 0 b ch W=10u L=.25u\n"
                    f".model ch {kind} LEVEL=14 TOXE=3n VTH0={sign*.5} U0=.05 VSAT=8e4 {card}\n"
                    f".options temp={temp} tnom=27 reltol=1e-9 abstol=1e-17 gmin=1e-12\n"
                    ".noise v(out) Vg lin 1 1k 1k\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                row = re.search(r"^1000\t(\S+)\t", result.stdout, re.M)
                self.assertIsNotNone(row, result.stdout)
                self.assertAlmostEqual(float(row[1]) / expected, 1.0, delta=2e-5)

    # A BSIM4 card whose gate oxide of 1.5 nm lets a tunnelling current through
    TUNNELLING = {"nmos": "vth0=.4 k1=.35 k2=0 lpe0=0 u0=.03 toxe=1.5n ndep=1e18 vsat=1e5",
                  "pmos": "vth0=-.4 k1=.35 k2=0 lpe0=0 u0=.01 toxe=1.5n ndep=1e18 vsat=1e5"}

    def tunnelling_deck(self, kind, card, voltages, geometry="w=10u l=1u", temp=27, ac=None, controls=""):
        sign = 1 if kind == "nmos" else -1
        sources = "".join(f"V{t} {t} 0 DC {sign*v} AC {int(t == ac)}\n"
                          for t, v in zip("gdb", voltages, strict=True))
        return (f"Gate tunnelling\n{sources}Vs s 0 0\nM1 d g s b ch {geometry}\n"
                f".model ch {kind} level=14 version=4.8.3 {self.TUNNELLING[kind]} {card}\n"
                f".options temp={temp} tnom=27 reltol=1e-9 abstol=1e-20 vntol=1e-12 gmin=1e-20\n{controls}.end\n")

    def test_bsim4_gate_tunnelling_dc(self):
        # ngspice-47 (run 2026-12-24): the currents of Vg, Vd, Vs and Vb.
        # IGCMOD gives the currents to the channel (divided by PIGCD, whose
        # default depends on the bias) and to the overlaps of length DLCIG,
        # and IGBMOD that to the bulk.
        short = "w=2u l=.12u nf=3 m=2"
        for kind, card, voltages, temp, geometry, reference in (
                ("nmos", "igcmod=1", (1.2, 0, 0), 27, "w=10u l=1u",
                 (-2.98059319e-06, 1.490296595e-06, 1.490296595e-06, 0)),
                ("pmos", "igcmod=2", (1.2, .05, 0), 27, "w=10u l=1u",
                 (2.027110051e-09, 3.616133958e-05, -3.616336669e-05, 0)),
                ("nmos", "igcmod=2 pigcd=.3 nigc=1.4 aigc=.0133 bigc=.0017 cigc=.07", (.8, .6, -.6), 110, short,
                 (-3.478537076e-08, -.0003632997616, .0003633345469, 0)),
                ("nmos", "igcmod=1 dlcig=20n dlcigd=35n poxedge=.95 ntox=1.3 toxref=2n", (1.1, -.7, -.9), 27,
                 "w=10u l=1u", (-1.495758901e-06, .001496804969, -.00149530921, 0)),
                ("pmos", "igcmod=2 lint=8n ngate=8e19 vfbsdoff=.12 tvfbsdoff=.002 aigs=.0101 aigsd=.0094 "
                 "bigsd=.0007 cigsd=.04", (-.9, .5, -.4), 110, short,
                 (-5.269783864e-09, 4.033528261e-09, 1.236255603e-09, 0)),
                ("nmos", "igbmod=1", (1.2, 1.2, 0), 27, "w=10u l=1u",
                 (-8.735892878e-08, -.0008126793512, .0008126793512, 8.735892878e-08)),
                ("pmos", "igbmod=1 aigbacc=.013 bigbacc=.0016 cigbacc=.07 nigbacc=1.2", (-1.2, 0, 0), 27,
                 "w=10u l=1u", (-1.525280578e-06, 0, 0, 1.525280578e-06)),
                ("pmos", "igbmod=1 aigbinv=.0108 bigbinv=.00094 cigbinv=.0065 eigbinv=.9 nigbinv=2.5",
                 (1.1, -.7, -.9), 110, short + " mult_i=1.5",
                 (4.61158197e-07, -.001819242373, .001819242373, -4.61158197e-07)),
                ("nmos", "igcmod=2 igbmod=1 dlcig=10n dlcigd=14n aigd=.0128 bigd=.0016 cigd=.07 lpe0=2e-7 k3=5 "
                 "w0=1e-6 dvt0=1.5 kt1=-.2 kt1l=1e-9", (.9, .3, -.3), 110, short,
                 (-1.709187179e-08, -.0002708907128, .0002709077599, 4.477702306e-11)),
                ("nmos", "igcmod=2 igbmod=1 dlcig=10n tempmod=2 at=1e-3 ua1=1e-3 ub1=0 uc1=0", (.9, .3, -.3), 110,
                 short, (-1.074570398e-08, -.0005281817589, .0005281924131, 9.144898946e-11))):
            with self.subTest(kind=kind, card=card, voltages=voltages):
                gate = voltages[0] if kind == "nmos" else -voltages[0]
                result, _ = self.run_deck(self.tunnelling_deck(
                    kind, card, voltages, geometry, temp,
                    controls=f".dc Vg {gate} {gate} 1\n.print dc i(Vg) i(Vd) i(Vs) i(Vb)\n"))
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertNotIn("is not used", result.stderr)
                _, rows = self.table(result.stdout, "DC Sweep Table")
                for value, expected in zip(rows[0][1:], reference, strict=True):
                    self.assertAlmostEqual(value, expected, delta=1e-5 * abs(expected) + 1e-16)

    def test_bsim4_gate_tunnelling_ac(self):
        # ngspice-47 (run 2026-12-24): the real part of the current of Vg for
        # a unit AC voltage at the gate, the drain and the bulk. That of the
        # bulk comes from the DC currents of ngspice around Vb: for Igb its AC
        # (b4ld.c) also multiplies the derivative of the factor Vgs - Vbs by
        # dVbseff/dVbs, which puts it off by 0.13 % in the third case.
        for kind, card, voltages, reference in (
                ("nmos", "igcmod=1 dlcig=20n", (.8, 1, -.5), (-1.136857891e-07, 1.112666634e-08, -1.762881e-10)),
                ("pmos", "igcmod=2 pigcd=.3", (1.1, -.6, -.7), (-2.070503462e-06, 2.069833391e-06, -1.255676321e-07)),
                ("nmos", "igbmod=1", (1.2, .3, 0), (-9.553130948e-07, 0, 7.17349602e-08)),
                ("pmos", "igbmod=1", (-1, .4, -.2), (-6.68527459e-07, 0, 6.680062735e-07))):
            for port, expected in zip("gdb", reference, strict=True):
                with self.subTest(kind=kind, card=card, port=port):
                    result, _ = self.run_deck(self.tunnelling_deck(
                        kind, card, voltages, ac=port, controls=".ac lin 1 1 1\n.print ac ir(Vg)\n"))
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    _, rows = self.table(result.stdout, "AC Analysis Table")
                    self.assertAlmostEqual(rows[0][1], expected, delta=1e-5 * abs(expected) + 1e-16)

    def test_bsim4_gate_tunnelling_shot_noise(self):
        # ngspice-47 (run 2026-12-24): the noise voltage at the gate behind
        # 1 Mohm and at the drain behind 100 ohm, without flicker noise. The
        # gate currents add their shot noise, 2 q I each: without them the
        # gate has 1.287e-7 V/rtHz of its resistor.
        for kind, card, voltages, at_gate, at_drain in (
                ("nmos", "igcmod=1 dlcig=20n", (.8, 1, -.5), 1.437270971882e-07, 1.252395836197e-08),
                ("pmos", "igcmod=2 pigcd=.3", (1.1, -.6, -.7), 1.854587155616e-07, 7.058003335367e-09),
                ("nmos", "igbmod=1", (1.2, .3, 0), 1.12183599232e-07, 5.751678857135e-09),
                ("pmos", "igbmod=1", (-1, .4, -.2), 9.92180857169e-08, 1.287480723393e-09)):
            for node, expected in (("g", at_gate), ("d", at_drain)):
                with self.subTest(kind=kind, card=card, node=node):
                    deck = self.tunnelling_deck(kind, card + " noia=0 noib=0 noic=0", voltages, ac="g",
                                                controls=f".noise v({node}) Vg lin 1 1k 1k\n")
                    deck = deck.replace("Vg g 0", "Rg gg g 1meg\nVg gg 0").replace("Vd d 0", "Rd dd d 100\nVd dd 0")
                    result, _ = self.run_deck(deck)
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    noise = float(re.search(r"^1000\t(\S+)\t", result.stdout, re.M)[1])
                    self.assertAlmostEqual(noise, expected, delta=2e-5 * expected)

    def test_bsim4_gate_tunnelling_discharges_the_gate(self):
        # ngspice-47 (run 2026-12-24): a capacitor of 1 pF at the gate loses
        # its charge through the oxide alone. The pole of the same node is
        # that of its AC voltage: V = R I / (1 - s / pole).
        for kind, sign, reference in (("nmos", 1, (.905329, .597043, .490255)),
                                      ("pmos", -1, (-1.14717, -1.00985, -.904179))):
            with self.subTest(kind=kind):
                circuit = (f"Gate discharge\nM1 0 g 0 0 ch w=10u l=1u\nC1 g 0 1p\n"
                           f".model ch {kind} level=14 version=4.8.3 {self.TUNNELLING[kind]} "
                           "igcmod=2 igbmod=1 dlcig=20n\n.options reltol=1e-9 abstol=1e-20 gmin=1e-20\n")
                result, _ = self.run_deck(
                    circuit + f".ic v(g)={1.2*sign}\n.tran 1n 2u uic\n.measure tran a find v(g) at=.2u\n"
                    ".measure tran b find v(g) at=1u\n.measure tran c find v(g) at=2u\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                for name, expected in zip("abc", reference, strict=True):
                    value = float(re.search(rf"^{name} = (\S+)", result.stdout, re.M)[1])
                    self.assertAlmostEqual(value, expected, delta=1e-5)

                result, _ = self.run_deck(
                    circuit + f"I1 0 g {2e-6*sign} AC 1\n.pz g 0 g 0 cur pol\n.ac lin 1 100k 100k\n"
                    ".print ac vr(g) vi(g)\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                pole = float(re.search(r"^ +1 +(-\S+) +0", result.stdout, re.M)[1])
                _, rows = self.table(result.stdout, "AC Analysis Table")
                frequency, real, imaginary = rows[0]
                expected = 2 * math.pi * frequency * real / imaginary
                self.assertAlmostEqual(pole, expected, delta=2e-5 * abs(expected))

    def test_bsim4_gate_tunnelling_card(self):
        # As in the BSIM4 4.8.3 code: a selector out of range is 0, DLCIG
        # defaults to LINT, a negative length is 0, and a factor that must be
        # positive stops the program (only when its current is selected).
        def gate_current(card):
            result, _ = self.run_deck(self.tunnelling_deck(
                "nmos", card, (1.2, 1.2, 0), controls=".dc Vg 1.2 1.2 1\n.print dc i(Vg)\n"))
            if result.returncode:
                return None, result.stderr
            return self.table(result.stdout, "DC Sweep Table")[1][0][1], result.stderr

        for card, warning in (("igcmod=3", "IGCMOD 3 is not one of 0 to 2; 0 is used"),
                              ("igbmod=2", "IGBMOD 2 is not one of 0 to 1; 0 is used")):
            current, messages = gate_current(card)
            self.assertAlmostEqual(current, 0, delta=1e-18)
            self.assertIn(warning, messages)
        without_overlap = gate_current("igcmod=1")[0]
        self.assertLess(gate_current("igcmod=1 lint=8n")[0], 5 * without_overlap)
        self.assertEqual(gate_current("igcmod=1 lint=8n")[0], gate_current("igcmod=1 lint=8n dlcig=8n dlcigd=8n")[0])
        current, messages = gate_current("igcmod=1 dlcig=-5n")
        self.assertEqual(current, without_overlap)
        self.assertIn("dlcig=-5e-09 is negative; 0 is used", messages)
        for name, selector in (("nigc", "igcmod"), ("poxedge", "igcmod"), ("pigcd", "igcmod"), ("toxref", "igcmod"),
                               ("nigbacc", "igbmod"), ("nigbinv", "igbmod"), ("toxref", "igbmod")):
            with self.subTest(name=name, selector=selector):
                current, messages = gate_current(f"{selector}=1 {name}=0")
                self.assertIsNone(current)
                self.assertIn(f"BSIM4 {name.upper()} must be positive", messages)
                self.assertIsNotNone(gate_current(f"{name}=0")[0])

    def test_bsim4_noise_length_validation(self):
        for mode, lintnoi, expected_status in ((1, "240n", 0), (1, "250n", 1),
                                               (1, "260n", 1), (0, "260n", 0)):
            with self.subTest(mode=mode, lintnoi=lintnoi):
                result, _ = self.run_deck(
                    "BSIM4 flicker-noise length\nVd d 0 1\nVg g 0 1 AC 1\n"
                    "M1 d g 0 0 ch W=2u L=.5u\n"
                    f".model ch NMOS LEVEL=14 FNOIMOD={mode} LINT=0 LINTNOI={lintnoi}\n"
                    ".noise v(d) Vg lin 2 10 20\n.end\n")
                self.assertEqual(result.returncode, expected_status, result.stderr)
                if expected_status:
                    self.assertIn("effective flicker-noise length must be positive", result.stderr)

    def test_bsim4_empirical_flicker_noise_uses_channel_current(self):
        # BSIM4 equation 10.1, ngspice-47. A noiseless 1 ohm transimpedance
        # reads the drain current. NTNOI=0 isolates flicker at all three frequencies.
        for sign, vg, vd, vb, nf, copies, temp, kf, af, ef, mult_fn, expected in (
                (1, 1.12, .9, -.22, 1, 1, 65, 1e-20, 1, 1, 1,
                 (2.06623542e-5, 6.53401012e-6, 2.06623542e-6)),
                (1, .85, -.28, -.4, 3, 2, 65, 2e-20, .73, 1.4, 1,
                 (7.21273643e-5, 1.43913012e-5, 2.87144209e-6)),
                (-1, .95, .08, -.12, 3, 2, -20, 3e-19, 1.4, .65, 2.5,
                 (2.65378057e-5, 1.25563962e-5, 5.94107467e-6)),
                (-1, .17, .45, -.18, 3, 1, 65, 3e-19, 1.4, .65, 1,
                 (2.75755679e-11, 1.30474146e-11, 6.17340067e-12))):
            with self.subTest(sign=sign, vg=vg, temp=temp):
                kind = "NMOS" if sign == 1 else "PMOS"
                result, _ = self.run_deck(
                    f"BSIM4 drain current noise\nVd dd 0 {sign*vd}\nVprobe dd d 0\n"
                    f"Vg g 0 {sign*vg} AC 1\nVs s 0 0\nVb b 0 {sign*vb}\nH1 out 0 Vprobe 1\n"
                    f"M1 d g s b ch W=1.8u L=.22u NF={nf} M={copies} MULT_FN={mult_fn}\n"
                    f".model ch {kind} LEVEL=14 VTH0={sign*.5} TOXE=3n LINT=7n XL=30n LL=2e-15 "
                    f"EPSROX=3.9 U0=.06 FNOIMOD=0 KF={kf} AF={af} EF={ef} NTNOI=0\n"
                    f".options temp={temp} tnom=27 gmin=1e-12\n.noise v(out) Vg dec 1 10 1000\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                rows = re.findall(r"^(10|100|1000)\t([^\t]+)\t", result.stdout, re.M)
                self.assertEqual(len(rows), len(expected))
                for (_, density), ref in zip(rows, expected, strict=True):
                    self.assertAlmostEqual(float(density), ref, delta=5e-5 * ref)

    def test_bsim4_zero_current_flicker_exponents(self):
        # ngspice-47. AF=0 gives a current-independent spectrum. For AF<0
        # the single-copy current used for the power is bounded at 1e-38 A.
        for exponent, multiplier, amplitude in ((0, 1, 1.339773766e-3),
                                                (-.5, 1e-4, 4.236736650e4),
                                                (-.5, 0, 0)):
            with self.subTest(exponent=exponent, multiplier=multiplier):
                result, _ = self.run_deck(
                    "Zero drain bias flicker\nVd dd 0 0\nVp dd d 0\nVg g 0 .9 AC 1\nH1 out 0 Vp 1\n"
                    f"M1 d g 0 0 ch W=1.8u L=.22u MULT_FN={multiplier}\n"
                    ".model ch NMOS LEVEL=14 TOXE=3n LINT=7n XL=30n LL=2e-15 "
                    f"FNOIMOD=0 KF=1e-20 AF={exponent} EF=1 NTNOI=0\n"
                    ".noise V(out) Vg dec 1 10 1000\n.end\n")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                row = re.search(r"^10\t([^\t]+)\t", result.stdout, re.M)
                self.assertIsNotNone(row, result.stdout)
                self.assertAlmostEqual(float(row[1]), amplitude, delta=2e-5 * amplitude)

    def test_jfet_channel_noise_and_flicker_follow_the_drain_bias(self):
        # The 1-ohm CCVS reads the drain current while the voltage sources
        # hold every terminal potential fixed. Its output density squared
        # is the sum of the two drain-current noise densities. The values
        # below are ngspice-47's individual device spectra at 10 Hz.
        for kind, sign, vd, vg, vs, area, temp, af, thermal, flicker in (
                ("NJF", 1, 2, -1, 0, 1, 27, 1, 2.25434499e-24, 1.02000003e-19),
                ("PJF", -1, 0, -.6, .15, 3, 27, 1.5, 9.96055814e-25, 1.30516076e-21),
                ("NJF", 1, 2, -3, 0, 1, 27, 1, 0, 5.01e-27),
                ("PJF", -1, .12, .45, 0, .5, 75, .7, 1.53999869e-25, 6.59920580e-19)):
            for kf in (0, 1e-14):
                with self.subTest(kind=kind, vd=vd, vg=vg, kf=kf):
                    result, _ = self.run_deck(
                        f"JFET drain noise\nVd dd 0 {sign*vd}\nVprobe dd d 0\n"
                        f"Vs s 0 {sign*vs}\nVg g 0 DC {sign*vg} AC 1\nH1 out 0 Vprobe 1\n"
                        f"J1 d g s jm {area}\n.model jm {kind}(VTO=-2 BETA=100u LAMBDA=.01 KF={kf} AF={af})\n"
                        f".options temp={temp} reltol=1e-8\n.noise v(out) Vg dec 1 10 1000\n.end\n")
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    rows = re.findall(r"^(10|100|1000)\t([^\t]+)\t", result.stdout, re.M)
                    self.assertEqual(len(rows), 3)
                    for frequency, density in rows:
                        expected = math.sqrt(thermal + (10*flicker/float(frequency) if kf else 0))
                        self.assertAlmostEqual(float(density), expected, delta=2e-5*expected)

    def test_differential_noise_is_independent_of_terminal_order(self):
        spectra = []
        for output in ("out,0", "0,out", "out,out"):
            result, _ = self.run_deck("t\nV1 in 0 DC 0 AC 1\nR1 in out 1k\nR2 out 0 1k\n"
                                      f".noise v({output}) V1 lin 1 1k 1k\n.end\n")
            self.assertEqual(result.returncode, 0, result.stderr)
            line = result.stdout.split("=== Noise Analysis ===\n")[1].splitlines()[1]
            spectra.append([float(x) for x in line.split()[1:]])
        self.assertGreater(spectra[0][0], 0.0)
        self.assertEqual(spectra[1], spectra[0])
        self.assertEqual(spectra[2], [0.0, 0.0])

    def test_input_noise_at_a_transfer_null(self):
        # ngspice-47 limits the gain magnitude to 1e-10 in inoise_spectrum.
        for gain in ("0", "1e-22", "1e-8"):
            result, _ = self.run_deck(
                f"t\nV1 in 0 DC 0 AC 1\nE1 drv 0 in 0 {gain}\n"
                "R1 drv out 1k\nR2 out 0 1k\n.noise v(out) V1 lin 1 1k 1k\n.end\n")
            self.assertEqual(result.returncode, 0, result.stderr)
            line = result.stdout.split("=== Noise Analysis ===\n")[1].splitlines()[1]
            _, output_noise, input_noise = map(float, line.split())
            self.assertGreater(input_noise, 0.0)
            expected_gain = max(float(gain) / 2, 1e-10)
            self.assertAlmostEqual(output_noise / input_noise / expected_gain, 1.0, places=5)

    def test_measure_bounds_on_a_wide_ac_sweep(self):
        result, _ = self.run_deck(
            "t\nV1 in 0 AC 1\nR1 in out 1k\nC1 out 0 1u\n.ac dec 1 1 10G\n"
            ".meas ac outside find vm(out) at=0\n.meas ac first find vm(out) at=1\n"
            ".meas ac early when vm(out)=0.999 to=1\n.end\n")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("outside failed", result.stdout)
        self.assertIn("first = ", result.stdout)
        self.assertIn("early failed", result.stdout)

    # v(a) at 0.65 V and 1 mV by the series of the circuit by hand (the unit
    # tests of test_distortion.cpp): 4.81076e-4 V at f1, -1.16081e-6 V at 2f1,
    # 2.0035e-9 V at 3f1; twice and three times these at f1 +- f2 and 2f1 - f2
    DISTORTION = ("t\nV1 in 0 DC 0.65 DISTOF1 1m DISTOF2 1m\nR1 in a {r}\nD1 a 0 dm\n"
                  ".param r=100\n.model dm D(IS=1e-14)\n")

    def distortion_tables(self, text):
        """The tables of .DISTO by their title: their column names and rows"""
        tables = {}
        for block in text.split("\n=== ")[1:]:
            title, *lines = block.splitlines()
            if title.startswith("Distortion"):
                rows = [line.split("\t") for line in itertools.takewhile(bool, lines)]
                rows = [row for row in rows if len(row) == len(rows[0])]
                tables[title.removesuffix(" ===")] = (rows[0], [[float(x) for x in row] for row in rows[1:]])
        return tables

    def test_distortion_of_one_tone(self):
        result, _ = self.run_deck(self.DISTORTION + ".disto dec 1 1k 100k\n.print disto v(a) vm(a) vdb(a) v(none)\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(".PRINT DISTO v(none): no such node", result.stderr)
        tables = self.distortion_tables(result.stdout)
        self.assertEqual(list(tables), ["Distortion Product 2f1", "Distortion Product 3f1", "Distortion Ratios to f1 (%)"])
        for title, value in (("2f1", -1.16081e-6), ("3f1", 2.0035e-9)):
            names, rows = tables["Distortion Product " + title]
            self.assertEqual(names, ["f1 (Hz)", "v(a)_real", "v(a)_imag", "vm(a)", "vdb(a)"])
            self.assertEqual([row[0] for row in rows], [1e3, 1e4, 1e5])
            for row in rows:
                self.assertAlmostEqual(row[1] / value, 1.0, places=4)
                self.assertAlmostEqual(row[3] / abs(value), 1.0, places=4)
                self.assertAlmostEqual(row[4], 20 * math.log10(abs(value)), places=2)
        names, rows = tables["Distortion Ratios to f1 (%)"]
        self.assertEqual(names, ["f1 (Hz)", "HD2 v(a)", "HD3 v(a)"])  # once for the three forms of v(a)
        self.assertAlmostEqual(rows[0][1] / 0.241294, 1.0, places=4)
        self.assertAlmostEqual(rows[0][2] / 4.16461e-4, 1.0, places=4)

        with open(self.directory / "circuit_disto.csv", newline="") as file:
            rows = list(csv.DictReader(line for line in file if not line.startswith("#")))
        self.assertEqual(len(rows), 3)
        self.assertEqual(float(rows[2]["frequency"]), 1e5)
        self.assertAlmostEqual(float(rows[2]["f1:v(a)_real"]) / 4.81076e-4, 1.0, places=5)
        self.assertAlmostEqual(float(rows[2]["2f1:v(a)_real"]) / -1.16081e-6, 1.0, places=5)
        self.assertAlmostEqual(float(rows[2]["3f1:v(a)_mag_dB"]), 20 * math.log10(2.0035e-9), places=4)
        self.assertAlmostEqual(abs(float(rows[2]["2f1:v(a)_phase_deg"])), 180.0, places=6)
        self.assertAlmostEqual(float(rows[2]["2f1:v(a)_percent"]) / 0.241294, 1.0, places=5)
        self.assertNotIn("f1:v(a)_percent", rows[2])
        self.assertEqual(float(rows[2]["2f1:v(in)_real"]), 0.0)

    def test_distortion_of_two_tones(self):
        result, _ = self.run_deck(self.DISTORTION + ".disto lin 1 1k 1k 0.9\n.print disto v(in,a) i(V1)\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        tables = self.distortion_tables(result.stdout)
        self.assertEqual(list(tables), ["Distortion Product f1+f2", "Distortion Product f1-f2",
                                        "Distortion Product 2f1-f2", "Distortion Ratios to f1 (%)"])
        for title, value in (("f1+f2", 2.32161e-6), ("f1-f2", 2.32161e-6), ("2f1-f2", -6.01049e-9)):
            names, rows = tables["Distortion Product " + title]
            self.assertEqual(names, ["f1 (Hz)", "v(in,a)_real", "v(in,a)_imag", "i(V1)_real", "i(V1)_imag"])
            self.assertAlmostEqual(rows[0][1] / value, 1.0, places=4)
            self.assertAlmostEqual(rows[0][3] / (-value / 100), 1.0, places=4)
        names, rows = tables["Distortion Ratios to f1 (%)"]
        self.assertEqual(names[1:4], ["IM2 f1+f2 v(in,a)", "IM2 f1-f2 v(in,a)", "IM3 2f1-f2 v(in,a)"])
        fundamental = 1e-3 - 4.81076e-4
        self.assertAlmostEqual(rows[0][3] / (100 * 6.01049e-9 / fundamental), 1.0, places=4)
        self.assertIn("f2 = 9.0", (self.directory / "circuit_disto.csv").read_text())

    def test_distortion_in_a_control_block_and_in_sweeps(self):
        # Each disto command prints the signals of the print commands after it
        result, _ = self.run_deck(self.DISTORTION + ".control\ndisto lin 1 1k 1k\nprint v(a)\nalter r1=200\n"
                                  "disto lin 1 1k 1k\nprint vm(a)\n.endc\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        second = re.findall(r"=== Distortion Product 2f1 ===\n(.*)\n(.*)\n", result.stdout)
        self.assertEqual([names for names, _ in second], ["f1 (Hz)\tv(a)_real\tv(a)_imag", "f1 (Hz)\tvm(a)"])
        halves = [float(row.split("\t")[1]) for _, row in second]
        self.assertAlmostEqual(halves[0] / -1.16081e-6, 1.0, places=4)
        # The step to 200 ohm by .STEP gives the same
        result, _ = self.run_deck(self.DISTORTION + ".disto lin 1 1k 1k\n.print disto vm(a)\n"
                                  ".step param r list 100 200\n.temp 27 85\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        second = re.findall(r"=== Distortion Product 2f1 ===\n.*\n\S+\t(\S+)\n", result.stdout)
        self.assertEqual(len(second), 4)
        self.assertEqual(float(second[2]), halves[1])
        self.assertEqual(sorted(path.name for path in self.directory.glob("*_disto_*.csv")),
                         ["circuit_disto_r_100_27C.csv", "circuit_disto_r_100_85C.csv",
                          "circuit_disto_r_200_27C.csv", "circuit_disto_r_200_85C.csv"])

    def test_distortion_errors(self):
        # The line of SPICE2 is an error of the input and names the form that is read
        result, _ = self.run_deck(self.DISTORTION + ".DISTO 1k 0\n.op\n.end\n")
        self.assertEqual(result.returncode, 2, result.stdout + result.stderr)
        self.assertIn(".DISTO <DEC|OCT|LIN> <points> <fstart> <fstop> [<f2overf1>]", result.stderr)
        # A missing tone is a failed analysis
        for line, inputs, message in ((".disto lin 1 1k 1k", "AC 1", "no source has DISTOF1"),
                                      (".disto lin 1 1k 1k 0.9", "DISTOF1", "no source has DISTOF2")):
            result, _ = self.run_deck(f"t\nV1 in 0 1 {inputs}\nR1 in 0 1k\n{line}\n.end\n")
            self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
            self.assertIn(message, result.stderr)
        # A corner of an equation has no series
        result, _ = self.run_deck("t\nV1 in 0 0 DISTOF1\nB1 x 0 V=abs(V(in))\nR1 x 0 1k\n.disto lin 1 1k 1k\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("B1: the operating point lies on a corner of its equations", result.stderr)

    def test_transient_prints_the_signals_of_print_tran(self):
        # One row per time point of the fixed step (0, 1, 2 and 3 ns), with
        # the time and the two signals, in the order of the .PRINT line
        result, plots = self.run_deck(
            "t\nV1 in 0 1\nR1 in out 1k\nC1 out 0 1p\n.tran 1n 3n UIC\n"
            ".print tran v(out) i(v1)\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        lines = result.stdout.splitlines()
        header = lines.index("Time (s)\tv(out)\ti(v1)")
        rows = [line.split("\t") for line in lines[header + 1:] if line]
        self.assertEqual(len(rows), 4)
        self.assertTrue(all(len(row) == 3 for row in rows))

    def test_transient_without_print_prints_no_table(self):
        result, plots = self.run_deck(CIRCUIT + ".tran 10u 1m\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertNotIn("Transient Analysis Results", result.stdout)
        self.assertEqual(plots, ["Transient Analysis"])

    def test_tmax_limits_the_step(self):
        # TSTEP 10 us, TMAX 2 us over 1 ms: steps of 2 us, 501 points
        deck = self.directory / "circuit.cir"
        deck.write_text("t\nV1 in 0 1\nR1 in out 1k\nC1 out 0 1n\n.tran 10u 1m 0 2u\n.end\n")
        raw = self.directory / "out.raw"
        result = subprocess.run([str(BINARY), str(deck), "--raw-out", str(raw)],
                                cwd=self.directory, capture_output=True, text=True, timeout=60)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        points = [line for line in raw.read_text().splitlines() if line.startswith("No. Points:")]
        self.assertEqual(points, ["No. Points: 501"])

    def test_dc_sweep_summary_names_the_files_that_hold_it(self):
        # The sweep summary names the raw files.
        deck = self.directory / "circuit.cir"
        deck.write_text("t\nV1 in 0 1\nR1 in out 1k\nR2 out 0 1k\n.dc V1 0 1 0.5\n.end\n")
        result = subprocess.run([str(BINARY), str(deck), "-o", "sweep"],
                                cwd=self.directory, capture_output=True, text=True, timeout=60)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("--raw-out", result.stdout)
        self.assertNotIn("SSF", result.stdout)
        self.assertEqual(list(self.directory.glob("sweep*")), [])

    def test_options_alone_is_no_analysis_line(self):
        result, plots = self.run_deck("t\nV1 in 0 1\nR1 in 0 1k\n.options reltol=1e-4\n.end\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(plots, ["DC Operating Point"])

    def test_operating_values_of_transistors_and_diodes(self):
        # One table for each kind of device, after the voltages and currents
        result, _ = self.run_deck("""t
V1 a 0 1
R1 a 0 1k
M1 a a 0 0 n1 W=10u L=1u
Q1 a b 0 qn
D1 b 0 dd
Rb a b 100k
M2 a a 0 0 n1 W=20u L=1u
.model n1 nmos(level=1 vto=0.5 kp=100u)
.model qn npn(is=1f)
.model dd d(is=1f)
.op
.end
""")
        self.assertEqual(result.returncode, 0, result.stderr)
        text = result.stdout.split("=== Device Operating Points ===\n")[1]
        tables = [[line.split("\t") for line in table.splitlines()] for table in text.rstrip("\n").split("\n\n")]
        self.assertEqual([[row[0] for row in table] for table in tables], [["Device", "M1", "M2"], ["Device", "Q1"], ["Device", "D1"]])
        self.assertEqual(tables[0][0][1:9], ["id", "vgs", "vds", "vbs", "vth", "vdsat", "gm", "gds"])
        self.assertEqual(tables[0][1][1:8], ["0.000125", "1", "1", "0", "0.5", "0.5", "0.0005"])
        self.assertEqual(tables[0][2][1], "0.00025")
        # Nothing where the netlist has neither
        result, _ = self.run_deck("t\nV1 a 0 1\nR1 a 0 1k\n.op\n.end\n")
        self.assertNotIn("Device Operating Points", result.stdout)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", required=True)
    args, rest = parser.parse_known_args()
    BINARY = Path(args.binary).resolve()
    unittest.main(argv=[sys.argv[0], *rest])
