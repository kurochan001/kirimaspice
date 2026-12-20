#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Draws the figures of the README, the manuals and the examples.

  tools/guide_figures.py                  # write docs/figures/<name>.svg and <name>.ja.svg
  tools/guide_figures.py --skip-runs      # only the figures that need no run
  tools/guide_figures.py --out <dir>      # write somewhere else

Each figure is written twice, with English and with Japanese text:

  diagrams         overview, netlist-anatomy, params-subckt, op-fallback,
                   documents-map, local-ci
  from runs        rc-step-response, diode-iv and source-waveforms run the
                   program (--kirimaspice, build/kirimaspice by default)

The numbers that the documents quote from the same runs are printed on
standard output. Only the Python standard library is needed. The drawing
helpers and the colours are those of tools/solver_figures.py.
"""

import argparse
import math
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from solver_figures import (ACCENT, AXIS, C_BE, C_REF, C_TRAP, GRID, MUTED, ROOT, RULE, Plot, Svg,  # noqa: E402
                            arrow, esc, linspace, marker, minus)

BLUE_FILL, GREEN_FILL, GREY_FILL, SAND_FILL = "#eff6fa", "#eef6f3", "#f3f6f8", "#fbf8ef"
BLUE_LINE, GREEN_LINE, GREY_LINE, SAND_LINE = "#a7bdc9", "#abc9c0", "#c0c8cd", "#d6cba5"
WARN_FILL, WARN_LINE, WARN = "#f8f0ea", "#d2b39c", "#915328"


def save(svg, out, name, ja):
    svg.save(out / (f"{name}.ja.svg" if ja else f"{name}.svg"))


def card(s, x, y, w, h, title, lines, fill=GREY_FILL, stroke=GREY_LINE, size=12.5, lead=18):
    """A rounded box: a bold title and centred lines below it."""
    s.rect(x, y, w, h, fill=fill, stroke=stroke, width=1.5, rx=8)
    s.text(x + w / 2, y + 23, title, size=14, anchor="middle", weight="bold")
    for i, line in enumerate(lines):
        s.text(x + w / 2, y + 43 + lead * i, line, size=size, anchor="middle")


# ---------------------------------------------------------------------- diagrams


def overview(out, ja):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    s = Svg(880, 452,
            t("What goes into kirimaspice and what comes out", "kirimaspice への入力と、得られる出力"),
            t("A netlist file holds the circuit, the models and the analysis lines. The program kirimaspice parses it, "
              "builds the circuit, and solves the equations with Newton's method and KLU. Results go to standard "
              "output, a SPICE3 raw file, an AC CSV file, an SSF file and a WAV file. Separately, a host program "
              "such as a SystemVerilog simulator drives a fixed-step transient session through the C interface of "
              "the shared library kirimaspice_c, and the host writes the waveform file.",
              "ネットリストには回路、モデル、解析の行がある。プログラム kirimaspice はそれを読み、回路を組み立て、"
              "ニュートン法と KLU で方程式を解く。結果は標準出力、SPICE3 の raw ファイル、AC の CSV、SSF、WAV に出る。"
              "これとは別に、SystemVerilog シミュレータなどのホストは、共有ライブラリ kirimaspice_c の C の"
              "インターフェースで固定ステップの過渡解析のセッションを動かし、波形ファイルはホストが書く。"))
    marker(s, "arrow", AXIS)
    marker(s, "green", ACCENT)
    s.text(20, 28, t("Command line", "コマンドライン"), size=15, weight="bold")
    card(s, 20, 44, 214, 196, t("Netlist", "ネットリスト"),
         [t("elements: R C L V I D Q M …", "素子：R C L V I D Q M …"), ".MODEL  .PARAM  .SUBCKT",
          ".INCLUDE  .LIB", "", t("analyses:", "解析："), ".OP  .DC  .TRAN  .AC  .TF",
          ".SENS  .NOISE  .PZ  .FOUR"], fill=GREY_FILL, stroke=GREY_LINE)
    s.rect(294, 44, 262, 196, fill=BLUE_FILL, stroke=BLUE_LINE, width=1.5, rx=8)
    s.text(425, 68, "kirimaspice", size=15, anchor="middle", weight="bold")
    steps = [(t("parser", "パーサー"), t("reads the netlist", "ネットリストを読む")),
             (t("devices", "素子"), t("stamp the matrix", "行列に書き込む")),
             (t("solver", "ソルバー"), t("Newton's method, KLU", "ニュートン法、KLU")),
             (t("repeat", "繰り返し"), ".TEMP  .STEP PARAM")]
    for i, (name, what) in enumerate(steps):
        y = 82 + 38 * i
        s.rect(308, y, 234, 31, fill="#fff", stroke=BLUE_LINE, rx=6)
        s.text(318, y + 20, name, size=12.5, weight="bold")
        s.text(388, y + 20, what, size=12.5)
    arrow(s, [(236, 142), (290, 142)])
    arrow(s, [(558, 142), (612, 142)])
    s.rect(616, 44, 244, 196, fill=GREEN_FILL, stroke=GREEN_LINE, width=1.5, rx=8)
    s.text(738, 68, t("Results", "結果"), size=14, anchor="middle", weight="bold")
    rows = [(t("standard output", "標準出力"), t("tables, .MEASURE", "値、表、.MEASURE")),
            ("--raw-out", t("SPICE3 raw file", "SPICE3 raw の波形")),
            ("<name>_ac.csv", t("every AC run", "AC 解析で必ず")),
            ("-o", t("SSF waveform", "SSF の波形")),
            ("--wav-out", t("transient as audio", "過渡解析を音声で"))]
    for i, (name, what) in enumerate(rows):
        y = 98 + 30 * i
        s.text(630, y, name, size=12.5, weight="bold")
        s.text(740, y, what, size=12)
    s.line(20, 262, 860, 262, stroke=GRID)
    s.text(20, 290, t("Inside another program", "ほかのプログラムの中で"), size=15, weight="bold")
    card(s, 20, 306, 214, 88, t("Host program", "ホストのプログラム"),
         [t("kirimasim + kirimasim-ams", "kirimasim ＋ kirimasim-ams"), t("or your C / C++ code", "または自分の C / C++")],
         fill=SAND_FILL, stroke=SAND_LINE)
    card(s, 294, 306, 262, 88, "kirimaspice_c",
         [t("C interface: transient.h", "C のインターフェース：transient.h"),
          t("fixed-step transient session", "固定ステップの過渡解析")], fill=BLUE_FILL, stroke=BLUE_LINE)
    arrow(s, [(236, 338), (290, 338)], color=ACCENT, name="green", width=2)
    arrow(s, [(292, 364), (238, 364)], color=ACCENT, name="green", width=2)
    card(s, 616, 306, 244, 88, t("One point at a time", "1 点ずつ進める"),
         ["advance → commit / rollback", t("the host records the waveforms", "波形はホストが記録する")],
         fill=GREEN_FILL, stroke=GREEN_LINE)
    arrow(s, [(558, 350), (612, 350)], color=ACCENT, name="green", width=2)
    s.text(20, 424, t("There is no schematic editor or waveform window: the raw file opens in ngspice, and the Python tools plot it.",
                      "回路図エディタや波形の画面はない。raw ファイルは ngspice で開け、Python のツールで描ける。"),
           size=12.5, fill=MUTED)
    save(s, out, "overview", ja)


def netlist_anatomy(out, ja):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    lines = [
        ([("RC step response", "title")],
         t("title: always the first line, never read as an element", "タイトル：必ず 1 行目。素子としては読まれない")),
        ([("* R1 and C1 give tau = 1 ms", "note")], t("comment: the line starts with *", "コメント：* で始まる行")),
        ([("V1 ", "name"), ("in 0 ", "node"), ("PULSE(0 1 0 1n 1n 1 2)", "value")],
         t("source from node in to ground 0, 0 V to 1 V", "ノード in とグラウンド 0 の間の電源。0 V → 1 V")),
        ([("R1 ", "name"), ("in out ", "node"), ("1k", "value"), ("   ; 1000 ohms", "note")],
         t("1k = 10³; text after ; is a comment", "1k = 10³。; から後ろはコメント")),
        ([("C1 ", "name"), ("out 0 ", "node"), ("1u", "value")],
         t("1u = 10⁻⁶; M is milli, MEG is mega", "1u = 10⁻⁶。M はミリ、メガは MEG")),
        ([(".tran ", "dot"), ("10u 5m", "value")], t("step 10 µs, stop at 5 ms", "10 µs 刻みで 5 ms まで")),
        ([(".measure ", "dot"), ("tran t50 when v(out)=0.5", "value")],
         t("the time at which v(out) reaches 0.5 V", "v(out) が 0.5 V になる時刻")),
        ([(".end", "dot")], t("end of the netlist", "ネットリストの終わり")),
    ]
    ink = {"title": MUTED, "note": MUTED, "name": C_BE, "node": ACCENT, "value": AXIS, "dot": C_TRAP}
    s = Svg(860, 372, t("The parts of a netlist", "ネットリストの各部"),
            t("An annotated netlist of an RC circuit. The first line is the title. A line that starts with an asterisk "
              "is a comment. Element lines give a name, its nodes and a value. Lines that start with a dot are "
              "directives: the transient analysis and a measurement.",
              "RC 回路のネットリストに注釈を付けた図。1 行目はタイトル。アスタリスクで始まる行はコメント。素子の行は"
              "名前、ノード、値を書く。ドットで始まる行はディレクティブで、過渡解析と測定を指定する。"))
    s.rect(20, 20, 374, 292, fill="#f7f9fa", stroke=GREY_LINE, rx=8)
    for i, (parts, note) in enumerate(lines):
        y = 48 + 35 * i
        spans = "".join(
            f'<tspan fill="{ink[kind]}"{" font-weight=" + chr(34) + "bold" + chr(34) if kind in ("name", "dot") else ""}>'
            f"{esc(text)}</tspan>" for text, kind in parts)
        s.add(f'<text x="34" y="{y}" font-size="14" font-family="ui-monospace, Menlo, Consolas, monospace" '
              f'xml:space="preserve">{spans}</text>')
        s.line(398, y - 5, 424, y - 5, stroke=RULE)
        s.text(432, y, note, size=13.5)
    x = 34
    for kind, label in (("name", t("element name", "素子の名前")), ("node", t("nodes", "ノード")),
                        ("dot", t("directive", "ディレクティブ")), ("note", t("title, comments", "タイトルとコメント"))):
        s.rect(x, 336, 12, 12, fill=ink[kind], rx=3)
        s.text(x + 18, 347, label, size=12.5)
        x += 150
    save(s, out, "netlist-anatomy", ja)


def resistor(s, x, y, length, label, value, side="right"):
    """A vertical resistor between (x, y) and (x, y + length)."""
    mid, half = y + length / 2, 22
    s.line(x, y, x, mid - half, width=2)
    s.rect(x - 8, mid - half, 16, 2 * half, fill="#fff", stroke=AXIS, width=2, rx=2)
    s.line(x, mid + half, x, y + length, width=2)
    dx, anchor = (16, "start") if side == "right" else (-16, "end")
    s.text(x + dx, mid - 2, label, weight="bold", anchor=anchor)
    s.text(x + dx, mid + 15, value, anchor=anchor)


def ground(s, x, y):
    for i, w in enumerate((12, 8, 4)):
        s.line(x - w, y + 5 * i, x + w, y + 5 * i, width=2)


def params_subckt(out, ja):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    s = Svg(760, 356, t("The circuit of examples/params_subckt.sp", "examples/params_subckt.sp の回路"),
            t("V1 gives 2 V at node in, from VH = HALF(VIN). R1 of 1 kilohm and R2 of 2 kilohms divide it, so out is "
              "1.33333 V. The subcircuit instance X1 of DIV divides the same node with 3 kilohms and 1 kilohm, so xout "
              "is 0.5 V. The 3 kilohms come from RTOP=3k on the X1 line instead of the default of 1 kilohm.",
              "V1 はノード in に 2 V を与える（VH = HALF(VIN)）。1 kΩ の R1 と 2 kΩ の R2 で分圧し、out は 1.33333 V。"
              "DIV のインスタンス X1 は同じノードを 3 kΩ と 1 kΩ で分圧し、xout は 0.5 V。3 kΩ は既定の 1 kΩ の代わりに "
              "X1 の行の RTOP=3k で決まる。"))
    top, bottom, left = 70, 290, 116
    s.line(left, top, 560, top, width=2)
    s.line(left, bottom, 560, bottom, width=2)
    # V1
    s.line(left, top, left, 158, width=2)
    s.add(f'<circle cx="{left}" cy="180" r="22" fill="#fff" stroke="{AXIS}" stroke-width="2"/>')
    s.text(left, 176, "+", size=15, anchor="middle")
    s.text(left, 195, "−", size=15, anchor="middle")
    s.line(left, 202, left, bottom, width=2)
    s.text(left - 30, 174, "V1", anchor="end", weight="bold")
    s.text(left - 30, 191, "{VH} = 2 V", anchor="end", size=12)
    # R1, R2
    resistor(s, 270, top, 110, "R1", "1k")
    resistor(s, 270, 180, 110, "R2", "{RLOAD} = 2k")
    s.dot(270, 180, C_BE, r=5)
    s.line(270, 180, 226, 180, width=2)
    s.text(220, 176, "out", anchor="end", weight="bold", fill=C_BE)
    s.text(220, 193, "1.33333 V", anchor="end")
    # X1
    s.rect(440, 44, 246, 272, fill=GREEN_FILL, stroke=ACCENT, width=1.5, rx=10, extra=' stroke-dasharray="6 4"')
    s.line(440, top, 560, top, width=2)
    s.line(440, bottom, 560, bottom, width=2)
    s.text(676, 64, "X1 : DIV", anchor="end", weight="bold", fill=ACCENT)
    resistor(s, 560, top, 110, "X1.R1", "{RTOP} = 3k")
    resistor(s, 560, 180, 110, "X1.R2", "1k")
    s.dot(560, 180, C_BE, r=5)
    s.line(560, 180, 516, 180, width=2)
    s.text(510, 176, "xout", anchor="end", weight="bold", fill=C_BE)
    s.text(510, 193, "0.5 V", anchor="end")
    s.text(180, 60, "in  2 V", weight="bold", fill=C_BE, anchor="middle")
    s.dot(270, top, AXIS, r=4)
    s.dot(270, bottom, AXIS, r=4)
    s.line(180, bottom, 180, bottom + 12, width=2)
    ground(s, 180, bottom + 12)
    s.text(20, 344, t("{…} is an expression. RTOP=3k on the X1 line replaces the default RTOP=1k of the .SUBCKT line.",
                      "{…} は式。X1 の行の RTOP=3k が、.SUBCKT の行の既定値 RTOP=1k を置き換える。"), size=12.5, fill=MUTED)
    save(s, out, "params-subckt", ja)


def op_fallback(out, ja):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    s = Svg(880, 336, t("How the program looks for an operating point", "動作点を求める順序"),
            t("Newton's method is tried first. If it fails, Gmin stepping, then source stepping, and then Gmin stepping "
              "by decades from 10 mS are tried; the last one is left out when the matrix is singular. The first that "
              "converges gives the operating point. If none does, the analysis fails with exit code 1. "
              "OP_FALLBACK=0 stops after Newton's method.",
              "まずニュートン法で解く。収束しなければ Gmin ステッピング、ソースステッピング、10 mS から 1 桁ずつ下げる "
              "Gmin ステッピングを順に試す。行列が特異なときは最後の方法を試さない。どれかが収束すれば動作点になり、"
              "すべて失敗すると終了コード 1 になる。OP_FALLBACK=0 ではニュートン法だけで止まる。"))
    marker(s, "ok", ACCENT)
    marker(s, "ng", WARN)
    cards = [
        (t("1 Newton's method", "1 ニュートン法"),
         [t("from 0 V or .NODESET", "0 V か .NODESET から"), t("ITL1 = 100 iterations", "ITL1 = 100 回まで")]),
        (t("2 Gmin stepping", "2 Gmin ステッピング"),
         [t("a conductance to ground,", "対地コンダクタンスを"), t("1 µS down to 1 pS, then none", "1 µS → 1 pS → なし")]),
        (t("3 Source stepping", "3 ソースステッピング"),
         [t("all sources from 1 %", "全電源を 1 % から"), t("up to their full value", "本来の値まで上げる")]),
        (t("4 Gmin by decades", "4 1 桁ずつの Gmin"),
         [t("starts at 10 mS", "10 mS から始める"), t("not for a singular matrix", "特異な行列では試さない")]),
    ]
    xs = [20, 240, 460, 680]
    for x, (title, lines) in zip(xs, cards):
        card(s, x, 60, 180, 88, title, lines, fill=BLUE_FILL, stroke=BLUE_LINE, size=12)
    for x in xs[:-1]:
        arrow(s, [(x + 182, 104), (x + 217, 104)], color=WARN, name="ng", width=2)
        s.text(x + 199, 94, t("fails", "失敗"), size=11.5, anchor="middle", fill=WARN)
    s.rect(20, 226, 620, 46, fill=GREEN_FILL, stroke=GREEN_LINE, width=1.5, rx=8)
    s.text(330, 254, t("operating point found: the analysis goes on", "動作点が求まり、解析が続く"), size=14, anchor="middle",
           weight="bold")
    s.rect(680, 226, 180, 46, fill=WARN_FILL, stroke=WARN_LINE, width=1.5, rx=8)
    s.text(770, 254, t("error, exit code 1", "エラー、終了コード 1"), size=13.5, anchor="middle", weight="bold")
    for x in xs[:-1]:
        arrow(s, [(x + 90, 150), (x + 90, 222)], color=ACCENT, name="ok", width=2)
    s.text(118, 190, t("converged", "収束"), size=12, fill=ACCENT)
    arrow(s, [(720, 150), (720, 188), (610, 188), (610, 222)], color=ACCENT, name="ok", width=2)
    arrow(s, [(810, 150), (810, 222)], color=WARN, name="ng", width=2)
    s.text(818, 190, t("fails", "失敗"), size=12, fill=WARN)
    s.text(20, 34, t("Steps 2 to 4 run only after a failure, each named in a warning. OP_FALLBACK=0 leaves them out.",
                     "2 から 4 は失敗したときだけ動き、それぞれ警告に出る。OP_FALLBACK=0 で省ける。"), size=12.5, fill=MUTED)
    s.text(20, 308, t("A node without a DC path to ground makes the matrix singular, and no step here mends that: add the path.",
                      "グラウンドへの直流の経路がないノードがあると行列は特異になり、どの段階でも直らない。経路を足す。"),
           size=12.5, fill=MUTED)
    save(s, out, "op-fallback", ja)


def documents_map(out, ja):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    s = Svg(880, 388, t("Which document to read next", "次に読む文書"),
            t("Three paths start at the README. To use the program: Examples, User Manual, Reference Manual and FAQ. To "
              "come from ngspice: Moving from ngspice and the netlist conventions. To understand how it works: How the "
              "circuit solver works, Transient analysis and Architecture. To connect it: Mixed-signal simulation. To "
              "change it: Development and CLAUDE.md. The Glossary and Known issues serve every path.",
              "README から道が分かれる。使う：例題、ユーザーマニュアル、リファレンスマニュアル、FAQ。ngspice から移る：移行の"
              "手引きとネットリストの決まり。仕組みを知る：回路方程式の解き方、過渡解析、設計。つなぐ：デジタル・アナログ混在。"
              "変える：開発と CLAUDE.md。用語集と既知の問題はどの道でも使う。"))
    marker(s, "arrow", AXIS)
    lanes = [
        (t("Use it", "使う"), BLUE_FILL, BLUE_LINE,
         [(t("Examples", "例題"), t("run six netlists", "六つの回路を動かす")),
          (t("User Manual", "ユーザーマニュアル"), t("write and run", "書いて実行する")),
          (t("Reference Manual", "リファレンス"), t("look up syntax", "文法を引く"))]),
        (t("Come from ngspice", "ngspice から"), SAND_FILL, SAND_LINE,
         [(t("Moving from ngspice", "ngspice からの移行"), t("checklist", "確認項目")),
          (t("Netlist conventions", "ネットリストの決まり"), t("six rules", "六つの決まり")),
          (t("Known issues", "既知の問題"), t("differences measured", "測った違い"))]),
        (t("Understand it", "仕組みを知る"), GREEN_FILL, GREEN_LINE,
         [(t("How the solver works", "回路方程式の解き方"), t("one RC circuit", "RC 回路を追う")),
          (t("Transient analysis", "過渡解析"), t("steps and accuracy", "刻みと精度")),
          (t("Architecture", "設計"), t("the code", "コードの構成"))]),
        (t("Connect or change it", "つなぐ・変える"), GREY_FILL, GREY_LINE,
         [(t("Mixed-signal", "混在シミュレーション"), t("with kirimasim", "kirimasim とつなぐ")),
          (t("Development", "開発"), t("build, test, push", "ビルドとテスト")),
          ("CLAUDE.md", t("the rules", "決まり"))]),
    ]
    s.rect(20, 34, 96, 292, fill="#fff", stroke=AXIS, width=1.5, rx=8)
    s.text(68, 176, "README", size=15, anchor="middle", weight="bold")
    s.text(68, 196, t("status", "現状"), size=12, anchor="middle", fill=MUTED)
    for i, (name, fill, line, docs) in enumerate(lanes):
        y = 34 + 76 * i
        arrow(s, [(118, y + 32), (150, y + 32)])
        s.text(158, y + 37, name, size=13.5, weight="bold")
        for j, (title, what) in enumerate(docs):
            x = 318 + 186 * j
            s.rect(x, y, 168, 64, fill=fill, stroke=line, width=1.5, rx=8)
            s.text(x + 84, y + 28, title, size=13, anchor="middle", weight="bold")
            s.text(x + 84, y + 48, what, size=12, anchor="middle", fill=MUTED)
            if j:
                arrow(s, [(x - 17, y + 32), (x - 2, y + 32)])
    s.text(20, 362, t("On every path: the Glossary for terms, the FAQ for common questions, Known issues before you rely on a result.",
                      "どの道でも：用語は用語集、よくある質問は FAQ、結果に頼る前に既知の問題を確かめる。"), size=12.5, fill=MUTED)
    save(s, out, "documents-map", ja)


def local_ci(out, ja):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    s = Svg(880, 372, t("What tools/local_ci.py checks and where it runs", "tools/local_ci.py が調べることと動く場所"),
            t("Five steps run in order: configure and build, CTest, comparison of the failures with "
              "tests/known_failures.txt, check_banned.py and check_spdx.py. The same script runs on your machine before a "
              "push, in CI with GCC and with Clang after a push to main, and in the nightly jobs with AddressSanitizer "
              "and with ngspice installed. CI also scans the whole history.",
              "構成とビルド、CTest、失敗と tests/known_failures.txt の照合、check_banned.py、check_spdx.py の五段階を"
              "順に行う。同じスクリプトが、push の前に手元で、main への push の後に CI の GCC と Clang で、Nightly の "
              "AddressSanitizer と ngspice を入れたジョブで動く。CI は履歴全体も調べる。"))
    marker(s, "arrow", AXIS)
    s.text(20, 30, "python3 tools/local_ci.py", size=15, weight="bold")
    steps = [(t("Build", "ビルド"), [t("CMake, Ninja", "CMake、Ninja"), "Release"]),
             (t("Test", "テスト"), ["ctest", t("every case", "全件")]),
             (t("Compare", "照合"), ["known_failures.txt", t("new failure: stop", "新しい失敗は不合格")]),
             ("check_banned.py", [t("paths, e-mail,", "パス、メール、"), t("foundry names", "ファウンドリ名")]),
             ("check_spdx.py", [t("license header", "ライセンスの行"), t("of every file", "を全ファイルで")])]
    for i, (title, lines) in enumerate(steps):
        x = 20 + 172 * i
        card(s, x, 46, 152, 88, title, lines, fill=BLUE_FILL, stroke=BLUE_LINE, size=12)
        if i:
            arrow(s, [(x - 18, 90), (x - 3, 90)])
    s.line(20, 160, 860, 160, stroke=GRID)
    s.text(20, 188, t("Where the same script runs", "同じスクリプトが動く場所"), size=15, weight="bold")
    places = [(t("Your machine", "手元"), [t("before a push", "push の前"), t("--history: every commit", "--history で全コミット")],
               SAND_FILL, SAND_LINE),
              ("CI", [t("after a push to main", "main への push の後"), t("GCC and Clang, a history scan", "GCC と Clang、履歴の検査")],
               GREEN_FILL, GREEN_LINE),
              ("Nightly", [t("18:17 UTC every day", "毎日 18:17 UTC"), t("ASan · with ngspice", "ASan・ngspice あり")],
               GREEN_FILL, GREEN_LINE)]
    for i, (title, lines, fill, line) in enumerate(places):
        card(s, 20 + 286 * i, 204, 268, 88, title, lines, fill=fill, stroke=line, size=12.5)
    s.text(20, 326, t("A test that skips itself is counted and does not fail the run. Without ngspice, one comparison is skipped.",
                      "自分でスキップしたテストは数えるだけで不合格にしない。ngspice がなければ比較の 1 件をスキップする。"),
           size=12.5, fill=MUTED)
    s.text(20, 348, t("Logs are in build/local-ci/. Attach the summary that the script prints when you report a change.",
                      "ログは build/local-ci/ にある。変更を報告するときは、最後に出る要約を添える。"), size=12.5, fill=MUTED)
    save(s, out, "local-ci", ja)


# ---------------------------------------------------------------------- figures from runs


def rc_step_response(out, ja, session, facts):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    r = session.run_file(ROOT / "examples" / "rc_step.sp")
    time, vout = r.series("time"), r.series("v(out)")
    at = min(range(len(time)), key=lambda k: abs(time[k] - 1e-3))
    s = Svg(680, 372, t("RC step response", "RC のステップ応答"),
            t(f"Output voltage over 5 ms for a 0 to 1 V step into 1 kilohm and 1 microfarad. The program's points lie on "
              f"the curve 1 - exp(-t/RC). At 1 ms the voltage is {vout[at]:.6f} V and at 5 ms {vout[-1]:.4f} V.",
              f"1 kΩ と 1 µF に 0 V から 1 V のステップを加えたときの 5 ms までの出力電圧。プログラムの点は "
              f"1 − exp(−t/RC) の曲線に乗る。1 ms で {vout[at]:.6f} V、5 ms で {vout[-1]:.4f} V。"))
    p = Plot(s, 72, 52, 580, 248, (0, 5), (0, 1.05))
    p.frame([(k, str(k)) for k in range(6)], [(k / 5, f"{k / 5:.1f}") for k in range(6)],
            t("time [ms]", "時刻 [ms]"), "v(out) [V]")
    s.line(p.X(1), p.Y(vout[at]), p.X(1), p.Y(0), stroke=RULE, dash="4 3")
    s.line(p.X(0), p.Y(vout[at]), p.X(1), p.Y(vout[at]), stroke=RULE, dash="4 3")
    p.curve([(x, 1 - math.exp(-x)) for x in linspace(0, 5, 200)], C_REF, width=2)
    shown = [(time[k] * 1e3, vout[k]) for k in range(len(time))
             if abs(time[k] * 4e3 - round(time[k] * 4e3)) < 1e-6]
    p.dots(shown, C_BE, r=4)
    s.text(p.X(1) + 12, p.Y(vout[at]) + 22, f"{vout[at]:.6f} V", weight="bold")
    s.text(p.X(1) + 12, p.Y(vout[at]) + 40, t("at t = RC = 1 ms", "t = RC = 1 ms のとき"), size=12, fill=MUTED)
    s.line(88, 28, 114, 28, stroke=C_REF, width=2)
    s.text(120, 32, t("analytic: 1 − exp(−t/RC)", "解析解：1 − exp(−t/RC)"), size=12.5)
    s.dot(330, 28, C_BE, r=4)
    s.text(340, 32, t("kirimaspice, every 25th point", "kirimaspice（25 点ごと）"), size=12.5)
    save(s, out, "rc-step-response", ja)
    if not ja:
        facts.append(f"rc_step: {len(time)} points, v(out) = {vout[at]:.7f} V at 1 ms, {vout[-1]:.6f} V at 5 ms")


def diode_iv(out, ja, session, facts):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    r = session.run_file(ROOT / "examples" / "diode_iv.sp")
    volts, amps = r.series("v1"), [-i for i in r.series("i(v1)")]
    vt = 1.380649e-23 * 300.15 / 1.602176634e-19
    junction = lambda v: 1e-14 * math.expm1(v / vt)
    s = Svg(680, 412, t("Diode current over its voltage", "ダイオードの電圧と電流"),
            t("Current of a diode with IS = 1e-14 A and N = 1 at 27 degrees C on a logarithmic scale from 1e-14 A to 1 A, "
              "for 0.05 to 0.8 V. The points of the sweep lie on IS (exp(V/VT) - 1) + GMIN V. Above 0.2 V the current "
              "rises by a decade every 59.6 mV; below 0.1 V the GMIN shunt of 1 pS carries about as much as the junction.",
              "IS = 1e-14 A、N = 1、27 °C のダイオードの電流を、0.05〜0.8 V について 1e-14 A から 1 A の対数目盛りで描く。"
              "スイープの点は IS (exp(V/VT) − 1) + GMIN V に乗る。0.2 V より上では 59.6 mV ごとに 1 桁増え、0.1 V より下では "
              "1 pS の GMIN が接合と同じくらいの電流を流す。"))
    p = Plot(s, 82, 52, 566, 284, (0, 0.8), (1e-14, 1), ylog=True, ytitle_dx=58)
    sup = str.maketrans("-0123456789", "⁻⁰¹²³⁴⁵⁶⁷⁸⁹")
    p.frame([(k / 10, f"{k / 10:.1f}") for k in range(9)],
            [(10.0 ** k, "1" if k == 0 else "10" + str(k).translate(sup)) for k in range(-14, 1, 2)],
            t("diode voltage [V]", "ダイオードの電圧 [V]"), t("current [A]", "電流 [A]"))
    xs = linspace(0.012, 0.8, 300)
    p.curve([(v, 1e-12 * v) for v in xs], C_TRAP, dash="6 4", width=2)
    p.curve([(v, junction(v) + 1e-12 * v) for v in xs], C_REF, width=2)
    p.dots([(v, i) for v, i in zip(volts, amps) if v > 1e-6], C_BE, r=4)
    x0, x1, y0 = 0.45, 0.45 + math.log(10) * vt, junction(0.45)
    s.path([(p.X(x0), p.Y(y0)), (p.X(x1), p.Y(y0)), (p.X(x1), p.Y(10 * y0))], AXIS, width=1.5)
    s.text(p.X(x1) + 10, p.Y(y0) + 4, t("a decade for every 59.6 mV", "59.6 mV ごとに 1 桁"), size=12.5)
    s.text(p.X(0.8), p.Y(8e-13) + 22, "GMIN·V (1 pS)", size=12.5, anchor="end")
    s.line(96, 28, 122, 28, stroke=C_REF, width=2)
    s.text(128, 32, "IS·(exp(V/Vᴛ) − 1) + GMIN·V", size=12.5)
    s.dot(352, 28, C_BE, r=4)
    s.text(362, 32, t("kirimaspice, .DC V1 0 0.8 0.05", "kirimaspice（.DC V1 0 0.8 0.05）"), size=12.5)
    s.text(82, 398, t("Current of the diode, that is −i(v1): the current of a source is positive into its + terminal.",
                      "縦軸はダイオードの電流で、−i(v1) に当たる。電源の電流は + 端子へ流れ込む向きが正。"), size=12, fill=MUTED)
    save(s, out, "diode-iv", ja)
    if not ja:
        worst = max(abs(i / (junction(v) + 1e-12 * v) - 1) for v, i in zip(volts, amps) if v > 1e-6)
        facts.append(f"diode_iv: largest relative difference from the formula {worst:.2e}, "
                     f"one decade per {math.log(10) * vt * 1e3:.2f} mV")


WAVEFORMS = [
    ("SIN", "SIN(0 1 1k 0.5m 400)", 4, (-1, 1), [-1, 0, 1],
     ("starts at TD and decays", "TD から始まり減衰する")),
    ("EXP", "EXP(0 5 1m 0.5m 4m 1m)", 8, (0, 5), [0, 2.5, 5],
     ("rises at TD1, falls at TD2", "TD1 で立ち上がり TD2 で下がる")),
    ("PWL", "PWL(0 0 1m 5 3m 5 4m 2 6m 2)", 8, (0, 5), [0, 2.5, 5],
     ("keeps the last value", "最後の値を保つ")),
    ("SFFM", "SFFM(0 1 3k 4 500)", 4, (-1, 1), [-1, 0, 1],
     ("the frequency swings at FS", "FS の周期で周波数が揺れる")),
]


def source_waveforms(out, ja, session, facts):
    runs = []
    for _, text, stop, *_rest in WAVEFORMS:
        r = session.run_netlist(f"waveform\nV1 a 0 {text}\nR1 a 0 1k\n.tran 5u {stop}m\n.end\n")
        runs.append((r.series("time"), r.series("v(a)")))
    s = Svg(820, 520, "SIN, EXP, PWL, SFFM",
            ("四つの電源の波形。減衰する正弦波、二つの時定数で上がって下がる指数波形、折れ線、周波数変調波。プログラムを"
             "実行した結果を描いた。" if ja else
             "Four source waveforms drawn from runs of the program: a decaying sine that starts after its delay, an "
             "exponential rise and fall, a piecewise linear waveform and a frequency-modulated sine."))
    for k, ((name, text, stop, ylim, yticks, notes), (time, volts)) in enumerate(zip(WAVEFORMS, runs)):
        x, y = 66 + 400 * (k % 2), 62 + 252 * (k // 2)
        span = ylim[1] - ylim[0]
        p = Plot(s, x, y, 326, 148, (0, stop), (ylim[0] - 0.08 * span, ylim[1] + 0.08 * span), ytitle_dx=40)
        ticks = range(0, stop + 1, 1 if stop <= 4 else 2)
        p.frame([(v, str(v)) for v in ticks], [(v, minus(f"{v:g}")) for v in yticks],
                "時刻 [ms]" if ja else "time [ms]", "[V]")
        p.curve([(a * 1e3, b) for a, b in zip(time, volts)], C_BE)
        s.text(x, y - 32, text, size=13.5, weight="bold")
        s.text(x, y - 14, notes[1] if ja else notes[0], size=12, fill=MUTED)
        if not ja:
            facts.append(f"{name}: {text}, {len(time)} points, {min(volts):.4g} to {max(volts):.4g} V")
    save(s, out, "source-waveforms", ja)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--out", type=Path, default=ROOT / "docs" / "figures", help="directory to write to")
    ap.add_argument("--kirimaspice", type=Path, default=ROOT / "build" / "kirimaspice",
                    help="the program, for the figures from runs")
    ap.add_argument("--skip-runs", action="store_true", help="leave out the figures that need a run")
    args = ap.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    facts = []
    diagrams = [overview, netlist_anatomy, params_subckt, op_fallback, documents_map, local_ci]
    plots = [] if args.skip_runs else [rc_step_response, diode_iv, source_waveforms]
    if plots and not args.kirimaspice.exists():
        print(f"guide_figures: {args.kirimaspice} not found; build it, give --kirimaspice, or pass --skip-runs",
              file=sys.stderr)
        return 1
    for ja in (False, True):
        for draw in diagrams:
            draw(args.out, ja)
        if plots:
            from kirimaspice_pyapi import KirimaspiceSession

            session = KirimaspiceSession(args.kirimaspice)
            for draw in plots:
                draw(args.out, ja, session, facts)
    print("\n".join(facts))
    print(f"guide_figures: wrote {2 * (len(diagrams) + len(plots))} figures to {args.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
