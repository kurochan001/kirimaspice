#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""The command inspect (docs/INSPECT.md). Every place that it gives is looked up
in the files here, without the program: the word that stands there must be the
one that the output names. The digests are compared with those of Python."""

import argparse
import hashlib
import json
import subprocess
import sys
import tempfile
import unittest
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

BINARY = ""
ROOT = Path(__file__).resolve().parents[2]
BETWEEN = b" \t\r\n(),[]"

INVERTER = ("inverter\nVDD vdd 0 1.8\nVIN in 0 PULSE(0 1.8 1n)\nMP out in vdd vdd PCH W=5u L=1u\n"
            "MN out in 0 0 NCH W=2u L=1u\n.model NCH NMOS(LEVEL=1)\n.model PCH PMOS(LEVEL=1)\n.tran 1n 10n\n.end\n")


def run(path, *options, code=0, cwd=None, text=b""):
    result = subprocess.run([BINARY, "inspect", "--format=json", *options, str(path)], capture_output=True, timeout=60,
                            check=False, cwd=cwd, input=text)
    if result.returncode != code:
        raise AssertionError(f"{path}: exit code {result.returncode}: {result.stderr!r}")
    return json.loads(result.stdout), result.stderr.decode()


def named_places(element):
    """What the element names and where, in the order of the line"""
    yield element["name"], element["location"]
    for terminal in element["terminals"]:
        yield terminal["net"], terminal["location"]
    for other in element.get("elements", []):
        yield other["name"], other["location"]
    if "model" in element:
        yield element["model"]["name"], element["model"]["location"]


def wrong_places(document, folder=Path(".")):
    """The places of a document at which another word stands"""
    texts = [(folder / f["path"]).read_bytes().split(b"\n") for f in document["files"]]
    wrong, count = [], 0
    for circuit in document["circuits"]:
        for element in circuit["elements"]:
            for name, place in named_places(element):
                count += 1
                if place is None:
                    wrong.append((element["name"], name, None))
                    continue
                line, start = texts[place["file"]][place["line"] - 1], place["column"] - 1
                end = start
                # Brackets stand around the nodes of an A element, and are part of other names
                between = BETWEEN + b";" if element["name"][0] in "aA" else (BETWEEN + b";").translate(None, b"[]")
                while end < len(line) and line[end] not in between:
                    end += 1
                word = line[start:end].decode("utf-8", "replace")
                same = word == name or word.lower() == name or (name == "0" and word.lower() in ("gnd", "gnd!"))
                begins = start == 0 or line[start - 1] in BETWEEN + b"+"
                if not (same and begins):
                    wrong.append((element["name"], name, place, line))
            value = element.get("value")
            if value and value["location"]["line"] == value["end"]["line"]:
                line = texts[value["location"]["file"]][value["location"]["line"] - 1]
                text = line[value["location"]["column"] - 1:value["end"]["column"] - 1]
                if text.decode("utf-8", "replace") != value["text"]:
                    wrong.append((element["name"], value["text"], text))
    return wrong, count


def repository_netlists():
    return sorted(p for pattern in ("*.sp", "*.cir") for folder in ("examples", "tests", "validation")
                  for p in (ROOT / folder).rglob(pattern) if ".template" not in p.name)


def wrong_ends(document):
    """The statements that go on behind the place that the document gives as their end"""
    texts = [Path(f["path"]).read_bytes().split(b"\n") for f in document["files"]]
    wrong, count = [], 0
    for circuit in document["circuits"]:
        header = [{"name": circuit["name"], "location": circuit["location"], "end": circuit["end"]}] if circuit["name"] else []
        for item in header + circuit["models"] + circuit["elements"]:
            count += 1
            start, end = item["location"], item["end"]
            lines = texts[end["file"]]
            last, following = start["line"], start["line"] + 1
            while following <= len(lines):
                text = lines[following - 1].strip()
                if text.startswith(b"+"):
                    last = following
                elif text and not text.startswith(b"*"):
                    break
                following += 1
            behind = lines[end["line"] - 1][end["column"] - 1:].strip()
            before = lines[end["line"] - 1][:end["column"] - 1]
            if (start["file"], last) != (end["file"], end["line"]) or before != before.rstrip() or \
                    (behind and not behind.startswith((b";", b"$", b"//"))):
                wrong.append((item, last, behind))
    return wrong, count


class Inspect(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)

    def write(self, name, text):
        path = self.folder / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(text.encode() if isinstance(text, str) else text)
        return path

    def inspect(self, text, *options, code=0):
        document, self.messages = run(self.write("deck.cir", text), *options, code=code)
        if code == 0:
            self.assertEqual(wrong_places(document)[0], [])
        return document

    def elements(self, document, circuit=0):
        return {e["name"]: e for e in document["circuits"][circuit]["elements"]}

    def test_the_format(self):
        document = self.inspect(INVERTER)
        path = self.folder / "deck.cir"
        self.assertEqual(self.messages, "")
        self.assertEqual(document["schema"], "kirimaspice.inspect/1")
        self.assertEqual(document["tool"]["name"], "kirimaspice")
        self.assertEqual(document["files"], [{"path": str(path), "sha256": hashlib.sha256(INVERTER.encode()).hexdigest()}])
        place = lambda column: {"file": 0, "line": 4, "column": column}
        self.assertEqual(self.elements(document)["MP"], {
            "name": "MP", "kind": "pmos", "location": place(1), "end": place(32),
            "terminals": [{"name": n, "net": net, "location": place(c)}
                          for n, net, c in (("d", "out", 4), ("g", "in", 8), ("s", "vdd", 11), ("b", "vdd", 15))],
            "model": {"name": "PCH", "location": place(19)},
            "value": {"text": "W=5u L=1u", "location": place(23), "end": place(32)}})
        self.assertEqual(document["supplies"], [{"net": "vdd", "source": "VDD", "volts": 1.8}])
        self.assertEqual(document["analyses"], [{"kind": "tran", "text": ".tran 1n 10n",
                                                 "location": {"file": 0, "line": 8, "column": 1}}])
        self.assertEqual([document[k] for k in ("instances", "globals", "unused")], [[], [], []])

    def test_the_netlists_of_the_repository(self):
        # Every netlist that the program can read, with each name in its place
        netlists = repository_netlists()
        self.assertGreater(len(netlists), 60)
        with ThreadPoolExecutor(4) as pool:
            documents = list(pool.map(run, netlists))
        places = 0
        for netlist, (document, _) in zip(netlists, documents):
            wrong, count = wrong_places(document)
            self.assertEqual(wrong, [], netlist)
            places += count
            for file in document["files"]:
                self.assertEqual(file["sha256"], hashlib.sha256(Path(file["path"]).read_bytes()).hexdigest())
        self.assertGreater(places, 10000)

    def test_the_ends_and_the_text_of_an_editor(self):
        # Of the same netlists: nothing of a statement stands behind its end, and
        # the text on standard input gives the document that the file gives
        def both(path):
            document, messages = run(path)
            return document, messages, run(path, "--stdin", text=path.read_bytes())
        with ThreadPoolExecutor(4) as pool:
            results = list(pool.map(both, repository_netlists()))
        ends = 0
        for document, messages, given in results:
            wrong, count = wrong_ends(document)
            self.assertEqual(wrong, [], document["files"][0]["path"])
            ends += count
            self.assertEqual(given, (document, messages))
        self.assertGreater(ends, 3000)

    def test_a_text_that_is_not_saved(self):
        self.write("parts/r.inc", "R2 b 0 1k\n")
        self.write("deck.cir", "saved\nR1 a 0 1k\n.op\n")
        text = b"edited\nV1 b 0 1\n.include parts/r.inc\n.op\n"
        for path in (self.folder / "deck.cir", self.folder / "new.cir"):  # the second has never been saved
            document, _ = run(path, "--stdin", text=text)
            self.assertEqual(document["files"][0], {"path": str(path), "sha256": hashlib.sha256(text).hexdigest()})
            self.assertEqual([e["name"] for e in document["circuits"][0]["elements"]], ["V1", "R2"])
        self.assertFalse((self.folder / "new.cir").exists())
        # A name without a folder leads to files beside the working directory
        document, _ = run("new.cir", "--stdin", text=text, cwd=self.folder)
        self.assertEqual(Path(document["files"][1]["path"]).name, "r.inc")
        document, messages = run("new.cir", "--stdin", code=2, text=b"edited\nV1 b 0 1\nR1 b\n")
        self.assertEqual(document["error"]["location"], {"file": 0, "line": 3})
        self.assertIn("R1", messages)
        self.assertIn("Empty netlist", run("new.cir", "--stdin", code=2)[0]["error"]["message"])

    def test_the_model_cards(self):
        self.write("cards.inc", ".model sw1 SW(VT=1)\n")
        document = self.inspect("cards\n.include cards.inc\n.model Dx D\n+ IS=1e-14 ; the end\n.model dX D IS=2e-14\n"
                                ".model low AKO:Dx D(RS=1)\n.model rm R(RSH=1)\n.model lt LTRA(R=1 L=1n C=1p LEN=1)\n"
                                ".model p2 VDMOS(PCHAN VTO=-3)\n.if (0)\n.model never D\n.endif\n"
                                "V1 a 0 1\n.subckt s a w=1\n.model own NPN(IS={w*1e-15})\n.model Dx PNP\nQ1 a a 0 own\n.ends\n"
                                ".subckt empty a\n+ b\n.ends\nX1 a s\n.op\n")
        top, body, empty = document["circuits"]
        self.assertEqual([(m["name"], m["kind"]) for m in top["models"]],
                         [("sw1", "voltage_switch"), ("Dx", "diode"), ("low", "diode"), ("rm", "resistor"),
                          ("lt", "lossy_line"), ("p2", "power_pmos")])
        self.assertEqual([(m["name"], m["kind"]) for m in body["models"]], [("own", "npn"), ("Dx", "pnp")])
        self.assertEqual(empty["models"], [])
        self.assertEqual(top["models"][0]["location"], {"file": 1, "line": 1, "column": 8})
        self.assertEqual((top["models"][1]["location"], top["models"][1]["end"]),
                         ({"file": 0, "line": 3, "column": 8}, {"file": 0, "line": 4, "column": 11}))
        self.assertEqual(empty["end"], {"file": 0, "line": 20, "column": 4})

    def test_the_cards_for_the_sizes_of_a_mosfet(self):
        # An element names nch, and not nch.1; a number behind a dot alone makes no such card
        sizes = "LMIN={}u LMAX={}u WMIN=1u WMAX=10u"
        document = self.inspect(f"sizes\nM1 d d 0 0 nch L=0.2u W=2u\nV1 d 0 1\n.model nch.1 NMOS(LEVEL=8 {sizes.format(0.1, 1)})\n"
                                f".model NCH.2 NMOS LEVEL=8 {sizes.format(1, 10)}\n.model irf.5 NMOS(LEVEL=1 VTO=1)\n.op\n")
        models = document["circuits"][0]["models"]
        self.assertEqual([(m["name"], m["kind"], m["location"]["line"]) for m in models], [("nch", "nmos", 4), ("irf.5", "nmos", 6)])
        self.assertEqual(self.elements(document)["M1"]["model"]["name"], "nch")

    def test_lines_from_other_files(self):
        self.write("sub/parts.inc", "* no title\n.subckt div in\tout  PARAMS: r=1k\nR1 in out {r}   ; in out\nR2 out\n"
                   "* a comment in the middle of the line\n\n+   0 {r*2}\n.include \"deep/more.inc\"\n.ends div\n")
        more = self.write("sub/deep/more.inc", "C9 out 0 1n\nXin out  leaf\n.model local PMOS(LEVEL=1 VTO=-0.5)\n"
                          "M1 out out 0 0 local W=1u L=1u\n")
        library = self.write("models.lib", ".lib other\nRwrong a b 1\n.endl\n.lib tt\n.subckt leaf a\nRl a gnd 10k\n.ends\n"
                             ".subckt never a\nRn a 0 1\n.ends\nRlib n1 0 5k\n.endl\n")
        self.write("wave.txt", "0 0\n1u 1\n")
        document = self.inspect("title\r\n.param on=1\r\n.include sub/parts.inc\r\nV1\tin  0\tDC 1 AC 1\r\n"
                                ".lib 'models.lib' tt\r\nXa in n1 div\r\nXb N1 出力 div r='2*2k'\r\nRj 出力 0 1k // tail\r\n"
                                ".if (on == 1)\r\nRt n1\r\n+ 0 2k\r\n.else\r\nRe n1 0 1\r\n.endif\r\n"
                                "V2 w 0 PWL FILE=wave.txt\r\nRw w 0 1\r\n.op\r\n.end\r\n")
        self.assertEqual([Path(f["path"]).name for f in document["files"]],
                         ["deck.cir", "wave.txt", "parts.inc", "more.inc", "models.lib"])
        self.assertEqual(document["files"][1]["path"], str((self.folder / "wave.txt").resolve()))
        self.assertEqual(document["files"][3]["path"], str(more.resolve()))
        self.assertEqual(document["files"][4]["path"], str(library.resolve()))
        self.assertEqual([c["name"] for c in document["circuits"]], ["", "div", "leaf"])
        self.assertEqual(document["circuits"][1]["location"], {"file": 2, "line": 2})
        self.assertEqual(document["unused"], ["never"])
        top = self.elements(document)
        self.assertEqual(sorted(top), sorted(["V1", "Rlib", "Xa", "Xb", "Rj", "Rt", "V2", "Rw"]))
        self.assertEqual(top["Rlib"]["location"], {"file": 4, "line": 11, "column": 1})
        self.assertEqual(top["Rt"]["terminals"][1]["location"], {"file": 0, "line": 11, "column": 3})
        # The columns count bytes, and a CRLF belongs to no word
        self.assertEqual(top["Rj"]["terminals"][0], {"name": "+", "net": "出力", "location": {"file": 0, "line": 8, "column": 4}})
        self.assertEqual(top["Rj"]["value"]["location"]["column"], 13)
        self.assertEqual(top["Rj"]["value"]["text"], "1k")
        self.assertEqual(top["V2"]["value"]["text"], "PWL FILE=wave.txt")
        body = self.elements(document, 1)
        self.assertEqual(body["R2"]["terminals"][1], {"name": "-", "net": "0", "location": {"file": 2, "line": 7, "column": 5}})
        self.assertEqual(body["M1"]["location"], {"file": 3, "line": 4, "column": 1})
        self.assertEqual(body["M1"]["kind"], "pmos")
        self.assertEqual(body["Xin"]["circuit"], 2)
        self.assertEqual(self.elements(document, 2)["Rl"]["terminals"][1]["net"], "0")

    def test_every_element(self):
        document = self.inspect("""elements
.model dm d
.model qn npn
.model qp pnp
.model jn njf
.model zp pmf
.model sw sw(vt=0.5)
.model cs csw(it=1m)
.model vn vdmos(kp=1)
.model vp vdmos(pchan vto=-2 kp=1)
.model rm r(rsh=1)
.model lt ltra(r=1 l=1u c=1n len=1)
V1 a 0 1
R1 a b 1k
R2 a b 1k rm
R3 a b rm L=10u
+ W=1u
C1 b 0 1n
L1 a l1 1u
L2 b l2 1u
K1 L1 L2 0.5
Rl1 l1 0 1
Rl2 l2 0 1
D1 a b dm 2
Q1 a b 0 qn
Q2 a b 0 0 qp
J1 a b 0 jn
Z1 a b 0 zp
M1 a b 0 NMOS W=1u L=1u
M2 a b 0 vn
M3 a b c c vp
S1 a b c 0 sw
S2 a b c
W1 a b V1 cs
Y1 a b c
Rc c 0 1
E1 e1 0 a b 2
E2 (e2,0) POLY(2) (a,0) 2 0 0 1 1
E3 e3 0 VALUE={V(a)*2}
V2 2 0 1
F1 f1 0 V1 3
F2 f2 0 POLY(2) V1 V2 0 1 1
Rf1 f1 0 1
Rf2 f2 0 1
G1 g1 0 a 0 1m
Rg g1 0 1
H1 h1 0 V1 3
I1 a 0 1m
B1 b1 0 V=V(a)+1
B2 b2 0 I=V(a)*1m
Rb b2 0 1
T1 a 0 t2 0 Z0=50 TD=1n
O1 a 0 o2 0 lt
Ro o2 0 1
Rt t2 0 1
.op
""")
        found = self.elements(document)
        kinds = {name: found[name]["kind"] for name in found}
        for kind, names in {
                "resistor": "R1 R2 R3", "capacitor": "C1", "inductor": "L1 L2", "coupling": "K1", "diode": "D1", "npn": "Q1",
                "pnp": "Q2", "njf": "J1", "pmf": "Z1", "nmos": "M1", "power_nmos": "M2", "power_pmos": "M3",
                "voltage_switch": "S1", "scr": "S2", "current_switch": "W1", "triac": "Y1", "vcvs": "E1 E2",
                "behavioral_voltage": "E3 B1", "behavioral_current": "B2", "cccs": "F1 F2", "vccs": "G1", "ccvs": "H1",
                "voltage_source": "V1 V2", "current_source": "I1", "transmission_line": "T1", "lossy_line": "O1"}.items():
            for name in names.split():
                self.assertEqual(kinds[name], kind, name)
        terminals = lambda name: " ".join(f"{t['name']}={t['net']}" for t in found[name]["terminals"])
        for name, expected in {
                "R1": "+=a -=b", "D1": "a=a k=b", "Q1": "c=a b=b e=0", "Q2": "c=a b=b e=0 s=0", "J1": "d=a g=b s=0",
                "M1": "d=a g=b s=0", "M3": "d=a g=b s=c b=c", "S1": "+=a -=b c+=c c-=0", "S2": "a=a k=b g=c",
                "Y1": "mt2=a mt1=b g=c", "E1": "+=e1 -=0 c+=a c-=b", "E2": "+=e2 -=0 c+1=a c-1=0 c+2=2 c-2=0",
                "K1": "", "T1": "1+=a 1-=0 2+=t2 2-=0", "O1": "1+=a 1-=0 2+=o2 2-=0"}.items():
            self.assertEqual(terminals(name), expected, name)
        self.assertEqual([[e["name"] for e in found[n]["elements"]] for n in ("K1", "W1", "F1", "F2")],
                         [["L1", "L2"], ["V1"], ["V1"], ["V1", "V2"]])
        # Of an R line the model stands before or behind the value
        for name, model, value in (("R1", None, "1k"), ("R2", "rm", "1k rm"), ("R3", "rm", "L=10u W=1u"), ("D1", "dm", "2"),
                                   ("O1", "lt", None), ("W1", "cs", None), ("E2", None, "0 1 1"), ("K1", None, "0.5"),
                                   ("E3", None, "VALUE={V(a)*2}"), ("M1", "NMOS", "W=1u L=1u"), ("F2", None, "0 1 1")):
            self.assertEqual(found[name].get("model", {}).get("name"), model, name)
            self.assertEqual(found[name].get("value", {}).get("text"), value, name)
        self.assertEqual(found["R3"]["value"]["end"], {"file": 0, "line": 17, "column": 7})

    def test_bridges(self):
        document = self.inspect("bridges\nA1 [d0 d1] [a0 a1] dac\nA2 [a0] [q] adc\n.model dac dac_bridge(out_low=0 out_high=1)\n"
                                ".model adc adc_bridge(in_low=0.4 in_high=0.6)\nR0 a0 0 1k\nR1 a1 0 1k\n")
        found = self.elements(document)
        self.assertEqual([(t["name"], t["net"]) for t in found["A1"]["terminals"]],
                         [("in1", "d0"), ("in2", "d1"), ("out1", "a0"), ("out2", "a1")])
        self.assertEqual((found["A1"]["kind"], found["A2"]["kind"]), ("dac_bridge", "adc_bridge"))
        self.assertNotIn("value", found["A1"])

    def test_a_model_of_the_body(self):
        # The card of the body goes before that of the netlist, also one whose values are each instance's
        document = self.inspect("cards\n.model m nmos\n.subckt a d g vt=1\n.model m pmos(vto={-vt})\nM1 d g 0 0 m\n.ends\n"
                                ".subckt b d g\n.model m pmos(level=3)\nM1 d g 0 0 m\n.ends\nX1 1 2 a\nX2 1 2 b\nM1 1 2 0 0 m\n"
                                "V1 1 0 1\nV2 2 0 1\n.op\n")
        self.assertEqual([self.elements(document, k)["M1"]["kind"] for k in (0, 1, 2)], ["nmos", "pmos", "pmos"])

    def test_instances(self):
        document = self.inspect("names\n.global VCC\nVs vcc 0 3\nX1 IN Mid Buf r=2k\nX2 mid out buf\nVin in 0 dc 1 ac 1\nRo out gnd 1k\n"
                                ".subckt Buf A Y r=1k\nX1 a N1 half r={r*2}\nX2 n1 Y half\nRg n1 VCC {r}\nVb vb 0 0.5\nRb vb n1 1k\n.ends\n"
                                ".subckt half p q r=5\nR1 p q {r}\n.ends\n.subckt spare a\nM1 a b\nX1 a none\n.ends\n.op\n")
        self.assertEqual([(i["path"], i["circuit"], i["nets"], i["parameters"]) for i in document["instances"]], [
            ("x1", 1, ["in", "mid"], {"R": 2000.0}), ("x2", 1, ["mid", "out"], {}),
            ("x1.x1", 2, ["in", "x1.n1"], {"R": 4000.0}), ("x1.x2", 2, ["x1.n1", "mid"], {}),
            ("x2.x1", 2, ["mid", "x2.n1"], {"R": 2000.0}), ("x2.x2", 2, ["x2.n1", "out"], {})])
        self.assertEqual([c["ports"] for c in document["circuits"]], [[], ["a", "y"], ["p", "q"], ["a"]])
        self.assertEqual([(t["name"], t["net"]) for t in self.elements(document)["X1"]["terminals"]], [("a", "in"), ("y", "mid")])
        self.assertEqual(document["globals"], ["vcc"])
        # A supply inside an instance has the name of the net there; Vin has an AC value
        self.assertEqual(document["supplies"], [{"net": "vcc", "source": "Vs", "volts": 3.0},
                                                {"net": "x1.vb", "source": "X1.Vb", "volts": 0.5},
                                                {"net": "x2.vb", "source": "X2.Vb", "volts": 0.5}])
        # What no instance reads need not be right
        spare = self.elements(document, 3)
        self.assertEqual((spare["M1"]["kind"], spare["M1"]["terminals"]), ("unknown", []))
        self.assertEqual(spare["X1"]["terminals"][0]["name"], "1")
        self.assertNotIn("circuit", spare["X1"])

    def test_the_names_are_those_of_the_results(self):
        deck = ("results\nV1 In 0 1\nX1 IN Out Cell\nR1 OUT 0 1k\n.subckt cell A B\nRa a Mid 1k\nRb MID b 1k\n.ends\n.op\n")
        document = self.inspect(deck)
        cell = document["circuits"][document["instances"][0]["circuit"]]
        nets = {t["net"] for e in document["circuits"][0]["elements"] for t in e["terminals"]}
        nets |= {"x1." + t["net"] for e in cell["elements"] for t in e["terminals"] if t["net"] not in cell["ports"]}
        result = subprocess.run([BINARY, "--log-level", "error", str(self.folder / "deck.cir")], capture_output=True, text=True,
                                timeout=60, check=True)
        printed = {line.split("(")[1].split(")")[0] for line in result.stdout.splitlines() if line.startswith("V(")}
        self.assertEqual(nets, printed)

    def test_periodic_analysis_and_no_analysis(self):
        circuit = ("periodic inspection\n.param cycle=100u\nV1 in 0 PULSE(0 1 0 0 0 50u 100u)\n"
                   "R1 in out 1k\nC1 out 0 1u\n")
        directive = ".PsS {cycle} 1u MAXITER=0"
        entry = {"kind": "pss", "text": directive, "location": {"file": 0, "line": 6, "column": 3}}
        for line, expected in [("  " + directive + "\n", [entry]), ("", [])]:
            text = circuit + line + ".end\n"
            path = self.write("deck.cir", text)
            for args, data in [((path,), b""), ((self.folder / "unsaved.cir", "--stdin"), text.encode())]:
                with self.subTest(line=line, args=args):
                    document, messages = run(*args, text=data, cwd=self.folder)
                    self.assertEqual(document["schema"], "kirimaspice.inspect/1")
                    self.assertEqual(document["analyses"], expected)
                    self.assertEqual(messages, "")
                    self.assertEqual(list(self.folder.iterdir()), [path])

    def test_pss_is_not_a_control_command(self):
        document = self.inspect("control\nR1 x 0 1k\n.control\npss 100u 1u\n.endc\n.end\n")
        self.assertEqual(document["analyses"], [])

    def test_what_changes_is_no_supply(self):
        # Nor is the source with which the program reads I(R4)
        document = self.inspect("supplies\nV1 a 0 1\nV2 0 b 2\nV3 c 0 sin(0 1 1k)\nV4 d 0 3\nV5 e d 1\nV6 f 0 {x}\nV7 g 0 0\n"
                                "R1 a b 1\nR2 c d 1\nR3 e f 1\nR4 0 g 1\nB1 h 0 V=I(R4)\nRh h 0 1\n.param x=4\n.dc V1 0 1 0.5\n.probe i(R1)\n.op\n"
                                ".control\ndc V4 0 3 1\nif 1\n  tran 1u 1m\nend\nwrite never.raw\n.endc\n")
        self.assertEqual([(s["net"], s["volts"]) for s in document["supplies"]], [("b", -2.0), ("f", 4.0), ("g", 0.0)])
        self.assertEqual([(a["kind"], a["text"], a["location"]["line"]) for a in document["analyses"]],
                         [("dc", ".dc V1 0 1 0.5", 16), ("op", ".op", 18), ("dc", "dc V4 0 3 1", 20), ("tran", "tran 1u 1m", 22)])
        self.assertFalse((self.folder / "never.raw").exists())

    def test_a_parameter_is_no_source(self):
        # A sweep of the parameter V1 leaves the source V1 as it is, and any blank separates words
        def supplies(lines):
            return [(s["source"], s["volts"]) for s in self.inspect("supplies\nV1 a 0 5\nV2 b 0 2\nR1 a b {V1}\n.param V1=1k\n" + lines)["supplies"]]
        both = [("V1", 5.0), ("V2", 2.0)]
        for lines, expected in ((".op\n.step param V1 list 1k 2k\n", both), (".dc param V1 1k 2k 1k\n", both), (".dc V2 0 2 1 param V1 1k 2k 1k\n", both[:1]),
                                (".DC\tV1 0 2 1\n", both[1:]), (".control\ndc\tV1 0 2 1\n.endc\n", both[1:]), (".control\ndc param V1 1k 2k 1k\n.endc\n", both)):
            with self.subTest(lines):
                self.assertEqual(supplies(lines), expected)

    def test_the_output_of_a_bridge_is_no_supply(self):
        document = self.inspect("bridge\nA1 [d] [a] dac\nV1 b 0 1\nR1 a b 1k\n.model dac dac_bridge(out_low=0 out_high=1)\n.op\n")
        self.assertEqual([s["source"] for s in document["supplies"]], ["V1"])

    def test_brackets_in_names(self):
        document = self.inspect("names\nR1 src OUT[7] 1k\nD1 OUT[7] 0 dm[0] 2\nR2 OUT[7] OUT 1k\nE1 e[0] 0 OUT[7] OUT 2\nX1 OUT[7] bus[1] cell[2] r=2k\nA1 [d0 d1] [q a1] dac\n"
                                ".subckt cell[2] a[1] b r=1k\nRa a[1] b {r}\n.ends\n.model dm[0] d(is=1e-14)\n.model dac dac_bridge(out_low=0 out_high=1)\nV1 src 0 5\nR3 bus[1] 0 1k\n"
                                "R4 e[0] 0 1k\nR5 q a1 1k\n.op\n")
        found = self.elements(document)

        def columns(name):
            element = found[name]
            return ([(t["net"], t["location"]["column"]) for t in element["terminals"]], element.get("model", {}).get("location", {}).get("column"),
                    (element["value"]["text"], element["value"]["location"]["column"]) if "value" in element else None)
        self.assertEqual(columns("R1"), ([("src", 4), ("out[7]", 8)], None, ("1k", 15)))
        self.assertEqual(columns("D1"), ([("out[7]", 4), ("0", 11)], 13, ("2", 19)))
        self.assertEqual(columns("R2"), ([("out[7]", 4), ("out", 11)], None, ("1k", 15)))
        self.assertEqual(columns("E1"), ([("e[0]", 4), ("0", 9), ("out[7]", 11), ("out", 18)], None, ("2", 22)))
        self.assertEqual(columns("X1"), ([("out[7]", 4), ("bus[1]", 11)], 18, ("r=2k", 26)))
        self.assertEqual(columns("A1"), ([("d0", 5), ("d1", 8), ("q", 13), ("a1", 15)], 19, None))
        cell = document["circuits"][1]
        self.assertEqual((cell["elements"][0]["terminals"][0]["location"]["column"], cell["elements"][0]["value"]["text"]), (4, "{r}"))
        self.assertEqual([(m["name"], m["location"]["column"]) for m in document["circuits"][0]["models"]], [("dm[0]", 8), ("dac", 8)])

    def test_a_directive_that_none_is(self):
        document = self.inspect("typing\nV1 a 0 1\nR1 a 0 1k\n.models\n.op\n")
        self.assertIn(".models", self.messages)
        self.assertEqual((len(document["files"]), document["circuits"][0]["models"], "error" in document), (1, [], False))

    def test_the_commands_do_not_run(self):
        document = self.inspect("rc\nV1 a 0 pulse(0 1)\nR1 a 0 1k\n.control\nalter R1 = 5k\necho text > made.txt\nquit 3\n.endc\n")
        self.assertEqual(self.elements(document)["R1"]["value"]["text"], "1k")
        self.assertEqual(sorted(p.name for p in self.folder.iterdir()), ["deck.cir"])

    def test_the_blocks_of_a_body(self):
        """A body shows the lines that an instance without values takes; where a
        condition has no value without one, those of every branch."""
        self.write("blocks.cir", "blocks\n.subckt s p k=1\n.if (k==1)\nR1 p 0 1k\n.else\nR2 p 0 2k\n.endif\n.ends\n"
                                 ".subckt u p k=1\n.if (k==j)\nR3 p 0 1k\n.else\nR4 p 0 2k\n.endif\n.ends\n"
                                 "V1 a 0 1\nX1 a s k=2\n.op\n.end\n")
        document, _ = run(self.folder / "blocks.cir")
        self.assertEqual({c["name"].lower(): [e["name"] for e in c["elements"]] for c in document["circuits"] if c["name"]},
                         {"s": ["R1"], "u": ["R3", "R4"]})

    def test_a_resistor_by_an_expression_with_a_model(self):
        document = self.inspect("t\nV1 a 0 1\nR1 a 0 rm l=1u r='1k*(1+v(a))' tc1=0\nR2 a 0 r={1k*(1+v(a))} rm\n"
                                ".model rm r rsh=100\n.op\n.end\n")
        found = self.elements(document)
        for name, value, column in (("R1", "l=1u r='1k*(1+v(a))' tc1=0", 8), ("R2", "r={1k*(1+v(a))} rm", 24)):
            self.assertEqual(found[name]["model"]["name"], "rm")
            self.assertEqual(found[name]["model"]["location"]["column"], column)
            self.assertEqual(found[name]["value"]["text"], value)

    def test_a_card_of_an_unknown_type_in_a_body(self):
        document = self.inspect("t\nV1 a 0 1\nR1 a 0 1k\n.subckt s p\n.model mx some_cmc\n.model rx r rsh=1\nR1 p 0 rx l=1 w=1\n.ends\n.op\n.end\n")
        self.assertEqual([m["name"] for m in document["circuits"][1]["models"]], ["rx"])

    def test_a_definition_inside_a_subcircuit(self):
        """It is named with the outer one, and its elements may name the models of that one"""
        self.write("inside.cir", "inside\n.subckt s p k=1\n.model dx d is=1e-9\n.model mx NMOS(LEVEL=1 VTO={k})\n"
                                 ".subckt T p\nD1 p 0 dx\nM1 p p 0 0 mx\n.ends\nX2 p t\n.ends\nV1 a 0 1\nX1 a s\n.op\n.end\n")
        document, _ = run(self.folder / "inside.cir")
        self.assertEqual(wrong_places(document, self.folder)[0], [])
        outer, inner = document["circuits"][1:]
        self.assertEqual((outer["name"], inner["name"], inner["location"]["line"]), ("s", "s.T", 5))
        self.assertEqual([(e["kind"], e["model"]["name"]) for e in inner["elements"]], [("diode", "dx"), ("nmos", "mx")])
        self.assertEqual([(e["name"], e["model"]["name"], e["circuit"], e["terminals"][0]["name"]) for e in outer["elements"]],
                         [("X2", "t", 2, "p")])

    def test_errors_name_the_file_and_the_line(self):
        self.write("ok.inc", "R5 a 0 1k\nR6 a 0 1k\n")
        self.write("bad.inc", "* text\nR9 a 0\n")
        self.write("lost.inc", "\n\n.include nowhere.inc\n")
        self.write("wave.inc", "\nV1 a 0 PWL FILE=nowhere.txt\n")
        for lines, file, line, part in (
                ("R1 a 0\n", "deck.cir", 3, "R1"),
                (".include bad.inc\n", "bad.inc", 2, "R9"),
                (".include lost.inc\n", "lost.inc", 3, "nowhere.inc"),
                (".include wave.inc\n", "wave.inc", 2, "nowhere.txt"),
                (".lib 'bad.inc' tt\n", "deck.cir", 3, "tt"),
                ("X1 a b s\n.subckt s x\nR1 x 0 1\n.ends\n", "deck.cir", 3, "pins"),
                ("X1 a s\n.subckt s x\nR1 x 0 1\nQ1 x x 0 nomodel\n.ends\n", "deck.cir", 6, "nomodel"),
                (".subckt s x\nR1 x 0 1\n", "deck.cir", 3, ".ENDS")):
            document = self.inspect("title\n.include ok.inc\n" + lines, code=2)
            place = document["error"]["location"]
            self.assertEqual((Path(document["files"][place["file"]]["path"]).name, place["line"]), (file, line), lines)
            self.assertIn(part.lower(), document["error"]["message"].lower())
            self.assertIn(document["error"]["message"], self.messages)
            self.assertNotIn("circuits", document)
        document, _ = run(self.folder / "none.cir", code=2)
        self.assertEqual(document["files"], [])
        self.assertNotIn("location", document["error"])

    def test_names_that_are_no_utf8(self):
        document, _ = run(self.write("deck.cir", b"latin\nR1 n\xe9 0 1k\nR2 n\xe9 0 10\xb5\n"))
        self.assertEqual(document["circuits"][0]["elements"][0]["terminals"][0]["net"], "n\ufffd")
        self.assertEqual([e["value"]["location"]["column"] for e in document["circuits"][0]["elements"]], [9, 9])

    def test_a_micro_sign(self):
        # The program reads the node 1\u00b5 as 1u, and so the results name it; the columns are those of the file
        document, _ = run(self.write("deck.cir", "micro\nV1 1\u00b5 0 1\nR1 1\u00b5 0 10\u00b5 tc=1\u00b5\n"))
        element = document["circuits"][0]["elements"][1]
        self.assertEqual([(t["net"], t["location"]["column"]) for t in element["terminals"]], [("1u", 4), ("0", 8)])
        self.assertEqual((element["value"]["text"], element["value"]["end"]["column"]), ("10\u00b5 tc=1\u00b5", 21))

    def test_the_first_value_of_a_step(self):
        document = self.inspect("step\n.step param r list 2 3\nV1 a 0 {r}\nR1 a 0 1k\n.op\n")
        self.assertEqual(document["supplies"], [{"net": "a", "source": "V1", "volts": 2.0}])

    def test_the_command_line(self):
        self.write("deck.cir", INVERTER)
        self.write("inspect", INVERTER)
        def call(*arguments):
            return subprocess.run([BINARY, *arguments], cwd=self.folder, capture_output=True, text=True, timeout=60, check=False)
        for arguments, part in (((), "--format=json"), (("--format=json",), "no netlist"), (("deck.cir",), "--format=json"),
                                (("--format=text", "deck.cir"), "--format=json"), (("--format",), "requires a value"),
                                (("--format=json", "deck.cir", "x.cir"), "more than one"),
                                (("--format=json", "--raw-out", "x", "deck.cir"), "--raw-out"),
                                (("--format=json", "--stdin"), "no netlist"), (("--format=json", "--stdin=x", "deck.cir"), "--stdin=x"),
                                (("--format=json", "--log-level=loud", "deck.cir"), "--log-level")):
            result = call("inspect", *arguments)
            self.assertEqual((result.returncode, result.stdout), (2, ""), arguments)
            self.assertIn(part, result.stderr)
        result = call("inspect", "--format", "json", "--log-level", "info", "deck.cir")
        self.assertEqual((result.returncode, json.loads(result.stdout)["files"][0]["path"]), (0, "deck.cir"))
        # A netlist of that name is run as before
        self.assertIn("Transient", call("./inspect").stdout + call("./inspect").stderr)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", required=True)
    arguments, rest = parser.parse_known_args()
    BINARY = arguments.binary
    unittest.main(argv=[sys.argv[0], *rest])
