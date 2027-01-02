# FAQ

[English](FAQ.md) · [プロジェクトの README](../README.ja.md) · この文書は英語版を正とします。日本語版はその訳で、両者が食い違う場合は英語版に従います。

初めて使うときは [RC 回路](#rc-start)で計算結果を手計算と比べてみてください。
必要な信号が見つからないときやエラーが出たときは、[短い答え](#短い答え)から探せます。
`examples/` や `tools/` を使うコマンドはリポジトリのルートで実行します。

<details>
<summary>例の検証履歴</summary>

**2026-12-06 に全体を確認**（`60c52d5`）し、2026-12-20 に質問を増やしました。増やした答えのネットリスト、スクリプト、
メッセージは、Ubuntu 24.04（x86-64、GCC 13.3.0）の v0.0.1（`d7389e3`）で動かして確かめています。
素子ごとの積分法は `bbf12e0` のコードで確認しました。`.control` ブロック、スイープ、波形のファイル、速さについての
答えは、2026-12-26 に今のプログラムに合わせました。時間刻みと積分法の表は、同じ日に v0.0.3 で測り直しました。
スペクトルについての答えは 2026-12-27 に加え、`5f79260` で動かして確かめました。
RC 回路の実習と新しい出力例は 2026-12-31 に `957ba07a`（v0.0.6）で確認しました。
RC 回路、電流の向き、特異行列の例は 2027-01-01 に `7c84adfe`（macOS arm64、GCC 16.2.0）で確認しました。

</details>

ここでの答えは、今の kirimaspice の振る舞いです。詳しくは
[ユーザーマニュアル](USER_MANUAL.ja.md)と[リファレンスマニュアル](REFERENCE_MANUAL.ja.md)に、分かっている
問題は [KNOWN_ISSUES](../KNOWN_ISSUES.ja.md) に、用語は[用語集](GLOSSARY.ja.md)にあります。

- [短い答え](#短い答え)
- [ビルドとインストール](#ビルドとインストール)
- [RC 回路で過渡解析と AC 解析を試す](#rc-example)
- [実行して確かめる](#実行して確かめる)
- [ファイルの使い分けと自動実行](#files-automation)
- [ネットリストと互換性](#ネットリストと互換性)
- [結果と精度](#結果と精度)
- [デジタルシミュレータとの協調シミュレーション](#デジタルシミュレータとの協調シミュレーション)
- [プラットフォームと性能](#プラットフォームと性能)
- [開発と貢献](#開発と貢献)

## 短い答え

見えている症状や、したいことの行を探してください。詳しい答えは右端のリンク先にあります。

| 症状、したいこと | 短い答え | 詳しく |
| --- | --- | --- |
| 手計算と照合できる回路を試したい | 1 kΩ、1 µF の回路で約 0.693 ms 後に 0.5 V | [答え](#rc-start) |
| 回路を編集せずに抵抗値を変えて電流を記録したい | `--set R1=2k --probe 'i(R1)'` | [答え](#rc-probe) |
| 終了コードは 0 なのに測定値がない | 結果 JSON の `measures` で `null` を確認 | [答え](#rc-measure) |
| AC の複素数データを Python で読みたい | AC のプロットを選び、振幅と位相を計算 | [答え](#rc-ac) |
| `-o waves.ssf` で波形が出ない | v0.0.6 では `--raw-binary-out waves.raw` | [答え](#file-choice) |
| 実行前に素子の行番号を知りたい | `inspect --format=json` | [答え](#inspect-json) |
| Verilog-A のモデルを使いたい | 外部でコンパイルし、信頼できる OSDI ライブラリを指定 | [答え](#verilog-a) |
| 起動後の定常波形を 1 周期だけ取り出したい | 対応する駆動回路で `.PSS` を単独実行 | [答え](#pss-choice) |
| `.NOISE` でプロットが二つできる | 周波数ごとの密度と帯域全体の実効値を区別 | [答え](#noise-plots) |
| 最初の素子が回路に入っていない | 1 行目は必ずタイトルになる | [答え](#最初の素子がなくなるのはなぜですか) |
| `1M` がとても小さな値になる | `M` はミリ、メガは `MEG` | [答え](#1m-が-1-ミリオームになるのはなぜですか) |
| 行末にコメントを書くには？ | `; load`、`$ load`、`//load` を空白の後に書く | [答え](#行の終わりにコメントを書くにはどうしますか) |
| `no DC path to ground from x` | `x` の名前を確認する。キャパシタだけでつながるノードなら、直流では 0 V になる | [答え](USER_MANUAL.ja.md#no-dc-path-to-ground-from-ノード-1-tohm-to-ground-added-が出る) |
| `the fixed step of 1 us is too long` | 刻みが `V(x)` の上下に追いついていない。`TSTEP` を短くするか、`ADAPTIVE_STEP=1` を使う | [答え](USER_MANUAL.ja.md#the-fixed-step-of-時間-is-too-long-for-vノード-が出る) |
| `singular matrix: check V(x)` | `x` につながる制御電源を確認する | [答え](#動作点が収束しないときはどうすればよいですか) |
| `no capacitance holds V(x)` | 容量のないノードで過渡解析が止まった。負荷か `.OPTIONS CSHUNT` を足す | [答え](#過渡解析が-newton-iteration-limit-で止まるときはどうすればよいですか) |
| `S` の行で `Undefined SCR model` | スイッチのモデル名の前にはノードが 4 つ要る。3 つなら SCR になる | [答え](#スイッチはどう書けばよいですか) |
| `Undefined MOSFET model: NCH` | `.MODEL` がない | [答え](#undefined-bjt-modelまたは-mosfetdiodejfetmesfetが出るのはなぜですか) |
| `requires a mixed-signal session` | ネットリストに、ホストの要る `A` 素子がある | [答え](#requires-a-mixed-signal-session-で止まるのはなぜですか) |
| AC の結果がすべて −inf dB になる | 駆動源にゼロ以外の `AC` 入力があるか確かめる | [答え](#電源装置の分が-ac-の結果に出ないのはなぜですか) |
| 電源の電流が負になる | 電圧源の `+` 端子から流れ出す向き。電力の向きは電圧の符号も見て判断する | [答え](#電源の電流が負になるのはなぜですか) |
| スイープや過渡解析で何も表示されない | `.PRINT` を足すか、raw ファイルに書く | [答え](#dc-スイープの結果が表示されないのはなぜですか) |
| 波形を見たい | Python のツール、ngspice、CSV ファイル、テキストの表 | [答え](#波形はどうすれば見られますか) |
| 波形の高調波やスペクトルを知りたい | `.FOUR`、または `.control` ブロックの `linearize` と `fft` | [答え](#波形のスペクトルはどうすれば求められますか) |
| 抵抗の値をいくつか試したい | `.STEP PARAM`、または `.control` ブロックの繰り返し | [答え](#部品の値や温度を変えながら実行するにはどうしますか) |
| 遅延や雑音など、調べたいことに合う解析は？ | 知りたいことごとの表と例題がある | [ユーザーマニュアル](USER_MANUAL.ja.md#解析を選ぶ) |
| トランジスタのモデルを選びたい | 学習には `LEVEL=1`、短いチャネルと BSIM4 のカードには `LEVEL=54` | [素子モデル](DEVICE_MODELS.ja.md#モデルを選ぶ) |
| 短い BSIM4 のトランジスタに電流が流れない | `LPE0` の既定値が 0 でなく、しきい値を上げる | [素子モデル](DEVICE_MODELS.ja.md#モデルの結果が思ったものと違うとき) |
| 部品のばらつきを調べたい | `.MC` と、`gauss` か `unif` | [答え](#モンテカルロ解析はどうすればできますか) |
| 結果の限界や、ほしい結果になる部品の値を知りたい | `.WCASE`、`.OPTIMIZE` | [答え](#ほしい結果になる部品の値はどうすれば求められますか) |
| ngspice と結果が違う | 刻み、モデル、定数を確かめる | [答え](#ngspice-と結果が違うのはなぜですか) |

## ビルドとインストール

### 実行ファイルをダウンロードできますか？

いいえ。リリースにあるのはソースだけなので、Linux か macOS でビルドしてください（[README](../README.ja.md#ビルド)）。
`cmake --install build --prefix <ディレクトリ>` でプログラムが `<ディレクトリ>/bin/` に、`--component transient-api` を
付けると共有ライブラリ `kirimaspice_c` とそのヘッダが入ります。

### テストを除いて、プログラムだけをビルドできますか？

できます。

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTS=OFF
cmake --build build --target kirimaspice
```

| ビルドするもの | ビルドの段数 | 時間 | `build/` の大きさ |
| --- | ---: | ---: | ---: |
| プログラム | 224 | 約 5 分 | 1.4 GB |
| プログラム、ライブラリ、すべてのテスト | 707 | 約 14 分 | 4.0 GB |

CPU 2 コアの仮想マシン（2.3 GHz、Ubuntu 24.04、GCC 13.3.0）で、2026-12-20 に v0.0.1 を測りました。ほかに configure に
約 1 分かかります。1,826 件のテストは、そのあと 22 秒で終わりました。
v0.0.3 のテストは 2,424 件です。GitHub のランナーでは、configure とすべてのビルド、テストに 11〜20 分かかります
（[v0.0.3 の CI](https://github.com/kurochan001/kirimaspice/actions/runs/51963581216)と、その前後の 4 回）。テストを除くと、ビルドの結果を確かめるものがありません。少なくとも
[例題](../examples/README.ja.md)は動かしてください。

### CMake が `SuiteSparse (KLU) was not found` と言います。何が足りませんか？

SuiteSparse の開発用ファイルです。Ubuntu と Debian では `libsuitesparse-dev` を入れてください。ほかの場所に入れたものは、
`-DCMAKE_PREFIX_PATH=<その場所>` で指定します。使える最も古い版は KLU 2.3.2 で、それより古いと、その旨の別のエラーになります。

### ネットワークなしでビルドできますか？

最初の configure のあとならできます。最初の 1 回で、依存を `build/_deps/` にダウンロードします。同じファイルで別の
ディレクトリを構成するときは、`_deps` の写しを取っておき、
`-DFETCHCONTENT_FULLY_DISCONNECTED=ON -DFETCHCONTENT_BASE_DIR=<_deps の写し>` を付けてください
（configure の段階で確かめました。SuiteSparse はシステムのものを使います）。

<a id="rc-example"></a>

## RC 回路で過渡解析と AC 解析を試す

<a id="rc-start"></a>

### 最初の結果を手計算で確かめるには？

空の作業ディレクトリに次の内容を `check.cir` として保存します。コマンド例では `kirimaspice` にパスが通っているものとします。
同じ電源の `PULSE` が過渡解析では 0 V から 1 V へのステップを、`AC 1` が周波数掃引では振幅 1 V の[小信号入力](GLOSSARY.ja.md#ac-input)を与えます。

```spice
RC step and frequency response
V1 in 0 DC 0 AC 1 PULSE(0 1 0 1n 1n 10m 20m)
R1 in out 1k
C1 out 0 1u
.save v(out)
.tran 10u 5m
.measure tran half WHEN v(out)=0.5 RISE=1
.ac dec 10 10 100k
.end
```

```sh
kirimaspice -o check --raw-out check.raw --result check.json check.cir
```

[時定数](GLOSSARY.ja.md#time-constant)は 1 kΩ × 1 µF = 1 ms です。理想的なステップ入力に対する出力電圧は
`v(out) = 1 − exp(−t/RC)` V なので、半分の 0.5 V に達する時刻は `RC ln(2)`、約 **0.693 ms** です。
実行結果は秒単位で `half = 0.000693202` でした。この例では電源の立ち上がりに 1 ns かかり、計算にも時間刻みがあります。

| ファイル | 確認する内容 |
| --- | --- |
| `check.json` | `measures` に、電圧が上昇して最初に 0.5 V を通過する時刻が入る |
| `check.raw` | `v(out)` の[プロット](GLOSSARY.ja.md#plot)が二つ。最初は時間、次は周波数に対する値 |
| `check_ac.csv` | 自動生成される AC の表。`.save` が `v(out)` だけでも `v(in)` が入る |

<a id="rc-probe"></a>

### ファイルを編集せずに抵抗値を変え、電流も保存するには？

[同じ回路](#rc-start)で抵抗を 2 倍にします。前の結果と比較できるように出力名も変えます。

```sh
kirimaspice -o slow --set R1=2k --probe 'i(R1)' --raw-out slow.raw --result slow.json check.cir
```

`half` は約 **1.386 ms** に延びます。`slow.raw` の両方のプロットに `v(out)` と `i(r1)` が入ります。
シェルが括弧を解釈しないよう、[プローブ](GLOSSARY.ja.md#probe)の信号名は引用符で囲みます。
`--set` で変更できるのは抵抗、定値の電源、[対応する設定](REFERENCE_MANUAL.ja.md#ネットリストと異なる値)です。
この例の `V1` は波形を持つため `--set V1=2` はエラーになります。複数の値を一度に試すには [`.STEP PARAM`](#component-variation) を使います。

<a id="rc-measure"></a>

### 終了コードが 0 でも測定に失敗するのはなぜですか？

計算が最後まで進んでも、電圧がしきい値に届かない場合があります。[RC 回路](#rc-start)の抵抗を 10 kΩ にして試せます。

```sh
kirimaspice -o late --set R1=10k --result late.json check.cir
```

最初に 0.5 V を通過するのは約 **6.93 ms** 後ですが、過渡解析は **5 ms** で終わります。
`late.json` の `half` には `"value": null` と `error` が入ります。通過時刻より後まで計算を延ばしてみます。

```sh
kirimaspice -o longer --set R1=10k --set TSTOP=9m --result longer.json check.cir
```

自動処理ではまずプロセスの終了コードを調べ、次に [`measures`](RUN_RESULT.ja.md#メンバー) から目的の解析と測定名を探します。
`value` が数値なら 0 も有効です。項目がない場合と `null` の場合は原因を確認します。掃引ではステップや温度ごとに判定します。

<a id="rc-ac"></a>

### Python で AC の利得と位相を読み取るには？

[最初の実行](#rc-start)で作った ASCII 形式の `check.raw` を使い、リポジトリの `tools` ディレクトリを `PYTHONPATH` に加えます。
過渡解析が 0 番、AC が 1 番です。掃引の丸め誤差を考慮し、1 kHz に最も近い点を選びます。

```python
from pathlib import Path
import cmath
import math
from kirimaspice_pyapi import read_ascii_plot

ac = read_ascii_plot(Path("check.raw"), plot=1)
point = min(ac.samples, key=lambda p: abs(p["frequency"] - 1000))
v = point["v(out)"]
print(f"{20 * math.log10(abs(v)):.2f} dB, {math.degrees(cmath.phase(v)):.2f}°")
```

結果は **−16.07 dB、−80.96°** です。入力は 1 V、位相 0° なので、出力の[フェーザ](GLOSSARY.ja.md#phasor)がそのまま伝達関数の値になります。
入力条件を変えたら両方の電圧を保存し、入力が 0 でない周波数で `v(out) / v(in)` を求めます。
この回路の[遮断周波数](GLOSSARY.ja.md#cutoff)は約 159 Hz です。

## 実行して確かめる

### 自分の回路で kirimaspice を使えますか？

最新のリリースは [v0.0.6](https://github.com/kurochan001/kirimaspice/releases/tag/v0.0.6) です。まず解析解が分かる小さな回路で結果を照合してください。
プログラムは、ネットリストの
[動作点](GLOSSARY.ja.md#operating-point)、[DC スイープ](GLOSSARY.ja.md#dc-sweep)、
[過渡解析](GLOSSARY.ja.md#transient)、[AC 解析](GLOSSARY.ja.md#ac-analysis)、
[伝達関数](GLOSSARY.ja.md#transfer-function)、[感度](GLOSSARY.ja.md#sensitivity)、
[雑音解析](GLOSSARY.ja.md#noise-analysis)を実行し、その後に [`.MEASURE`](GLOSSARY.ja.md#measure) と
[`.FOUR`](GLOSSARY.ja.md#fourier) を求めます。`.TEMP` の温度ごと、[`.STEP PARAM`](GLOSSARY.ja.md#parameter-step)
の値ごとにも実行します。
パーサーが読むデバイスのパラメーターなど、実際に効いてくる制限が
いくつかあるので、結果に頼る前に [KNOWN_ISSUES](../KNOWN_ISSUES.ja.md) を読んでください。

### 結果を再現できるように、何を残せばよいですか？

版（`kirimaspice --version`、またはプログラムが最初にログに出す行
`kirimaspice: info: kirimaspice v0.0.7-dev (1234abcd) - SPICE circuit simulator` など）、ネットリスト、
コマンドライン、OS、コンパイラと SuiteSparse の版です。かっこの中は、ビルドしたコミットです。v0.0.6 以前の版は
コミットを表示しないので、別に控えておいてください。

### ログの行はどこに出ますか？

標準エラーに、`kirimaspice: <レベル>: <文>` の形（`info`、`warning`、`error`）で出ます。結果は標準出力に
出るので、`> out.txt` で結果だけを残せます。`--log-level warning` にすると、警告とエラーだけを出します。
警告は読んでください。知らない `.OPTIONS` の名前などの間違いは警告だけを出し、その設定なしで実行を
続けます。

### AC 解析の結果はどこにありますか？

`<base>_ac.csv` を開いてください。`<base>` は、`-o` のパス（なければネットリストのパス）から
拡張子を除いたものです。`.TEMP` に複数の温度を指定したときや `.STEP PARAM` があるときは、
`out_ac_27C.csv` のように実行ごとのファイルができます。`.PRINT AC vdb(out) vp(out)` があると、その信号を
表にして表示もします。詳しくは[結果を保存する](USER_MANUAL.ja.md#結果を保存する)をご覧ください。

`--raw-out` または `--raw-binary-out` を指定すると、[複素電圧と電流](#rc-ac)も raw に保存できます。

### DC スイープの結果が表示されないのはなぜですか？

`.PRINT DC` がなければ、プログラムはスイープの要約だけを表示します。`.PRINT DC v(out) i(V1)` を書くと
その信号の表を表示し、`--raw-out <ファイル>` を付けるとすべての値を raw ファイルに書きます。
`.PRINT TRAN` のない過渡解析と、`.PRINT AC` のない AC 解析も、表を表示しません。

### 波形はどうすれば見られますか？

プログラムに波形の画面はありません。`--raw-out` で raw ファイルを書き、次のどれかで見てください。

| 方法 | 必要なもの | 使い方 |
| --- | --- | --- |
| このプロジェクトの対話シェル | Python 3.12 以上、グラフには matplotlib | `python3 tools/kirimaspice_repl.py circuit.cir` を起動し、`run`、`plot v(out)` |
| 自分のスクリプト | Python 3.12 以上 | `KirimaspiceSession().run_file(...)` と `result.series("v(out)")`（[ユーザーマニュアル](USER_MANUAL.ja.md#python-からネットリストを実行する)） |
| ngspice | ngspice | `load out.raw`、`plot v(out)` |
| 表計算ソフト | — | 次の答えの CSV ファイル。AC の結果は初めから CSV |

matplotlib がないと、`plot` は最初の 10 点を表示します。ngspice-47 では、過渡解析と [AC 解析](spec/AC_RAW.ja.md)の
プロットを ASCII とバイナリの両形式で読み込めることを確認しました。ほかのプロットとほかのビューアは未確認です。

### 過渡解析の結果を CSV にするにはどうしますか？

pandas があれば `python3 tools/kirimaspice_pyapi.py circuit.cir --csv out.csv` です。なければ、次の数行で同じことが
できます。ソースツリーの最上位で実行してください。

```python
import csv
from tools.kirimaspice_pyapi import KirimaspiceSession

result = KirimaspiceSession().run_file("examples/rc_step.sp")
names = ["time", "v(in)", "v(out)"]
with open("rc_step.csv", "w", newline="") as out:
    writer = csv.writer(out)
    writer.writerow(names)
    writer.writerows(zip(*(result.series(name) for name in names)))
```

Python を使わないなら、ネットリストの `.control` ブロックで、列を空白で区切った表を書けます。

```spice
.control
tran 10u 5m
set wr_singlescale
set wr_vecnames
wrdata rc_step.txt v(in) v(out)
.endc
```

ファイルの 1 行目は名前で、その後の行に時刻と 2 つの電圧が並びます
（[書式](REFERENCE_MANUAL.ja.md#表のファイルwrdata)）。

### 波形のスペクトルはどうすれば求められますか？

| 知りたいこと | 書くもの |
| --- | --- |
| 1 つの周波数の高調波と THD | `.FOUR 1k v(out)`、または `.control` ブロックの `fourier 1k v(out)` |
| すべての周波数 | `.control` ブロックで、`tran` の後に `linearize`、続けて `fft v(out)` |
| 少数の周波数や、`fft` の線の間の周波数 | `linearize`、続けて `spec 0 5k 50 v(out)` |
| 電力密度（V²/Hz） | `linearize`、続けて `psd 1 v(out)` |

次のネットリストは、1 kHz の方形波と、それを遮断周波数 1 kHz のフィルタに通した出力の、2 つのスペクトルを求めます。

```spice
The spectrum of a square wave
V1 in 0 PULSE(0 1 0 1n 1n 0.5m 1m)
R1 in out 1k
C1 out 0 159.155n
.control
tran 5u 14.995m
let lin-tstart = 5m
linearize
set specwindow=none
fft in out
print mag(in)[10] mag(out)[10] mag(in)[30] mag(out)[30]
wrdata spectrum.txt mag(in) mag(out)
.endc
.end
```

線は 100 Hz ごとにあるので、10 番が 1 kHz、30 番が 3 kHz です。

| 振幅 | 正確な値 | 表示された値 |
| --- | ---: | ---: |
| 入力、1 kHz | 2/π = 0.63662 | 0.636646 |
| 出力、1 kHz | 2/(π√2) = 0.45016 | 0.45021 |
| 入力、3 kHz | 2/(3π) = 0.21221 | 0.212285 |
| 出力、3 kHz | 2/(3π√10) = 0.06711 | 0.0671559 |

- `linearize` は、`fft` に必要な等間隔の時刻に波形を直します。`lin-tstart` で、フィルタが落ち着くまでの最初の 5 ms を
  除いています。
- 5 ms から 14.995 ms までで、ちょうど 10 周期です。11 周期目の最初の点は含みません。長さが周期の整数倍でないときは、`set specwindow=none` を
  書かないでください。既定の窓 `hanning` が、1 つの周波数がほかの線へ広がるのを抑えます。
- `spectrum.txt` には、グラフにするための列が入ります。Python のツールは、スペクトルを読めません。

[コマンド、窓、規則](REFERENCE_MANUAL.ja.md#control-ブロックでスペクトルを求める)

### Python で読むと、過渡解析ではなく動作点になるのはなぜですか？

raw ファイルには、解析した順にプロットが入ります。雑音解析だけは密度と積分値に分かれます。Python API は既定で先頭のプロットを読みます。
`.op` の後に `.tran` があれば、`session.run_file(path, plot=1)` または `--plot 1` で 2 番目の過渡解析を選べます。
REPL は最初の実数プロットを読みます。

### 複数のネットリストを同時に実行できますか？

別々のプロセスとしてなら実行できます。出力の名前は実行ごとに変えてください。AC 解析は、頼まなくても
`<base>_ac.csv` を書きます。同じネットリストを二つ同時に動かすときは、`-o` のパスを別にする必要があります。

<a id="files-automation"></a>

## ファイルの使い分けと自動実行

[出力形式](#file-choice) · [パスの衝突](#file-conflict) · [信号の選択](#saved-signals) ·
[回路の読み取り](#inspect-json) · [実行制御](#run-interfaces) · [HDF5 の読み出し](#hdf5-recording)

<a id="file-choice"></a>

### `-o waves.ssf` で波形が保存されないときはどうしますか？

v0.0.6 で SSF 出力を廃止しました。波形を保存するには `--raw-binary-out waves.raw` を指定します。
`-o waves.ssf` は[出力の基底名](GLOSSARY.ja.md#output-base)を `waves` に設定します。AC 解析なら `waves_ac.csv` ができます。
[SSF からの移行](notes/ssf-migration.ja.md)では元のファイルを残し、元のネットリストを再実行してください。

| 目的 | 指定方法 |
| --- | --- |
| 必要な列だけ画面で見る | 過渡解析なら `.PRINT TRAN v(out)` |
| 波形をテキストで確認する | `--raw-out waves.raw` で ASCII 形式の raw を保存 |
| 波形の容量を抑える、実行中に波形を読む | `--raw-binary-out waves.raw` |
| 測定値や診断をスクリプトで処理する | 波形のオプションと一緒に `--result run.json` を指定 |
| 長い記録の一部だけ読み出す | 対応する解析では [HDF5](#hdf5-recording) |

<a id="file-conflict"></a>

### 別々の出力を指定したのに `name the same file` と言われるのはなぜですか？

自動生成されるファイル名も確認します。`-o check` で `.AC` を実行すると、`check_ac.csv` はすでに CSV の出力先です。
同じ名前を `--raw-out` に渡すと終了コード 2 になります。`--raw-out check.raw` なら両方を保存できます。
並列実行では実行ごとに基底名を変え、raw や JSON などの出力先も個別に指定します。
バッチ実行では読み込んだ部品ファイルやハードリンクとの衝突も検査します。[結果を保存する](USER_MANUAL.ja.md#結果を保存する)も参照してください。

<a id="saved-signals"></a>

### 画面に出た信号が raw ファイルにないのはなぜですか？

`.PRINT` は標準出力の表に載せる信号を、`.SAVE` は波形に残す信号を選びます。
[RC 回路](#rc-start)に `.PRINT TRAN v(in)` を加えると入力電圧が画面に出ますが、`.save v(out)` で保存する電圧は出力だけです。

- 入力も残すには `.SAVE` に `v(in)` を加えます。今回だけなら `--probe 'v(in)'` を指定します。
- 抵抗の電流も残すには `.PROBE i(R1)` を加えます。サブ回路内部も含む全素子の電流には [`.OPTIONS SAVECURRENTS`](REFERENCE_MANUAL.ja.md#すべての素子の電流を保存する) を使います。
- 雑音解析の両プロットと自動生成される AC の CSV は `.SAVE` の影響を受けません。

<a id="inspect-json"></a>

### 解析を実行せずに素子や解析の行を探せますか？

[RC 回路](#rc-start)を [`inspect`](INSPECT.ja.md) に渡します。どちらのコマンドも回路の情報を標準出力に書きます。

```sh
kirimaspice inspect --format=json check.cir
kirimaspice inspect --format=json --stdin check.cir < check.cir
```

素子は `circuits` にあります。`analyses` の各項目には解析の種類、元の行の内容、位置が入ります。
`--stdin` で未保存の内容を渡すときも、位置情報や相対パスの解決に使うファイル名を指定します。
開発版では [`.PSS` が `pss` として一覧に入ります](INSPECT.ja.md#解析)。公開版 v0.0.6 では、
`.PSS` を指定した場合も解析指定がない場合も空配列になります。
実行後の結果を調べるには [`--result`](RUN_RESULT.ja.md) を使います。

<a id="run-interfaces"></a>

### `.control`、`--control`、`--result` はどう使い分けますか？

| 目的 | 使うもの |
| --- | --- |
| ネットリスト内で掃引を繰り返し、結果を使って計算する | `.endc` で閉じる [`.control` ブロック](GLOSSARY.ja.md#control-block) |
| ホストから一時停止し、状態を確認して 2 ステップ進める | [`--control=stdio`](RUN_CONTROL.ja.md) で JSON を送受信する。過渡解析の一時停止中に `count` を 2 にして `step` を送る |
| バッチ実行の結果を記録する | [`--result run.json`](RUN_RESULT.ja.md) で終了コード、入力、メッセージ、測定値を保存する |

収束しなかったステップをホストから再試行するには、開始前に [`retryStep/1`](GLOSSARY.ja.md#retry-step) への対応を調べます。

<a id="hdf5-recording"></a>

### 長い記録から 3 点だけ読み出せますか？

[`-DKIRIMASPICE_WITH_HDF5=ON`](notes/hdf5-output.ja.md) を指定してビルドし、新しいファイル名を使います。
読み出しには `h5py` が必要です。リポジトリのルートで、最初のプロットから 0 始まりの 10～12 番の点を取り出します。

```sh
kirimaspice --hdf5-out step.h5 examples/rc_step.sp
python3 tools/read_hdf5.py step.h5 --plot 0 --signal 'v(out)' --start 10 --count 3
```

`python3 tools/read_hdf5.py step.h5` でプロットの一覧を確認できます。HDF5 が対象とするのはバッチ実行の動作点、
DC スイープ、過渡解析、雑音解析です。AC と `.PSS` には [raw ファイル](GLOSSARY.ja.md#raw-file)を使います。
過渡解析と AC を一緒に実行すると、HDF5 には過渡解析だけが入ります。

## ネットリストと互換性

### ngspice 向けに書いたネットリストを読めますか？

SPICE のネットリストを読みます。SPICE の方言が違うところのうち、倍率、AC の入力、電源の電流の符号、
入れ子の `.DC` の順、`gnd` では [ngspice](GLOSSARY.ja.md#ngspice) に合わせています
（[NETLIST_CONVENTIONS](spec/NETLIST_CONVENTIONS.ja.md)）。どれも ngspice-47 を動かして確かめました。
`PULSE` の立ち上がり・立ち下がり時間を省くと `TSTEP` になります。明示的に 0 を指定すると、
kirimaspice では瞬時に切り替わり、ngspice-47 では `TSTEP` をかけて変化します（どちらも 2026-12-06 に確認）。
ほかに、過渡解析の固定の時間刻み、`.control` ブロックの一部のコマンド、読み込むデバイスのパラメーターにも違いがあります。
[ngspice からの移行](PORTING.ja.md)と [KNOWN_ISSUES](../KNOWN_ISSUES.ja.md) に並べてあります。

### HSPICE や Spectre 向けに書いたネットリストを読めますか？

未確認です。SPICE の方言が違うところでは、kirimaspice は ngspice に合わせています
（[NETLIST_CONVENTIONS](spec/NETLIST_CONVENTIONS.ja.md)）。互換性を確かめるのに商用シミュレータを使ったことは
なく、これからも使いません（[商用シミュレータについての答え](#商用シミュレータと比べていますか)を参照）。

### 最初の素子がなくなるのはなぜですか？

SPICE では、何が書いてあっても 1 行目はタイトルです。次のネットリストでは電源の行がタイトルになるので、分圧回路を
駆動するものがなく、エラーは出ないまま両方のノードが 0 V と表示されます。

```spice
V1 in 0 2
R1 in out 1k
R2 out 0 1k
.op
.end
```

`V1` の上に、タイトルかコメントを 1 行置いてください。このプロジェクトの例題は、どれも 1 行目がコメントです。

### 行の終わりにコメントを書くにはどうしますか？

`;` はどの位置でも行末までをコメントにします。波かっこや一重・二重引用符の外では、
行頭か空白の直後に `$` または `//` も使えます。`$` の後には空白か行末が必要です。
行全体をコメントにするには、行頭に `*` も使えます。主ファイルの 1 行目はタイトルです。

| 行 | 読み取る内容 |
| --- | --- |
| `V1 in 0 2 $ supply` | 2 V の電源 |
| `.tran 1u 10u //stop` | 10 µs までの過渡解析 |
| `M1 in in 0 0 MM W=10u $ W=20u` | 幅は 10 µm |
| `R1 in 0 1k $load TC1=0.01` | `$load` はコメントを始めず、温度係数が有効 |
| `alter r1=$r $ next` | `$r` を展開して抵抗値を変更 |

### スイッチはどう書けばよいですか？

SPICE と同じく、`S` は電圧で、`W` は電圧源の電流で制御するスイッチです。`SW` と `CSW` のカードで、しきい値、
ヒステリシスの幅の半分、2 つの抵抗を与えます。

```spice
Switches
V1 in 0 DC 5
Vc c 0 PULSE(0 5 1u 10n 10n 2u 10u)
* On when V(c) rises above 3 V, off when it falls below 2 V
S1 in out c 0 sm
R1 out 0 1k
.model sm SW(VT=2.5 VH=0.5 RON=1 ROFF=1G)
* The same by the current of Vm, 3 mA and 2 mA
Vm c d 0
Rm d 0 1k
W1 in o2 Vm wm
R2 o2 0 1k
.model wm CSW(IT=2.5m IH=0.5m RON=1 ROFF=1G)
.tran 100n 5u
.measure tran voff find v(out) at=0.5u
.measure tran von  find v(out) at=2u
.end
```

どちらの出力も、開いているときは 5 µV、閉じているときは 4.995 V で、1 kΩ との分圧の計算と合います。
スイッチが切り替わる時刻には、刻みの格子の間でも点を置きます（[規則](REFERENCE_MANUAL.ja.md#スイッチ)）。

- **発振回路やレギュレーターのように、スイッチが自分の制御量を変える回路では、`VH` を指定してください。** 指定しないと
  しきい値で回路の解がなくなり、`Newton iteration limit` か `Timestep ... failed` で止まります。
- なめらかに切り替えるには、制御量でコンダクタンスの変わる `B` 電源を書きます：
  `B1 in out I={V(in,out)/(1+1e6*exp(-10*V(c)))}`。
- ノードが 3 つで `名前=値` のパラメーターを取る `S` は、SCR です。

### 部品の値や温度を変えながら実行するにはどうしますか？

| 変えるもの | 書き方 | 結果 |
| --- | --- | --- |
| 電源の値 | `.DC V1 0 5 0.1` | 1 回のスイープ。2 つ目の電源を入れ子にできる |
| 部品やモデルの値 | `.PARAM rv=1k`、`R1 in out {rv}`、`.STEP PARAM rv LIST 1k 2k` | 値ごとにすべての解析 |
| 抵抗値、温度、パラメーターのどれかを、一定の刻みで | `.DC R1 1k 10k 1k`、`.DC TEMP -40 125 5`、[`.DC PARAM rv 1k 10k 1k`](REFERENCE_MANUAL.ja.md#dc-の掃引) | 動作点のスイープ 1 つ（[例題](../examples/README.ja.md#温度でほとんど変わらない電圧)） |
| 温度を、すべての解析で | `.TEMP -40 27 125` | 温度ごとにすべての解析 |
| 二つのパラメーター | `.DC PARAM ra 1k 5k 1k PARAM rb LIST 1k 2k`。ほかの解析なら `.control` ブロックか Python で繰り返す | 動作点の入れ子のスイープ、または繰り返しごとの解析。プログラムが実行する `.STEP` は最初の 1 行だけ |

1 µF の RC 低域通過フィルタで、上の `.STEP` と `.MEASURE TRAN td WHEN v(out)=0.5` を使うと、0.693202 ms と
1.38632 ms になります。抵抗が 2 倍なら遅延も 2 倍です。`.control` ブロックで二重に繰り返すと、抵抗と容量の
両方を変えられます。

```spice
Low-pass with two parameters
.param rv=1k cv=1u
V1 in 0 PULSE(0 1 0 1n 1n 1 2)
R1 in out {rv}
C1 out 0 {cv}
.control
foreach r 1k 2k
  foreach c 1u 3u
    alterparam rv=$r
    alterparam cv=$c
    reset
    tran 10u 10m
    meas tran td when v(out)=0.5
    echo $r $c $&td
  end
end
.endc
.end
```

`echo` の 4 行は 0.693202、2.07946、1.38632、4.15889 ms になります。正確な値は RC ln 2 で、1 kΩ と 1 µF なら
0.693147 ms です。`alterparam` は、次の `reset` から効きます。

Python から動かすときは、ネットリストを、値を埋める場所のある文字列として書きます。

```python
from tools.kirimaspice_pyapi import KirimaspiceSession

NETLIST = """Divider with two parameters
V1 in 0 2
R1 in out {r1}
R2 out 0 {r2}
.op
.end
"""
session = KirimaspiceSession()
for r1 in (1e3, 2e3):
    for r2 in (1e3, 3e3):
        result = session.run_netlist(NETLIST.format(r1=r1, r2=r2))
        print(f"R1 = {r1:g}, R2 = {r2:g}: {result.series('v(out)')[0]:.4f} V")
```

1.0000、1.5000、0.6667、1.2000 V と表示されます。

### モンテカルロ解析はどうすればできますか？

部品のばらつきを乱数の関数で書き、回数と、繰り返す解析を `.MC` に書きます。

```spice
Divider with 1 % resistors
V1 in 0 2
R1 in out {gauss(1k, 0.01, 1)}
R2 out 0 {gauss(1k, 0.01, 1)}
.op
.save v(out)
.mc 200 dc seed=1
.end
```

公称値での動作点（1 V）の後に、統計を表示します。

```text
=== Monte Carlo Analysis ===
Runs: 200, failed: 0, seed: 1
Quantity	Runs	Mean	Std dev	Min	5 %	Median	95 %	Max
v(out)	200	1.0003	0.00745197	0.980437	0.987901	1.00015	1.01099	1.02309
```

標準偏差の線形の見積もりは 7.07 mV（2 V/4 × √2 × 1 %）です。200 回から求めた標準偏差の誤差は約 5 % なので、7.45 mV は
見積もりと合っています。AC 解析と過渡解析では、知りたい量を `.MEASURE` で測ります。表には測定ごとに 1 行が出ます。
各回の値は、ファイル `<base>_mc.csv` にあります。

一つのチップの抵抗のように、そろってばらつく部品には、同じ乱数を使います。`.param r=gauss(1k, 0.01, 1)` と
`.param rs={r}` のように、乱数のパラメータを別のパラメータで受けて、`{rs}` を使ってください
（[どの素子が同じ値になるか](REFERENCE_MANUAL.ja.md#乱数の関数)）。ほかの分布が必要なら、
[Python のツール](USER_MANUAL.ja.md#python-のツールを使う)などで繰り返します。

### ほしい結果になる部品の値はどうすれば求められますか？

結果を `.MEASURE` で測り、部品の値を `.PARAM` にして、`.OPTIMIZE` で二つの限界の間を探します。次の例は、フィルタの
カットオフ周波数を 1 kHz にします。

```spice
RC low-pass for 1 kHz
.param r=1k
V1 in 0 AC 1
R1 in out {r}
C1 out 0 100n
.ac dec 50 10 100k
.measure ac fc when vdb(out)=-3.0103
.optimize bobyqa OBJECTIVE=fc TARGET=1k PARAM=r:1k:100:10k
.wcase ac fc min VAR=r:1% VAR=C1.capacitance:5%
.end
```

```text
=== Worst-Case Analysis ===
Cases: 9, failed: 0, worst: the minimum
Case	fc	r	C1.capacitance
Nominal	1591.55	1000	1e-07
Worst	1500.75	1010	1.05e-07
Best	1692.24	990	9.5e-08

=== Optimization ===
Set to 1000: fc, evaluations: 14, converged
Quantity	Value	Lower bound	Upper bound
fc	1000
r	1591.55	100	10000
```

解析解は 1/(2π × 1 kHz × 100 nF) = 1591.55 Ω です。`TARGET=` の代わりに `MIN` か `MAX` と書くと、結果が最小か最大に
なる値を探します。`CONSTRAINT=<出力>:<下限>:<上限>` は、別の結果を限界の中に保ちます（`COBYLA` か `SLSQP` で使えます）。

`.WCASE` は逆の問い、つまり部品が許容差の端にあるときに結果がどこまで動くかに答えます。二つの解析は互いに独立です。
`.WCASE` は、最適な値ではなく、ネットリストに書いてある 1 kΩ から始めます
（[リファレンス](REFERENCE_MANUAL.ja.md#ワーストケースと最適化)）。

### `.PZ` が `singular small-signal matrix` で失敗するのはなぜですか？

小信号の回路が、どの周波数でも解を持たないためです。多くの場合、入力のノードの組の電圧を、`E` 電源や直列の 2 つの
電圧源など、ほかの素子がすでに決めています。本来の入力の端子を指定するか、`.PZ out 0 V1 PZ` のように回路を駆動する
電源の名前を書いてください。入力のノードの組に電圧源が 1 つあるだけなら、その電源が入力になるので問題ありません。
v0.0.1 ではこの場合もこのメッセージになるため、電源の名前を書いてください。

### 部品メーカーやファウンドリのモデルファイルを使えますか？

ファイルの文法とモデルによります。一度実行して警告を読んでください。使わないパラメーターの名前がすべて警告に出ます。
知らない種類のデバイスや `LEVEL` はエラーです。

| ファイルの中身 | kirimaspice での扱い |
| --- | --- |
| `.SUBCKT`、`.MODEL`、`.PARAM`、`.LIB` のセクション、`B` 電源 | ngspice と同じように読む |
| BSIM4 のカード（`LEVEL` 14、54） | 読む。`MOBMOD` は 0 から 6 |
| BSIM3 のカード（`LEVEL` 8、49） | `VERSION` にかかわらず BSIM3v3.3 として読む（[既知の問題](../KNOWN_ISSUES.ja.md#デバイスモデル)） |
| BSIM-CMG などの Verilog-A モデル | v0.0.6 で [OSDI 0.5](notes/verilog-a-osdi-plan.ja.md#run) を有効にし、信頼できるコンパイル済みライブラリを `--osdi` で指定。BSIM-CMG 112.1.0 で確認済み。v0.0.5 では利用不可 |
| ngspice にない LTspice の書き方 | [多くを読む](PORTING.ja.md#ltspice-用のネットリスト) |
| ngspice にない PSPICE、HSPICE、Spectre の文法 | 全体としては未確認。PSPICE の書き方の一部は読む（`SDT()`、`B` 電源の `limit(x,low,high)`、[`.DC`](REFERENCE_MANUAL.ja.md#dc-の掃引) の掃引など） |
| 暗号化された部分 | 読めない |

kirimaspice のテストに、ファウンドリのファイルは使っていません。そのようなファイルとその中身は、
[Issue に載せないでください](#商用シミュレータの出力を-issue-に載せてよいですか)。

### 名前やコメントに日本語を使えますか？

使えます。UTF-8 で、ファイル名、タイトル、コメントを日本語にし、ノードを `入力` という名前にしたネットリストが動き、
`V(入力) = 2 V` と表示されました。結果も UTF-8 で出ます。ほかの文字コードは未確認です。

### `1M` が 1 ミリオームになるのはなぜですか？

SPICE と同じく、`M` は大文字でも小文字でもミリで、メガは `MEG` です。同じように、`10MHz` は 10 mHz、
`1A` は `A` がアトなので 10⁻¹⁸ です（[倍率](GLOSSARY.ja.md#scale-factor)）。

### 電源の電流が負になるのはなぜですか？

電圧源の[枝電流](GLOSSARY.ja.md#branch-current)は、第 1 端子（`+`）に流れ込む向きが正です。負ならその端子から流れ出しています。
電力は、第 2 端子を基準にした第 1 端子の電圧と電流を符号付きで掛けます。積が正なら電源は電力を吸収し、負なら供給します。

各電源に 1 kΩ の抵抗を 1 本ずつつないで `.op` を実行します。

```spice
Two supplies with resistive loads
V1 pos 0 5
R1 pos 0 1k
V2 neg 0 -5
R2 neg 0 1k
.op
.end
```

| 電源 | 電圧 | 表示される電流 | 吸収電力（`V × I`） |
| --- | ---: | ---: | ---: |
| `V1` | +5 V | −5 mA | −25 mW |
| `V2` | −5 V | +5 mA | −25 mW |

電源はどちらも 25 mW を供給し、それぞれの抵抗が消費します。

### 電源装置の分が AC の結果に出ないのはなぜですか？

AC 解析の入力になるのは、`AC` を書いた電源だけです。回路を駆動する電源に `AC 1`（または `AC` だけ）を
書いてください。`AC` を書いた電源が 1 つもないと、エラーにならずに実行され、電圧はすべて 0、振幅は −inf dB になります。

### `Undefined BJT model`（または MOSFET、diode、JFET、MESFET）が出るのはなぜですか？

その名前の `.MODEL` がネットリストにありません。モデル名は大文字と小文字を区別せず、これらの素子の
`.MODEL` は素子の前にも後ろにも置けます。綴りと、モデルのあるファイルを `.INCLUDE` や `.LIB` で読んでいるかを確かめてください。

<a id="include-location"></a>

### `.INCLUDE` の相対パスはどこを基準にしますか？

その行を書いたファイルのあるディレクトリが基準です。`amp/main.cir` に `.include parts/filter.inc` と書き、
`filter.inc` に `.include values.inc` と書くと、二つ目に読むのは `amp/parts/values.inc` です。
回路を移すときはディレクトリ構成も保ちます。[未保存の内容を読み取る](#inspect-json)ときも、パスには
`amp/main.cir` を指定します。`main.cir` だけを渡すと基準のディレクトリが変わります。

<a id="verilog-a"></a>

### Verilog-A のソースをそのまま読み込めますか？

v0.0.6 では実験的な [OSDI 0.5](GLOSSARY.ja.md#osdi) 対応を使って、コンパイル済みのモデルを読み込みます。既定では無効です。

1. `-DKIRIMASPICE_WITH_OSDI=ON` を指定して kirimaspice をビルドします。
2. `.va` ファイルを外部でコンパイルします。[分圧回路の手順](notes/verilog-a-osdi-plan.ja.md#run)では OpenVAF を使います。
3. バッチ実行の `--osdi` にライブラリの絶対パスを渡します。読み込むとコードが実行され得るため、信頼できるライブラリだけを指定します。
4. `N` 素子でモデルを配置します。[分圧回路](../examples/osdi_divider.sp)では `N1 high out k_resistor r=500 scale=2` が上側の 1 kΩ です。下側も 1 kΩ なので、電源が 3.3 V なら `out` は **1.65 V** になります。

`inspect` でライブラリを開かずに接続を確認できます。コンパイル済みのモジュールと素子の指定が合うかどうかは確認できません。

<a id="initial-values"></a>

### 充電済みのコンデンサから放電を始めるには？

[`rc_discharge.sp`](../examples/rc_discharge.sp) では `.IC V(out)=1` と `.tran 10u 1m UIC` で
1 µF のコンデンサを 1 V から放電させます。並列の抵抗は 1 kΩ なので、1 ms 後の電圧は初期値の `1/e`、約 **0.368 V** です。

| 指定 | 計算の始め方 |
| --- | --- |
| `.IC` と [`UIC`](GLOSSARY.ja.md#uic) を併用 | 初めの動作点計算を省略し、指定した初期条件から始める |
| `.IC` のみ | 指定したノードをその電圧に固定して初めの動作点を求める |
| `.NODESET` | 動作点を探す手掛かりを与える。最終的な直流解は指定値から離れてもよい |

## 結果と精度

### 結果が正しいかは、どうすれば分かりますか？

解析解があればそれと、または版を記録した ngspice と比べてください。プロジェクトのテストの
[期待値](GLOSSARY.ja.md#expected-value)は、モデルの仕様、解析解、記録した参照の実行から決めていて、
実装から決めることはありません。[例題](../examples/README.ja.md)は解析解のあるネットリストで、CTest が
それぞれを確かめます。たとえば、1 kHz での RC 低域通過フィルタ（−16.072 dB、−80.96°）や、1 ms での
RC の充電（理想ステップの解析解 0.632121 V に対して 0.632105 V）です。

### `tstep` はどのくらい小さくすればよいですか？

半分にしても、必要な値が変わらなくなるまでです。[例題](../examples/rc_step.sp)の RC の充電で、誤差の減り方を
示します。時定数は 1 ms で、1 ms の厳密値は 0.632121 V です。

| `tstep` | 時定数あたりの刻み数 | 点の数 | 1 ms の V(out) [V] | 誤差 [V] |
| ---: | ---: | ---: | ---: | ---: |
| 200 µs | 5 | 26 | 0.6265624 | −5.6e-3 |
| 100 µs | 10 | 51 | 0.6306687 | −1.5e-3 |
| 50 µs | 20 | 102 | 0.6317482 | −3.7e-4 |
| 20 µs | 50 | 252 | 0.6320600 | −6.1e-5 |
| 10 µs | 100 | 502 | 0.6321053 | −1.5e-5 |
| 5 µs | 200 | 1,002 | 0.6321167 | −3.8e-6 |
| 1 µs | 1,000 | 5,002 | 0.6321204 | −1.5e-7 |

刻みを半分にすると誤差は 4 分の 1 になり、2 次の方法のとおりです。1 µs では、厳密値の計算に入っていない 1 ns の
立ち上がり時間が、残りの誤差の大部分を占めます。時定数が 1 つの回路で誤差を 10<sup>−4</sup> にするなら、時定数あたり
50 刻みほどで足ります。時定数がいくつもある回路では、見たい中で最も速いものに合わせてください。

### どの積分法を使えばよいですか？

まず固定刻みの既定値 `trap`（台形則）で解き、スイッチング後に点が交互に振れるなら `tr_bdf2` や `gear` と比べます。
発振器では振幅と位相を別々に確認します。[波形別の選び方](TRANSIENT_ANALYSIS.ja.md#波形を見て積分法を選ぶ)も参照してください。

[RC の放電例](../examples/rc_discharge.sp)で `.OPTIONS METHOD=<名前>` だけを変えた結果です。
初期値 1 V、時定数 1 ms、固定刻み 10 µs で、1 ms の厳密値は $e^{-1}$ V です。

| `METHOD` | 方法 | 理論次数 | 1 ms の V(out) [V] | 絶対誤差 [V] |
| --- | --- | ---: | ---: | ---: |
| `euler` | BE | 1 | 0.36971121 | 1.83177e-3 |
| `trap` | TRAP | 2 | 0.36789468 | 1.52375e-5 |
| `gear` | BDF2 | 2 | 0.36791326 | 3.38212e-5 |
| `gear3` | BDF3 | 3 | 0.36790544 | 2.60034e-5 |
| `ndf2` | NDF2 | 2 | 0.36790015 | 2.07137e-5 |
| `tr_bdf2` | TR-BDF2 | 2 | 0.36789624 | 1.67985e-5 |

`ADAPTIVE_STEP=1` でも明示した積分法は開始処理後に使われます。可変刻みで `METHOD` を省略するか
`auto` にすると、BE で始めて BDF2 に進みます。`MAXORD=3` を指定すると BDF3 も使い、振動しない回路では誤差が減ります。
減衰の弱い共振がある回路では指定しないでください。

### `METHOD` を指定すると、すべての素子がその方法で計算されますか？

いいえ。`METHOD` はソルバーが使う積分法を選びます。各素子のどの項に適用するかはモデルの実装で決まります。
例えば `METHOD=gear3` では、開始処理後にレベル 1・3 MOSFET の重なり容量に BDF3 を使います。
真性ゲート容量は、レベル 1 ではカードに `TOX` があるときだけ入ります。レベル 3 では `TOX` がなくても 100 nm として入ります。
積分法を替えても波形の差が小さいときは、まず[対象の容量や電荷がモデルに含まれるか](TRANSIENT_ANALYSIS.ja.md#デバイスモデルの制約)を確認してください。

### 時間刻みは可変ですか？

省略時と `.OPTIONS ADAPTIVE_STEP=0` は固定刻みです。`tstep`（`tmax` が短ければ `tmax`）で刻み、電源の角にも刻みを合わせます
（[TRANSIENT_ANALYSIS](TRANSIENT_ANALYSIS.ja.md)）。`.OPTIONS ADAPTIVE_STEP=1` を指定すると、
[LTE](GLOSSARY.ja.md#lte) から刻みを選び、`tmax` まで伸ばします。刻みを伸ばすには、`tstep` より長い `tmax` を
与えてください。固定刻みが波形に対して粗すぎると、[警告](USER_MANUAL.ja.md#the-fixed-step-of-時間-is-too-long-for-vノード-が出る)が出ます。二つの刻み方と ngspice-47 の比較は[表](TRANSIENT_ANALYSIS.ja.md#固定刻みと可変刻みの選び方)にあります。

可変刻みの点は、切りのよい時刻に乗りません。値は `.MEASURE TRAN v1 FIND v(out) AT=1m` で読んでください。両側の点から
補間します。

| RC の充電、`.tran 10u 5m 0 100u` | 点の数 | 1 ms の V(out) [V] | 誤差 [V] |
| --- | ---: | ---: | ---: |
| 固定刻み（10 µs） | 502 | 0.632105 | −1.5e-5 |
| `.OPTIONS ADAPTIVE_STEP=1` | 68 | 0.632724 | +6.0e-4 |

### 動作点が収束しないときはどうすればよいですか？

失敗の知らせが出るのは、プログラムが自分で Gmin ステッピング、ソースステッピング、疑似過渡を試したあとです。

![まずニュートン法で解く。失敗すると Gmin ステッピング、ソースステッピング、1 桁ずつの Gmin ステッピング、疑似過渡を順に試し、最初に収束したものを動作点とする。すべて失敗すると終了コード 1 で終わる。](figures/op-fallback.ja.svg)

末尾の `DC analysis failed to converge` **より前**に、詳しい診断がないか確認してください。
行列が特異だと解が一意に決まりません。メッセージには行列の分解で問題が見つかった未知数が出ます。

| メッセージ | 最初に確かめること |
| --- | --- |
| `singular matrix: check V(x)` | `x` につながる制御電源の向きと符号を確認する。つながるのが `G`、`F`、電流の形の `B` 電源とキャパシタだけになっていないかも見る |
| `1e-06 A flows into x, from where no DC path leads to ground` | 電流源がキャパシタを充電している。`UIC` で始めるか、`.IC` で `V(x)` を与える |
| `singular matrix: check I(V2)` | 理想電圧源のループを探す。電圧の指定や、実際にある直列抵抗を省略していないかを確認する |
| `DC analysis failed to converge` だけ | 下記のニュートン反復の警告を調べる |

<a id="singular-example"></a>

例えば次の回路では、グラウンドへの抵抗があっても `singular matrix: check V(x)` が出ます。

```spice
Admittance cancellation
R1 x 0 1k
G1 x 0 x 0 -1m
I1 0 x 1m
.op
.end
```

[制御電流源](REFERENCE_MANUAL.ja.md#電源) `G1` の −1 mS が `R1` の +1 mS を打ち消します。
節点方程式は `0 S × V(x) = 1 mA` となり、これを満たす電圧はありません。
`G1` の符号を確認します。`-1m` を `1m` に変えると合計 2 mS になり、`V(x) = 0.5 V` です。

落ち着かないときは、まず、最初の警告に出るノードの周りを調べます。最後の反復で電圧がいちばん大きく動いたノードです。

```text
warning: DC analysis failed to converge after 100 iterations; V(b) changed most in the last iteration
```

次に、この順に試してください。

1. 単位と極性を確かめる。メガオームのつもりの `1M` や、上下を逆につないだ `PMOS` がよくある原因です。
2. `.NODESET V(out)=2.5` で、答えに近い出発点を与える。
3. `.OPTIONS ITL1=500` で、反復の上限を上げる。
4. 別の方法を選ぶ。`DYN_GMIN=1`、`CONTINUATION=1`（[ユーザーマニュアル](USER_MANUAL.ja.md#動作点を収束させる)）。
5. 収束するまで回路を小さくする。原因が、保持電流の近くの SCR や TRIAC なら、
   [既知の問題](../KNOWN_ISSUES.ja.md#デバイスモデル)を参照してください。

### 過渡解析が `Newton iteration limit` で止まるときはどうすればよいですか？

メッセージには、最後の反復で電圧がいちばん大きく動いたノードと、値の定まらなかったノードのうち容量のないものの
名前が出ます。

```text
transient step 21 from t=1.875e-10 s with dt=1e-15 s: Newton iteration limit (ITL4=20) reached; V(s6) changed most in the last iteration; no capacitance holds V(s6) (.OPTIONS CSHUNT adds one to every node)
```

負荷のないインバータの出力のように、容量のないノードの電圧は、時間をかけずに変わることができます。刻みを小さくしても
解けるようにはなりません。負荷を描くか、トランジスタに `CGSO`、`CGDO` か接合容量を与えます。または、すべてのノードに
小さな容量を足します。

```spice
.OPTIONS CSHUNT=1e-18
```

`ADAPTIVE_STEP=1` では、1e-15 などの大きめの値にします。負荷のないインバータ 6 段の例では、1e-18 F と 1e-17 F とで、
切り替わりの時刻の差は 0.1 ps 未満でした。最後の出力だけは 1 ps でした。詳しくは[既知の問題](../KNOWN_ISSUES.ja.md#デバイスモデル)に
あります。

容量のないノードの名前が出ないときは、メッセージにあるノードのまわりで、モデルと単位を確かめます。`METHOD=gear` や、別の
`tstep` も試してください。

### 収束しなかったステップから再開できますか？

v0.0.5 では、最終的な収束失敗で終了します。`--result run.json` を付けておくと、
[電圧が定まらなかったノード](RUN_RESULT.ja.md#収束しなかったノード)を最大 3 つ確認できます。名前だけでは原因は分かりません。

v0.0.6 で制御側が事前に [`retryStep/1`](RUN_CONTROL.ja.md#収束しなかった過渡ステップを試し直す) を有効にした場合は、
過渡ステップで自動復旧を使い切り Newton 反復の上限に達すると一時停止します。
例えば `set` で `ITL4` を増やし、同じ `failureId` で `retry` を送ります。次の 1 ステップが確定すると
再び一時停止します。波形を確認し、続けるときは `run` を送ります。動作点は再試行の対象外です。

### ngspice と結果が違うのはなぜですか？

違いの大きさから、原因の見当がつきます。

| 違い | 考えられる原因 | 確かめること |
| --- | --- | --- |
| ダイオードやバイポーラの電流で、相対で約 10<sup>−5</sup> | 熱電圧に使う k と q の値の違い | 対処は要らない |
| 約 10<sup>−12</sup> A | GMIN を入れる場所の違い | `.OPTIONS GMIN` |
| 波形の立ち上がりや立ち下がりで違う | ngspice は刻みを自分で選び、kirimaspice は `tstep` で刻む | `tstep` を半分にする |
| `TR=0` の `PULSE` で始まるステップ | ここでは理想のステップ、ngspice では `TSTEP` かけて変わる | 立ち上がり時間を書く |
| レベル 3 MOSFET で数 %（`VMAX` があるとそれ以上） | `KAPPA` があると、ngspice-47 は公開された式から外れる。ngspice-47 の `.options badmos3` で公開された式になる | [既知の問題](../KNOWN_ISSUES.ja.md#デバイスモデル) |
| 回路がまるで違う | 意味の違う素子（`Y`）、読まないパラメーター | 警告と、[ngspice からの移行](PORTING.ja.md) |

各行のもとになった測定は [KNOWN_ISSUES](../KNOWN_ISSUES.ja.md) にあります。どれにも当てはまらなければ、
[報告してください](#どうすれば手伝えますか)。

### 商用シミュレータと比べていますか？

いいえ。このプロジェクトは、HSPICE（Synopsys）や Spectre（Cadence）のような商用の SPICE シミュレータの
ライセンスを持っていません。kirimaspice をそれらで確かめたことはなく、このプロジェクトのために動かしたり
比べたりすることもしません。その出力、ログ、波形、診断のメッセージは、テストの期待値にも、実装の判断にも
使いません。結果を非公開にしておけば使ってよい、ということにはなりません。期待値は、モデルの仕様、解析解、
または版を記録した [ngspice の参照実行結果](OPEN_SOURCE_TOOLS.ja.md)から決めます。

このようなツールに適用される条件の、公開されている例を 2 つ挙げます。どちらも 2026-11-14 に、ログインせずに
読みました。

- [Synopsys Cloud Service Agreement 2024](https://www.synopsys.com/cloud/service-agreement.html)：9.3.2 節、
  9.3.5 節、9.3.7 節は、製品のリバースエンジニアリングや、製品に含まれるアルゴリズムやアイデアを引き出すこと、
  製品やその出力を Synopsys と競合する製品の開発や改良に使うこと、製品のベンチマークやその結果の開示を
  禁じています。
- Cadence の [Design Materials & Cloud Platform のクリックスルーの条件](https://www5.cadence.com/rs/070-BII-206/images/SOFTWARE%20LICENSE%20AGREEMENT_FNL.pdf)
  （文書の中の日付は 2020-07-29）：使えるのは評価と実演だけで、設計ツールのベンチマークには使えず、暗号化
  された部分のリバースエンジニアリングは禁じられ、そこから得たベンチマークや競合の分析は Cadence の機密情報
  とされています。

公開されている契約の文面を読むことと、製品のライセンスを持つことは別です。これらの例は、このプロジェクトが
その契約を結んだことも、その契約がこのプロジェクトに適用されることも意味しません。HSPICE と Spectre そのものの
ライセンスの条件は、公開されているものを見つけられませんでした（未確認）。条件は製品、契約、法域によって違い、
普通の使い方がすべて禁じられていると言うつもりもありません。商用シミュレータを使わないのは、このプロジェクトの
運用の方針です。商用シミュレータとの互換性や結果の一致は未確認です。投稿の決まりは
[下の質問](#商用シミュレータの出力を-issue-に載せてよいですか)にあります。

### スキップされる比較のテストがあるのはなぜですか？

`BSIM4ComprehensiveTest.NgspiceComparison` は、ngspice が入っていなければスキップされます。
比較のテスト 20 件は、参照データがない場所を探していたため以前はスキップされていましたが、今は
実行されます。BSIM4 の温度のテストはリポジトリに入れた ngspice-45.2 の参照データに対して、
VDSAT 分岐のテストは ngspice-45.2 で確認した参照値に対して、BSIM4 のインバーターチェーンの過渡解析は
保存した ngspice-47 の波形に対して実行されます（[KNOWN_ISSUES](../KNOWN_ISSUES.ja.md#テスト)）。
v0.0.3 では、[通常の CI](https://github.com/kurochan001/kirimaspice/actions/runs/51963581216) の各ジョブで 2,424 件のうち 1 件をスキップし、
ngspice 42 を入れた [Nightly](https://github.com/kurochan001/kirimaspice/actions/runs/52013331292) では、すべてに合格しました。

<a id="pss-choice"></a>

### 周期入力には `.TRAN` と `.PSS` のどちらを使いますか？

起動時の波形や定常状態に落ち着くまでの様子、周期ごとの変化を見るには `.TRAN` を使います。
駆動周期が分かっていて、対応する回路の定常波形を 1 周期だけ求めたい場合は [`.PSS`](PERIODIC_ANALYSIS.ja.md) を単一の温度で単独実行します。
自励発振器の未知の周期を探す用途には使えません。

```sh
kirimaspice --raw-out periodic.raw examples/periodic_rc.sp
```

[この例](../examples/periodic_rc.sp)の周期は 100 µs、刻みは 1 µs です。両端を含むので **101 点** あります。
`v(out)` は始点と終点で約 0.487509 V、50 µs で約 0.512491 V です。
[最初の 1 周期と定常状態の 1 周期を図で比較](PERIODIC_ANALYSIS.ja.md#first-period)できます。
[残差比](GLOSSARY.ja.md#residual-ratio)は 1 周期後に状態が再現するかを示します。精度を調べるには刻みを半分にして比較します。
失敗しても以前のファイルが残る場合があるので、新しい出力名を使い、読み込み前に終了コードを確認してください。

<a id="noise-plots"></a>

### 雑音解析でプロットが二つできるのはなぜですか？

一つ目は周波数ごとの雑音、二つ目は掃引した帯域全体の雑音です。[雑音解析の例](../examples/rc_noise.sp)では
コンデンサが **1 pF** で、1 kHz から 100 GHz まで掃引します。

```sh
kirimaspice --raw-out noise.raw examples/rc_noise.sp
```

| プロット | 出力側の量 | この例の値 |
| --- | --- | --- |
| `Noise Spectral Density Curves` | `onoise_spectrum`（V/√Hz） | 1 kHz で約 4.07 nV/√Hz |
| `Integrated Noise` | `v(onoise_total)`（実効値、V） | 帯域全体で約 64.3 µV |

[雑音密度](GLOSSARY.ja.md#noise-density)を二乗し、周波数について積分して平方根を取ると実効値になります。
`inoise` は入力電源に換算した雑音です。このローパス回路は高周波で利得が下がるため、入力換算と出力の合計値には大きな差が生じます。

<a id="read-s21"></a>

### 2 ポートのファイルから `S21` を読むには？

基準インピーダンスを指定したポート間の伝送を調べるには [`.SP`](GLOSSARY.ja.md#s-parameters)、ノード電圧を求めるには `.AC` を使います。
リポジトリのルートで[フィルターの例](../examples/lowpass_sparam.sp)を実行します。

```sh
kirimaspice -o sweep examples/lowpass_sparam.sp
```

`sweep.s2p` の `# Hz S RI R 50` は、周波数が Hz、数値が実部と虚部の組、基準が 50 Ω という意味です。
周波数に続く並びは `S11`、**`S21`**、`S12`、`S22` です。1 GHz では 2 組目が約 −0.5 と −0.5 で、
大きさは `√(0.5² + 0.5²) ≈ 0.707`、つまり **−3.01 dB** です。[Touchstone の書式](REFERENCE_MANUAL.ja.md#touchstonesp)も参照してください。

<a id="component-variation"></a>

### 部品のばらつきには `.SENS`、`.STEP`、`.MC` のどれを使いますか？

| 知りたいこと | 解析 | 結果の読み方 |
| --- | --- | --- |
| 基準値付近でどの部品が最も効くか | [`.SENS`](GLOSSARY.ja.md#sensitivity) | 同じ割合だけ変える場合は DC の正規化感度を比べる。AC の微分値は複素数で、周波数によって変わる |
| 900 Ω、1 kΩ、1.1 kΩ でどう変わるか | [`.STEP PARAM`](GLOSSARY.ja.md#parameter-step) | `R1 in out {r}`、`.param r=1k`、`.step param r list 900 1k 1.1k` を使い、3 回の結果を比べる |
| 仮定した分布で遮断周波数がどれだけ散らばるか | [`.MC`](../examples/rc_monte_carlo.sp) | 部品の乱数分布とシードを指定し、ばらつきと一緒に試行回数や失敗件数も確認する |

微分値から見積もれるのは基準値付近の小さな変化です。大きく変える場合は実際の値で再計算してください。

## デジタルシミュレータとの協調シミュレーション

### デジタル・アナログ混在シミュレーションには何が必要ですか？

| 部品 | 役目 | ある場所 |
| --- | --- | --- |
| `kirimaspice_c` | アナログ回路を 1 ステップずつ解く | このリポジトリの共有ライブラリ |
| VPI プラグイン | 信号とノードをつなぎ、二つの時刻を合わせる | [kirimasim-ams](https://github.com/kurochan001/kirimasim-ams) |
| VPI のある Verilog シミュレータ | デジタル側を動かし、波形ファイルを書く | kirimasim、または Icarus Verilog |
| `adc_bridge` と `dac_bridge` のあるネットリスト | どのノードをどの信号につなぐかを決める | 自分で書く。[比較器の例](MIXED_SIGNAL.ja.md#正弦波がしきい値を横切る時刻を見る)から始められる |

`real` の値をつなぐだけなら、ブリッジの素子は要りません
（[何をどちらに渡すか](MIXED_SIGNAL.ja.md#何をどちらに渡すか)）。

### どのデジタルシミュレータとつなげますか？

| シミュレータ | 状態 |
| --- | --- |
| [kirimasim](https://github.com/kurochan001/kirimasim) | macOS arm64 と Ubuntu aarch64 で検証済み（2026-12-03）。アナログとデジタルの信号を 1 つの FST に記録する |
| Icarus Verilog 13.0 | 同じ実行で検証済み。デジタルのイベントと実数の電圧が kirimasim と一致した |
| Verilator など、VPI のあるほかのもの | 未確認。[比較器の例](MIXED_SIGNAL.ja.md#正弦波がしきい値を横切る時刻を見る)を動かし、二つの交差時刻を比べれば確かめられる |
| 商用シミュレータ | 未確認。[このプロジェクトでは動かさない](#商用シミュレータと比べていますか) |

### `requires a mixed-signal session` で止まるのはなぜですか？

ネットリストに `A` 素子があります。デジタル側を駆動して読むホストが必要なので、コマンドラインでは終了コード 2 で
止まります。プラグインか [C のインターフェース](REFERENCE_MANUAL.ja.md#c-のインターフェース)で実行してください。アナログ部分だけを
試すなら、ブリッジを電源に置き換えます。

### セッションで可変刻みや、複数の回路を使えますか？

セッションは固定刻みだけで、`ADAPTIVE_STEP=1` は拒否します。ホストが、確定した点に戻れなければならないためです。
1 つのプログラムに複数のセッションを並べることはできます。二つの RC 回路を C のインターフェースで交互に進めると、
1 ms で 0.632105 V と 0.393462 V になり、それぞれ単独の値（1 − e⁻¹ と 1 − e<sup>−1/2</sup>）と合いました。
1 つのセッションを同時に 2 か所から呼ばないでください。複数のスレッドに分けたセッションは試していません。

## プラットフォームと性能

### どのプラットフォームで動きますか？

[検証結果](../README.ja.md#現状)には、macOS arm64 での `94cf1ba8`（GCC 16.2.0、Apple Clang 21）と
Ubuntu 24.04 x86-64 での v0.0.6（GCC、Clang）を掲載しています。v0.0.6 の通常 CI でスキップしていた ngspice の比較も、C++26 移行後は通常 CI で実行します。
ngspice を入れた実行と OSDI を有効にした実行は表で区別しています。Windows と WSL 2 は未確認です。

### 複数のスレッドを使いますか？

configure のときに OpenMP が見つかると、AC 解析は周波数の点を並列に解き、大きな系のベクトルの演算の一部も
並列に行います（コードで読んだことです）。Apple clang では OpenMP なしでビルドされます。速くなる割合は
測っていません。

### どのくらい速いですか？

一般的なベンチマークは行っていません。[KNOWN_ISSUES](../KNOWN_ISSUES.ja.md#解析) に、BSIM3 と BSIM4 の
インバータのリング発振器、ほとんどが止まっているインバータの列、200 段の RC ラダーの過渡解析を測った結果と、再現のためのコマンドがあります。
かかる時間は ngspice-47 の 0.4〜1.0 倍です（2026-12-26）。

実用になる回路の大きさの目安として、100 Ω と 10 pF の RC ラダーを v0.0.1 で測りました。

| 段数 | 未知数 | 動作点 | 1,000 ステップの過渡解析 |
| ---: | ---: | ---: | ---: |
| 50 | 52 | 0.003 s | 0.015 s |
| 200 | 202 | 0.003 s | 0.052 s |
| 800 | 802 | 0.006 s | 0.194 s |
| 3,200 | 3,202 | 0.017 s | 1.18 s |

プログラム全体の実行時間で、1 回動かしたあとの 5 回の中央値です。`.TRAN 1n 1u` で、保存したノードは 1 つです。
CPU 2 コアの仮想マシン（2.3 GHz、Ubuntu 24.04、GCC 13.3.0、SuiteSparse 7.6.1）で 2026-12-20 に測りました。最も大きな
回路で使ったメモリは 40 MiB です。ラダーは、行列が疎で線形のままなので楽な部類です。トランジスタは 1 つあたりの計算が
重く、中でも BSIM4 は式が長いので、最も時間がかかります。

### 雑音解析には Sparse 1.3 も必要ですか？

いいえ。kirimaspice は DC・過渡・AC 解析に加え、`.NOISE` も KLU で解きます。
雑音解析に Sparse 1.3 が必要という制約は ngspice 47 のものです。
RC 回路での比較結果と別のソルバーを検討する条件は[線形ソルバーは KLU だけで十分か](notes/klu-and-sparse.ja.md)にまとめました。

## 開発と貢献

### コードは AI が書いているのですか？

大部分は AI のツールが生成しています。仕様、期待値、公開する文面は人が決め、承認します。決まりは
[AI_POLICY](spec/AI_POLICY.ja.md) にあります。AI と作ったコミットには `Assisted-by` のトレーラーを
付けます。

### ネットリストの文法やインターフェースは変わりますか？

変わることがあります。0.x の開発の間は、インターフェース、ネットリストの文法、出力の形式が変わる可能性があります。
変更は[リリースノート](../CHANGELOG.ja.md)に書きます。あとで再現したい結果には、版、コミット、ネットリストを添えて
おいてください。

### 文書は、どちらの言語が正ですか？

英語版です。日本語版はその訳で、食い違うときは英語版に従います。食い違いの報告を歓迎します。

### 図はどうやって作っていますか？

図は SVG です。多くは、結果が変わったときに描き直せるよう、Python の標準ライブラリだけを使うスクリプトで描いています。
残りは手で書いたものです。

| スクリプト | 描くもの |
| --- | --- |
| `tools/guide_figures.py` | README、マニュアル、例題の図（日本語と英語）。波形の図はプログラムを実行して描く |
| `tools/device_figures.py` | [図で見る素子モデル](DEVICE_MODELS.ja.md)の図。図記号のほかは、プログラムを実行して描く |
| `tools/solver_figures.py` | [回路方程式の解き方](SOLVER_ALGORITHMS.ja.md)の図 |
| `tools/progress_figure.py` | [TODO](../TODO.ja.md) と[開発計画](notes/status-plan.ja.md)から README の進捗と着手順の図を描く |

### プルリクエストを送れますか？

まだ送れません。当面、受け付けるのは Issue と仕様の提案だけです（[CONTRIBUTING](../CONTRIBUTING.ja.md)）。

### 商用シミュレータの出力を Issue に載せてよいですか？

いいえ。Issue の本文、コメント、添付には載せないでください。出力、ログ、スクリーンショット、波形、診断の
メッセージのほか、匿名にした抜粋、要約、ほかの人が動かした結果も同じです。商用のツールと一緒に配られたものや、
秘密保持契約のもとにあるネットリスト、モデル、文書（ファウンドリのモデルのパラメーターなど）も同じです。報告の
ために商用シミュレータを動かしたり、ほかの貢献者に動かしてもらったりもしないでください。

期待する振る舞いは、モデルの仕様の節か解析解、自分で書いた最小のネットリスト、必要なら
[その用途で認められたオープンソースのシミュレータ](OPEN_SOURCE_TOOLS.ja.md)の結果と版を添えて、自分の言葉で書いてください。
商用シミュレータの出力が投稿された場合は、引用も要約も利用もせず、投稿した人かメンテナーに削除を頼んでください。

4 つの [Issue のフォーム](../.github/ISSUE_TEMPLATE/)は、どれもこの決まりを表示し、投稿の前に確認を求めます。
空の Issue は作れないようにしてあります。ただし、これらの仕組みは内容を調べるものではなく、メンテナーが空の
Issue として作ったもの、API やコマンドラインで作ったもの、後からのコメントや添付には効きません
（[GitHub のテンプレートの設定](https://docs.github.com/en/communities/using-templates-to-encourage-useful-issues-and-pull-requests/configuring-issue-templates-for-your-repository)を参照）。

### どうすれば手伝えますか？

できるだけ小さくしたネットリスト、コマンド、何を期待したかとその理由（モデルの仕様、解析解、
[認められたオープンソースのシミュレータ](OPEN_SOURCE_TOOLS.ja.md)の結果と版）、何が得られたかを付けて、
バグを報告してください。テストの期待値の誤りの報告や、`docs/spec/` の文書への提案も歓迎します。規格書、論文、マニュアルの文章や、
ファウンドリのモデルのパラメーターのような機密の情報は貼らないでください。

### 脆弱性はどう報告すればよいですか？

[SECURITY](../SECURITY.ja.md) にあるとおり、GitHub の private vulnerability reporting で非公開で
報告してください。

### kirimaspice と kirimasim の関係は？

[kirimasim](https://github.com/kurochan001/kirimasim) は姉妹プロジェクトの SystemVerilog シミュレータです。
VPI ブリッジを介して kirimaspice の固定ステップ過渡解析を駆動し、結果を読み戻せます。
kirimasim では両側の信号を一つの FST に記録できます。[デジタル・アナログ混在シミュレーションの例と検証結果](MIXED_SIGNAL.ja.md)

### ライセンスは何ですか？仕事で使えますか？

Apache License 2.0 with LLVM Exceptions で、条件のもとで商用利用も認めています。正式な条件は [LICENSE](../LICENSE) に
あります。BSIM4 のモデルのコードに基づくファイルは ECL-2.0 にも従い、
システムから動的にリンクする KLU と BTF は LGPL-2.1-or-later です（[README](../README.ja.md#ライセンス)、
[THIRD_PARTY_NOTICES](../THIRD_PARTY_NOTICES.ja.md)）。
