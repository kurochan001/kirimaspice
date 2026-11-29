# 既知の問題

[English](KNOWN_ISSUES.md) · この文書は英語版を正とします。日本語版はその訳で、両者が食い違う場合は英語版に従います。

この一覧には、測ったこと、またはコードで読んだことだけを載せています。特に書いていない限り、
測定は 2026-11-14 に、macOS 27.2（arm64）、GCC 16.2.0、CMake 4.4.4、SuiteSparse 7.6.1 で行いました。

## テスト

`6b334da` の macOS では 1505 件すべてが合格しました。`ManufacturerModels.*` と
`BJTModelTest.SimpleCommonEmitter` の計 6 件は、[tests/models](tests/models) にあるダイオードと
NPN のテスト用モデルカードを使います。既知の失敗の一覧に登録されたテストはありません。

| 比較テスト | 状態 | 参照 |
| --- | --- | --- |
| BSIM4 の温度の参照（1 件） | 実行 | ngspice-45.2 の参照をリポジトリに置いた |
| BSIM4 の VDSAT 分岐（1 件） | 実行 | ngspice-45.2 で参照を確認した |
| BSIM4 の 3 段インバータの過渡解析（1 件） | 実行 | ngspice-47 の参照波形を同梱 |
| ngspice を実行する比較 | 環境による | ngspice があるときに実行 |

- `CMOS_Inverter.DCTransferCharacteristic_HighInput` は、以前は出力電圧が 0 V 以上であることを
  確かめ、arm64 で -4.1e-25 V を得ていました。これは厳密解 0 V の丸め誤差なので、下限を
  -1e-12 V まで許すようにしました。
- `validation/` と `tests/validation/` の参照データの大部分は、作った ngspice の版が記録されていません。
  版が分かっている例には、ngspice-45.2 で作った `validation/mosfet_2stage_amplifier_ac_ngspice.csv` と、
  下記のインバータの参照波形があります。
  `validation/` を読む比較のテスト 20 件は、データの探索先を直すまでスキップされていました。
  それ以後は Linux（x86-64）の clang 20.1.8 と GCC 15.2.0 で実行し、CI run 44613253295 では
  GCC 13.3.0 と clang 18.1.3 でもすべて合格しました。ほかの環境は未確認です。
  AC 参照の CSV を書くデッキは `validation/` にあります。`validation/diode_ac_ngspice.csv` と
  `validation/resistor_mesh_*_dc.csv` を書くデッキはリポジトリにないため、これらの作られ方は
  未確認です。
- `BSIM4TemperatureValidationTest.TemperatureSweepValidation` は、
  `scripts/bench/generate_bsim4_temperature_refs.py` が ngspice-45.2 で生成した
  `tests/validation/bsim4_temperature_refs.json` を読みます。Linux（x86-64）では、実装はこの参照に
  平均 0.09%（Vth）、1.99%（Ids）、1.66%（Vdsat）で一致し、最悪の点は 0.65%、2.41%、2.44% です。
- `BSIM4ComprehensiveTest.NgspiceComparison` は `ngspice` を実行し、ngspice が入っていなければ
  スキップされます。macOS で Homebrew の ngspice-47 を入れると、実行して合格します。
- `BSIM4ComprehensiveTest.VdsatBranchSelection` は、`validation/bsim4_vdsat_branch.cir` の
  参照を読みます。ngspice-45.2 では、このデッキは id = 2.1016 A、vdsat = 0.8418 V を与え、
  テストは保存した値から 0.08% と 0.45% の差で合格します。
- `BSIM4Transient.InverterChain_MatchesNgspiceReference` と参照データの生成スクリプトは、
  [同じ回路](validation/bsim4_inv_chain.cir) を Gear 法、1 ps 刻みで 10 ns まで解析します。
  `6b334da` の macOS での ngspice-47 との最大絶対電圧誤差は、n1 が 2.51 mV、n2 が 2.07 mV、
  n3 が 2.39 mV でした。許容値は各ノードとも 50 mV です。
- コミット `02261a2` の macOS では、CTest のテストは 1188 件でした。1158 件が合格、22 件がスキップ
  （当時はデータを別のディレクトリで探していた比較のテスト 20 件、`TemperatureSweepValidation`、
  `VdsatBranchSelection`）、7 件が失敗、1 件が無効でした。
- **時間刻みと LTE のテストの約 34 件は、動かない回路を確かめています。** `test_predictor_corrector_lte`、
  `test_trapezoidal_variable_step`、`test_multistage_rc`、`test_lte_tolerance`、
  `test_initial_timestep_control` のテストは、`UIC` なしで DC 電源の動作点から始まるので、回路は静止した
  ままで、LTE のコードが何をしても確認は成り立ちます（`63ce9a6` でテストを読みました）。
- **失敗しえないテストや、確かめることの少ないテストがあります**（`63ce9a6` で読みました）。VDMOS の
  `LinearRegion` と `SaturationRegion` は電源が固定するノードを読み、MESFET のドレイン電流の値を確かめるのは
  `LEVEL=2` のもの（`MesfetStatz`）だけで、伝送線路のテストの「ngspice validation」の参照は DC の値です。`bsim4_dc_smoke` は Id が有限で
  あることだけを確かめ、`BSIM4NgspiceCompareTest.IdsVsNgspice_T27C` は誤差 100 % まで合格し（コメントは
  30 % と書いています）、DVT0、DVT1、ETA0、K3 を BSIM4 の既定値でない 0 にしています。BJT の検証の
  プログラムのいくつかは名前と違う領域を確かめるか、5〜21 % を許します。レベル 3 の「Meyer」容量の
  テストは、どのスタンプも使わない補助関数から、線形領域で Cgs = Cgd = 2/3 Cox W L を期待します。

## ネットリストの入力

[ユーザーマニュアル](docs/USER_MANUAL.ja.md)と[リファレンスマニュアル](docs/REFERENCE_MANUAL.ja.md)を
書くときに、コミット `91af284` からビルドしたプログラムを動かして見つけたものです。この節で SPICE と
ngspice について書いていることは、それぞれのマニュアルによります。ngspice との 5 つの違い（倍率、AC 解析の
入力、電源の電流、入れ子の `.DC`、`gnd`）は、ngspice-47 を動かして確かめ、
[NETLIST_CONVENTIONS.md](docs/spec/NETLIST_CONVENTIONS.ja.md) のとおり ngspice に合わせてなくしました。
その文書には、そこで決めていない違いも挙げてあります。

- **評価に失敗した `B` の式は 0 になり、評価のたびにエラーのメッセージを出して、実行は続きます。** 行を読むときに、
  `TIME` を 0、すべての電圧と電流を 0 として一度評価して確かめるので、これが残るのは、その評価が届かない失敗
  （そのときに通らない `? :` の分岐にある、失敗する `.FUNC` など）だけです。
- **`B` の式の `I(<名前>)` が指せるのは、その `B` 電源と同じ範囲（最上位、または同じサブサーキット）の素子だけです。**
  サブサーキットのインスタンスの中の素子を、その外から指すことはできません（`I(X1.R1)` はエラーです）。ngspice-45.2 が
  そこでどうするかは確かめていません（そのような素子を指すネットリストを実行すれば分かります）。プローブのノードは
  ngspice-45.2 と同じ `<ノード>_vmeas_<k>` で、`<k>` はその範囲でプローブを入れた素子を、式が指した順に数えます。
  ngspice-45.2 が同じ順に番号を付けるかは確かめていません（2026-11-28 の実行では、2 つのプローブが同じノードに
  ありました）。
- **ダイオードが読むのは `IS`、`N`、`CJO`、`VJ`、`M`、`RS`、`TT`、`BV`、`IBV`、`FC`、`XTI`、`EG`、`TNOM`、`KF`、`AF`
  だけで、ほかは警告で名指しします。バイポーラトランジスタは `CJS`、`XTF`、`VTF`、`ITF`、`PTF`、`XCJC` を
  読みません。レベル 1 の MOSFET には、キャパシタンスとバルクの接合がありません。**
  これらのデバイスと MOSFET の各レベルのカードのほかのパラメーターは、警告で名指しします（[リファレンスマニュアル](docs/REFERENCE_MANUAL.ja.md#モデル)）。
  その中には、レベル 1 の MOSFET の `TNOM`（27 °C を使います）があります（2026-11-21 に `21bb991` で実行）。
  `.OPTIONS TNOM` は、ngspice-45.2 では `TNOM` を書いていないカードの `TNOM` になりますが（2026-11-29 に実行）、
  ここでは読まず、警告で名指しします。使うのはカード自身の `TNOM` だけです。
  カードに `XTI`、`EG`、`TNOM` があるときのダイオードの電流は、ngspice-45.2 と最大 6·10<sup>−6</sup> 違います。
  そのうち 5.5·10<sup>−6</sup> は 27 °C の熱電圧の差です。手計算では、kirimaspice が使う 2019 年の k と q の値で
  このプログラムの電流に、2014 年の値で ngspice-45.2 の電流になります。
  ダイオードの `FC` は、負の値も含めて ngspice-45.2 と同じに扱いますが、1 以上はここではエラーです。
  ngspice-45.2 はそのカードを受け付け、VJ より上で容量が値を持ちません（NaN。2026-11-29 に実行）。
  ダイオードの負の `KF` は、警告で名指しして使いません。ngspice-45.2 は受け付け、フリッカーノイズと
  スペクトルが NaN になります（2026-11-29 に実行）。
  レベル 3 は `LAMBDA`、`RS`、`RD`、`CJ`、`CJSW`、`MJSW` を警告なしに受け付けますが、使いません。
- **バイポーラトランジスタは、NPN と PNP に共通のデバイスで Gummel–Poon の電流を扱いますが、寄生成分に
  制限があります。** 電流とその解析的な微分は `BJT::evaluate` で一緒に求めます。順方向能動、飽和、
  逆方向能動、高注入での電流は、ngspice-47 と相対誤差 2e-5 以内で一致します（2026-11-15 に実行。
  `tests/unit/test_bjt_gummel_poon.cpp`）。ベース電流に入る GMIN の分は ngspice-45.2 と違います。パラメーターの
  ないカードで V<sub>BE</sub> = 0.6 V、V<sub>CE</sub> = 1 V のとき、ngspice-45.2 ではベース電流が GMIN × 0.2 V、
  コレクタ電流が GMIN × 1.4 V 増えます（2026-11-29 に実行。`.OPTIONS GMIN` を 1e-12 から 1e-10 まで変更）。
  kirimaspice では GMIN × (0.6 V/BF − 0.4 V/BR) と GMIN × 1.4 V が入っています。これは式と既定の GMIN での
  手計算によるもので、GMIN を変えた実行で確かめたものではありません。既定の GMIN でのベース電流は、ここでは
  1.187147532e-08 A、ngspice-45.2 では 1.187216280e-08 A で、6·10<sup>−5</sup> 違います。そのうち
  0.8·10<sup>−5</sup> は熱電圧の差です。ngspice-45.2 が
  ベース電流のどこに GMIN を入れているかは未確認です（確かめるには、同じ実行で V<sub>BE</sub> と
  V<sub>BC</sub> を 1 つずつ変えます）。RB、RBM、IRB からベース抵抗を求めるアクセサーはありますが、
  その抵抗はスタンプに入りません。そのため、RB、RE、RC を書いたカードでは、3 つの直列抵抗のうち 2 つだけが
  回路に入ります。負の RE や RC は、警告で名指しして使いません。ngspice-45.2 は負の抵抗をそのまま回路に
  入れます（RE=−1 では、ベースに 0.75 V、コレクタに 100 Ω を通して 5 V をかけた回路で動作点が見つかりません。
  2026-11-29 に実行）。基板接合、XTF、VTF、ITF、PTF、XCJC はモデル化して
  いません。過渡解析は接合の電荷ではなく電圧依存の容量を積分し、AC と過渡解析は B-E の電荷の
  VBC による微分を含みません。温度は IS、ISE、ISC、BF、BR を SPICE の Gummel–Poon の法則で変えます
  （`ba291cd` から）が、接合電位と空乏層容量は変えません（`ba291cd` でコードを読みました）。
- **`.MODEL` には SCR と TRIAC の型がありません。** `S` と `Y` は行の上の `名前=値` のパラメーターだけを取り、
  そこにモデル名を書くとエラーです。
- **`.SENS` が出すのは、デバイスが公開するパラメーターと電源の値への感度で、ngspice が並べるすべての
  パラメーターではありません。** ngspice-45.2 は、素子とモデルのパラメーターのそれぞれにベクトルを持ちます
  （`r1_m`、`d1_area`、`d1:tnom`）。ここでは、抵抗は抵抗値、ダイオードは `IS` と `N`、バイポーラトランジスタは
  `IS`、`BF`、`NF`、`BR`、`NR`、`VAF`、レベル 1 の MOSFET は `VTO`、`KP`、`W`、`L` で、JFET と BSIM4 のデバイスには
  行がありません。ダイオードの `RS` は、内部の抵抗 `<名前>#rs` の行になります。バイポーラトランジスタの `RE` と `RC` は、`<名前>#re` と `<名前>#rc` の行です。値が 0 のパラメーターは、
  計算しなかったものとして名指しするので、0 のしきい値 `VTO` も外れます。個数である FinFET の `NFIN` と、
  BSIM3 が一覧に挙げながら設定できない `U0`、`TOX`、`VSAT` も同じです。AC の形式 `.SENS <出力> AC ...` はパースエラーで、`.control` ブロックの
  `sens` のコマンドは実行しません。パラメーター 1 つにつき、回路の行列を 1 回分解します（2026-11-28 に実行）。
- **`.MC`、`.PZ`、`.DISTO`、`.PORT`、`.WCASE`、`.OPTIMIZE` は読みますが実行せず、
  それぞれ警告で名指しします。`.PRINT DC`、`.PRINT TRAN`、`.PRINT AC` は表示し、`.SAVE` は出力のファイルを絞り、
  `.STEP` は最初の `.STEP` の行だけを実行します（2 行目からは警告で名指しします）。**
  `.TITLE` と知らないディレクティブは、警告を出して無視します。
- **`.MEASURE` は、形式の一部だけを評価します。** `DERIV`（ngspice-45.2 も受け付けません）と `GOAL` は、
  警告で名指しして評価しません。過渡解析、DC スイープ、AC 以外の解析の測定も同じです。`WHEN` の右辺は、
  信号なら読み、信号を含む式は読みません。AC では右辺の信号に成分を書けます（`when vdb(a)=vdb(b)`）。
  ngspice-45.2 がそこで読むのは `v(...)` と `i(...)` だけで、`Undefined parameter [vdb]` で止まります
  （2026-11-29 に実行）。
  `PARAM` が名指せるのは同じ解析の測定で、ほかの解析の測定を名指すと失敗します（ngspice-45.2 でどうなるかは
  確かめられていません。バッチモードでは、1 つのデックの 2 つの解析を実行しませんでした）。`.control` ブロックの
  `meas` のコマンドは、ここではディレクティブと同じく `param=` を受け付けますが、ngspice-45.2 の `meas` は失敗します。
  入れ子のスイープの測定は、その理由を付けて失敗します。ngspice-45.2 は、内側のスイープの点をすべて 1 列に
  つないで測ります。v(out) = (V1 + V2)/2 で `.dc V1 0 2 0.5 V2 0 1 1` とすると、`integ v(out)` は、2 つの
  スイープが 1 と 2 なのに 1.5 になり、`when v(out)=0.6 fall=1` は、下がるところがないのに 0.2 になります
  （2026-11-29 に実行）。値が下がっていく DC スイープ（`.DC V1 2 0 -0.1`）は、ngspice-45.2 と同じく、点を
  その順のまま測ります。どのスイープにもある `FROM`〜`TO` の両端の違い（上記）のほかに、v(out) = V1/2 で違うのは
  次の 3 点です。`TD` は、下がっていく途中で交差を数え始める
  位置です。そのため `when v(out)=0.4 td=0.5` は、ここでは失敗し（0.8 V は 0.5 V より先に通ります）、
  ngspice-45.2 では 0.8 です。`FROM`〜`TO` の `INTEG` は符号付きの面積で、`from=1.5 to=0.5` なら −0.5 です。
  ngspice-45.2 は 0 を `from= nan` と表示します。`from=` と `to=` には通った順に両端を表示し（`from= 2 to= 0`）、
  ngspice-45.2 は `AVG` で `from= -1.000000e+99` と表示します（2026-11-29 に実行）。曲がった波形では、`INTEG` と
  `AVG` が ngspice-45.2 と 4 桁目で違います。この分圧の出力にダイオード（`IS=1e-14`）を付けて
  `.dc V1 0 2 0.1` とすると、`INTEG` はここで 0.856116、ngspice-45.2 で 8.56552e-01 です。積分の方法の違いか、
  ダイオードの点の違いかは確かめていません。確かめるには、2 つのプログラムの raw ファイルを比べます。`.control`
  ブロックの `meas` のコマンドは `.MEASURE` の行として読み、ブロックのどこにあってもその解析の後に評価します。
  値は固定の刻みの時刻の点から求めます。1 kΩ と 1 µF の RC では、
  tau ln 2 = 0.693147 ms の遅延が、10 µs の刻みで 0.692693 ms になります（ngspice-45.2 は 0.6931486 ms）。
  `RMS` は、時刻の点の上で二乗を台形則で積分するので、0 から 2 V までを 10 刻みで上がるランプでは、直線なら
  1.15470 V のところ 1.15758 V になります（ngspice-45.2 は、自分の時刻の点で 1.15491 V）。`FROM`〜`TO` では、
  `MAX`、`MIN`、`AVG` は両端までの波形を取ります。ngspice-45.2 は、1.5 ms で 1 V に届くランプの 1〜1.5 ms の
  最大値を 1.45 ms の 0.9 V とし、1.25〜1.75 ms の平均 1 V を 0.9 V とします。`TD`、`FROM`、`TO` ちょうどの交差は、
  ここでは数えます。1.5 ms の交差について、ngspice-45.2 は `TD=1.5m` では次の交差を返し、`FROM=1.5m TO=3m` と
  `FROM=1m TO=1.5m` では「out of interval」とします（2026-11-28 に実行）。DC スイープの `TD` は、過渡解析と
  同じく、交差を数え始める位置です。ngspice-45.2 は DC では `TD` を見ません。0〜2 V の v(out) = V1/2 で
  `when v(out)=0.4 td=1.5` は、ngspice-45.2 では 0.8 V、ここでは失敗です（2026-11-29 に実行）。
- **`.control` ブロックは、`op`、`dc`、`tran`、`ac` を、プログラムの順で種類ごとに 1 回実行します。** ngspice のように
  ブロックの中の順では実行せず、ブロックのほかのコマンド（`noise`、`pz`、`sens`、`plot`、`set` など）は、警告で
  名指しして実行しません。

## 解析

特に書いていない限り、コミット `91af284` からビルドしたプログラムで測りました。

- プログラムが使わない、ライブラリの可変刻みの経路では、方法を `TRAPEZOIDAL` に固定すると、固定刻みの
  経路が行う最初の後退オイラー法のステップなしで始まります（コードで読んだだけで、実行していません）。
- **`TRTOL`、`CHGTOL`、`LTE_*` のオプション、`ERROR_EST`、`MAXORD` は効きません。** プログラムが
  使わない可変刻みの経路に働くものだからです（コードで読みました）。
- **ライブラリの可変刻みの経路は、静止した回路で、次数を固定した BDF2 や BDF3 だと失敗します。**
  1 kΩ、1 µF の RC 回路を動作点から（`UIC` なしで）始めると、t = 0 で刻みが 10<sup>-12</sup> s まで
  縮んで失敗します。BDF1 と次数の制御は終わります。`BDFOrderComparisonTest.FinalValueConvergence` は、
  この 2 つの実行を飛ばして合格します（2026-11-20 に測りました）。
- **可変刻みの経路で使うキャパシタの電荷の推定は、1 点前の電荷から始まります。**
  `Capacitor::get_physical_lte` は電荷を `charge_prev_ + h × current_prev_` と予測しますが、
  `charge_prev_` が持つのは、その刻みの開始点の電荷ではなく、受理済みの点を 1 つさかのぼった時点の
  電荷です（`Capacitor::accept_solution`）。開始点からの予測なら厳密になる電圧ランプで、この関数は
  点 n への刻みに対して 1/n を返しました。期待される値は 0 です（2026-11-28 に `3854fbd` を
  Linux x86-64、GCC 15.2.0 でビルドし、素子を直接呼んで測りました）。`Inductor::get_physical_lte` も
  `flux_prev_` で同じことをします。1 mH に 1 V をかけ続けると、開始点からの予測は厳密になりますが、
  この関数は点 n への刻みに対して 1/n を返しました（2026-11-29 に `dfad21f` で、同じ方法で測りました）。
  プログラムはこの経路を使いません。
- **収束の補助は、既定ではどれも働きません。** ソースステッピング、Gmin ステッピング、動的 Gmin、
  継続法、疑似過渡への切り替えは、`.OPTIONS` で求めたときだけ働きます。そのため、Newton 法だけで
  終わらない DC の求解は失敗します。ngspice-47 の既定の動きは確かめていません。例として、既定のカードの
  VDMOS のドレインに 10 Ω を通して 20 V をかけると、動作点はゲートが 14 V なら収束し、15 V では失敗します。
  このとき `.OPTIONS SOURCE_STEPPING=1` は V(d) = 0.20693 V を見つけ、`GMIN_STEPPING=1` は見つけません
  （2026-11-28 に `a66191a` で実行）。
- **過渡解析は ngspice-47 より時間がかかります。** 100 Ω と 10 pF を 200 段つないだはしご（未知数 201）を
  `.TRAN 1n 10u` で 10 001 点計算すると 2.1 秒でした。`tmax` を 1 ns にした ngspice-47 は 10 024 点で
  0.36〜0.40 秒でした（macOS arm64、2026-11-21）。原因は調べていません。
- **デバイスのうち、接合に GMIN を持つのはダイオード（`36d8f96` から）、バイポーラトランジスタ、JFET だけです。**
  GaN HEMT、FinFET、VDMOS、IGBT は、その代わりにドレインとソース（コレクタとエミッタ）の間に
  10<sup>−12</sup> S を持ちます。オフにして 10 V をかけると、どれも 10<sup>−11</sup> A が流れます。
  レベル 1 とレベル 3 の MOSFET、BSIM3、SiC MOSFET は、GMIN を `stamp_dc_linear` に
  書き込みますが、非線形のデバイスではどのソルバーもこれを呼ばないので、GMIN がなく、同じ回路で 0 A です
  （2026-11-28 に `2b15f94` で実行）。SPICE は GMIN をバルクの接合に置きますが、これらのモデルの多くには
  接合がありません（`63ce9a6` でコードを読みました）。
- **`.AC LIN 2` は両端を取りますが、ngspice-47 は始まりだけです。** `.ac lin 2 1 10` は、ここでは 1 と
  10 Hz、ngspice-47 では 1 Hz です。ngspice-47 は 3 点より少ないと直線の刻みを 0 にします（2026-11-21 に
  実行）。`<n>` が求める 2 点を保ちます。`DEC` と `OCT` は ngspice-47 の格子を使います。
- **入力のノードを取るライブラリの呼び出し `NoiseSolver::solve(input_node, output_node)` は、出力の雑音を、
  電源からの利得ではなく、そのノードからのトランスインピーダンスで割ります。** `.NOISE` が使う、電源の名前を取る
  呼び出しは、SPICE と同じく電源からの利得で割ります。
- **利得が周波数で変わるところでは、`inoise_total` が ngspice-45.2 と違います。** これは入力換算の雑音の
  スペクトルの積分です。1 kΩ と 1 µF の RC ローパスで 10 Hz から 100 kHz（1 ディケードに 5 点）では、
  スペクトルはどちらでも各点で √(4kTR) で、このプログラムは解析解の 1.28742e-6 V を出し、ngspice-45.2 は
  1.619906e-6 V を出します（2026-11-28 に実行）。`onoise_total` とスペクトルは一致します。
- **最適化は、`.OPTIMIZE` の `CONSTRAINT=` を NLopt に渡しません。** `SLSQP` は警告に名前を出し、
  パラメータの上下限の中だけで探索します。`COBYLA` などは読みません（`d1e704e` でコードを読みました。
  実行しては確かめていません）。`SLSQP` は目的関数の勾配を中心差分で求めるので、探索の 1 点ごとに、
  パラメータ 1 つにつき回路をさらに 2 回解きます。`max_evaluations` はその回数も数えます。

## デバイスモデル

- **BSIM4 のノイズと BSIM4 のパラメーター抽出は、別の簡略化した電流のモデルを使います。** 動作点、
  DC、過渡、AC の解析は `BSIM4Core`（`src/devices/bsim4_core.cpp`）を通して BSIM4 を評価します。
  ノイズ源（`MOSFET_BSIM4::get_noise_sources`）と `BSIM4ParameterExtractor` は、代わりに
  `src/devices/mosfet_bsim4.cpp` の `compute_drain_current` と `compute_threshold_voltage` を使います。
  ノイズは ngspice-45.2 と大きく違います（2026-11-29 に実行。`validation/bsim4_vdsat_branch.cir` のカード、
  W = 5 µm、L = 45 nm、ドレインは 1 Ω 経由、1 kHz）。ngspice-45.2 のチャネルのノイズ `onoise.m1.id` は、
  V<sub>GS</sub> = 1.0 V、V<sub>DS</sub> = 1.50 V（g<sub>m</sub> 1.24·10<sup>−2</sup> S、g<sub>ds</sub>
  5.7·10<sup>−3</sup> S）で 4kT × 5.48·10<sup>−3</sup> S、V<sub>GS</sub> = 1.5 V、V<sub>DS</sub> = 0.049 V
  （g<sub>m</sub> 5.5·10<sup>−4</sup> S、g<sub>ds</sub> 1.30·10<sup>−2</sup> S）で 4kT × 1.47·10<sup>−2</sup> S
  です。g<sub>m</sub> の定数倍では、この両方にはなりません。kirimaspice の 4kT·(8/3)·g<sub>m</sub> は、
  同じ点で 4kT × 2.86·10<sup>4</sup> S と 4kT × 1.58·10<sup>−3</sup> S で、1 つ目は ngspice-45.2 のパワーの
  約 5·10<sup>6</sup> 倍です。この g<sub>m</sub> は、別のモデルの電流を 1 µV 離れた 2 点で計算した差分商で、
  1 つ目の点では、3.55 mA の電流に対して 1.07·10<sup>4</sup> S になります。理由は未確認です（確かめるには、
  そのバイアスで `MOSFET_BSIM4::get_noise_sources` の差分商の 2 つの電流を表示します）。
  また、ngspice-45.2 は `KF` のないカードでもフリッカーノイズを出します（`onoise.m1.1overf`。最初の点で
  1.87·10<sup>−8</sup> V/√Hz）。kirimaspice は `KF` があるときだけです。
- **BSIM4 には、ソースとドレインの接合の DC モデルがありません。** ngspice-47 の `i(vd)` は、これらの
  GMIN の電流（10<sup>−12</sup> S と接合の電圧の積）も含むので、しきい値より下で差が見えます。
  `tests/unit/test_bsim4_reference.cpp` のカードで V<sub>GS</sub> = 0.2 V のとき、チャネルの電流は
  一致し、`i(vd)` は GMIN·V<sub>DB</sub> だけ大きくなります。
- **点弧した SCR や TRIAC は、回路が保持電流を流せないと、動作点がありません。** このモデルが導通するのは
  電流が `IH` 以上の間だけで、阻止するのは、電圧が `VBF`（TRIAC では `VBO`）より低く、ゲート電流が `IGT` より
  小さい間だけです。どちらも成り立たないと、DC の計算は 100 回の反復で失敗します。5 V、`VBF=3`（または
  `VBO=3`）、既定の `IH` の 10 mA では、直列の抵抗が 340 Ω なら 10.29 mA が流れ、9.7 mA になるはずの 360 Ω では
  失敗します（2026-11-28 に `2b15f94` で実行）。
- **SCR と TRIAC は、Newton 法の反復の中でラッチを決めます。** スタンプのたびに、その反復の値からラッチを
  入れたり切ったりするので、解そのものはトリガーにも保持電流未満にもならなくても、途中の反復がそうなれば
  ラッチが変わったままになります（2026-11-29 にコードを読んで確かめました）。やり直しになった時間刻みの
  ラッチは、2026-11-29 から、履歴を持つほかの素子と同じく刻みの始めの状態に戻ります（テストの
  `DeviceStateRestore`。素子のスタンプで確かめています）。刻みが失敗する過渡解析は、この 2 つでも、その
  テストのほかの素子でも実行していません。確かめるには、刻みが失敗する過渡解析を実行し、もっと小さい
  固定の刻みでの結果と比べます。
- **BSIM3（`LEVEL` 8 と 49）は簡略化したモデルで、BSIM3v3 ではありません**（`src/devices/bsim3_core.cpp`、
  約 450 行）。TOX = 3 nm、VTH0 = 0.5 V、U0 = 670 cm²/Vs、VSAT = 8e4 m/s、W/L = 10 µm / 1 µm、
  VD = VG = 1 V で 6.230e-4 A になりますが、ngspice-47 の BSIM3 は 3.151e-4 A です（2026-11-15 に実行）。
  U0 は大きさにかかわらず cm²/Vs として読みます。ngspice-47 は 1 以下の U0 を m²/Vs として読みます
  （`u0=0.067` と `u0=670` で同じ電流）。V<sub>DS</sub> < 0 では電流が流れません（逆方向のモードも
  接合のダイオードもありません。VD = −1 V、VG = 1 V で 0 A）。現実的な移動度では、動作点が収束しない
  ことがあります。VDD = 1.8 V を 10 kΩ を通して、VG = 1 V、L = 0.18 µm、W = 1 µm、U0 = 670 では
  100 回の反復で止まります。ngspice-47 では V(d) = 0.6291 V です。しきい値も BSIM3 のものではありません。
  上のカードに K1 = 0.5、K2 = 0 を加え、VD = 1 V とすると、項 −DVT0·atan(DVT2·V<sub>BS</sub> /
  √(DVT1·L<sub>eff</sub>)) が |V<sub>BS</sub>| = 0.3 V でしきい値を約 ±3.3 V 動かし、
  √(|V<sub>BS</sub>| + φ) のために順方向のバックゲート電圧がしきい値を上げ、VG がしきい値を越えて上がると
  電流が 6 桁落ちます。VG = 0.4999 V で 1.90e-4 A、0.5001 V で 4.1e-11 A です（2026-11-21 に `21bb991`
  で実行。バックゲート電圧の項はコードで読みました）。
- **BSIM4 の `CAPMOD=0` と `1` は簡略化した Meyer 容量を使います。** 既定の `CAPMOD=2` では、
  AC 解析と過渡解析が `BSIM4Core::intrinsic_charges` で端子電荷を求めます。オーバーラップ容量、
  外側のフリンジ容量（`CF`）、接合容量は別に計算します。`PS` または `PD` を省略すると、対応する
  素子分離側の周囲長は、実装が扱う既定の形状（`GEOMOD=0`、拡散領域の長さは 0）でのフィンガー配置から
  求めます。各フィンガーの両側にはゲート端の接合容量も加わります。
- **BSIM4 の MOBMOD 3（high-k の移動度モデル）〜6 は MOBMOD 0 として計算し、** そのカードを警告で
  名指しします。MOBMOD 0、1、2 は BSIM4 4.8.3 のコードに従います。
- **バックゲート電圧があると、BSIM4 のしきい値が ngspice-47 と最大 10 µV 違います**（参照テストの
  カードで、V<sub>BS</sub> = 0 で 1 µV、−0.5 V から −3 V で 6〜10 µV）。原因は未確認です。BSIM4 の
  コードの k/q（8.617087·10<sup>−5</sup> V/K）は、kirimaspice が使う値（CODATA、
  8.617333·10<sup>−5</sup> V/K）と 2.8·10<sup>−5</sup> 違い、φ を約 12 µV 動かします（見積もりで、
  確かめていません）。V<sub>bseff</sub> の下限 VBSC が `74ba4d2` の前は 0 だったことが原因の 1 つで、
  これを求めると、V<sub>BS</sub> = −1 V での電流は ngspice-47 に対して相対 −5.0e-5 から +1.1e-5 に
  なりました。上のしきい値の差がどれだけ残るかは未確認です（参照テストのカードで V<sub>th</sub> を測り
  直せば分かります）。
- **BSIM4 のパラメーターと制限のいくつかは、BSIM4 のものではありません。** `RDSWMIN`、`RDSMOD`、
  `TEMPMOD` はカードから読みません。`DROUT = 0` のカードは −8.7e5 A、`DSUB = 0` のカードは 1.2e-3 A を
  与えますが、ngspice-47 ではデバイスが切れます。ほかの指数の制限（AGS、V<sub>gsteff</sub> の平滑化）は、
  BSIM4 の 5.83e14 ではなく `MAX_EXP` = 2.353853e15 を使います（ngspice-47 とは比べていません）。
  `DVT1 = 0` のための保護と、DIBL によるずれを ±0.5 V に抑えることは、BSIM4 にはありません（2026-11-21 に
  `63ce9a6` で実行し、コードで読みました）。
- **BSIM4 の gm、gds、gmb は、ドレイン電流の中心差分です**（`BSIM4Core::evaluate`）。そのため
  1 回のスタンプで電流を 7 回計算します。`BSIM4Core::compute_cdrain` は解析的な微分もまだ計算して
  いますが、使っていません。
- **レベル 3 の MOSFET は、ngspice-47 が公開されている式から離れる所で ngspice-47 と違います。**
  レベル 3 は、公開されている SPICE のレベル 3（Vladimirescu と Liu、UCB/ERL M80/7、1980）に従い、
  チャネル長変調が効かない所では ngspice-47 と 2·10<sup>−5</sup> まで一致します。KAPPA と NSUB が
  あると、ngspice-47 は VDSAT より下でもチャネル長を変え、上ではずらします。その
  dL<sup>2</sup>/(KAPPA X<sub>d</sub><sup>2</sup>) は、VDSAT より上で V<sub>DS</sub> − 7/8 V<sub>DSAT</sub>、
  下で V<sub>DSAT</sub>/8 (V<sub>DS</sub>/V<sub>DSAT</sub>)<sup>8</sup> です（結果から推定しました。文書では
  見つけていません）。公開されている式は、VDSAT より上で V<sub>DS</sub> − V<sub>DSAT</sub>、下で 0 です。
  差は VDSAT の近くで最大 4.2 %、ずっと上で 1 % 未満です。PHI のないカードは
  PHI = 2 V<sub>t</sub> ln(NSUB/n<sub>i</sub>)、n<sub>i</sub> = 1.45·10<sup>10</sup> cm<sup>−3</sup> を
  使い、ngspice-47 より 0.08 % 大きくなります（ngspice-47 の結果は n<sub>i</sub> ≈
  1.466·10<sup>10</sup> cm<sup>−3</sup> に当たります。原因は未確認です）。レベル 3 には DC の接合
  ダイオードがなく（ngspice-47 の電流は、接合が順バイアスのときそれを含みます）、温度依存もなく
  （TNOM は読みます）、過渡解析の容量もありません。VMAX と KAPPA を一緒に使うと、レベル 3 は V<sub>DS</sub> = 10 V で ngspice-47 と最大
  12 % 違います。原因は未確認です。
- **バックゲートが順バイアスのとき、ngspice-47 のレベル 1 の g<sub>mbs</sub> は自身の電流の微分では
  ありません。ここでの g<sub>mb</sub> は微分です。** `vto=0.7 kp=1e-4 gamma=0.5 phi=0.6`、W/L = 10 µm / 1 µm、
  VGS = 1.5 V、VDS = 2 V、VBS = 0.2 V で、どちらも 373.723 µA で、VBS に対して 2.79e-4 A/V で増えますが、
  ngspice-47 は g<sub>mbs</sub> = 3.348e-4 S を出します。これは g<sub>m</sub>·GAMMA/(2·sarg) で、sarg は
  順バイアスで平方根の代わりになる式です（2026-11-21 に `21bb991` で実行）。
- **ノイズ源のいくつかが SPICE と違います。** レベル 1、
  レベル 3、簡略版の BSIM3、GaN HEMT、MESFET、FinFET、IGBT のチャネルの熱雑音は SPICE の 4kT·(2/3)·g<sub>m</sub> です（レベル 3 は
  2026-11-21 から。BSIM3 と GaN HEMT は 2026-11-29 からで、この 2 つの基準はこの式であり、ほかのシミュレータの
  実行ではありません）。BSIM4 は違います（上の BSIM4 の項目）。レベル 1 のフリッカーノイズは
  `KF`·|I<sub>d</sub>|<sup>`AF`</sup>/(f·W·L)<sup>`EF`</sup> です。ngspice-45.2 では（2026-11-29 に実行）、既定の
  `NLEV` 2 と 3 で `KF`·g<sub>m</sub><sup>2</sup>/(C<sub>ox</sub>·W·(L − 2·`LD`)·f<sup>`AF`</sup>) で、`AF` は
  周波数の指数です。`NLEV=0` では `KF`·I<sub>d</sub><sup>`AF`</sup>/(C<sub>ox</sub>·L<sub>eff</sub><sup>2</sup>·f)、
  `NLEV=1` では `KF`·I<sub>d</sub><sup>`AF`</sup>/(C<sub>ox</sub>·W·L<sub>eff</sub>·f) です。C<sub>ox</sub> は
  `TOX` から、`TOX` のないカードでは 100 nm から決まり、`EF` というパラメーターはありません。`KP`=50u、`VTO`=1、
  `KF`=1e-26、`AF`=1、`TOX`=20n、W = 10 µm、L = 1 µm、V<sub>GS</sub> = 2 V、1 kHz で、ngspice-45.2 は
  1.447955·10<sup>−22</sup> A²/Hz、kirimaspice は 2.5·10<sup>−22</sup> A²/Hz です。ここのレベル 1 は `TOX` を
  読みません。ngspice-45.2 では、`KP` のないカードで `TOX` が `KP` = `U0`·C<sub>ox</sub> も決めるので
  （このバイアスで 5.18·10<sup>−4</sup> A。既定の `KP` では 10<sup>−4</sup> A）、フリッカーノイズは TODO の
  レベル 1 の項目で扱います。`EF` をどうするかは、人が決めることです。レベル 1 のチャネルの熱雑音は
  ngspice-45.2 と同じです（g<sub>m</sub> = 5·10<sup>−4</sup> S で 4kT × 3.33333·10<sup>−4</sup> S）。
  レベル 3、MESFET、SCR、TRIAC には温度のモデルがありません。
  ノイズ源は、ほかのデバイスと同じく、また ngspice-45.2 の MESFET と同じく（2026-11-29 に実行）、回路の温度を
  使いますが、電流は温度で変わりません。MESFET、SCR、TRIAC のカードの `TNOM` は読みますが、解析では何も
  変えません。
- **MESFET は ngspice の `LEVEL=1`、Statz のモデルだけです**（BETA 0.1、VTO −2 V、B 0.3、ALPHA 2、VGS = 0、
  VDS = 1 V で、ngspice-47 と同じ 0.240741 A。2026-11-21 に実行）。ngspice のほかのレベルは別のモデルで、
  エラーにします。ngspice の MESFET のゲートの接合と電荷のモデルはなく、`CGS`、`CGD`、`CDS` は一定です。
  Curtice のモデルはライブラリだけのものです（`MESFETModel::CURTICE`）。既定値は ngspice-45.2 と違います
  （2026-11-29 に実行）。`BETA` はここでは 0.1、ngspice-45.2 では 0.0025、`LAMBDA` は 0.05 と 0、`CGS` は 1 pF と 0、
  `CGD` は 0.5 pF と 0 です。ほかに何も書かない `.model zm NMF` のカードは、V<sub>GS</sub> = −1 V、
  V<sub>DS</sub> = 3 V で、ここでは 0.0884615 A、ngspice-45.2 では 1.92308·10<sup>−3</sup> A を流します。
- **JFET は ngspice のレベル 1 から、ドーピングの裾とノイズを除いたものです。** 1 以外の `B` は使いません。容量は、
  ダイオードと同じく、最後に受け入れた点の電圧で評価して積分し、電荷としては扱いません。10 kΩ を通して
  1 pF のゲートに段差を加えると、ngspice-45.2 との差は最大 1.5 mV です（2026-11-28 に実行）。デバイス自身の
  ノイズ源はありません。`RD` と `RS` は回路の抵抗なので、その熱雑音は入ります。
- **FinFET は簡略化した二乗則のモデルです**（`src/devices/finfet.cpp`）。しきい値より下の電流は
  β·V<sub>t</sub><sup>2</sup>·exp(…)·(1 − exp(−V<sub>DS</sub>/V<sub>t</sub>)) で、しきい値では
  ほぼ β·V<sub>t</sub><sup>2</sup> になりますが、その上の二乗則は 0 から始まるので、そこで電流が跳びます
  （コードで読みました）。W<sub>eff</sub> は NFIN·HFIN で、フィンの反対側と上面を含みません。
  V<sub>DS</sub> < 0 のときにドレインとソースを入れ替えません。`TFIN` と `VSAT` は読みますが
  使いません（[リファレンスマニュアル](docs/REFERENCE_MANUAL.ja.md#finfetlevel12)）。
- **有損失線路 `O` の過渡解析は近似です。** DC と AC は正確な 2 ポートを使います。過渡解析は、定数
  パラメーターの（Bergeron の）線路を最大 16 区間つなぎます。各区間は無損失で、損失を両端にまとめて置きます
  （`TLineLossy`）。そのため、16 区間あたりの損失が大きい線路（RC 線路など）には従いません。1 V のステップを
  50 Ω を通して L = 250 nH/m、C = 100 pF/m、TD = 10 ns の線路に入れ、50 Ω で終端すると、遠端は ngspice-47 の
  LTRA と 2·10<sup>−5</sup> V（R = 0.5 Ω/m）、1·10<sup>−4</sup> V（R = 5 Ω/m）以内、近端は 1.3·10<sup>−3</sup> V
  以内で一致します。波の縁では、区間の遅れを線形補間で読むので、縁が刻みの約 √M 倍（M は区間の数）に
  広がります。刻み 0.1 ns、R = 5 Ω/m では、縁が届いて 0.2 ns 後の遠端が 0.37 V で、LTRA は 0.45 V です。刻み
  0.02 ns では一致します（2026-11-21 に実行）。刻みは各区間の遅れ TD/M 以下になります。
- 動く線形ソルバーは KLU だけです。ライブラリの SuperLU_DIST のバックエンドは仮置きで、プログラムには
  それを選ぶオプションがありません。

## コマンドラインと出力

- DC スイープでは SSF のファイルを書きません。
- SSF の出力形式の仕様は、このリポジトリにはまだ公開していません。
- **SSF は電圧と電流を 1 µV と 1 µA の整数で保存し、倍率をファイルに書きません。** そのため 50 pA は 0 と
  して保存されます。ブロックの時刻は時刻の 10⁹ 倍の切り捨てで（`.tran 0.3n 3n` で 0、0、0、0、1、1、…）、
  ヘッダは版 3.4 と書き、`file.version` は 4.3 と書きます（2026-11-21 に `63ce9a6` で実行し、コードで
  読みました）。

## プラットフォーム

- macOS（arm64）では、GCC 16.2.0、Homebrew の clang 23.1.4（libc++、OpenMP あり）、Apple clang 21.0.0
  （OpenMP なし）のテストの結果が同じです。
- Ubuntu 24.04（x86-64）では、CI が GCC 13.3.0 と clang 18.1.3（libstdc++）、CMake 3.31.6、
  `libsuitesparse-dev` の SuiteSparse 7.6.1 でビルドとテストを行います。結果が今の macOS と同じかは
  未確認です。CI のテストの要約で分かります。
- 2026-11-14 に、arm64 の新しい `ubuntu:24.04` のコンテナ（macOS 上の Colima）で、README の手順どおりに
  行いました。GCC 13.3.0、CMake 3.28.3、Ninja 1.11.1、Python 3.12.3、Git 2.43.0、`libsuitesparse-dev`
  1:7.6.1+dfsg-1build1 で、ビルドでき、登録された 1097 件のテストのうち、1066 件が合格、23 件がスキップ、
  1 件が無効で、一覧の 7 件が macOS（arm64）と同じく失敗しました。
- README が最低の版としている CMake 3.25 は試していません。試した中でいちばん古いのは 3.28.3 です。
- Windows は試していません。

## ソースコード

ほかの日付を書いていないものは、2026-11-21 に、コミット `9aa304c` で数えました。

- **`v(out)` や `i(V1)` のような信号を読む場所が 3 つあります。** `.TF`、`.SENS`、`.MEASURE` は
  `solvers::output_signal` で、`.PRINT` は `src/main.cpp` の `print_columns` で、`.FOUR` は
  `TransientSolver::run_fourier_analysis` で読みます。読み方が違い、`.MEASURE` は `v(a,b)` を受け付けますが、
  `.PRINT TRAN v(a,b)` は `no such node or voltage source` の警告を出して外します（2026-11-28 に実行）。
- **コンパイラの警告は、Linux でしか数えていません。** Linux x86-64 の GCC 15.2.0 と clang 20.1.8 では、
  ライブラリとプログラムをビルドしても、kirimaspice 自身のソースに警告は出ません（2026-11-29 に数えました。
  それまでは GCC で 125 か所、clang で 138 か所でした）。2026-11-21 に 150 か所を数えた macOS の
  GCC 16.2.0 では確かめていません。確かめるには、そこでビルドして、`src/` と `include/` の `warning:` の
  行を数えます。警告のオプションはライブラリに付けていて、テストには付けていません。
- **大きいファイル。** 2000 行を超えるソースのファイルが 5 つあります。`src/parser/netlist_parser.cpp`
  （6509 行）、`tests/unit/test_parser.cpp`（4657 行）、`src/devices/bsim4_core.cpp`（3082 行）、
  `src/circuit/circuit_graph.cpp`（2135 行）、`tests/unit/test_bsim3.cpp`（2009 行）です。
- **補助のディレクトリが 2 つあります。** `include/kirimaspice/util/` と `include/kirimaspice/utils/` です。
