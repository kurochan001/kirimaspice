# kirimaspice ユーザーマニュアル

[English](USER_MANUAL.md) · この文書は英語版を正とします。日本語版はその訳で、両者が食い違う場合は英語版に従います。

このマニュアルでは、kirimaspice のビルド、ネットリストの書き方、プログラムが行う解析の実行、
結果の読み方を説明します。**2026-12-06** にコミット `60c52d5` で見直しました。macOS 27.2.1（arm64）と
GCC 16.2.0 でビルドし、プログラムは `kirimaspice v0.0.0` と表示しました。例が示す値は、そのビルドを
実行して確かめました。2026-12-29 に、このマニュアルに完全な形で載せた 7 件のネットリストが、
公開版 v0.0.5 と開発版 `60f1a7ae` の両方で正常に終了することを確認しました。
2026-12-31 に `94cf1ba8` でも 7 件すべてが正常に終了しました。

オプション、素子、ディレクティブ、出力形式を引くときは[リファレンスマニュアル](REFERENCE_MANUAL.ja.md)を
使ってください。間違っていることや足りないことは [KNOWN_ISSUES.md](../KNOWN_ISSUES.ja.md) にあります。
下の決まりのうち、そこにある問題を避けるためだけのものには、そう書いてあります。

## 目次

- [ビルド](#ビルド)
- [最初のシミュレーション](#最初のシミュレーション)
- [ネットリストを書く](#ネットリストを書く)
- [解析を選ぶ](#解析を選ぶ)
- [結果を保存する](#結果を保存する)
- [Python のツールを使う](#python-のツールを使う)
- [ネットリストの部品を使い回す](#ネットリストの部品を使い回す)
- [動作点を収束させる](#動作点を収束させる)
- [終了コードとメッセージ](#終了コードとメッセージ)
- [困ったとき](#困ったとき)
- [問題を報告する](#問題を報告する)

## ビルド

以下は `main` の手順です。公開版 v0.0.6 を使う場合は [版ごとのビルド条件](../README.ja.md#ビルド)を参照してください。
既定の C++26 ビルドには CMake 3.30 以上、C++26 対応コンパイラ、Ninja、Git、SuiteSparse の開発用ファイル
（KLU 2.3.2 以上。SuiteSparse 7.6.1 に含まれる版）が必要です。
既定で有効なテストには Python 3.12 以上が必要です。初回の構成では、指定した版の依存ライブラリを取得するためネットワーク接続が必要です。

Ubuntu 24.04 で GCC 14 を使う例です。CMake が 3.30 より古い場合は、次のように仮想環境で更新します。
全テストを実行するために ngspice も入れます。

```sh
sudo apt install build-essential g++-14 cmake ninja-build python3-venv libsuitesparse-dev git ngspice
python3 -m venv build-venv
. build-venv/bin/activate
python3 -m pip install cmake==3.31.6
export CC=gcc-14 CXX=g++-14
```

C++23 を引き続き使う場合は、CMake 3.25 以上と C++23 対応コンパイラで
`-DCMAKE_CXX_STANDARD=23` を指定します。規格やコンパイラを変える際はビルド先を分けてください。
[両規格でのテストと数値比較](DEVELOPMENT.ja.md#compare-standards)

ソースのディレクトリで次を実行します。

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

- ビルドディレクトリはどこに置いてもかまいません。ここのコマンドは `build/` を使います。
- SuiteSparse が CMake の探さない場所にある場合は、最初のコマンドに `-DCMAKE_PREFIX_PATH=<その場所>`
  を加えます。
- `python3 tools/local_ci.py` はビルドとテストを実行し、失敗・スキップ・無効の件数を報告します。
  最新の実測値は [README の「現状」](../README.ja.md#現状) にあります。

プログラムは `build/kirimaspice` です。`build/kirimaspice --version` が版を表示します（例：`kirimaspice 0.0.7-dev (1234abcd)`）。
実行のときに最初に出すログの行にも版があります。`-dev` はリリースとリリースの間のビルドを表し、かっこの中はビルドしたコミットです。
ファイルを変更してビルドすると、その後ろに `-dirty` が付きます。ソースのアーカイブからのビルドでは、コミットは出ません。
結果を再現したいときは、この版を結果と一緒に残してください。

### 過渡解析を別のプログラムから使う

C++ の `TransientSession` には、解析済みのネットリストを渡すか、展開済みの回路を
セッション終了まで貸し出せます。C API はネットリストの文字列またはファイルを受け取ります。
共有ライブラリと C ヘッダーは次のコマンドでインストールできます。

```sh
cmake --build build --target kirimaspice_c
cmake --install build --prefix "$PWD/install" --component transient-api
```

`<kirimaspice/transient.h>` をインクルードし、`-lkirimaspice_c` でリンクします。
実行時には共有ライブラリと SuiteSparse をローダーが見つけられるようにしてください。
ハンドルごとに一つの固定ステップ過渡解析を、呼び出し元のスレッドで実行します。
`begin` で時刻ゼロの解が得られます。`advance(limit)` は受理したステップ一つ分だけ進むので、
指定時刻まで繰り返します。格子点の間にイベントを指定すると、その時刻まで短いステップを取ります。
`commit` は現在の解を確定し、`rollback` は素子の履歴も含めて直前の確定点に戻します。
波形配列を後で使う場合は、次に進む前や巻き戻す前にコピーしてください。
最後に `end` でセッションを解放します。[C のテスト](../tests/unit/test_transient_c.c) に呼び出しの全例があります。

![begin の後は時刻 0 の確定点にある。advance で仮の点が増え、commit で最後の点が確定し、rollback で確定点に戻る。失敗したステップは rollback するまで残り、駆動の変更は確定点でだけ受け付ける。](figures/transient-session-states.ja.svg)

ライブラリは、ホストの標準出力には何も書きません。警告とエラーは、`kirimaspice: ` で始まる 1 行ずつで標準エラー出力に出ます。
メッセージを自分で受け取るには、最初のセッションの前に、関数と、受け取る最も低いレベルを `kirimaspice_set_log` に渡します。

```c
static void take(void* context, kirimaspice_log_level level, const char* message) {
    fprintf((FILE*)context, "%d %s\n", (int)level, message);
}

kirimaspice_set_log(KIRIMASPICE_LOG_INFO, take, my_log_file);
```

`KIRIMASPICE_LOG_OFF` を渡すと何も出ません。関数には 1 件ずつ届きますが、ライブラリのスレッドから呼ばれることがあります。
関数の中でライブラリを呼び出さないでください。C++ のホストでは spdlog の既定のロガーを使います。
ホストが `src/main.cpp` のように別のロガーを設定しないかぎり、標準出力に書きます。

C と C++ のどちらからでも、ホストが設定したロケールによらず、ネットリストを同じように読みます。
小数点は常にピリオドで、大文字と小文字の対応は ASCII のものです。

すべての関数と、それを呼べる状態、返す状態コードは、[リファレンスマニュアルの C のインターフェース](REFERENCE_MANUAL.ja.md#c-のインターフェース)にあります。

ホストは独立電圧源の初期 DC 電圧を指定でき、各確定時刻で電圧を更新できます。
初期値は電源名と電圧（V）の組 `kirimaspice_source_voltage` を、ゼロ初期化した
`kirimaspice_session_inputs` に設定します。ネットリスト文字列は
`kirimaspice_transient_begin_configured`、ファイルは
`kirimaspice_transient_begin_file_configured` に渡します。その後の変更には
`kirimaspice_transient_drive_voltage` を使います。電圧は次の変更まで保持され、
変更直後のステップで積分履歴を再開します。独自の過渡波形を持つ電源に
ホスト電圧を重ねて指定することはできません。

`dac_bridge` と `adc_bridge` のモデルの `A` 素子は、セッションをホストの論理信号につなぎます。
`kirimaspice_transient_drive` で論理の入力を駆動し、`kirimaspice_transient_sample` で論理の出力を読みます。
kirimasim と使う例は[デジタル・アナログ混在シミュレーション](MIXED_SIGNAL.ja.md)にあります。
プログラム単独ではこのようなネットリストを実行せず、`<名前> requires a mixed-signal session` を出して
終了コード 2 で止まります。

## 最初のシミュレーション

リポジトリの `examples/test_simple_divider.sp` に、小さな分圧回路があります。

```spice
* Simple voltage divider test
* Expected: V(n2) = 1.65V (half of 3.3V)

.title Simple Voltage Divider

VDD n1 0 DC 3.3
R1 n1 n2 1k
R2 n2 0 1k

.op

.end
```

![VDD の正端子は n1、負端子はグラウンド 0。1 kΩ の抵抗 R1 と R2 の中点 n2 は 1.65 V。矢印は I(VDD) の正方向を示す。](figures/voltage-divider.svg)

実行します。

```sh
build/kirimaspice examples/test_simple_divider.sp
```

プログラムは、結果を標準出力に出します。

```text
=== DC Operating Point ===
V(0) = 0 V
V(n1) = 3.3 V
V(n2) = 1.65 V
I(VDD) = -0.00165 A
```

ログの行（`kirimaspice: info: ...` など）は標準エラーに出るので、
`build/kirimaspice examples/test_simple_divider.sp > out.txt` で結果だけを残せます。`--log-level warning` にすると、
`info` の行を出しません。

電源が回路に電流を供給しているので、`I(VDD)` は負です。SPICE と同じく、電圧源の電流は、`+` 端子から
電源の中を通る向きを正とします。

ほかのネットリストと、その解析解、プログラムの結果は [examples/](../examples/README.ja.md) にあります。

## ネットリストを書く

ネットリストはテキストファイルです。1 行ごとに役割があります。

![注釈を付けた RC 回路のネットリスト。1 行目はタイトル、アスタリスクで始まる行はコメント、V1、R1、C1 の行は名前とノードと値、ドットで始まる行は過渡解析と測定の指定。](figures/netlist-anatomy.ja.svg)

このまま実行すると `t50 = 0.000693202` と表示されます。出力が最終値の半分になるまでの時間は 0.693 ms で、
RC·ln 2 に当たります。

下の決まりは、ほかの SPICE シミュレータを使ってきた人が
よく驚くものです。すべての決まりは[リファレンスマニュアル](REFERENCE_MANUAL.ja.md#ネットリストの書式)にあります。

- **1 行目がタイトルです。** ngspice と同じく、中身は問わず、空でもタイトルです。空の行で始まるネットリストは
  タイトルが空で、2 行目は回路の行として読みます。`.title` は警告を出して無視します。
- **コメント** は、行頭の `*` や行中の `;` から行末までです。`;` は式や引用符の中でも有効です。
  波かっこや一重・二重引用符の外では、行頭か空白の後に `$ load` や `//load` とも書けます。
  `$` の直後には空白か行末が必要です。
- **継続行** は `+` で始めます。間に空行やコメント行を挟めます。前の行のコメントは継続行に及びません。
- **グラウンドは `0` です。** 大文字小文字を問わず、`gnd` という名前のノードもグラウンドです。
- **名前は大文字と小文字を区別しません。** `OUT` と `out` は同じノードで、ノードの名前は小文字で
  書き出します。素子の名前、モデル名、`DC`、`AC`、`PULSE` などのキーワード、ディレクティブの名前も
  区別しません。
- **数**には、ngspice と同じく、倍率 `T`、`G`、`MEG`、`K`、`MIL`、`M`、`U`、`N`、`P`、`F`、`A` を
  大文字でも小文字でも付けられます。**`M` は大文字でも小文字でもミリ**で、10⁶ は `1MEG` と書きます。
  数や倍率の後ろの文字は無視するので、`10mA` は 0.01、`1kHz` は 1000、`10MHz` は 0.01、`1A` は 10⁻¹⁸ です。
  倍率か `R` を小数点の位置に書けます（`4k7` は 4700、`4R7` は 4.7）。
  数の後ろのそれ以外のものはエラーです（`2*1k`、`1.5.3k`）。式（`{2*1k}` は 2000）と `.OPTIONS` の値
  （`ITL1=1k` は 1000）も倍率を取ります。
- **`.MODEL` の行は、ネットリストのどこに置いても構いません。** それを使う素子の前でも後でも
  使えます。
- **電源は、DC の値、AC の入力、波形（`PULSE`、`SIN`、`EXP`、`PWL`、`SFFM`、`AM`、`TRNOISE`、`TRRANDOM`）を取り、どれも
  省けます：** `V1 in 0 DC 0 AC 1 PULSE(0 1 0 1n 1n 1 2)`。`PULSE(0 1)` と書くと、遅延は 0、立ち上がり・立ち下がり時間は
  `TSTEP`、パルス幅と周期は `TSTOP` になります。各時間が波形のどこにあたるかは
  [リファレンスマニュアルの図](REFERENCE_MANUAL.ja.md#電源)を参照してください。
- `.END` でファイルは終わりません。その後の行も読みます。

過渡解析の例として、ステップで充電する RC 回路です。

```spice
RC step response
V1 in 0 DC 0 PULSE(0 1 0 1n 1n 1 2)
R1 in out 1k
C1 out 0 1u
.tran 10u 5m
.end
```

### コンパイル済みの Verilog-A モデルを試す

v0.0.6 を `-DKIRIMASPICE_WITH_OSDI=ON` でビルドし、[分圧回路の手順](notes/verilog-a-osdi-plan.ja.md#run)に沿って
使う環境向けにモデルをコンパイルします。**ライブラリを開くとネイティブコードが実行されることがあります。信頼できるものだけを指定してください。**
実行ファイルとライブラリを `build/external` に置いた場合は次のように実行します。

```sh
build/external/kirimaspice --osdi "$PWD/build/external/devices.osdi" examples/osdi_divider.sp
```

[ネットリスト](../examples/osdi_divider.sp)の `N1 high out k_resistor r=500 scale=2` は 1 kΩ の抵抗です。
`R2` と合わせて 3.3 V を半分に分けます。出力に `V(out) = 1.65 V` と表示されることを確認してください。

## 解析を選ぶ

まず調べたいことから主な解析を選びます。詳しい構文、温度ごとの実行、高調波の指定は後の表にあります。

| 調べたいこと | 主な解析 |
| --- | --- |
| バイアスの電圧と電流、[トランジスタ](REFERENCE_MANUAL.ja.md#トランジスタとダイオードの動作点の値)の `gm`、`gds`、`vth` | 動作点：`.OP` |
| 電源の値、抵抗値、温度を変えたときの応答 | DC スイープ：`.DC` |
| 時間に対する波形 | 過渡解析：`.TRAN` |
| 周波数に対する小信号の振幅と位相 | AC 解析：`.AC` |

図は、一つの増幅器にこの四つを尋ねたものです（[例題](../examples/README.ja.md#一つの増幅器に五つの解析)）。

![一つのソース接地増幅器についての四つの図：回路と動作点、伝達特性とその点での傾き、ゲートとドレインの正弦波、周波数に対する利得。](figures/four-analyses.ja.svg)

ほかに知りたいことには、それぞれの解析と、実行できる例題があります。

| 知りたいこと | 書くもの | 例題 |
| --- | --- | --- |
| 部品の値で結果がどう変わるか | `.STEP PARAM` | [三つの容量を一度に](../examples/README.ja.md#三つの容量を一度に) |
| 遅延の長さ、最大値の高さ | `.MEASURE` | [CMOS インバータ](../examples/README.ja.md#cmos-インバータ) |
| 波形にどんな高調波があるか | `.FOUR` | [方形波の高調波](../examples/README.ja.md#方形波の高調波) |
| 波形にどんな周波数が含まれるか | `.control` と `linearize`、`fft` | [方形波のスペクトル](FAQ.ja.md#波形のスペクトルはどうすれば求められますか) |
| トランジスタの `gm` や `vth` の値、必要な幅 | `.OP`、`@m1[gm]` | [gm/ID から幅を決める](../examples/README.ja.md#gmid-からトランジスタの幅を決める) |
| 雑音の大きさと、それを出す素子 | `.NOISE`、`.control` の `noise` | [フィルタの熱雑音](../examples/README.ja.md#フィルタの熱雑音)、[素子ごとの分](REFERENCE_MANUAL.ja.md#control-ブロックで雑音や-s-パラメータの結果を使う) |
| 増幅器のひずみの大きさ | `.DISTO` | [増幅器のひずみ](../examples/README.ja.md#増幅器のひずみ) |
| 回路は振動するか、その速さ | `.PZ` | [RLC のステップ応答](../examples/README.ja.md#rlc-のステップ応答) |
| 電力、平均、最大値、それが部品でどう変わるか | `.control` と `let` | [結果を使って計算する](#結果を使って計算する) |
| トランジスタにどのモデルを使うか | `.MODEL` | [図で見る素子モデル](DEVICE_MODELS.ja.md#モデルを選ぶ) |

プログラムが実行する解析は次のとおりです。

| 書くもの | プログラムが実行するもの |
| --- | --- |
| `.op`（または何も書かない） | DC 動作点 |
| `.DC <電源> <開始> <終了> <刻み>` | 電源の DC スイープ |
| `.DC <電源1> ... <電源2> <開始2> <終了2> <刻み2>` | 入れ子のスイープ。2 つ目の電源の値ごとに 1 つ目の電源を掃引 |
| `.DC R1 1k 10k 1k`、`.DC TEMP -40 125 5`、`.DC PARAM rv 1k 10k 1k` | 抵抗、温度、パラメーターの同じスイープ。`DEC`、`OCT`、`LIST` も使える（[書式](REFERENCE_MANUAL.ja.md#dc-の掃引)） |
| `.TRAN <tstep> <tstop> [<tstart> [<tmax>]] [UIC]` | 過渡解析 |
| `.AC DEC\|OCT\|LIN <n> <fstart> <fstop>` | 小信号 AC 解析 |
| `.TF v(<ノード>) <電源>` | 電源から出力への小信号の直流の利得と、入力と出力の抵抗 |
| `.SENS v(<ノード>)` | 動作点での DC 感度 |
| `.SENS v(out) AC DEC 10 1k 100k` | 1 kHz から 100 kHz まで、1 デケードにつき 10 点での複素 AC 感度 |
| `.NOISE V(<出力>) <電源> DEC\|OCT\|LIN <n> <fstart> <fstop>` | 周波数ごとの出力の雑音と入力換算の雑音 |
| `.DISTO DEC\|OCT\|LIN <n> <fstart> <fstop> [<f2overf1>]` | 小さい信号の高調波、または 2 つの音の相互変調 |
| `.PSS <周期> <刻み> [MAXITER=n]` | v0.0.6 で駆動回路の[定常波形 1 周期分](PERIODIC_ANALYSIS.ja.md)を求めます。時間はどちらも秒で指定し、`.PSS` を単独で実行します。 |
| `.TEMP <t1> <t2> ...`（°C） | 各温度でのすべての解析（下を参照） |
| `.STEP PARAM <名前> <開始> <終了> <刻み>`、`.STEP PARAM <名前> LIST <値>` | パラメーターの値ごとに 1 回ずつ、すべての解析（下を参照） |
| `.FOUR <f> v(<ノード>) ...` | 過渡解析の後に、それぞれの信号の高調波 |

`.PSS` を除き、1 つのネットリストで複数の解析を指定できます。実行の順は、DC スイープ、動作点、伝達関数、感度、過渡解析、AC、ひずみ、ノイズです。
`.OP` と `.DC` の両方があると、ngspice と同じく両方を実行します。何も指定しないネットリストでは、`.OP` が
あるものとして動作点を実行し、電圧と電流を表示して、出力ファイルも書きます。

プログラムは、パーサーが読んだ解析を実行します。解析の行は、`+` の継続行をつないだ後のもの、
`.INCLUDE` と `.LIB` のファイルの中のもの、`.IF` で選ばれた分岐のものを数え、コメントの中のものは
数えません。`.OPTIONS` は解析の行ではありません。
`.control` では、`op`、`dc`、`tran`、`ac`、`tf`、`sens`、`pz`、`noise`、`disto` を繰り返し指定できます。`sp` は最後のものだけが効きます。
各解析には、指定した時点までの `alter` が反映されます。次の例では、2 V の電源を最初は 1 kΩ と 1 kΩ、
次は 3 kΩ と 1 kΩ で分圧するので、`V(out)` は 1 V、0.5 V の順になります。

```spice
Divider with two operating points
V1 in 0 2
R1 in out 1k
R2 out 0 1k
.control
op
alter R1=3k
op
.endc
.end
```

結果はコマンドの順に出ます。`run` は、`.tran` のようなネットリストの解析の行を、その場所で実行します。`run` がなければ、
解析の行はブロックの後に実行します。`print` で解析の表に信号を追加できます。
[リファレンスマニュアル](REFERENCE_MANUAL.ja.md#プログラムが解析を選ぶ仕組み)に実行順を示します。

### 結果を使って計算する

`.control` ブロックのコマンドは、それより前の解析の結果を読めます。次の例は、負荷を三通りに変えて、それぞれが
最後に受け取る電力と、電圧が 1 V を超える時刻を求めます。

```spice
Which load takes the most power
V1 in 0 PULSE(0 5 0 1n 1n 1 2)
R1 in out 1k
C1 out 0 100n
RL out 0 1k
.control
foreach r 500 1k 2k
  alter RL = $r
  tran 1u 1m
  let p = v(out)^2/$r
  let last = p[length(p)-1]
  meas tran t1 when v(out)=1
  echo RL = $r: $&last W and 1 V after $&t1 s
end
.endc
.end
```

測定の結果のほかに、次の行を表示します。

```text
RL = 500: 0.00555556 W and 1 V after 3.05592e-05 s
RL = 1k: 0.00625 W and 1 V after 2.55528e-05 s
RL = 2k: 0.00555555 W and 1 V after 2.37866e-05 s
```

電力がいちばん大きいのは `R1` と同じ値の負荷で、(5 V)²/(4 × 1 kΩ) = 6.25 mW です。その電圧が 1 V を超えるのは
50 µs × ln(1/0.6) = 25.54 µs です。ngspice-47 も同じネットリストを読めます。

| したいこと | 書き方 |
| --- | --- |
| 1 つの値や波形全体に名前を付ける | `let x = v(out)[3]`、`let p = v(out)*i(V1)` |
| 平均、最大値、積分を求める | `mean(p)`、`vecmax(p)`、`integ(p)` |
| 波形の一部を、点の番号か時刻で取り出す | `v(out)[0,9]`、`mean(v(out)[[5u,10u]])` |
| ループの各回の値を 1 つずつ集める | 最初の解析より前に `let r = unitvec(3)`、ループの中で `let r[k] = last`、最後に `print r` |
| 何回かの解析の波形を集める | `setplot new`、`set p = $curplot`、ループの中で `let {$p}.r{$k} = v(out)` |
| 語やリストを覚えておく | `set v = ( 500 1k 2k )`、`foreach r $v`、`$v[2]` |
| 自分の関数を作る | `define last(x) x[length(x)-1]` |
| 部品の値を乱数で決める | `alter R1 = 1k*(1+0.05*sgauss(0))` |
| AC で利得を dB で求める | `print db(v(out)/v(in))` |
| 過渡解析の高調波やスペクトルを求める | `fourier 1k v(out)`。または `linearize`、`fft v(out)`、`print db(v(out))`。電力密度は `psd 1 v(out)` |
| 雑音、利得、極、S パラメータを数として使う | `noise`、`tf`、`pz`、`sp` の後に、`inoise_total`、`transfer_function`、`pole(1)`、`db(S_2_1)` |
| 2 ポートの帯域を求める | `let g = db(S_2_1)`、`meas sp fc when g=-3` |
| 前の結果や測定値と比べる | `load ref.raw`、解析の後に `v(out) - tran1.v(out)` |
| ある信号を、別の信号に対して並べる | `setscale v(in)`、`print v(out)` |
| 条件で分け、繰り返す | `if x > 1`、`while`、`repeat 5`、`foreach r 1k 2k` |
| 素子、モデルのカード、ネットリストのパラメーターを変える | `alter R1 = 2k`、`altermod nm vto=0.6`。パラメーターは `alterparam rv=2k` の後に `reset` |
| 温度など、オプションを変える | `option temp=125 reltol=1e-4` |
| 直前より前の解析を読む | `tran1.v(out)`、または `setplot tran1` |
| 1 行を表示する、表か raw ファイルを書く | `echo x is $&x`、`wrdata out.txt v(out) p`、`write out.raw v(out) p` |
| テキストのファイルに行を書く | `echo $&x >> log.txt`、`print line p > p.txt` |

決まりはリファレンスマニュアルにあります：[1 つの値](REFERENCE_MANUAL.ja.md#control-ブロックで結果の値を使う)、
[波形](REFERENCE_MANUAL.ja.md#control-ブロックで波形を計算する)、
[範囲と数の並び](REFERENCE_MANUAL.ja.md#control-ブロックで波形の一部を使う)、
[スペクトル](REFERENCE_MANUAL.ja.md#control-ブロックでスペクトルを求める)、[複素数](REFERENCE_MANUAL.ja.md#コマンドで複素数を使う)、
[パラメーターの変更](REFERENCE_MANUAL.ja.md#control-ブロックでパラメーターを変える)、
[オプションの変更](REFERENCE_MANUAL.ja.md#control-ブロックでオプションを変える)、
[変数と関数](REFERENCE_MANUAL.ja.md#control-ブロックで変数と関数を使う)、[プロットとファイル](REFERENCE_MANUAL.ja.md#control-ブロックでプロットとファイルを扱う)、
[表のファイル](REFERENCE_MANUAL.ja.md#表のファイルwrdata)、[raw ファイル](REFERENCE_MANUAL.ja.md#control-ブロックの-raw-ファイルwrite)、[`load`](REFERENCE_MANUAL.ja.md#raw-ファイルを基準にして比べるload)、
[雑音、利得、S パラメータ](REFERENCE_MANUAL.ja.md#control-ブロックで雑音や-s-パラメータの結果を使う)。

### すべての解析を繰り返す

値が 1 つの `.TEMP` は、その値の `.OPTIONS TEMP` と同じです。複数の値では、すべての解析をそれぞれの
値で実行します。それぞれの実行は `=== Temperature <t> °C ===` の行の後に続き、その実行の WAV、
AC の CSV、Touchstone のファイルは名前に温度が入ります（[結果を保存する](#結果を保存する)を参照）。
`R1 a b '1k*(1+3.9m*(TEMPER-25))'` のように、値を温度の式で書くこともできます
（[値の中の温度](REFERENCE_MANUAL.ja.md#値の中の温度)）。

`.STEP PARAM <名前> ...` は、パラメーターの値ごとに 1 回ずつ、すべての解析を実行します。ネットリストは
その値でもう一度読みます。それぞれの実行は `=== Step <名前> = <値> ===` の行の後に続き、その実行の
WAV、AC の CSV、Touchstone のファイルは名前に `_<名前>_<値>` が入ります。実行するのは最初の `.STEP` の行だけで、
ほかの行は警告で名指しします。

`.TF <出力> <電源>` は、電源から `v(<ノード>)`、`v(<ノード>,<ノード>)`、`i(<素子>)` への小信号の直流の利得と、入力と出力の
抵抗を、`=== Transfer Function ===` の下に表示します。
`.SENS <出力> [<出力> ...]` は、出力（`v(<ノード>)`、`v(<ノード>,<ノード>)`、`i(<素子>)`）ごとに、
`=== Sensitivity of <出力> ===` の下に、動作点での出力の値と、パラメーターごとの 1 行を表示します。行は、素子、
パラメーター（`DC` は電源の値）、その値、感度（パラメーターの 1 単位あたりの出力の変化）、正規化した感度
（パラメーターの相対的な変化あたりの、出力の相対的な変化）です。正規化した感度の大きい行が先です。
行のないパラメーター（値が 0 のもの、デバイスが刻みを受け付けないもの）は、`Not computed` で始まる行で名指しします。
AC 感度は電源の AC 励振を使います。例えば `.sens v(out) ac lin 3 100 300` と書くと、
100、200、300 Hz での微分が表示されます。`dRe/dP` と `dIm/dP` は、指定したパラメーターの
単位変化当たりの出力フェーザの変化を実部と虚部で表した値です。電源の行では、
`DC` はバイアス、`ACMAG` は AC 振幅、`ACPHASE` は位相（度）を変えたときの微分です。
`.control` ブロックでは、同じ引数を `sens` コマンドに渡します。

電圧伝達関数は `.PZ in 0 out 0 VOL PZ` で DC 利得と極・零点を表示します。
`CUR` は入力の正端子に単位電流を注入します。`POL` は極だけ、`ZER` は零点だけを求めます。
1 kΩ の直列抵抗の先に 1 µF を接地した回路では、コンデンサ両端の DC 利得は 1、極は −1000 s⁻¹ です。
入力端子の間に電圧源を置いてバイアスを与えることもできます。そのときは、その電源が入力になります。
トランジスタやダイオードなどの非線形素子は、動作点でのコンダクタンスと容量で計算するため、増幅器の極もそのまま求まります。

`.SP` は、ポートの間の S パラメータを求めて、高周波のツールが読む Touchstone のファイルに書きます。

```spice
* Low-pass filter, 1 GHz, 50 ohm
.port 1 in 0 Z=50
.port 2 out 0 Z=50
C1 in 0 3.1831p
L1 in out 15.9155n
C2 out 0 3.1831p
.sp lin 40 100meg 4g
.end
```

`circuit.cir` なら、同じ場所に `circuit.s2p` ができ、40 点の周波数の S11、S21、S12、S22 が入ります。1 GHz の |S21| は
0.7071（−3 dB）です。ポートの抵抗はどの解析でも直列に入るので、バイアスのかかったノードにはキャパシタを通して
つなぎます（[ポート](REFERENCE_MANUAL.ja.md#ポート)）。ngspice の `V1 in 0 portnum 1 z0 50` も読みます。

`.MC` は、部品のばらつきで結果がどれだけ散らばるかを調べます。値を乱数で引き直しながら解析を繰り返し、
`.MEASURE` のそれぞれの統計を表示します。

```spice
* RC low-pass whose parts vary
V1 in 0 AC 1
R1 in out {gauss(1k, 0.02, 1)}
C1 out 0 {gauss(100n, 0.05, 1)}
.ac dec 200 1k 3k
.measure ac fc when vdb(out)=-3.0103
.mc 2000 ac seed=1
.end
```

この例では、1 kΩ の標準偏差が 2 %、100 nF の標準偏差が 5 % です。カットオフ周波数は、公称値なら 1591.55 Hz で、2000 回の
標準偏差は 86.1 Hz（5.4 %）です。各回の値は `circuit_mc.csv` に入ります。[乱数の関数](REFERENCE_MANUAL.ja.md#乱数の関数)は
ngspice と同じものです。

![2000 回のカットオフ周波数のヒストグラム。1591.55 Hz を中心とする、線形の見積もりの正規分布の曲線に沿う。](figures/monte-carlo.ja.svg)

結果の散らばりではなく限界を知りたいときは `.WCASE` を、部品の値を探したいときは `.OPTIMIZE` を使います。どちらにも、
`.PARAM` の名前か、`R1.resistance` のような素子のパラメータを書きます。

```spice
* Limits of a 5 V to 3.3 V divider, and the resistor that sets it
.param r1=5.1k r2=10k
V1 in 0 5
R1 in out {r1}
R2 out 0 {r2}
.wcase dc v(out) max VAR=r1:5%,r2:5%
.optimize bobyqa OBJECTIVE=v(out) TARGET=3.3 PARAM=r1:5.1k:4k:6k
.end
```

```text
=== Worst-Case Analysis ===
Cases: 9, failed: 0, worst: the maximum
Case	v(out)	r1	r2
Nominal	3.31126	5100	10000
Worst	3.42131	4845	10500
Best	3.19758	5355	9500

=== Optimization ===
Set to 3.3: v(out), evaluations: 9, converged
Quantity	Value	Lower bound	Upper bound
v(out)	3.3
r1	5151.52	4000	6000
```

`v(out)` のところには、カットオフ周波数や遅延などの `.MEASURE` の名前も書けます
（[名前とアルゴリズム](REFERENCE_MANUAL.ja.md#ワーストケースと最適化)）。

`.DISTO` は、小さい信号のひずみを、過渡解析を使わずに周波数ごとに求めます。入力の電源に `DISTOF1`（2 つ目の音は
`DISTOF2`）を書き、`.PRINT DISTO` に出力を書きます。

```spice
V1 in 0 DC 0.7 DISTOF1 1m
.DISTO DEC 10 1k 100meg
.PRINT DISTO v(out)
```

2 次と 3 次の高調波と、信号に対する比（%）を表示し、すべてのノードの値を `<base>_disto.csv` に書きます。2 つの音の
書き方と制限は、[リファレンスマニュアル](REFERENCE_MANUAL.ja.md#小信号のひずみ)にあります。

`.MEASURE TRAN <名前> <測定>`（または `.MEAS`）は、過渡解析の波形を測り、
`=== Measurements for Transient Analysis ===` の下に `<名前> = <値>` を表示します。`.MEASURE DC` と
`.MEASURE AC` は、掃引する電源の値と周波数について同じことをします。入れ子のスイープの `.MEASURE DC` は、
外側の電源の値ごとに `<電源> = <値>:` の下に表示します。

```spice
.MEASURE TRAN tdelay TRIG v(in) VAL=0.5 RISE=1 TARG v(out) VAL=0.5 RISE=1
.MEASURE TRAN vmax   MAX v(out) FROM=1m TO=3m
.MEASURE TRAN vat    FIND v(out) AT=1m
.MEASURE TRAN t90    WHEN v(out)=0.9
.MEASURE TRAN tcross WHEN v(out)=par('v(in)-0.25')
.MEASURE DC   vth    WHEN v(out)=2.5
.MEASURE AC   f3db   WHEN vdb(out)=-3
.MEASURE TRAN slew   PARAM='vmax/tdelay'
```

図は、1〜5 ms のパルスで駆動した RC 回路の波形のどこを五つの測定が読むかと、プログラムが表示した値です。

![入力のパルスとキャパシタの電圧に五つの印：0.5 V の交差の間の遅延 0.6932 ms、0.9 V になる時刻 3.3026 ms、6 ms の値 0.3611 V、最大値 0.9817 V、0〜10 ms の平均 0.3993 V。](figures/measure-anatomy.ja.svg)

測定は `TRIG`/`TARG`、`FIND ... AT`、`FIND ... WHEN`、`WHEN`、`MAX`、`MIN`、`MAX_AT`、`MIN_AT`、`PP`、`AVG`、`RMS`、`INTEG` と、
ほかの測定（別の解析のものでもよい）とパラメーターの式である `PARAM` です。
引数は[リファレンスマニュアル](REFERENCE_MANUAL.ja.md#ディレクティブ)にあります。値は実行の点から求めるので、
細かさは `tstep`、スイープの刻み、1 桁あたりの点数で決まります。値には、パラメーターやパラメーターの式（`VAL={half}`、`AT='tmid'`）も書けます。`WHEN v(a)=v(b)` は、2 つの信号が交わる点です。
`WHEN v(out)=par('v(in)-0.25')` は、入力が出力を 0.25 V 上回る点を求めます。
このような[信号の式](REFERENCE_MANUAL.ja.md#信号の式)は、測定が信号を取るどの場所にも書けます。たとえば、トランジスタの平均電力は
`AVG par('v(d,s)*id(M1)')` です。DC・過渡解析では、保存した各点で式を評価します。AC 解析では、動作点で式を線形化します。
`.control` ブロックの `meas` のコマンドも同じように読みます。評価できない測定は `<名前> failed: <理由>` と表示し、
終了コードは 0 のままです。ほかの解析やほかの形式の `.MEASURE` の行と、ネットリストが実行しない解析の
`.MEASURE` の行は、警告で名指しします。
`.NOISE V(<出力>[,<基準>]) <電源> <DEC|OCT|LIN> <点数> <開始周波数> <終了周波数>` は、`=== Noise Analysis ===` の下に、
周波数ごとの出力の雑音と入力換算の雑音を V/√Hz（電流源なら A/√Hz）で、続いて掃引全体の雑音 `onoise_total` と
`inoise_total` を、ngspice と同じ名前で表示します。

### 動作点

結果を表示します。ノードごとに `V(<ノード>)` の行、電圧源（と `E`、`H`、電圧の形の `B` 電源）ごとに
`I(<電源>)` の行です。

### DC スイープ

プログラムは要約（電源、範囲、解けた点の数）を表示します。`.PRINT DC v(<ノード>) i(<素子>) ...` が
あると、掃引する電源の列（入れ子のスイープでは 2 列）と信号ごとの列からなる表も、点ごとに 1 行で表示します。
`--raw-out` を付けると、すべての値を raw ファイルに書きます。

```sh
build/kirimaspice examples/diode_iv.sp --raw-out diode_iv.raw
```

### 過渡解析

`.PRINT TRAN` がなければ表は表示しません。`.PRINT TRAN v(<ノード>) i(<素子>) ...` があると、
`Time (s)` の列と信号ごとの列からなる表を、時点ごとに 1 行で表示します。raw は各信号の波形を記録します。
WAV はノード電圧を音声のサンプルレートで取り直して保存します。プログラムは `tstep`（`tmax` が短ければ `tmax`）で刻み
（`.OPTIONS ADAPTIVE_STEP=1` では打ち切り誤差から選んだ刻みで、`tmax` まで）、電源の角（`PULSE`、`PWL`、
`SIN`、`EXP` の折れ点）にも点を置きます。SPICE と同じく、
シミュレーションは 0 から行い、`tstart` 以降の結果を残します。`tstart` ちょうどにも点を置きます。
`UIC` を付けると、動作点からではなく、`.IC` の値（`.IC V(out)=1` のように書きます）と、キャパシタ（電圧）と
インダクタ（電流）の `IC=` から始めます。
`UIC` がないと、過渡解析を始める動作点で `.IC` のノードをその値に固定し、過渡解析ではそれを外します。
ngspice と同じです。

上の RC の例では、1 ms の `V(out)` は 0.632105 V です。立ち上がり時間を 0 とした理想ステップの解析解は 1 − e⁻¹ ≈ 0.632121 V です。

![キャパシタの電圧が 0 V から 1 V へ近づく。プログラムの点は 1 − exp(−t/RC) の曲線に乗り、1 ms で 0.632105 V を通る。](figures/rc-step-response.ja.svg)

[`tstep` はどのくらい小さくすればよいですか？](FAQ.ja.md#tstep-はどのくらい小さくすればよいですか)に、刻みによる
1 ms での誤差の減り方があります。

### AC

AC の結果は常に CSV ファイルに書きます（[結果を保存する](#結果を保存する)を参照）。表示するのは
`.PRINT AC` の信号だけです。`v(<ノード>)` と `i(<電源>)` は実部と虚部の 2 列になり、`vdb`、`vm`、`vp`（ラジアン）、
`vr`、`vi`（`i` でも同じ）はその部分の 1 列になります。
AC 解析の入力になるのは、`AC [<振幅> [<位相>]]` を書いた電源だけです。振幅を省いた `AC` は振幅 1 です。
DC 値だけを指定した電源も動作点を決めます。ソルバーはその動作点で非線形素子を線形化します。
この電源自身の小信号振幅は 0 です。

1 kΩ と 1 µF の RC 低域通過フィルタを `AC 1` で駆動すると、1 kHz で −16.072 dB、−80.96° になります。
[例題のボード線図](../examples/README.ja.md#rc-低域通過フィルタ)で、この点と遮断周波数の位置を確認できます。

## 結果を保存する

長い波形の保管や部分読み出しには[任意の HDF5 出力](notes/hdf5-output.ja.md)を使えます。
実行中の表示や周期定常解析にはバイナリ raw を使います。

ネットリストを編集せずに抵抗値を 2 kΩ に変え、抵抗の電流を追加で記録する例です。

```sh
build/kirimaspice --set R1=2k --probe 'i(R1)' --raw-binary-out step.raw --result step.json examples/rc_step.sp
```

`step.raw` には波形、`step.json` には[実行のまとめ](RUN_RESULT.ja.md)が入ります。`--set` と `--probe` は繰り返し指定できます。
回路の構造だけを調べるときは `build/kirimaspice inspect --format=json examples/rc_step.sp` を使います。

| オプション | ファイル |
| --- | --- |
| `--hdf5-out <ファイル>` | 動作点、DC 掃引、過渡解析、雑音解析の結果を新規の HDF5 ファイルに保存。`-DKIRIMASPICE_WITH_HDF5=ON` が必要 |
| `--raw-out <ファイル>` | SPICE3 raw、ASCII |
| `--raw-binary-out <ファイル>` | SPICE3 raw、バイナリ |
| `-o <パス>` | CSV と Touchstone の基底名を指定。末尾の拡張子を除く。このパス自体には波形を書かない |
| `--wav-out <ファイル>` | WAV 音声 |
| `--result <ファイル>` | 実行ごとに 1 つの JSON ファイル |
| AC 解析、ひずみ解析、モンテカルロ解析 | それぞれの結果の CSV（自動） |
| S パラメータ解析（`.SP`） | ポート数に応じた Touchstone ファイル（自動） |
| `.control` ブロックのコマンド `wrdata <ファイル> <信号>` | 名指した信号と式のテキストの表（[書式](REFERENCE_MANUAL.ja.md#表のファイルwrdata)） |
| `.control` ブロックのコマンド `write <ファイル> <信号>` | 名指した信号と式、またはすべての信号の SPICE3 raw、バイナリか ASCII（[書式](REFERENCE_MANUAL.ja.md#control-ブロックの-raw-ファイルwrite)） |

入力と各出力には別々のパスを使います。たとえば AC 解析に `-o lowpass` を指定すると `lowpass_ac.csv` が作られるので、
raw ファイルには `lowpass.raw` など別の名前を付けます。バッチ実行ではパスが重なると終了コード 2 で止まります。
`.INCLUDE` と `.LIB` で読み込んだファイル、ハードリンク、`.STEP` や `.TEMP` で生成した名前も検査します。

どの実行でもすべてのファイルを書くわけではありません。

| 実行 | raw ファイル | WAV | CSV |
| --- | --- | --- | --- |
| 動作点 | 書く | — | — |
| DC スイープ | 書く | — | — |
| 過渡解析 | 書く | 書く | — |
| 周期定常解析 | 1 周期分 | — | — |
| AC | 複素数の電圧と電流 | — | 書く |
| ひずみ | — | — | 書く |
| モンテカルロ解析（`.MC`） | — | — | 書く |
| 雑音 | 密度と積分値の 2 プロット | — | — |
| 伝達関数、感度 | — | — | — |

解析の行がないネットリストは、`.OP` があるものとして動作点を実行します。`.TF` と `.SENS` の結果は
表示するだけです。

`.TEMP` に複数の値を並べると、raw ファイルには各温度のプロットが順に入ります。WAV、AC の CSV などは
拡張子の前に温度が付きます（`out_27C.wav`、`out_100C.wav`、`out_ac_27C.csv`）。
`.STEP PARAM` ではパラメーター名と値が付きます。例えば `out_rv_1000.wav`、`out_ac_rv_1000.csv`。

`.SAVE v(<ノード>) i(<素子>) ...` があると、raw ファイルにはその信号だけを残します。`.SAVE all` は
すべてを残します。雑音の両プロットは `.SAVE` の影響を受けません。WAV ファイルと AC の CSV には、どちらの場合もすべてのノードが入ります。

ファイルに入る電流は、電圧源の電流と、ほかの素子のうちネットリストが名指すものの電流です。`i(R1)`、`id(M1)`、`ib(X1.Q2)` のような
電流は、`.PRINT`、`.SAVE`、`.MEASURE` をはじめ、出力を書くどの行にも書けます。`.PROBE ALLI` は、すべての素子の電流を加えます
（[出力の信号](REFERENCE_MANUAL.ja.md#出力の信号)）。

- 1 つのネットリストで複数の解析を実行すると、raw ファイルには解析ごとのプロットが順に入ります。
- AC の CSV の名前は、`-o` のパス（`-o` がなければネットリストのパス）から最後の要素の拡張子を除き、
  `_ac.csv` を付けたものです。`circuit.cir` なら、同じ場所に `circuit_ac.csv` ができます。
  `.SP` の Touchstone のファイルの名前も同じ決め方で、2 ポートなら `.s2p` が付きます。`.MC` の CSV には
  `_mc.csv`、`.DISTO` の CSV には `_disto.csv` が付きます。
- WAV ファイルはノードごとに 1 チャンネルです。ノード電圧 ±1 V が最大振幅で、その範囲を超える
  電圧は切り詰めます。`--wav-sample-rate`（既定 44100）と `--wav-bits`（8、16、24、32。既定 16）で
  形式を決めます。

これらのファイルの中身の並びは[リファレンスマニュアル](REFERENCE_MANUAL.ja.md#出力形式)にあります。

### 実行中に波形を読む

Linux と macOS では、制御側のプログラムが [`--control=stdio`](RUN_CONTROL.ja.md) で JSON の要求を送り、
`--raw-binary-out` で確定済みの波形を読めます。最初の過渡解析は、先に `run` か `step` を送らなければ
時刻 0 で一時停止します。標準入力を閉じると、そこまでの点を残して終了します。

v0.0.5 から通常の一時停止と設定変更に対応しています。v0.0.6 では、制御側が [`retryStep/1`](RUN_CONTROL.ja.md#収束しなかった過渡ステップを試し直す) を
有効にすると、収束しなかった過渡ステップを設定変更後に試し直せます。

## Python のツールを使う

`tools/` にある 3 つの Python 3 スクリプトが、プログラムを代わりに動かします。必要なのは標準ライブラリだけで、
pandas、matplotlib、numpy が入っていると機能が増えます。どれもプログラムを `build/kirimaspice` に探し、
ほかの場所なら `--binary <パス>` で指定します。CTest がそれぞれのテストを実行します（`python_tools_*`）。

| スクリプト | 用途 | 読むもの | あれば使うもの |
| --- | --- | --- | --- |
| `kirimaspice_pyapi.py` | Python からネットリストを実行する | ASCII の raw ファイルの指定したプロット | pandas（`to_dataframe`、`--csv`） |
| `kirimaspice_repl.py` | 対話的なシェル | `run` ごとの raw ファイル | matplotlib（`plot`）、numpy（`expr`） |
| `ngspice_shim.py` | `ngspice -b` を呼ぶツール | —（raw ファイルを書く） | — |

### Python からネットリストを実行する

`tools/kirimaspice_pyapi.py` は、ネットリストを `--raw-out` 付きで実行し、一時ディレクトリに書いた ASCII の
raw ファイルを読みます。

```python
from pathlib import Path
from tools.kirimaspice_pyapi import KirimaspiceSession

session = KirimaspiceSession()   # build/kirimaspice。または KirimaspiceSession(Path(...))
result = session.run_file(Path("examples/rc_step.sp"))
time, vout = result.series("time"), result.series("v(out)")
print(vout[time.index(1e-3)])    # 0.6321053249481
```

- ソースの最上位で実行するか、ソースのディレクトリを `PYTHONPATH` に入れてください。
- 信号の名前は小文字です。`time`、`v(out)`、`i(v1)` のようになります。
- `run_file(path)` は、ネットリストのファイルをその場所で実行します。そのため、`.INCLUDE` と `.LIB` の
  相対パスがそのまま通ります。AC 解析の CSV は、プログラムを単独で動かしたときと同じく、ネットリストの
  隣に残ります。
- `run_netlist(text)` は、文字列で渡したネットリストを一時ディレクトリから実行します。そこでは、相対パスの
  `.INCLUDE` と `.LIB` は何も見つけません。`run_netlist(text, base_dir=directory)` とすると、実行の間だけ
  そのディレクトリのファイルに文字列を書くので、相対パスはそこが基準になります。そのファイルと、AC 解析が
  隣に書く CSV は、実行のあとで消します。
- プログラムが失敗すると、どちらも例外を投げます。プログラム自身の出力は取り込みません。単独で
  動かしたときと同じく、結果は標準出力に、ログの行は標準エラーに出ます。
- 既定では先頭のプロットを読みます。`.op` の後に `.ac` を実行したときは、
  `session.run_file(path, plot=1)` で AC を選べます。`run_netlist` の `plot=1` やコマンドラインの
  `--plot 1` でも同様です。番号は 0 から数えます。
- AC の `result.series("v(out)")` は複素数の電圧、`result.series("frequency")` は虚部が 0 の周波数です。
  保存済みの ASCII ファイルの全プロットは、同じモジュールの `iter_ascii_raw(Path("waves.raw"))`
  で順に読めます。それぞれの結果に `plotname` と `is_complex` があります。REPL は最初の実数プロットを読みます。
- `result.to_dataframe()` には pandas が要ります。

コマンドラインから `python3 tools/kirimaspice_pyapi.py <ネットリスト>` と実行すると、信号の名前と、
最初の信号の最初のいくつかの値を表示します。`--csv <ファイル>`（pandas が要ります）を付けると、全部を
CSV に書きます。ネットリストは、その場所で実行します（`run_file`）。

### 対話的に使う

`python3 tools/kirimaspice_repl.py [<ネットリスト>]` で小さなシェルが始まります。

| コマンド | すること |
| --- | --- |
| `load <ファイル>` | ネットリストを選ぶ |
| `run [<オプション>]` | オプションを足してプログラムを実行する |
| `list` | 最後の実行の信号を一覧にする |
| `plot [--x <名前>] <信号>...` | matplotlib で描く。なければ最初の 10 点を表示する |
| `expr <名前> = <式>` | numpy で、ほかの波形から波形を定義する |
| `let <名前> <値>`、`vars` | 変数を設定し、一覧にする。あとの `run` のオプションの中の `{名前}` が値に置き換わる |
| `shell <コマンド>`、`open` | シェルのコマンドを実行する。`$EDITOR` でネットリストを編集する |
| `recent` | 現在のネットリストと raw ファイルのパスを表示する |
| `help` または `?` | コマンドを一覧にする |
| `quit` または `exit` | 終了する |

シェルは結果を、今のディレクトリの下の `bench_out/repl/session.raw` に書き、コマンドの履歴を
`~/.kirimaspice_history` に残します。

### ngspice の代わりに呼ばれる

`tools/ngspice_shim.py` は、ngspice のコマンドラインのオプション `-b`、`-r <raw>`、`-o <ログ>` を受け付け、
それぞれのネットリストを `--raw-out` 付きで実行します。

```sh
python3 tools/ngspice_shim.py -b -r out.raw circuit.cir
```

- `-r` がないと、raw ファイルはネットリストの名前に `.raw` を付けたものになります。`-r` とネットリストが
  複数あると、それぞれ `<raw の名前>_<ネットリストの名前>.raw` になります。
- `-o` はプログラムの出力をログファイルにまとめます。ほかのオプションは、メッセージを出して無視します。
- `KIRIMASPICE_BIN` は、`--binary` と同じくプログラムを指定します。
- ネットリストを読むのは kirimaspice なので、その制限があります。たとえば、`.control` の中の
  `plot` は実行されません。
- スクリプトのヘルプには KiCad と Qucs-S のためとありますが、それらと使えるかは未確認です。

## ネットリストの部品を使い回す

### パラメーター

```spice
.PARAM RLOAD=2k VIN=4
.FUNC HALF(x) {x/2}
.PARAM VH={HALF(VIN)}
V1 in 0 DC {VH}
R1 in out 1k
R2 out 0 {RLOAD}
```

- 波かっこで囲んだ値は式です。パラメーター、`pi`、`e`、よく使う数学の関数を使えます。`.PARAM` の値は、
  波かっこがなくても式です（`.param r = 2*1000`）。素子の行でも、`R2 out 0 RLOAD` のように、パラメーターの名前だけなら
  波かっこは要りません。
- 解析の行や `.OPTIONS` にも、このような値を書けます。`.tran {tau/100} {5*tau}` と書けば、素子の値を変えても
  時間の範囲が時定数に合います。
- グローバルの `.PARAM` の行はほかの行より先に読むので、素子は後の行で定義したパラメーターも使えます。
  同じパラメーターを 2 回定義すると、最後の値を使います。
- `.FUNC` で定義した関数は、上の `.PARAM VH={HALF(VIN)}` や `R1 in out {HALF(2k)}` のように波かっこで
  囲んだどの値の中でも、`B` 電源の式の中でも呼べます。`.FUNC` の行の位置は問いません。

### サブサーキット

```spice
.SUBCKT DIV a b RTOP=1k
R1 a b {RTOP}
R2 b 0 1k
.ENDS DIV
X1 in xout DIV RTOP=3k
X2 in yout DIV
```

`X` の行に書いた最初のノードが端子 `a`、次のノードが端子 `b` につながります。
`V(in) = 2 V` でどちらの出力にも負荷をつながないとき、それぞれの出力電圧は抵抗の比で決まります。
`R2` はどちらも端子 `b` とグラウンドの間の 1 kΩ です。

| インスタンス | 端子 `a` | 端子 `b` | `a` と `b` の間の `R1` | 端子 `b` の出力電圧 |
| --- | --- | --- | --- | --- |
| `X1` | `in` | `xout` | 3 kΩ（`RTOP=3k` で指定） | 2 V × 1/(3 + 1) = 0.5 V |
| `X2` | `in` | `yout` | 1 kΩ（既定値） | 2 V × 1/(1 + 1) = 1 V |

[`X1` を使った回路例](../examples/params_subckt.sp)をそのまま実行できます。

- パラメーターの既定値は、ピンの後ろに `名前=値` で書きます。インスタンスでも同じ形で上書きします。
  その前の `PARAMS:` というキーワードは、ngspice と同じく、あってもなくてもかまいません。
- サブサーキットの本体からは、グローバルの `.PARAM` の値が見えます。`.SUBCKT` の行の既定値と `X` の行の
  値が、それより優先します。`.SUBCKT` の中に書いた `.PARAM` は、そのサブサーキットの中だけで効き、
  インスタンスごとに評価します。同じ名前の既定値は `.PARAM` の値に置き換わり、`X` の行の値はそのどちらにも優先します。
- `X` の行に書いた名前を、サブサーキットが宣言も参照もしていなければ、警告で名指しします。
- 既定値は、`.SUBCKT DIV in out RTOP=1k RBOT={2*RTOP}` のように、ほかのパラメーターの式で書けます。
  本体の中の `.MODEL` のカードの値も同じです（`IS={AREA*1e-14}`）。どちらもインスタンスごとに、
  そのインスタンスの値で評価します。
- サブサーキットの中の素子は、波形やモデルも含めて、トップレベルと同じに読みます。
- `.GLOBAL <ノード> ...` は、ノードをすべてのサブサーキットの中から見えるようにします。

### インクルードファイルとライブラリ

- `.INCLUDE <ファイル>` は、別のファイルをその場所に読み込みます。相対パスは、その `.INCLUDE` を
  書いたファイルのディレクトリから数えます。
- `.LIB <ファイル> <セクション>` は、`<ファイル>` のうち `.LIB <セクション>` から `.ENDL` までを
  読み込みます。その中に `.INCLUDE` や `.LIB` の行があっても構いません。
- `.IF` と `.ELSEIF` の条件では、後の行で定義したグローバルの `.PARAM` も使えます。
  分岐の中に書いたグローバル定義も、どの分岐を選ぶかを決める前に読みます。
  評価する条件に未定義の名前があると、構文エラーで停止します。
- `.SUBCKT` の中の `.IF` は、インスタンスごとに、そのパラメータで決めます。
- 公開されているプロセスのモデルライブラリ（PDK）の読み方は、
  [移行ガイド](PORTING.ja.md#公開-pdk-のモデルライブラリ)を参照してください。

## 動作点を収束させる

Newton 法だけで動作点が求まらないときは、プログラムが自分で Gmin ステッピング、ソースステッピング、
10 mS から 1 桁ずつ下げる Gmin ステッピング、疑似過渡をこの順に試し、そのことを警告で知らせます。
`.OPTIONS OP_FALLBACK=0` で、これを止められます。`.DC` のスイープでは、2 点目からは直前の点の解から始めます。次の `.OPTIONS` では、
代わりに使う方法を選べます。
どれも `<名前>=<値>` の形で、値は数です。倍率を付けても構いません。

![まずニュートン法で解く。失敗すると Gmin ステッピング、ソースステッピング、1 桁ずつの Gmin ステッピング、疑似過渡を順に試し、最初に収束したものを動作点とする。すべて失敗すると終了コード 1 で終わる。](figures/op-fallback.ja.svg)

| オプション | 効果 |
| --- | --- |
| `GMIN_STEPPING=1` | グラウンドへの大きなコンダクタンスから始めて小さくする |
| `SOURCE_STEPPING=1` | 電源を値の一部から上げていく |
| `DYN_GMIN=1` | 反復の途中でグラウンドへのコンダクタンスを調整する |
| `CONTINUATION=1` | ホモトピー連続法 |
| `PSEUDO_TRANSIENT=1` | すぐに疑似過渡を試す。グラウンドへの小さなキャパシタを置き、回路が落ち着くまで時間を進める |
| `ITL1=<n>` | 反復の上限（既定 100） |

`.NODESET V(<ノード>)=<値>` は初期値を与えます。許容誤差、積分法、そのほかのオプションは[リファレンスマニュアル](REFERENCE_MANUAL.ja.md#オプション)に
あります。

## 終了コードとメッセージ

| 終了コード | 意味 |
| --- | --- |
| 0 | 解析の完了、制御による正常な中止、`inspect` の成功、`--help`、`--version` |
| 1 | 解析の失敗。解析指定がないときの動作点や、過渡解析後の `.FOUR` の失敗も含む |
| 2 | コマンドラインかネットリストの誤り：ネットリストがない、2 つ目のネットリスト、知らないオプションや値のないオプション、オプションの値が受け付けられなかった（数でない `--wav-sample-rate` など）、ファイルを読めない、ネットリストを解釈できない、`A` のブリッジ素子があるネットリスト（ホストが要ります）、出力ファイルを書けない |
| 3 | プログラムの内部の誤り |
| そのほか | シグナルでプログラムが止まった |

解釈のエラーは、エディタで見える行番号を示します：`Parse error at line 3: ...`。サブサーキットの本体の中でも同じです。
`.INCLUDE` や `.LIB` で読み込んだファイルの行には、ファイルの名前が付きます：
`Parse error at line 2 of models/diodes.lib: ...`。警告の行番号も同じ書き方です。

警告は `kirimaspice: warning:` で始まります。読んでください。いくつかの間違い（知らない `.OPTIONS` の名前、
接尾辞を付けられない場所の接尾辞、デバイスが使わないモデルカードのパラメーター）は警告だけを出し、
その設定や素子なしで実行を続けます。

## 困ったとき

まずメッセージを表で探してください。1 行では足りないものは、表の後の節で説明します。メッセージの出ない疑問は
[FAQ](FAQ.ja.md#短い答え) にあります。

| メッセージ | 意味 | すること |
| --- | --- | --- |
| `Cannot open file: ...` | ネットリスト、または読み込むファイルのパスが違う | 実行しているディレクトリから確かめる。`.INCLUDE` は、それを書いたファイルの場所から数える |
| `unknown option --...` | プログラムの知らないオプションがある | `build/kirimaspice --help` に一覧がある |
| `Invalid number format: '1.2k3'` | 数の後ろに、倍率と単位のほかのものがある | `1.23k` か [`1k23`](REFERENCE_MANUAL.ja.md#数) と書く |
| `insufficient data`（`.FOUR`） | 保存した過渡波形が 1 周期未満 | `.TRAN` の保存区間を 1 周期以上にする。過渡解析の出力は終了コード 1 でも利用可能 |
| `Unknown element letter 'W'` | その素子はない | [素子の文字の対応](PORTING.ja.md#対応の一覧) |
| `Unknown .MODEL device type: ...` | カードの型が、メッセージに並ぶもののどれでもない | [モデル](REFERENCE_MANUAL.ja.md#モデル) |
| `LEVEL=... is not implemented` | そのレベルの MOSFET モデルはない | 使えるレベルはメッセージに出る |
| `Undefined ... model` | その名前の `.MODEL` がない | [下の節](#undefined-diode-modelundefined-bjt-modelundefined-mosfet-model-が出る) |
| `... is not used`（警告） | カードや素子の行に、モデルが読まないパラメーターがある | 結果に影響するかを判断する |
| `unknown directive ... is ignored`（警告） | そのディレクティブはない | [ディレクティブ](REFERENCE_MANUAL.ja.md#ディレクティブ) |
| `.OPTIONS ... is not supported and is ignored`（警告） | 計算を変える、ほかのシミュレーターのフラグ | [ほかのシミュレーターのフラグ](REFERENCE_MANUAL.ja.md#ほかのシミュレーターのフラグ) |
| `Unknown .OPTION parameter`（警告） | オプションの綴りの誤りか、ないオプション。その設定なしで続ける | [オプション](REFERENCE_MANUAL.ja.md#オプション) |
| `no DC path to ground from ...` | キャパシタを開放すると、グラウンドにつながらないノードがある | [下の節](#no-dc-path-to-ground-from-ノード-1-tohm-to-ground-added-が出る) |
| `singular matrix: check ...` | 回路方程式の解が一意に決まらない | [下の節](#singular-matrix-check-vノード-や-check-i電源-が出る) |
| `Newton iteration limit (ITL4=...) reached` | 過渡解析の 1 つの刻みが収束しなかった | [FAQ](FAQ.ja.md#過渡解析が-newton-iteration-limit-で止まるときはどうすればよいですか) |
| `trying Gmin stepping`（警告） | ニュートン法だけでは収束せず、プログラムが別の方法を試している | 終了コードが 0 なら何もしなくてよい |
| `unsupported device in pole-zero analysis` | `.PZ` がその素子を線形化できない | [素子のモデルに含まれるもの](REFERENCE_MANUAL.ja.md#素子のモデルに含まれるもの) |
| `requires a mixed-signal session` | ネットリストに `A` 素子がある | [デジタル・アナログ混在シミュレーション](MIXED_SIGNAL.ja.md) |

### `Undefined diode model`、`Undefined BJT model`、`Undefined MOSFET model` が出る

ネットリストに、その名前の `.MODEL` がありません。綴りを確かめてください（大文字と小文字は
問いません）。モデルのあるファイルを `.INCLUDE` や `.LIB` で読み込んでいるかも確かめてください。
`J` と `Z` の行の `Undefined JFET model` と `Undefined MESFET model` も同じ意味です。

### `PULSE takes 2 to 7 arguments` が出る

`PULSE(0 1)` のように、最初の値とパルス中の値を指定します。その後に、時間を表す引数を順に 5 個まで書けます。
ほかの波形が受け付ける引数の範囲は[リファレンスマニュアル](REFERENCE_MANUAL.ja.md#電源)にあります。

### `singular matrix: check V(<ノード>)` や `check I(<電源>)` が出る

メッセージの末尾は行列の分解で問題が見つかった未知数です。`V(<ノード>)` なら、そのノードにつながるのが、`G`、`F`、
電流の形の `B` 電源の出力とキャパシタだけになっていないかを確かめます。`I(<電源>)` なら、理想電圧源のループを探します。
`E`、`H`、電圧の形の `B` 電源も対象です。制御電源が抵抗のコンダクタンスを打ち消す場合もあるので、
抵抗を追加する前に [FAQ の例](FAQ.ja.md#singular-example)も確認してください。

線形の素子だけの回路の `.AC` は、このメッセージの後も、警告を出して続けます。線形の回路の小信号は、どの
バイアスでも同じだからです。二つのキャパシタの間にノードのあるフィルタにも、抵抗を足す必要はありません。

### `no DC path to ground from <ノード>: 1 Tohm to ground added` が出る

キャパシタを開放すると、名前の挙がったノードは、どの素子でもグラウンドにつながりません。2 つのキャパシタの間のノード、
キャパシタの先にある MOSFET のゲート、トランスの絶縁された側などです。解析は続き、直流では最初のノードが 0 V になります。

- **まず、名前を確かめてください。** ノード名を書き間違えたときも、同じ警告になります。
- **別の電圧にするには、** 過渡解析なら `.IC V(<ノード>)=<値>` を書くか、電圧の元になるノードとの間に抵抗を入れます。
- AC と過渡解析では、キャパシタがノードの電圧を保ちます。1 TΩ がその電荷を逃がすことはありません。

`<電流> A flows into <ノード>, from where no DC path leads to ground` はエラーです。電流源がキャパシタを充電する
回路なので、動作点がありません。`UIC` で過渡解析を始めるか、`.IC` で電圧を与えてください。[規則](spec/FLOATING_NODES.ja.md)

### `the fixed step of <時間> is too long for V(<ノード>)` が出る

名前の挙がったノードが、5 刻み未満の上下を 6 回以上続けています。このとき、周期や立ち上がりは、回路ではなく刻みで
決まっています。発振器なら、周期が数倍ずれることもあります。結果はこれまでどおり出力し、終了コードは 0 です。

- **`TSTEP` を短くしてください。** 出力の間隔を変えたくなければ、`TMAX` を指定します。1 回の上下に 10 刻みあれば、
  LC 発振の周期の誤差は約 1 % です。
- **刻みをプログラムに任せるなら、** `.OPTIONS ADAPTIVE_STEP=1` を指定します。
- 刻みを短くしても 1 点ごとに上下するなら、急変の後に起きる台形則の数値振動です。
  [`METHOD=tr_bdf2` と比べてください](TRANSIENT_ANALYSIS.ja.md#波形を見て積分法を選ぶ)。

刻みより速い電源では、警告は出ません。電源の角には、専用の計算点があるためです。
警告が出なくても、刻みが十分に細かいとは限りません。刻みを半分にして比べてください。
[規則](spec/FIXED_STEPS.ja.md#2-警告)

### `B` 電源で `cannot compile the expression` が出る

式に ExprTk の知らないもの（パラメーターでも関数でもない名前など）があります。倍率は原因になりません。
`V={V(a)*1m}` は ngspice と同じく読みます。`I(<名前>)` は、端子のあるどの素子の電流も読めます。`K` の行や、
どの素子にもない名前では、エラーがそのことを告げます。

### 値がとても小さい

SPICE と同じく、`M` は大文字でも小文字でもミリで、`1M` は 10⁻³ です。メガは `MEG` と書いてください。
`A` はアトなので、1 アンペアは `1A` ではなく `1` と書いてください。

### ほかのシミュレータと結果が違う

まず [KNOWN_ISSUES.md](../KNOWN_ISSUES.ja.md) にある違い、とくにパーサーが読まないデバイスの
パラメーターと、kirimaspice が ngspice に合わせている点を書いた
[NETLIST_CONVENTIONS.md](spec/NETLIST_CONVENTIONS.ja.md) を確かめてください。そのうえで、解析解が
あればそれと比べてください。

## 問題を報告する

GitHub に Issue を立ててください。ネットリスト（できるだけ小さくしたもの）、コマンドライン、
プログラムがログに出した版の行、ビルドしたコミット、OS、コンパイラと SuiteSparse の版、
何を期待したかとその理由を書いてください。受け付けるものは [CONTRIBUTING.md](../CONTRIBUTING.ja.md)
にあります。脆弱性は [SECURITY.md](../SECURITY.ja.md) のとおりに報告してください。
