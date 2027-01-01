#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Both raw writers name the signals v(<node>) and i(<source>) in lower case
(include/kirimaspice/output/signal_names.hpp), as ngspice-47 writes them
(v(out), i(v1)), whatever the case of the netlist. A node name has no comma,
as v(a,b) is the voltage between two nodes (NETLIST_CONVENTIONS.md, rule 8)."""
import argparse
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

BINARY = None


def variables(path):
    names, in_vars = [], False
    for raw in path.read_bytes().split(b"\n"):
        line = raw.decode("latin-1")
        if line.startswith("Variables:"):
            in_vars = True
            continue
        if line.startswith(("Values:", "Binary:")):
            break
        if in_vars and line.strip():
            names.append(line.split()[1])
    return names


class RawNames(unittest.TestCase):
    def test_both_writers_write_lower_case_names(self):
        with tempfile.TemporaryDirectory() as tmp:
            directory = Path(tmp)
            (directory / "deck.cir").write_text("t\nV1 In 0 1\nR1 In Out 1k\nR2 Out 0 1k\n.op\n.end\n")
            result = subprocess.run([str(BINARY), "deck.cir", "--raw-out", "a.raw",
                                     "--raw-binary-out", "b.raw"], cwd=directory,
                                    capture_output=True, text=True, timeout=60)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            expected = ["v(in)", "v(out)", "i(v1)"]
            self.assertEqual(variables(directory / "a.raw"), expected)
            self.assertEqual(variables(directory / "b.raw"), expected)

    def test_a_node_name_with_a_comma_is_an_input_error(self):
        # With nodes a and b besides, the AC raw file had v(a) - v(b) = 0.5 V under this name
        issue = ("Nodes a, b and a,b\nV1 in 0 1 AC 1\nR1 in a,b 1k\nR2 a,b 0 4k\n"
                 "R3 in a 1k\nR4 a 0 3k\nR5 in b 3k\nR6 b 0 1k\n{}\n.end\n")
        instance = "t\nV1 in 0 1\n.subckt s p\nR1 p 0 1k\n.ends\nX1 a,b s\n.op\n.end\n"
        body = "t\nV1 in 0 1\n.subckt s p\nR1 p m,1 1k\nR2 m,1 0 1k\n.ends\nX1 in s\n.op\n.end\n"
        # ngspice reads the comma as a space; here the source was left without a load
        separated = "t\nV1 in, 0 1\nR1 in 0 1k\n.op\n.end\n"
        cases = [(issue.format(analysis), "line 3", "'a,b'") for analysis in (".ac lin 1 1 1", ".op", ".tran 1u 10u")]
        cases += [(instance, "line 6", "'a,b'"), (body, "line 4", "'x1.m,1'"), (separated, "line 2", "'in,'")]
        with tempfile.TemporaryDirectory() as tmp:
            for text, line, name in cases:
                with self.subTest(text=text):
                    (Path(tmp) / "deck.cir").write_text(text)
                    result = subprocess.run([str(BINARY), "deck.cir", "--raw-out", "a.raw"], cwd=tmp,
                                            capture_output=True, text=True, timeout=60)
                    self.assertEqual(result.returncode, 2, result.stdout + result.stderr)
                    self.assertIn(line, result.stderr)
                    self.assertIn(f"the node name {name} has a comma", result.stderr)

    def test_other_characters_of_a_node_name_mean_themselves_in_ac(self):
        # `all` of an AC analysis is every v(<node>), read as a signal of the netlist is
        names = ["a(1)", "a(", "a)", "a=b", "a'b", "a@b", "a[1]", "a#branch", "a|b", "a+b", "a-b", "*a", "a/b",
                 "a:b", "a$b", "a%b", "a^b", "a!b", "a<b>", "a~b", "a?b", "a&b", "a.b", "1.5", "1e3", "all",
                 "frequency", "i(v1)", "vm(x)", "\u00e0"]
        lines = [f"R{k}a in {name} 1k\nR{k}b {name} 0 {k + 1}k" for k, name in enumerate(names)]
        with tempfile.TemporaryDirectory() as tmp:
            (Path(tmp) / "deck.cir").write_text("t\nV1 in 0 1 AC 1\n" + "\n".join(lines) + "\n.ac lin 1 1 1\n.end\n",
                                                encoding="utf-8")
            result = subprocess.run([str(BINARY), "deck.cir", "--raw-out", "a.raw"], cwd=tmp,
                                    capture_output=True, text=True, timeout=60)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            text = (Path(tmp) / "a.raw").read_text(encoding="utf-8")
            columns = [line.split("\t")[2] for line in text.split("Variables:\n")[1].split("Values:")[0].splitlines()]
            values = [float(line.split("\t")[1].split(",")[0]) for line in text.split("Values:\n")[1].splitlines() if line]
            found = dict(zip(columns, values, strict=True))
            for k, name in enumerate(names):
                self.assertAlmostEqual(found[f"v({name})"], (k + 1) / (k + 2), places=9, msg=name)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", required=True)
    args, rest = parser.parse_known_args()
    BINARY = Path(args.binary).resolve()
    unittest.main(argv=[sys.argv[0], *rest])
