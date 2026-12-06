# デジタル・アナログ混在シミュレーション

[English](MIXED_SIGNAL.md) · [文書の案内](README.ja.md) · [当初の開発計画](notes/mixed-signal-cosim-plan.ja.md)

たとえば GPIO を解放すると、デジタル回路の出力はその時刻にハイインピーダンス（Z）になります。一方、端子電圧はプルアップ抵抗を通して徐々に上がります。受信側がいつ 1 を読むかを求めるには、論理イベントと回路の電圧を同じ時間軸で扱います。これが**デジタル・アナログ混在シミュレーション**（アナログ・デジタル混在、ミックスドシグナル）です。

kirimasim が SystemVerilog のイベントを進め、kirimaspice が SPICE ネットリストの電圧・電流を計算します。この二つのシミュレータを同期させる方式を**協調シミュレーション**と呼びます。以下は 2026-12-03 に検証した M1〜M5 の動作で、2026-12-06 に kirimaspice `60c52d5` と照らし合わせました。

## 何をどちらに渡すか

![左が SystemVerilog、右が kirimaspice。上の矢印は論理値・実数による駆動、下の矢印は論理判定・確定電圧の読み戻しを表す。](figures/mixed-signal-bridge.svg)

VPI（Verilog Procedural Interface）ブリッジは HDL ホストに読み込むプラグインです。このプラグインは、専用のリポジトリ [kirimasim-ams](https://github.com/kurochan001/kirimasim-ams) にあります（[計画](notes/mixed-signal-cosim-plan.ja.md#決まったこと)の決定 D1）。以下の plusarg は、そのプラグインのものです。ブリッジが C API を呼ぶと、その下の C++ 過渡解析セッションが固定ステップで回路を解きます。FST 波形ファイルを書くのはデジタル側のホストで、以下の FST の例では kirimasim を使います。

| 渡したいもの | 接続方法 | 受け手に届く値 |
| --- | --- | --- |
| 論理出力 → アナログ端子 | `dac_bridge` | 0・1・X を電圧に変換。Z では端子が高抵抗を介して接地され、外部回路で電圧が決まる |
| アナログ端子 → 論理入力 | `adc_bridge` | 通常のしきい値順では中間電圧は X。逆順ではヒステリシスが働き、しきい値の間は直前値を保持する |
| HDL の `real` → 電源 | `+ams_drive=Vbias:stimulus` | 独立 DC 電圧源 `Vbias` に `stimulus` の値を V 単位で与え、次の変更まで保持する |
| アナログ電圧 → HDL の `real` | `+ams_probe=vin:vin` | アナログ節点の確定電圧を HDL 変数に書く。`+ams_delta` を指定すると、前回書いた値との差が指定電圧を**超えた**ときに更新する |

`+ams_scope` はデジタル信号を探すモジュールのインスタンスを指定します。`A` 素子のデジタル端子名は、その直下で大文字小文字を区別せず照合します。独立電圧源を実数で駆動する場合は、初期値も動作点に反映されます。[境界素子の書式と既定値](spec/NETLIST_CONVENTIONS.ja.md#6-混合信号の境界素子)

## 正弦波がしきい値を横切る時刻を見る

次の 2 ファイルを同じディレクトリに保存します。入力は振幅 1 V、周波数 1 MHz の正弦波です。しきい値を両方とも 0.25 V、伝搬遅延を 0 にすると、デジタル出力 `q` が変わる時刻を解析解から直接確認できます。

**comparator.cir**

```spice
Sine comparator
Vsig vin 0 SIN(0 1 1Meg)
Aread [vin] [q] cmp
.model cmp adc_bridge(in_low=.25 in_high=.25 rise_delay=0 fall_delay=0 cross_tol=.1p)
.tran 4n 2u
.end
```

**comparator.sv**

```systemverilog
`timescale 1ps/1ps
module top;
  reg q;
  real vin;
  always @(q) $display("%0d ps  q=%b", $time, q);
  final $display("Final probe voltage: %g V", vin);
endmodule
```

kirimasim とビルド済みの VPI ブリッジがある環境で、`VPI_PLUGIN` にプラグインの実際のパスを設定し、2 ファイルのあるディレクトリで実行します。ブリッジから kirimaspice の共有ライブラリと SuiteSparse をロードできることが前提です。

```sh
kirimasim --top=top --vpi="$VPI_PLUGIN" --wave=comparator.fst comparator.sv \
  +ams_scope=top +ams_netlist=comparator.cir +ams_probe=vin:vin
```

1 周期目の立ち上がりは `asin(0.25)/(2πf)` ≈ 40,215.31 ps、立ち下がりは 459,784.69 ps です。kirimasim と Icarus Verilog 13.0 はいずれも **40,216 ps** と **459,785 ps** を出力しました。`surfer comparator.fst` で `top.vin` と `top.q` を並べると、電圧がしきい値を横切るたびに論理が切り替わる様子を確認できます。

kirimaspice 単体で確認する場合は、構成済みのビルドで次を実行します。`MixedSignal` は RC の解析解、しきい値、遅延などを、`transient_c_api` は C からの駆動と読み戻しを検証します。`A` 素子を使うネットリストを動かすには、セッションに接続するホストが必要です。[C API の組み込み手順](USER_MANUAL.ja.md#過渡解析を別のプログラムから使う)

```sh
cmake --build build --target test_transient_session test_transient_c
ctest --test-dir build -R '^(MixedSignal[.]|transient_c_api$)' --output-on-failure --no-tests=error
```

## 入力がアナログステップの途中で変わったら

![デジタル時間は T₀ から右に進む。アナログ側が T₁ まで仮計算した後、手前の Tₓ で入力が変わると、T₀ から Tₓ までは古い入力で解き直し、Tₓ から新しい入力を使う。](figures/mixed-signal-replay.svg)

1. **時刻 T₀** で両側の状態が確定します。アナログ側は次の点 T₁ まで仮計算し、ブリッジは HDL ホストに T₁ のコールバックを予約します。そのまま T₁ に達すれば仮計算を確定できます。
2. **T₀ < Tₓ < T₁** で入力が変わると、予約を取り消します。アナログ側は `rollback` で素子の履歴を T₀ に戻し、**古い入力**で Tₓ まで解き直して確定します。この処理を HDL の書き込み可能なフェーズで行うため、再計算で見つかった A/D 変化を同じ時刻に通知できます。
3. **Tₓ のスロットの終わり**に、落ち着いたデジタル入力と実数入力を読みます。ここから先の積分に新しい値を使います。A/D 通知はアナログ点の確定後に行い、交差時刻に伝搬遅延を足して HDL の時間目盛りに切り上げます。

時刻 0 では、初期駆動値で解いた動作点の A/D 出力が、その時刻の HDL 入力を再び変えることがあります。両側が落ち着くまで同じ時刻で反復し、64 回の動作点計算でも落ち着かなければエラーになります。

## 双方向 GPIO の駆動と解放

![出力イネーブルが D/A に pad または Z を選ぶ。直列抵抗の先のバスにはプルアップ抵抗と負荷容量があり、A/D がバスから読み取った値を弱い強度で HDL 端子に返す。](figures/mixed-signal-gpio-circuit.svg)

1 V の電源からバスに 1 kΩ のプルアップ抵抗、バスと接地の間に 1 nF の負荷を接続します。デジタル出力は別の 1 kΩ を通してバスを Low に駆動します。出力イネーブルを解除すると D/A は Z になり、バスは充電されます。A/D は常にバスを監視し、弱い駆動強度で HDL の端子に値を返します。複数のデジタル出力が同じ端子を駆動するときは、いずれかが駆動中であることを出力イネーブルで知らせます。

![解放時刻を横軸の 0 とした GPIO 波形。上はバス電圧の解析解、下は実測した sense。電圧は Low 駆動中に 0.65 V を下回り、解放の約 0.675 µs 後に 0.75 V まで回復する。](figures/mixed-signal-gpio.svg)

| 区間 | バスで起きること | HDL での観測 |
| --- | --- | --- |
| Low を駆動 | 2 本の 1 kΩ で分圧し、電圧は時定数 0.5 µs で 0.5 V に近づく | `pad` は 12,345 ps で直ちに 0。`sense` は電圧が 0.65 V に下がる 614,334 ps で 0 |
| 2,012,345 ps で解放 | 解放時の電圧は約 0.509 V。主にプルアップ抵抗を通して時定数約 1 µs で 1 V に近づく | 電圧が 0.75 V に達すると `sense` と `pad` がともに 1。実測 **2,687,008 ps**、解析解 **2,687,006.74 ps** |

ここでは `in_low=.75 in_high=.65` と逆順に設定し、立ち上がりと立ち下がりで異なるしきい値を使います。図の横軸は解放からの相対時刻、表はシミュレーション開始からの絶対時刻です。

## 何を照合したか

| 段階 | 確認できた動作 |
| --- | --- |
| M1・M2 — セッションと境界素子 | 一括・分割・巻き戻し後の過渡波形を照合。D/A ランプと A/D しきい値を解析解および ngspice-47 の参照回路で検証 |
| M3 — ホストとの同期 | kirimasim と Icarus Verilog 13.0 で、正弦波比較器・RC 発振器の遷移時刻と 3 ビット SAR ADC の全 8 コードが一致 |
| M4 — 波形記録 | RC 回路の 11 確定時刻で FST の電圧を C API と照合。指定した電圧差の境界と HDL の途中終了も検証 |
| M5 — 実数と双方向端子 | 実数電圧源 1 個で 322 点を照合し、RC 解析解との最大誤差は 3.51 µV。2 個の電源の同時変更は 300 点で一致。GPIO の解放は上表のとおり |

macOS arm64 と Ubuntu aarch64 で、kirimaspice `9b1e259`、kirimasim `e8812898f6c5`、Icarus Verilog 13.0 を使い、両ホストのデジタル遷移と実数電圧を照合しました。kirimasim が各 OS で書いた 7 個の FST からも同じ時刻・値を読み戻せました。2026-12-06 に macOS arm64 の kirimaspice `60c52d5` で、`MixedSignal` と `transient_c_api` のテストは成功し、上の比較器のネットリストを C API で動かすと、0.25 V を 40,215.33 ps と 459,784.73 ps で横切りました。ホストとの実行はやり直していません。[境界素子のテスト](../tests/unit/test_mixed_signal.cpp) · [C からの呼び出し例](../tests/unit/test_transient_c.c)
