# 電子回路シミュレーションの歴史

[English](CIRCUIT_SIMULATION_HISTORY.md) · [文書の案内](README.ja.md) · [プロジェクトの README](../README.ja.md)

抵抗とコンデンサが一つずつなら、放電波形は紙の上で求められます。では、トランジスタを一つ加えたらどうでしょう。
配線を変えるたびに方程式を立て直し、電圧に応じて変わる電流を求め、速い過渡現象と遅い充放電を一緒に追う必要があります。
この仕事のどこまでをプログラムに任せられるか。そこから回路シミュレータの歴史をたどります。

**SPICE と Spectre の関係を先に知りたい方へ。** Berkeley には、汎用の IC 解析を目指した SPICE と、
マイクロ波回路の定常応答を研究した Spectre という二つの開発の流れがあります。
Cadence の Spectre には、後者からつながる開発の経緯と、SPICE の数値解法を新たに実装した経緯の両方があります。
[開発者 Ken Kundert の回想（第 1 章 1.1 節）][chapter]が両者の接点を説明しています。

次の年表で、この文書で扱う主な出来事を見渡せます。出典は各節にあります。

![1950～2020 年の年表。SPICE 以前、Berkeley の SPICE、Spectre、数値解法、商用化と標準化、公開ソフトウェアの六つの段に分かれる。Berkeley では CANCER、SPICE、SPICE2、SPICE3 が 1969～1989 年に続き、Spectre は 1986 年の論文から 2019 年の Spectre X まで続く。](figures/history-overview.ja.svg)

[SPICE 以前](#early) · [Berkeley の年表](#berkeley) · [回路方程式と Gear 法](#gear) ·
[Spectre の系譜](#spectre) · [商用化とその後](#industry) · [参考図書と論文](#reading)

<a id="early"></a>

## 方程式を解く機械から、回路を入力できるプログラムへ

1950 年代初めには、リレー式計算機で線形回路の正弦波定常状態を表す連立方程式を解く研究がありました。
設計者は部品定数を変えながら応答を繰り返し求め、寄生成分が設計に与える影響も調べられるようになります。
当時の課題を広く知るには、Donald O. Pederson の [1984 年の歴史論文][pederson]が手掛かりになります。

1960 年代には IBM の ECAP や SCEPTRE など、回路の接続や素子を入力して解析するプログラムが登場します。
ここでいう SCEPTRE は、後に Berkeley で開発される [Spectre](#spectre) とは別のプログラムです。
Berkeley ではトランジスタの直流バイアスを求める BIAS などが開発されました。
例えばダイオードを含む回路では、仮の電圧から電流とその傾きを求め、線形化した回路を解いて電圧を更新します。
この反復で動作点を探すのがニュートン法です。[Pederson の回顧][pederson] · [kirimaspice でダイオードの反復を追う](SOLVER_ALGORITHMS.ja.md#ダイオードを加えるとニュートン法が必要になる)

もう一つの転機は、半導体素子のモデルをプログラムに組み込んだことです。
利用者はトランジスタの計算ルーチンを自分で書く手間を省き、素子名、接続先、モデルのパラメーターで回路を表現できます。
[Laurence W. Nagel の回想][nagel]には、BIAS、SLIC、TIME に続いて開発された CANCER が、
こうしたモデル、疎行列の計算、陰的な時間積分を取り入れた経緯が記されています。

<a id="berkeley"></a>

## Berkeley で SPICE が生まれたのはいつか

**1971 年は限られた利用者への配布、1972 年は一般公開、1973 年は初の学会発表**です。
この区別は [Nagel の回想][nagel]、[2023 年の 50 周年講演の要旨][fifty]、
T. M. Kelessoglou の [UCB/ERL M90/112 付録 A（本文 103～104 ページ）][history]を照合すると分かります。

![1971 年秋の限定配布、1972 年 5 月の一般公開、1973 年 4 月の初の学会発表を、1969～1990 年の時間軸の上で示す。その下に CANCER、SPICE、SPICE2、SPICE3 の期間が階段状に並ぶ。](figures/history-berkeley.ja.svg)

それぞれの経緯と出典は次のとおりです。

| 時期 | 開発と公開の経緯 |
| --- | --- |
| 1969～1970 年度 | Ronald A. Rohrer の授業で学生たちが CANCER を開発。直流・交流解析に続き、1970 年秋までに Nagel が非線形過渡解析を加えた。[Nagel と Rohrer の論文（1971 年）][cancer] |
| 1971 年 | Nagel が Donald O. Pederson の指導のもとで SPICE の開発を始め、秋には限られた利用者に配布した。[開発者の回想][nagel] |
| 1972 年 5 月 | Berkeley の[公開履歴][history]による SPICE の初の一般公開。ソースを入手して各地で移植・拡張できたことが普及を支えた。[Kundert の回顧][chapter] |
| 1973 年 4 月 | 4 月 12 日に Pederson が [Midwest Symposium on Circuit Theory で発表][nagel]。同月、Nagel と Pederson が [UCB/ERL M382][spice1] で SPICE の内容を報告。正式名称は *Simulation Program with Integrated Circuit Emphasis*。ダイオード、BJT、JFET、MOSFET のモデルを収録した。 |
| 1975 年 | 5 月に Nagel の [SPICE2 報告書 M520][spice2]、7 月に SPICE2A.1。回路をどの方程式で表し、どう反復し、どこで時間刻みを変えるかが研究の対象になった。[公開履歴][history] |
| 1980～1983 年 | VAX 上の Unix 向けの 2F、電源を段階的に立ち上げる手法を取り入れた 2G.0 を経て、1983 年に FORTRAN 版最後の公開版 2G.6 に到達。Ellis Cohen らが 2 系の改良を進めた。[公開履歴][history] · [Nagel の回想][nagel] |
| 1983～1989 年 | 1983 年 12 月に Thomas Quarles が RATFOR で SPICE3 を試作。その後 C 言語で構造を整理し、素子や解析を追加しやすくした。Quarles が中核、Wayne Christopher が対話処理・後処理の Nutmeg を担当。1985 年 3 月に 3a1、1989 年 4 月に 3c1 を公開した。[公開履歴][history] · [SPICE3 実装ガイド M89/44][spice3] |

SPICE が各地に広まると、同じ基本記法から派生した入力でも、モデルの指定や制御コマンドに違いが生まれました。
いま回路を移植するときも、入力ファイルが読めること、同じ素子モデルを選んでいること、同じ解析条件であることを個別に確かめます。
[ngspice からの移行](PORTING.ja.md)に具体例があります。

<a id="gear"></a>

## 行列の作り方と時間の進め方

回路方程式の立て方と時間積分の研究には、Berkeley で CANCER や SPICE が開発された時期と重なるものが多くあります。

![1950～1977 年の年表。時間積分は 1952 年の BDF の先行研究、1967 年と 1971 年の Gear の研究、1970 年の Shichman の論文。回路方程式は 1971 年の疎タブロー法、1973 年の ASTAP、1975 年の修正節点解析。下の段に CANCER、SPICE、SPICE2 の期間がある。](figures/history-methods.ja.svg)

### 電圧源の電流を未知数に加える理由

抵抗なら両端の電圧から電流が決まります。理想電圧源は両端の電圧差を指定しますが、流れる電流は周囲の回路で決まります。
そこで、電圧源の電流も未知数に加え、指定された電圧差を方程式にします。
これが修正節点解析（MNA）を理解する出発点です。隣り合う素子だけが同じ方程式に寄与することが多いため、
行列の大部分はゼロになり、非ゼロの位置を利用する疎行列の解法が重要になります。

1971 年の [Hachtel、Brayton、Gustavson の疎タブロー法][tableau]は枝電圧・枝電流と接続関係を明示的に扱います。
IBM の [ASTAP の論文（1973 年）][astap]と、[Ho、Ruehli、Brennan の MNA 論文（1975 年）][mna]を読むと、
どの変数を残し、どれを消去するかという設計の違いが見えてきます。
[Nagel の M520、3.7 節][mna520]から、[kirimaspice の三つの方程式](SOLVER_ALGORITHMS.ja.md#回路を三つの方程式にする)へ進むと、回路図と行列の各行が対応します。

### Gear 法が回路解析に登場する理由

コンデンサの電流には電圧の時間微分が現れ、理想電圧源の式は各時刻の電圧を直接拘束します。
このように微分式と代数的な拘束が共存する系を**微分代数方程式（DAE）**と呼びます。
一方、急速に減衰する成分があるため、ゆっくりした変化を追う間も数値安定性のために極端に短い刻みが必要になる性質を**硬さ（stiffness、剛性）**と呼びます。
DAE は方程式の形、硬さは時間積分で生じる難しさを表します。[Gear の DAE 論文][geardae] · [硬い問題の多段法][hairer]

後退差分公式（BDF、backward differentiation formula）には [Curtiss と Hirschfelder の 1952 年の先行研究][curtiss]があります。
C. William Gear は[多段法の研究][gear67]や[自動積分の研究][gearauto]を進め、1971 年に[初期値問題の専門書][gearbook]を刊行しました。
Nagel は [M520 の 6.11 節（186 ページ）][gear2sec]で、2 次の Gear 法を回路シミュレータに適用した最初の報告として、[Shichman の 1970 年の論文][shichman]を挙げています。
Gear 自身が後年に書いた [BDF の解説][bdf]も、名称の由来を理解する助けになります。

例えばコンデンサの電圧を $v$、一定の時間刻みを $h$ とすると、[2 次の BDF（M520、表 6.1）][tab61] で電流を次のように近似できます。

$$
i_{n+1} \approx C\,\frac{3v_{n+1}-4v_n+v_{n-1}}{2h}.
$$

未知の電圧に掛かる係数 $3C/(2h)$ を行列へ、既知の過去 2 点の寄与を右辺へ移せます。
ここで時間積分と回路方程式がつながります。最初のステップには履歴が足りず、可変刻みでは係数も変わります。
[係数の導出](SOLVER_ALGORITHMS.ja.md#bdfの係数はどこから来るか) · [積分法の選択](TRANSIENT_ANALYSIS.ja.md#積分法)

### 放電回路で確かめる

[放電の例](../examples/rc_discharge.sp)は 1 µF のコンデンサを 1 V から 1 kΩ で放電させます。
時定数は 1 ms です。リポジトリのルートから実行し、raw ファイルの最後の `v(out)` を読みます。

```sh
build/kirimaspice --set METHOD=trap --raw-out trap.raw examples/rc_discharge.sp
build/kirimaspice --set METHOD=gear2 --raw-out gear2.raw examples/rc_discharge.sp
```

1 ms 後の解析解は $e^{-1}$ V、約 0.367879 V です。各コマンドに `--set TSTEP=5u` を加えると刻みを半分にできます。
表は最後の電圧と、丸める前の解析解との差の絶対値です（kirimaspice `957ba07a`、macOS arm64、GCC 16.2.0）。
刻みを半分にすると、どちらの誤差も約 4 分の 1 になります。

| 刻み | 台形則 | 絶対誤差 | Gear 2 | 絶対誤差 |
| ---: | ---: | ---: | ---: | ---: |
| 10 µs | 0.367895 V | 15.24 µV | 0.367913 V | 33.82 µV |
| 5 µs | 0.367883 V | 3.82 µV | 0.367888 V | 8.44 µV |

では、時定数が大きく異なる回路ではどうでしょう。時定数 $\tau$ が刻み $h$ よりずっと短い成分は、実際には 1 ステップの間にほぼ消えます。
台形則でこの成分に掛かる倍率 $(2\tau-h)/(2\tau+h)$ は $-1$ に近づくため、符号を交互に変えながら数値的な振動が残ります。
Gear 2 ではこの速い成分が強く減衰します。これが硬い問題で Gear 2 が選ばれる理由の一つです。
必要な波形まで減衰していないかは、刻みを変えて確かめます。詳しくは[剛性と数値安定性](SOLVER_ALGORITHMS.ja.md#剛性と数値安定性)を参照してください。

<a id="spectre"></a>

## SPICE と Spectre はどうつながるか

次の図では、実線がプログラムや研究の発展、破線が解法の継承を表します。
ソースコードの共有範囲や入力ファイルの互換性は、この図の対象外です。

![CANCER、Berkeley SPICE、SPICE2、SPICE3、ngspice が実線の矢印で順につながる。高調波バランス法の Berkeley Spectre からは HP MNS と Cadence Spectre へ、Cadence Spectre からは SpectreRF へ実線が延びる。SPICE2 から Cadence Spectre への破線は、新たに実装した SPICE 系の数値解法を表す。](figures/history-lineage.ja.svg)

### 同じ大学で生まれた二つの問い

スイッチを入れた直後から波形を追うのが過渡解析です。一方、ミキサーのような非線形回路では、
入力周波数を組み合わせたときにどの周波数成分が定常的に現れるかを知りたいことがあります。
例えば 1 GHz と 999 MHz の正弦波の積からは、差の 1 MHz と和の 1.999 GHz が生じます。
差周波の 1 周期を時間領域で追う間に、速い方の信号は 1,000 周期も進みます。

**高調波バランス法**は、定常波形を表す周波数成分の係数を未知数にして、各成分で回路方程式が成り立つようにします。
この方法では、非線形性によって生じる周波数混合を扱えます。通常の小信号 AC 解析では、一定の動作点のまわりで回路を線形化します。
[Kundert と Alberto Sangiovanni-Vincentelli の 1986 年の論文][hb]と
[Kundert の 1989 年の博士研究 M89/63][kthesis]は、この研究と Berkeley の Spectre をたどる資料です。

### Berkeley Spectre、HP MNS、Cadence Spectre

[Kundert 自身の説明（1.1 節、2～3 ページ）][chapter]によると、研究用 Spectre は
Hewlett-Packard では Microwave Nonlinear Simulator（MNS）へ、Cadence では過渡解析を中心とする Spectre へ発展しました。
Kundert は Cadence で標準的な SPICE の数値解法を選び直し、新たに実装したと説明しています。
このため Cadence Spectre を「Berkeley SPICE3 の次の版」として並べると、マイクロ波研究からの経緯と再実装の両方を見落とします。
[Computer History Museum の人物紹介][chm]では、Kundert が 1989 年から 2005 年まで Cadence に在籍し、Spectre 系製品の開発を率いたことも確認できます。

### 定常状態を時間領域で直接探す方法

周期が $T$ の駆動回路なら、初期状態 $x$ から 1 周期進めた状態を $F_T(x)$ として、$F_T(x)-x=0$ を解くこともできます。
これがシューティング法です。高調波バランス法が周波数成分を未知数にするのに対し、こちらは周期の始点の状態を調整します。
[Telichevesky、Kundert、White の 1995 年の論文][krylov]は、大規模な定常解析に Krylov 部分空間法を導入した研究です。
[Kundert の講演資料][rftalk]では SpectreRF のリリースを 1996 年としています。
実際の解析目的から読み進めるには、[1999 年の RF シミュレーション解説][rf]が役立ちます。

kirimaspice で上の条件を観察できるのは、周期が既知の駆動回路に対する [`.PSS`](PERIODIC_ANALYSIS.ja.md) です。
[RC 回路](../examples/periodic_rc.sp)で[最初の周期と定常状態の周期を図で比べる](PERIODIC_ANALYSIS.ja.md#first-period)と、電源投入直後からの波形を追う問題と、
繰り返す状態を求める問題の違いが分かります。ここで確認するのは、RF 解析の基礎になる周期条件です。

<a id="industry"></a>

## 商用化で広がった設計の用途

大学で配布されたプログラムに、設計現場ごとに違う要求が加わりました。
以下は公開された開発史、標準化の記録、製品発表に基づく出来事です。

| 時期 | 何を設計するために、何が必要になったか |
| --- | --- |
| 1980 年代の HSPICE | Meta-Software が Berkeley の SPICE を基に商用化。後に Synopsys が引き継いだ。トランジスタ回路の検証に加え、標準セルの負荷や入力の立ち上がりを変えて遅延などを求め、デジタル設計用のライブラリを作る用途に広がった。[Synopsys の開発史][hspice] |
| 1980 年代の PSpice | MicroSim がパーソナルコンピュータ向けに展開。回路図を入力し、解析し、波形を見る作業を設計者の机上で繰り返す流れを広げた。MicroSim は OrCAD と合併し、OrCAD は後に Cadence が買収した。[ROHM の解説][pspice] |
| 1990 年代の RF 設計 | ミキサーなどの定常応答や、周期的に変化する動作状態に対する微小信号の応答が設計課題になった。SpectreRF はこの流れに位置する。[Kundert の解説][rf] |
| 1996 年のモデル標準化 | SEMATECH が Berkeley の MOSFET モデル BSIM3v3 を業界標準に採用。回路方程式を解くプログラム、素子の方程式、その製造プロセスに合わせたパラメーターはそれぞれ別の役割を持つ。[Berkeley BSIM グループ][bsim] |
| 1999～2000 年代の大規模回路 | Nassda は 1999 年 7 月に HSIM を公開。大規模なメモリやチップ全体をトランジスタレベルで扱う要求が FastSPICE と呼ばれる高速回路シミュレータの開発の背景にある。Synopsys の 2007 年の Discovery AMS 発表には HSIM、NanoSim、デジタル検証環境との連携が登場する。[Nassda の年次報告書][hsim] · [Synopsys の発表][ams] |
| 2019 年の並列化 | Cadence が大規模並列回路シミュレータ Spectre X を発表。大きなアナログ回路の一つの解析を分担する場合と、独立した多数の設計条件を並行して実行する場合では、並列化の課題が異なる。[Cadence の 2019 年第 2 四半期発表][spectrex] |

標準化も複数の方向に進みました。**BSIM** は素子の特性を数式で表すコンパクトモデル、
**Verilog-A** はアナログモデルを記述する言語、**OSDI** はコンパイル済みモデルをシミュレータと接続するためのインターフェースです。
[Accellera の Verilog-AMS 規格一覧][verilog]と、kirimaspice で実験的に対応する [OSDI 0.5 の分圧回路](notes/verilog-a-osdi-plan.ja.md#run)を参照してください。

### 公開ソフトウェアで続く二つの流れ

[ngspice][ng] は Spice3f5、XSPICE、CIDER を基に発展しました。
一方、Sandia が 1999 年から開発する [Xyce][xyce] は大規模並列計算を目指して独自に開発された SPICE 互換シミュレータです。
「コードの由来」「入力の方言」「組み込むモデル」「使っている数値解法」を分けて見ると、SPICE という名前が指す範囲を整理できます。
kirimaspice については [ネットリストの決まり](spec/NETLIST_CONVENTIONS.ja.md)、[素子モデル](DEVICE_MODELS.ja.md)、[ソルバー](SOLVER_ALGORITHMS.ja.md)がそれぞれの入口です。

<a id="reading"></a>

## 参考図書と論文

歴史なら Pederson、時間積分なら Gear と Nagel、RF 解析なら Kundert から読み始められます。リンク先は出版社の書誌、DOI、大学の資料などです。全文の閲覧に図書館などの契約が必要な場合があります。

<a id="books"></a>

### 参考図書 6 冊と読みどころ

- C. William Gear, *[Numerical Initial Value Problems in Ordinary Differential Equations][gearbook]*. Prentice-Hall, 1971. ISBN 0-13-626606-1.
  多段法の安定性、刻み幅と次数の選び方を読み、[M520 の 6.10～6.11 節][spice2pdf]で回路解析への応用を追う。
- Andrei Vladimirescu, *[The SPICE Book][vlad]*. Wiley, 1994.
  回路をどう入力し、何を求めるためにどの解析を指定するかを設計者の視点から学ぶ。
- Kenneth S. Kundert, *[The Designer’s Guide to SPICE and Spectre][guide]*. Kluwer, 1995 (初版).
  まず[第 1 章 1.1 節][chapter]で開発史を読み、シミュレーション中に生じる数値計算の問題へ進む。
- Farid N. Najm, *[Circuit Simulation][najm]*. Wiley, 2010.
  回路方程式の立て方から線形・非線形方程式の解法、過渡解析までを通して学ぶ。疎行列の計算は 3.5 節。
- Ernst Hairer and Gerhard Wanner, *[Solving Ordinary Differential Equations II: Stiff and Differential-Algebraic Problems][hairer]*. 2nd ed., Springer, 1996.
  第 V 章で硬い問題に多段法を使う際の安定性を調べ、さらに DAE の扱いへ進む。
- Kenneth S. Kundert, Jacob K. White and Alberto Sangiovanni-Vincentelli, *[Steady-State Methods for Simulating Analog and Microwave Circuits][ssbook]*. Kluwer, 1990.
  時間領域と周波数領域の定常解析で、未知数と収束条件がどう変わるかを読み比べる。

<a id="papers"></a>

### 主要論文と技術報告

#### 開発史、回路方程式と疎行列

- D. O. Pederson, [A Historical Review of Circuit Simulation][pederson]. IEEE Trans. Circuits Syst. 31, 103–111 (1984).
  SPICE 以前のプログラムと当時の設計課題を概観する。
- L. W. Nagel and R. A. Rohrer, [Computer Analysis of Nonlinear Circuits, Excluding Radiation (CANCER)][cancer]. IEEE J. Solid-State Circuits 6, 166–182 (1971).
  [1973 年の SPICE 報告書][spice1]と解析の種類や素子モデルを読み比べる。
- L. W. Nagel, [SPICE2: A Computer Program to Simulate Semiconductor Circuits][spice2]. UC Berkeley, ERL-M520 (1975).
  定式化を扱う 3.7 節と、時間積分を扱う第 6 章を読む。次の世代は [SPICE3 実装ガイド][spice3]へ。
- C.-W. Ho, A. E. Ruehli and P. A. Brennan, [The Modified Nodal Approach to Network Analysis][mna]. IEEE Trans. Circuits Syst. 22, 504–509 (1975).
  節点電圧に加えてどの枝電流を未知数として残すのかを追う。
- T. A. Davis and E. Palamadai Natarajan, [Algorithm 907: KLU, A Direct Sparse Solver for Circuit Simulation Problems][klu]. ACM Trans. Math. Softw. 37(3) (2010).
  回路行列の構造と疎行列の分解法の選択を結び付ける。

#### 硬い方程式、自動積分と DAE

- C. F. Curtiss and J. O. Hirschfelder, [Integration of Stiff Equations][curtiss]. PNAS 38, 235–243 (1952).
  [Gear による 2007 年の解説][bdf]と合わせて BDF の初期の歴史をたどる。
- C. W. Gear, [The Numerical Integration of Ordinary Differential Equations][gear67]. Math. Comp. 21, 146–156 (1967).
  多段法が必要とする過去の解の情報をどのように表すかを学ぶ。
- H. Shichman, [Integration System of a Nonlinear Transient Network-Analysis Program][shichman]. IEEE Trans. Circuit Theory 17, 378–386 (1970).
  非線形回路の解析に数値積分と刻み幅の制御をどう組み込むかを読む。
- C. W. Gear, [The Automatic Integration of Ordinary Differential Equations][gearauto]. Commun. ACM 14, 176–179 (1971).
  自動積分プログラムが刻み幅と次数を決める過程を追う。
- C. W. Gear, [Simultaneous Numerical Solution of Differential-Algebraic Equations][geardae]. IEEE Trans. Circuit Theory 18, 89–95 (1971).
  微分式と代数的な拘束を同時に解く方法を調べる。

#### 定常解析と高周波回路

- K. S. Kundert and A. Sangiovanni-Vincentelli, [Simulation of Nonlinear Circuits in the Frequency Domain][hb]. IEEE Trans. CAD 5, 521–535 (1986).
  周波数領域で非線形の連立方程式を組み立てる過程を追う。
- R. Telichevesky, K. S. Kundert and J. K. White, [Efficient Steady-State Analysis Based on Matrix-Free Krylov-Subspace Methods][krylov]. DAC, 480–484 (1995).
  1 周期にわたる感度行列全体を作らずに反復を進める工夫を読む。
- K. S. Kundert, [Introduction to RF Simulation and Its Application][rf]. IEEE J. Solid-State Circuits 34, 1298–1319 (1999).
  ミキサーでの周波数変換など、設計課題から解析法を選ぶ。

[pederson]: https://doi.org/10.1109/TCS.1984.1085422
[nagel]: https://www.omega-enterprises.net/The%20Origins%20of%20SPICE.html
[fifty]: https://resourcecenter.cas.ieee.org/conferences/mwscas-2023/cas2023mwscas0010
[cancer]: https://doi.org/10.1109/JSSC.1971.1050166
[history]: https://digicoll.lib.berkeley.edu/nanna/record/137677/files/ERL-90-112.pdf?registerDownload=1&version=1&withMetadata=0&withWatermark=0#page=115
[spice1]: https://www2.eecs.berkeley.edu/Pubs/TechRpts/1973/22871.html
[spice2]: https://www2.eecs.berkeley.edu/Pubs/TechRpts/1975/9602.html
[mna520]: https://www2.eecs.berkeley.edu/Pubs/TechRpts/1975/ERL-520.pdf#page=75
[spice2pdf]: https://www2.eecs.berkeley.edu/Pubs/TechRpts/1975/ERL-520.pdf#page=193
[tab61]: https://www2.eecs.berkeley.edu/Pubs/TechRpts/1975/ERL-520.pdf#page=197
[gear2sec]: https://www2.eecs.berkeley.edu/Pubs/TechRpts/1975/ERL-520.pdf#page=199
[spice3]: https://www2.eecs.berkeley.edu/Pubs/TechRpts/1989/1218.html
[tableau]: https://doi.org/10.1109/TCT.1971.1083223
[astap]: https://doi.org/10.1109/TCT.1973.1083755
[mna]: https://doi.org/10.1109/TCS.1975.1084079
[curtiss]: https://doi.org/10.1073/pnas.38.3.235
[bdf]: https://doi.org/10.4249/scholarpedia.3162
[gear67]: https://doi.org/10.1090/S0025-5718-1967-0225494-5
[gearbook]: https://books.google.com/books?id=e9QQAQAAIAAJ
[gearauto]: https://doi.org/10.1145/362566.362571
[geardae]: https://doi.org/10.1109/TCT.1971.1083221
[shichman]: https://doi.org/10.1109/TCT.1970.1083133
[hairer]: https://doi.org/10.1007/978-3-642-05221-7
[klu]: https://doi.org/10.1145/1824801.1824814
[hb]: https://doi.org/10.1109/TCAD.1986.1270223
[kthesis]: https://www2.eecs.berkeley.edu/Pubs/TechRpts/1989/1243.html
[ssbook]: https://doi.org/10.1007/978-1-4757-2081-5
[guide]: https://doi.org/10.1007/b101824
[chapter]: https://designers-guide.org/analysis/dg-spice/ch1.pdf
[chm]: https://computerhistory.org/profile/ken-kundert/
[krylov]: https://doi.org/10.1145/217474.217574
[rf]: https://doi.org/10.1109/4.782091
[rftalk]: https://kenkundert.com/docs/rfic05-handout.pdf#page=1
[hspice]: https://www.synopsys.com/blogs/chip-design/celebrating-40-years-of-hspice.html
[pspice]: https://techweb.rohm.com/product/circuit-design/simulation/7688/
[bsim]: https://bsim.berkeley.edu/models/bsim3/
[hsim]: https://www.sec.gov/Archives/edgar/data/1157624/000101287002004740/d10k.htm
[ams]: https://news.synopsys.com/home?item=122789
[spectrex]: https://www.sec.gov/Archives/edgar/data/813672/000081367219000020/cdns7222019ex9901.htm
[verilog]: https://www.accellera.org/downloads/standards/v-ams
[ng]: https://ngspice.sourceforge.io/presentation.html
[xyce]: https://xyce.sandia.gov/about-xyce/
[vlad]: https://www.wiley.com/en-gb/the-spice-book-p-9780471609261
[najm]: https://doi.org/10.1002/9780470561218
