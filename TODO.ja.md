# やること

[English](TODO.md) · この文書は英語版を正とします。日本語版はその訳で、両者が食い違う場合は英語版に従います。

**2026-11-21 に、コミット `6004202` で書き、2026-12-06 にコミット `60c52d5` に照らして確かめました。**
そのとき、TODO の項目がなかった既知の問題について、11 項目を足しました。
まだ残っている作業を、おすすめの順に並べています。
それぞれの項目の測った内容は [KNOWN_ISSUES](KNOWN_ISSUES.ja.md) にあり、この一覧はそれにどう手を付けるかを
書きます。大きさは、S が 1 日以内、M が数日、L が 1 週間以上です（見積もりで、測ってはいません）。修正を
push したら項目に印を付け、同じコミットで KNOWN_ISSUES からその項目を消します。

## 1. ngspice のネットリストとの互換性

小さく、ngspice 向けに書いたネットリストに直接効く項目です。

- [x] **`.IF` と `.ELSEIF` でグローバルパラメーターを使う**（S）。`aa81d0d` 以降は、
  条件より後の定義も含めて、グローバルな `.PARAM` の最終値で分岐を選びます。
- [x] **素子の値で `.FUNC` を使う**（S）。波かっこの中のどの式でも、`B` の式でも、サブサーキットの
  本体の中でも呼べます（`util::ExpressionFunctions`）。
- [x] **式の中の ngspice の演算子と関数、式で決まる素子**（M）。`VALUE` と `TABLE` の `E` と `G`、電圧で決まる `R`、`C`、
  `L`、`TEMPER`、`ddt()` に対応しました（`util::SpiceOperators`、`util::SpiceFunctions`、`circuit::behavioral_lines`）。
- [x] **`.PARAM` とすべての値の中の `TEMPER`**（M）。温度ごとにネットリストを読み直します
  （`SimulationConfig::read_at_temperature`）。
- [x] **`E` と `G` の `LAPLACE` と、式の中の `laplace()`**（M）。`s` の多項式の比（`circuit::read_rational_function`）を、
  回路のノードとして、どの解析でも解きます。
- [x] **`E` と `G` の `FREQ`**（M）。利得と位相の表で、動作点と AC で使えます（`devices::FrequencyResponse`）。
- [x] **過渡解析での `FREQ`**（L）。表に対応する時間応答を、できるだけ少ない極で求めます
  （`devices::fit_response`）。
- [x] **`.FUNC` の本体でパラメーターとほかの関数を使う**（S）。本体は、呼ばれたところのパラメーター
  （サブサーキットの中ではそのインスタンスのもの）とほかの関数を使えます。自分自身を呼ぶ関数はエラーです。
- [x] **`B` の式で `I(<電源>)` を使う**（M）。電圧源、`E`、`H`、電圧の形の `B` の電流を読み、ニュートン法と
  AC 解析ではその微分も取ります（`BehavioralSource::linearize`）。
- [x] **`B` の式でほかの素子の `I(<名前>)` を使う**（M）。ngspice-45.2 が `I(R1)` を読むのと同じく、素子の最初の
  端子に 0 V の電源を直列に入れ、その端子へ流れ込む電流を読みます（パーサーの `read_current_probes`）。
- [x] **すべての端子の電流の出力**（M）。出力を書くどの行でも `i(R1)`、`id(M1)`、`i(X1.Q2:b)`、`@m1[id]` を読み、`.PROBE` も
  使えます。ngspice-47 の `.probe` と同じく、0 V の電源で測ります（パーサーの `read_output_probes`）。
- [x] **`.PRINT`、`.FOUR`、`.MEASURE` の信号の場所に書く `par('...')`**（S）。ngspice-47 と同じく、電力 `par('v(d,s)*id(M1)')`
  のような式を読みます（`WaveformExpression`）。
- [x] **解析や `.OPTIONS` などの行に書く式**（S）。`.tran {tau/100} {5*tau}` のように書きます（`evaluate_directive_values`）。
- [x] **パラメーターの名前だけの値**（S）。`R1 a b rv` のように書きます（`braces_for_parameter_names`）。
- [x] **出力としての動作点の値 `@m1[gm]`**（M）。`.OP` の表、`.PRINT`、`.MEASURE`、`.FOUR`、`.SAVE` で使えます
  （`Device::operating_values`）。
- [x] **`TRNOISE` と `TRRANDOM`**（M）。過渡解析での雑音と乱数です（`devices::RandomWaveform`）。
- [x] **LTspice 用のネットリスト**（M）。1 行に書く直列・並列の素子、測定、直線で表すダイオード、`.tran <tstop>` などです
  （[一覧](docs/PORTING.ja.md#ltspice-用のネットリスト)）。
- [x] **`B` 電源の式の積分と遅延**（M）。LTspice の `idt()`、`idtmod()`、`delay()`、PSpice の `SDT()` です
  （`util::kTimeFunctions`、`devices::BehavioralSource`）。
- [x] **`E`、`F`、`G`、`H` の `POLY` 形式**（M）。多項式の `B` 電源として読みます
  （`parse_poly_controlled_source`）。
- [x] **`J` 素子**（M）。JFET を ngspice のレベル 1 にし、ゲートの容量を `device_utils::CapacitorHistory` で
  積分します。
- [x] **JFET の `RD`、`RS` と、`VTO`、`BETA`、`PB`、容量の温度**（M）。`RD` と `RS` は直列の抵抗、`VTO` は `VTOTC` か
  `TCV`、`BETA` は `BETATCE` か `BEX`、`PB`、`CGS`、`CGD` はダイオードの接合の温度則で、ngspice-45.2 と同じ値です。
- [x] **`.OPTIONS` の値で倍率を読む**（S）。数のオプションは素子の値と同じく読みます
  （`util::parse_value_with_unit`）。`itl1=1k` は 1000 です。
- [x] **空の 1 行目を題名にする**（S）。ngspice-47 と同じにしました。空の行で始まっていたテストのネットリストは、
  先に書き換えました。
- [x] **前に定義していないモデルを使う `S` と `Y`**（S）。ほかの素子と同じくエラーにしました。`.MODEL` には
  SCR と TRIAC の型がありません。
- [x] **`.PRINT DC` と `.PRINT AC`**。標準出力の表にしました。
- [x] **`.SAVE`**。raw ファイルを絞ります（`output::SavedSignals`）。
- [x] **`.STEP`**。`.TEMP` の実行と同じく、値ごとにすべての解析を 1 回実行します。最初の `.STEP` の行だけです。
- [x] **`.TF`**。ω = 0 の小信号の回路で、電圧の出力と電圧源の電流を求めます。
- [x] **`.SENS`**。`v(...)` と `i(...)` の出力の DC の感度を、ω = 0 の小信号の回路で求め、表にして出します。
- [x] **`.MEASURE TRAN`、`DC`、`AC`**。`TRIG`/`TARG`、`FIND`、`WHEN`、区間の測定を、ngspice-45.2 と同じ形で表示します。
- [x] **`.MEASURE` の残り**（M）。入れ子のスイープは、2026-11-29 に人が決めたとおり、外側の電源の値ごとに
  測ります。
- [x] **`.SP` と、ポートの `.PORT`・`PORTNUM`**（M）。ngspice-47 と同じくポートの間の S パラメータを求め、
  Touchstone のファイルに書きます。
- [x] **`.MC`**（M）。ngspice と同じ乱数の関数で値を引き直しながら動作点と測定を繰り返し、統計を出します。
- [x] **`.WCASE` と `.OPTIMIZE`**（それぞれ M）。測定、電圧、電流を、`.PARAM` の値と素子のパラメータについて調べます。
- [x] **`.DISTO`**（L）。小さい信号の高調波と 2 つの音の相互変調を、すべての非線形素子で求めます
  （[リファレンス](docs/REFERENCE_MANUAL.ja.md#小信号のひずみ)）。
- [x] **大きい回路の極と零点**（M）。容量とインダクタの数に上限がなく、伝送線路を除くすべての素子に対応
  （[ネットリストの入力](KNOWN_ISSUES.ja.md#ネットリストの入力)）。
- [x] **`.NOISE`**。ngspice と同じスペクトルと全体を出します。利得が周波数で変わるところでは、`inoise_total` が
  違います（[解析](KNOWN_ISSUES.ja.md#解析)）。
- [x] **`.OP` と `.DC` があれば両方を実行する**（S）。ngspice-45.2 の raw ファイルと同じく、スイープが先です。
- [x] **`.control` ブロックの中の解析**（M）。`op`、`dc`（入れ子も）、`tran`、`ac` を、そのディレクティブのパーサーで
  読みます。`print` と `meas` も実行します。実行しないコマンドは、メッセージで名指しします（[ネットリストの入力](KNOWN_ISSUES.ja.md#ネットリストの入力)）。
- [x] **評価のときに失敗する `B` の式**（S）。2026-12-06 に人が決めたとおり、`B` の行が呼ぶ関数の本体を
  その行を読むときに確かめて、ngspice-47 と同じく入力エラーにし、それでも評価が失敗した実行は終了コード 1 で
  止めます（`ExpressionFunctions::check_calls`、`ExpressionEvaluationError`）。
- [x] **`.OPTIONS TNOM`**（S）。トップレベルで指定すると、基準温度を省略したカードに適用されます。
  サブサーキット内のカードにも適用されます（[ネットリストの入力](KNOWN_ISSUES.ja.md#ネットリストの入力)）。
- [x] **AC の `.SENS` と `sens` コマンド**（M）。どちらも DC と AC スイープに対応し、
  AC では周波数ごとの複素微分を表示します（[ネットリストの入力](KNOWN_ISSUES.ja.md#ネットリストの入力)）。
- [x] **`.MEASURE` の `GOAL` と式**（M）。`PARAM` はほかの解析の測定も参照できます。`GOAL` のある測定は、`GOAL` を除いて評価します。
  DC・過渡・AC 解析の `WHEN` と `FIND ... WHEN` では、右辺に `par('...')` を書けます。
  `DERIV` は、ngspice-47 も受け付けないので、警告のままにします（2026-12-06 に決定）
  （[ネットリストの入力](KNOWN_ISSUES.ja.md#ネットリストの入力)）。
- [x] **ブロックの順の `.control`**（M）。ngspice と同じく、それぞれのコマンドを書かれた位置で実行します。`run` は、
  ネットリストの解析の行を実行します（`AnalysisRequest`）（[ネットリストの入力](KNOWN_ISSUES.ja.md#ネットリストの入力)）。
- [x] **`.control` ブロックで結果を使う計算**（L）。`let`、`if`、`print`、`echo`、`alter` で、1 つの値、波形全体、
  複素数を使えます。`mean()`、`vecmax()`、`db()` などの関数、波形の範囲、点への代入、数の並びもあり、
  ngspice-47 と照合しました（`parser::evaluate_command`）
  （[リファレンス](docs/REFERENCE_MANUAL.ja.md#control-ブロックで結果の値を使う)）。
- [x] **`alterparam` と `reset`**（M）。パラメーターを変えて、ネットリストをもう一度読みます。繰り返しの中でも使えます
  （[リファレンス](docs/REFERENCE_MANUAL.ja.md#control-ブロックでパラメーターを変える)）。
- [x] **`.control` ブロックの変数、関数、プロット**（M）。`$x` とリスト、`define`、`continue`、`goto`、`altermod`、`compose`、
  `setplot new`、`destroy`、`display`、`> file`、乱数、度の単位です
  （[リファレンス](docs/REFERENCE_MANUAL.ja.md#control-ブロックで変数と関数を使う)）。
- [x] **`noise`、`sp`、`tf`、`pz`、`sens`、`disto` の結果をコマンドで使う**（M）。`print` と `let` で読めるようにし、`meas sp`、`psd`、
  `spec`、`setscale`、`load` も加えました（`solvers::NamedResults`。[名前](docs/REFERENCE_MANUAL.ja.md#control-ブロックで雑音や-s-パラメータの結果を使う)）。
- [x] **パラメーターを掃引する `.DC`**（M）。PSpice と同じく、`DEC`、`OCT`、`LIST` でも刻めます
  （[掃引](docs/REFERENCE_MANUAL.ja.md#dc-の掃引)）。
- [x] **`4k7`、`.OPTIONS SAVECURRENTS`、値のないオプション**（S）
  （[数](docs/REFERENCE_MANUAL.ja.md#数)、[フラグ](docs/REFERENCE_MANUAL.ja.md#ほかのシミュレーターのフラグ)）。

## 2. 解析

- [ ] **過渡解析の速さ**（M）。BSIM3 と BSIM4 のインバータのリングにかかる時間は、ngspice-47 とほぼ同じになりました（BSIM4 の命令の数は 1.1〜1.2 倍）。
  止まっているインバータと RC ラダーでは kirimaspice のほうが速くなりました。
  どこに時間がかかるか、計測結果、再現手順は
  [既知の問題](KNOWN_ISSUES.ja.md#解析)にあります。まだ試していない手段は、積分の式をトランジスタの全電荷について 1 回にまとめることです。
- [x] **可変刻みの開始処理と物理量の LTE**。ライブラリは履歴をそろえてから指定された高次の
  積分法に移ります。BDF2・BDF3 で静止した回路を維持でき、キャパシタの電荷とインダクタの磁束を
  直近の受理点から予測します。[回帰テスト](tests/unit/test_adaptive_physical_lte.cpp)で確認できます。
- [x] **オプションで選べる CLI の可変刻み**（L）。2026-12-06 に人が決めたとおり、`.OPTIONS ADAPTIVE_STEP=1` で
  ライブラリの可変刻み（`TransientSolver::run_adaptive_timestepping`）を選べ、そこでは `TRTOL`、
  `LTE_*` のオプション、`ERROR_EST`、`MAXORD` が効きます。過渡解析のセッションはこれを受け付けません。
  既定は固定の刻みのままです。
- [x] **次数の自動選択**（M）。後退オイラー法から BDF2 に進み、そのまま使います。以前は後退オイラー法に落ちると、
  ほとんど戻りませんでした。`MAXORD` の既定値は ngspice と同じ 2 で、3 にすると、刻みが長くなるところで BDF3 も使います。
- [x] **`CHGTOL` の働き**（M）。すべての素子の電荷と磁束を、SPICE と同じ 1 つの規則で判定します。使っている公式の誤差を、
  電荷と `CHGTOL` の大きいほうに `LTE_RELTOL` を掛けた値と比べます
  （[規則](docs/SOLVER_ALGORITHMS.ja.md#誤差を予測して刻みを決める)）。
- [x] **電荷を報告していなかった素子の電荷**（S）。可変刻みの制御に、VDMOS、GaN HEMT、SiC MOSFET、FinFET も
  電荷を報告します。伝送線路は電荷を持たず、遅延時間で刻みを制限します。
- [x] **可変刻みでのノード電圧の判定方法**（M）。もう 1 回解いて得る後退オイラー法の誤差ではなく、電荷と同じく、
  使っている積分公式の誤差で判定します。刻みは SPICE と同じく 2 倍まで伸ばせます
  （[規則](docs/SOLVER_ALGORITHMS.ja.md#誤差を予測して刻みを決める)）。
- [x] **固定刻みと可変刻みを ngspice-47 と比べる**（S）。例題で比べました
  （[表](docs/TRANSIENT_ANALYSIS.ja.md#固定刻みと可変刻みの選び方)）。
- [x] **既定は固定刻みを維持する**（S）。可変刻みは `.OPTIONS ADAPTIVE_STEP=1` で選べます。可変刻みは、`tmax` がなければ点の数がほぼ同じで、
  点の間で起きることも追います。`tmax` があれば点が減ります。一方、振動の残る回路では点が増えます。ngspice-47 が判定するのは
  電荷だけだからです（フライバックコンバーターの 50 µs で、ngspice-47 は 3585 点、可変刻みは 40 369 点。2026-12-24 に測定）。
  既定を変えると、すべてのネットリストで点が変わります。
- [x] **電圧制御・電流制御のスイッチ**（M）。SPICE の `S` と `W` です。ノードが 4 つでモデルを持つ `S` はスイッチ、ノードが
  3 つの `S` は SCR です。過渡解析は、切り替わる時刻で刻みを区切ります
  （[スイッチ](docs/REFERENCE_MANUAL.ja.md#スイッチ)）。
- [x] **可変刻みでの積分法の選択。** `METHOD=auto` では次数を自動選択します。NDF2 や TR-BDF2 などを
  明示した場合は各積分法の[開始・再開手順](docs/TRANSIENT_ANALYSIS.ja.md#積分法)に従います。
- [x] **既定の収束の補助**（M）。2026-12-06 に人が決めたとおり、ニュートン法だけで解けないときは、Gmin
  ステッピング、次にソースステッピングを試します（`DCSolver::solve_with_fallback`、止めるには
  `.OPTIONS OP_FALLBACK=0`）。補助なしで収束する回路の結果は変わりません。ngspice-47 の既定の動きは未確認です。
- [x] **正帰還のある増幅器の動作点**（S）。補助の最後に、1 歩ごとに収束させる疑似過渡を試します（`DCSolver::solve_with_pseudo_transient`）。
- [x] **残りの素子の接合 GMIN**（M）。ダイオード、JFET、バイポーラトランジスタ、BSIM4 でも `.OPTIONS GMIN` が効くようになりました。どの素子にも 1 つの関数（`Device::set_junction_gmin`）で渡します。レベル 3 でも、バルク接合を加えたとき（下の項目）から効きます。BSIM3 でも、簡略化したモデルを BSIM3v3 で置き換えたとき（下の項目）から効きます。
- [x] **バイポーラトランジスタの接合の GMIN**（S）。ngspice-47 と同じく、電流増幅率やベース電荷の式の外で、接合ごとに並列に入れます。
- [x] **3 端子のバイポーラトランジスタの基板の接合**（S）。2026-12-22 に人が決めたとおり、ngspice-47 と同じく、基板をグラウンドとし、その接合に GMIN を入れます。
- [x] **入力換算ノイズ**（S）。`.NOISE` が使う、電源の名前を取る呼び出しで、入力の電源からの利得で割ります。
- [x] **`LD_SLSQP` に勾配を渡す**（S）。目的関数の中心差分で求め、探索は上下限で正規化した
  パラメータで行います。
- [ ] **周期定常解析（PSS）**（L）。周期が既知の駆動回路から始めます。
  [開発計画](docs/notes/status-plan.ja.md#pss)に沿ってシューティング法を検討し、RC 回路の解析解と降圧コンバータの過渡解析で検証します。

## 3. テストの質

既存のテストを変えるには人の承認が要り、それぞれ別のコミットにします。

- [x] **回路が動かない時間刻みと LTE のテスト**（M）。33 件を、電源を入れた瞬間から始め、名前どおりの積分法を使い、
  波形、積分法の式、1 刻みごとの誤差を厳密解と比べるようにしました。
- [x] **失敗しえない、または確かめることの少ないテスト**（M）。44 件を、ngspice-47、厳密解、モデルの式の
  どれかと比べるようにしました。対象は BSIM4、バイポーラトランジスタ、VDMOS、MESFET、伝送線路、変圧器、
  ダイオード、`.TF`、`.FOUR` です。確かめることの少ない BJT のテストが 2 件残っています
  （[テスト](KNOWN_ISSUES.ja.md#テスト)）。
- [x] **CTest が実行しなかったテスト用のプログラム**（M）。過渡解析の波形を ngspice と比べる 2 つをテストにしました。
  デバッグ用のプログラムと古い検証プログラム 44 個は削除しました。それらの確認は、ほかのテストが行っています。
  ベンチマークと 2 つのツールは、これまでどおり CTest の外にあります。
- [x] **ダイオードと BJT のテスト 6 件を復旧する**（M）。`1a8a334` でプロジェクトのモデルカードを
  同梱し、合格した 6 件を `ae9a6a4` で既知の失敗の一覧から外しました。
- [x] **参照データの ngspice のバージョン**（M）。どのファイルにもデッキがあり、ngspice-47 が再現します。
  `tools/check_references.py` で同じ比較を繰り返せます（[一覧](validation/README.ja.md)）。

## 4. デバイスモデル

- [x] **バイポーラトランジスタの寄生成分**（M）。ベース抵抗、基板接合、バイアス依存の通過電荷（`XTF`、`VTF`、`ITF`）、`PTF`、`XCJC`、電荷の交差微分、接合電位の温度依存を実装しました。[ネットリストの入力](KNOWN_ISSUES.ja.md#ネットリストの入力)
- [x] **バイポーラトランジスタの `IS` の既定値**（S）。カードでもライブラリの呼び出しでも、ngspice-45.2 と同じ
  10<sup>−16</sup> A です。
- [x] **レベル 1 MOS の `TOX` による真性ゲート容量**（M）。`TOX` を書いたカードに、レベル 3 と同じコードで Meyer の容量が入ります。[リファレンスマニュアル](docs/REFERENCE_MANUAL.ja.md)
- [x] **ダイオードの残りのパラメーター**（S）。`FC`、`KF`、`AF`、`TNOM`、`EG`、`XTI` をカードから読み、
  値は ngspice-45.2 と合います。
- [x] **ダイオードのカードをすべて使う**（M）。再結合、高注入、トンネル電流、側面、PSpice のなだらかな降伏、すべての
  温度係数を、ngspice-47 と PSpice Reference Guide に照らして実装しました。
  [ダイオードのカード](docs/REFERENCE_MANUAL.ja.md#ダイオードのカード)
- [x] **バイポーラトランジスタのカードをすべて使う**（M）。準飽和、`NKF`、`IBE` と `IBC`、三つの面積、すべての温度係数を、
  ngspice-47 と PSpice Reference Guide に照らして実装しました。
  [バイポーラトランジスタのカード](docs/REFERENCE_MANUAL.ja.md#バイポーラトランジスタのカード)
- [x] **`VDMOS` 型のパワー MOSFET のカード**（M）。ngspice と LTspice のモデルを、ngspice-47 に照らして実装しました。
  [パワー MOSFET のカード](docs/REFERENCE_MANUAL.ja.md#パワー-mosfet-のカード)
- [x] **ダイオードのソフトリカバリ**（S）。ダイオードとボディダイオードの `VP`。
- [x] **パワー素子の自己発熱**（M）。`VDMOS` の `THERMAL` と、ダイオードの `RTH0`、`CTH0`。ngspice-47 と比較済み。
  [パワー素子の自己発熱](docs/REFERENCE_MANUAL.ja.md#パワー素子の自己発熱)
- [x] **BSIM4 の既定の `CAPMOD=2` に端子電荷モデルを実装する**（L）。`cf89994` で実装し、
  `2e68dfe` で 3 段インバータの回帰テストを通常実行に戻しました。
- [x] **BSIM4 の `CAPMOD=0` と `1` の内部容量、および DC でのソース・ドレイン接合電流を実装する**。
  トランジスタ 1 個の回路で、`CAPMOD=0`、`1`、`2` の 1 MHz でのゲートとドレインのサセプタンスと、順方向に
  バイアスしたボディの電流が、ngspice-42 と 6 桁一致しました（2026-12-18 に実行）
  （[デバイスモデル](KNOWN_ISSUES.ja.md#デバイスモデル)）。
- [x] **BSIM4 のパラメーター抽出を素子の式で計算する**（M）。トランジスタを回路として解いて抽出し、ngspice-47 の
  ドレイン電流からカードのパラメーターが得られます。[デバイスモデル](KNOWN_ISSUES.ja.md#デバイスモデル)
- [x] **BSIM4 の移動度モデルと残りの制限**（M）。`MOBMOD` の 0 から 6 が ngspice-47 と一致します。`DROUT=0`、
  `DSUB=0`、`DVT1=0` と、BSIM4 のコードの限界を超える指数でも、ドレイン電流とその微分が一致します。
- [x] **バックゲート電圧のある BSIM4 のしきい値**（S）。残っていた差の原因は、誘電率と電気素量の桁の違いでした。ngspice-47 と 1 nV 以内で一致します
  （[デバイスモデル](KNOWN_ISSUES.ja.md#デバイスモデル)）。
- [x] **BSIM4 のゲート酸化膜を抜けるトンネル電流**（M）。`IGCMOD` と `IGBMOD` を、ショット雑音も含めて、すべての解析で
  計算します。DC 電流は ngspice-47 と 5 桁一致します。
- [x] **BSIM3v3**（L）。版 3.3 で、簡略化した BSIM3 を置き換えました。ドレイン電流、電荷、接合、雑音が ngspice-47 と一致します（[デバイスモデル](KNOWN_ISSUES.ja.md#デバイスモデル)）。
- [x] **BSIM1**（L）。ライブラリのクラスを削除しました。ネットリストから選べない簡略化したモデルでした。
  ngspice の BSIM1（その `LEVEL` 4）は移植していません。
- [x] **FinFET**（M）。しきい値で跳ばない 1 つの式、`TFIN` を含むフィンのまわりのゲートの幅、`VSAT` です
  （[リファレンスマニュアル](docs/REFERENCE_MANUAL.ja.md#finfetlevel12)）。
- [ ] **保持電流より下の SCR と TRIAC の動作点**（M）。導通と阻止の間に、モデルの状態がありません。
  ラッチは Newton 法の反復の途中の値で入ったり切れたりします（[デバイスモデル](KNOWN_ISSUES.ja.md#デバイスモデル)）。
- [x] **Statz MESFET の電圧依存の端子電荷**（M）。`CGS`、`CGD`、`PB` が Statz のゲート電荷を決めます。
  容量と過渡解析の波形が ngspice-47 と一致します。
- [x] **ノイズ**（S）。GaN HEMT は 4kT·(2/3)·g<sub>m</sub> を、レベル 3、MESFET、SCR、TRIAC の
  ノイズは回路の温度を使います。
- [x] **レベル 1 MOS のゲート重なり容量を指定の過渡積分法で積分する**（S）。`GateOverlapHistory` が `CGSO`、`CGDO`、`CGBO` に指定法を適用します。[デバイス別の積分法](docs/TRANSIENT_ANALYSIS.ja.md)
- [x] **近似でない有損失線路 `O`**（L）。電信方程式の畳み込みを、指数関数の和で計算します（`devices::LineExponentials`）。
  1 V のステップの応答は、R が線路のインピーダンス程度までなら、厳密解と 10<sup>−6</sup> V 以内で一致します。
- [x] **線路 `T` と `O` の端に波の縁が届く時刻に、計算点を置く**（M）。電源の波形の角と同じ扱いです
  （`TransientSolver::follow_corners`）。
- [x] **JFET のノイズと `B`**（M）。チャネルの熱雑音、フリッカー雑音、ドーピングの裾を実装しました。
  `B=0.6`、`KF=1e-15`、`AF=1.2` で、出力の雑音と動作点が ngspice-42 と 5 桁一致しました（2026-12-18 に実行）
  （[デバイスモデル](KNOWN_ISSUES.ja.md#デバイスモデル)）。
- [x] **`LEVEL=2` の JFET**（M）。Parker と Skellern のモデルです（`devices::JfetLevel2`）。対応していないレベルはエラーにします。
- [x] **JFET の差動対の動作点**（S）。どちらのレベルでも、ゲート電圧の一歩を SPICE と同じく制限し（`core::limit_jfet_gate_step`）、Gmin ステッピングでは、
  失敗した段を半分にします。
- [x] **BSIM4 の gm、gds、gmb を解析的な導関数で求める**（M）。ドレイン電流を `core::Dual` で 1 回評価し、電流と
  導関数を一緒に求めます。以前は中心差分で 7 回評価していました。式は 1 か所だけに書き、使っていなかった
  導関数の式は消しました。
- [x] **長い BSIM4 のチェーンの収束**（M）。BSIM4 の V<sub>GS</sub> と V<sub>DS</sub> が反復の間に動く幅を、レベル 1 と
  同じ関数（`core::limit_fet_steps`）で制限します。インバータ 18〜30 段の 480 通りのうち、142 通りで
  動作点が求まりませんでしたが、すべてニュートン法だけで求まるようになりました。
- [x] **同じ制限をレベル 3 に入れる**（S）。チャネルの V<sub>BS</sub> にも、接合で制限した値を使います。
  レベル 3 のインバータ 60 段までの 160 通りのうち、92 通りに補助手段が必要で、そのうち 9 通りでは動作点が
  求まりませんでしたが、すべてニュートン法だけで求まるようになりました。
- [x] **5 V 以上でのレベル 3 のインバータのチェーンの DC スイープ**（M）。V<sub>DSAT</sub> のすぐ上では電流が
  平方根で増え（`KAPPA`）、その接線をたどる反復が V<sub>DSAT</sub> の両側を往復していました。飽和領域から出る
  変化は、その中点がまだ飽和領域にあれば、中点で評価するようにしました。20 通りのうち失敗していた 5 通りも、
  最後まで計算できます。
- [x] **レベル 3 の g<sub>m</sub>、g<sub>ds</sub>、g<sub>mb</sub> を解析的な導関数で求める**（S）。`core::Dual` で
  1 回評価します。1e-6 V 幅の差分は、V<sub>DSAT</sub> までの距離がこの幅より小さいと傾きになりません。刻みを細かくした
  108 通りのスイープのうち 3 通りが、まだここで止まっていましたが、すべて最後まで計算できます。
- [x] **`.OPTIONS CSHUNT`**（S）。ngspice と同じく、すべてのノードと接地の間に容量を足します。容量のまったくないノードで
  止まる過渡解析に使います（[デバイスモデル](KNOWN_ISSUES.ja.md#デバイスモデル)）。止まったときのメッセージに、そのノードの
  名前が出ます。
- [x] **BSIM4 の `CAPMOD` 1 と 2 の容量を `core::Dual` で求める**（M）。端子電荷の評価が 7 回から 1 回に減りました
  （`BSIM4Core::intrinsic_charges`）。独立な 9 個の容量は、`.PRINT AC` が表示する 6 桁まで ngspice-47 と一致します。
  `CAPMOD` 0 の容量も、同じ方法で求めます。
- [x] **`UIC` を付けた過渡解析の始まり**（S）。時刻 0 の点を、初期の電荷と磁束を保って解きます。初期条件が電源と
  食い違っても、台形則の数値振動が起きなくなりました。
- [x] **寸法で分かれたモデルカード**（M）。`nch` と書いたトランジスタは、寸法に合うカード `nch.1`、`nch.2` … を使います。
  BSIM4 はビニングの項（`LVTH0`、`WVTH0`、`PVTH0`）も使います。選び方も、各項が DC と AC の電流に与える変化も、
  ngspice-47 と一致します。
- [x] **BSIM4 の効果の追加**（M）。インパクトイオン化、バイアスで変わるチャネル幅、速度オーバーシュート、ソース端の速度の上限、
  素子分離の応力、ウェルの近接効果です。電流は ngspice-47 と 10<sup>−8</sup> まで一致します。
- [x] **BSIM4 の基板抵抗**（M）。`RBODYMOD` 1 と 2、およびその雑音です。DC と AC の電流は ngspice-47 と
  10<sup>−7</sup> まで一致します。
- [x] **BSIM4 のチャネル電荷の遅れ**（M）。`ACNQSMOD` と `TRNQSMOD` です。ngspice-47 と、AC の電流は 10<sup>−9</sup> 以内、
  過渡解析の電流は 0.1 ps 刻みで 2·10<sup>−5</sup> 以内で一致します。
- [x] **BSIM4 の高誘電率膜とメタルゲート**（M）。`MTRLMOD=1` です。シリコン以外の基板も計算します。DC と AC の電流は
  ngspice-47 と 10<sup>−7</sup> 以内で一致します。
- [x] **BSIM4 のゲート誘起リーク電流**（M）。GIDL と GISL を、`GIDLMOD` の 0 と 1 の両方で計算します。12 種類のカードを
  60 点ずつのバイアスで比べ、NMOS でも PMOS でも、4 端子の電流が ngspice-47 と 5·10<sup>−6</sup> 以内で一致します。
- [x] **BSIM4 のポリシリコンゲートの空乏化**（S）。`NGATE` によるゲート電圧の低下を 1 か所（`effective_gate_voltage`）で
  計算し、電流、電荷、リーク電流に使います。`CAPMOD` 0、1、2 のカードで、NMOS でも PMOS でも、27 °C でも 110 °C でも、
  電流、コンダクタンス、容量が ngspice-47 と 5·10<sup>−6</sup> 以内で一致します。
- [x] **BSIM4 のバルク電荷係数**（S）。`K3B` の項を入れ、値の制限を BSIM4 のコードに合わせました。`K3B`、`A0`、`AGS`、
  `B0` を与えたドレイン電流が、ngspice-47 と 5·10<sup>−6</sup> 以内で一致します。
- [x] **レベル 3 の接合、温度、容量**（M）。バルクのダイオード、その空乏層電荷、Meyer のゲート容量が、
  DC・AC・過渡解析で −40〜125 °C にわたって ngspice-47 と一致します。`VMAX` と `KAPPA` を合わせたときの差は、
  ngspice-47 が公開された式に加えた変更によるもので、レベル 3 は公開された式のままにします
  （[デバイスモデル](KNOWN_ISSUES.ja.md#デバイスモデル)）。
- [x] **レベル 3 の `M`、`KF`、`AF`**（S）。`M` 個の並列のデバイスと、レベル 1 と同じ式のフリッカーノイズで、
  ノイズの計算は両レベルに共通の関数にあります（[デバイスモデル](KNOWN_ISSUES.ja.md#デバイスモデル)）。
- [x] **素子の行のパラメータ**（M）。`M`（`X` の行も）、`AREA`、`TEMP`、`DTEMP` が、すべての解析で効きます。`M=3` が、素子を
  3 つ書いた回路と同じ結果になることを、素子の行 27 種類とサブサーキットの本体 28 種類で確かめます。
- [x] **温度と抵抗値の `.DC`**（S）。ngspice と同じく、単独でも入れ子でも使えます。
- [x] **抵抗、キャパシタ、インダクタのカード**（M）。長さと幅から求める値、温度係数、フリッカ雑音、`AC=`、`SCALE` に対応しました
  （[ネットリストの入力](KNOWN_ISSUES.ja.md#ネットリストの入力)）。

## 5. 出力とツール

- [x] **`kirimaspice inspect`**（M）。ネットリストの回路を、素子とノード名のファイル・行・桁とともに JSON で出します。
  kirimasim-vscode で回路図を扱うためのもので、
  [その計画](https://github.com/kurochan001/kirimasim-vscode/blob/main/docs/spice.ja.md#段階)の K1 に当たります
  （[形式](docs/INSPECT.ja.md)）。
- [x] **`inspect --stdin`**（S）。エディターでまだ保存していない文章を読み、各回路のモデルの一覧と、素子の終わりの位置も出します。
  回路図からネットリストを編集するためのもので、同じ計画の K7 に当たります。
- [x] **`--control=stdio`**（M）。ほかのプログラムが過渡解析を一時停止し、続け、終え、伸びていくバイナリの raw ファイルを読めます。
  kirimasim-vscode で実行中の波形を描くためのもので、同じ計画の K2 と K3 に当たります（[プロトコル](docs/RUN_CONTROL.ja.md)）。
- [x] **実行中の設定変更**（M）。過渡解析の途中で、ほかのプログラムが積分法、ステップの幅、終わりの時刻、許容誤差、電源と抵抗の値を
  変えられます。同じ計画の K4 に当たります（[実行中の設定](docs/RUN_CONTROL.ja.md#実行中の設定)）。
- [x] **`--set 名前=値`**（S）。同じ設定と値を、ネットリストを変えずに、その実行だけに指定できます。実行中に変えた値で、最初から
  実行し直すためのものです（[使える名前](docs/REFERENCE_MANUAL.ja.md#ネットリストと異なる値)）。
- [x] **`--probe`** で、ネットリストを変えずに電流やトランジスタの動作点の値を[追加で記録](docs/REFERENCE_MANUAL.ja.md#出力ファイルに加える信号)（K6）。
- [x] **`--result`** で、入力と測定結果に加え、最終的な収束失敗時に取得できた[ノード名](docs/RUN_RESULT.ja.md#収束しなかったノード)を出力（K5、SPICE-10）。
- [x] **収束しなかった過渡ステップの再試行**（SPICE-10、T50）。開発版の [`retryStep/1`](docs/RUN_CONTROL.ja.md#収束しなかった過渡ステップを試し直す) で設定を変更し、同じステップを再試行。
- [x] **取り込んだファイルの行を、そのファイルの名前と行番号で示すメッセージ**（S）
  （[規則](docs/REFERENCE_MANUAL.ja.md#行)）。
- [ ] **HDF5 出力**（M）。[出力仕様案](docs/notes/hdf5-output.ja.md)の採否を決め、採用時は倍精度の読み戻し、
  複数プロット、部分読み出しを検証します。[SSF の削除](docs/notes/ssf-migration.ja.md)は別に進めます。
- [x] **`wrdata` の表のファイル**（S）。ngspice-47 と同じ書式です（`output::write_data_table`）
  （[書式](docs/REFERENCE_MANUAL.ja.md#表のファイルwrdata)）。
- [x] **コマンド `option` と `set` のオプション**（S）。`reset` まで働きます
  （[規則](docs/REFERENCE_MANUAL.ja.md#control-ブロックでオプションを変える)）。
- [x] **`write` の raw ファイル**（S）。名前とプロットは ngspice-47 と同じです（`output::write_raw_plot`）
  （[書式](docs/REFERENCE_MANUAL.ja.md#control-ブロックの-raw-ファイルwrite)）。
- [x] **`linearize`、`fft`、`fourier` のスペクトル**（M）と、コマンド `save`。窓と値は ngspice-47 と同じです
  （`src/solvers/spectrum.cpp`。[規則](docs/REFERENCE_MANUAL.ja.md#control-ブロックでスペクトルを求める)）。
- [x] **Python ツールの `run_netlist` で相対の `.include` を使えるようにする**（S）。`run_file` は
  ネットリストのファイルをその場所で実行し、`run_netlist` は、文字列の相対パスの基準になるディレクトリを
  `base_dir` で受け取ります。

## 6. ソースコード

- [x] **コンデンサ、インダクタ、相互インダクタンスに `device_utils::capacitor_companion` を通す**（S）。
  インダクタと相互インダクタンスは、その双対の `inductor_companion` を通します。各積分法のコンパニオンの式は
  1 か所になりました。
- [x] **コンパイラの警告**（S）。Linux の GCC 15.2.0 と clang 20.1.8 でも、macOS の GCC 16.2.0 でも、
  kirimaspice 自身のソースに残っていません。macOS の clang では確かめていません
  （[ソースコード](KNOWN_ISSUES.ja.md#ソースコード)）。
- [x] **日本語のコメントを英語にする**（S）。`src/`、`include/`、`tests/`、`CMakeLists.txt` の分です。
- [x] **補助のディレクトリを 1 つにする**（S）。`utils/` を `util/` に入れました。
- [x] **`netlist_parser.cpp` を分ける**（M）。読み込みの段階ごとに、`src/parser/` のファイルに分けました
  （[アーキテクチャ](docs/ARCHITECTURE.ja.md#パーサー)）。
- [ ] **ほかの大きなファイルを分ける**（S）。`test_parser.cpp`、`circuit_graph.cpp`、`control_commands.cpp`、`directives.cpp` です（[ソースコード](KNOWN_ISSUES.ja.md#ソースコード)）。
- [x] **モンテカルロの「GPU」の経路**（S）。削除しました。`MonteCarloBatchExecutor` には GPU のコードも
  呼び出し元もなく、実行していたのは `MonteCarloExecutor::execute_dc_monte_carlo_fast` です。
- [x] **信号を読むところを 1 つにする**（M）。`.TF`、`.SENS`、`.MEASURE`、`.PRINT`、`.FOUR` は
  `solvers/output_signal.hpp` を通して信号を読み、`v(a,b)` はどこでも同じに読みます
  （2026-12-20 に `d7389e3` で実行）。
- [x] **SuperLU_DIST の仮置き**（S）。2026-12-06 に人が決めたとおり、削除しました。そのソルバーのクラスは
  どのメソッドも `false` を返し、選ぶオプションもありませんでした。線形ソルバーは KLU だけです。
