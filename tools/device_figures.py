#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Draws the figures of docs/DEVICE_MODELS.md.

  tools/device_figures.py                 # write docs/figures/device-*.svg and .ja.svg
  tools/device_figures.py --skip-runs     # only the diagram of the symbols
  tools/device_figures.py --out <dir>     # write somewhere else

  diagram          device-symbols: the terminals in the order of the netlist line
  from runs        device-diode, device-diode-regions, device-diode-recovery, device-diode-straight, device-bjt,
                   device-bjt-quasi-saturation,
                   device-power-mosfet, device-mos-levels, device-mos-capacitance,
                   device-bsim4-effects, device-bsim4-tunnelling, device-mos-temperature,
                   device-mos-noise, device-jfet-mesfet, device-switching

Every curve is a run of the program (--kirimaspice, build/kirimaspice by
default) on a netlist written here, with the model cards below. The numbers
that the document quotes from the same runs are printed on standard output.
Only the Python standard library is needed. The drawing helpers and the
colours are those of tools/solver_figures.py.
"""

import argparse
import math
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from kirimaspice_pyapi import parse_ascii_raw  # noqa: E402
from solver_figures import (ACCENT, AXIS, C_BE, C_GEAR, C_REF, C_TRAP, C_TRB, GRID, MUTED, ROOT, RULE,  # noqa: E402
                            Plot, Svg, arrow, marker, minus)

SUP = str.maketrans("-0123456789", "⁻⁰¹²³⁴⁵⁶⁷⁸⁹")
MONO = "ui-monospace, Menlo, Consolas, monospace"

# ---------------------------------------------------------------------- the model cards of the document

DIODE = "D(IS=1e-14 N=1.05 RS=2 CJO=2p VJ=0.7 M=0.4 BV=12)"
REGIONS = "D(IS=1e-14 ISR=1e-10 NR=2 IKF=1m RS=0.5 VJ=0.7 M=0.4 BV=12 IBV=1m NBV=2{extra})"
BJT = "NPN(IS=1e-15 BF=100 VAF=50 IKF=20m ISE=1e-13 NE=2 RB=50 RC=5 RE=0.5)"
# One oxide (4 nm), one low-field mobility (350 cm2/Vs) and one threshold (0.45 V) in three levels
RECOVERY = "D(IS=1n N=1.5 RS=10m CJO=300p TT=30n VP={vp})"
POWER = "NPN(IS=1e-14 BF=100 VAF=100 IKF=0.5 NKF={nkf} ISE=1e-13 NE=1.6 RC=0.2{extra})"
EPITAXY = " RCO=25 VO=8 GAMMA=1e-8"
VDMOS = "VDMOS(VTO=4 KP=30 RD=20m RS=5m RG=3 RB=10m{extra} CGS=1.5n CGDMAX=1.5n CGDMIN=60p A=0.4 CJO=1n IS=50p)"
DRIFT = " RQ=0.2 VQ=10"
HEATED = ("VDMOS(VTO=3 KP=0.5 RD=0.1 RS=20m TCVTH=-5m TRD1=6m CGS=0.3n CGDMAX=0.3n CGDMIN=10p CJO=0.2n IS=1p "
          "RTHJC=0.5 RTHCA=1 CTHJ=2m)")
MOS1 = "NMOS(LEVEL=1 VTO=0.45 KP=302u LAMBDA=0.08 GAMMA=0.5 PHI=0.85 TOX=4n)"
MOS3 = ("NMOS(LEVEL=3 VTO=0.45 UO=350 TOX=4n NSUB=2e17 GAMMA=0.5 VMAX=1e5 THETA=0.15 ETA=0.003 KAPPA=0.3 "
        "XJ=0.05u NFS=2e11)")
MOS4 = "NMOS(LEVEL=54 VERSION=4.8.3 VTH0=0.45 U0=0.035 TOXE=4n NDEP=2e17 VSAT=1e5 LPE0=0 DVT0=1 ETA0=0.02)"
SHORT4 = "NMOS(LEVEL=54 VERSION=4.8.3 VTH0=0.4 K1=0.35 K2=0 LPE0=0 U0=0.03 TOXE=2n NDEP=1e18 VSAT=1e5{extra})"
THIN4 = "NMOS(LEVEL=54 VERSION=4.8.3 VTH0=0.4 K1=0.35 K2=0 LPE0=0 U0=0.03 TOXE={toxe} NDEP=1e18 VSAT=1e5{extra})"
NJF = "NJF(VTO=-2 BETA=1m LAMBDA=0.02)"
NMF = "NMF(VTO=-2 BETA=1m LAMBDA=0.02 ALPHA=2 B=0.3)"


# ---------------------------------------------------------------------- runs


class Program:
    def __init__(self, binary):
        self.binary = Path(binary).resolve()
        self.done = {}

    def run(self, netlist):
        """The first plot of a netlist's raw file (or nothing) and its standard output; one run for both languages."""
        if netlist not in self.done:
            self.done[netlist] = self._run(netlist)
        return self.done[netlist]

    def _run(self, netlist):
        with tempfile.TemporaryDirectory() as tmp:
            deck, raw = Path(tmp) / "deck.sp", Path(tmp) / "deck.raw"
            deck.write_text(netlist, encoding="utf-8")
            done = subprocess.run([str(self.binary), str(deck), "--raw-out", str(raw)], capture_output=True,
                                  text=True, cwd=tmp)
            unused = [line for line in done.stderr.splitlines() if ": warning:" in line or ": error:" in line]
            if done.returncode != 0 or unused:
                raise RuntimeError(f"exit code {done.returncode}\n" + "\n".join(unused) + "\n" + netlist)
            return (parse_ascii_raw(raw) if raw.exists() else []), done.stdout

    def plots(self, netlist):
        """Every plot of a netlist's raw file, by its Plotname, and the standard output."""
        if ("plots", netlist) not in self.done:
            self.done["plots", netlist] = self._plots(netlist)
        return self.done["plots", netlist]

    def _plots(self, netlist):
        with tempfile.TemporaryDirectory() as tmp:
            deck, raw, part = Path(tmp) / "deck.sp", Path(tmp) / "deck.raw", Path(tmp) / "part.raw"
            deck.write_text(netlist, encoding="utf-8")
            done = subprocess.run([str(self.binary), str(deck), "--raw-out", str(raw)], capture_output=True,
                                  text=True, cwd=tmp)
            if done.returncode != 0:
                raise RuntimeError(f"exit code {done.returncode}\n{done.stderr}\n{netlist}")
            found = {}
            for text in ("Title:" + rest for rest in raw.read_text().split("Title:")[1:]) if raw.exists() else ():
                part.write_text(text)
                found[text.split("Plotname:", 1)[1].splitlines()[0].strip()] = parse_ascii_raw(part)
            return found, done.stdout

    def monte_carlo(self, netlist):
        """The columns of a netlist's Monte Carlo CSV file by their names, and the standard output."""
        if ("monte_carlo", netlist) not in self.done:
            with tempfile.TemporaryDirectory() as tmp:
                deck = Path(tmp) / "deck.sp"
                deck.write_text(netlist, encoding="utf-8")
                done = subprocess.run([str(self.binary), str(deck)], capture_output=True, text=True, cwd=tmp)
                if done.returncode != 0:
                    raise RuntimeError(f"exit code {done.returncode}\n{done.stderr}\n{netlist}")
                names, *rows = (line.split(",") for line in (Path(tmp) / "deck_mc.csv").read_text().splitlines()
                                if not line.startswith("#"))
            columns = {name: [float(row[k]) for row in rows if row[k]] for k, name in enumerate(names)}
            self.done["monte_carlo", netlist] = columns, done.stdout
        return self.done["monte_carlo", netlist]

    @staticmethod
    def numbers(text, heading):
        """The rows of numbers of the first table printed under a heading."""
        rows = []
        for line in text.split(f"=== {heading} ===", 1)[1].splitlines():
            try:
                row = [float(field) for field in line.split()]
            except ValueError:
                row = []
            if row:
                rows.append(row)
            elif rows:
                break
        return rows

    def sweep(self, body, x, y, sign=-1.0):
        """[(x, sign * y)] of a DC sweep or a transient; a supply's current is -1 times what it delivers."""
        rows, _ = self.run(f"device\n{body}\n.end\n")
        return [(row[x.lower()], sign * row[y.lower()]) for row in rows]

    def table(self, body, heading):
        """The rows of numbers of the table printed under a heading."""
        _, text = self.run(f"device\n{body}\n.end\n")
        return self.numbers(text, heading)


def power(k):
    return "1" if k == 0 else "10" + str(k).translate(SUP)


def decades(first, last, step=1):
    return [(10.0 ** k, power(k)) for k in range(first, last + 1, step)]


def at(curve, x):
    return min(curve, key=lambda p: abs(p[0] - x))[1]


def save(svg, out, name, ja):
    svg.save(out / (f"{name}.ja.svg" if ja else f"{name}.svg"))


def label(p, x, y, text, dx=0, dy=0, anchor="start", size=12, fill=None):
    p.s.text(p.X(x) + dx, p.Y(y) + dy, text, size=size, anchor=anchor, fill=fill)


# ---------------------------------------------------------------------- the diagram of the symbols


def pin(s, x, y, number):
    s.add(f'<circle cx="{x}" cy="{y}" r="8.5" fill="#fff" stroke="{C_BE}" stroke-width="1.5"/>')
    s.text(x, y + 4, str(number), size=11.5, anchor="middle", weight="bold", fill=C_BE)


def current(s, x, y1, y2):
    arrow(s, [(x, y1), (x, y2)], color=ACCENT, name="current", width=2)


def symbols(out, ja, _program=None, _facts=None):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    s = Svg(880, 640, t("Symbols, terminals and positive currents", "図記号、端子の順番、電流の正の向き"),
            t("Fifteen elements. The numbered circles are the terminals in the order of the netlist line. The green arrow "
              "is the direction in which the current I(name) counts as positive: from the first node to the second for "
              "R, C, L, I and D, into the plus terminal for V and E, into the collector of Q, into the drain of M, J and "
              "Z, into the anode of S, into MT2 of Y and into the first terminal of T.",
              "15 種類の素子。番号の付いた丸は、ネットリストの行に書く順の端子。緑の矢印は電流 I(名前) を正と数える向き："
              "R、C、L、I、D は 1 番目のノードから 2 番目へ、V と E は + 端子へ流れ込む向き、Q はコレクタへ、M、J、Z は"
              "ドレインへ、S はアノードへ、Y は MT2 へ、T は 1 番目の端子へ流れ込む向き。"))
    marker(s, "current", ACCENT)
    marker(s, "ink", AXIS)
    w = dict(width=2)

    def two(cx, y):
        """The wires of a two-terminal symbol; the body lies between y + 40 and y + 84."""
        s.line(cx, y + 17, cx, y + 40, **w)
        s.line(cx, y + 84, cx, y + 107, **w)
        pin(s, cx, y + 8, 1)
        pin(s, cx, y + 116, 2)
        current(s, cx - 34, y + 38, y + 86)

    def resistor(cx, y):
        two(cx, y)
        s.rect(cx - 8, y + 40, 16, 44, fill="#fff", stroke=AXIS, width=2, rx=2)

    def capacitor(cx, y):
        two(cx, y)
        s.line(cx, y + 40, cx, y + 57, **w)
        s.line(cx, y + 67, cx, y + 84, **w)
        s.line(cx - 16, y + 57, cx + 16, y + 57, width=3)
        s.line(cx - 16, y + 67, cx + 16, y + 67, width=3)

    def inductor(cx, y):
        two(cx, y)
        arcs = "".join(f" a5.5 5.5 0 0 1 0 11" for _ in range(4))
        s.add(f'<path d="M{cx} {y + 40}{arcs}" fill="none" stroke="{AXIS}" stroke-width="2"/>')

    def source(cx, y, kind):
        two(cx, y)
        if kind == "E":
            s.path([(cx, y + 38), (cx + 24, y + 62), (cx, y + 86), (cx - 24, y + 62)], AXIS, fill="#fff", close=True)
        else:
            s.add(f'<circle cx="{cx}" cy="{y + 62}" r="22" fill="#fff" stroke="{AXIS}" stroke-width="2"/>')
        if kind == "I":
            arrow(s, [(cx, y + 48), (cx, y + 73)], name="ink", width=2)
        else:
            s.text(cx, y + 58, "+", size=15, anchor="middle")
            s.text(cx, y + 77, "−", size=15, anchor="middle")
        if kind == "E":
            for k, (sign, dy) in enumerate((("+", 40), ("−", 84))):
                s.line(cx + 42, y + dy, cx + 54, y + dy, **w)
                pin(s, cx + 63, y + dy, 3 + k)
                s.text(cx + 37, y + dy + 4, sign, size=13, anchor="middle")

    def diode(cx, y, gate=False):
        two(cx, y)
        s.path([(cx - 15, y + 46), (cx + 15, y + 46), (cx, y + 74)], AXIS, fill="#fff", close=True)
        s.line(cx, y + 40, cx, y + 46, **w)
        s.line(cx - 15, y + 74, cx + 15, y + 74, width=2.5)
        s.line(cx, y + 74, cx, y + 84, **w)
        if gate:
            s.path([(cx + 5, y + 74), (cx + 18, y + 90), (cx + 38, y + 90)], AXIS)
            pin(s, cx + 47, y + 90, 3)

    def triac(cx, y):
        two(cx, y)
        s.line(cx - 26, y + 46, cx + 26, y + 46, width=2.5)
        s.line(cx - 26, y + 78, cx + 26, y + 78, width=2.5)
        s.path([(cx - 24, y + 46), (cx, y + 46), (cx - 12, y + 78)], AXIS, fill="#fff", close=True)
        s.path([(cx, y + 78), (cx + 24, y + 78), (cx + 12, y + 46)], AXIS, fill="#fff", close=True)
        s.line(cx, y + 40, cx, y + 46, **w)
        s.line(cx, y + 78, cx, y + 84, **w)
        s.path([(cx + 16, y + 78), (cx + 26, y + 92), (cx + 38, y + 92)], AXIS)
        pin(s, cx + 47, y + 92, 3)

    def bipolar(cx, y, pnp):
        s.line(cx - 12, y + 40, cx - 12, y + 84, width=3)
        s.line(cx - 40, y + 62, cx - 12, y + 62, **w)
        s.path([(cx - 12, y + 52), (cx + 14, y + 36), (cx + 14, y + 17)], AXIS)
        s.path([(cx - 12, y + 72), (cx + 14, y + 88), (cx + 14, y + 107)], AXIS)
        if pnp:
            arrow(s, [(cx + 14, y + 88), (cx - 7, y + 75)], name="ink", width=2)
        else:
            arrow(s, [(cx - 12, y + 72), (cx + 10, y + 85.5)], name="ink", width=2)
        pin(s, cx + 14, y + 8, 1)
        pin(s, cx - 49, y + 62, 2)
        pin(s, cx + 14, y + 116, 3)
        current(s, cx + 36, y + 6, y + 42)

    def mos(cx, y, pmos):
        s.line(cx - 16, y + 40, cx - 16, y + 84, **w)
        s.line(cx - 42, y + 62, cx - 16, y + 62, **w)
        for dy in (36, 56, 76):
            s.line(cx - 8, y + dy, cx - 8, y + dy + 12, width=3)
        s.path([(cx - 8, y + 42), (cx + 14, y + 42), (cx + 14, y + 17)], AXIS)
        s.path([(cx - 8, y + 82), (cx + 14, y + 82), (cx + 14, y + 107)], AXIS)
        if pmos:
            arrow(s, [(cx - 8, y + 62), (cx + 24, y + 62)], name="ink", width=2)
            s.line(cx + 24, y + 62, cx + 32, y + 62, **w)
        else:
            arrow(s, [(cx + 32, y + 62), (cx - 4, y + 62)], name="ink", width=2)
        pin(s, cx + 14, y + 8, 1)
        pin(s, cx - 51, y + 62, 2)
        pin(s, cx + 14, y + 116, 3)
        pin(s, cx + 41, y + 62, 4)
        current(s, cx + 36, y + 4, y + 40)

    def junction_fet(cx, y):
        s.line(cx - 8, y + 38, cx - 8, y + 86, width=3)
        arrow(s, [(cx - 42, y + 62), (cx - 11, y + 62)], name="ink", width=2)
        s.path([(cx - 8, y + 46), (cx + 14, y + 46), (cx + 14, y + 17)], AXIS)
        s.path([(cx - 8, y + 78), (cx + 14, y + 78), (cx + 14, y + 107)], AXIS)
        pin(s, cx + 14, y + 8, 1)
        pin(s, cx - 51, y + 62, 2)
        pin(s, cx + 14, y + 116, 3)
        current(s, cx + 36, y + 6, y + 42)

    def line_symbol(cx, y):
        s.rect(cx - 36, y + 30, 72, 64, fill="#f3f6f8", stroke=AXIS, width=2, rx=4)
        s.text(cx, y + 58, "Z0", size=13, anchor="middle")
        s.text(cx, y + 76, "TD", size=13, anchor="middle")
        for side, first in ((-1, 1), (1, 3)):
            for k, dy in enumerate((42, 82)):
                s.line(cx + side * 36, y + dy, cx + side * 50, y + dy, **w)
                pin(s, cx + side * 59, y + dy, first + k)
        arrow(s, [(cx - 68, y + 24), (cx - 42, y + 24)], color=ACCENT, name="current", width=2)

    cells = [
        (resistor, "R", t("resistor", "抵抗"), "R1 1 2 1k"),
        (capacitor, "C", t("capacitor", "容量"), "C1 1 2 1u"),
        (inductor, "L", t("inductor", "インダクタ"), "L1 1 2 1m"),
        (lambda cx, y: source(cx, y, "V"), "V", t("voltage source", "電圧源"), "V1 1 2 DC 1"),
        (lambda cx, y: source(cx, y, "I"), "I", t("current source", "電流源"), "I1 1 2 DC 1m"),
        (lambda cx, y: source(cx, y, "E"), "E", t("controlled source", "制御電源"), "E1 1 2 3 4 10"),
        (diode, "D", t("diode", "ダイオード"), "D1 1 2 DMOD"),
        (lambda cx, y: bipolar(cx, y, False), "Q", "NPN", "Q1 1 2 3 QN"),
        (lambda cx, y: bipolar(cx, y, True), "Q", "PNP", "Q2 1 2 3 QP"),
        (junction_fet, "J, Z", "JFET, MESFET", "J1 1 2 3 JN"),
        (lambda cx, y: mos(cx, y, False), "M", "NMOS", "M1 1 2 3 4 N W=1u"),
        (lambda cx, y: mos(cx, y, True), "M", "PMOS", "M2 1 2 3 4 P W=1u"),
        (lambda cx, y: diode(cx, y, True), "S", "SCR", "S1 1 2 3 RON=0.1"),
        (triac, "Y", "TRIAC", "Y1 1 2 3 RON=0.1"),
        (line_symbol, "T", t("line", "伝送線路"), "T1 1 2 3 4 Z0=50 …"),
    ]
    for k, (draw, letter, name, text) in enumerate(cells):
        x, y = 20 + 170 * (k % 5), 16 + 194 * (k // 5)
        s.rect(x, y, 160, 184, fill="none", stroke=GRID, width=1, rx=8)
        draw(x + 80, y + 12)
        s.add(f'<text x="{x + 80}" y="{y + 156}" text-anchor="middle" font-size="13">'
              f'<tspan font-weight="bold">{letter}</tspan>  {name}</text>')
        s.add(f'<text x="{x + 80}" y="{y + 174}" text-anchor="middle" font-size="11.5" fill="{MUTED}" '
              f'font-family="{MONO}">{text}</text>')
    pin(s, 32, 616, 1)
    s.text(48, 620, t("terminals in the order of the line", "行に書く順の端子"), size=12.5)
    arrow(s, [(330, 616), (366, 616)], color=ACCENT, name="current", width=2)
    s.text(376, 620, t("direction in which I(name) is positive", "I(名前) を正と数える向き"), size=12.5)
    save(s, out, "device-symbols", ja)


def copies_and_area(out, ja, _program=None, _facts=None):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    s = Svg(760, 300, t("M is a number of devices, AREA the size of one", "M は素子の数、AREA は 1 つの素子の大きさ"),
            t("Left, M=3: three equal diodes between the same two nodes, each with a third of the current. Right, AREA=3: "
              "one diode that is three times as wide and carries the whole current.",
              "左は M=3。同じダイオード 3 個が同じ 2 つのノードの間に並び、それぞれに電流の 3 分の 1 が流れる。"
              "右は AREA=3。幅が 3 倍の 1 個のダイオードに、全部の電流が流れる。"))
    marker(s, "current", ACCENT)

    def device(x, width, text):
        s.line(x, 84, x, 112, width=2)
        s.line(x, 176, x, 204, width=2)
        s.path([(x - width / 2, 112), (x + width / 2, 112), (x, 172)], AXIS, fill="#fff", close=True)
        s.line(x - width / 2, 176, x + width / 2, 176, width=3)
        arrow(s, [(x + 10, 84), (x + 10, 108)], color=ACCENT, name="current", width=2)
        s.text(x + 18, 101, text, size=13, fill=ACCENT)

    for centre, half, title, line in ((190, 140, "M=3", "D1 a b DMOD M=3"), (570, 100, "AREA=3", "D1 a b DMOD AREA=3")):
        s.text(centre, 28, title, size=16, anchor="middle", weight="bold")
        s.add(f'<text x="{centre}" y="48" text-anchor="middle" font-size="12.5" fill="{MUTED}" '
              f'font-family="{MONO}">{line}</text>')
        for y, node in ((84, "a"), (204, "b")):
            s.line(centre - half, y, centre + half, y, width=2.5)
            s.text(centre - half - 12, y + 5, node, size=14, anchor="end")
    for x in (90, 190, 290):
        device(x, 34, "I/3")
    device(570, 102, "I")
    for centre, first, second in (
            (190, t("IS and CJO three times, RS a third", "IS と CJO は 3 倍、RS は 3 分の 1"),
             t("flicker noise: 3 KF (I/3)^AF", "フリッカ雑音：3 KF (I/3)^AF")),
            (570, t("IS and CJO three times, RS a third", "IS と CJO は 3 倍、RS は 3 分の 1"),
             t("flicker noise: KF I^AF", "フリッカ雑音：KF I^AF"))):
        s.text(centre, 242, first, size=13, anchor="middle")
        s.text(centre, 264, second, size=13, anchor="middle")
    save(s, out, "copies-and-area", ja)


# ---------------------------------------------------------------------- figures from runs

COLD, ROOM, HOT = (-40, C_BE), (27, C_REF), (125, C_TRAP)


def diode(out, ja, program, facts):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    s = Svg(860, 392, t("Diode: current and junction capacitance", "ダイオード：電流と接合容量"),
            t("Left: the forward current on a logarithmic scale at minus 40, 27 and 125 degrees C. It rises by a decade "
              "every 62.5 mV at 27 degrees and bends where the series resistance takes the voltage. Right: the junction "
              "capacitance falls with reverse voltage and rises toward the built-in voltage.",
              "左：順方向の電流を −40、27、125 °C で対数目盛りに描いた。27 °C では 62.5 mV ごとに 1 桁増え、直列抵抗が電圧を"
              "受け持つところで曲がる。右：接合容量は逆方向の電圧で減り、拡散電位に近づくと増える。"))
    p = Plot(s, 74, 58, 334, 256, (0, 1.0), (1e-12, 1), ylog=True, ytitle_dx=52)
    p.frame([(k / 5, f"{k / 5:.1f}") for k in range(6)], decades(-12, 0, 2),
            t("diode voltage [V]", "ダイオードの電圧 [V]"), t("current [A]", "電流 [A]"))
    for (temp, color) in (COLD, ROOM, HOT):
        curve = program.sweep(f"V1 a 0 0\nD1 a 0 DM\n.model DM {DIODE}\n.options TEMP={temp}\n.dc V1 0.02 1.0 0.01",
                              "v1", "i(v1)")
        p.curve([(v, i) for v, i in curve if i > 1e-12], color)
        if not ja:
            facts.append(f"device-diode: {temp} C: {at(curve, 0.6):.4g} A at 0.6 V, {at(curve, 1.0):.4g} A at 1 V, "
                         f"decade {0.1 / math.log10(at(curve, 0.5) / at(curve, 0.4)) * 1e3:.2f} mV")
    s.text(74, 24, t("Forward current", "順方向の電流"), size=14, weight="bold")
    s.legend(74, 44, [(f"{minus(str(c[0]))} °C", c[1], None) for c in (COLD, ROOM, HOT)], gap=26)
    label(p, 0.04, 0.12, t("RS bends the curves up here", "上の方は RS で曲がる"), fill=MUTED)
    volts = [-10 + 0.25 * k for k in range(43)]
    body = "\n".join(f"V{k} a{k} 0 DC {v} AC 1\nD{k} a{k} 0 DM" for k, v in enumerate(volts))
    prints = " ".join(f"ii(v{k})" for k in range(len(volts)))
    row = program.table(f"{body}\n.model DM {DIODE}\n.ac lin 1 1meg 1meg\n.print ac {prints}", "AC Analysis Table")[0]
    cap = [(v, -i / (2 * math.pi * 1e6) * 1e12) for v, i in zip(volts, row[1:])]
    q = Plot(s, 500, 58, 334, 256, (-10, 1), (0, 3.2), ytitle_dx=44)
    q.frame([(k, minus(str(k))) for k in range(-10, 1, 2)], [(k, str(k)) for k in range(4)],
            t("diode voltage [V]", "ダイオードの電圧 [V]"), t("capacitance [pF]", "容量 [pF]"))
    s.line(q.X(0), q.y, q.X(0), q.y + q.h, stroke=RULE, dash="4 3")
    q.curve(cap, C_BE)
    s.dot(q.X(0), q.Y(at(cap, 0)), C_BE)
    label(q, 0, at(cap, 0), "CJO = 2 pF", dx=-10, dy=-8, anchor="end")
    s.text(500, 24, t("Junction capacitance, from .AC", "接合容量（.AC から）"), size=14, weight="bold")
    s.text(500, 44, 'CJO (1 − V/VJ)<tspan dx="1" dy="-5" font-size="9.5">−M</tspan>', size=12.5, fill=MUTED, raw=True)
    s.text(74, 376, ".model DM " + DIODE, size=12, fill=MUTED)
    save(s, out, "device-diode", ja)
    if not ja:
        formula = max(abs(c / (2 * (1 - v / 0.7) ** -0.4) - 1) for v, c in cap if v <= 0.35)
        facts.append(f"device-diode: C {at(cap, -10):.4f} pF at -10 V, {at(cap, 0):.4f} pF at 0 V, "
                     f"largest difference from the formula below FC VJ {formula:.1e}")


def diode_regions(out, ja, program, facts):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    s = Svg(860, 412, t("Diode: which parameter rules which region", "ダイオード：どの領域をどのパラメータが決めるか"),
            t("Left: the forward current on a logarithmic scale. Below 0.45 V the recombination current of ISR is the "
              "larger one, with a decade every 119 mV; then the current of IS, with a decade every 60 mV; above IKF the "
              "slope halves again, and RS bends the curve at the top. Right: the reverse current. The generation current "
              "of ISR grows slowly up to the breakdown at 12 V; JTUN adds a leakage that grows with the voltage, and "
              "IBVL a soft knee before the breakdown.",
              "左：順方向の電流（対数目盛り）。0.45 V より下では ISR の再結合電流が大きく、119 mV ごとに 1 桁増える。その上では IS の"
              "電流が 60 mV ごとに 1 桁増え、IKF より上では傾きが再び半分になり、一番上は RS で曲がる。右：逆方向の電流。ISR の生成"
              "電流は 12 V の降伏までゆっくり増える。JTUN は電圧とともに増える漏れ電流を、IBVL は降伏の手前のなだらかな立ち上がりを加える。"))

    def run(card, sweep, sign):
        return program.sweep(f"V1 a 0 0\nD1 a 0 DM\n.model DM {card}\n.options GMIN=1e-18\n.dc V1 {sweep}", "v1", "i(v1)",
                             sign)

    p = Plot(s, 74, 58, 334, 272, (0, 1.0), (1e-12, 1), ylog=True, ytitle_dx=52)
    p.frame([(k / 5, f"{k / 5:.1f}") for k in range(6)], decades(-12, 0, 2),
            t("diode voltage [V]", "ダイオードの電圧 [V]"), t("current [A]", "電流 [A]"))
    ideal = run("D(IS=1e-14)", "0.02 1.0 0.01", -1.0)
    full = run(REGIONS.format(extra=""), "0.02 1.0 0.01", -1.0)
    p.curve([(v, i) for v, i in ideal if 1e-12 < i < 1], C_REF, width=1.6, dash="5 4")
    p.curve([(v, i) for v, i in full if i > 1e-12], C_BE)
    s.text(74, 24, t("Forward current", "順方向の電流"), size=14, weight="bold")
    s.legend(74, 44, [(t("the card below", "下のカード"), C_BE, None), (t("IS alone", "IS だけ"), C_REF, "5 4")], gap=34)
    for v, name, dx, dy, anchor in ((0.22, "ISR", -8, -8, "end"), (0.56, "IS", 10, 12, "start"),
                                    (0.74, "IKF", 10, 14, "start"), (0.92, "RS", 0, 22, "middle")):
        label(p, v, at(full, v), name, dx=dx, dy=dy, anchor=anchor, size=12.5)
    q = Plot(s, 500, 58, 334, 272, (-14, 0), (1e-12, 1), ylog=True, ytitle_dx=52)
    q.frame([(k, minus(str(k))) for k in range(-14, 1, 2)], decades(-12, 0, 2),
            t("diode voltage [V]", "ダイオードの電圧 [V]"), t("reverse current [A]", "逆方向の電流 [A]"))
    curves = [("", C_BE, "ISR, BV, IBV"), (" IBVL=1u NBVL=12", C_TRB, "+ IBVL, NBVL"),
              (" JTUN=1e-10 NTUN=60", C_TRAP, "+ JTUN, NTUN")]
    for extra, color, _ in reversed(curves):
        curve = run(REGIONS.format(extra=extra), "-14 -0.02 0.02", 1.0)
        q.curve([(v, i) for v, i in curve if 1e-12 < i < 1], color)
        if not ja:
            facts.append(f"device-diode-regions:{extra or ' plain'}: " +
                         ", ".join(f"{at(curve, v):.3g} A at {v} V" for v in (-1, -5, -10, -11, -12)))
    s.text(500, 24, t("Reverse current", "逆方向の電流"), size=14, weight="bold")
    s.legend(500, 44, [(name, color, None) for _, color, name in curves], gap=8)
    s.line(q.X(-12), q.y, q.X(-12), q.y + q.h, stroke=RULE, dash="4 3")
    label(q, -12, 0.2, "BV", dx=6)
    s.text(74, 392, ".model DM " + REGIONS.format(extra=""), size=12, fill=MUTED)
    save(s, out, "device-diode-regions", ja)
    if not ja:
        def decade(v):
            return 0.02 / math.log10(at(full, v + 0.01) / at(full, v - 0.01)) * 1e3
        facts.append("device-diode-regions: " + ", ".join(
            f"{at(full, v):.3g} A at {v} V (IS alone {at(ideal, v):.3g} A, decade {decade(v):.0f} mV)"
            for v in (0.2, 0.3, 0.55, 0.6, 0.75, 0.8, 0.9)))


def straight_diode(out, ja, program, facts):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    s = Svg(860, 412, t("Diode of straight lines: RON, VFWD, EPSILON and ILIMIT", "直線で表すダイオード：RON、VFWD、EPSILON、ILIMIT"),
            t("Left: the forward current. With RON and VFWD alone it is 0 up to 0.5 V and then a straight line of 0.1 ohm; "
              "EPSILON rounds the corner over 0.4 V; ILIMIT bends the line towards 5 A. Right: the same for the breakdown at "
              "-10 V with RREV, REVEPSILON and REVILIMIT.",
              "左：順方向の電流。RON と VFWD だけなら 0.5 V まで 0 で、その先は 0.1 Ω の直線。EPSILON は角を 0.4 V の幅で丸め、ILIMIT は"
              "直線を 5 A に向けて曲げる。右：−10 V の降伏でも、RREV、REVEPSILON、REVILIMIT が同じ働きをする。"))
    common = "D(RON=0.1 VFWD=0.5 VREV=10 RREV=0.2"
    sides = (((74, (0, 1.6), (0, 8), "0 1.6 0.01", -1.0), [(k / 5, f"{k / 5:.1f}") for k in range(0, 9, 2)],
              [("RON, VFWD", "", C_BE), ("+ EPSILON", " EPSILON=0.4", C_TRB), ("+ ILIMIT", " ILIMIT=5", C_TRAP)],
              t("Forward", "順方向")),
             ((500, (-12, -9.5), (-8, 0), "-12 -9.5 0.02", -1.0), [(k, minus(str(k))) for k in (-12, -11, -10)],
              [("VREV, RREV", "", C_BE), ("+ REVEPSILON", " REVEPSILON=0.8", C_TRB),
               ("+ REVILIMIT", " REVILIMIT=4", C_TRAP)], t("Breakdown", "降伏")))
    for (x, volts, amperes, sweep, sign), ticks, curves, title in sides:
        p = Plot(s, x, 58, 334, 272, volts, amperes, ytitle_dx=40)
        p.frame(ticks, [(k, minus(str(k))) for k in range(int(amperes[0]), int(amperes[1]) + 1, 2)],
                t("diode voltage [V]", "ダイオードの電圧 [V]"), t("current [A]", "電流 [A]"))
        for name, extra, color in reversed(curves):
            curve = program.sweep(f"V1 a 0 0\nD1 a 0 DM\n.model DM {common}{extra})\n.dc V1 {sweep}", "v1", "i(v1)", sign)
            p.curve([(v, i) for v, i in curve if amperes[0] <= i <= amperes[1]], color)
            if not ja:
                facts.append(f"device-diode-straight:{name}: " + ", ".join(
                    f"{at(curve, v):.3g} A at {v} V" for v in ((0.7, 0.9, 1.0, 1.5) if x < 100 else (-10.4, -10.8, -11, -11.5))))
        s.text(x, 24, title, size=14, weight="bold")
        s.legend(x, 44, [(name, color, None) for name, _, color in curves], gap=14)
    s.text(74, 392, f".model DM {common}); EPSILON=0.4, ILIMIT=5, REVEPSILON=0.8, REVILIMIT=4", size=12, fill=MUTED)
    save(s, out, "device-diode-straight", ja)


def diode_recovery(out, ja, program, facts):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    s = Svg(860, 430, t("Diode: reverse recovery", "ダイオード：逆回復"),
            t("A diode that carries 9 A is turned off through an inductor. Left: its current falls through zero to "
              "−6.4, −5.8 and −3.9 A with VP = 0, 0.1 and 0.4. With 0 it then stops at once, with the others it returns "
              "exponentially, the slower the larger VP is. Right: the voltage of the diode falls from 1 V to −60 V at "
              "once with VP = 0 and more slowly with 0.4, and its lowest value is −83 and −75 V.",
              "9 A を流しているダイオードを、インダクタを通してオフにする。左：電流は 0 を過ぎ、VP が 0、0.1、0.4 のとき −6.4、−5.8、"
              "−3.9 A まで下がる。0 ではそこで急に止まり、ほかは指数関数で戻る。VP が大きいほど遅い。右：ダイオードの電圧は、"
              "VP = 0 では 1 V から −60 V まで一気に下がり、0.4 ではゆっくり下がる。最も低い値は −83 V と −75 V。"))
    p = Plot(s, 74, 58, 334, 272, (0, 200), (-8, 12))
    p.frame([(k, str(k)) for k in range(0, 201, 50)], [(k, minus(str(k))) for k in range(-8, 13, 4)], t("time [ns]", "時刻 [ns]"),
            t("current [A]", "電流 [A]"), zero=0)
    q = Plot(s, 500, 58, 334, 272, (0, 200), (-100, 20))
    q.frame([(k, str(k)) for k in range(0, 201, 50)], [(k, minus(str(k))) for k in range(-100, 21, 20)], t("time [ns]", "時刻 [ns]"),
            t("voltage [V]", "電圧 [V]"), zero=0)
    curves = [("0", C_REF), ("0.1", C_TRB), ("0.4", C_BE)]
    for vp, color in curves:
        rows, _ = program.run("recovery\nV1 a 0 PWL(0 10 10n 10 20n -50)\nR1 a b 1\nL1 b c 200n\nRS c e 10\nCS e 0 2n\n"
                              "VS c d 0\nD1 d 0 DM\n"
                              f".model DM {RECOVERY.format(vp=vp)}\n.tran 0.1n 200n\n.end\n")
        for plot, name in ((p, "i(vs)"), (q, "v(d)")):
            plot.curve([(r["time"] * 1e9, r[name]) for r in rows], color, width=2 if vp != "0" else 1.6)
        if not ja:
            low, spike = min(rows, key=lambda r: r["i(vs)"]), min(rows, key=lambda r: r["v(d)"])
            facts.append(f"device-diode-recovery: VP={vp}: smallest current {low['i(vs)']:.3g} A at {low['time'] * 1e9:.3g} ns, "
                         f"smallest voltage {spike['v(d)']:.4g} V")
    s.text(74, 24, t("Current", "電流"), size=14, weight="bold")
    s.text(500, 24, t("Voltage", "電圧"), size=14, weight="bold")
    for x in (74, 500):
        s.legend(x, 44, [(f"VP={vp}", color, None) for vp, color in curves], gap=16)
    s.text(74, 392, t("The source goes from 10 V to −50 V at 10 ns, behind 1 Ω and 200 nH; 10 Ω and 2 nF lie over the diode.",
                      "1 Ω と 200 nH の先の電源を、10 ns に 10 V から −50 V へ下げる。ダイオードに並列に 10 Ω と 2 nF。"), size=12, fill=MUTED)
    s.text(74, 412, ".model DM " + RECOVERY.format(vp="…"), size=12, fill=MUTED)
    save(s, out, "device-diode-recovery", ja)


def bipolar_curves(out, ja, program, facts):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    s = Svg(860, 408, t("Bipolar transistor: Gummel plot and output curves", "バイポーラトランジスタ：ガンメルプロットと出力特性"),
            t("Left: collector and base current over the base voltage on a logarithmic scale. Between them lies the "
              "current gain: it is small at low current, where ISE rules the base current, near 100 in the middle and "
              "falls at high current. Right: collector current over the collector voltage for five base currents. The "
              "slope is the Early effect of VAF.",
              "左：ベース電圧に対するコレクタ電流とベース電流（対数目盛り）。二つの間隔が電流増幅率で、ベース電流を ISE が決める"
              "低電流で小さく、中ほどで 100 に近づき、高電流で下がる。右：五つのベース電流でのコレクタ電圧とコレクタ電流。傾きは "
              "VAF のアーリー効果。"))
    rows, _ = program.run(f"gummel\nVB b 0 0\nVC c 0 2\nQ1 c b 0 QN\n.model QN {BJT}\n.dc VB 0.3 1.0 0.01\n.end\n")
    ic = [(r["vb"], -r["i(vc)"]) for r in rows]
    ib = [(r["vb"], -r["i(vb)"]) for r in rows]
    p = Plot(s, 74, 58, 334, 272, (0.3, 1.0), (1e-12, 1), ylog=True, ytitle_dx=52)
    p.frame([(k / 10, f"{k / 10:.1f}") for k in range(3, 11)], decades(-12, 0, 2), "V(b) [V]",
            t("current [A]", "電流 [A]"))
    p.curve(ic, C_BE)
    p.curve(ib, C_TRAP)
    s.text(74, 24, t("Gummel plot at V(c) = 2 V", "ガンメルプロット（V(c) = 2 V）"), size=14, weight="bold")
    s.legend(74, 44, [(t("collector", "コレクタ"), C_BE, None), (t("base", "ベース"), C_TRAP, None)], gap=34)
    for v, dx in ((0.44, 8), (0.72, 8), (0.98, -8)):
        gain = at(ic, v) / at(ib, v)
        s.line(p.X(v), p.Y(at(ic, v)), p.X(v), p.Y(at(ib, v)), stroke=RULE, dash="3 3")
        y = p.Y(at(ic, v)) + 16 if dx > 0 else (p.Y(at(ic, v)) + p.Y(at(ib, v))) / 2 + 5
        s.text(p.X(v) + dx, y, f"× {gain:.0f}", size=12, anchor="start" if dx > 0 else "end")
        if not ja:
            facts.append(f"device-bjt: gain {gain:.1f} at V(b) = {v} V, ic = {at(ic, v):.3g} A")
    peak = max(zip(ic, ib), key=lambda pair: pair[0][1] / pair[1][1])
    q = Plot(s, 500, 58, 300, 272, (0, 5), (0, 5), ytitle_dx=40)
    q.frame([(k, str(k)) for k in range(6)], [(k, str(k)) for k in range(6)], "V(c) [V]",
            t("collector current [mA]", "コレクタ電流 [mA]"))
    for micro in (10, 20, 30, 40, 50):
        curve = program.sweep(f"IB 0 b {micro}u\nVC c 0 0\nQ1 c b 0 QN\n.model QN {BJT}\n.dc VC 0 5 0.05",
                              "vc", "i(vc)")
        q.curve([(v, i * 1e3) for v, i in curve], C_BE)
        label(q, 5, curve[-1][1] * 1e3, f"{micro} µA", dx=6, dy=4)
        if not ja and micro == 30:
            slope = (at(curve, 5) - at(curve, 2)) / 3
            facts.append(f"device-bjt: peak gain {peak[0][1] / peak[1][1]:.1f} at ic = {peak[0][1]:.3g} A; IB = 30 uA: "
                         f"{at(curve, 2) * 1e3:.4f} mA at 2 V, {at(curve, 5) * 1e3:.4f} mA at 5 V, "
                         f"extrapolates to {2 - at(curve, 2) / slope:.1f} V")
    s.text(500, 24, t("Output curves", "出力特性"), size=14, weight="bold")
    s.text(500, 44, t("one curve per base current", "ベース電流ごとに 1 本"), size=12.5, fill=MUTED)
    s.text(74, 392, ".model QN " + BJT, size=12, fill=MUTED)
    save(s, out, "device-bjt", ja)


MOS_LEVELS = [("LEVEL=1", MOS1, C_BE, None), ("LEVEL=3", MOS3, C_TRAP, None), ("LEVEL=54 (BSIM4)", MOS4, C_TRB, None)]


def quasi_saturation(out, ja, program, facts):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    s = Svg(860, 412, t("Bipolar transistor: quasi-saturation and the current gain", "バイポーラトランジスタ：準飽和と電流増幅率"),
            t("Left: collector current over the collector voltage for four base currents. Without RCO the curves rise "
              "steeply and turn flat below 0.3 V. With RCO they leave that line and rise slowly, over several volts, to "
              "a flat part a few percent lower. Right: current gain over the collector current for three values of NKF. The gain falls "
              "above IKF, the faster the larger NKF is.",
              "左：四つのベース電流でのコレクタ電圧とコレクタ電流。RCO がなければ急に立ち上がり、0.3 V より下で平らになる。RCO が"
              "あるとその線から離れ、数 V をかけてゆっくり同じ平らな部分に近づく。右：三つの NKF でのコレクタ電流と電流増幅率。"
              "IKF より上で下がり、NKF が大きいほど速い。"))
    p = Plot(s, 74, 58, 334, 272, (0, 10), (0, 120))
    p.frame([(k, str(k)) for k in range(0, 11, 2)], [(k, str(k)) for k in range(0, 121, 20)],
            t("collector voltage [V]", "コレクタの電圧 [V]"), t("collector current [mA]", "コレクタ電流 [mA]"))
    for ib in (0.3, 0.6, 0.9, 1.2):
        for extra, color, dash in (("", C_REF, "5 4"), (EPITAXY, C_BE, None)):
            curve = program.sweep(f"VC c 0 0\nIB 0 b {ib}m\nQ1 c b 0 QP\n.model QP {POWER.format(nkf=0.5, extra=extra)}\n"
                                  ".dc VC 0 10 0.05", "vc", "i(vc)")
            p.curve([(v, i * 1e3) for v, i in curve], color, dash=dash, width=2 if not dash else 1.6)
            if not ja:
                facts.append(f"device-bjt-quasi-saturation:{extra or ' plain'} IB={ib}m: " +
                             ", ".join(f"{at(curve, v) * 1e3:.3g} mA at {v} V" for v in (0.3, 1, 2, 4, 9.9)))
            if dash:
                label(p, 9.9, at(curve, 9.9) * 1e3, f"IB = {ib} mA", dy=-7, anchor="end", size=11.5, fill=MUTED)
    s.text(74, 24, t("Output curves", "出力特性"), size=14, weight="bold")
    s.legend(74, 44, [(t("with RCO, VO and GAMMA", "RCO、VO、GAMMA あり"), C_BE, None), (t("without", "なし"), C_REF, "5 4")], gap=30)
    q = Plot(s, 500, 58, 334, 272, (1e-4, 10), (0, 100), xlog=True)
    q.frame(decades(-4, 1), [(k, str(k)) for k in range(0, 101, 20)], t("collector current [A]", "コレクタ電流 [A]"),
            t("current gain IC / IB", "電流増幅率 IC / IB"))
    s.line(q.X(0.5), q.y, q.X(0.5), q.y + q.h, stroke=RULE, dash="4 3")
    label(q, 0.5, 94, "IKF", dx=6)
    curves = [("0.35", C_TRB), ("0.5", C_BE), ("0.65", C_TRAP)]
    for nkf, color in curves:
        rows, _ = program.run(f"gain\nVB b 0 0\nVC c 0 3\nQ1 c b 0 QP\n.model QP {POWER.format(nkf=nkf, extra='')}\n"
                              ".dc VB 0.5 1.4 0.005\n.end\n")
        gain = [(-r["i(vc)"], r["i(vc)"] / r["i(vb)"]) for r in rows]
        q.curve([(i, g) for i, g in gain if 1e-4 < i < 10], color)
        if not ja:
            facts.append(f"device-bjt-quasi-saturation: NKF={nkf}: " +
                         ", ".join(f"{at(gain, i):.3g} at {i} A" for i in (0.01, 0.1, 0.5, 2, 5)))
    s.text(500, 24, t("Current gain at V(c) = 3 V", "電流増幅率（V(c) = 3 V）"), size=14, weight="bold")
    s.legend(500, 44, [(f"NKF={nkf}", color, None) for nkf, color in curves], gap=16)
    s.text(74, 392, ".model QP " + POWER.format(nkf=0.5, extra=EPITAXY), size=12, fill=MUTED)
    save(s, out, "device-bjt-quasi-saturation", ja)


def power_mosfet(out, ja, program, facts):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    s = Svg(860, 412, t("Power MOSFET: output curves and gate charge", "パワー MOSFET：出力特性とゲート電荷"),
            t("Left: drain current over the drain voltage for four gate voltages. Without RQ and VQ the curves rise "
              "steeply and turn flat. With them the resistance of the drain grows with its voltage, and the curves of the higher "
              "gate voltages stay close together over many volts. Right: gate voltage over the charge that a constant "
              "current brings to the gate, for supplies of 20 and 80 V. It rises, stands still while the drain "
              "voltage falls, and rises again. The higher the supply, the longer it stands still.",
              "左：四つのゲート電圧でのドレイン電圧とドレイン電流。RQ と VQ がなければ急に立ち上がって平らになる。あると、"
              "ドレインの抵抗が電圧とともに増え、高いゲート電圧の曲線が広い電圧の範囲で互いに近づく。右：一定の電流でゲートに"
              "入れた電荷とゲート電圧。電源が 20 V と 80 V の場合。上がり、ドレイン電圧が下がる間は止まり、また上がる。電源の"
              "電圧が高いほど、止まる時間が長い。"))
    p = Plot(s, 74, 58, 334, 272, (0, 20), (0, 250))
    p.frame([(k, str(k)) for k in range(0, 21, 5)], [(k, str(k)) for k in range(0, 251, 50)],
            t("drain voltage [V]", "ドレインの電圧 [V]"), t("drain current [A]", "ドレイン電流 [A]"))
    for gate in (6, 7, 8, 9):
        for extra, color, dash in (("", C_REF, "5 4"), (DRIFT, C_BE, None)):
            curve = program.sweep(f"VG g 0 {gate}\nVD d 0 0\nM1 d g 0 QM\n.model QM {VDMOS.format(extra=extra)}\n"
                                  ".dc VD 0 20 0.1", "vd", "i(vd)")
            p.curve(curve, color, dash=dash, width=2 if not dash else 1.6)
            if not ja:
                facts.append(f"device-power-mosfet:{extra or ' plain'} VG={gate}: " +
                             ", ".join(f"{at(curve, v):.4g} A at {v} V" for v in (1, 5, 10, 20)))
            if dash:
                x = 9.3 if gate == 7 else 19.8  # clear of the other curves
                label(p, x, at(curve, x), f"VGS = {gate} V", dy=-7, anchor="end", size=11.5, fill=MUTED)
    s.text(74, 24, t("Output curves", "出力特性"), size=14, weight="bold")
    s.legend(74, 44, [(t("with RQ and VQ", "RQ、VQ あり"), C_BE, None), (t("without", "なし"), C_REF, "5 4")], gap=30)
    q = Plot(s, 500, 58, 334, 272, (0, 40), (0, 12))
    q.frame([(k, str(k)) for k in range(0, 41, 10)], [(k, str(k)) for k in range(0, 13, 2)],
            t("gate charge [nC]", "ゲート電荷 [nC]"), t("gate voltage [V]", "ゲートの電圧 [V]"))
    curves = [(20, C_TRB), (80, C_BE)]
    for supply, color in curves:
        # 10 mA into the gate: 1 us is 10 nC. The load is a current of 10 A with a freewheeling diode
        rows, _ = program.run(f"gate charge\nIG 0 g PWL(0 0 1n 10m)\nRG g 0 1meg\nM1 d g 0 QM\n.model QM {VDMOS.format(extra='')}\n"
                              f"VDD dd 0 {supply}\nIL dd d 10\nD1 d dd DF\n.model DF D(IS=1p N=0.5)\n.tran 5n 4u\n.end\n")
        charge = [(1e9 * 10e-3 * r["time"], r["v(g)"]) for r in rows]
        drain = [(1e9 * 10e-3 * r["time"], r["v(d)"]) for r in rows]
        q.curve([(x, v) for x, v in charge if v <= 12], color)
        if not ja:
            flat = [x for x, v in drain if 0.05 * supply < v < 0.95 * supply]
            facts.append(f"device-power-mosfet: VDD={supply}: drain falls from {flat[0]:.3g} to {flat[-1]:.3g} nC at VG = "
                         f"{at(charge, (flat[0] + flat[-1]) / 2):.3g} V, 10 V at {min(charge, key=lambda c: abs(c[1] - 10))[0]:.3g} nC")
    s.text(500, 24, t("Gate charge at 10 A", "ゲート電荷（10 A）"), size=14, weight="bold")
    s.legend(500, 44, [(t(f"supply {supply} V", f"電源 {supply} V"), color, None) for supply, color in curves], gap=24)
    s.text(74, 392, ".model QM " + VDMOS.format(extra=DRIFT), size=11, fill=MUTED)
    save(s, out, "device-power-mosfet", ja)


def self_heating(out, ja, program, facts):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    s = Svg(860, 430, t("Power MOSFET: self-heating", "パワー MOSFET：自己発熱"),
            t("Left: drain current over the drain voltage for five gate voltages, with THERMAL and without. At 4 V the "
              "heat raises the current a little, at 5 V it changes nothing, and at 6, 7 and 8 V the current falls with the drain "
              "voltage where it is flat without the heat. Right: temperatures of the junction and of the case while the transistor "
              "switches a load, 1 ms on and 1 ms off. The junction rises by 12 to 15 K in each pulse and falls again, and the "
              "case warms up slowly and smoothly below it.",
              "左：五つのゲート電圧でのドレイン電圧とドレイン電流。THERMAL ありとなし。4 V では熱で電流が少し増え、5 V では"
              "変わらず、6、7、8 V では、熱がなければ平らなところで、ドレイン電圧とともに電流が減る。右：負荷を 1 ms オン、1 ms オフで"
              "切り替える間の、接合とケースの温度。接合はパルスごとに 12〜15 K 上がってまた下がり、ケースはその下でゆっくり"
              "滑らかに温まる。"))
    p = Plot(s, 74, 58, 334, 272, (0, 20), (0, 7))
    p.frame([(k, str(k)) for k in range(0, 21, 5)], [(k, str(k)) for k in range(8)],
            t("drain voltage [V]", "ドレインの電圧 [V]"), t("drain current [A]", "ドレイン電流 [A]"))
    for gate in (4, 5, 6, 7, 8):
        curves = {}
        for line, color, dash in (("M1 d g 0 QM", C_REF, "5 4"), ("M1 d g 0 tj tc QM THERMAL", C_TRB, None)):
            rows, _ = program.run(f"heat\nVG g 0 {gate}\nVD d 0 0\n{line}\n.model QM {HEATED}\n.dc VD 0 20 0.2\n.end\n")
            curves[line] = [(r["vd"], -r["i(vd)"]) for r in rows]
            p.curve(curves[line], color, dash=dash, width=2 if not dash else 1.6)
            if "THERMAL" in line and not ja:
                facts.append(f"device-self-heating: VG={gate}: {curves[line][-1][1]:.3g} A at 20 V and {rows[-1]['v(tj)']:.0f} C, "
                             f"without {curves['M1 d g 0 QM'][-1][1]:.3g} A")
        label(p, 19.8, curves["M1 d g 0 QM"][-1][1], f"VGS = {gate} V", dy=-7, anchor="end", size=11.5, fill=MUTED)
    s.text(74, 24, t("Output curves", "出力特性"), size=14, weight="bold")
    s.legend(74, 44, [(t("with THERMAL", "THERMAL あり"), C_TRB, None), (t("without", "なし"), C_REF, "5 4")], gap=30)
    q = Plot(s, 500, 58, 334, 272, (0, 40), (20, 80))
    q.frame([(k, str(k)) for k in range(0, 41, 10)], [(k, str(k)) for k in range(20, 81, 10)], t("time [ms]", "時刻 [ms]"),
            t("temperature [°C]", "温度 [°C]"))
    rows, _ = program.run("switch\nVG g0 0 PULSE(0 10 1m 1u 1u 1m 2m)\nRG g0 g 10\nVD dd 0 60\nRL dd d 6\n"
                          f"M1 d g 0 tj tc QM THERMAL\nCC tc 0 10m\n.model QM {HEATED}\n.tran 10u 40m\n.end\n")
    curves = [("tj", t("junction, tj", "接合、tj"), C_TRB), ("tc", t("case, tc", "ケース、tc"), C_BE)]
    for node, _, color in curves:
        q.curve([(r["time"] * 1e3, r[f"v({node})"]) for r in rows[::4]], color)
        if not ja:
            last = [r[f"v({node})"] for r in rows if r["time"] > 37.5e-3]
            facts.append(f"device-self-heating: {node} in the last pulse from {min(last):.1f} to {max(last):.1f} C")
    s.text(500, 24, t("A switched load", "負荷の切り替え"), size=14, weight="bold")
    s.legend(500, 44, [(name, color, None) for _, name, color in curves], gap=24)
    s.text(74, 392, t("Right: 60 V, 6 Ω, a gate of 10 V, and a capacitor of 10 mF from tc to ground as the case, 10 mJ/K.",
                      "右：60 V、6 Ω、ゲート 10 V。tc と接地の間の 10 mF のコンデンサがケースの熱容量、10 mJ/K。"), size=12, fill=MUTED)
    s.text(74, 412, ".model QM " + HEATED, size=9.5, fill=MUTED)
    save(s, out, "device-self-heating", ja)


def mos_levels(out, ja, program, facts):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    s = Svg(860, 420, t("One transistor in three MOSFET levels", "同じトランジスタを三つのレベルで"),
            t("An NMOS of W = 10 µm and L = 0.25 µm with the same oxide, mobility and threshold in level 1, level 3 and "
              "BSIM4. Left: at 1.8 V on the gate level 1 gives 2.8 times the current of the other two, since it "
              "has no velocity saturation. Right: below the threshold level 1 has no channel current at all; level 3 "
              "and BSIM4 fall by a decade per 71 to 75 mV.",
              "W = 10 µm、L = 0.25 µm の NMOS を、酸化膜、移動度、しきい値をそろえてレベル 1、レベル 3、BSIM4 で描いた。"
              "左：ゲート 1.8 V では、速度飽和のないレベル 1 の電流はほかの二つの 2.8 倍。右：しきい値より下で、レベル 1 には"
              "チャネル電流がまったくない。レベル 3 と BSIM4 は 71〜75 mV ごとに 1 桁下がる。"))
    p = Plot(s, 74, 78, 334, 272, (0, 1.8), (0, 13), ytitle_dx=44)
    p.frame([(k * 0.3, f"{k * 0.3:.1f}") for k in range(7)], [(k, str(k)) for k in range(0, 13, 3)], "V(d) [V]",
            t("drain current [mA]", "ドレイン電流 [mA]"))
    q = Plot(s, 500, 78, 334, 272, (0, 1.8), (1e-12, 0.1), ylog=True, ytitle_dx=52)
    q.frame([(k * 0.3, f"{k * 0.3:.1f}") for k in range(7)], decades(-12, 0, 2)[:-1] + [(0.1, power(-1))], "V(g) [V]",
            t("drain current [A]", "ドレイン電流 [A]"))
    for name, card, color, dash in MOS_LEVELS:
        deck = f"VG g 0 1.8\nVD d 0 1.8\nM1 d g 0 0 N W=10u L=0.25u\n.model N {card}\n"
        for gate in (0.9, 1.8):
            curve = program.sweep(deck.replace("VG g 0 1.8", f"VG g 0 {gate}") + ".dc VD 0 1.8 0.02", "vd", "i(vd)")
            p.curve([(v, i * 1e3) for v, i in curve], color, dash="6 4" if gate == 0.9 else None)
            if not ja:
                facts.append(f"device-mos-levels: {name} VG={gate}: {at(curve, 1.8) * 1e3:.3f} mA at VD = 1.8 V")
        curve = program.sweep(deck + ".dc VG 0 1.8 0.01", "vg", "i(vd)")
        q.curve(curve, color)
        if not ja:
            swing = 0.1 / math.log10(at(curve, 0.3) / at(curve, 0.2)) if at(curve, 0.2) > 1e-11 else math.inf
            facts.append(f"device-mos-levels: {name} VD=1.8: {at(curve, 0.0):.3g} A at VG = 0, {at(curve, 0.3):.3g} A at "
                         f"0.3 V, {1e3 * swing:.1f} mV per decade between 0.2 and 0.3 V")
    s.text(74, 24, t("Output curves", "出力特性"), size=14, weight="bold")
    s.text(500, 24, t("Transfer curves at V(d) = 1.8 V", "伝達特性（V(d) = 1.8 V）"), size=14, weight="bold")
    s.legend(74, 44, [(name, color, dash) for name, _, color, dash in MOS_LEVELS], gap=24)
    s.text(74, 64, t("solid: V(g) = 1.8 V, dashed: 0.9 V", "実線：V(g) = 1.8 V、破線：0.9 V"), size=12.5, fill=MUTED)
    s.text(500, 64, t("on a logarithmic scale", "対数の目盛り"),
           size=12.5, fill=MUTED)
    s.text(74, 408, t("All three: W = 10 µm, L = 0.25 µm, 4 nm of oxide, 350 cm²/Vs, a long-channel threshold of 0.45 V.",
                      "三つとも W = 10 µm、L = 0.25 µm、酸化膜 4 nm、350 cm²/Vs、長チャネルのしきい値 0.45 V。"), size=12.5, fill=MUTED)
    save(s, out, "device-mos-levels", ja)


def gate_capacitances(program, card, drain, volts):
    """Cgs, Cgd and Cgb over the gate voltage: the gate's current when one terminal moves at 1 MHz."""
    curves = []
    for terminal in "sdb":
        body, prints = [], []
        for k, vg in enumerate(volts):
            ac = {name: " AC 1" if name == terminal else "" for name in "sdb"}
            body.append(f"VG{k} g{k} 0 {vg:.4f}\nVD{k} d{k} 0 DC {drain}{ac['d']}\nVS{k} s{k} 0 DC 0{ac['s']}\n"
                        f"VB{k} b{k} 0 DC 0{ac['b']}\nM{k} d{k} g{k} s{k} b{k} N W=10u L=1u")
            prints.append(f"ii(vg{k})")
        row = program.table("\n".join(body) + f"\n.model N {card}\n.ac lin 1 1meg 1meg\n.print ac " + " ".join(prints),
                            "AC Analysis Table")[0]
        curves.append([(vg, i / (2 * math.pi * 1e6)) for vg, i in zip(volts, row[1:])])
    return curves


def mos_capacitance(out, ja, program, facts):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    s = Svg(860, 420, t("Gate capacitances of a MOSFET", "MOSFET のゲート容量"),
            t("Gate to source, gate to drain and gate to bulk capacitance over the gate voltage at a drain voltage of 1 V, "
              "divided by the oxide capacitance. Left, Meyer's capacitances of levels 1 and 3: with the channel off all "
              "of it goes to the bulk; in saturation two thirds go to the source and none to the drain; in the linear "
              "region source and drain approach one half each. Right, BSIM4 has the same shape with smooth transitions.",
              "ドレイン電圧 1 V で、ゲート電圧に対するゲート・ソース間、ゲート・ドレイン間、ゲート・バルク間の容量を、酸化膜容量で"
              "割って描いた。左はレベル 1 と 3 の Meyer の容量：チャネルがないときは全部がバルクへ、飽和領域では 2/3 がソースへ"
              "向かいドレインへはゼロ、線形領域ではソースとドレインが 1/2 ずつに近づく。右の BSIM4 は同じ形で、境目が滑らか。"))
    volts = [-1.0 + 0.05 * k for k in range(81)]
    cox = 3.9 * 8.8541878128e-12 / 4e-9 * 10e-6 * 1e-6
    panels = [(74, t("LEVEL=1, Meyer", "LEVEL=1（Meyer の容量）"), MOS1),
              (500, t("LEVEL=54, CAPMOD=2", "LEVEL=54、CAPMOD=2"),
               MOS4[:-1] + " CGSO=0 CGDO=0 CGBO=0 CF=0)")]
    for x, title, card in panels:
        p = Plot(s, x, 78, 334, 272, (-1, 3), (0, 1.1), ytitle_dx=44)
        p.frame([(k, minus(str(k))) for k in range(-1, 4)],
                [(0, "0"), (1 / 3, "1/3"), (0.5, "1/2"), (2 / 3, "2/3"), (1, "1")], "V(g) [V]",
                t("capacitance / (Cox W L)", "容量 /（Cox W L）"))
        for curve, color, name in zip(gate_capacitances(program, card, 1.0, volts), (C_BE, C_TRAP, C_TRB),
                                      ("gs", "gd", "gb")):
            p.curve([(v, abs(c) / cox) for v, c in curve], color)
            if not ja:
                facts.append(f"device-mos-capacitance: {title}: C{name}/CoxWL = " + ", ".join(
                    f"{abs(at(curve, v)) / cox:.4f} at {v} V" for v in (-1, 0, 1.0, 3)))
        s.text(x, 24, title, size=14, weight="bold")
    s.legend(74, 44, [(t("gate–source", "ゲート・ソース間"), C_BE, None), (t("gate–drain", "ゲート・ドレイン間"), C_TRAP, None),
                      (t("gate–bulk", "ゲート・バルク間"), C_TRB, None)], gap=64 if ja else 24)
    s.text(74, 64, t("V(d) = 1 V, V(s) = V(b) = 0, from .AC at 1 MHz", "V(d) = 1 V、V(s) = V(b) = 0、1 MHz の .AC から"),
           size=12.5, fill=MUTED)
    s.text(74, 408, t("W = 10 µm, L = 1 µm, 4 nm of oxide: Cox W L = 86.3 fF. The overlap and fringing capacitances are set to 0.",
                      "W = 10 µm、L = 1 µm、酸化膜 4 nm：Cox W L = 86.3 fF。重なりとフリンジの容量は 0 にした。"), size=12.5, fill=MUTED)
    save(s, out, "device-mos-capacitance", ja)
    if not ja:
        facts.append(f"device-mos-capacitance: Cox W L = {cox * 1e15:.3f} fF")


def bsim4_effects(out, ja, program, facts):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    s = Svg(860, 760, t("Four effects of BSIM4 and the parameters that set them", "BSIM4 の四つの効果と、それを決めるパラメーター"),
            t("Drain current over the gate voltage of a transistor of L = 0.1 µm. A reverse body bias raises the threshold. "
              "A higher drain voltage lowers it. Without a value of NGATE the gate does not deplete; with 1e20 per cubic "
              "centimetre the current at 1.2 V is lower. With AGIDL a leakage grows as the gate goes below zero.",
              "L = 0.1 µm のトランジスタの、ゲート電圧に対するドレイン電流。逆方向の基板電圧でしきい値が上がる。ドレイン電圧を"
              "上げるとしきい値が下がる。NGATE がなければゲートは空乏化せず、1e20 /cm³ では 1.2 V の電流が減る。AGIDL を与えると、"
              "ゲートが 0 より下がるにつれてリーク電流が増える。"))

    def curve(extra="", vd=1.2, vb=0.0, start=0.0):
        return program.sweep(f"VG g 0 0\nVD d 0 {vd}\nVB b 0 {vb}\nM1 d g 0 b N W=1u L=0.1u\n"
                             f".model N {SHORT4.format(extra=extra)}\n.dc VG {start} 1.2 0.02", "vg", "i(vd)")

    def panel(k, title, note, log, xmin=0.0, top=1.0):
        x, y = 74 + 426 * (k % 2), 62 + 366 * (k // 2)
        s.text(x, y - 38, title, size=14, weight="bold")
        s.text(x, y - 20, note, size=12.5, fill=MUTED)
        lim = (1e-12, 1e-2) if log else (0, top)
        p = Plot(s, x, y, 334, 236, (xmin, 1.2), lim, ylog=log, ytitle_dx=52 if log else 44)
        n = round((1.2 - xmin) / 0.3)
        p.frame([(xmin + 0.3 * i, minus(f"{xmin + 0.3 * i:.1f}")) for i in range(n + 1)],
                decades(-12, -2, 2) if log else [(v / 5, f"{v / 5:.1f}") for v in range(round(top * 5) + 1)], "V(g) [V]",
                t("drain current [A]", "ドレイン電流 [A]") if log else t("drain current [mA]", "ドレイン電流 [mA]"))
        return p

    def threshold(points):
        """The gate voltage at 1 uA."""
        for (v0, i0), (v1, i1) in zip(points, points[1:]):
            if i0 < 1e-6 <= i1:
                return v0 + (v1 - v0) * math.log(1e-6 / i0) / math.log(i1 / i0)
        return math.nan

    p = panel(0, t("Body effect", "基板効果"), "K1, K2", True)
    for vb, color in ((0.0, C_BE), (-0.6, C_TRAP), (-1.2, C_TRB)):
        points = curve(vd=0.05, vb=vb)
        p.curve(points, color)
        facts.append(f"device-bsim4-effects: body effect VB={vb}: 1 uA at VG = {threshold(points):.4f} V")
    s.legend(p.x + 128, p.y + p.h - 58, [("V(b) = 0 V", C_BE, None)])
    s.legend(p.x + 128, p.y + p.h - 38, [(minus("V(b) = -0.6 V"), C_TRAP, None)])
    s.legend(p.x + 128, p.y + p.h - 18, [(minus("V(b) = -1.2 V"), C_TRB, None)])

    p = panel(1, t("Drain-induced barrier lowering", "ドレインによるしきい値の低下（DIBL）"), "ETA0, ETAB, DSUB", True)
    for vd, color in ((0.05, C_BE), (1.2, C_TRAP)):
        points = curve(vd=vd)
        p.curve(points, color)
        facts.append(f"device-bsim4-effects: DIBL VD={vd}: 1 uA at VG = {threshold(points):.4f} V")
    s.legend(p.x + 128, p.y + p.h - 38, [("V(d) = 0.05 V", C_BE, None)])
    s.legend(p.x + 128, p.y + p.h - 18, [("V(d) = 1.2 V", C_TRAP, None)])

    p = panel(2, t("Poly-gate depletion", "ポリシリコンゲートの空乏化"), t("NGATE (cm⁻³), V(d) = 1.2 V", "NGATE（cm⁻³）、V(d) = 1.2 V"),
              False, top=1.0)
    for name, extra, color in ((t("not given", "指定なし"), "", C_BE), ("1e20", " NGATE=1e20", C_TRAP),
                               ("3e19", " NGATE=3e19", C_TRB)):
        points = curve(extra)
        p.curve([(v, i * 1e3) for v, i in points], color)
        s.legend(p.x + 16, p.y + 16 + 20 * ("", " NGATE=1e20", " NGATE=3e19").index(extra), [(name, color, None)])
        facts.append(f"device-bsim4-effects: NGATE {extra or 'none'}: {at(points, 1.2) * 1e3:.4f} mA at VG = VD = 1.2 V")

    p = panel(3, t("Gate-induced drain leakage", "ゲート誘起リーク電流（GIDL）"), "AGIDL, BGIDL, CGIDL, EGIDL", True, xmin=-1.2)
    for name, extra, color in (("AGIDL = 0", "", C_BE), ("AGIDL = 1e-8", " AGIDL=1e-8 BGIDL=1.2e9", C_TRAP)):
        points = curve(extra, start=-1.2)
        p.curve([(v, i) for v, i in points if i > 1e-12], color)
        s.legend(p.x + 188, p.y + p.h - 38 + (20 if extra else 0), [(name, color, None)])
        facts.append(f"device-bsim4-effects: {name}: {at(points, -1.2):.3g} A at VG = -1.2 V, {at(points, 0):.3g} A at 0")
    s.text(74, 726, t("W = 1 µm, L = 0.1 µm. The card of all four panels, but for the parameters named:",
                      "W = 1 µm、L = 0.1 µm。四つとも、名前を挙げたパラメーター以外は次のカード："), size=12.5, fill=MUTED)
    s.text(74, 746, ".model N " + SHORT4.format(extra=""), size=12, fill=MUTED)
    save(s, out, "device-bsim4-effects", ja)


def gate_tunnelling(out, ja, program, facts):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    s = Svg(860, 416, t("Tunnelling current through the gate oxide of BSIM4", "BSIM4 のゲート酸化膜を抜けるトンネル電流"),
            t("Size of the gate current of a transistor of 10 by 1 µm on logarithmic scales. Left, over the gate voltage: "
              "each 0.5 to 1 nm of oxide less raises the current by some decades. Right, over the drain voltage: without "
              "PIGCD on the card the current falls by almost two decades within the first 0.05 V, with PIGCD = 1 by a "
              "quarter up to 1.2 V.",
              "10 × 1 µm のトランジスタのゲート電流の大きさ（対数目盛り）。左はゲート電圧に対する値で、酸化膜が 0.5〜1 nm 薄くなると"
              "電流が数桁増える。右はドレイン電圧に対する値で、カードに PIGCD がないと最初の 0.05 V で 2 桁近く下がり、"
              "PIGCD = 1 では 1.2 V までに 4 分の 1 ほど下がるだけである。"))

    def gate(toxe, extra, vg, vd, sweep, x):
        points = program.sweep(f"VG g 0 {vg}\nVD d 0 {vd}\nM1 d g 0 0 N W=10u L=1u\n"
                               f".model N {THIN4.format(toxe=toxe, extra=extra)}\n"
                               f".options GMIN=1e-20 ABSTOL=1e-18 RELTOL=1e-6\n.dc {sweep}", x, "i(vg)")
        return [(v, abs(i)) for v, i in points]

    s.text(74, 24, t("Over the gate voltage, V(d) = 0", "ゲート電圧に対して、V(d) = 0"), size=14, weight="bold")
    s.text(74, 42, "IGCMOD=1 IGBMOD=1", size=12.5, fill=MUTED)
    p = Plot(s, 74, 62, 334, 262, (-1.2, 1.2), (1e-18, 1e-4), ylog=True, ytitle_dx=52)
    p.frame([(-1.2 + 0.4 * i, minus(f"{-1.2 + 0.4 * i:.1f}")) for i in range(7)], decades(-18, -4, 2), "V(g) [V]",
            t("size of the gate current [A]", "ゲート電流の大きさ [A]"))
    for toxe, color in (("1.5n", C_BE), ("2n", C_TRAP), ("3n", C_TRB)):
        points = gate(toxe, " IGCMOD=1 IGBMOD=1", 0, 0, "VG -1.2 1.2 0.02", "vg")
        # The size of a current that passes through 0 at V(g) = 0
        for side in ([q for q in points if q[0] < -1e-9], [q for q in points if q[0] > 1e-9]):
            p.curve([(v, i) for v, i in side if i > 1e-18], color)
        label(p, 1.2, at(points, 1.2), minus(f"{toxe[:-1]} nm"), dx=-6, dy=-8, anchor="end")
        facts.append(f"device-bsim4-tunnelling: TOXE={toxe}: {at(points, 1.2):.4g} A at VG = 1.2 V, "
                     f"{at(points, -1.2):.4g} A at -1.2 V")

    s.text(500, 24, t("Over the drain voltage, V(g) = 1.2 V", "ドレイン電圧に対して、V(g) = 1.2 V"), size=14, weight="bold")
    s.text(500, 42, "IGCMOD=1, TOXE=1.5n", size=12.5, fill=MUTED)
    p = Plot(s, 500, 62, 334, 262, (0, 1.2), (1e-9, 1e-5), ylog=True, ytitle_dx=48)
    p.frame([(0.2 * i, f"{0.2 * i:.1f}") for i in range(7)], decades(-9, -5), "V(d) [V]",
            t("gate current [A]", "ゲート電流 [A]"))
    for name, extra, color in (("PIGCD = 1", " PIGCD=1", C_TRAP),
                               (t("PIGCD not given", "PIGCD の指定なし"), "", C_BE)):
        points = gate("1.5n", " IGCMOD=1" + extra, 1.2, 0, "VD 0 1.2 0.01", "vd")
        p.curve(points, color)
        label(p, 1.2, at(points, 1.2), name, dx=-6, dy=-10, anchor="end")
        facts.append(f"device-bsim4-tunnelling: {extra or 'no PIGCD'}: "
                     + ", ".join(f"{at(points, v):.4g} A at VD = {v}" for v in (0, 0.05, 1.2)))
    s.text(74, 382, t("W = 10 µm, L = 1 µm, 27 °C. The card, with the parameters named above:",
                      "W = 10 µm、L = 1 µm、27 °C。上に挙げたパラメーターのほかは、次のカード："), size=12.5, fill=MUTED)
    s.text(74, 402, ".model N " + THIN4.format(toxe="…", extra=""), size=12, fill=MUTED)
    save(s, out, "device-bsim4-tunnelling", ja)


def mos_temperature(out, ja, program, facts):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    s = Svg(860, 402, t("A MOSFET at three temperatures", "三つの温度での MOSFET"),
            t("Drain current of the BSIM4 transistor over the gate voltage at minus 40, 27 and 125 degrees C. Left, linear: "
              "the hot transistor turns on earlier and carries less at a high gate voltage, so the curves cross. Right, "
              "logarithmic: below the threshold the hot transistor leaks far more.",
              "BSIM4 のトランジスタの −40、27、125 °C でのドレイン電流。左（線形）：熱いトランジスタは早く導通し、ゲート電圧が"
              "高いところでは電流が少ないので、曲線が交差する。右（対数）：しきい値より下では、熱いトランジスタのリークがずっと多い。"))
    p = Plot(s, 74, 58, 334, 272, (0, 1.8), (0, 6), ytitle_dx=44)
    p.frame([(k * 0.3, f"{k * 0.3:.1f}") for k in range(7)], [(k, str(k)) for k in range(7)], "V(g) [V]",
            t("drain current [mA]", "ドレイン電流 [mA]"))
    q = Plot(s, 500, 58, 334, 272, (0, 1.8), (1e-12, 0.1), ylog=True, ytitle_dx=52)
    q.frame([(k * 0.3, f"{k * 0.3:.1f}") for k in range(7)], decades(-12, 0, 2)[:-1] + [(0.1, power(-1))], "V(g) [V]",
            t("drain current [A]", "ドレイン電流 [A]"))
    curves = {}
    for temp, color in (COLD, ROOM, HOT):
        curves[temp] = program.sweep(f"VG g 0 0\nVD d 0 1.8\nM1 d g 0 0 N W=10u L=0.25u\n.model N {MOS4}\n"
                                     f".options TEMP={temp}\n.dc VG 0 1.8 0.01", "vg", "i(vd)")
        p.curve([(v, i * 1e3) for v, i in curves[temp]], color)
        q.curve(curves[temp], color)
        if not ja:
            facts.append(f"device-mos-temperature: {temp} C: {at(curves[temp], 0.2):.3g} A at 0.2 V, "
                         f"{at(curves[temp], 1.8) * 1e3:.3f} mA at 1.8 V")
    cross = next(v for (v, cold), (_, hot) in zip(curves[-40], curves[125]) if v > 0.3 and cold > hot)
    s.line(p.X(cross), p.Y(at(curves[27], cross) * 1e3), p.X(cross), p.Y(2.4), stroke=RULE, dash="3 3")
    s.text(p.X(cross), p.Y(2.4) - 8, t(f"they cross near {cross:.2f} V", f"{cross:.2f} V 付近で交差"), size=12, anchor="middle")
    s.text(74, 24, t("Linear scale", "線形の目盛り"), size=14, weight="bold")
    s.text(500, 24, t("Logarithmic scale", "対数の目盛り"), size=14, weight="bold")
    s.legend(74, 44, [(f"{minus(str(c[0]))} °C", c[1], None) for c in (COLD, ROOM, HOT)], gap=26)
    s.text(500, 44, t("the same three runs", "同じ三つの計算結果"), size=12.5, fill=MUTED)
    s.text(74, 388, t("The BSIM4 card of the comparison of levels, W = 10 µm, L = 0.25 µm, V(d) = 1.8 V.",
                      "レベルの比較と同じ BSIM4 のカード。W = 10 µm、L = 0.25 µm、V(d) = 1.8 V。"), size=12.5, fill=MUTED)
    save(s, out, "device-mos-temperature", ja)
    if not ja:
        facts.append(f"device-mos-temperature: -40 C passes 125 C at VG = {cross:.2f} V")


def mos_noise(out, ja, program, facts):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)

    def density(kf):
        rows = program.table("VDD vdd 0 1.8\nVIN g 0 DC 1 AC 1\nRD vdd d 10k\nM1 d g 0 0 N W=10u L=1u\n"
                             f".model N NMOS(LEVEL=1 VTO=0.7 KP=100u LAMBDA=0.05 TOX=10n KF={kf} AF=1)\n"
                             ".noise v(d) VIN dec 10 10 100meg", "Noise Analysis")
        return [(row[0], row[2] * 1e9) for row in rows]

    both, thermal = density("3e-25"), density("0")
    flicker = [(a, math.sqrt(max(b * b - c * c, 0))) for (a, b), (_, c) in zip(both, thermal)]
    corner = next(a for (a, x), (_, c) in zip(flicker, thermal) if x < c)
    s = Svg(720, 414, t("Input-referred noise of a MOSFET amplifier", "MOSFET 増幅器の入力換算雑音"),
            t("Input-referred noise density over frequency, on logarithmic scales. At low frequency the flicker noise of KF "
              "falls as one over the square root of the frequency; above the corner the thermal noise of the channel and "
              "of the drain resistor stays constant.",
              "周波数に対する入力換算雑音の密度（両対数）。低い周波数では KF のフリッカー雑音が周波数の平方根に反比例して下がり、"
              "境目より上では、チャネルとドレイン抵抗の熱雑音が一定に残る。"))
    p = Plot(s, 82, 58, 600, 262, (10, 1e8), (1, 1e4), xlog=True, ylog=True, ytitle_dx=54)
    p.frame([(10.0 ** k, label_) for k, label_ in zip(range(1, 9), ("10", "100", "1k", "10k", "100k", "1M", "10M", "100M"))],
            [(10.0 ** k, f"{10 ** k:,}") for k in range(5)], t("frequency [Hz]", "周波数 [Hz]"), "[nV/√Hz]")
    p.curve([(a, b) for a, b in flicker if b > 1], C_TRAP, dash="6 4")
    p.curve(thermal, C_TRB, dash="6 4")
    p.curve(both, C_BE)
    s.line(p.X(corner), p.y + 40, p.X(corner), p.y + p.h, stroke=RULE, dash="3 3")
    s.text(p.X(corner), p.y + 32, t("corner", "境目") + f" ≈ {corner / 1e3:.0f} kHz", size=12, anchor="middle")
    s.text(82, 24, t("Common-source stage, LEVEL=1 with KF = 3e-25", "ソース接地の 1 段、LEVEL=1、KF = 3e-25"), size=14, weight="bold")
    s.legend(82, 44, [(t("total", "合計"), C_BE, None), (t("flicker (1/f)", "フリッカー（1/f）"), C_TRAP, "6 4"),
                      (t("thermal, KF = 0", "熱雑音（KF = 0）"), C_TRB, "6 4")], gap=44 if ja else 24)
    s.text(82, 378, t("The stage of examples/mos_amplifier.sp without its load capacitor.",
                      "examples/mos_amplifier.sp の回路から負荷容量を除いたもの。"), size=12.5, fill=MUTED)
    s.text(82, 398, t("The flicker curve is the difference of two runs, with KF and without it.",
                      "フリッカーの曲線は、KF ありとなしの二つの計算の差。"), size=12.5, fill=MUTED)
    save(s, out, "device-mos-noise", ja)
    if not ja:
        facts.append(f"device-mos-noise: {both[0][1]:.4g} nV/sqrt(Hz) at 10 Hz, thermal {thermal[0][1]:.4f}, corner {corner:.4g} Hz")


def jfet_mesfet(out, ja, program, facts):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    s = Svg(860, 408, t("Output curves of a JFET and of a MESFET", "JFET と MESFET の出力特性"),
            t("Drain current over the drain voltage for four gate voltages, with VTO = minus 2 V and BETA = 1 mA per square "
              "volt for both. The JFET leaves its linear region at V(gs) minus VTO, which moves with the gate; the "
              "MESFET of Statz saturates at 3 / ALPHA = 1.5 V for every gate voltage.",
              "四つのゲート電圧での、ドレイン電圧に対するドレイン電流。どちらも VTO = −2 V、BETA = 1 mA/V²。JFET は V(gs) − VTO で"
              "線形領域を出るので、その点はゲート電圧とともに動く。Statz の MESFET は、どのゲート電圧でも 3/ALPHA = 1.5 V で飽和する。"))
    for x, title, note, line, card in (
            (74, "JFET (J)", t("saturates at V(g) − VTO", "V(g) − VTO で飽和"), "J1 d g 0 N", NJF),
            (500, "MESFET (Z, Statz)", t("saturates at 3 / ALPHA = 1.5 V", "3/ALPHA = 1.5 V で飽和"), "Z1 d g 0 N", NMF)):
        p = Plot(s, x, 58, 300, 256, (0, 5), (0, 5), ytitle_dx=40)
        p.frame([(k, str(k)) for k in range(6)], [(k, str(k)) for k in range(6)], "V(d) [V]",
                t("drain current [mA]", "ドレイン電流 [mA]"))
        knees = []
        for gate in (0.0, -0.5, -1.0, -1.5):
            curve = program.sweep(f"VG g 0 {gate}\nVD d 0 0\n{line}\n.model N {card}\n.dc VD 0 5 0.05", "vd", "i(vd)")
            p.curve([(v, i * 1e3) for v, i in curve], C_BE)
            label(p, 5, curve[-1][1] * 1e3, minus(f"{gate:g} V"), dx=6, dy=4)
            knee = gate + 2 if x == 74 else 1.5
            knees.append((knee, at(curve, knee) * 1e3))
            if not ja:
                facts.append(f"device-jfet-mesfet: {title} VG={gate}: {at(curve, 5) * 1e3:.4f} mA at 5 V, "
                             f"knee {knees[-1][1]:.4f} mA at {knee} V")
        p.dots(knees, C_TRAP)
        s.text(x, 24, title, size=14, weight="bold")
        s.dot(x + 6, 40, C_TRAP)
        s.text(x + 18, 44, note, size=12.5)
    s.text(74, 376, f".model N {NJF}", size=12, fill=MUTED)
    s.text(74, 394, f".model N {NMF}", size=12, fill=MUTED)
    save(s, out, "device-jfet-mesfet", ja)


def switching(out, ja, program, facts):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    s = Svg(860, 408, t("SCR phase control and the turn-off of an IGBT", "SCR の位相制御と、IGBT のターンオフ"),
            t("Left: a sine of 20 V at 50 Hz drives a load through an SCR. The load has no voltage until the gate pulse at "
              "4 ms, then follows the sine less about 1.2 V, and drops to zero when the current falls below the holding "
              "current. Right: after the gate of an IGBT goes low, the collector current decays with the lifetime TAU.",
              "左：50 Hz、振幅 20 V の正弦波が SCR を通して負荷を駆動する。4 ms のゲートパルスまで負荷に電圧は出ず、そのあとは"
              "正弦波から約 1.2 V 低い電圧になり、電流が保持電流を下回るとゼロに戻る。右：IGBT のゲートを下げたあと、コレクタ電流は"
              "寿命 TAU で減っていく。"))
    rows, _ = program.run("scr\nV1 a 0 SIN(0 20 50)\nS1 a k g VBF=400 IGT=5m IH=10m RON=0.05 VTM=1.2 VGT=0.8\nRL k 0 20\n"
                          "IG k g PULSE(0 20m 4m 1u 1u 200u 20m)\nRG g k 1k\n.tran 20u 40m\n.end\n")
    p = Plot(s, 74, 58, 334, 256, (0, 40), (-22, 22), ytitle_dx=44)
    p.frame([(k, str(k)) for k in range(0, 41, 10)], [(k, minus(str(k))) for k in range(-20, 21, 10)],
            t("time [ms]", "時刻 [ms]"), "[V]", zero=0)
    p.curve([(r["time"] * 1e3, r["v(a)"]) for r in rows], C_REF, width=1.5)
    p.curve([(r["time"] * 1e3, r["v(k)"]) for r in rows], C_BE)
    for ms in (4, 24):
        s.line(p.X(ms), p.Y(-6), p.X(ms), p.Y(-1), stroke=AXIS, width=2)
        s.text(p.X(ms), p.Y(-6) + 15, t("gate", "ゲート"), size=12, anchor="middle")
    s.text(74, 24, t("SCR (S): conduction starts at the gate pulse", "SCR（S）：ゲートパルスで導通が始まる"), size=14, weight="bold")
    s.legend(74, 44, [(t("source", "電源"), C_REF, None), (t("load, 20 Ω", "負荷（20 Ω）"), C_BE, None)], gap=30)
    if not ja:
        on = next(r for r in rows if r["time"] > 5e-3)
        off = next(r for r in rows if r["time"] > 6e-3 and r["v(k)"] < 0.05)
        facts.append(f"device-switching: SCR load {on['v(k)']:.3f} V with source {on['v(a)']:.3f} V at 5 ms, "
                     f"off at {off['time'] * 1e3:.2f} ms")
    rows, _ = program.run("igbt\nVCC cc 0 300\nRL cc c 30\nVG g0 0 PULSE(15 0 1u 50n 50n 20u 40u)\nRG g0 g 10\nM1 c g 0 IG\n"
                          ".model IG NMOS(LEVEL=21 TAU=1u)\n.tran 10n 7u\n.end\n")
    q = Plot(s, 500, 58, 334, 256, (0, 7), (0, 11), ytitle_dx=44)
    q.frame([(k, str(k)) for k in range(8)], [(k, str(k)) for k in range(0, 11, 2)], t("time [µs]", "時刻 [µs]"),
            t("collector current [A]", "コレクタ電流 [A]"))
    tail = [(r["time"] * 1e6, -r["i(vcc)"]) for r in rows]
    q.curve(tail, C_BE)
    s.line(q.X(1), q.Y(10.6), q.X(1), q.Y(0), stroke=RULE, dash="3 3")
    s.text(q.X(1) + 8, q.Y(10.4), t("gate goes low", "ゲートを下げる"), size=12)
    label(q, 2.6, at(tail, 2.6), "exp(−t / TAU)", dx=10, dy=-6)
    s.text(500, 24, t("IGBT (M, LEVEL=21): a current tail", "IGBT（M、LEVEL=21）：電流の裾"), size=14, weight="bold")
    s.text(500, 44, "TAU = 1 µs", size=12.5, fill=MUTED)
    if not ja:
        facts.append(f"device-switching: IGBT {at(tail, 0.5):.3f} A before, ratio over 1 us {at(tail, 4) / at(tail, 3):.4f}, "
                     f"exp(-1) = {math.exp(-1):.4f}")
    s.text(74, 376, t("SCR: 20 V, 50 Hz, VTM = 1.2 V, IGT = 5 mA, a gate pulse of 20 mA at 4 ms of each period.",
                      "SCR：20 V、50 Hz、VTM = 1.2 V、IGT = 5 mA。各周期の 4 ms に 20 mA のゲートパルス。"), size=12.5, fill=MUTED)
    s.text(74, 396, t("IGBT: 300 V through 30 Ω, a gate of 15 V that goes to 0 at 1 µs through 10 Ω.",
                      "IGBT：300 V、30 Ω。15 V のゲートを 1 µs に 10 Ω を通して 0 へ下げる。"), size=12.5, fill=MUTED)
    save(s, out, "device-switching", ja)


RUNS = [diode, diode_regions, diode_recovery, straight_diode, bipolar_curves, quasi_saturation, power_mosfet, self_heating, mos_levels,
        mos_capacitance, bsim4_effects, gate_tunnelling, mos_temperature, mos_noise, jfet_mesfet, switching]


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--out", type=Path, default=ROOT / "docs" / "figures", help="directory to write to")
    ap.add_argument("--kirimaspice", type=Path, default=ROOT / "build" / "kirimaspice",
                    help="the program, for the figures from runs")
    ap.add_argument("--skip-runs", action="store_true", help="leave out the figures that need a run")
    args = ap.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    if not args.skip_runs and not args.kirimaspice.exists():
        print(f"device_figures: {args.kirimaspice} not found; build it, give --kirimaspice, or pass --skip-runs",
              file=sys.stderr)
        return 1
    program = Program(args.kirimaspice)
    draws = [symbols, copies_and_area] + ([] if args.skip_runs else RUNS)
    facts = []
    for ja in (False, True):
        for draw in draws:
            draw(args.out, ja, program, facts)
    print("\n".join(dict.fromkeys(facts)))
    print(f"device_figures: wrote {2 * len(draws)} figures to {args.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
