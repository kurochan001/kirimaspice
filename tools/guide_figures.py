#!/usr/bin/env python3
# Copyright (c) 2026 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Draws the figures of the README, the manuals and the examples.

  tools/guide_figures.py                  # write docs/figures/<name>.svg and <name>.ja.svg
  tools/guide_figures.py --skip-runs      # only the figures that need no run
  tools/guide_figures.py --out <dir>      # write somewhere else

Each figure is written twice, with English and with Japanese text:

  diagrams         overview, netlist-anatomy, params-subckt, op-fallback,
                   documents-map, transistor-layout, substrate-network,
                   local-ci, history-overview, history-berkeley,
                   history-methods, history-lineage
  from runs        rc-step-response, diode-iv, source-waveforms, random-sources,
                   four-analyses, cmos-inverter, rlc-step, rc-step-param, periodic-rc,
                   square-fourier, rc-noise, tline-reflection, measure-anatomy,
                   monte-carlo, bandgap, bjt-distortion, channel-delay,
                   buck-converter and gm-over-id
                   run the program (--kirimaspice, build/kirimaspice by default)

The numbers that the documents quote from the same runs are printed on
standard output. Only the Python standard library is needed. The drawing
helpers and the colours are those of tools/solver_figures.py.
"""

import argparse
import math
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from device_figures import Program, at  # noqa: E402
from solver_figures import (ACCENT, AXIS, C_BE, C_GEAR, C_REF, C_TRAP, C_TRB, GRID, MUTED, ROOT, RULE, TEXT, Plot, Svg,  # noqa: E402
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
              "output, a SPICE3 raw file, an AC CSV file and a WAV file. Separately, a host program "
              "such as a SystemVerilog simulator drives a fixed-step transient session through the C interface of "
              "the shared library kirimaspice_c, and the host writes the waveform file.",
              "ネットリストには回路、モデル、解析の行がある。プログラム kirimaspice はそれを読み、回路を組み立て、"
              "ニュートン法と KLU で方程式を解く。結果は標準出力、SPICE3 の raw ファイル、AC の CSV、WAV に出る。"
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
            ("-o", t("CSV file base", "CSV 等の基底名")),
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
    s = Svg(980, 336, t("How the program looks for an operating point", "動作点を求める順序"),
            t("Newton's method is tried first. If it fails, Gmin stepping, source stepping, Gmin stepping by decades "
              "from 10 mS and a pseudo-transient are tried in this order; the last two are left out when the matrix is "
              "singular. The first that converges gives the operating point. If none does, the analysis fails with "
              "exit code 1. OP_FALLBACK=0 stops after Newton's method.",
              "まずニュートン法で解く。収束しなければ Gmin ステッピング、ソースステッピング、10 mS から 1 桁ずつ下げる "
              "Gmin ステッピング、疑似過渡を順に試す。行列が特異なときは最後の 2 つを試さない。どれかが収束すれば動作点になり、"
              "すべて失敗すると終了コード 1 になる。OP_FALLBACK=0 ではニュートン法だけで止まる。"))
    marker(s, "ok", ACCENT)
    marker(s, "ng", WARN)
    cards = [
        (t("1 Newton's method", "1 ニュートン法"),
         [t("from 0 V or .NODESET", "0 V か .NODESET から"), t("ITL1 = 100 iterations", "ITL1 = 100 回まで")]),
        (t("2 Gmin stepping", "2 Gmin ステッピング"),
         [t("a conductance to ground,", "対地コンダクタンスを"), t("1 µS to 1 pS, then none", "1 µS → 1 pS → なし")]),
        (t("3 Source stepping", "3 ソースステッピング"),
         [t("all sources from 1 %", "全電源を 1 % から"), t("up to their full value", "本来の値まで上げる")]),
        (t("4 Gmin by decades", "4 1 桁ずつの Gmin"),
         [t("starts at 10 mS, ten times", "10 mS から始めて"), t("less at each step", "1 桁ずつ下げる")]),
        (t("5 Pseudo-transient", "5 疑似過渡"),
         [t("a capacitor at each node,", "全ノードにキャパシタ、"), t("in time until it is at rest", "落ち着くまで時間を進める")]),
    ]
    width, pitch = 166, 193.5
    xs = [20 + pitch * i for i in range(len(cards))]
    for x, (title, lines) in zip(xs, cards):
        card(s, x, 60, width, 88, title, lines, fill=BLUE_FILL, stroke=BLUE_LINE, size=12)
    for x in xs[:-1]:
        arrow(s, [(x + width + 2, 104), (x + pitch - 3, 104)], color=WARN, name="ng", width=2)
        s.text(x + (width + pitch) / 2, 94, t("fails", "失敗"), size=10.5, anchor="middle", fill=WARN)
    last = xs[-1]
    s.rect(20, 226, xs[-2] + width - 20, 46, fill=GREEN_FILL, stroke=GREEN_LINE, width=1.5, rx=8)
    s.text((20 + xs[-2] + width) / 2, 254, t("operating point found: the analysis goes on", "動作点が求まり、解析が続く"), size=14,
           anchor="middle", weight="bold")
    s.rect(last, 226, width, 46, fill=WARN_FILL, stroke=WARN_LINE, width=1.5, rx=8)
    s.text(last + width / 2, 254, t("error, exit code 1", "エラー、終了コード 1"), size=13.5, anchor="middle", weight="bold")
    for x in xs[:-1]:
        arrow(s, [(x + width / 2, 150), (x + width / 2, 222)], color=ACCENT, name="ok", width=2)
    s.text(xs[0] + width / 2 + 8, 190, t("converged", "収束"), size=12, fill=ACCENT)
    arrow(s, [(last + 36, 150), (last + 36, 188), (last - 58, 188), (last - 58, 222)], color=ACCENT, name="ok", width=2)
    arrow(s, [(last + 120, 150), (last + 120, 222)], color=WARN, name="ng", width=2)
    s.text(last + 128, 190, t("fails", "失敗"), size=12, fill=WARN)
    s.text(20, 34, t("Steps 2 to 5 run only after a failure, each named in a warning. OP_FALLBACK=0 leaves them out.",
                     "2 から 5 は失敗したときだけ動き、それぞれ警告に出る。OP_FALLBACK=0 で省ける。"), size=12.5, fill=MUTED)
    s.text(20, 308, t("A node without a DC path to ground makes the matrix singular. No step here mends that, and 4 and 5 are "
                      "left out: add the path.",
                      "グラウンドへの直流の経路がないノードがあると行列は特異になる。どの段階でも直らず、4 と 5 は試さない。経路を足す。"),
           size=12.5, fill=MUTED)
    save(s, out, "op-fallback", ja)


def documents_map(out, ja):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    s = Svg(880, 464, t("Which document to read next", "次に読む文書"),
            t("Five paths start at the README. To use the program: Examples, User Manual and Reference Manual. To come from "
              "ngspice: Moving from ngspice, the netlist conventions and Known issues. To choose a device model: Device "
              "models, the table of what each model includes, and Known issues. To understand how it works: How the circuit "
              "solver works, Transient analysis and Architecture. To connect or change it: Mixed-signal simulation, "
              "Development and CLAUDE.md. The Glossary, the FAQ and Known issues serve every path.",
              "README から五つの道が分かれる。使う：例題、ユーザーマニュアル、リファレンスマニュアル。ngspice から移る：移行の"
              "手引き、ネットリストの決まり、既知の問題。素子モデルを選ぶ：素子モデル、モデルごとの対応表、既知の問題。仕組みを"
              "知る：回路方程式の解き方、過渡解析、設計。つなぐ・変える：デジタル・アナログ混在、開発、CLAUDE.md。用語集、FAQ、"
              "既知の問題はどの道でも使う。"))
    marker(s, "arrow", AXIS)
    lanes = [
        (t("Use it", "使う"), BLUE_FILL, BLUE_LINE,
         [(t("Examples", "例題"), t("run 13 netlists", "13 の回路を動かす")),
          (t("User Manual", "ユーザーマニュアル"), t("write and run", "書いて実行する")),
          (t("Reference Manual", "リファレンス"), t("look up syntax", "文法を引く"))]),
        (t("Come from ngspice", "ngspice から"), SAND_FILL, SAND_LINE,
         [(t("Moving from ngspice", "ngspice からの移行"), t("checklist", "確認項目")),
          (t("Netlist conventions", "ネットリストの決まり"), t("seven rules", "七つの決まり")),
          (t("Known issues", "既知の問題"), t("differences measured", "測った違い"))]),
        (t("Choose a model", "モデルを選ぶ"), WARN_FILL, WARN_LINE,
         [(t("Device models", "素子モデル"), t("curves and cards", "曲線とカード")),
          (t("What each includes", "モデルごとの対応"), t("a table", "一覧表")),
          (t("Known issues", "既知の問題"), t("how far to trust it", "どこまで頼れるか"))]),
        (t("Understand it", "仕組みを知る"), GREEN_FILL, GREEN_LINE,
         [(t("How the solver works", "回路方程式の解き方"), t("one RC circuit", "RC 回路を追う")),
          (t("Transient analysis", "過渡解析"), t("steps and accuracy", "刻みと精度")),
          (t("Architecture", "設計"), t("the code", "コードの構成"))]),
        (t("Connect or change it", "つなぐ・変える"), GREY_FILL, GREY_LINE,
         [(t("Mixed-signal", "混在シミュレーション"), t("with kirimasim", "kirimasim とつなぐ")),
          (t("Development", "開発"), t("build, test, push", "ビルドとテスト")),
          ("CLAUDE.md", t("the rules", "決まり"))]),
    ]
    s.rect(20, 34, 96, 368, fill="#fff", stroke=AXIS, width=1.5, rx=8)
    s.text(68, 214, "README", size=15, anchor="middle", weight="bold")
    s.text(68, 234, t("status", "現状"), size=12, anchor="middle", fill=MUTED)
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
    s.text(20, 438, t("On every path: the Glossary for terms, the FAQ for common questions, Known issues before you rely on a result.",
                      "どの道でも：用語は用語集、よくある質問は FAQ、結果に頼る前に既知の問題を確かめる。"), size=12.5, fill=MUTED)
    save(s, out, "documents-map", ja)


def transistor_layout(out, ja):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    s = Svg(710, 372, t("Distances in the layout of a MOS transistor", "MOS トランジスタのレイアウトの距離"),
            t("Seen from above: a well, in it a diffusion crossed by two gates. SA and SB are the distances from the outer "
              "gates to the ends of the diffusion, SD the distance between the gates, L the length of a gate, W / NF the "
              "width of the diffusion and SC the distance from the end of the channel to the edge of the well.",
              "上から見た図。ウェルの中に拡散領域があり、2 本のゲートが横切っている。SA と SB は両端のゲートから拡散領域の端まで、"
              "SD はゲートの間隔、L はゲートの長さ、W / NF は拡散領域の幅、SC はチャネルの端からウェルの端までの距離。"))

    def span(x1, y1, x2, y2):
        """A dimension line with a tick at each end."""
        s.line(x1, y1, x2, y2, stroke=TEXT, width=1.5)
        for x, y in ((x1, y1), (x2, y2)):
            dx, dy = (0, 5) if y1 == y2 else (5, 0)
            s.line(x - dx, y - dy, x + dx, y + dy, stroke=TEXT, width=1.5)

    left, right, top, bottom = 150, 560, 150, 250  # the diffusion
    s.rect(60, 36, 590, 300, fill=SAND_FILL, stroke=SAND_LINE, width=1.5, rx=4)
    s.text(74, 58, t("well; trench isolation around the diffusion", "ウェル。拡散領域の周りは素子分離（STI）"), fill=MUTED)
    s.rect(left, top, right - left, bottom - top, fill=GREEN_FILL, stroke=GREEN_LINE, width=1.5)
    gates = [(230, 266), (372, 408)]
    for x1, x2 in gates:
        s.rect(x1, top - 24, x2 - x1, bottom - top + 48, fill=BLUE_LINE, stroke=ACCENT, width=1.5)
    for x, name in ((190, t("source", "ソース")), (319, t("drain", "ドレイン")), (484, t("source", "ソース"))):
        s.text(x, 206, name, anchor="middle")
    s.text(248, 116, t("gate", "ゲート"), anchor="middle")
    s.text(390, 116, t("gate", "ゲート"), anchor="middle")

    y = 296
    for x1, x2, name in ((left, 230, "SA"), (266, 372, "SD"), (408, right, "SB")):
        span(x1, y, x2, y)
        s.text((x1 + x2) / 2, y + 20, name, anchor="middle", weight="bold")
    for x in (left, right):
        s.line(x, bottom, x, y, stroke=AXIS, dash="3 3")
    for x in (230, 266, 372, 408):
        s.line(x, bottom + 24, x, y, stroke=AXIS, dash="3 3")
    span(230, 136, 266, 136)
    s.text(248, 151, "L", anchor="middle", weight="bold")
    span(580, top, 580, bottom)
    s.text(590, 205, "W / NF", weight="bold")
    span(484, 36, 484, top)
    s.text(494, 98, "SC", weight="bold")
    s.text(60, 358, t("NF = 2: two gates, W is the sum of their widths.", "NF = 2 の例。ゲートは 2 本で、W は 2 本の幅の合計。"),
           size=12.5, fill=MUTED)
    save(s, out, "transistor-layout", ja)


def substrate_network(out, ja):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    s = Svg(720, 400, t("The substrate resistances of BSIM4", "BSIM4 の基板抵抗"),
            t("The junctions of source and drain end at two nodes of the substrate, and the channel's body at a third. RBPS "
              "and RBPD connect the body below the channel to the other two. RBSB, RBPB and RBDB connect the three to the "
              "bulk terminal.",
              "ソースとドレインの接合は基板の 2 つのノードに、チャネルの下は 3 つ目のノードにつながる。RBPS と RBPD は"
              "チャネルの下とほかの 2 つを結び、RBSB、RBPB、RBDB は 3 つのノードをそれぞれバルク端子につなぐ。"))
    left, middle, right, body, bulk = 170, 360, 550, 226, 344

    s.rect(120, 40, 480, 62, fill=GREEN_FILL, stroke=GREEN_LINE, width=1.5, rx=4)
    s.text(middle, 66, t("transistor", "トランジスタ"), anchor="middle", weight="bold")
    s.text(middle, 86, t("channel, gate, charges", "チャネル、ゲート、電荷"), size=12.5, anchor="middle", fill=MUTED)
    s.text(left, 76, t("source", "ソース"), anchor="middle")
    s.text(right, 76, t("drain", "ドレイン"), anchor="middle")

    def wire(*points):
        for (x1, y1), (x2, y2) in zip(points, points[1:]):
            s.line(x1, y1, x2, y2, stroke=TEXT, width=1.5)

    # The junctions, drawn for an NMOS: from the substrate to the diffusion
    for x in (left, right):
        wire((x, 102), (x, 138))
        wire((x - 11, 138), (x + 11, 138))
        wire((x, 138), (x - 11, 158), (x + 11, 158), (x, 138))
        wire((x, 158), (x, body))
    s.text(left + 22, 153, t("junction", "接合"), fill=MUTED)
    s.text(right + 22, 153, t("junction", "接合"), fill=MUTED)
    wire((middle, 102), (middle, body))
    s.text(middle + 10, 145, t("leakage, impact", "リーク電流、"), fill=MUTED)
    s.text(middle + 10, 162, t("ionization", "インパクトイオン化"), fill=MUTED)

    def box(x, y, w, h, name, dx, dy, anchor):
        s.rect(x - w / 2, y - h / 2, w, h, fill="#ffffff", stroke=ACCENT, width=1.5)
        s.text(x + dx, y + dy, name, anchor=anchor, weight="bold")

    wire((left, body), (right, body))
    for x, name in (((left + middle) / 2, "RBPS"), ((middle + right) / 2, "RBPD")):
        box(x, body, 56, 16, name, 0, 26, "middle")
    for x, name in ((left, "RBSB"), (middle, "RBPB"), (right, "RBDB")):
        wire((x, body), (x, bulk))
        box(x, (body + bulk) / 2 + 6, 16, 48, name, 18, 5, "start")
    wire((left, bulk), (right + 60, bulk))
    s.text(right + 68, bulk + 5, t("bulk (B)", "バルク（B）"))
    for x, y in ((left, body), (middle, body), (right, body), (middle, bulk)):
        s.dot(x, y, TEXT, r=3.5)
    s.text(left - 10, body - 8, "M1#source_body", size=12.5, anchor="end", fill=MUTED)
    s.text(middle + 8, body - 8, "M1#body", size=12.5, fill=MUTED)
    s.text(right + 10, body - 8, "M1#drain_body", size=12.5, fill=MUTED)
    s.text(20, 386, t("Each resistance has GBMIN in parallel.", "どの抵抗にも GBMIN が並列に入る。"), size=12.5, fill=MUTED)
    save(s, out, "substrate-network", ja)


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


# ---------------------------------------------------------------------- history of circuit simulation

# Lane colours of the history figures: the series colours of tools/solver_figures.py with light fills.
SPICE, SPECTRE, METHOD, OPEN = C_BE, C_GEAR, C_TRAP, C_TRB
TINT = {SPICE: BLUE_FILL, SPECTRE: "#f3effb", METHOD: "#fbf2ec", OPEN: GREEN_FILL, C_REF: GREY_FILL, WARN: SAND_FILL}


class Years:
    """A time axis to scale. Fractions of a year place the months that the document gives."""

    def __init__(self, s, x0, x1, first, last):
        self.s, self.x0, self.x1, self.first, self.last = s, x0, x1, first, last

    def X(self, year):
        return self.x0 + (self.x1 - self.x0) * (year - self.first) / (self.last - self.first)

    def grid(self, years, y0, y1):
        for year in years:
            self.s.line(self.X(year), y0, self.X(year), y1, stroke=GRID)
            self.s.text(self.X(year), y0 - 7, str(year), size=12, anchor="middle", fill=MUTED)

    def lane(self, y, h, name, color):
        """A tinted band over the whole width with the name of the lane, one or two lines, at its left."""
        self.s.rect(12, y, self.x1 - 4, h, fill=TINT[color], rx=6)
        self.s.rect(12, y, 4, h, fill=color, rx=2)
        for i, line in enumerate(name):
            self.s.text(24, y + h / 2 + 5 + 17 * (i - (len(name) - 1) / 2), line, size=13, weight="bold", fill=color)

    def span(self, a, b, y, color, label="", h=22, more=False):
        """A period; more = True ends it with an arrow head at the right edge of the axis."""
        xa, xb = self.X(a), self.X(b)
        if more:
            self.s.add(f'<path d="M{xa:g} {y:g} H{xb - 9:g} L{xb:g} {y + h / 2:g} L{xb - 9:g} {y + h:g} H{xa:g} Z" fill="{color}"/>')
        else:
            self.s.rect(xa, y, xb - xa, h, fill=color, rx=3)
        if label:
            self.s.text((xa + xb) / 2, y + h / 2 + 4.5, label, size=12.5, anchor="middle", weight="bold", fill="#fff")

    def event(self, year, y, color, label, left=False, shown=None):
        """A dot and, beside it, the year in bold and the label."""
        x = self.X(year)
        self.s.dot(x, y, color, r=5.5)
        when = esc(shown or str(int(year)))
        self.s.text(x - 10 if left else x + 10, y + 4.5, f'<tspan font-weight="bold">{when}</tspan> {esc(label)}',
                    size=12.5, anchor="end" if left else "start", raw=True)


def history_overview(out, ja):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    s = Svg(880, 606, t("Circuit simulation from the 1950s to 2019", "1950 年代から 2019 年までの回路シミュレーション"),
            t("A time axis from 1950 to 2020 with six lanes. Before SPICE: a relay computer solves linear networks in the "
              "early 1950s; ECAP, SCEPTRE and BIAS appear in the 1960s. Berkeley SPICE: CANCER 1969 to 1970, SPICE 1971 to "
              "1973, SPICE2 1975 to 1983, SPICE3 1983 to 1989. Spectre: Berkeley Spectre, paper of 1986 and thesis of 1989; "
              "Cadence Spectre, whose development Kundert led from 1989 to 2005; SpectreRF 1996; Spectre X 2019. Numerical "
              "methods: early BDF work 1952, Gear's second-order method in a circuit simulator 1970, MNA paper 1975, Krylov "
              "methods for steady state 1995, KLU paper 2010. Industry: HSPICE and PSpice in the 1980s, BSIM3v3 as a "
              "standard 1996, HSIM 1999, Discovery AMS 2007. Open source: Xyce from 1999; ngspice, without a date.",
              "1950～2020 年の時間軸に六つの段がある。SPICE 以前：1950 年代初めにリレー式計算機で線形回路を解き、1960 年代に"
              "ECAP、SCEPTRE、BIAS が登場。Berkeley の SPICE：CANCER 1969～1970 年、SPICE 1971～1973 年、SPICE2 "
              "1975～1983 年、SPICE3 1983～1989 年。Spectre：Berkeley Spectre は 1986 年の論文と 1989 年の博士研究、"
              "Cadence Spectre は Kundert が 1989～2005 年に開発を率いた。SpectreRF 1996 年、Spectre X 2019 年。数値解法："
              "1952 年に BDF の先行研究、1970 年に 2 次の Gear 法を回路シミュレータへ、1975 年に MNA の論文、1995 年に"
              "Krylov 部分空間法による定常解析、2010 年に KLU の論文。商用化と標準化：1980 年代に HSPICE と PSpice、"
              "1996 年に BSIM3v3 を標準に採用、1999 年に HSIM、2007 年に Discovery AMS。公開ソフトウェア：1999 年から Xyce。"
              "ngspice は年を示していない。"))
    a = Years(s, 138, 860, 1950, 2021)
    lanes = [(40, 74, t(["Before", "SPICE"], ["SPICE 以前"]), C_REF),
             (120, 92, t(["Berkeley", "SPICE"], ["Berkeley の", "SPICE"]), SPICE),
             (218, 92, ["Spectre"], SPECTRE),
             (316, 78, t(["Numerical", "methods"], ["数値解法"]), METHOD),
             (400, 100, t(["Industry and", "standards"], ["商用化と", "標準化"]), WARN),
             (506, 62, t(["Open source"], ["公開", "ソフトウェア"]), OPEN)]
    for lane in lanes:
        a.lane(*lane)
    a.grid(range(1950, 2021, 10), 34, 568)
    a.span(1950, 1953, 50, C_REF)
    s.text(a.X(1953) + 8, 65.5, t("early 1950s: a relay computer solves linear networks", "1950 年代初め：リレー式計算機で線形回路を解く"), size=12.5)
    a.span(1960, 1970, 82, C_REF, t("1960s", "1960 年代"))
    s.text(a.X(1970) + 8, 97.5, t("ECAP, SCEPTRE: enter a circuit and analyze it. BIAS: DC bias", "ECAP、SCEPTRE：回路を入力して解析。BIAS：直流バイアス"), size=12.5)
    a.span(1969.7, 1970.85, 150, SPICE)
    s.text(a.X(1969.7) - 8, 165.5, "1969 CANCER", size=12.5, anchor="end", weight="bold")
    a.span(1971.05, 1973.3, 150, SPICE)
    s.text(a.X(1972.2), 143, "1971 SPICE", size=12.5, anchor="middle", weight="bold")
    a.span(1975.4, 1983.5, 150, SPICE, "SPICE2")
    a.span(1983.95, 1989.3, 150, SPICE, "SPICE3")
    s.text(a.X(1971.1), 194, t("1971 limited distribution → 1972 public release → 1973 first conference talk",
                               "1971 限定配布 → 1972 一般公開 → 1973 初の学会発表"), size=12.5)
    a.span(1986, 1989, 232, SPECTRE)
    s.text(a.X(1986) - 8, 247.5, t("Berkeley Spectre: 1986 paper, 1989 thesis", "Berkeley Spectre：1986 論文、1989 博士研究"), size=12.5, anchor="end")
    a.span(1989.2, 2005, 232, SPECTRE, "Cadence Spectre")
    a.event(1996, 283, SPECTRE, "SpectreRF")
    a.event(2019, 283, SPECTRE, "Spectre X", left=True)
    a.event(1952, 340, METHOD, t("early work on BDFs", "BDF の先行研究"))
    a.event(1970, 372, METHOD, t("Gear 2 in a circuit simulator", "2 次の Gear 法を回路へ"), left=True)
    a.event(1975, 340, METHOD, t("MNA paper", "MNA の論文"))
    a.event(1995, 372, METHOD, t("Krylov methods, steady state", "Krylov 法で定常解析"))
    a.event(2010, 340, METHOD, t("KLU paper", "KLU の論文"))
    a.span(1980, 1990, 410, WARN, t("1980s", "1980 年代"))
    s.text(a.X(1980) - 8, 425.5, t("HSPICE; PSpice on personal computers", "HSPICE、パソコン向けの PSpice"), size=12.5, anchor="end")
    a.event(1996, 421, WARN, t("BSIM3v3 as a standard", "BSIM3v3 を業界標準に"))
    a.event(1999, 451, WARN, t("HSIM", "HSIM（大規模回路）"))
    a.event(2007, 481, WARN, "Discovery AMS")
    a.span(1999, 2021, 516, OPEN, t("1999– Xyce", "1999～ Xyce"), more=True)
    s.text(a.X(1999) - 8, 531.5, t("built for large parallel computers", "大規模並列計算向けに独自開発"), size=12.5, anchor="end")
    s.text(a.X(1952), 557, t("ngspice: grown from Spice3f5, XSPICE and CIDER (no date given here)",
                             "ngspice：Spice3f5、XSPICE、CIDER を基に発展（年は示していない）"), size=12.5)
    s.text(20, 591, t("Bars are periods, dots are years. The bar of Cadence Spectre is 1989–2005, when Ken Kundert led its development.",
                      "帯は期間、点は出来事の年。Cadence Spectre の帯は、Ken Kundert が開発を率いた 1989～2005 年を示す。"), size=12.5, fill=MUTED)
    save(s, out, "history-overview", ja)


def history_berkeley(out, ja):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    s = Svg(880, 478, t("From CANCER to SPICE3 at Berkeley", "Berkeley での CANCER から SPICE3 まで"),
            t("Three separate events: distribution to a small group in autumn 1971, public release in May 1972, first "
              "conference presentation in April 1973. Below, on an axis from 1969 to 1990: CANCER in the academic year "
              "1969 to 1970, with nonlinear transient analysis by autumn 1970; SPICE from 1971 to April 1973; SPICE2 from "
              "report M520 in May 1975 and release 2A.1 in July 1975 through 2F and 2G.0 to 2G.6 in 1983, the last public "
              "FORTRAN release; SPICE3 from a RATFOR prototype in December 1983 to 3a1 in March 1985 and 3c1 in April 1989, in C.",
              "三つの別々の出来事：1971 年秋の限定配布、1972 年 5 月の一般公開、1973 年 4 月の初の学会発表。その下の 1969～1990 年の"
              "時間軸に、四つのプログラムの期間を示す。CANCER は 1969～1970 年度で、1970 年秋までに非線形過渡解析を追加。SPICE は 1971 年から 1973 年 4 月。"
              "SPICE2 は 1975 年 5 月の報告書 M520 と 7 月の 2A.1 から、2F、2G.0 を経て、1983 年の FORTRAN 版最後の公開版 2G.6 まで。"
              "SPICE3 は 1983 年 12 月の RATFOR の試作から、C 言語の 1985 年 3 月の 3a1、1989 年 4 月の 3c1 まで。"))
    a = Years(s, 30, 850, 1969, 1990)
    s.text(20, 28, t("When did SPICE begin? Three different events", "SPICE が生まれた年：三つの別々の出来事"), size=15, weight="bold")
    cards = [(1971.8, t("Autumn 1971", "1971 年秋"), t("distributed to a small group", "限られた利用者に配布")),
             (1972.4, t("May 1972", "1972 年 5 月"), t("first public release", "初の一般公開")),
             (1973.3, t("April 1973", "1973 年 4 月"), t("first conference talk, report M382", "初の学会発表、報告書 M382"))]
    for i, (year, when, what) in enumerate(cards):
        x, bend = 20 + 286 * i, (None, 118, 130)[i]
        s.rect(x, 42, 268, 60, fill=BLUE_FILL, stroke=SPICE, width=1.5, rx=8)
        s.text(x + 134, 66, when, size=15, anchor="middle", weight="bold", fill=SPICE)
        s.text(x + 134, 88, what, size=13, anchor="middle")
        foot = a.X(year) if bend is None else x + 134
        s.path([(foot, 102)] + ([] if bend is None else [(foot, bend), (a.X(year), bend)]) + [(a.X(year), 254)], SPICE, width=1.3, dash="4 3")
    a.grid(range(1970, 1991, 5), 166, 444)
    s.line(a.x0, 166, a.x1, 166, stroke=AXIS)
    for year in range(1969, 1991):
        s.line(a.X(year), 166, a.X(year), 171, stroke=AXIS)
    a.span(1969.7, 1970.85, 190, SPICE, h=26)
    s.text(a.X(1974), 201, "CANCER", size=14, weight="bold")
    s.text(a.X(1974), 219, t("Rohrer's class; Nagel added nonlinear transient analysis by autumn 1970",
                             "Rohrer の授業で開発。1970 年秋までに Nagel が非線形過渡解析を追加"), size=12.5)
    a.span(1971.05, 1973.3, 254, SPICE, h=26)
    for year in (1971.8, 1972.4, 1973.3):
        s.dot(a.X(year), 267, SPICE, r=5.5, hollow=True)
    s.text(a.X(1974), 265, "SPICE", size=14, weight="bold")
    s.text(a.X(1974), 283, t("Nagel, supervised by Pederson; models for diodes, BJTs, JFETs and MOSFETs",
                             "Nagel が Pederson の指導で開発。ダイオード、BJT、JFET、MOSFET のモデル"), size=12.5)
    a.span(1975.4, 1983.5, 318, SPICE, h=26)
    for x, label, anchor in ((a.X(1975.4) + 8, t("1975 M520, 2A.1", "1975 M520、2A.1"), "start"), (a.X(1981), t("2F, 2G.0", "2F、2G.0"), "middle"),
                             (a.X(1983.5) - 8, "2G.6", "end")):
        s.text(x, 335.5, label, size=12.5, anchor=anchor, weight="bold", fill="#fff")
    s.text(a.X(1983.8), 329, "SPICE2", size=14, weight="bold")
    s.text(a.X(1983.8), 347, t("2G.6 (1983): last in FORTRAN", "FORTRAN。1983 年の 2G.6 が最後"), size=12.5)
    a.span(1983.95, 1989.3, 382, SPICE, h=26)
    for year, label in ((1985.2, "3a1"), (1989.27, "3c1")):
        s.dot(a.X(year), 395, SPICE, r=5.5, hollow=True)
        s.text(a.X(year) - 9, 399.5, label, size=12.5, anchor="end", weight="bold", fill="#fff")
    s.text(a.X(1983.7), 393, "SPICE3", size=14, anchor="end", weight="bold")
    s.text(a.X(1983.7), 411, t("RATFOR prototype in December 1983, then a modular design in C",
                               "1983 年 12 月に RATFOR で試作、その後 C 言語で構造を整理"), size=12.5, anchor="end")
    s.text(a.X(1983.7), 429, t("Quarles: the core. Christopher: Nutmeg", "中核は Quarles、対話処理と後処理の Nutmeg は Christopher"),
           size=12.5, anchor="end")
    s.text(20, 466, t("3a1: March 1985. 3c1: April 1989. 2F, 2G.0 and 2G.6 date from 1980–83; their places in the bar are approximate.",
                      "3a1 は 1985 年 3 月、3c1 は 1989 年 4 月。2F、2G.0、2G.6 は 1980～1983 年で、帯の中の位置はおおよそ。"), size=12.5, fill=MUTED)
    save(s, out, "history-berkeley", ja)


def history_methods(out, ja):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    s = Svg(880, 432, t("Integration methods, circuit equations and SPICE, 1950 to 1977", "時間積分、回路方程式と SPICE の年表（1950～1977 年）"),
            t("Time integration: Curtiss and Hirschfelder 1952, Gear on multistep methods 1967, Shichman's use of the "
              "second-order Gear method in a circuit simulator 1970, Gear's papers on automatic integration and DAEs and his "
              "book 1971. Circuit equations: sparse tableau by Hachtel, Brayton and Gustavson 1971, ASTAP 1973, modified "
              "nodal analysis by Ho, Ruehli and Brennan 1975. Berkeley programs: CANCER 1969 to 1970, SPICE 1971 to 1973, "
              "SPICE2 from 1975. Most of the events fall between 1967 and 1975.",
              "時間積分：1952 年 Curtiss と Hirschfelder、1967 年 Gear の多段法、1970 年 Shichman が 2 次の Gear 法を回路シミュレータに適用、"
              "1971 年 Gear の自動積分と DAE の論文、専門書。回路方程式：1971 年 Hachtel、Brayton、Gustavson の疎タブロー法、1973 年 ASTAP、"
              "1975 年 Ho、Ruehli、Brennan の修正節点解析。Berkeley のプログラム：CANCER 1969～1970 年、SPICE 1971～1973 年、"
              "SPICE2 1975 年から。出来事の多くは 1967～1975 年に集まる。"))
    a = Years(s, 138, 860, 1950, 1978)
    s.text(20, 28, t("Research on methods beside the Berkeley programs", "解法の研究と Berkeley のプログラム：時期の重なり"), size=15, weight="bold")
    a.lane(66, 142, t(["Time", "integration"], ["時間積分"]), METHOD)
    a.lane(214, 112, t(["Circuit", "equations"], ["回路方程式"]), OPEN)
    a.lane(332, 62, t(["Programs at", "Berkeley"], ["Berkeley の", "プログラム"]), SPICE)
    a.grid(range(1950, 1976, 5), 60, 394)
    a.event(1952, 86, METHOD, t("Curtiss and Hirschfelder: early work on BDFs", "Curtiss、Hirschfelder：後退差分公式（BDF）の先行研究"))
    a.event(1967, 118, METHOD, t("Gear: multistep methods", "Gear：多段法の論文"), left=True)
    a.event(1970, 150, METHOD, t("Shichman: Gear's second-order method in a circuit simulator", "Shichman：2 次の Gear 法を回路シミュレータに適用"), left=True)
    a.event(1971, 182, METHOD, t("Gear: automatic integration, DAEs and the book", "Gear：自動積分と DAE の論文、初期値問題の専門書"), left=True)
    a.event(1971, 236, OPEN, t("Hachtel, Brayton, Gustavson: sparse tableau", "Hachtel、Brayton、Gustavson：疎タブロー法"), left=True)
    a.event(1973, 270, OPEN, t("IBM ASTAP", "IBM の ASTAP"), left=True)
    a.event(1975, 304, OPEN, t("Ho, Ruehli, Brennan: modified nodal analysis (MNA)", "Ho、Ruehli、Brennan：修正節点解析（MNA）"), left=True)
    a.span(1969.7, 1970.85, 352, SPICE)
    s.text(a.X(1969.7) - 8, 367.5, "CANCER", size=12.5, anchor="end", weight="bold")
    a.span(1971.05, 1973.3, 352, SPICE, "SPICE")
    a.span(1975.4, 1978, 352, SPICE, "SPICE2", more=True)
    s.text(20, 418, t("The figure shows dates only, not who influenced whom. Nagel's SPICE2 report M520 (1975) covers both: section 3.7 and chapter 6.",
                      "図は時期だけを並べ、影響関係は示さない。1975 年の SPICE2 報告書 M520 は、回路方程式（3.7 節）と時間積分（第 6 章）の両方を扱う。"),
           size=12.5, fill=MUTED)
    save(s, out, "history-methods", ja)


def history_lineage(out, ja):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    s = Svg(880, 424, t("How SPICE and Spectre are related", "SPICE と Spectre のつながり"),
            t("Solid arrows: CANCER to Berkeley SPICE to SPICE2 to SPICE3 to ngspice; Berkeley Spectre, which uses harmonic "
              "balance, to HP MNS and to Cadence Spectre; Cadence Spectre to SpectreRF. A dashed arrow from SPICE2 to Cadence "
              "Spectre stands for the numerical methods of SPICE, implemented afresh.",
              "実線の矢印：CANCER から Berkeley SPICE、SPICE2、SPICE3、ngspice へ。高調波バランス法の Berkeley Spectre から HP MNS と"
              "Cadence Spectre へ。Cadence Spectre から SpectreRF へ。SPICE2 から Cadence Spectre への破線の矢印は、"
              "新たに実装した SPICE 系の数値解法を表す。"))
    marker(s, "arrow", AXIS)
    marker(s, "method", METHOD)
    purple = "#c3b3e6"

    def node(x, y, w, title, lines, fill, line):
        card(s, x, y, w, 70 if len(lines) > 1 else 54, title, lines, fill=fill, stroke=line, size=12, lead=16)

    s.text(20, 28, t("General IC analysis", "汎用の IC 解析"), size=15, weight="bold", fill=SPICE)
    row = [("CANCER", ["1969–70"]), ("Berkeley SPICE", ["1971–73"]), ("SPICE2", ["1975–83"]), ("SPICE3", ["1983–89"]),
           ("ngspice", [t("+ XSPICE, CIDER", "＋XSPICE、CIDER")])]
    for i, (title, lines) in enumerate(row):
        node(20 + 176 * i, 44, 136, title, lines, GREEN_FILL if i == 4 else BLUE_FILL, GREEN_LINE if i == 4 else BLUE_LINE)
        if i:
            arrow(s, [(20 + 176 * i - 38, 71), (20 + 176 * i - 3, 71)])
    s.text(20, 184, t("Steady state of microwave circuits", "マイクロ波回路の定常応答"), size=15, weight="bold", fill=SPECTRE)
    node(20, 200, 224, "Berkeley Spectre", [t("harmonic balance", "高調波バランス法"), t("1986 paper, 1989 thesis", "1986 論文、1989 博士研究")],
         TINT[SPECTRE], purple)
    node(334, 200, 212, "Cadence Spectre", [t("mainly transient analysis", "過渡解析が中心"), t("led by Kundert, 1989–2005", "Kundert が 1989～2005 年に主導")],
         TINT[SPECTRE], purple)
    node(636, 200, 224, "SpectreRF", [t("steady state and RF", "定常解析と RF"), "1996"], TINT[SPECTRE], purple)
    node(334, 310, 212, "HP MNS", ["Microwave Nonlinear", "Simulator"], TINT[SPECTRE], purple)
    arrow(s, [(246, 235), (330, 235)])
    arrow(s, [(548, 235), (632, 235)])
    arrow(s, [(292, 235), (292, 345), (330, 345)])
    s.add(f'<path d="M440 100 L440 196" fill="none" stroke="{METHOD}" stroke-width="2" stroke-dasharray="6 4" marker-end="url(#method)"/>')
    s.text(452, 138, t("numerical methods of SPICE,", "SPICE 系の数値解法"), size=12.5, fill=METHOD, weight="bold")
    s.text(452, 156, t("implemented afresh", "（新たに実装）"), size=12.5, fill=METHOD, weight="bold")
    s.line(20, 407, 50, 407, stroke=AXIS, width=1.5)
    s.text(58, 411.5, t("program or research develops into the next", "プログラムや研究の発展"), size=12.5, fill=MUTED)
    s.line(344, 407, 374, 407, stroke=METHOD, width=2, dash="6 4")
    s.text(382, 411.5, t("methods carried over; no claim about shared source code", "解法の継承。ソースコードの共有は示さない"), size=12.5, fill=MUTED)
    save(s, out, "history-lineage", ja)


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
    ("PWL R=0", "PWL(0 0 1m 5 2m 5 3m 1) R=0 TD=1m", 8, (0, 5), [0, 2.5, 5],
     ("repeats from the time R, all of it TD later", "時刻 R から繰り返し、全体が TD だけ遅れる")),
    ("AM", "AM(0 1 0.8 500 5k)", 4, (-2, 2), [-2, 0, 2],
     ("the amplitude swings at FM", "FM の周期で振幅が揺れる")),
]


RANDOM_SOURCES = [
    ("white", "TRNOISE(1 20u)", 4, (-4, 4), [-4, 0, 4],
     ("white: a new number every 20 µs", "白色：20 µs ごとに新しい乱数")),
    ("1/f", "TRNOISE(0 20u 1 1)", 4, (-4, 4), [-4, 0, 4],
     ("1/f: slow swings are the largest", "1/f：ゆっくりした揺れほど大きい")),
    ("telegraph", "TRNOISE(0 0 0 0 1 0.4m 0.2m)", 4, (0, 1), [0, 1],
     ("telegraph: 0.4 ms low, 0.2 ms high on average", "電信雑音：平均で 0.4 ms の間 0、0.2 ms の間 1")),
    ("levels", "TRRANDOM(1 0.2m 1m 2 0)", 4, (-2, 2), [-2, 0, 2],
     ("uniform levels of 0.2 ms from TD on", "TD から 0.2 ms ごとの一様乱数")),
]


def waveform_panels(s, waveforms, ja, session, facts):
    """Each source as a run of the program gives it, two panels in a row."""
    runs = []
    for _, text, stop, *_rest in waveforms:
        r = session.run_netlist(f"waveform\nV1 a 0 {text}\nR1 a 0 1k\n.tran 5u {stop}m\n.end\n")
        runs.append((r.series("time"), r.series("v(a)")))
    for k, ((name, text, stop, ylim, yticks, notes), (time, volts)) in enumerate(zip(waveforms, runs)):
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


def source_waveforms(out, ja, session, facts):
    s = Svg(820, 772, "SIN, EXP, PWL, SFFM, AM",
            ("六つの電源の波形。減衰する正弦波、二つの時定数で上がって下がる指数波形、折れ線、周波数変調波、繰り返す折れ線、振幅変調波。プログラムを"
             "実行した結果を描いた。" if ja else
             "Six source waveforms drawn from runs of the program: a decaying sine that starts after its delay, an "
             "exponential rise and fall, a piecewise linear waveform, a frequency-modulated sine, a piecewise linear "
             "waveform that repeats and an amplitude-modulated sine."))
    waveform_panels(s, WAVEFORMS, ja, session, facts)
    save(s, out, "source-waveforms", ja)


def random_sources(out, ja, session, facts):
    s = Svg(820, 520, "TRNOISE, TRRANDOM",
            ("乱数を出す四つの電源の波形。白色雑音、1/f 雑音、0 と 1 を行き来する電信雑音、0.2 ms ごとに変わる乱数の値。"
             "プログラムを実行した結果を描いた。" if ja else
             "Four random sources drawn from runs of the program: white noise, 1/f noise with its slow swings, a "
             "telegraph signal between 0 and 1, and random levels that change every 0.2 ms after a delay of 1 ms."))
    waveform_panels(s, RANDOM_SOURCES, ja, session, facts)
    save(s, out, "random-sources", ja)


def deck(program, name, change=None):
    """The plots of examples/<name>, by plot name, and what it prints."""
    text = (ROOT / "examples" / f"{name}.sp").read_text(encoding="utf-8")
    return program.plots(change(text) if change else text)


def columns(rows, x, y, kx=1.0, ky=1.0):
    return [(row[x] * kx, row[y] * ky) for row in rows]


def four_analyses(out, ja, program, facts):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    plots, text = deck(program, "mos_amplifier", lambda d: d.replace(".end", ".print ac vm(d) vp(d)\n.end"))
    op = plots["DC Operating Point"][0]
    gain = float(text.split("Transfer function v(d)/VIN = ")[1].split()[0])
    s = Svg(880, 640, t("One amplifier, four analyses", "一つの増幅器を四つの解析で見る"),
            t(f"The common-source amplifier of examples/mos_amplifier.sp. The operating point gives v(d) = {op['v(d)']:.4f} V "
              f"with 1 V on the gate. The DC sweep gives the transfer curve, whose slope at that point is the gain. The "
              f"transient shows a 10 mV sine at the gate and the inverted sine, about three times larger, at the drain. AC "
              f"shows the gain over frequency, which falls above 16 MHz.",
              f"examples/mos_amplifier.sp のソース接地増幅器。動作点では、ゲート 1 V のとき v(d) = {op['v(d)']:.4f} V。"
              "DC スイープは伝達特性を与え、その点での傾きが利得になる。過渡解析では、ゲートの 10 mV の正弦波と、ドレインの"
              "反転した約 3 倍の正弦波が見える。AC は周波数ごとの利得で、16 MHz より上で下がる。"))
    # the circuit, with the operating point
    s.text(20, 28, t("1 .OP: the bias point", "1 .OP：動作点"), size=14, weight="bold")
    x = 200
    s.line(x - 40, 66, x + 40, 66, width=2)
    s.text(x + 48, 70, "VDD  1.8 V", size=12.5)
    resistor(s, x, 66, 76, "RD", "10k")
    s.dot(x, 142, C_BE, r=5)
    s.line(x, 142, x + 78, 142, width=2)
    s.text(x + 84, 138, "d", weight="bold", fill=C_BE)
    s.text(x + 84, 155, f"{op['v(d)']:.4f} V")
    s.line(x + 56, 142, x + 56, 170, width=2)
    for dy in (170, 178):
        s.line(x + 44, dy, x + 68, dy, width=3)
    s.line(x + 56, 178, x + 56, 206, width=2)
    ground(s, x + 56, 206)
    s.text(x + 74, 186, "CL  1p", size=12.5)
    s.line(x, 142, x, 164, width=2)
    s.line(x, 164, x - 20, 164, width=2)
    s.line(x - 20, 158, x - 20, 200, width=3)
    s.line(x - 28, 158, x - 28, 200, width=2)
    s.line(x - 20, 194, x, 194, width=2)
    s.line(x, 194, x, 222, width=2)
    ground(s, x, 222)
    s.text(x + 8, 184, "M1", weight="bold")
    s.line(x - 28, 179, x - 96, 179, width=2)
    s.text(x - 102, 176, "g", anchor="end", weight="bold", fill=C_BE)
    s.text(x - 102, 193, "1 V", anchor="end")
    s.text(20, 268, t(f"drain current {-op['i(vdd)'] * 1e6:.3f} µA,  .TF: gain {minus(f'{gain:.4f}')}",
                      f"ドレイン電流 {-op['i(vdd)'] * 1e6:.3f} µA、.TF の利得 {minus(f'{gain:.4f}')}"), size=12.5)
    # DC sweep
    s.text(480, 28, t("2 .DC: the transfer curve", "2 .DC：伝達特性"), size=14, weight="bold")
    p = Plot(s, 520, 44, 330, 200, (0, 1.8), (0, 2), ytitle_dx=40)
    p.frame([(k * 0.3, f"{k * 0.3:.1f}") for k in range(7)], [(k / 2, f"{k / 2:.1f}") for k in range(5)], "V(g) [V]", "V(d) [V]")
    p.curve(columns(plots["DC Sweep"], "vin", "v(d)"), C_BE)
    p.curve([(v, op["v(d)"] + gain * (v - 1)) for v in (0.86, 1.3)], C_TRAP, dash="6 4")
    s.dot(p.X(1), p.Y(op["v(d)"]), C_BE)
    s.text(p.X(1) + 12, p.Y(op["v(d)"]) - 4, t(f"slope {minus(f'{gain:.2f}')}", f"傾き {minus(f'{gain:.2f}')}"), size=12.5)
    # transient
    s.text(20, 338, t("3 .TRAN: a 10 mV sine at 1 MHz", "3 .TRAN：10 mV、1 MHz の正弦波"), size=14, weight="bold")
    tran = plots["Transient Analysis"]
    q = Plot(s, 74, 378, 330, 200, (0, 3), (-40, 40), ytitle_dx=44)
    q.frame([(k / 2, f"{k / 2:g}") for k in range(7)], [(k, minus(str(k))) for k in range(-40, 41, 20)],
            t("time [µs]", "時刻 [µs]"), t("change [mV]", "変化 [mV]"), zero=0)
    vg = [(r["time"] * 1e6, (r["v(g)"] - 1) * 1e3) for r in tran]
    vd = [(r["time"] * 1e6, (r["v(d)"] - op["v(d)"]) * 1e3) for r in tran]
    q.curve(vg, C_TRAP)
    q.curve(vd, C_BE)
    s.legend(74, 362, [("v(g) − 1 V", C_TRAP, None), (f"v(d) − {op['v(d)']:.2f} V", C_BE, None)])
    # AC
    s.text(480, 338, t("4 .AC: the gain over frequency", "4 .AC：周波数ごとの利得"), size=14, weight="bold")
    ac = [row for row in program.numbers(text, "AC Analysis Table")]
    r = Plot(s, 520, 378, 330, 200, (1e4, 1e9), (0.05, 5), xlog=True, ylog=True, ytitle_dx=40)
    r.frame([(10.0 ** k, label) for k, label in zip(range(4, 10), ("10k", "100k", "1M", "10M", "100M", "1G"))],
            [(0.1, "0.1"), (1, "1")], t("frequency [Hz]", "周波数 [Hz]"), "|v(d) / v(g)|")
    r.curve([(row[0], row[1]) for row in ac], C_BE)
    pole = 1 / (2 * math.pi * 9779.95 * 1e-12)
    s.line(r.X(pole), r.Y(abs(gain) / math.sqrt(2)), r.X(pole), r.y + r.h, stroke=RULE, dash="4 3")
    s.dot(r.X(pole), r.Y(abs(gain) / math.sqrt(2)), C_BE)
    s.text(r.X(pole) - 8, r.y + r.h - 12, f"{pole / 1e6:.1f} MHz", size=12.5, anchor="end")
    s.text(r.X(2e4), r.Y(abs(gain)) + 22, f"{ac[0][1]:.3f}", size=12.5)
    save(s, out, "four-analyses", ja)
    if not ja:
        facts.append(f"mos_amplifier: v(d) = {op['v(d)']:.6f} V, i = {-op['i(vdd)'] * 1e6:.4f} uA, gain {gain}, "
                     f"|gain| at 10 kHz {ac[0][1]:.5f}, transient {min(v for _, v in vd):.3f} to {max(v for _, v in vd):.3f} mV, "
                     f"pole {pole / 1e6:.3f} MHz")


def cmos_inverter(out, ja, program, facts):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    plots, text = deck(program, "cmos_inverter")
    s = Svg(860, 372, t("A CMOS inverter: transfer curve and switching", "CMOS インバータ：伝達特性とスイッチング"),
            t("Left: the output falls from 1.8 V to 0 V as the input rises; both are 0.9 V at the switching point. The supply "
              "current flows only between the two thresholds and has its peak there. Right: the output follows a pulse at "
              "the input, inverted, with a delay of 127 ps at the middle of each edge.",
              "左：入力が上がると出力は 1.8 V から 0 V へ下がり、切り替わる点では両方とも 0.9 V になる。電源電流は二つのしきい値の"
              "間だけ流れ、この点で最大になる。右：出力は入力のパルスを反転して追い、各エッジの中央で 127 ps 遅れる。"))
    dc = plots["DC Sweep"]
    p = Plot(s, 74, 58, 334, 220, (0, 1.8), (0, 1.8), ytitle_dx=44)
    p.frame([(k * 0.3, f"{k * 0.3:.1f}") for k in range(7)], [(k * 0.6, f"{k * 0.6:.1f}") for k in range(4)], "V(in) [V]", "V(out) [V]")
    p.curve([(0, 0), (1.8, 1.8)], C_REF, dash="4 4", width=1.5)
    p.curve(columns(dc, "vin", "v(out)"), C_BE)
    s.dot(p.X(0.9), p.Y(0.9), C_BE)
    s.text(p.X(0.9) + 12, p.Y(0.9) + 5, "0.9 V", size=12.5, weight="bold")
    s.text(p.X(1.5) + 6, p.Y(1.5) + 16, "V(out) = V(in)", size=12, fill=MUTED)
    s.text(74, 24, t("Transfer curve (.DC)", "伝達特性（.DC）"), size=14, weight="bold")
    s.text(74, 44, t(".measure dc vm WHEN v(out)=v(in)  gives 0.9 V", ".measure dc vm WHEN v(out)=v(in) は 0.9 V"), size=12.5, fill=MUTED)
    q = Plot(s, 500, 58, 334, 220, (0, 10), (-0.1, 1.9), ytitle_dx=44)
    q.frame([(k, str(k)) for k in range(0, 11, 2)], [(k * 0.6, f"{k * 0.6:.1f}") for k in range(4)], t("time [ns]", "時刻 [ns]"), "[V]")
    tran = plots["Transient Analysis"]
    q.curve(columns(tran, "time", "v(in)", 1e9), C_TRAP)
    q.curve(columns(tran, "time", "v(out)", 1e9), C_BE)
    s.text(500, 24, t("Switching (.TRAN)", "スイッチング（.TRAN）"), size=14, weight="bold")
    s.legend(500, 44, [("v(in)", C_TRAP, None), ("v(out)", C_BE, None)])
    delay = float(text.split("tphl = ")[1].split()[0]) * 1e12
    peak = max(dc, key=lambda row: -row["i(vdd)"])
    s.text(74, 340, t(f"Supply current: at most {-peak['i(vdd)'] * 1e6:.2f} µA, at V(in) = {peak['vin']:.1f} V, and none outside the two thresholds.",
                      f"電源電流：V(in) = {peak['vin']:.1f} V で最大の {-peak['i(vdd)'] * 1e6:.2f} µA。二つのしきい値の外では流れない。"),
           size=12.5, fill=MUTED)
    s.text(74, 360, t(f"Delay between the 0.9 V crossings: {delay:.0f} ps for both edges, with a load of 20 fF.",
                      f"0.9 V を横切る時刻の差：どちらのエッジも {delay:.0f} ps（負荷 20 fF）。"), size=12.5, fill=MUTED)
    save(s, out, "cmos-inverter", ja)
    if not ja:
        facts.append(f"cmos_inverter: vm {text.split('vm = ')[1].split()[0]}, tphl {delay:.3f} ps, "
                     f"tplh {float(text.split('tplh = ')[1].split()[0]) * 1e12:.3f} ps, peak supply current "
                     f"{-peak['i(vdd)'] * 1e6:.4f} uA at {peak['vin']} V")


def rlc_step(out, ja, program, facts):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    plots, _ = deck(program, "rlc_step")
    r, l, c = 12.6491106, 1e-3, 1e-6
    w0 = 1 / math.sqrt(l * c)
    zeta = r / 2 * math.sqrt(c / l)
    a, wd = zeta * w0, w0 * math.sqrt(1 - zeta * zeta)
    exact = lambda u: 1 - math.exp(-a * u) * (math.cos(wd * u) + a / wd * math.sin(wd * u))
    s = Svg(860, 384, t("Step response and poles of a series RLC circuit", "直列 RLC 回路のステップ応答と極"),
            t("Left: the capacitor voltage overshoots to 1.527 V at 101 microseconds and rings down to 1 V inside the envelope "
              "of exp(-zeta w0 t). Right: the two poles of .PZ in the complex plane, at minus 6325 plus and minus j 30984 per "
              "second; their distance from the origin is w0 and their real part sets the decay.",
              "左：容量の電圧は 101 µs で 1.527 V まで行き過ぎ、exp(−ζω0 t) の包絡線の中で振動しながら 1 V に落ち着く。右：.PZ が"
              "求めた二つの極。複素平面の −6325 ± j30984 /s にあり、原点からの距離が ω0、実部が減衰の速さを決める。"))
    rows = plots["Transient Analysis"]
    p = Plot(s, 74, 58, 420, 256, (0, 1), (0, 1.8), ytitle_dx=44)
    p.frame([(k / 5, f"{k / 5:.1f}") for k in range(6)], [(k * 0.5, f"{k * 0.5:.1f}") for k in range(4)], t("time [ms]", "時刻 [ms]"), "v(out) [V]")
    s.line(p.X(0), p.Y(1), p.X(1), p.Y(1), stroke=RULE, dash="4 3")
    for sign in (1, -1):
        p.curve([(u * 1e3, 1 + sign * math.exp(-a * u) / math.sqrt(1 - zeta ** 2)) for u in linspace(0.00004 if sign > 0 else 0, 1e-3, 150)
                 if 0 <= 1 + sign * math.exp(-a * u) / math.sqrt(1 - zeta ** 2) <= 1.8], C_TRAP, dash="6 4", width=1.5)
    p.curve(columns(rows, "time", "v(out)", 1e3), C_BE)
    top = max(rows, key=lambda row: row["v(out)"])
    s.dot(p.X(top["time"] * 1e3), p.Y(top["v(out)"]), C_BE)
    s.text(p.X(top["time"] * 1e3) + 12, p.Y(top["v(out)"]) - 2, f"{top['v(out)']:.4f} V, {top['time'] * 1e6:.1f} µs", size=12.5, weight="bold")
    s.text(74, 24, t("Step response (.TRAN)", "ステップ応答（.TRAN）"), size=14, weight="bold")
    s.legend(74, 44, [("v(out)", C_BE, None), (t("envelope, exp(−ζω₀t)", "包絡線 exp(−ζω₀t)"), C_TRAP, "6 4")])
    q = Plot(s, 590, 58, 240, 256, (-40, 10), (-40, 40), ytitle_dx=40)
    q.frame([(k, minus(str(k))) for k in range(-40, 11, 10)], [(k, minus(str(k))) for k in range(-40, 41, 20)], t("real part [10³/s]", "実部 [10³/s]"),
            t("imaginary part [10³/s]", "虚部 [10³/s]"), zero=0)
    s.line(q.X(0), q.y, q.X(0), q.y + q.h, stroke=RULE)
    for sign in (1, -1):
        px, py = q.X(-a / 1e3), q.Y(sign * wd / 1e3)
        s.line(q.X(0), q.Y(0), px, py, stroke=RULE, dash="3 3")
        for d in (1, -1):
            s.line(px - 6, py - 6 * d, px + 6, py + 6 * d, stroke=C_BE, width=2.5)
    s.text(q.X(-a / 1e3) - 12, q.Y(wd / 1e3) + 4, minus("-6.325 + j30.98"), size=12, anchor="end")
    s.text(q.X(-a / 1e3) - 12, q.Y(-wd / 1e3) + 4, minus("-6.325 - j30.98"), size=12, anchor="end")
    s.text(590, 24, t("Poles (.PZ)", "極（.PZ）"), size=14, weight="bold")
    s.text(590, 44, t("× marks a pole", "× が極"), size=12.5, fill=MUTED)
    s.text(74, 372, t("R = 12.649 Ω, L = 1 mH, C = 1 µF: ω₀ = 31623 /s (5033 Hz) and ζ = 0.2.",
                      "R = 12.649 Ω、L = 1 mH、C = 1 µF：ω₀ = 31623 /s（5033 Hz）、ζ = 0.2。"), size=12.5, fill=MUTED)
    save(s, out, "rlc-step", ja)
    if not ja:
        worst = max(abs(row["v(out)"] - exact(row["time"])) for row in rows)
        facts.append(f"rlc_step: peak {top['v(out)']:.6f} V at {top['time'] * 1e6:.2f} us (exact {exact(math.pi / wd):.6f} V at "
                     f"{math.pi / wd * 1e6:.2f} us), largest difference from the exact solution {worst:.2e} V")


def periodic_rc(out, ja, program, facts):
    """Same source phase, integration method and step, different initial states."""
    def t(en, jp):
        return jp if ja else en

    pss, _ = deck(program, "periodic_rc")
    tran, _ = deck(program, "periodic_rc", lambda text: text.replace(
        ".pss {period} {step}", ".options method=euler\n.tran {step} {period}"))
    s = Svg(880, 368, t("First and steady periods of the same RC circuit", "同じ RC 回路の最初の 1 周期と定常状態の 1 周期"),
            t("The capacitor charges for 50 µs and discharges for 50 µs. The first cycle ends above its starting "
              "voltage. In periodic steady state the two endpoints agree within tolerance. Both axes span 60 mV.",
              "50 µs ずつ充放電する。最初の周期は終点の電圧が始点より高い。定常状態では両端の電圧が許容差内で一致する。"
              "縦軸の幅はどちらも 60 mV。"))
    s.line(440, 18, 440, 346, stroke=GRID)
    panels = [
        (72, tran["Transient Analysis"], 0, C_BE, False, t(".TRAN   First period", ".TRAN   最初の 1 周期")),
        (512, pss["Periodic Steady-State Analysis"], 460, ACCENT, True, t(".PSS   Steady state", ".PSS   定常状態の 1 周期")),
    ]
    for x, rows, base, color, steady, title in panels:
        points = columns(rows, "time", "v(out)", 1e6, 1e3)
        start, peak, end = points[0], max(points, key=lambda pt: pt[1]), points[-1]
        s.text(x, 31, title, size=17, fill=color, weight="bold")
        p = Plot(s, x, 83, 332, 196, (0, 100), (base, base + 60))
        for left, label, fill in [(0, "V(in) = 1 V", BLUE_FILL), (50, "V(in) = 0 V", GREY_FILL)]:
            s.rect(p.X(left), 47, 166, 26, fill=fill)
            s.text(p.X(left + 25), 65, label, anchor="middle")
        p.frame([(v, str(v)) for v in [0, 25, 50, 75, 100]],
                [(v, str(v)) for v in range(base, base + 61, 20)], t("Time [µs]", "時刻 [µs]"), "V(out) [mV]")
        s.line(p.X(50), p.Y(peak[1]), p.X(50), p.Y(base), stroke=RULE, dash="4 4")
        s.line(x, p.Y(end[1]), x + p.w, p.Y(end[1]), stroke=color, dash="5 4")
        p.curve(points, color, width=2.6)
        p.dots([start, peak, end], color, r=4.5)
        for (time, voltage), offset, dy, anchor in [
                (start, 9 if steady else 37, 18 if steady else -9, "start"), (peak, 0, -11, "middle"), (end, -5, 18, "end")]:
            s.text(p.X(time) + offset, p.Y(voltage) + dy, f"{voltage:.2f}", anchor=anchor,
                   fill=color, size=14, weight="bold")
        delta = end[1] - start[1]
        label = (t("Endpoints agree within tolerance", "両端の電圧は許容差内で一致") if steady else
                 t(f"Net change   +{delta:.2f} mV", f"1 周期で {delta:.2f} mV 上昇"))
        s.text(p.X(50), 349, label, anchor="middle", size=14, fill=color, weight="bold")
        if not ja:
            values = ", ".join(f"{v:g} mV at {time:g} µs" for time, v in (start, peak, end))
            facts.append(f"periodic_rc {title}: {values}")
    save(s, out, "periodic-rc", ja)


def rc_step_param(out, ja, program, facts):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    text = (ROOT / "examples" / "rc_step_param.sp").read_text(encoding="utf-8")
    s = Svg(680, 372, t("One netlist, three capacitors", "一つのネットリストで三つの容量"),
            t("The RC step response for 0.5, 1 and 2 microfarads from one netlist with .STEP. The larger the capacitor, the "
              "later the output crosses 0.5 V: at 0.3466, 0.6932 and 1.3863 ms.",
              "一つのネットリストと .STEP で求めた、0.5、1、2 µF の RC のステップ応答。容量が大きいほど、出力が 0.5 V を横切る時刻は"
              "遅い：0.3466、0.6932、1.3863 ms。"))
    p = Plot(s, 72, 52, 580, 256, (0, 5), (0, 1.05))
    p.frame([(k, str(k)) for k in range(6)], [(k / 5, f"{k / 5:.1f}") for k in range(6)], t("time [ms]", "時刻 [ms]"), "v(out) [V]")
    s.line(p.X(0), p.Y(0.5), p.X(5), p.Y(0.5), stroke=RULE, dash="4 3")
    times = []
    for value, color in (("0.5u", C_BE), ("1u", C_TRAP), ("2u", C_TRB)):
        plots, printed = program.plots(text.replace("list 0.5u 1u 2u", f"list {value}"))
        p.curve(columns(plots["Transient Analysis"], "time", "v(out)", 1e3), color)
        t50 = float(printed.split("t50 = ")[1].split()[0]) * 1e3
        times.append(t50)
        s.dot(p.X(t50), p.Y(0.5), color)
        s.line(p.X(t50), p.Y(0.5), p.X(t50), p.Y(0), stroke=RULE, dash="3 3")
    s.legend(72, 32, [(f"{name}: {value:.4f} ms", color, None)
                      for name, value, color in zip(("0.5 µF", "1 µF", "2 µF"), times, (C_BE, C_TRAP, C_TRB))], gap=26)
    s.text(p.X(5), p.Y(0.5) - 8, "t50: v(out) = 0.5 V", size=12, anchor="end")
    save(s, out, "rc-step-param", ja)
    if not ja:
        facts.append("rc_step_param: t50 = " + ", ".join(f"{v:.6f}" for v in times) + " ms; RC ln 2 = " +
                     ", ".join(f"{c * math.log(2):.6f}" for c in (0.5, 1, 2)))


def harmonics(text, signal):
    rows = []
    for line in text.split(f"Signal: {signal}", 1)[1].splitlines():
        fields = line.split()
        if len(fields) == 6 and fields[0].isdigit():
            rows.append((int(fields[0]), float(fields[2])))
        if "THD" in line:
            return rows, float(line.split(":")[1].strip().rstrip("%"))
    raise RuntimeError(f"no harmonics of {signal}")


def square_fourier(out, ja, program, facts):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    plots, text = deck(program, "square_fourier")
    rows = plots["Transient Analysis"]
    series = [(name, color, *harmonics(text, name)) for name, color in (("v(in)", C_TRAP), ("v(out)", C_BE))]
    s = Svg(860, 384, t("A square wave through an RC filter, in time and in harmonics", "RC フィルタを通した方形波の、波形と高調波"),
            t("Left: the last two periods of a 1 kHz square wave of 0 to 1 V and of the rounded output of the filter. Right: "
              "the amplitudes of harmonics 1, 3, 5, 7 and 9 of both. Those of the input fall as 1/n, those of the output "
              "faster. The distortion falls from 42.88 to 16.25 percent.",
              "左：0〜1 V、1 kHz の方形波と、角の取れたフィルタの出力の、最後の 2 周期。右：両方の第 1、3、5、7、9 高調波の振幅。"
              "入力は 1/n で減り、出力はそれより速く減る。ひずみ率は 42.88 % から 16.25 % に下がる。"))
    p = Plot(s, 74, 58, 334, 256, (8, 10), (-0.05, 1.1), ytitle_dx=44)
    p.frame([(8 + k / 2, f"{8 + k / 2:g}") for k in range(5)], [(k / 4, f"{k / 4:g}") for k in range(5)], t("time [ms]", "時刻 [ms]"), "[V]")
    for name, color, _, _ in series:
        p.curve([(x, y) for x, y in columns(rows, "time", name, 1e3) if x >= 8], color)
    s.text(74, 24, t("Waveforms (.TRAN)", "波形（.TRAN）"), size=14, weight="bold")
    s.legend(74, 44, [(name, color, None) for name, color, _, _ in series])
    q = Plot(s, 500, 58, 334, 256, (-0.4, 10), (0, 0.7), ytitle_dx=44)
    q.frame([(n, str(n)) for n in (1, 3, 5, 7, 9)], [(k / 5, f"{k / 5:.1f}") for k in range(4)], t("harmonic", "高調波の次数"),
            t("amplitude [V]", "振幅 [V]"))
    for k, (name, color, values, _) in enumerate(series):
        for n, value in values:
            if n % 2:
                x, y = q.X(n) + (-13 if k == 0 else 1), q.Y(value)
                h = q.y + q.h - y
                rx = min(4, h)
                s.add(f'<path d="M{x:.2f} {y + h:.2f} v{-(h - rx):.2f} q0 {-rx:.2f} {rx:.2f} {-rx:.2f} h{12 - 2 * rx:.2f} '
                      f'q{rx:.2f} 0 {rx:.2f} {rx:.2f} v{h - rx:.2f} Z" fill="{color}"/>')
                if n <= 3:
                    s.text(x + (12 if k == 0 else 0), y - 6, f"{value:.3f}", size=11.5, anchor="end" if k == 0 else "start")
    s.text(500, 24, t("Harmonics (.FOUR)", "高調波（.FOUR）"), size=14, weight="bold")
    s.text(500, 44, "THD: " + ", ".join(f"{name} {thd:.2f} %" for name, _, _, thd in series), size=12.5, fill=MUTED)
    s.text(74, 372, t("The even harmonics are below 1e-8 V. The THD of .FOUR counts harmonics 2 to 9.",
                      "偶数次の高調波は 1e-8 V 未満。.FOUR の THD は第 2 から第 9 高調波まで数える。"), size=12.5, fill=MUTED)
    save(s, out, "square-fourier", ja)
    if not ja:
        for name, _, values, thd in series:
            facts.append(f"square_fourier: {name}: " + ", ".join(f"{n}: {v:.6f}" for n, v in values if n % 2) + f"; THD {thd} %")


def rc_noise(out, ja, program, facts):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    text = (ROOT / "examples" / "rc_noise.sp").read_text(encoding="utf-8")
    s = Svg(720, 404, t("Noise of an RC filter for three resistors", "三つの抵抗での RC フィルタの雑音"),
            t("Output noise density over frequency for 1, 10 and 100 kilohms with 1 pF. A larger resistor has more noise at low "
              "frequency and a lower cutoff, so that the total over all frequencies is the same, about 64 microvolts.",
              "1 pF に 1、10、100 kΩ をつないだときの、周波数に対する出力の雑音の密度。抵抗が大きいほど低い周波数の雑音は増えるが、"
              "遮断周波数は下がるので、全周波数の合計は同じ約 64 µV になる。"))
    p = Plot(s, 82, 58, 600, 262, (1e4, 1e11), (0.01, 100), xlog=True, ylog=True, ytitle_dx=54)
    p.frame([(10.0 ** k, name) for k, name in zip(range(4, 12), ("10k", "100k", "1M", "10M", "100M", "1G", "10G", "100G"))],
            [(10.0 ** k, f"{10.0 ** k:g}") for k in range(-2, 3)], t("frequency [Hz]", "周波数 [Hz]"), "[nV/√Hz]")
    names = []
    for value, color in (("1k", C_BE), ("10k", C_TRAP), ("100k", C_TRB)):
        _, printed = program.plots(text.replace("R1 in out 1k", f"R1 in out {value}"))
        rows = program.numbers(printed, "Noise Analysis")
        p.curve([(row[0], row[1] * 1e9) for row in rows if row[1] > 1e-11 and row[0] >= 1e4], color)
        total = float(printed.split("onoise_total = ")[1].split()[0]) * 1e6
        names.append((f"{value[:-1]} kΩ: {total:.2f} µV", color, None))
        if not ja:
            facts.append(f"rc_noise: R = {value}: {rows[0][1] * 1e9:.5f} nV/sqrt(Hz) at {rows[0][0]:g} Hz, total {total:.4f} uV")
    s.text(82, 24, t("Output noise of R and 1 pF, with the total over the sweep", "R と 1 pF の出力の雑音と、掃引範囲の合計"), size=14, weight="bold")
    s.legend(82, 44, names, gap=24)
    s.text(82, 376, t("The total for an unlimited band is √(kT/C) = 64.37 µV for every R.", "帯域を限らない合計は、R によらず √(kT/C) = 64.37 µV。"),
           size=12.5, fill=MUTED)
    s.text(82, 396, t("The sweep of the example ends at 100 GHz.", "例題の掃引は 100 GHz まで。"), size=12.5, fill=MUTED)
    save(s, out, "rc-noise", ja)


def tline_reflection(out, ja, program, facts):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    plots, _ = deck(program, "tline_reflection")
    rows = plots["Transient Analysis"]
    s = Svg(860, 492, t("Reflections on a mismatched line", "整合していない線路の反射"),
            t("Top: a source with 25 ohms drives a line of 50 ohms and 10 ns that ends in 150 ohms. Bottom left: the wave "
              "bounces between the ends; each arrow gives its height, 2/3 V, then 1/3 V, minus 1/9 V and minus 1/18 V. Bottom "
              "right: the voltages at both ends step every 20 ns and settle at 0.857 V.",
              "上：25 Ω の電源が、50 Ω、10 ns の線路を通して 150 Ω の負荷を駆動する。左下：波は両端の間を往復する。矢印の値は波の"
              "高さで、2/3 V、1/3 V、−1/9 V、−1/18 V と続く。右下：両端の電圧は 20 ns ごとに段になって変わり、0.857 V に落ち着く。"))
    marker(s, "wave", C_BE)
    marker(s, "back", C_TRAP)
    y = 52
    s.line(60, y, 120, y, width=2)
    s.rect(120, y - 8, 44, 16, fill="#fff", stroke=AXIS, width=2, rx=2)
    s.text(142, y - 16, "RS  25 Ω", anchor="middle", size=12.5)
    s.line(164, y, 260, y, width=2)
    s.rect(260, y - 14, 300, 28, fill=GREY_FILL, stroke=AXIS, width=2, rx=14)
    s.text(410, y + 5, "T1:  Z0 = 50 Ω,  TD = 10 ns", anchor="middle", size=12.5)
    s.line(560, y, 680, y, width=2)
    s.line(680, y, 680, y + 12, width=2)
    s.rect(672, y + 12, 16, 40, fill="#fff", stroke=AXIS, width=2, rx=2)
    s.line(680, y + 52, 680, y + 62, width=2)
    ground(s, 680, y + 62)
    s.text(698, y + 36, "RL  150 Ω", size=12.5)
    s.add(f'<circle cx="60" cy="{y + 32}" r="18" fill="#fff" stroke="{AXIS}" stroke-width="2"/>')
    s.text(60, y + 29, "+", anchor="middle")
    s.text(60, y + 44, "−", anchor="middle")
    s.line(60, y, 60, y + 14, width=2)
    s.line(60, y + 50, 60, y + 62, width=2)
    ground(s, 60, y + 62)
    s.text(86, y + 37, t("V1: 0 to 1 V", "V1：0 → 1 V"), size=12.5)
    for x, name in ((212, "near"), (620, "far")):
        s.dot(x, y, C_BE, r=5)
        s.text(x, y - 12, name, anchor="middle", weight="bold", fill=C_BE)
    # lattice
    s.text(20, 160, t("The wave between the ends", "両端の間を往復する波"), size=14, weight="bold")
    left, right, top, per = 74, 300, 200, 2.1
    for x, name in ((left, "near"), (right, "far")):
        s.line(x, top, x, top + 100 * per, width=2)
        s.text(x, top - 8, name, anchor="middle", size=12)
    for k in range(0, 101, 20):
        s.line(left - 4, top + k * per, left, top + k * per)
        s.text(left - 8, top + k * per + 4, str(k), size=12, anchor="end", fill=MUTED)
    s.text(24, top + 50 * per, t("time [ns]", "時刻 [ns]"), anchor="middle", rot=-90)
    height = 2 / 3
    for k, name in enumerate(("2/3 V", "1/3 V", "−1/9 V", "−1/18 V", "1/54 V", "1/108 V")):
        y0, y1 = top + 10 * k * per, top + 10 * (k + 1) * per
        forward = k % 2 == 0
        arrow(s, [(left + 3, y0), (right - 4, y1 - 1)] if forward else [(right - 3, y0), (left + 4, y1 - 1)],
              color=C_BE if forward else C_TRAP, name="wave" if forward else "back", width=2)
        s.text((left + right) / 2 + (26 if forward else -26), (y0 + y1) / 2 - 5, name, size=12, anchor="start" if forward else "end")
        height *= 0.5 if forward else -1 / 3
    # waveforms
    p = Plot(s, 470, 200, 360, 210, (0, 100), (0, 1.1), ytitle_dx=44)
    p.frame([(k, str(k)) for k in range(0, 101, 20)], [(k / 4, f"{k / 4:g}") for k in range(5)], t("time [ns]", "時刻 [ns]"), "[V]")
    s.line(p.X(0), p.Y(150 / 175), p.X(100), p.Y(150 / 175), stroke=RULE, dash="4 3")
    p.curve(columns(rows, "time", "v(near)", 1e9), C_TRAP)
    p.curve(columns(rows, "time", "v(far)", 1e9), C_BE)
    s.text(420, 160, t("The voltages at the ends (.TRAN)", "両端の電圧（.TRAN）"), size=14, weight="bold")
    s.legend(470, 184, [("v(near)", C_TRAP, None), ("v(far)", C_BE, None), (t("final 0.857 V", "最終値 0.857 V"), RULE, "4 3")])
    s.text(20, 480, t("Reflection: (150 − 50)/(150 + 50) = 1/2 at the far end, (25 − 50)/(25 + 50) = −1/3 at the near end.",
                      "反射係数：far 側は (150 − 50)/(150 + 50) = 1/2、near 側は (25 − 50)/(25 + 50) = −1/3。"), size=12.5, fill=MUTED)
    save(s, out, "tline-reflection", ja)
    if not ja:
        for name, moments in (("v(near)", (5, 25, 45, 65)), ("v(far)", (15, 35, 55, 75))):
            curve = columns(rows, "time", name, 1e9)
            facts.append(f"tline_reflection: {name}: " + ", ".join(f"{at(curve, m):.6f} V at {m} ns" for m in moments))


def measure_anatomy(out, ja, program, facts):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    text = ("delay\nV1 in 0 PULSE(0 1 1m 1n 1n 4m 10m)\nR1 in out 1k\nC1 out 0 1u\n.tran 5u 10m\n"
            ".measure tran tdelay TRIG v(in) VAL=0.5 RISE=1 TARG v(out) VAL=0.5 RISE=1\n"
            ".measure tran t90 WHEN v(out)=0.9\n.measure tran vat FIND v(out) AT=6m\n.measure tran vmax MAX v(out)\n"
            ".measure tran vavg AVG v(out) FROM=0 TO=10m\n.end\n")
    plots, printed = program.plots(text)
    value = {name: float(printed.split(f"{name} = ")[1].split()[0]) for name in ("tdelay", "t90", "vat", "vmax", "vavg")}
    s = Svg(860, 440, t("What .MEASURE reads from a waveform", ".MEASURE が波形から読み取るもの"),
            t("A pulse and the output of an RC circuit. TRIG and TARG give the time between two crossings, WHEN the time of one "
              "crossing, FIND with AT the value at a time, MAX the largest value and AVG the mean over the interval.",
              "パルスと、RC 回路の出力。TRIG と TARG は二つの交差の間の時間、WHEN は一つの交差の時刻、FIND と AT はある時刻の値、"
              "MAX は最大値、AVG は区間の平均を与える。"))
    rows = plots["Transient Analysis"]
    p = Plot(s, 74, 46, 756, 250, (0, 10), (0, 1.12), ytitle_dx=44)
    p.frame([(k, str(k)) for k in range(11)], [(k / 4, f"{k / 4:g}") for k in range(5)], t("time [ms]", "時刻 [ms]"), "[V]")
    marker(s, "ink", AXIS)
    p.curve(columns(rows, "time", "v(in)", 1e3), C_TRAP)
    p.curve(columns(rows, "time", "v(out)", 1e3), C_BE)
    s.line(p.X(0), p.Y(value["vavg"]), p.X(10), p.Y(value["vavg"]), stroke=C_TRB, width=2, dash="6 4")
    trig, targ = 1.0, 1.0 + value["tdelay"] * 1e3
    for x in (trig, targ):
        s.dot(p.X(x), p.Y(0.5), AXIS)
    s.line(p.X(targ), p.Y(0.5), p.X(targ), p.Y(0.2), stroke=RULE, dash="3 3")
    s.line(p.X(trig), p.Y(0.26), p.X(targ) - 1, p.Y(0.26), width=1.5, extra=' marker-end="url(#ink)"')
    points = [(targ, 0.5, "1", 12, 5), (value["t90"] * 1e3, 0.9, "2", 10, 16), (6.0, value["vat"], "3", 12, 5),
              (5.0, value["vmax"], "4", -4, -12)]
    s.text(p.X(targ) + 8, p.Y(0.26) + 4, "1", size=13, weight="bold")
    for x, y, number, dx, dy in points[1:]:
        s.dot(p.X(x), p.Y(y), AXIS)
        s.text(p.X(x) + dx, p.Y(y) + dy, number, size=13, weight="bold")
    s.text(p.X(9.7), p.Y(value["vavg"]) - 8, "5", size=13, weight="bold")
    s.legend(74, 30, [("v(in)", C_TRAP, None), ("v(out)", C_BE, None), (t("average", "平均"), C_TRB, "6 4")])
    lines = [("1", "tdelay TRIG v(in) VAL=0.5 RISE=1 TARG v(out) VAL=0.5 RISE=1", f"{value['tdelay'] * 1e3:.4f} ms"),
             ("2", "t90 WHEN v(out)=0.9", f"{value['t90'] * 1e3:.4f} ms"),
             ("3", "vat FIND v(out) AT=6m", f"{value['vat']:.4f} V"),
             ("4", "vmax MAX v(out)", f"{value['vmax']:.4f} V"),
             ("5", "vavg AVG v(out) FROM=0 TO=10m", f"{value['vavg']:.4f} V")]
    for k, (number, line, result) in enumerate(lines):
        y = 354 + 19 * k
        s.text(74, y, number, weight="bold")
        s.add(f'<text x="96" y="{y}" font-size="12.5" font-family="ui-monospace, Menlo, Consolas, monospace">.measure tran {esc(line)}</text>')
        s.text(830, y, result, anchor="end", weight="bold")
    save(s, out, "measure-anatomy", ja)
    if not ja:
        facts.append("measure: " + ", ".join(f"{name} = {v:.6g}" for name, v in value.items()) +
                     f"; exact tdelay {math.log(2):.6f} ms, t90 {1 + math.log(10):.6f} ms, vmax {1 - math.exp(-4):.6f}, "
                     f"vat {(1 - math.exp(-4)) * math.exp(-1):.6f}, vavg {(4 - (1 - math.exp(-4)) + (1 - math.exp(-4)) * (1 - math.exp(-5))) / 10:.6f}")


def monte_carlo(out, ja, program, facts):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    values, printed = program.monte_carlo((ROOT / "examples" / "rc_monte_carlo.sp").read_text(encoding="utf-8"))
    values = values["fc"]
    mean, deviation = (float(v) for v in printed.split("fc\t2000\t")[1].split("\t")[:2])
    nominal, width, low, high = 1 / (2 * math.pi * 1e3 * 100e-9), 30.0, 1290.0, 1920.0
    counts = [sum(low + k * width <= v < low + (k + 1) * width for v in values) for k in range(21)]
    sigma = nominal * math.hypot(0.02, 0.05)
    s = Svg(680, 382, t("Monte Carlo: how a tolerance spreads", "モンテカルロ解析：部品のばらつきの現れ方"),
            t(f"Histogram of the cutoff frequency of an RC low-pass in 2000 runs, with R and C varying by 2 and 5 percent. "
              f"The bars follow the normal curve of the linear estimate, 85.7 Hz wide around 1591.55 Hz; the runs give a "
              f"mean of {mean:g} Hz and a standard deviation of {deviation:.1f} Hz.",
              f"R が 2 %、C が 5 % ばらつく RC 低域通過フィルタの、2000 回のカットオフ周波数のヒストグラム。棒は、線形の"
              f"見積もり（1591.55 Hz を中心に標準偏差 85.7 Hz の正規分布）の曲線に沿う。2000 回の平均は {mean:g} Hz、標準偏差は"
              f" {deviation:.1f} Hz。"))
    p = Plot(s, 72, 58, 580, 256, (low, high), (0, 320))
    p.frame([(v, str(v)) for v in range(1300, 1901, 100)], [(v, str(v)) for v in range(0, 301, 50)],
            t("cutoff frequency [Hz]", "カットオフ周波数 [Hz]"), t("runs per 30 Hz", "30 Hz ごとの回数"))
    for k, count in enumerate(counts):
        if count:
            x, y = p.X(low + k * width) + 1, p.Y(count)
            s.rect(x, y, p.X(low + (k + 1) * width) - 1 - x, p.Y(0) - y, fill=BLUE_LINE, stroke=BLUE_LINE, width=0, rx=0)
    p.curve([(v, len(values) * width / (sigma * math.sqrt(2 * math.pi)) * math.exp(-0.5 * ((v - nominal) / sigma) ** 2))
             for v in linspace(low, high, 200)], C_REF)
    s.line(p.X(nominal), p.Y(0), p.X(nominal), p.Y(312), stroke=RULE, dash="4 3")
    s.text(p.X(nominal) + 8, p.Y(306), t("nominal: 1591.55 Hz", "公称値：1591.55 Hz"), size=12, fill=MUTED)
    s.rect(72, 22, 26, 12, fill=BLUE_LINE, stroke=BLUE_LINE, width=0, rx=0)
    s.text(104, 32, t("kirimaspice, 2000 runs", "kirimaspice、2000 回"), size=12.5)
    s.line(290, 28, 316, 28, stroke=C_REF, width=2)
    s.text(322, 32, t("estimate: 5.385 % of the nominal value", "見積もり：公称値の 5.385 %"), size=12.5)
    save(s, out, "monte-carlo", ja)
    if not ja:
        facts.append(f"rc_monte_carlo: mean {mean:g} Hz, standard deviation {deviation:g} Hz, "
                     f"{sum(abs(v - nominal) < 2 * sigma for v in values) / len(values):.3f} within two of the estimate")


def bandgap(out, ja, program, facts):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    rows, _ = program.run((ROOT / "examples" / "bandgap_reference.sp").read_text(encoding="utf-8"))
    temperature = [row["temp"] for row in rows]
    falling = [row["v(p)"] for row in rows]
    rising = [9.2 * (row["v(p)"] - row["v(e)"]) for row in rows]
    total = [row["v(ref)"] for row in rows]
    spread, peak = 1e3 * (max(total) - min(total)), temperature[total.index(max(total))]
    s = Svg(860, 350, t("Two slopes that cancel", "打ち消し合う 2 つの傾き"),
            t(f"Left, over -40 to 125 degrees Celsius: V(p) falls from {falling[0]:.3f} to {falling[-1]:.3f} V, and 9.2 times "
              f"the difference V(p) - V(e) rises from {rising[0]:.3f} to {rising[-1]:.3f} V. Right: their sum V(ref) stays "
              f"within {spread:.2f} mV of 1.191 V and is largest near {peak:.0f} degrees.",
              f"左は −40 °C から 125 °C までの電圧。V(p) は {falling[0]:.3f} V から {falling[-1]:.3f} V に下がり、V(p) − V(e) の "
              f"9.2 倍は {rising[0]:.3f} V から {rising[-1]:.3f} V に上がる。右は 2 つの和の V(ref)。変化は {spread:.2f} mV で、"
              f"{peak:.0f} °C の付近で最大の 1.191 V になる。"))
    ticks = [(v, str(v).replace("-", "−")) for v in range(-40, 121, 40)]
    axis = t("temperature [°C]", "温度 [°C]")
    p = Plot(s, 66, 46, 330, 236, (-40, 125), (0.3, 0.9))
    p.frame(ticks, [(v / 10, f"{v / 10:.1f}") for v in range(3, 10)], axis, t("voltage [V]", "電圧 [V]"))
    p.curve(list(zip(temperature, falling)), C_BE)
    p.curve(list(zip(temperature, rising)), C_TRAP)
    s.text(p.X(-30), p.Y(0.83), t("V(p), the junction", "V(p)（接合の電圧）"), size=12.5, fill=C_BE)
    s.text(p.X(-30), p.Y(0.345), "9.2 × (V(p) − V(e))", size=12.5, fill=C_TRAP)
    q = Plot(s, 500, 46, 330, 236, (-40, 125), (1.186, 1.192))
    q.frame(ticks, [(1.186 + k / 1000, f"{1.186 + k / 1000:.3f}") for k in range(7)], axis, t("voltage [V]", "電圧 [V]"))
    q.curve(list(zip(temperature, total)), C_REF)
    s.text(q.X(42), q.Y(1.1885), t(f"V(ref), the sum: {spread:.2f} mV of change", f"和の V(ref)。変化は {spread:.2f} mV"), size=12.5,
           anchor="middle", fill=C_REF)
    s.text(66, 24, t("Two voltages with opposite slopes", "傾きが逆の 2 つの電圧"), weight="bold")
    s.text(500, 24, t("Their sum, on a scale 100 times as fine", "2 つの和（縦軸は 100 倍に拡大）"), weight="bold")
    save(s, out, "bandgap", ja)
    if not ja:
        facts.append(f"bandgap: V(ref) {min(total):.6g} to {max(total):.6g} V, largest at {peak:g} C")


def bjt_distortion(out, ja, program, facts):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    text = (ROOT / "examples" / "bjt_distortion.sp").read_text(encoding="utf-8")
    vt = 1.380649e-23 * 300.15 / 1.602176634e-19
    hd2 = lambda x: 100 * 1e-3 / (4 * vt) / (1 + x) ** 2  # noqa: E731
    hd3 = lambda x: 100 * (1e-3 / vt) ** 2 / 24 * abs(1 - 2 * x) / (1 + x) ** 4  # noqa: E731
    s = Svg(860, 372, t("Distortion of a bipolar stage", "バイポーラトランジスタの段のひずみ"),
            t("Left: second and third harmonic in percent of the signal against gm times RE, from 0 to 2. Both fall as RE grows, "
              "and the third vanishes at one half. Points of the program lie on the lines of the formulas. Right: both over "
              "frequency relative to their value at low frequency. Above the 159 kHz of the load the second falls to a half and "
              "the third to a third.",
              "左：信号に対する 2 次と 3 次の高調波の比（%）と、0 から 2 までの gm × RE の関係。RE が大きいほどどちらも下がり、3 次は 1/2 で 0 になる。"
              "プログラムの点は式の線に乗る。右：低い周波数での値を 1 とした、両方の周波数特性。負荷の 159 kHz より上では、2 次は半分に、"
              "3 次は 3 分の 1 に下がる。"))
    p = Plot(s, 82, 60, 330, 236, (0, 2), (1e-5, 2), ylog=True, ytitle_dx=58)
    p.frame([(k / 2, f"{k / 2:g}") for k in range(5)], [(10.0 ** k, f"{10.0 ** k:.{-k}f}") for k in range(-5, 1)], "gm × RE",
            t("ratio to the signal [%]", "信号に対する比 [%]"))
    p.curve([(k / 100, hd2(k / 100)) for k in range(201)], C_BE)
    for a, b in ((0, 49), (51, 200)):
        p.curve([(k / 100, hd3(k / 100)) for k in range(a, b + 1) if hd3(k / 100) > 1e-5], C_TRAP)
    for x in (0.25, 0.75, 1.0, 1.5, 2.0):
        _, printed = program.plots(text.replace("RE e2 x 25.865", f"RE e2 x {x * vt / 1e-3:.9g}"))
        row = program.numbers(printed, "Distortion Ratios to f1 (%)")[0]
        p.dots([(x, row[3])], C_BE)
        p.dots([(x, row[4])], C_TRAP)
        if x == 0.25:
            p.dots([(0, row[1])], C_BE)
            p.dots([(0, row[2])], C_TRAP)
        if not ja:
            facts.append(f"bjt_distortion: gm*RE = {x:g}: HD2 {row[3]:.6g} % (formula {hd2(x):.6g}), HD3 {row[4]:.6g} % ({hd3(x):.6g})")
    s.text(82, 24, t("A resistor in the emitter, at 1 kHz", "エミッタの抵抗の効果（1 kHz）"), size=14, weight="bold")
    names = [(t("second harmonic", "2 次の高調波"), C_BE, None), (t("third harmonic", "3 次の高調波"), C_TRAP, None)]
    s.legend(82, 44, names, gap=t(24, 44))
    q = Plot(s, 500, 60, 330, 236, (1e3, 1e7), (0, 1.1), xlog=True, ytitle_dx=44)
    q.frame([(1e3, "1k"), (1e4, "10k"), (1e5, "100k"), (1e6, "1M"), (1e7, "10M")], [(k / 4, f"{k / 4:g}") for k in range(5)],
            t("frequency of the signal [Hz]", "信号の周波数 [Hz]"), t("relative to 1 kHz", "1 kHz での値に対する比"))
    _, printed = program.plots(text.replace(".disto dec 1 ", ".disto dec 20 "))
    rows = program.numbers(printed, "Distortion Ratios to f1 (%)")
    for column, color, level in ((1, C_BE, "1/2"), (2, C_TRAP, "1/3")):
        q.curve([(row[0], row[column] / rows[0][column]) for row in rows], color)
        s.text(q.X(9e6), q.Y(rows[-1][column] / rows[0][column]) - 9, level, size=12.5, anchor="end")
    corner = 1 / (2 * math.pi * 1e3 * 1e-9)
    s.line(q.X(corner), q.Y(0), q.X(corner), q.Y(1.1), stroke=RULE, dash="4 3")
    s.text(q.X(corner) + 8, q.Y(1.03), "1/(2πRC) = 159 kHz", size=12.5)
    s.text(500, 24, t("The load damps the harmonics more", "負荷は高調波をより強く減らす"), size=14, weight="bold")
    s.legend(500, 44, names, gap=t(24, 44))
    s.text(82, 360, t("Lines on the left: formulas. Points: the program. Signal: 1 mV at the base, 1 mA in the transistor.",
                      "左の線は式、点はプログラムの値。信号はベースに 1 mV、トランジスタの電流は 1 mA。"), size=12.5, fill=MUTED)
    save(s, out, "bjt-distortion", ja)


CHANNEL_DELAY = """The delay of the charge of a BSIM4 channel
VG g 0 0 PULSE(0 1.2 20p 20p 20p 100p) AC 1
VD0 d0 0 1
VD1 d1 0 1
VG0 g g0 0
VG1 g g1 0
M0 d0 g0 0 0 nch W=10u L=1u
M1 d1 g1 0 0 nch W=10u L=1u ACNQSMOD=1 TRNQSMOD=1
.MODEL nch NMOS (LEVEL=54 VERSION=4.8.3 VTH0=0.4)
.TRAN 0.1p 100p
.END
"""


def channel_delay(out, ja, program, facts):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    tran = program.plots(CHANNEL_DELAY)[0]["Transient Analysis"]
    small = CHANNEL_DELAY.replace("VG g 0 0 PULSE(0 1.2 20p 20p 20p 100p)", "VG g 0 1.2")
    small = small.replace(".TRAN 0.1p 100p", ".AC DEC 20 100meg 1000g\n.PRINT AC IM(VD0) IM(VD1)")
    ac = program.numbers(program.plots(small)[1], "AC Analysis Table")  # the frequency and both currents
    s = Svg(860, 372, t("A BSIM4 transistor with and without the delay of its channel", "チャネルの遅れを入れた BSIM4 と入れない BSIM4"),
            t("Left: the gate current of a transistor 1 micrometre long while its gate rises by 1.2 V in 20 ps. Without the "
              "delay the current ends with the edge. With it the current starts later and flows on after the edge. Right: "
              "the magnitude of the drain current for 1 V at the gate over the frequency. At high frequencies it rises by the "
              "capacitance of the channel, from 2.3 mA to 24.8 mA at 100 GHz without the delay and to 10.7 mA with it.",
              "左：長さ 1 µm のトランジスタのゲートを 20 ps で 1.2 V 上げたときのゲート電流。遅れがなければ、電流はエッジと同時に"
              "終わる。遅れがあると、遅れて立ち上がり、エッジのあとにも流れる。右：ゲートに 1 V の信号を加えたときのドレイン電流の"
              "大きさと周波数。高い周波数ではチャネルの容量のために大きくなる。2.3 mA から、100 GHz では、遅れがなければ 24.8 mA、"
              "あれば 10.7 mA になる。"))
    p = Plot(s, 74, 58, 334, 236, (0, 80), (0, 7), ytitle_dx=44)
    p.frame([(k, str(k)) for k in range(0, 81, 20)], [(k, str(k)) for k in range(0, 7, 2)], t("time [ps]", "時刻 [ps]"),
            t("gate current [mA]", "ゲート電流 [mA]"))
    for k, color in ((0, C_TRAP), (1, C_BE)):
        p.curve([(x, y) for x, y in columns(tran, "time", f"i(vg{k})", 1e12, 1e3) if x <= 80], color)
    s.text(74, 24, t("Gate current for an edge of 20 ps (.TRAN)", "20 ps のエッジでのゲート電流（.TRAN）"), size=14, weight="bold")
    s.legend(74, 44, [("TRNQSMOD=0", C_TRAP, None), ("TRNQSMOD=1", C_BE, None)])
    q = Plot(s, 500, 58, 334, 236, (0.1, 100), (0, 26), xlog=True, ytitle_dx=44)
    q.frame([(0.1, "0.1"), (1, "1"), (10, "10"), (100, "100")], [(k, str(k)) for k in range(0, 26, 5)],
            t("frequency [GHz]", "周波数 [GHz]"), t("drain current for 1 V [mA]", "1 V あたりのドレイン電流 [mA]"))
    for k, color in ((0, C_TRAP), (1, C_BE)):
        q.curve([(row[0] / 1e9, row[1 + k] * 1e3) for row in ac if row[0] <= 1.001e11], color)
    s.text(500, 24, t("Drain current over the frequency (.AC)", "ドレイン電流の周波数特性（.AC）"), size=14, weight="bold")
    s.legend(500, 44, [("ACNQSMOD=0", C_TRAP, None), ("ACNQSMOD=1", C_BE, None)])
    s.text(74, 356, t("W = 10 µm, L = 1 µm, drain at 1 V; on the right the gate is at 1.2 V.",
                      "W = 10 µm、L = 1 µm、ドレインは 1 V。右の図のゲートは 1.2 V。"), size=12.5, fill=MUTED)
    save(s, out, "channel-delay", ja)
    if not ja:
        last = max(row["time"] for row in tran if row["i(vg1)"] > 0.01 * max(r["i(vg1)"] for r in tran))
        facts.append(f"channel_delay: gm {ac[0][1]:.6e} and {ac[0][2]:.6e} S, peak gate current "
                     f"{max(r['i(vg0)'] for r in tran) * 1e3:.3f} and {max(r['i(vg1)'] for r in tran) * 1e3:.3f} mA, 1 % of it "
                     f"left at {last * 1e12:.1f} ps, drain current at 100 GHz "
                     f"{[row[1:] for row in ac if abs(row[0] / 1e11 - 1) < 1e-3]} A")


def buck_converter(out, ja, program, facts):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    plots, text = deck(program, "buck_converter", lambda d: d.replace(".end\n", ".save v(sw) i(L1) id(M1) i(D1)\n.end\n"))
    value = {name: float(text.split(f"\n{name} = ")[1].split()[0]) for name in
             ("vout", "ripple", "pin", "pgate", "pload", "pm1", "pd1", "prl", "warmer", "eff")}
    period = [row for row in plots["Transient Analysis"] if 1.979e-3 <= row["time"] <= 1.994e-3]
    time = [(row["time"] - 1.98e-3) * 1e6 for row in period]
    s = Svg(880, 404, t("A buck converter and its losses", "降圧コンバーターとその損失"),
            t(f"Left, over one and a half periods of 10 microseconds: the voltage at the switched node is near 12 V while the "
              f"transistor conducts, for 4.2 microseconds, and a little below 0 V while the diode does. The current of the "
              f"inductor rises in the first part, through the transistor, and falls in the second, through the diode, between "
              f"1.55 and 2.19 A. Right: of {value['pin'] + value['pgate']:.2f} W the load gets {value['pload']:.2f} W; the diode "
              f"takes {value['pd1']:.3f} W, the resistance of the inductor {value['prl']:.3f} W and the transistor {value['pm1']:.3f} W.",
              f"左は、周期 10 µs の 1.5 周期分の波形。トランジスタが導通する 4.2 µs の間、スイッチのノードは 12 V の近くにあり、"
              f"ダイオードが導通する間は 0 V より少し低い。コイルの電流は、前半ではトランジスタを通って増え、後半ではダイオードを通って減り、"
              f"1.55 A と 2.19 A の間を動く。右は電力の行き先。{value['pin'] + value['pgate']:.2f} W のうち {value['pload']:.2f} W が負荷に届き、"
              f"ダイオードで {value['pd1']:.3f} W、コイルの抵抗で {value['prl']:.3f} W、トランジスタで {value['pm1']:.3f} W を失う。"))
    ticks = [(k * 2.5, f"{k * 2.5:g}") for k in range(6)]
    s.text(66, 24, t("The switched node and the two currents", "スイッチのノードの電圧と 2 つの電流"), size=14, weight="bold")
    p = Plot(s, 66, 40, 400, 100, (-1, 14), (-2, 14))
    p.frame(ticks, [(0, "0"), (6, "6"), (12, "12")], "", "V(sw) [V]", zero=0)
    p.curve(list(zip(time, (row["v(sw)"] for row in period))), C_REF)
    q = Plot(s, 66, 196, 400, 140, (-1, 14), (-1.5, 3))
    q.frame(ticks, [(k, minus(str(k))) for k in range(-1, 4)], t("time [µs]", "時刻 [µs]"), t("current [A]", "電流 [A]"), zero=0)
    for name, color in (("i(m1:d)", C_BE), ("i(d1)", C_TRAP)):
        q.curve(list(zip(time, (row[name] for row in period))), color)
    s.legend(66, 182, [(t("id(M1), the transistor", "id(M1)（トランジスタ）"), C_BE, None),
                       (t("i(D1), the diode", "i(D1)（ダイオード）"), C_TRAP, None)], gap=t(24, 60))
    s.text(540, 24, t(f"Where {value['pin'] + value['pgate']:.2f} W go", f"{value['pin'] + value['pgate']:.2f} W の行き先"), size=14, weight="bold")
    s.text(540, 52, t(f"The load R1 gets {value['pload']:.2f} W, {100 * value['eff']:.1f} %. The rest is lost:",
                      f"負荷 R1 に {value['pload']:.2f} W（{100 * value['eff']:.1f} %）。残りは損失："), size=12.5)
    losses = [(t("diode D1", "ダイオード D1"), value["pd1"]), (t("RL, the wire of the inductor", "コイルの巻線の抵抗 RL"), value["prl"]),
              (t("transistor M1 and RG", "トランジスタ M1 と RG"), value["pm1"])]
    for k, (name, watts) in enumerate(losses):
        y = 84 + 62 * k
        s.text(540, y, name, size=12.5)
        s.rect(540, y + 8, 580 * watts, 20, fill=C_BE)
        s.line(540, y + 5, 540, y + 31, stroke=AXIS)
        s.text(548 + 580 * watts, y + 23, f"{watts:.3f} W", size=12.5)
    s.text(540, 296, t(f"D1 becomes {value['warmer']:.1f} °C warmer: 60 K/W × {value['pd1']:.3f} W",
                       f"D1 の温度上昇は {value['warmer']:.1f} °C（60 K/W × {value['pd1']:.3f} W）"), size=12.5)
    s.text(66, 392, t("The two currents add up to that of L1. The peaks when M1 turns on charge the capacitance of D1.",
                      "2 つの電流の和が L1 の電流になる。M1 がオンになるときの細い山は、D1 の容量を充電する電流。"), size=12.5, fill=MUTED)
    save(s, out, "buck-converter", ja)
    if not ja:
        currents = [row["i(l1)"] for row in period]
        facts.append("buck_converter: " + ", ".join(f"{k} {v:g}" for k, v in value.items()) +
                     f", i(L1) {min(currents):.4g} to {max(currents):.4g} A")


def gm_over_id(out, ja, program, facts):
    t = (lambda en, jp: jp) if ja else (lambda en, jp: en)
    _, text = program.plots((ROOT / "examples" / "gm_over_id.sp").read_text(encoding="utf-8"))
    rows = program.numbers(text, "DC Sweep Table")  # VGS, ID, gm, gm/ID, VTH
    value = {name: float(text.split(f"\n{name} = ")[1].split()[0]) for name in ("vgs", "idrain", "gain", "current", "width")}
    limit = 1.602176634e-19 / (1.380649e-23 * 300.15)
    s = Svg(860, 372, t("Sizing a transistor by gm/ID", "gm/ID でトランジスタの寸法を決める"),
            t(f"Left: gm over ID of a transistor against its gate voltage from 0.2 to 1.2 V. It is {rows[0][3]:.1f} per volt in "
              f"weak inversion, below the limit of {limit:.1f}, passes 15 at {value['vgs']:.3f} V and falls to {rows[-1][3]:.1f}. "
              f"Right: the same values against the current per micrometre of width, on a logarithmic scale. At 15 per volt "
              f"the current is {value['idrain'] * 1e6 / 10:.2f} microampere per micrometre.",
              f"左：ゲート電圧 0.2 V から 1.2 V までのトランジスタの gm/ID。弱反転では {rows[0][3]:.1f} /V で、上限の {limit:.1f} /V より"
              f"低い。{value['vgs']:.3f} V で 15 /V になり、1.2 V では {rows[-1][3]:.1f} /V まで下がる。右：同じ値と、幅 1 µm あたりの電流の"
              f"関係（横軸は対数）。15 /V での電流は 1 µm あたり {value['idrain'] * 1e6 / 10:.2f} µA。"))
    ticks = [(k, str(k)) for k in range(0, 41, 10)]
    ytitle = "gm/ID [1/V]"
    p = Plot(s, 74, 46, 334, 252, (0.2, 1.2), (0, 42), ytitle_dx=44)
    p.frame([(k / 5, f"{k / 5:.1f}") for k in range(1, 7)], ticks, "VGS [V]", ytitle)
    s.line(p.X(0.2), p.Y(limit), p.X(1.2), p.Y(limit), stroke=RULE, dash="4 3")
    s.text(p.X(1.2), p.Y(limit) + 18, t(f"q/kT = {limit:.1f} /V, the limit", f"上限の q/kT = {limit:.1f} /V"), size=12.5, anchor="end")
    p.curve([(row[0], row[3]) for row in rows], C_BE)
    p.dots([(value["vgs"], 15)], C_BE)
    s.text(p.X(value["vgs"]) + 12, p.Y(15) - 6, t(f"15 /V at {value['vgs']:.3f} V", f"{value['vgs']:.3f} V で 15 /V"), size=12.5)
    s.text(74, 24, t("Efficient at a low gate voltage", "ゲート電圧が低いほど効率がよい"), size=14, weight="bold")
    q = Plot(s, 500, 46, 334, 252, (1e-4, 1e3), (0, 42), xlog=True, ytitle_dx=44)
    q.frame([(1e-4, "0.0001"), (1e-2, "0.01"), (1, "1"), (100, "100")], ticks, "ID/W [µA/µm]", ytitle)
    q.curve([(row[1] * 1e6 / 10, row[3]) for row in rows], C_BE)
    density = value["idrain"] * 1e6 / 10
    q.dots([(density, 15)], C_BE)
    s.text(q.X(density) - 12, q.Y(15) + 14, t(f"15 /V at {density:.2f} µA/µm", f"{density:.2f} µA/µm で 15 /V"), size=12.5, anchor="end")
    s.text(500, 24, t("The width follows from the current", "電流から幅が決まる"), size=14, weight="bold")
    s.text(74, 360, t(f"For gm = 1 mS at 15 /V: ID = 1 mS / 15 = {value['current'] * 1e6:.1f} µA, and W = {value['current'] * 1e6:.1f} / "
                      f"{density:.2f} = {value['width'] * 1e6:.2f} µm.",
                      f"15 /V で gm = 1 mS にするには、ID = 1 mS / 15 = {value['current'] * 1e6:.1f} µA、W = {value['current'] * 1e6:.1f} / "
                      f"{density:.2f} = {value['width'] * 1e6:.2f} µm。"), size=12.5, fill=MUTED)
    save(s, out, "gm-over-id", ja)
    if not ja:
        facts.append("gm_over_id: " + ", ".join(f"{k} {v:g}" for k, v in value.items()) +
                     f"; gm/ID {rows[0][3]:g} at {rows[0][0]:g} V and {rows[-1][3]:g} at {rows[-1][0]:g} V")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--out", type=Path, default=ROOT / "docs" / "figures", help="directory to write to")
    ap.add_argument("--kirimaspice", type=Path, default=ROOT / "build" / "kirimaspice",
                    help="the program, for the figures from runs")
    ap.add_argument("--skip-runs", action="store_true", help="leave out the figures that need a run")
    args = ap.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    facts = []
    diagrams = [overview, netlist_anatomy, params_subckt, op_fallback, documents_map, transistor_layout, substrate_network,
                local_ci, history_overview, history_berkeley, history_methods, history_lineage]
    plots = [] if args.skip_runs else [rc_step_response, diode_iv, source_waveforms, random_sources]
    examples = [] if args.skip_runs else [four_analyses, cmos_inverter, rlc_step, rc_step_param, periodic_rc,
                                          square_fourier, rc_noise, tline_reflection, measure_anatomy, monte_carlo,
                                          bandgap, bjt_distortion, channel_delay, buck_converter, gm_over_id]
    if plots and not args.kirimaspice.exists():
        print(f"guide_figures: {args.kirimaspice} not found; build it, give --kirimaspice, or pass --skip-runs",
              file=sys.stderr)
        return 1
    program = Program(args.kirimaspice)
    for ja in (False, True):
        for draw in diagrams:
            draw(args.out, ja)
        for draw in examples:
            draw(args.out, ja, program, facts)
        if plots:
            from kirimaspice_pyapi import KirimaspiceSession

            session = KirimaspiceSession(args.kirimaspice)
            for draw in plots:
                draw(args.out, ja, session, facts)
    print("\n".join(facts))
    print(f"guide_figures: wrote {2 * (len(diagrams) + len(plots) + len(examples))} figures to {args.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
