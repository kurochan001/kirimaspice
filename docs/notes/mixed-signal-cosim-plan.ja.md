# kirimasim とのデジタル・アナログ混在シミュレーションの開発計画

[English](mixed-signal-cosim-plan.md) · [文書の案内](../README.ja.md) · この文書は英語版を正とします。日本語版はその訳で、両者が食い違う場合は英語版に従います。

この計画の初版は 2026-12-02 に kirimaspice `89da8a0`、kirimasim `78813921`
を基に作成しました。「概要」以降は提案時点の設計案と完了条件です。現在の接続方法、実装した同期手順、実行例は[デジタル・アナログ混在シミュレーション](../MIXED_SIGNAL.ja.md)を参照してください。人が決めたことは[決まったこと](#決まったこと)にあります。

**2026-12-03 の進捗。** M1・M2 で固定ステップの過渡解析セッション、ロールバック、
D/A の駆動、A/D の読み出しを C++ API と C API に実装しました。ブリッジ素子の
動作は ngspice 47 で照合しました。M3 の VPI ブリッジを使い、正弦波比較器、
RC 発振器、3 ビット SAR ADC の全デジタル遷移が kirimasim 0.4.0
（`042c95bf5648`）と Icarus Verilog 13.0 で 1 ps 単位で一致することを確認しました。
以下に挙げた VPI の 6 項目は、`vpiFinish` による終了を含めて両方で動作します。
時刻 0 の動作点は書き込み可能なフェーズで反復し、64 回で収束しなければ
エラーを報告します。M4 では、RC 回路の FST に記録した倍精度の電圧が、
予定より早い入力変化 2 回を含む全 11 確定時刻で C API の値と一致しました。
別の試験では、アナログのステップの途中で HDL が終了したときの最終電圧も記録しました。
Surfer 0.7.0 で電圧 2 本とデジタルマーカーを同じ画面に表示しました。M5 では独立電圧源を実数で駆動できます。
3 段階の電圧を与えた RC 回路は解析解と最大 3.51 µV の差で一致しました。
双方向 GPIO はデジタル出力イネーブルで駆動とアナログの読み戻しを切り替えます。
解放後、RC プルアップがシュミットしきい値に達した時刻は両ホストで
2,687,008 ps（解析解 2,687,006.74 ps）でした。どちらの試験も時刻の単位は 1 ps です。

## 目次

- [概要](#概要)
- [現状](#現状)
- [よそから取り入れた考え](#よそから取り入れた考え)
- [二つのシミュレータをつなぐ 3 つの方法](#二つのシミュレータをつなぐ-3-つの方法)
- [時間の進め方](#時間の進め方)
- [境界の素子](#境界の素子)
- [マイルストーン](#マイルストーン)
- [kirimasim に求めること](#kirimasim-に求めること)
- [人が決めること](#人が決めること)
  - [決まったこと](#決まったこと)
- [範囲外](#範囲外)
- [出典](#出典)

## 概要

- **目的。** kirimaspice の回路と kirimasim の SystemVerilog 設計を、一つの
  時間を持つ一つのシミュレーションとして動かします。デジタルの出力がアナログの
  ノードを駆動し、しきい値を横切ったアナログ電圧がデジタルの値になります。
  SAR ADC、制御ロジック付きのコンパレータ、PLL のデジタルループのような回路が
  対象です。
- **勧める形。** kirimasim が `--vpi` で読み込むブリッジライブラリです。
  ブリッジは kirimaspice のライブラリをリンクし、その過渡解析のセッションを
  VPI のコールバックから進めます。主ループは kirimasim のままで、どちらの
  シミュレータも相手に依存せず、両方を知るのはブリッジだけです。
- **時間の規則。** デジタル側は時間を戻りません。アナログ側は最後に確定した
  点より後に計算した分を取り消せます。これは過渡解析が棄却したステップで
  すでにしていることです。
- **kirimaspice に要るもの**（ブリッジより前に）：区切って進められ、最後の
  区切りを取り消せる過渡解析（M1）と、境界の素子、つまりデジタル→アナログの
  電源とアナログ→デジタルのしきい値（M2）。ブリッジが M3、両側を一つにした
  波形が M4、実数値の接続が M5 です。

## 現状

- **kirimaspice。** [FAQ](../FAQ.ja.md#kirimaspice-と-kirimasim-の関係は) と
  [用語集](../GLOSSARY.ja.md) は協調シミュレーションを後の目標としており、
  計画はありませんでした。過渡解析は 1 回の呼び出し
  `TransientSolver::solve(t_start, t_stop, timestep)` で走ります。プログラムは
  固定ステップを使い、電源のブレークポイントで区間を終えて、そこから後退
  オイラーのステップで積分をやり直します。失敗したステップはデバイスの
  `save_state` と `restore_state` で取り消します。適応ステップの経路はライブラリに
  だけあり、まだ正しくありません（[TODO 2](../../TODO.ja.md#2-解析)）。静的な状態が
  あり、ソルバーが `const CircuitGraph&` のデバイスを変えます
  （[アーキテクチャ](../ARCHITECTURE.ja.md#設計がまだ意図どおりでない箇所)）。
  また `src/solvers/dc_solver.cpp` は実行中にデバッグ出力のための環境変数を
  読みます。パーサーに `A` 素子はありません。
- **kirimasim。** README はアナログとミックスドシグナルのシミュレーションを
  言語の対象外としています。今の VPI の範囲（`78813921` の
  `docs/notes/vpi-execution.md` と `vpi-p1-proposal.md` で確認）：`--vpi` での読み込み、
  Pre-Active の `cbAfterDelay` と `cbNextSimTime`、NBA の後の `cbReadWriteSynch`、
  Postponed の `cbReadOnlySynch`、実際に値が変わるたびに同期して呼ばれる
  `cbValueChange`、変数への遅延なし・慣性遅延・伝送遅延の書き込み、
  `vpi_remove_cb`、実数値、`vpi_get_vlog_info`。ネットの部分・遅延付きの書き込み、
  `vpiFinish`、ほかのオブジェクトの種類は P5.6 で入ります。Python からの
  プロセス制御は P9（提案、未承認）、ライブラリとしての埋め込み（`lib-create`）は
  P6 にあります。
- **境界の持ち主がいません。** どちらのリポジトリにも置き場所がなく、この
  計画がそれを決めます。

## よそから取り入れた考え

読んだのは文書だけで、コードは読んでいません。それぞれ、何に使ったかを書きます。

- **ngspice マニュアル、バージョン 47（2026-08-11）。** 第 8 章の `d_cosim`
  コードモデルは、Verilog のシミュレーション（Verilator か Icarus Verilog の
  `libvvp`）を ngspice の中に持ち、ngspice が主導します。マニュアルはこうした
  下位シミュレーションを、時間ステップを捨てられないものとし、Verilog の
  時間精度を過渡解析のステップより十分小さくするよう求めています。ブリッジは
  `dac_bridge`（8.3.1）が `out_low` 0、`out_high` 1、`out_undef` 0.5、
  `input_load` 1 pF、`t_rise` 1 ns、`t_fall` 1 ns、`adc_bridge`（8.3.2）が
  `in_low` 0.1、`in_high` 0.9、`rise_delay` 1 ns、`fall_delay` 1 ns です。
  使ったもの：戻れないのはデジタル側だという扱いと、ブリッジのパラメータの
  名前と既定値（決定 D3）。
- **SpiceBind**（BSD-3-Clause、README のみ）。ngspice を HDL シミュレータに
  埋め込む VPI プラグインで、Icarus Verilog と Verilator で試されています。
  時間の関門でどちらのエンジンも先に進みすぎないようにし、HDL のイベントが
  アナログのステップの途中に来たときは、そのイベントで終わるようにステップを
  やり直します。使ったもの：方法 A の形と、やり直すステップ。
- **Verilog-AMS LRM 2.4.0**（Accellera、2014）。コネクトモジュール（7.5、7.6）と
  その自動挿入（7.8）、transition フィルタ（4.5.8）、監視イベント `cross`、
  `above`、`timer`、`absdelta`（5.10）、ミックスドシグナルのシミュレーション
  サイクルとその同期ループ（8.4、8.4.4、8.4.5）。第 8 節は見出しだけを読みました。
  以下はそれに依存せず、M3 の仕様を書く前に読みます。使ったもの：A/D と D/A の
  素子を小さなコネクトモジュールとして扱うことと、アナログの値を十分動いた
  ときだけ書くこと（M4）。

## 二つのシミュレータをつなぐ 3 つの方法

| | A. kirimasim のプロセス内のブリッジ（VPI） | B. ソケットでつなぐ 2 プロセス | C. kirimaspice が kirimasim を抱える |
| --- | --- | --- | --- |
| 主ループ | kirimasim | 別のドライバ | kirimaspice |
| kirimasim に要るもの | 今の VPI の範囲 | P9 の制御プロトコル（値の変化での停止を含む） | P6 の埋め込み（`lib-create`） |
| kirimaspice に要るもの | セッション API（M1、M2） | サーバーの奥のセッション API | セッション API |
| 1 回の同期の費用 | 関数呼び出し 1 回 | ソケットの往復 1 回（未測定） | 関数呼び出し 1 回 |
| 可能になる時期 | M2 の完了後 | P9 の承認と実装の後 | P6 の埋め込みの後 |

**勧めるのは A です。** 今の kirimasim にないものを求めず（[kirimasim に求めること](#kirimasim-に求めること)の
確認を除く）、同じセッション API が後で B と C にも使えます（クラッシュの
切り離しや、Python のドライバのため）。

## 時間の進め方

境界での時間は、kirimasim の全体の時間精度（`vpi_get(vpiTimePrecision, NULL)`）の
目盛りを数えた整数です。アナログの時刻はその数に精度を掛けたもので、点ごとに
一度だけ計算し、境界の点はすべて目盛りちょうどにあります。アナログの
セッションは最後に確定した点の状態を一つ保存し、それより後をすべて取り消せます。

1. **タイムスロットの終わり。** 両側が T0 にいます。アナログの点 T0 は確定し、
   kirimasim はスロット T0 の Postponed（`cbReadOnlySynch`）に来ています。
   ブリッジはすべての D/A 信号を読み、T0 での変化を加え（それぞれがブレーク
   ポイントで、ランプが始まり積分がやり直されます）、セッションを T0 から
   進めます。セッションは自分の次の点（既定は 1 ステップ。どこまで進めるかは
   ブリッジが選びます）、自分のブレークポイント、最初の A/D のしきい値の横断の
   いずれかで止まります。横断は素子の時間許容差の中で位置を求め、目盛りに
   切り上げます。着いた点を T1 とします。T1 はまだ確定していません。
2. **歩調を合わせる。** ブリッジは T1 − T0 後の `cbAfterDelay` を登録して戻ります。
   kirimasim は T1 より前のスロットを実行します。登録中のコールバックは、
   アナログ側に時間が残っている間、kirimasim が静止状態で終わるのも防ぎます。
3. **T1 より前に D/A の変化がない場合。** コールバックはスロット T1 の
   Pre-Active で呼ばれます。ブリッジは T1 を確定し、T1 での横断が与える A/D の
   値を書き込みます。kirimasim のプロセスはスロット T1 でそれを見ます。
   スロット T1 の終わりに、T1 から手順 1 をもう一度行います。
4. **T1 より前の Tx で D/A が変化した場合。** `cbValueChange` がそれを記録し、
   ブリッジはスロット Tx の `cbReadOnlySynch` を一度だけ登録します。スロット Tx の
   終わりに、ブリッジは T1 のコールバックを外し、アナログ側を T0 まで取り消し、
   ちょうど Tx まで進めて Tx を確定します。そのあと Tx から手順 1 を行い、変化を
   加えます。やり直した区間が Tx より前に横断を見つけた場合（短いステップは、
   長いステップが見つけなかった横断を見つけることがあります）、その横断は Tx に
   置き、数を記録します。

```mermaid
sequenceDiagram
    participant K as kirimasim（デジタル）
    participant B as ブリッジ（VPI ライブラリ）
    participant S as kirimaspice のセッション（アナログ）
    Note over K,S: 両側が T0
    K->>B: スロット T0 の終わり（cbReadOnlySynch）
    B->>S: T0 での D/A の変化を加えて進める
    S-->>B: T1 に到達（次の点か最初の A/D の横断）
    B->>K: T1 の cbAfterDelay を登録
    alt T1 より前に D/A の変化がない
        K->>B: スロット T1 の Pre-Active
        B->>S: T1 を確定
        B->>K: T1 での A/D の値を書き込む
    else T1 より前の Tx で D/A が変化
        K->>B: 値の変化、続いてスロット Tx の終わり
        B->>K: T1 のコールバックを外す
        B->>S: T0 まで取り消し、Tx まで進めて Tx を確定
    end
```

この手順から言えること：

- kirimasim は戻りません。アナログ側が戻るのは最後に確定した点までで、
  棄却したステップのためにすでに保存しているのと同じ種類の状態を、その点で
  持っておくことで戻ります。
- D/A 信号に触れないデジタルの動きは、アナログ側に何の費用もかけません。
  設計の中のクロックはアナログのステップを短くしません。クロックごとに変わる
  D/A 信号があれば、アナログのステップはその周期に制限されますが、これは
  どの順序でも避けられません。
- 区切りの終わりはすべて kirimasim のタイムスロットになります（歩調合わせの
  コールバック）。既定の 1 区切り 1 ステップなら、アナログのすべての点がそうです。
  そのため、アナログの値をちょうどその点で SystemVerilog の変数に書けます
  （M4、M5）。
- 1 つのスロットの中での D/A 信号の何度もの変化は、スロットの終わりの値として
  アナログ側に届きます。幅 0 のパルスは届きません。
- 結果は入力だけで決まります。スレッドは 1 つで、実時間を使いません。

**時刻 0。** アナログの動作点には D/A の値が要り、A/D の値は動作点から決まります。
方法は二つあります（決定 D6）。スロット 0 の終わりの D/A の値で動作点を解き、
A/D の値を 1 目盛り後に書き込む方法と、書き込みが許される `cbReadWriteSynch` で
スロット 0 の中を、どちらの側も変わらなくなるまで繰り返す方法です（回数に
上限を設け、超えたらエラー）。

**終わり。** アナログの停止時刻に来たら、ブリッジは歩調合わせをやめ、
kirimasim に `vpi_control(vpiFinish)` が入れば（P5.6）それで実行を終えます。
それまでは SystemVerilog のテストベンチが `$finish` を呼びます。kirimasim が
先に終わったときは、`cbEndOfSimulation` でブリッジがその時刻でアナログ側を
終え、出力を書きます。

## 境界の素子

- **D/A（デジタル→アナログ）。** 0、1、X、Z の値でノードを駆動します。0 と 1 は
  `out_low` と `out_high`、X は `out_undef` になり、Z では高い抵抗を通して
  ノードを放します（その値は決定 D5）。変化は今の値から `t_rise` または `t_fall` の
  間の直線のランプで、ランプの両端がブレークポイントです。ランプの途中の変化は、
  そのときの出力から新しいランプを始めます。
- **A/D（アナログ→デジタル）。** ノードの電圧を見て、`in_high` より上で 1、
  `in_low` より下で 0 を出します。その間では値を保つ（ヒステリシス）か X を出すか
  です（決定 D5）。`rise_delay` と `fall_delay` は kirimasim が値を見る前に足し
  ます。ブリッジは、アナログの点が確定してから伝送遅延付きで値を書き込みます。
- **ネットリストでの形**（決定 D3）。勧めるのは ngspice の `A` 素子と
  `dac_bridge`・`adc_bridge` のモデルで、パラメータの名前と既定値も ngspice に
  合わせます。kirimaspice は方言が分かれるところで ngspice に従うからです
  （[NETLIST_CONVENTIONS](../spec/NETLIST_CONVENTIONS.ja.md)）。ngspice にない
  パラメータ（横断の時間許容差、Z のときの抵抗）には独自の名前を付けます。
  これらの素子のデジタルノードが SystemVerilog の信号を指します（決定 D4）。
  M2 の前に ngspice-47 を走らせ、しきい値の間とランプの途中でブリッジが何を
  するかを、バージョンとともに記録します。

## マイルストーン

| マイルストーン | 作業 | 場所 | 前提 | 完了の条件 |
| --- | --- | --- | --- | --- |
| M1 | **過渡解析のセッション。** 開始、上限までの前進、最後の確定点までの取り消し、確定、終了。1 つのプロセスの中のいくつのセッションも状態を共有せず、実行中に環境変数を読まず、呼び出し元のスレッドで動く。まず固定ステップの経路から | kirimaspice | なし | すべての過渡解析の例と過渡解析のテストの回路が、1 回の呼び出しでも、シード付きの乱数の長さの区切りでも、区切りを取り消してやり直しても、同じ点と同じ値をビット単位で出す。交互に動かした 2 つのセッションが、それぞれ単独のときと同じ結果を出す |
| M2 | **境界の素子。** D/A と A/D の素子を、セッションを通して駆動し読む（C++ と、決定 D2 によっては C） | kirimaspice | M1 | D/A のランプで駆動した RC が解析解と一致する。RC の充電の A/D の横断が RC·ln(V/(V − V<sub>th</sub>)) から時間許容差の中にある。しきい値の間の振る舞いが決定どおり。ngspice の参照実行が記録してある |
| M3 | **ブリッジ。** 上の手順を持つ VPI ライブラリ。信号の名前、ネットリストとスコープを plusarg（`vpi_get_vlog_info`）で渡す | 決定 D1 による | M2、今の kirimasim の VPI | 弛張発振器（SystemVerilog のインバータ、kirimaspice の RC、しきい値 V<sub>L</sub> と V<sub>H</sub> の間で値を保つ A/D）の周期が、理想的な D/A の端で RC·[ln((V<sub>DD</sub> − V<sub>L</sub>)/(V<sub>DD</sub> − V<sub>H</sub>)) + ln(V<sub>H</sub>/V<sub>L</sub>)] になる。正弦波を受けるコンパレータが解析的な端の時刻を出す。SAR ADC が一組の入力に理想のコードを出す。同じブリッジを Icarus Verilog 13.0 に読み込ませると同じデジタル出力を 1 目盛りまで一致して出し、違いにはそれぞれ根拠がある。同期の回数と 1 回の時間を測る（測る前に目標は置かない） |
| M4 | **一つの波形。** 選んだアナログのノードを、アナログの各点で（または設定した量より動いたときだけ）ブリッジのモジュールの SystemVerilog の `real` 変数に書き、kirimasim の VCD や FST に両側が入り、Surfer（kirimasim の P13）で一緒に見られるようにする | ブリッジ | M3 | FST のアナログの値が、同じ時刻のセッションの値と等しい。量の設定をその境目でテストする |
| M5 | **実数値と双方向の接続。** SystemVerilog の `real` で電圧源を駆動する。ノードの電圧を `real` に標本化する。`inout` のピン | ブリッジ、kirimaspice | M3 | M2、M3 と同じく解析解のあるテスト |

後の話で、ここでは計画しないもの：[TODO 2](../../TODO.ja.md#2-解析) が済んだあとの
アナログの適応ステップ、kirimasim の P11 のスナップショットでデジタル側を先に
進めて巻き戻すこと、P9 を使う方法 B、1 つの設計の中の複数のアナログブロック。

## kirimasim に求めること

M1 から M3 まで、kirimasim のリポジトリは何も変わりません。M3 はまず、VPI の
次の振る舞いを小さなプローブで確かめ、足りないものがあれば kirimasim に Issue を
立て、P5.6 の VPI のテストとして頼みます。

1. `cbReadOnlySynch` のコールバックから、後の時刻の `cbAfterDelay` を登録できる
   （未確認）。
2. `cbAfterDelay` のコールバックでの書き込みを同じスロットのプロセスが見る。
   伝送遅延付きの書き込みがその時刻に届く。
3. 登録中の `cbAfterDelay` に `vpi_remove_cb` が効く。
4. 登録中の `cbAfterDelay` があると、静止状態でシミュレーションが終わらない。
5. ブリッジのモジュールの変数とネットに `cbValueChange` が効く。
6. 実行の終わりのための `vpi_control(vpiFinish)`（P5.6）。

ブリッジが書くのは自分のモジュールの変数だけで、それが継続代入で設計を駆動
します。そのため、kirimasim にまだないネットへの書き込みは要りません。

## 人が決めること

| | 決めること | 選択肢 | 勧めるもの |
| --- | --- | --- | --- |
| D1 | ブリッジの置き場所 | (a) 新しいリポジトリ kirimasim-ams（仮の名前）、Apache-2.0 WITH LLVM-exception。(b) kirimaspice の任意のディレクトリ。(c) kirimasim | (a)：両方に依存し、kirimasim はアナログを対象外にしているため |
| D2 | セッション API の境界 | C++ API の上に、`CLAUDE.md` が予定している `kirimaspice_` の名前の C の境界を置く。または C++ だけ | C：VPI ライブラリは C で、Python も `ctypes` で C を呼べるため |
| D3 | ネットリストでの境界の素子の形 | ngspice の `A` 素子と `dac_bridge`・`adc_bridge`。または kirimaspice 独自のディレクティブ | ngspice の形。NETLIST_CONVENTIONS の改訂として記録する |
| D4 | デジタルノードが SystemVerilog の信号を指す方法 | plusarg で渡す 1 つのスコープの中の名前を、大文字小文字を区別せずに比べる（kirimaspice はノード名を小文字で書くため）。大文字小文字だけが違う 2 つの名前はエラー。または対応表のファイル | M3 ではスコープ。ファイル形式もパーサーも要らないため |
| D5 | 境界での値 | しきい値の間の A/D：値を保つか X か。Z のときの抵抗。横断の時間許容差の既定値 | M2 の ngspice の参照実行の後で決める |
| D6 | 時刻 0 | A/D の値を 1 目盛り遅らせる。またはスロット 0 の中で繰り返す | 上限付きの繰り返し |
| D7 | ブリッジの素子を含むネットリストを `kirimaspice` 単独で走らせたとき | エラー。またはデジタル入力をある値に固定 | ブリッジが要ると書いたエラー |

この計画が必要とするほかの承認：この計画そのもの、M3 の比較のための CI への
Icarus Verilog のインストール（新しいツール）、D1 で (a) を選ぶなら新しい
リポジトリ。M1 と M2 は依存を増やしません。

### 決まったこと

2026-12-06 に `ba1d2f9` を基に記録しました。そのコミットのコードが実装しているとおりに、人が承認しました。
同じ日のうちに、D1 も、ブリッジを置いているリポジトリとして記録しました。

| | 採ったもの | このリポジトリでの場所 |
| --- | --- | --- |
| D1 | (a)。[kirimasim-ams](https://github.com/kurochan001/kirimasim-ams)。2026-12-02 から公開、Apache-2.0 WITH LLVM-exception | 別のリポジトリ |
| D2 | C++ API の上の C | `include/kirimaspice/transient.h`、ライブラリ `kirimaspice_c` |
| D3 | ngspice の `A` 素子と `adc_bridge`・`dac_bridge`。[NETLIST_CONVENTIONS](../spec/NETLIST_CONVENTIONS.ja.md#6-混合信号の境界素子) の規則 6（2026-12-06 に承認） | `src/parser/netlist_parser.cpp`、`src/devices/bridge.cpp` |
| D4 | 1 つのスコープ。ブリッジに `+ams_scope` で渡す。セッションはデジタルの名前を大文字小文字を区別せずに比べ、大文字小文字だけが違う 2 つの名前はエラー（`MixedSignal.RejectsMismatchedPortsAndMultipleDrivers`） | `src/solvers/transient_session.cpp` |
| D5 | 規則 6 のとおり。しきい値が通常の順ならその間は X、逆にすると直前の値を保つ。Z の `r_z` は 1 TΩ、`cross_tol` は 1 ps | `src/devices/bridge.cpp` |
| D6 | スロット 0 の中での繰り返し。ブリッジが行い、動作点は 64 回までです（kirimasim-ams の `src/bridge.cpp`）。セッションは初期の駆動を動作点に使う | `kirimaspice_transient_begin_with_inputs` |
| D7 | ブリッジを名指しするエラー。`kirimaspice` は `A1 requires a mixed-signal session` と出して、終了コード 2 で終わる | `src/main.cpp` |

ほかの承認のうち、このリポジトリの CI は Icarus Verilog をインストールしていません。kirimasim-ams の CI が
Icarus Verilog 13.0 をビルドし、両方のホストで比べています。D1 (a) の新しいリポジトリは kirimasim-ams です。

## 範囲外

- Verilog-AMS の言語、HDL で書いたアナログの振る舞い、ディシプリンによる
  コネクトモジュールの自動挿入。
- VHDL、および kirimasim と Icarus Verilog（M3 の比較だけに使う）以外の
  シミュレータ。商用シミュレータは走らせず、比べもしません。
- kirimaspice 自身での波形形式の共有（raw や FST の書き出し）。M4 は新しい依存なしに、
  kirimasim の書き出しを通して一つの波形にします。

## 出典

- ngspice マニュアル、バージョン 47、8.3.1 節と 8.3.2 節、第 8 章の `d_cosim`
  モデル：<https://ngspice.sourceforge.io/docs/ngspice-47-manual.pdf>
- ngspice、「Co-simulation Verilog – ngspice, example SAR ADC」（2024-01-11）：
  <https://ngspice.sourceforge.io/docs/others/Verilog-CoSim.pdf>
- SpiceBind の README：<https://github.com/themperek/spicebind>
- Verilog-AMS Language Reference Manual 2.4.0（Accellera、2014）、The Designer's
  Guide Community にある写し：<https://designers-guide.org/verilog-ams/VlogAMS-2.4.0.pdf>
- kirimasim：[VPI の範囲](https://github.com/kurochan001/kirimasim/blob/main/docs/notes/vpi-execution.ja.md)、
  [VPI の取り決め](https://github.com/kurochan001/kirimasim/blob/main/docs/notes/vpi-p1-proposal.ja.md)、
  [P5 の計画](https://github.com/kurochan001/kirimasim/blob/main/docs/notes/p5-plan.ja.md)、
  [P9 の計画](https://github.com/kurochan001/kirimasim/blob/main/docs/notes/p9-simulation-control-plan.ja.md)、
  [P13 の計画](https://github.com/kurochan001/kirimasim/blob/main/docs/notes/p13-waveform-viewer-plan.ja.md)
