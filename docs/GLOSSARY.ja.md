# 用語集

[English](GLOSSARY.md) · [プロジェクトの README](../README.ja.md) · この文書は英語版を正とします。日本語版はその訳で、両者が食い違う場合は英語版に従います。

[README](../README.ja.md)、[ユーザーマニュアル](USER_MANUAL.ja.md)、[リファレンスマニュアル](REFERENCE_MANUAL.ja.md)
などの文書で使う用語と、kirimaspice でのその意味です。**2026-12-31 更新**（v0.0.6）。
実際的な疑問は [FAQ](FAQ.ja.md) を見てください。

- [ネットリスト](#ネットリスト) · [電源とデバイス](#電源とデバイス) · [解析](#解析) ·
  [数値計算の方法](#数値計算の方法) · [出力](#出力) ·
  [デジタル・アナログ混在シミュレーション](#デジタルアナログ混在シミュレーション) · [プロジェクトと進め方](#プロジェクトと進め方)

**回路の指定から結果の読み方まで**

- [RC 回路の例](FAQ.ja.md#rc-start) · [時定数](#time-constant) · [しきい値の通過](#crossing) · [測定区間](#measurement-window)
- [周波数掃引](#frequency-sweep) · [フェーザ](#phasor) · [デシベル](#decibel) · [遮断周波数](#cutoff) · [Python の例](FAQ.ja.md#rc-ac)
- [雑音密度](#noise-density) · [積分雑音](#integrated-noise) · [入力換算雑音](#input-noise)
- [信号の選択](#print-save) · [プローブ](#probe) · [raw のプロット](#raw-file) · [実行結果の要約](#result-json)

## ネットリスト

| 用語 | 意味 |
| --- | --- |
| <a id="netlist"></a>ネットリスト | 回路と、行う解析を書いたテキストファイル。kirimaspice は SPICE のネットリストを読み、SPICE の方言が違うところでは ngspice に合わせる（[NETLIST_CONVENTIONS](spec/NETLIST_CONVENTIONS.ja.md)） |
| タイトル行 | ネットリストの 1 行目。中身は問わず、空でもタイトル行 |
| 素子 | デバイスを置く行。最初の文字で種類が決まる：`R1`、`V1`、`M3`、`X2`。素子名は大文字と小文字を区別しない |
| <a id="directive"></a>ディレクティブ | `.` で始まる行：`.MODEL`、`.TRAN`、`.PARAM`。読むだけでプログラムが使わないものもある（[リファレンスマニュアル](REFERENCE_MANUAL.ja.md#ディレクティブ)） |
| <a id="node"></a>ノード | 素子の行で名前を付ける接続点。ノード名は大文字と小文字を区別せず、小文字で書き出す |
| <a id="ground"></a>グラウンド | 基準のノードで 0 V。`0`、または大文字小文字を問わない `gnd`。kirimaspice の中ではノード 0（`NODE_GND`） |
| <a id="floating-node"></a>浮遊ノード | 回路の条件だけでは電圧が定まらないノード。例えば、キャパシタだけでつながったノードは直流で浮く。[グラウンド](#ground)への経路がなければ、[警告を出して 0 V とする](spec/FLOATING_NODES.ja.md)。 |
| 継続行 | `+` で始まり、前の行の続きになる行 |
| <a id="include"></a>`.INCLUDE`、`.INC` | 別ファイルの行を読み込む指定。相対パスは各行が書かれたファイルのディレクトリからたどる。[入れ子の例](FAQ.ja.md#include-location) |
| <a id="model-card"></a>モデルカード | `.MODEL` の行。名前を付けたデバイスのパラメーターの組。名前は大文字と小文字を区別せず、それを使う `D`、`Q`、`M`、`J`、`Z`、`A` の素子より後に置いてもよい |
| `LEVEL` | MOSFET のモデルを選ぶモデルカードのパラメーター：1、3、BSIM3、BSIM4 など（[リファレンスマニュアル](REFERENCE_MANUAL.ja.md#モデル)） |
| <a id="subcircuit"></a>サブサーキット | `.SUBCKT` と `.ENDS` の間に定義し、`X` 素子で置く回路。名前は大文字と小文字を区別しない。中のノードと素子は `x1.n1`、`X1.R1` のような名前になる（[リファレンスマニュアル](REFERENCE_MANUAL.ja.md#素子)） |
| <a id="instance-path"></a>インスタンスの階層名 | 素子のどの実体かを区別する名前。`--set X1.R1=4.7k` の `X1.R1` は、サブ回路のインスタンス `X1` にある抵抗 `R1` を指す。 |
| <a id="parameter"></a>パラメーター | `.PARAM` で定義し、`{...}` の式で使う名前。グローバルの `.PARAM` の行はほかの行より先に読み、同じ名前を 2 回定義すると最後のものを使う。`.FUNC` は `{...}` の式と `B` 電源で使う関数を定義する |
| 式 | 波かっこ `{...}` で囲んだ値。ExprTk のライブラリで評価する。中の数は、ngspice と同じく倍率を取れる |
| <a id="control-block"></a>control ブロック | `.CONTROL` と `.ENDC` の間の行で、ngspice のコマンド。プログラムは、その `op`、`dc`、`tran`、`ac`、`tf`、`sens`、`pz`、`noise`、`disto`、`sp` をディレクティブとして、`print` を `.PRINT` として、`meas` を `.MEASURE` として読み、ブロックの順に実行する。ほかのコマンドは、回路を変え、繰り返し、結果を使って計算する（[ユーザーマニュアル](USER_MANUAL.ja.md#結果を使って計算する)） |
| <a id="run-control"></a>実行制御 | [`--control=stdio`](RUN_CONTROL.ja.md) を使い、ほかのプログラムが実行中に JSON の要求を送り、応答やイベントを受け取る仕組み |
| <a id="retry-step"></a>`retryStep/1` | [実行制御](#run-control)の任意の拡張。開始前にホストが有効にしておくと、収束失敗による一時停止中にニュートン法の設定を変え、同じステップを試し直せる。[手順](RUN_CONTROL.ja.md#収束しなかった過渡ステップを試し直す) |
| <a id="plot"></a>プロット | 解析結果のひとまとまり。雑音解析は密度と積分値を別々のプロットに書く。control ブロックでは `op1`、`dc1`、`tran1`、`ac1`、スペクトルなら `sp2` のような名前が付き、後のコマンドがその名前で読む：`tran1.v(out)`、`setplot tran1`。`load` は、raw ファイルの中のプロットを読む。`setplot new` は、変数だけのプロット `unknown1` を作る |
| <a id="control-variable"></a>control ブロックの変数 | `let` で、実数、複素数、または波形全体に付ける名前。その前の解析のプロットに属する（[リファレンスマニュアル](REFERENCE_MANUAL.ja.md#control-ブロックで結果の値を使う)） |
| <a id="scale-factor"></a>倍率 | 数に付けて桁を表す接尾辞で、大文字小文字を問わない：`T`、`G`、`MEG`、`K`、`MIL`、`M`（ミリ）、`U`、`N`、`P`、`F`、`A`（アト）。メガは `MEG` |

## 電源とデバイス

| 用語 | 意味 |
| --- | --- |
| 独立電源 | 値が回路に左右されない電圧源（`V`）と電流源（`I`）。DC の値を持ち、AC の入力と過渡解析の波形（`PULSE`、`SIN`、`EXP`、`PWL`、`SFFM`、`AM`、`TRNOISE`、`TRRANDOM`）を持てる（[リファレンスマニュアル](REFERENCE_MANUAL.ja.md#電源)） |
| <a id="ac-input"></a>AC の入力 | 行に `AC [<振幅> [<位相>]]` がある電源。AC 解析を駆動するのは、このような電源だけ |
| <a id="waveform-source"></a>`PULSE` と `PWL` | `PULSE` は二つのレベルとタイミングでパルスを指定する。`PWL` は時刻と値の組を直線で結ぶ。どちらも過渡解析の入力波形で、小信号の掃引には [`AC`](#ac-input) を指定する。 |
| 制御電源 | 値が電圧（`E` は電圧を、`G` は電流を出す）か、電圧源の電流（`H` は電圧を、`F` は電流を出す）で決まる電源。`POLY(<n>)` の形では、値は制御する量の多項式 |
| <a id="behavioural-source"></a>ビヘイビア電源 | 電圧か電流が、ノード電圧、素子の電流（`I(<名前>)`）、パラメーター、`.FUNC` の関数、`TIME`（過渡解析の時刻）、`TEMPER`（温度）の式で決まる `B` 素子。このような式を持つ `E`、`G`、`R`、`C`、`L` も、同じものとして読む |
| <a id="branch-current"></a>枝電流 | 電圧源、`E`、`H`、電圧の形の `B` 電源の電流で、それ自身を未知数として解く。`+` 端子に流れ込む向きが正。[電力の向き](FAQ.ja.md#電源の電流が負になるのはなぜですか)は電圧の符号にもよる |
| <a id="differential-voltage"></a>差動電圧 | `v(a,b)` は `v(a) − v(b)`。ノードの順を逆にすると符号が反転する。`v(a)` はグラウンドを基準にした電圧。 |
| <a id="transconductance"></a>相互コンダクタンス（`gm`） | MOSFET の動作点で、ほかの端子電圧を固定してゲート・ソース間電圧をわずかに変えたときのドレイン電流の変化率。単位は S（A/V）。`@m1[gm]` で取得できる。 |
| レベル 1 の MOSFET | SPICE の 2 乗則の MOSFET のモデル（Shichman–Hodges）。パラメーターは `KP`、`W`、`L`、`VTO`、`GAMMA`（基板効果）、`PHI`、`LAMBDA`（チャネル長変調）、`TOX` と `U0`（カードに `KP` がないとき `KP` を決める）とノイズのパラメーターで、既定値は ngspice-47 と同じ |
| BSIM3、BSIM4 | Berkeley の短チャネル MOSFET のモデル。BSIM3 は BSIM3v3.3 のマニュアルから書いたもので、BSIM4 のコードは BSIM4 4.8.3 に基づき、その ECL-2.0 の表示を残している（[THIRD_PARTY_NOTICES](../THIRD_PARTY_NOTICES.ja.md)） |
| <a id="threshold"></a>しきい値電圧 | MOSFET が十分に導通し始めるゲート電圧。カードの `VTO` か `VTH0` で決まり、基板効果、ドレイン電圧、寸法、温度で変わる |
| <a id="subthreshold-swing"></a>サブスレッショルドの傾き | しきい値より下で、MOSFET の電流が 10 倍変わるのに必要なゲート電圧（mV）。27 °C では 60 mV 以上。レベル 1 にはこの電流がない（[図](DEVICE_MODELS.ja.md#mosfetどのレベルを使うか)） |
| <a id="velocity-saturation"></a>速度飽和 | 短いチャネルで、電界を強めてもキャリアがそれ以上速くならないこと。電流は二乗則より早く、低い値で飽和する。レベル 3 では `VMAX`、BSIM4 では `VSAT` |
| <a id="body-effect"></a>基板効果 | バルクの電圧がソースより低いと、NMOS のしきい値が上がること。レベル 1 と 3 では `GAMMA`、BSIM4 では `K1` と `K2` |
| <a id="dibl"></a>DIBL | ドレインによるしきい値の低下。短いチャネルでは、ドレイン電圧が高いとしきい値が下がる。レベル 3 では `ETA`、BSIM4 では `ETA0`、`ETAB`、`DSUB` |
| <a id="gidl"></a>GIDL、GISL | ゲートの電圧が低いときに、ドレイン（GIDL）やソース（GISL）からバルクへ流れるゲート誘起リーク電流。`AGIDL`、`AGISL`（[リファレンスマニュアル](REFERENCE_MANUAL.ja.md#bsim4-のゲート誘起リーク電流level14-または-54)） |
| <a id="poly-depletion"></a>ポリシリコンゲートの空乏化 | ポリシリコンのゲートの、酸化膜に接する層からキャリアがなくなり、ゲート電圧の一部を受け持つこと。`NGATE`（[リファレンスマニュアル](REFERENCE_MANUAL.ja.md#bsim4-のポリシリコンゲートの空乏化level14-または-54)） |
| <a id="meyer"></a>Meyer の容量 | MOSFET のレベル 1 と 3 のゲート容量。ゲートからソース、ドレイン、バルクへの三つのキャパシタで、動作領域によって変わる（[図](DEVICE_MODELS.ja.md#mosfetゲート容量)） |
| <a id="gummel-plot"></a>ガンメルプロット | ベース電圧に対するコレクタ電流とベース電流を対数の目盛りで描いた図。2 本の線の間隔が電流増幅率（[図](DEVICE_MODELS.ja.md#バイポーラトランジスタ)） |
| <a id="tail-current"></a>電流の裾 | IGBT のゲートを下げたあとも流れ続けるコレクタ電流。たまったキャリアが寿命 `TAU` で抜けるまで続く |
| <a id="jfet"></a>JFET | `NJF` か `PJF` のカードを持つ `J` 素子。接合型電界効果トランジスタで、ngspice のレベル 1（Shichman–Hodges）か、`LEVEL=2` なら Parker と Skellern のモデル |
| <a id="mesfet"></a>MESFET | `NMF` か `PMF` のカードを持つ `Z` 素子。既定の `LEVEL=1` は ngspice と同じく Statz のモデルで、ほかのレベルはエラー |
| <a id="mutual-inductance"></a>相互インダクタンス | 2 つのインダクタを係数 k で結合する `K` 素子。M = k·√(L1·L2) |
| <a id="lossless-line"></a>無損失線路 | 特性インピーダンス `Z0` と遅延 `TD` を持つ伝送線路の `T` 素子。特性曲線法で計算する |
| <a id="reflection"></a>反射 | 線路の端で、波の一部が戻ること。割合は (R − Z0)/(R + Z0) で、R = Z0 で終端すると起きない（[例題](../examples/README.ja.md#線路の反射)） |
| 有損失線路 | 単位長さあたりの抵抗、インダクタンス、キャパシタンス、コンダクタンスを持つ伝送線路の `O` 素子 |
| <a id="verilog-a"></a>Verilog-A | アナログ素子の方程式を記述する言語。モデルを外部でコンパイルし、オプションの [OSDI](#osdi) を介して `N` 素子で使う。[分圧回路の例](FAQ.ja.md#verilog-a) |
| <a id="osdi"></a>OSDI | 外部でコンパイルした Verilog-A モデルを読み込むためのインターフェース。実験的な [OSDI 0.5 対応](notes/verilog-a-osdi-plan.ja.md)を有効にすると、`--osdi` で信頼できるライブラリを指定し、`N` 素子でモデルを使える |

## 解析

| 用語 | 意味 |
| --- | --- |
| <a id="operating-point"></a>動作点 | キャパシタを開放、インダクタを短絡とした回路の DC の解（`.op`） |
| <a id="bias"></a>バイアスと小信号 | バイアスは直流の電圧や電流を定める。小信号モデルはその[動作点](#operating-point)付近のわずかな変化に対する応答を表す。 |
| <a id="dc-sweep"></a>DC スイープ | 電源、抵抗、温度、またはパラメーターをある範囲で刻んだときの動作点の列（`.DC`）。2 つなら、2 つ目の値ごとに 1 つ目を掃引する |
| <a id="transient"></a>過渡解析 | 時間を追った解（`.TRAN`）。動作点から、`UIC` を付ければ `.IC` の値から始める |
| <a id="time-constant"></a>時定数（`τ`） | 一次の RC 回路では `τ = RC`。時間 `τ` が経過すると最終電圧までの差が初めの `1/e` になる。[1 kΩ と 1 µF の例](FAQ.ja.md#rc-start)では `τ = 1 ms`。 |
| <a id="pss"></a>周期定常解析 | 周期的に駆動される回路で、1 周期の始点と終点の状態が許容誤差の範囲で一致する波形を求める（[`.PSS`](PERIODIC_ANALYSIS.ja.md)） |
| <a id="shooting"></a>シューティング法 | [周期定常解析](#pss)で 1 周期分を積分し、終点の状態が始点に戻るように初期状態を補正する方法。さらに 1 周期計算して結果を確認する。 |
| <a id="residual-ratio"></a>残差比（`.PSS`） | 状態の各成分について始点と終点の差の絶対値を許容差で割り、その最大値を取ったもの。検証周期でも 1 以下であれば合格。[刻み幅の影響](FAQ.ja.md#pss-choice)は別に調べる。 |
| <a id="ac-analysis"></a>AC 解析 | 動作点で線形化し、AC の入力で駆動した、周波数ごとの小信号の応答（`.AC`） |
| <a id="frequency-sweep"></a>周波数掃引（`LIN`、`DEC`、`OCT`） | `LIN` は等間隔に置く点の総数、`DEC` は周波数が 10 倍になるごとの点数、`OCT` は 2 倍になるごとの点数を指定する。[`.ac dec 10 10 100k`](FAQ.ja.md#rc-start) は 4 桁分を両端込みで 41 点掃引する。 |
| <a id="phasor"></a>フェーザ | 一つの周波数で振幅と位相を表す複素数。`a + jb` の大きさは `√(a² + b²)`、位相は `atan2(b, a)` で求める。[Python の例](FAQ.ja.md#rc-ac) |
| <a id="decibel"></a>デシベル（dB） | 電圧伝達比の大きさを `A` とすると、利得は `20 log₁₀(A)` dB。振幅が 2 倍なら約 +6.02 dB。電力比には `10 log₁₀` を使う。 |
| <a id="cutoff"></a>遮断周波数 | 一次の RC ローパス回路では `1/(2πRC)`。利得の大きさが低周波の `1/√2`（低周波に対して約 −3.01 dB）になり、位相は −45° になる。 |
| <a id="s-parameters"></a>S パラメータ（`.SP`） | ほかのポートを整合させたときの入射波に対する出射波の比。`S11` はポート 1 での反射、`S21` はポート 1 から 2 への伝送を表す。[2 ポートの結果を読む](FAQ.ja.md#read-s21)。 |
| <a id="reference-impedance"></a>基準インピーダンス（`Z0`） | ポートの波を定義するときの基準。`.PORT` の既定値は 50 Ω。ポートの直列抵抗はバイアス回路にも作用する。 |
| <a id="transfer-function"></a>伝達関数 | 動作点での、電源から出力への小信号の直流の利得と、入力と出力の抵抗（`.TF`） |
| <a id="sensitivity"></a>感度解析 | パラメーターの変化に対する出力の変化率（`.SENS`）。動作点では DC 出力の微分値と正規化した値、AC では周波数ごとの複素出力の微分値を求める |
| <a id="normalized-sensitivity"></a>正規化感度 | 出力 `y` とパラメーター `p` がともに 0 でないときの `(p/y) × dy/dp`。DC の正規化感度が −0.5 なら、パラメーターを 1% 増やしたときの出力変化は約 −0.5% と見積もれる。[掃引との使い分け](FAQ.ja.md#component-variation) |
| <a id="noise-analysis"></a>雑音解析 | 動作点でのデバイスの雑音源から求める、周波数ごとの出力の雑音と入力換算の雑音（`.NOISE`） |
| <a id="noise-density"></a>雑音の振幅スペクトル密度 | 周波数ごとに、帯域幅の平方根あたりで表した雑音の大きさ。電圧雑音なら単位は V/√Hz。二乗すると電力スペクトル密度（V²/Hz）になる。[雑音解析のプロット](FAQ.ja.md#noise-plots) |
| <a id="integrated-noise"></a>積分雑音 | 帯域全体の雑音の実効値。密度が 10 kHz の帯域で一様に 4 nV/√Hz なら `√10000` を掛けて 400 nV になる。密度が変化するときは二乗して積分し、平方根を取る。 |
| <a id="input-noise"></a>入力換算雑音 | 出力に同じ雑音を生じさせる、指定した入力電源での等価な雑音。入出力が電圧の場合、各周波数で出力の雑音密度を電圧利得の大きさで割る。利得が 0 の点では換算できない。 |
| <a id="thermal-noise"></a>熱雑音 | 抵抗やチャネルに必ずある、どの周波数でも同じ大きさの雑音。抵抗では √(4kTR)（[例題](../examples/README.ja.md#フィルタの熱雑音)） |
| <a id="flicker-noise"></a>フリッカー雑音 | 電力が 1/f で減る雑音。`KF` と `AF` で決まる。熱雑音と等しくなる周波数より下で支配的になる（[図](DEVICE_MODELS.ja.md#mosfet雑音)） |
| <a id="measure"></a>測定 | 過渡解析、DC スイープ、AC 解析の結果から取り出す、遅延、交点、最大値・最小値、平均などの値（`.MEASURE`）。解析の後に表示する |
| <a id="crossing"></a>しきい値の通過 | 波形が指定した値を通過すること。`RISE=1` は最初の上向き、`FALL=2` は 2 回目の下向き、`CROSS=2` は向きを問わず 2 回目の通過を選ぶ。 |
| <a id="measurement-window"></a>測定区間 | 測定の対象になる範囲。`.measure tran peak MAX v(out) FROM=1m TO=2m` なら 1～2 ms に限って最大値を探す。[測定値がない場合](FAQ.ja.md#rc-measure) |
| <a id="rms"></a>実効値（RMS） | 信号を二乗して平均し、平方根を取った値。中心が 0 V で片振幅が 1 V の正弦波なら、最大値と最小値の差は 2 V、1 周期の実効値は約 0.707 V。 |
| 温度スイープ | `.TEMP` に並べた各温度での、すべての解析。値が 1 つなら `.OPTIONS TEMP` と同じ（[リファレンスマニュアル](REFERENCE_MANUAL.ja.md#ディレクティブ)） |
| <a id="parameter-step"></a>パラメーターのステップ | パラメーターの値ごとに 1 回ずつ、ネットリストをその値で読み直して行う、すべての解析（`.STEP PARAM`） |
| <a id="fourier"></a>フーリエ解析 | 過渡解析の最後の 1 周期での、信号の高調波と THD（`.FOUR`、またはコマンド `fourier`）。過渡解析の後に表示する |
| <a id="spectrum"></a>スペクトル | 波形に含まれる周波数ごとの振幅と位相。0 Hz から、波形の長さの逆数の間隔で並ぶ。コマンド `linearize` と `fft` で求める（[例](FAQ.ja.md#波形のスペクトルはどうすれば求められますか)） |
| <a id="power-density"></a>電力密度 | スペクトルの 1 Hz ごとの波形の電力（V²/Hz）。コマンド `psd` で求める（[規則](REFERENCE_MANUAL.ja.md#control-ブロックでスペクトルを求める)） |
| <a id="window"></a>窓 | スペクトルを求める前に波形に掛ける、両端に向かって小さくなる重み。長さが周期の整数倍でない周波数が、ほかの周波数へ広がるのを抑える（`set specwindow=`、[一覧](REFERENCE_MANUAL.ja.md#control-ブロックでスペクトルを求める)） |
| <a id="uic"></a>`UIC` | 「初期条件を使う」。`.TRAN` の行に書くと、過渡解析を動作点ではなく `.IC` の値から始める。`UIC` がないと、動作点で `.IC` のノードをその値に固定する |
| <a id="initial-condition"></a>初期条件（`.IC`） | 過渡解析の開始時のノード電圧を指定する。`.IC V(out)=1` は `out` を 1 V にする。`UIC` の有無による違いは[放電の例](FAQ.ja.md#initial-values)を参照。 |
| <a id="nodeset"></a>`.NODESET` | 動作点を探すための電圧の候補。複数の直流解がある回路などで使う。収束後の電圧は候補と異なる場合がある。 |
| <a id="pole-zero"></a>極と零点 | 線形化した伝達関数が限りなく大きくなる複素周波数（極）と、0 になる複素周波数（零点）。単位は s⁻¹（`.PZ`）。RC 低域通過フィルタの極は −1/(RC) に 1 つある |
| THD | 全高調波ひずみ。信号の高調波の大きさを基本波と比べた値で、`.FOUR` と `fourier` が表示する |
| モンテカルロ解析 | 部品の値を乱数で変えながら、一つのネットリストを何度も実行し、ばらつきで結果がどれだけ散らばるかを調べること（`.MC`、[例](USER_MANUAL.ja.md#解析を選ぶ)） |
| <a id="monte-carlo"></a>ワーストケース解析 | すべての部品が許容差の端にあるときの、結果の最大と最小（`.WCASE`、[例](USER_MANUAL.ja.md#解析を選ぶ)） |
| <a id="random-seed"></a>乱数シード | 疑似乱数列の出発点を決める値。[モンテカルロ解析](../examples/rc_monte_carlo.sp)を再現するには、シード、ネットリスト、試行回数、プログラムの版を一緒に記録する。 |
| 小信号のひずみ | 2 次と 3 次の項だけが効くほど小さい信号に、特性の曲がりが加える高調波と相互変調（`.DISTO`、[リファレンス](REFERENCE_MANUAL.ja.md#小信号のひずみ)） |
| ライブラリだけの解析 | BSIM4 のパラメータ抽出。ライブラリとそのテストにはあるが、プログラムは実行しない（[設計](ARCHITECTURE.ja.md#ライブラリにあるほかの解析)） |

## 数値計算の方法

| 用語 | 意味 |
| --- | --- |
| <a id="mna"></a>MNA | 修正節点解析。ノードごとに 1 つ、[枝電流](#branch-current)ごとに 1 つの未知数を持つ連立方程式 |
| <a id="stamp"></a>スタンプ（書き込み） | 今の解について、デバイスが MNA の方程式に書き込むもの。行列にはコンダクタンスを、右辺には電流を書く。解析ごとに書き込みのメソッド（`stamp_dc_nonlinear`、`stamp_transient`、`stamp_ac`）があり、どれも同じモデルのコードを評価する（[設計](ARCHITECTURE.ja.md#デバイス)） |
| ニュートン・ラフソン法 | 非線形の回路を、そのときの推定値のまわりで線形化して解くことを繰り返す方法。収束の判定は `RELTOL`、`ABSTOL`、`VNTOL`、回数の上限は `ITL1` と `ITL4` |
| <a id="solver-tolerances"></a>`RELTOL`、`VNTOL`、`ABSTOL` | 直流・過渡解析で収束を判定するときの相対許容差、電圧の絶対許容差（V）、電流の絶対許容差（A）。値が 0 に近いほど絶対許容差が効く。[オプション](REFERENCE_MANUAL.ja.md#オプション) |
| <a id="iteration-limits"></a>`ITL1` と `ITL4` | 直流解析（`ITL1`）と過渡解析（`ITL4`）で方程式を解くときのニュートン反復の上限。TR-BDF2 のように 1 ステップを 2 段階で計算する場合、各段階に上限が適用される。 |
| `GMIN` | 半導体接合に並列に入る小さなコンダクタンス（通常 10⁻¹² S）。ダイオード、JFET、MESFET、バイポーラトランジスタ、レベル 1・3 と BSIM4 の MOSFET では、オプションの値を使う。動作点の収束を補助する動的 Gmin の下限値にも使う。[リファレンスマニュアル](REFERENCE_MANUAL.ja.md) |
| 収束を助ける方法 | gmin ステッピング、ソースステッピング、動的 gmin、連続法、疑似過渡。そのままの反復で動作点が求まらないときに使う方法。そのままの反復が失敗すると、`.OPTIONS OP_FALLBACK=0` でなければ gmin ステッピング、ソースステッピング、1 桁ずつ下げる gmin ステッピング、疑似過渡を順に試す。どれも `.OPTIONS` で選べる |
| <a id="gmin-stepping"></a>Gmin ステッピング | すべてのノードからグラウンドへコンダクタンスを入れて解き、それを減らしながら解き直して、最後に取り除く方法 |
| <a id="source-stepping"></a>ソースステッピング | すべての電源を小さな値にして解き、段階的に本来の値まで上げていく方法 |
| 特異な行列 | 行が一次従属な正方行列。連立方程式の解は存在しないか、無数にある。[制御電源の例](FAQ.ja.md#singular-example)を参照 |
| KCL の確認 | 各ノードでキルヒホッフの電流則が成り立つかを、新しい解で調べること。これを満たすまで、反復は収束とみなさない |
| <a id="klu"></a>KLU | 反復のたびに線形方程式を解く、SuiteSparse の疎行列 LU ソルバー。システムのものを動的にリンクする |
| <a id="integration-method"></a>積分法 | 過渡解析の 1 ステップで、キャパシタとインダクタの微分を方程式にする方法。後退オイラー法、台形則（`trap`）、BDF2（`gear`）、BDF3（`gear3`）、NDF2、TR-BDF2 から選ぶ。[開始処理と積分法の選び方](TRANSIENT_ANALYSIS.ja.md#積分法)を参照 |
| コンパニオンモデル | 1 つの時間刻みのあいだ、キャパシタやインダクタを、積分法から決まるコンダクタンスと電流源に置き換えたもの |
| <a id="lte"></a>LTE | 局所打ち切り誤差。1 ステップで加わる誤差で、キャパシタの電荷とインダクタの磁束（結合インダクタでは結合した磁束）から見積もる |
| ブレークポイント | `PULSE` や `PWL` の角のように、電源の変わり方が切り替わる時刻。過渡解析はそこに点を置き、積分をやり直す |
| <a id="time-step"></a>固定刻みと可変刻み | 既定では、プログラムは `tstep`（`tmax` が短ければ `tmax`）で刻み、電源の角にも刻みを合わせる。`.OPTIONS ADAPTIVE_STEP=1` では LTE から刻みを選び、`tmax` まで伸ばす |
| <a id="tran-times"></a>`TSTEP`、`TSTOP`、`TSTART`、`TMAX` | `.TRAN 10u 5m 1m 2u` なら公称刻み 10 µs、終了時刻 5 ms、記録開始時刻 1 ms、最大刻み 2 µs。計算自体は時刻 0 から行う。 |

## 出力

| 用語 | 意味 |
| --- | --- |
| <a id="output-base"></a>出力の基底名（`-o`） | 指定したパスから末尾の拡張子を除き、CSV や Touchstone の名前を組み立てる基になる部分。`-o test.out` なら AC の出力は `test_ac.csv`。[波形の保存先](FAQ.ja.md#file-choice)は別に指定する。 |
| <a id="raw-file"></a>SPICE3 raw ファイル | SPICE3 と ngspice の波形のファイル。ASCII（`--raw-out`）とバイナリ（`--raw-binary-out`）がある。各[プロット](#plot)には、変数を並べたヘッダの後に、点ごとに変数 1 つにつき値が 1 つ続く |
| <a id="hdf5"></a>HDF5 | 動作点、DC スイープ、過渡解析、雑音解析の結果を実行ごとにまとめる[オプションのファイル形式](notes/hdf5-output.ja.md)（`--hdf5-out`） |
| スケールの変数 | プロットの最初の変数で、ほかの変数はこれに対して並ぶ：`time`、`frequency`、掃引する電源。control ブロックでは、`setscale` で[別のものに替えられる](REFERENCE_MANUAL.ja.md#control-ブロックでプロットとファイルを扱う) |
| <a id="print-save"></a>`.PRINT`、`.SAVE` | `.PRINT DC`、`TRAN`、`AC`、`DISTO` は、その解析の後に信号の表を表示する。`.SAVE` は動作点、DC スイープ、過渡解析、AC、周期定常解析で raw に残す信号を選ぶ。雑音解析の 2 プロットには影響しない（[ユーザーマニュアル](USER_MANUAL.ja.md#結果を保存する)） |
| <a id="probe"></a>プローブ（`.PROBE`、`--probe`） | 保存対象に加える信号の指定。`.PROBE i(R1)` は `R1` の第 1 端子に流れ込む向きの電流を記録する。今回だけなら [`--probe 'i(R1)'`](FAQ.ja.md#rc-probe) を使う。 |
| AC の CSV | AC 解析のテキストファイル `<base>_ac.csv`。周波数ごとに、各ノード電圧の実部、虚部、dB の振幅、位相を並べる |
| <a id="touchstone"></a>Touchstone のファイル | `.SP` のテキストファイル。2 ポートなら `<base>.s2p`。周波数ごとに S パラメータを並べる（[リファレンスマニュアル](REFERENCE_MANUAL.ja.md#touchstonesp)） |
| WAV の出力 | 過渡解析の結果を音声として書いたもの（`--wav-out`）。ノードごとに 1 チャンネル、±1 V が最大振幅 |
| <a id="inspect-json"></a>回路の記述（`kirimaspice.inspect/1`） | [`inspect`](FAQ.ja.md#inspect-json) が解析を実行せずに返す JSON。位置情報から素子や解析を指定した入力ファイルの行をたどれる。 |
| <a id="result-json"></a>実行結果の要約（`kirimaspice.result/1`） | [`--result`](RUN_RESULT.ja.md) が書く JSON。入力、終了コード、メッセージ、測定値を含む。波形は別のファイルに保存する。[測定値の確認方法](FAQ.ja.md#rc-measure)。 |

## デジタル・アナログ混在シミュレーション

| 用語 | 意味 |
| --- | --- |
| 協調シミュレーション | 二つのシミュレータが 1 つのシステムを一緒に解き、決めた時刻に値を交換すること。ここでは、片方が回路を解き、もう片方が SystemVerilog を動かす |
| ホスト | kirimaspice のセッションを動かすプログラム。プラグインを読み込んだ SystemVerilog シミュレータや、自分で書いたコード |
| <a id="session"></a>セッション | ホストが C か C++ のインターフェースで 1 点ずつ進める、1 回の過渡解析（[ユーザーマニュアル](USER_MANUAL.ja.md#過渡解析を別のプログラムから使う)） |
| commit、rollback | 今の点を確定することと、最後に確定した点へ、すべての素子の履歴ごと戻ること |
| <a id="bridge"></a>ブリッジ | 論理信号とノードをつなぐ `A` 素子。`dac_bridge` は 0、1、X、Z を電圧に、`adc_bridge` は電圧を 0、1、X に変える |
| VPI | IEEE 1800 の C のインターフェース。プラグインはこれを通じて、SystemVerilog シミュレータの信号を読み、駆動する |
| FST | ホストが書く波形ファイル。アナログとデジタルの信号が 1 つのファイルに入る |

## プロジェクトと進め方

| 用語 | 意味 |
| --- | --- |
| kirimasim | 姉妹プロジェクトの SystemVerilog シミュレータ。VPI ブリッジで kirimaspice の過渡解析と連携し、電圧と論理信号を同じ波形ファイルに記録できる。[デジタル・アナログ混在シミュレーション](MIXED_SIGNAL.ja.md) |
| <a id="ngspice"></a>ngspice | SPICE の方言が違うところで kirimaspice が合わせる、オープンソースの SPICE シミュレータ。参照のために、版を記録して動かすことがある（[NETLIST_CONVENTIONS](spec/NETLIST_CONVENTIONS.ja.md) では ngspice-47） |
| <a id="expected-value"></a>期待値 | テストが確かめる値。モデルの仕様、解析解、記録した参照の実行から決め、既存の期待値の変更は、独立したコミットと人の承認が必要（[AI_POLICY](spec/AI_POLICY.ja.md)） |
| <a id="known-failures"></a>既知の失敗 | `tests/known_failures.txt`：今は失敗するテストの一覧。`tools/local_ci.py` は、ほかの失敗があるときと、起動できなかったテストがあるときに失敗する |
| `local_ci.py` | `build/` で構成、ビルド、テストを行い、失敗を既知の失敗と比べ、`check_banned.py` と `check_spdx.py` を実行するスクリプト |
| `check_banned.py` | 追跡しているファイル（`--history` ではすべてのコミットの差分、メッセージ、作成者）に、ホームディレクトリのパス、noreply 以外のメールアドレス、ファウンドリの名前、バイナリのファイル、5 MB を超えるファイル、`--private` で渡した非公開の名前がないかを確かめる検査 |
| `check_spdx.py` | プロジェクト自身のコードのファイルが、著作権の行と SPDX のライセンスの行で始まっているかを確かめる検査 |
| `Assisted-by`、`Approved-by`、`Reviewed-by` | コミットのトレーラー。それぞれ、AI のツールが手伝った、人が仕様か期待値を承認した、push の前に人がコミットを読んだ、を表す（[AI_POLICY](spec/AI_POLICY.ja.md)） |
| クリーンルーム | GPL と LGPL のコードを読まず、移植もしないという決まり。KLU と BTF は公開 API を通じてだけ使う |
