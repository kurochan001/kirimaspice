# ngspice からネットリストを移す

[English](PORTING.md) · [プロジェクトの README](../README.ja.md) · この文書は英語版を正とします。日本語版はその訳で、両者が食い違う場合は英語版に従います。

**2026-12-31 更新**　[公開版 v0.0.6](../CHANGELOG.ja.md) に合わせています。この手引きは、ngspice 用に書いたネットリストを
kirimaspice で動かすためのものです。同じ点、コマンドの対応、ネットリストで確かめることを、ふつう出会う順に
書きます。違いはどれも、kirimaspice と ngspice-47（項目に書いてあるところでは ngspice-45.2）を動かして
見つけたものです。詳しいことと測った値は
[KNOWN_ISSUES](../KNOWN_ISSUES.ja.md) に、書式は[リファレンスマニュアル](REFERENCE_MANUAL.ja.md)にあります。

## 目次

- [同じ点](#同じ点)
- [対応の一覧](#対応の一覧)
- [実行する](#実行する)
- [ネットリストを確かめる](#ネットリストを確かめる)
- [LTspice 用のネットリスト](#ltspice-用のネットリスト)
- [結果を比べる](#結果を比べる)

## 同じ点

SPICE の方言が分かれるところでは、kirimaspice は 7 つの規則で ngspice に従います。どれも ngspice-47 で
確かめました（[NETLIST_CONVENTIONS](spec/NETLIST_CONVENTIONS.ja.md)）。

1. 倍率は ngspice と同じで、大文字と小文字を問いません。`M` はミリ、`MEG` はメガ、`MIL` は 25.4×10⁻⁶、
   `A` はアトです。
2. AC 解析の入力になるのは、`AC` を書いた電源だけです。
3. `V`、`E`、`H` と電圧の形の `B` 電源の電流は、`+` 端子に流れ込む向きを正とします。電流を供給する電源は
   負になります。
4. 入れ子の `.DC` では、最初の電源が内側のループです。
5. `gnd` は、大文字と小文字を問わずグラウンドです。
6. `A` 素子の `adc_bridge` と `dac_bridge` のモデルは、ngspice のパラメータ名と既定値を使います。動くのは
   混在シミュレーションのセッションの中だけです。
7. `;` と、空白のあとの `$` と `//` は、行の終わりのコメントを始めます。空白のない書き方には、ngspice と違うものが
   あります（[規則 7 の表](spec/NETLIST_CONVENTIONS.ja.md#7-行末コメント)）。

モデルとサブ回路の名前は大文字と小文字を区別せず、`.MODEL` は、それを使うダイオード、バイポーラ
トランジスタ、MOSFET、MESFET、JFET の後に書いてもかまいません。
ngspice-47 は、kirimaspice が書く ASCII とバイナリの raw ファイルを読み込めます
（[リファレンスマニュアル](REFERENCE_MANUAL.ja.md#出力形式)）。

## 対応の一覧

そのまま使えるものと使えないものを、三つの表にまとめます。ngspice の列はマニュアル（版 42 の表 2.1、2.2 節、
11.2 節）により、kirimaspice の列は 2026-12-26 に v0.0.3 を、`.CONTROL` の行は 2026-12-27 にコミット `448c8ad` を
動かして確かめました。
2026-12-31 に `94cf1ba8` で、[`N` 素子の分圧回路](../examples/osdi_divider.sp)は OSDI を有効にして 1.65 V、
[`.PSS` の RC 回路](../examples/periodic_rc.sp)は 1 周期 101 点になることを確認しました。

**最初の文字。** 太字の行に注意してください。どちらのプログラムにもある文字ですが、別のデバイスを指します。

| 文字 | ngspice | kirimaspice |
| --- | --- | --- |
| `R C L K V I E F G H B D Q J S W T X` | SPICE と同じ | 同じ。ノードが 3 つで `名前=値` のパラメータを取る `S` は SCR |
| `M` | MOSFET | 同じ。ただし `LEVEL` を比べる（下の表） |
| `Z` | MESFET | 同じ。`LEVEL=1` だけ |
| `O` | 有損失線路。パラメータは `LTRA` のカード | 同じ（`L` と `C` は 0 より大きい値）。パラメータを素子の行に書くこともできる |
| `A` | XSPICE のコードモデル全般 | `adc_bridge` と `dac_bridge` だけ。混在シミュレーションのセッションで使う |
| **`Y`** | **単一の有損失線路（TXL）** | **TRIAC** |
| `N` | Verilog-A か数値デバイス | v0.0.6 では実験用の [OSDI 0.5](notes/verilog-a-osdi-plan.ja.md#run) でコンパイル済みの Verilog-A モデルに対応。v0.0.5 では利用不可 |
| `P`、`U` | 結合線路、RC 線路かデジタル素子 | 解釈のエラー |

`N` を使うには `-DKIRIMASPICE_WITH_OSDI=ON` でビルドし、信頼できるライブラリ 1 個の絶対パスを `--osdi` に渡します。
ネットリストからライブラリを開くことはできません。[`N1 high out k_resistor r=500 scale=2`](../examples/osdi_divider.sp)
のように全端子を宣言順に並べ、その後に公開されたモジュール名と変更するパラメーターを書きます。

**MOSFET のレベル。** `LEVEL=10` は両方が受け付けますが、同じデバイスではありません。

| `LEVEL` | ngspice | kirimaspice |
| --- | --- | --- |
| 1、3 | MOS1、MOS3 | 同じモデル。制限は [KNOWN_ISSUES](../KNOWN_ISSUES.ja.md#デバイスモデル) にある |
| 2、4、5、6、9 | MOS2、BSIM1、BSIM2、MOS6、MOS9 | エラー |
| 8、49 | BSIM3 | どの `VERSION` でも BSIM3v3.3 |
| 14、54 | BSIM4 | BSIM4 4.8.3 |
| **10** | **BSIMSOI 4** | **SiC MOSFET** |
| 55〜58、60、68、73 | SOI のモデル、HiSIM2、HiSIM_HV | エラー |
| 11、12、20、21 | マニュアルの表にない | GaN HEMT、FinFET、VDMOS、IGBT |
| `VDMOS` 型のカード | パワー MOSFET | [同じモデル](REFERENCE_MANUAL.ja.md#パワー-mosfet-のカード)。`THERMAL` もある |

**ドットのコマンド。**

| ディレクティブ | kirimaspice での扱い |
| --- | --- |
| `.OP .DC .AC .TRAN .TF .PZ .SENS .NOISE .DISTO .SP .FOUR .MEAS .PRINT .SAVE .PROBE` | 実行する。制限は下の確認項目 |
| `.MODEL .SUBCKT .PARAM .FUNC .INCLUDE .LIB .IF .GLOBAL .IC .NODESET .OPTIONS .TEMP` | ngspice と同じように読む。制限は同じ確認項目 |
| `.CONTROL` | コマンドの順の解析、`alter`、`altermod`、`alterparam`、`reset`、`option`、`set`、`define`、`compose`、`save`、`let`、`print`、`display`、`meas`、`echo`、`wrdata`、`write`、`load`、`linearize`、`fft`、`psd`、`spec`、`fourier`、`setplot`、`setscale`、`destroy`、条件、繰り返し、`goto`。ほかのコマンドはメッセージで名指しする（[下の表](#実行する)） |
| `.PSS` | [周期を指定する専用構文](PERIODIC_ANALYSIS.ja.md)。自励発振は対象外 |
| `.PLOT .CSPARAM .WIDTH` | 警告を出して無視する |
| `.STEP`、`.MC`、`.WCASE`、`.OPTIMIZE`、値を並べた `.TEMP` | ここだけのもの。ngspice では `.control` の中で繰り返す |

## 実行する

| ngspice では | kirimaspice では |
| --- | --- |
| `ngspice -b circuit.cir` | `build/kirimaspice circuit.cir` |
| `ngspice -b -r out.raw circuit.cir` | `build/kirimaspice circuit.cir --raw-out out.raw`、または `python3 tools/ngspice_shim.py -b -r out.raw circuit.cir` |
| `.control` の解析 | 順は同じです。各コマンドの時点の `alter` を反映し、その後にネットリストの行を実行します。`run` があれば、行をもう一度実行することはありません。`run` がなければ、`tran`、`ac`、`dc`、`op`、`sp` のコマンドは同じ解析の行の代わりになります。[分圧回路の例](USER_MANUAL.ja.md#解析を選ぶ) |
| 結果を使う `let`、`if`、`echo` と `print v(b)[3]` | 1 つの値と測定なら[同じ](REFERENCE_MANUAL.ja.md#control-ブロックで結果の値を使う) |
| `let p = v(a)*i(V1)`、`mean(p)`、`print db(v(b)/v(a))` | [同じ](REFERENCE_MANUAL.ja.md#control-ブロックで波形を計算する)。`v(b)[2,4]`、`let p[1]=7`、`vector()` も使え、[範囲は元の時刻を保つ](REFERENCE_MANUAL.ja.md#control-ブロックで波形の一部を使う) |
| `print b`、`v1#branch` | [`v(b)` と `i(v1)`](REFERENCE_MANUAL.ja.md#control-ブロックで結果の値を使う) として読む。式の中では、同じ名前のパラメーターがあれば、警告を出してそちらを使う |
| `linearize`、`fft`、`psd`、`spec`、`fourier`、`set specwindow` | [同じ](REFERENCE_MANUAL.ja.md#control-ブロックでスペクトルを求める)。時刻が等間隔でなければ、`spec` でも `linearize` を使うように警告する。`spec` の位相の符号は `fft` と同じ。関数 `fft()` は使えない |
| `onoise_total`、`transfer_function`、`pole(1)`、`sens` の `r1`、`S_2_1`、`meas sp` | [名前は同じ](REFERENCE_MANUAL.ja.md#control-ブロックで雑音や-s-パラメータの結果を使う)。`sp` の雑音のパラメーターはない。雑音の合計は、正確に積分した値 |
| `setscale`、`settype`、`group_delay()` | [同じ](REFERENCE_MANUAL.ja.md#control-ブロックでプロットとファイルを扱う)。`meas` の `from=` と `to=` も新しい目盛りの値 |
| `load ref.raw` | [同じ](REFERENCE_MANUAL.ja.md#raw-ファイルを基準にして比べるload)。ただし、同じ実行で書くファイルは読めない |
| `wrs2p a.s2p` | [同じ](REFERENCE_MANUAL.ja.md#touchstonesp)。基準の抵抗は、`Rbase` ではなくポートのもの |
| `save v(out)` | [出力ファイル](REFERENCE_MANUAL.ja.md#ディレクティブ)については同じ。コマンドは、どの信号も読める |
| `let x = h[3]`、`(3,4)`、`50+20*i`、`j()`、`conj()` | [同じ](REFERENCE_MANUAL.ja.md#コマンドで複素数を使う)。複素数の `x` で `if x > 0` と書くとエラーになり、`echo $&x` は実部と虚部を書く |
| `alterparam`、`reset` | [同じ](REFERENCE_MANUAL.ja.md#control-ブロックでパラメーターを変える)。ただし、乱数の関数は公称値のまま。`reset` を繰り返すモンテカルロ解析は、[`.MC`](REFERENCE_MANUAL.ja.md#ディレクティブ) の行に書き換える |
| `option temp=125`、`set temp=125` | kirimaspice にあるオプションなら[同じ](REFERENCE_MANUAL.ja.md#control-ブロックでオプションを変える)。設定の一覧は表示しない |
| `$x`、`$v[2]`、`define`、`continue`、`goto`、`compose`、`strcmp`、`set units=degrees` | [同じ](REFERENCE_MANUAL.ja.md#control-ブロックで変数と関数を使う)。`set` の数は、全部の桁を保つ |
| `sgauss()`、`sunif()`、`rnd()`、`setseed` | [分布は同じ](REFERENCE_MANUAL.ja.md#control-ブロックで変数と関数を使う)で、乱数の値は違う |
| `altermod nm vto=0.6 kp=200u` | [同じ](REFERENCE_MANUAL.ja.md#control-ブロックでパラメーターを変える)。1 行の値はすべて効く |
| `setplot new`、`destroy`、`unlet`、`display`、`print line`、`echo x > file` | [同じ](REFERENCE_MANUAL.ja.md#control-ブロックでプロットとファイルを扱う)。ファイルを書ける場所は `wrdata` と同じ。`unlet` が忘れるのは変数だけ |
| `shell`、逆引用符 | 別のプログラムを動かすものなので、わざと入れていない |
| `wrdata` | [同じ書式で](REFERENCE_MANUAL.ja.md#表のファイルwrdata)書く。ただし、プログラムを起動したフォルダーとその下のファイルだけ |
| `write` | [同じ](REFERENCE_MANUAL.ja.md#control-ブロックの-raw-ファイルwrite)。書ける場所は `wrdata` と同じ。点の違う信号は、0 で埋めずに断る |
| `plot`（`print` は、その前の解析の `.PRINT` の表に信号を出す。`meas` は `.MEASURE` として読む） | raw ファイルを [Python のツール](USER_MANUAL.ja.md#python-のツールを使う)で読む。AC の結果は必ず `<base>_ac.csv` にある |

既定はバッチ実行です。Linux と macOS では [`--control=stdio`](RUN_CONTROL.ja.md) で、ほかのプログラムから過渡解析を一時停止し、設定を変えて再開できます。
`tools/ngspice_shim.py` はバッチ実行用です。

バッチ実行で表示するのは、動作点、DC スイープの要約、それぞれの解析の後の `.PRINT DC`、
`.PRINT TRAN`、`.PRINT AC` の表、`.TF`、`.PZ`、`.SENS`、`.NOISE`、`.FOUR` の結果、`.MEASURE` の測定です。`.PRINT AC` のない AC 解析では
何も表示しません。スイープの値は raw ファイルにあります。それぞれの解析が何を表示し、何を書くかは
[リファレンスマニュアル](REFERENCE_MANUAL.ja.md#プログラムが解析を選ぶ仕組み)にあります。

## ネットリストを確かめる

### 解析とディレクティブ

- [ ] **解析はドットのディレクティブで。** プログラムが実行するのは `.OP`、`.DC`、`.TF`、`.PZ`、`.SENS`、`.TRAN`、`.AC`、
  `.SP`、`.DISTO`、`.NOISE` と、過渡解析の後の `.FOUR`、そして `.control` の `op`、`dc`、`tran`、`ac`、`tf`、`pz`、`sens`、`noise`、`disto`、`sp` です。
  コマンドはブロックの順に、行はプログラムの決めた順に実行します。
- [ ] **S パラメータはファイルから。** `.SP` と電圧源のポート（`portnum`、`z0`）は ngspice-47 と同じです。結果は
  `wrs2p` がなくても Touchstone のファイル `circuit.s2p` に書きます。ベクトル `S_1_1` と、`donoise` の 1 で求める雑音の
  パラメータはありません。
- [ ] **乱数になるのは `.MC` の中だけ。** `gauss`、`agauss`、`unif`、`aunif`、`limit` は、ふつうの実行では公称値に
  なります。ngspice は、ネットリストを読むたびに乱数を引きます。`reset` を使う繰り返しの代わりに
  [`.MC`](FAQ.ja.md#モンテカルロ解析はどうすればできますか) を書きます。
  コマンドの [`sgauss()` か `sunif()`](REFERENCE_MANUAL.ja.md#control-ブロックでプロットとファイルを扱う) と `alter` を繰り返す方法もあります。
- [ ] **`.MEASURE` は `TRAN`、`DC`、`AC` で、プログラムが読む形式だけです。** `TRIG`/`TARG`、`FIND ... AT`、
  `FIND ... WHEN`、`WHEN`、`MAX`、`MIN`、`MAX_AT`、`MIN_AT`、`PP`、`AVG`、`RMS`、`INTEG`、`PARAM` を、ngspice-45.2 と同じ形で表示します。
  `PARAM` は、ほかの解析の測定も名指せます。`VAL=`、`AT=`、`WHEN v(out)='vmax/2'` には、それより前の測定を書けます。
  ngspice-47 は、複数の解析にまたがる `PARAM` で止まります。`WHEN <信号>=<信号>` は 2 つが交わる点です。AC では右辺にも `vdb(...)` などの成分を書けますが、ngspice-45.2 はそれを読みません。`DERIV` は、警告で名指しして評価しません。値が下がっていく DC スイープは、
  ngspice-45.2 と同じく点をその順のまま測ります（`TD` が効く点だけが違います）。入れ子のスイープは、
  外側の電源の値ごとに測ります（ngspice-45.2 は、すべてのスイープの点を 1 列につないで測ります）。値は
  kirimaspice 自身の時刻の点、つまり固定の `tstep` から求めます。0.693147 ms の RC（1 kΩ と 1 µF）の遅延は、10 µs の刻みで
  0.693202 ms になりました。時刻の点で終わる区間では、ngspice-45.2 の `MAX` と `MIN` はその点を含めず、`AVG` も
  違います。kirimaspice は波形そのものの値を出します。`TD`、`FROM`、`TO` ちょうどの交差は、ここでは数え、
  ngspice-45.2 では数えませんでした（[KNOWN_ISSUES](../KNOWN_ISSUES.ja.md#ネットリストの入力)）。
- [ ] **`.SENS` は表を表示します。** ngspice-45.2 は、バッチモードでは `.SENS` について何も表示せず、
  パラメーターごとのベクトルを raw ファイルに書きます。kirimaspice は、出力ごとに、パラメーターの値と感度の表を
  表示し、ファイルは書きません。行のあるパラメーターは ngspice より少なく、1 行に複数の出力を書けます。
  AC の形式では、周波数ごとの複素微分を表示します（[KNOWN_ISSUES](../KNOWN_ISSUES.ja.md#ネットリストの入力)）。
- [ ] **`.DC` は 1 つか 2 つのスイープの値だけ。** 2 つ目のスイープの後にも値がある `.DC` の行はエラーです。
  ngspice-47 はその値を無視します。値が 4 つより少ない行は警告を出して読み飛ばします。ngspice-47 はエラーで
  止まります。2 つ目のスイープが欠ける行は、どちらでもエラーです。PSpice の `.DC` の `DEC`、`OCT`、`LIST`、`PARAM` は、
  [ここでは読みます](REFERENCE_MANUAL.ja.md#dc-の掃引)が、ngspice-47 ではエラーです。
- [ ] **ここでは何もしないディレクティブ：**

  | 状態 | ディレクティブ |
  | --- | --- |
  | 実行する | `.OP`、`.DC`、`.TF`、`.PZ`、`.SENS`、`.TRAN`、`.AC`、`.SP`、`.NOISE`、`.DISTO`、`.FOUR`、`.MEASURE TRAN`・`DC`・`AC`、`.PRINT DC`、`.PRINT TRAN`、`.PRINT AC`、`.PRINT DISTO`、`.SAVE`、`.STEP`（最初の `.STEP` の行だけ）、`.MC`、`.WCASE`、`.OPTIMIZE` |
  | 無視する | 上の形式以外の `.MEASURE`、`.TITLE`、`.END`（その後の行も読む） |

  2 行目のものは、`.END` を除いて、警告で名指しします。極・零点解析は、二端子対の `.pz 1 0 3 0 cur pol` と入力電源名を使う `.pz out 0 Vin pol` を受け付けます。
  伝送線路を除くすべての素子に対応します。

- [ ] **`.DISTO`。** 行の書き方と `DISTOF1`、`DISTOF2` は ngspice と同じです。`.PRINT DISTO v(out)` は、すべての成分と、
  基本波に対する比を表示します（ngspice では、比は別の `.AC` から求めます）。次の 2 つはここではエラーで、ngspice-47 では
  エラーになりません。`DISTOF1` のある電源がないとき（ngspice-47 は 0 を返す）と、F2OVERF1 が 0 と 1 の間にないとき
  （値を返す）です。**値が同じになるのは、一部の素子だけです**（2026-12-25 に実行）。

  | 素子 | ngspice-47 の `.disto` との差 |
  | --- | --- |
  | ダイオード、NPN、JFET、レベル 1 の MOSFET の 2f1 と 3f1 | 3 × 10<sup>−5</sup> 以内 |
  | 容量のある PNP | 最大 10 % |
  | レベル 3 の MOSFET | 6〜9 % |
  | Statz MESFET | 11〜24 % |
  | BSIM4、`B` | ngspice-47 は 0 を返す |

  下の 4 行では、小さい信号の過渡解析の高調波が、どちらのプログラムでも kirimaspice の `.DISTO` と一致します。MESFET と、
  `B` 電源の `ddt()` は、kirimaspice の過渡解析だけと比べました。

- [ ] **`.TEMP`。** 値が 1 つなら、ngspice と同じく `.OPTIONS TEMP` です。値を並べると（ngspice-47 は
  これを受け付けず、警告を出して 27 °C で実行します）、それぞれの値ですべての解析を実行し、WAV、
  AC の CSV、Touchstone のファイルの名前にその温度を付け、raw ファイルには各温度のプロットを順に書きます。雑音解析は温度ごとに 2 プロットです。
- [ ] **解析のないネットリスト。** ngspice は何もしません。kirimaspice は `.OP` と同じく動作点を計算し、
  電圧と電流を表示し、出力のファイルを書きます。

### 名前と数値

- [ ] **`4k7` は 4700 です。** ngspice-47 は 4000 と読み、4700 と読むのは LT モードの抵抗とコンデンサーだけです。ここでは、
  LTspice のヘルプにあるとおり、どの数でも[倍率を小数点の位置に書けます](REFERENCE_MANUAL.ja.md#数)。
- [ ] **数の後ろにほかのものは書けません。** ngspice-47 は `1.2k3` を 1.2k、`1.5.3k` を 1.5 と読みますが、ここではエラーです。
- [ ] **行末コメントの空白を確認する。** コメントとして書いた `$load` は `$ load` に、`1k//load` は
  `1k //load` にします。`.control` の変数と `inc//r.inc` のようなパスはそのまま使えます。
  [記入例](FAQ.ja.md#行の終わりにコメントを書くにはどうしますか)
- [ ] **値のないオプション。** 表示の内容を選ぶだけのフラグ（`NOACCT`、`NOPAGE` など）と `KLU` は、ここでは何も変えません。
  計算を変えるフラグ（`AUTOSTOP`、`INTERP` など）は、警告で名指しして無視します。
  [どれがどちらか](REFERENCE_MANUAL.ja.md#ほかのシミュレーターのフラグ)

### 電源

- [ ] **波形の後には `DC` か `AC` だけ。** `PULSE`、`SIN`、`EXP`、`PWL`、`SFFM`、`AM`、`TRNOISE`、`TRRANDOM` は、ngspice-47 と同じく、
  省いた引数の既定値も含めて電圧源でも電流源でも使えます。波形の後に `DC`、`AC` と、`PWL` の `R=`、`TD=` 以外のものが
  あるとエラーです。`EXTERNAL` はありません。
- [ ] **`TRNOISE` と `TRRANDOM` の乱数の列は ngspice と違います。** 引数と統計量は ngspice-47 と同じですが、
  波形は何度実行しても同じで、`.OPTIONS SEED=<n>` で変わります。1/f 雑音のフィルタに入る乱数の標準偏差は、
  過渡解析の間ずっと `NAMP` です。FFTW を使う ngspice-47 では、前半が約 0.85 `NAMP`、後半が約 1.7 `NAMP` に
  なります（2026-12-25 に測定）
  （[リファレンスマニュアル](REFERENCE_MANUAL.ja.md#過渡解析での雑音と乱数の電源)）。
- [ ] **`TR` か `TF` が 0 の `PULSE` は理想的な段差です。** 角ではその前の値を取り、角の後のステップから
  新しい値になるので、解析解どおりの段差の応答になります。ngspice-47 は 0 の `TR` や `TF` を `TSTEP` で
  上げるので、結果が `TSTEP` によって変わります（1 kΩ と 1 µF に `PULSE(0 1 0 0 0 1m 2m)` を加えると、
  1 ms で理想の段差の 0.6321 V に対して、`TSTEP` が 100 µs なら 0.6131 V）。両方を合わせたいときは、意図する立ち上がりを書いてください。
- [ ] **`B` 電源の式の `I(...)` が指せるのは、最上位の素子か、その `B` 電源と同じサブサーキットの素子です。**
  `I(R1)` は ngspice と同じく読みます。サブサーキットのインスタンスの中の素子を、その外から指すことはできません
  （[KNOWN_ISSUES](../KNOWN_ISSUES.ja.md#ネットリストの入力)）。
- [ ] **電流を出力するのに、測定用の電源は要りません。** `.print`、`.meas`、`.save` など、出力を書く行は、`i(R1)`、`id(M1)`、
  `i(X1.Q2:b)` と、ngspice の `@m1[id]` を読みます（[出力の信号](REFERENCE_MANUAL.ja.md#出力の信号)）。`@<素子>[...]` では
  ほかに、`gm` や `vth` など、トランジスタとダイオードの[動作点の値](REFERENCE_MANUAL.ja.md#トランジスタとダイオードの動作点の値)を、
  `.save` がなくても読みます。`@m1[w]` のようなパラメータと `@m1[p]` は読みません。電力は `par('v(d,s)*id(M1)')` と書きます。
  過渡解析での MOSFET の端子の電流は、ゲートを充放電する電流を含みます。
  ngspice-47 の `@m1[id]` はそれを含みません（`CGDO` のあるレベル 1 で、2026-12-25 に実行）。

### サブ回路とパラメータ

- [ ] **サブ回路のパラメータ。** 既定値は、ピンの後に `名前=値` で書きます。その前の `PARAMS:` はあってもなくてもかまいません。
  ngspice と同じく、サブ回路の本体からはグローバルの `.PARAM` の値が見え、`.SUBCKT` の中の `.PARAM` は
  そのサブ回路の中だけで効きます。既定値と、本体の `.PARAM` の行と `.MODEL` のカードでは、インスタンスの
  パラメータを使えます。サブ回路が宣言していないパラメータを `X` の行に書くと、本体からはその値が見えます。
  ngspice-42 では、同じ名前のグローバルの値のままです（2026-12-18 に実行）。
- [ ] **`.FUNC` の引数は 20 個まで。** これを超えるとエラーです。それ以外は ngspice-47 と同じく、波かっこの中の
  どの式でも、素子の式でも呼べます。素子の式から呼ぶ関数の本体では、電圧と電流も読めます。
- [ ] **`.IF` で使うグローバルパラメータ。** 同じ名前には最後のグローバル定義の値を使います。
  分岐の中や条件より後に書いた定義も対象です。評価する条件に未定義の名前があるとエラーになります。
  サブサーキットの中では、インスタンスごとにそのパラメータで決めます。

### モデル

- [ ] **モデルが読むパラメータ。** カードと素子の行で使わないものは、どのモデルも警告で名指しします
  （[リファレンスマニュアル](REFERENCE_MANUAL.ja.md#モデル)）。ダイオードは、ngspice の `LEVEL=1` のうち、`BV_MAX` などの上限のほかをすべて読みます。**`TBV1` の意味は PSpice と同じで、** `BV` が温度とともに
  増えます。ngspice-47 では `TCV` の別名で、減ります
  （[ngspice と PSpice のダイオード](REFERENCE_MANUAL.ja.md#ngspice-と-pspice-のダイオード)）。
  バイポーラトランジスタは、ngspice の `LEVEL=1` をすべて読みます。**PSpice の `PNP` のカードには、** ngspice と同じく
  **`SUBS=1` が必要です**
  （[ngspice と PSpice のバイポーラトランジスタ](REFERENCE_MANUAL.ja.md#ngspice-と-pspice-のバイポーラトランジスタ)）。
  `VDMOS` のカードでは、上限の値を使いません。既定値は ngspice と同じなので、**LTspice 用のカードが
  `VTO`、`KP`、容量を省略しているときは、値を書き足してください**
  （[ngspice と LTspice のパワー MOSFET](REFERENCE_MANUAL.ja.md#ngspice-と-ltspice-のパワー-mosfet)）。
- [ ] **MOSFET のカードそれぞれの `LEVEL`。** ここでのレベルは 1、3、8/49（BSIM3）、10（SiC）、
  11（GaN HEMT）、12（FinFET）、14/54（BSIM4）、20（VDMOS）、21（IGBT）です
  （[リファレンスマニュアル](REFERENCE_MANUAL.ja.md#モデル)）。ネットリストのそれぞれのカードが、その番号で
  同じデバイスを指しているかを確かめてください。`LEVEL=10` は別のデバイスです（[対応の一覧](#対応の一覧)）。ほかの
  `LEVEL` は、ngspice と同じくエラーで、ngspice の MOS9 である `LEVEL=9` もエラーです
  （[KNOWN_ISSUES](../KNOWN_ISSUES.ja.md#デバイスモデル)）。電流がどのくらい一致するかは、
  [図で見る素子モデル](DEVICE_MODELS.ja.md#ngspice-47-との比較)の表にあります。
- [ ] **素子の文字とモデルの型。** 素子は `A B C D E F G H I J K L M O Q R S T V W X Y Z` です。ngspice の
  `U`、`P`、`N` のようなほかの文字はエラーです。ノードが 3 つの `S` は SCR、`Y` は TRIAC で、パラメータは素子の行に
  書きます。`O` は `LTRA` のカードを使うか、`R`、`L`、`C`、`G`、`TD` をその行で取ります。`.MODEL` の型は `R`、`C`、`L`、`D`、`NPN`、`PNP`、
  `NMOS`、`PMOS`、`NJF`、`PJF`、`NMF`、`PMF`、`SW`、`CSW`、`LTRA`、`ADC_BRIDGE`、`DAC_BRIDGE` です。ngspice の
  `URC` のようなほかの型のカードはエラーで、そのようなカードを指す行は書き直す必要があります。`A` 素子は[混在シミュレーション](MIXED_SIGNAL.ja.md)のセッション用の
  `adc_bridge` か `dac_bridge` で、プログラムだけで実行すると、その素子を名指しする入力エラーで止まります
  （[リファレンスマニュアル](REFERENCE_MANUAL.ja.md#素子)）。
- [ ] **面積、並列の数、`R`、`C`、`L` のカード。** `M`、`AREA`、`TEMP`、`DTEMP` の意味は、`X` の行の `M` も含めて、同じです。
  行にもカードにもない幅と、抵抗の `SHORT` と `NARROW` の扱いは違います
  （[KNOWN_ISSUES](../KNOWN_ISSUES.ja.md#ネットリストの入力)）。
- [ ] **式。** 式で決まる `B`、`E`、`G`、`R`、`C`、`L`、`TABLE`、`pwl`、`ddt`、`TEMPER` と演算子は、ngspice と同じく
  読みます（[リファレンスマニュアル](REFERENCE_MANUAL.ja.md#式で決まる素子)）。負の数のべき乗、電圧源の `M`、`E` のゲート（`AND`、`OR` など）
  のように対応していない形がないか、確かめてください（[KNOWN_ISSUES](../KNOWN_ISSUES.ja.md#ネットリストの入力)）。
- [ ] **`J` 素子。** JFET のカードの `RD`、`RS`、ドーピングの裾の `B`、雑音、温度係数は、ngspice のレベル 1 と同じく
  読みます。`LEVEL=2` のカードは、ngspice の[もう 1 つの JFET モデル](REFERENCE_MANUAL.ja.md#レベル-2-の-jfet-のカード)として読みます。行の `OFF` と `IC=` は、警告で名指しして使いません。

### 公開 PDK のモデルライブラリ

次の PDK の ngspice 用のファイルは、書き換えずに読めます（[規則](spec/MODEL_LIBRARIES.ja.md)、
[違い](../KNOWN_ISSUES.ja.md#ネットリストの入力)）。

```text
.lib "sky130A/libs.tech/ngspice/sky130.lib.spice" tt
X1 d g 0 0 sky130_fd_pr__nfet_01v8 w=1 l=0.15
```

表の素子ごとに回路を 1 つ作り、標準のコーナー、27 °C で、両方のプログラムで計算しました（2027-01-02 に実行）。

| PDK | 素子 | kirimaspice | ngspice-47 |
| --- | --- | --- | --- |
| SKY130（open_pdks の 2026-11-12 のビルド） | `nfet_01v8`、1.2 V と 1.8 V でのドレイン電流 | 184.628 µA | 184.628 µA |
| | `nfet_01v8` と `pfet_01v8` のインバータ、遅延 | 36.00 ps | 35.95 ps |
| | `pnp_05v5_W3p40L3p40`、10 µA での電圧 | 740.293 mV | 740.293 mV |
| | `res_high_po_0p35`、1 V で 10 kΩ との分圧 | 687.787 mV | 687.787 mV |
| GF180MCU（ばらつきなし） | `nmos_3p3`、2 V と 3.3 V でのドレイン電流 | 240.040 µA | 240.014 µA |
| | `nplus_u`、1 V で 10 kΩ との分圧 | 945.123 mV | 945.123 mV |
| IHP SG13G2 | `cap_cmim`、1 kΩ の後での 1 GHz の大きさ | 0.905415 | 0.905415 |
| | `schottky_nbl1`、100 µA での電圧 | 505.000 mV | 505.007 mV |

- [ ] **2 枚のカードの境界にある寸法。** SKY130 の `libs.tech/combined` のモデルでは、W = 1、3、5、7 µm が境界です。
  そこでは 2 つのプログラムが[別のカードを選ぶ](REFERENCE_MANUAL.ja.md#bsim3-と-bsim4-のカードのビニング)ため、コーナー `ss` と `ff` の
  `nfet_01v8` のドレイン電流が、試した寸法では最大 1.1 % 違いました。境界でない寸法では同じでした。
- [ ] **ばらつき。** ngspice-47 は、どの実行でも `agauss` の乱数を引きます。kirimaspice が引くのは `.MC` だけです。GF180MCU では、
  `sw_stat_global` と `sw_stat_mismatch` を 0 にしてから比べてください。
- [ ] **GF180MCU のポリ抵抗**は、ngspice-47 ではほぼ短絡になります（[理由](../KNOWN_ISSUES.ja.md#ネットリストの入力)）。
- [ ] **BSIM4 4.5 用のカード**は 4.8.3 で計算し、そのことを警告で知らせます。
- [ ] **IHP SG13G2。** MOSFET（PSP103）と抵抗（`r3_cmc`）は OSDI 用のコンパクトモデルで、ここで動くかは未確認です。
  バイポーラトランジスタ `npn13G2` は VBIC のモデルで、実装していません。
- [ ] **これらの PDK の大部分の素子とコーナーは未確認です。** 回路で使う素子を種類ごとに 1 つずつ、先に ngspice と比べてください。

### 過渡解析

- [ ] **時間刻み。** プログラムは `tstep`（`tmax` が短ければ `tmax`）の固定の刻みで進み、電源の角にも刻みを
  合わせます。`.OPTIONS ADAPTIVE_STEP=1` を指定したときだけ、打ち切り誤差から刻みを選びます。ngspice は刻みを
  自分で選ぶので、kirimaspice には、回路のいちばん速い変化に足りる小さな `tstep` を与えるか、`tmax` を付けて
  `ADAPTIVE_STEP=1` を指定してください（[比較](TRANSIENT_ANALYSIS.ja.md#固定刻みと可変刻みの選び方)）。
- [ ] **最初のステップ。** 台形則では、最初のステップは後退オイラー法です。
- [ ] **時間刻みのオプション。** `TRTOL`、`CHGTOL`、`LTE_*`、`ERROR_EST` は `ADAPTIVE_STEP=1` のときだけ効きます。
  ノード電圧も電荷と同じ規則で判定します。ngspice が判定するのは電荷だけです。
  可変刻みでも明示した積分法が使われます。`METHOD` を省くか `METHOD=auto` とすると、開始処理のあとは BDF2 を
  使います。`MAXORD` はこの自動選択だけに効き、既定値は ngspice と同じ 2 です。

## LTspice 用のネットリスト

このガイドの規則は、LTspice 用のネットリストにも当てはまります。LTspice は実行していません。ここに書いた LTspice の動作は、
[ヘルプの写し](https://ltwiki.org/LTspiceHelp/LTspiceHelp/C_Capacitor.htm)（2026-12-25 に参照）によります。

| ネットリストの書き方 | kirimaspice での扱い |
| --- | --- |
| `10µ` | `10u` と読む |
| `C`、`L`、`V` の `Rser`、`Lser`、`Rpar`、`Cpar`、`RLshunt` | [同じ回路](REFERENCE_MANUAL.ja.md#1-行に書く直列並列の素子)になる。ただし、LTspice が `Rser` のないインダクタに加える 1 mΩ は加えない |
| `R`、`C`、`L` の `mfg`、`pn`、`type`、`V`、`Irms`、`Ipk`、`tol`、`pwr` | 読み飛ばす |
| `.model` の `mfg=OnSemi`、`type=silicon` と、定格（`D` の `Vpk`、`Ipk`、`Iave`、`Irms`、`diss`、`NPN` と `PNP` の `Vceo`、`Icrating`、`VDMOS` の `Vds`、`Ron`、`Qg`） | 読み飛ばす |
| `.tran 5m`、`.tran 0 5m` | `TSTEP` は `TSTOP` の 1000 分の 1 で、この刻みで計算する。スイッチング回路では、`TSTEP` と `TMAX` を書くか、`.options adaptive_step=1` を使う |
| `.tran` の時刻の後の `startup` など | 使わず、警告する。電源は初めからその値を取る |
| 解析の名前のない `.meas` | ネットリストに `.TRAN`、`.AC`、`.DC` のうち 1 種類だけがあれば、その解析の測定になる |
| `.meas p avg V(a)*I(R1)`、`.meas y param x*2` | `par('...')`、`param='...'` として読む |
| `Ncycles` のある `SINE(...)`、パルスの数のある `PULSE(...)` | [読む](REFERENCE_MANUAL.ja.md#電源) |
| AC の測定の `mag(V(out))`、`dB(V(out))`、`ph(V(out))` | `vm(out)`、`vdb(out)`、`vp(out)` として読む。位相は、ngspice と同じくラジアン |
| `PWL file=load.txt` | [読む](REFERENCE_MANUAL.ja.md#ファイルから読む折れ線)。相対時刻（`+1u`）はエラー。`PWL(0 0 +1u 1)` では、ngspice と同じく 0 からの時刻と読み、警告する |
| LTspice 付属ライブラリのパスを書いた `.lib` | エラー。使うカードをネットリストに写す |
| `Ron`、`Roff`、`Vfwd` のある `D` のカード | [直線で表すダイオード](REFERENCE_MANUAL.ja.md#直線で表すダイオード)になる |
| `VDMOS` のカード | 読む。[既定値が違う](REFERENCE_MANUAL.ja.md#ngspice-と-ltspice-のパワー-mosfet) |
| `B` の `idt()`、`sdt()`、`idtmod()`、`delay()`、`absdelay()` | [読む](REFERENCE_MANUAL.ja.md#積分と遅延)。動作点での値が同じかは未確認 |
| `A` 素子（ゲート、フリップフロップ）、`B` の `uplim()`、`dnlim()` | ないのでエラー |

## 結果を比べる

比較で確かめられるのは、その実行条件での結果です。次の順に進め、入力の違いと数値計算・モデルの不一致を
切り分けます。

```mermaid
flowchart TD
    N["ディレクティブ、名前、単位、モデルのパラメータを確認"]
    N --> O["まず動作点を確認"]
    O --> S["必要な DC、AC、過渡解析を実行"]
    S --> C["保存された値と、解析解があればそれを比較"]
    C --> Q{"説明できない差があるか"}
    Q -->|はい| M["回路を最小化し、既知の制約を確認"]
    M --> R["根拠と版を添えて不一致を報告"]
    Q -->|いいえ| V["版と検証した条件を記録"]
```

同じネットリストを両方で実行し、ngspice の版（`ngspice -v`）を記録してください。表示された値は丸め方が
違うので、raw ファイルのノードの電圧で比べます。解析解があるなら、両方をそれと比べます。いくつかの回路で
kirimaspice がどれだけ近いかは、[例題](../examples/README.ja.md)にあります。2 つのシミュレータが食い違う
ときは、ネットリスト、両方の結果、版を付けて報告してください（[CONTRIBUTING](../CONTRIBUTING.ja.md)）。
このような比較に商用シミュレータは使いません（[FAQ](FAQ.ja.md#商用シミュレータと比べていますか)）。
