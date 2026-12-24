# 例題

[English](README.md) · [プロジェクトの README](../README.ja.md) · この文書は英語版を正とします。日本語版はその訳で、両者が食い違う場合は英語版に従います。

機能を 1 つずつ見せる小さなネットリストです。どれにも解析解があり、CTest がそれぞれを実行して、
表に書いたその例の許容誤差の範囲で解析解と比べます（`tests/scripts/test_examples.py`、テスト `example_*`）。
別記のない実測値は、はじめの 6 例が 2026-12-06 のコミット `60c52d5`、続く 7 例が 2026-12-23 の `c8575ad`、最後の 3 例が
2026-12-24 に実行したときのものです。CTest が比べるのは解析解で、これらの桁ではありません。[ビルド](../docs/USER_MANUAL.ja.md#ビルド)してから、ソースの最上位で
例を実行します。

| ファイル | 見せるもの | 解析 | 確かめる量 | 解析解 | プログラム | CTest の許容誤差 |
| --- | --- | --- | --- | --- | --- | --- |
| [test_simple_divider.sp](test_simple_divider.sp) | [ユーザーマニュアル](../docs/USER_MANUAL.ja.md#最初のシミュレーション)の最初の実行 | 動作点 | V(n2) | 1.65 V | 1.65 V | 1e-6 V |
| [params_subckt.sp](params_subckt.sp) | `.PARAM`、`.FUNC`、パラメータ付きのサブ回路 | 動作点 | V(out) | 1.33333 V | 1.33333 V | 1e-5 V |
| [diode_iv.sp](diode_iv.sp) | `.MODEL`、DC スイープ、電源の電流の符号 | DC スイープ | 0.6 V の i(v1) | −1.18719×10⁻⁴ A | −1.18719×10⁻⁴ A | 相対 1e-6 |
| [rc_step.sp](rc_step.sp) | `PULSE` 電源と raw 出力 | 過渡解析 | 1 ms の V(out) | 0.632121 | 0.632105 | 5e-5 |
| [rc_discharge.sp](rc_discharge.sp) | `UIC` 付きの `.IC` と、積分法 | 過渡解析 | 1 ms の V(out) | 0.367879 | 0.367895（trap） | 5e-5（trap）、1e-4（gear）、3e-3（euler） |
| [rc_lowpass_ac.sp](rc_lowpass_ac.sp) | AC 解析の入力と AC の CSV | AC | 1 kHz の \|V(out)\| | −16.0722 dB | −16.0722 dB | 1e-6 dB |
| [rlc_step.sp](rlc_step.sp) | オーバーシュート、`.MEASURE`、`.PZ` | 過渡解析、極 | V(out) の最大値 | 1.526621 V | 1.526567 V | 3e-4 V |
| [rc_step_param.sp](rc_step_param.sp) | 三つの容量についての `.STEP` | 過渡解析 | 1 µF での t50 | 0.693147 ms | 0.693161 ms | 5e-8 s |
| [square_fourier.sp](square_fourier.sp) | `.FOUR`、高調波と THD | 過渡解析 | V(out) の第 3 高調波 | 0.067106 V | 0.067108 V | 3e-5 V |
| [rc_noise.sp](rc_noise.sp) | `.NOISE`、密度と合計 | 雑音解析 | 1 kHz〜100 GHz の V(out) | 64.341 µV | 64.3235 µV | 相対 1e-3 |
| [tline_reflection.sp](tline_reflection.sp) | 整合していない無損失線路 `T` | 過渡解析 | 15 ns の V(far) | 1 V | 1 V | 1e-9 V |
| [mos_amplifier.sp](mos_amplifier.sp) | 一つの回路に五つの解析 | `.OP`、`.TF`、`.DC`、`.TRAN`、`.AC` | 利得 | −3.12767 | −3.12767 | 相対 1e-5 |
| [cmos_inverter.sp](cmos_inverter.sp) | NMOS と PMOS、`.MEASURE` による遅延 | `.DC`、過渡解析 | 切り替わる電圧 | 0.9 V | 0.9 V | 1e-6 V |
| [lowpass_sparam.sp](lowpass_sparam.sp) | `.SP`、`.PORT` と Touchstone のファイル | S パラメータ | 1 GHz の \|S21\| | 0.707107 | 0.707106 | 2e-6 |
| [rc_monte_carlo.sp](rc_monte_carlo.sp) | `.MC`、`gauss` と、各回の CSV | AC を 2000 回 | カットオフ周波数の標準偏差 | 85.7 Hz（線形の見積もり） | 86.1 Hz | 5 Hz |
| [divider_worst_case.sp](divider_worst_case.sp) | `.WCASE`、`.OPTIMIZE`、`.PARAM` | 動作点、9 通りの組み合わせ、探索 | 5 % の部品での V(out) の最大 | 3.42131 V | 3.42131 V | 1e-5 V |
| [bandgap_reference.sp](bandgap_reference.sp) | `.DC TEMP` と `M=` | 温度の DC スイープ | 125 °C での V(p) − V(e) | 71.3455 mV | 71.3454 mV | 1e-6 V |

## 分圧回路

![VDD の正端子は n1、負端子はグラウンド 0。1 kΩ の抵抗 R1 と R2 の中点 n2 は 1.65 V。矢印は I(VDD) の正方向を示す。](../docs/figures/voltage-divider.svg)

```sh
build/kirimaspice examples/test_simple_divider.sp
```

3.3 V に 1 kΩ の抵抗を 2 つつなぐので、`V(n2) = 1.65 V`、`I(VDD) = -0.00165 A` です。電圧源の電流は
`+` 端子に流れ込む向きを正とするので、電流を供給する電源は負の値になります
（[NETLIST_CONVENTIONS](../docs/spec/NETLIST_CONVENTIONS.ja.md) の規則 3）。

## パラメータ、関数、サブ回路

![V1 は 2 V。1 kΩ の R1 と 2 kΩ の R2 で分圧し、out は 1.33333 V。サブ回路 DIV のインスタンス X1 は、同じ 2 V を 3 kΩ と 1 kΩ で分圧し、xout は 0.5 V。](../docs/figures/params-subckt.ja.svg)

```sh
build/kirimaspice examples/params_subckt.sp
```

`VH = HALF(VIN) = 2 V` が 1 kΩ と 2 kΩ の分圧回路を駆動するので、`V(out) = 1.33333 V` です。`X1` は
`RTOP=3k` を与えたサブ回路 `DIV` で、3 kΩ と 1 kΩ の分圧回路なので、`V(xout) = 0.5 V` です。`V1` は
2/3 mA + 1/2 mA を供給するので、`I(V1) = -0.00116667 A` です。`X` の行に書いたパラメータは、`.SUBCKT`
の行の既定値に代わります。

## ダイオードの I–V 特性

```sh
build/kirimaspice examples/diode_iv.sp --raw-out diode_iv.raw
```

![0.05 V から 0.8 V までのダイオードの電流を対数目盛りで描いた図。プログラムの点は解析解の曲線に乗り、59.6 mV ごとに 1 桁増える。0.1 V より下では、GMIN が接合と同じくらいの電流を流す。](../docs/figures/diode-iv.ja.svg)

プログラムはスイープの要約しか表示しないので、値は raw ファイルにあります。27 °C で `IS=1e-14`、`N=1` の
とき、電流は I = IS·(exp(V/V<sub>T</sub>) − 1) + GMIN·V（V<sub>T</sub> = kT/q = 25.865 mV。GMIN は SPICE が接合に
並列に入れる 10⁻¹² S）に従い、`i(v1)` は −I
です。スイープのどの点でも、プログラムはこの式と 100 万分の 1 より良く一致します。たとえば 0.6 V で
−1.18719×10⁻⁴ A、0.8 V で −0.270827 A です。ngspice-47 は −1.18720×10⁻⁴ A と −0.270830 A で、
0.1 V 以上では値に対して最大 1.1×10⁻⁵ の差があります。これが ngspice の k と q の値によるものかは未確認です。
電流が約 10⁻¹³ A の 0.05 V では、ngspice-47 のスイープは既定のオプションで −6.93×10⁻¹⁴ A、
`.OPTIONS ABSTOL=1e-20` ではプログラムと同じ −1.09110×10⁻¹³ A です（2026-12-06 に実行）。約 0.73 V より上では、
SPICE と同じく、Newton 法の 1 回ごとに接合電圧が動く幅を制限しますが、収束した結果は式のとおりです。

## RC のステップ応答

```sh
build/kirimaspice examples/rc_step.sp --raw-out rc_step.raw
```

![キャパシタの電圧が 0 V から 1 V へ近づく。プログラムの点は 1 − exp(−t/RC) の曲線に乗り、1 ms で 0.632105 V を通る。](../docs/figures/rc-step-response.ja.svg)

1 kΩ と 1 µF（RC = 1 ms）を 0 V から 1 V へのステップで駆動します。理想ステップなら 1 ms で
1 − e⁻¹ ≈ 0.632121 V です。例題の入力は 1 ns で立ち上がります。既定の台形則、`tstep` = 10 µs での計算値は 0.632105 V です。

## RC の放電と積分法

```sh
build/kirimaspice examples/rc_discharge.sp --raw-out rc_discharge.raw
```

コンデンサは `.IC V(out)=1` により 1 V から始まります。`.TRAN` の行の `UIC` により、過渡解析は動作点では
なく `.IC` から始まります。`UIC` がないと、SPICE と同じく、過渡解析を始める動作点で V(out) を 1 V に固定し、過渡解析ではそれを外す
ので、結果は同じです（CTest が両方を確かめます）。

`.OPTIONS` の `METHOD` だけを変え、固定刻み 10 µs で測った値です（`4959c20`）。例題の指定は `trap` です。
1 ms の厳密値 $e^{-1}$ V との誤差は、表示用に丸める前に計算しました。

| `METHOD` | 方法 | 理論次数 | 1 ms の V(out) [V] | 絶対誤差 [V] |
| --- | --- | ---: | ---: | ---: |
| `euler` | BE | 1 | 0.36971121 | 1.83177e-3 |
| `trap` | TRAP | 2 | 0.36789468 | 1.52375e-5 |
| `gear` | BDF2 | 2 | 0.36791326 | 3.38212e-5 |
| `gear3` | BDF3 | 3 | 0.36790544 | 2.60034e-5 |
| `ndf2` | NDF2 | 2 | 0.36790015 | 2.07137e-5 |
| `tr_bdf2` | TR-BDF2 | 2 | 0.36789624 | 1.67985e-5 |

上の一覧の許容値は CTest がこの例題で検査する条件です。6 手法の精度の変化は
[刻みを半減した結果](../docs/TRANSIENT_ANALYSIS.ja.md#再現できる放電の検証)で比較できます。

## RC 低域通過フィルタ

```sh
build/kirimaspice examples/rc_lowpass_ac.sp -o rc_lowpass
```

`rc_lowpass_ac.csv` を開きます。入力が `AC 1` なので、`v(out)_mag_dB` を上段の利得、
`v(out)_phase_deg` を下段の位相と比較できます。AC のソルバーはノードからグラウンドへの
コンダクタンスを加えないので、CSV の値は理想 RC 回路と丸め誤差の範囲で一致します。

![RC 低域通過フィルタの 10 Hz～100 kHz の利得と位相。周波数とともに両方が低下し、遮断周波数の約 159 Hz では −3.01 dB、−45°。](../docs/figures/rc-lowpass-bode.svg)

実線は理想 RC 回路の解析解、白丸は AC の CSV から 10 Hz を起点に 5 点間隔で取り出した計算値です。

| 周波数 | 利得 | 位相 | 図と CSV の読み方 |
| --- | ---: | ---: | --- |
| 遮断周波数 ≈ 159.15 Hz | −3.010 dB | −45° | 縦の破線です。$1/(2\pi RC)$ で求めた周波数は、掃引点の間にあります。 |
| 1 kHz | −16.072 dB | −80.96° | `frequency` が 1000 Hz の行です。CTest が利得と位相を確認します。 |

## RLC のステップ応答

```sh
build/kirimaspice examples/rlc_step.sp --raw-out rlc_step.raw
```

![左：v(out) は 101.5 µs に 1.5266 V まで行き過ぎ、2 本の指数関数の包絡線の間で振動しながら 1 V に近づく。右：二つの極 −6325 ± j30984（毎秒）。](../docs/figures/rlc-step.ja.svg)

抵抗、インダクタ、キャパシタを直列につなぐと、抵抗が小さいときに振動します。二つの数で表せます。速さを表す
ω<sub>0</sub> = 1/√(LC) = 31623 /s と、減衰を表す ζ = (R/2)√(C/L) = 0.2 です。

| 量 | 式 | 解析解 | プログラム |
| --- | --- | ---: | ---: |
| 最大値 | 1 + exp(−πζ/√(1 − ζ²)) | 1.526621 V | 1.526567 V |
| 最大になる時刻 | π/(ω<sub>0</sub>√(1 − ζ²)) | 101.39 µs | 101.5 µs（0.5 µs 刻みの点） |
| 極 | −ζω<sub>0</sub> ± jω<sub>0</sub>√(1 − ζ²) | −6324.56 ± j30983.87 /s | −6324.555 ± j30983.87 /s |

図の左右は、同じことを表しています。極の実部は包絡線が減る速さ、虚部は振動の角周波数です。

## 三つの容量を一度に

```sh
build/kirimaspice examples/rc_step_param.sp --raw-out rc_step_param.raw
```

![0.5、1、2 µF の v(out)。0.5 V を通る時刻は 0.3466、0.6932、1.3863 ms。](../docs/figures/rc-step-param.ja.svg)

`.STEP param CVAL list 0.5u 1u 2u` は、値ごとにネットリストを 1 回ずつ実行し、`.MEASURE` は実行ごとに結果を
1 つ出します。V(out) がステップの半分に達するのは RC·ln 2 です。

| C | RC·ln 2 | `t50` |
| ---: | ---: | ---: |
| 0.5 µF | 0.346574 ms | 0.346601 ms |
| 1 µF | 0.693147 ms | 0.693161 ms |
| 2 µF | 1.386294 ms | 1.386300 ms |

raw ファイルには、値ごとのプロットが 1 つずつ入ります。

## 方形波の高調波

```sh
build/kirimaspice examples/square_fourier.sp
```

![左：方形波 v(in) と、角の取れた v(out)。右：第 1、3、5、7、9 高調波の振幅。高い高調波ほどフィルタで小さくなる。](../docs/figures/square-fourier.ja.svg)

0 V と 1 V の間の方形波は、平均値と、振幅 2/(πn) の奇数次の高調波の和です。RC フィルタの遮断周波数は基本波と同じ
1 kHz で、第 n 高調波を 1/√(1 + n²) 倍にします。`.FOUR 1k v(in) v(out)` は、過渡解析の最後の 1 周期から両方を求めます。

| 高調波 | V(in)、2/(πn) | V(in)、プログラム | V(out)、解析解 | V(out)、プログラム |
| ---: | ---: | ---: | ---: | ---: |
| 1 | 0.636620 | 0.636618 | 0.450158 | 0.450160 |
| 3 | 0.212207 | 0.212200 | 0.067106 | 0.067108 |
| 5 | 0.127324 | 0.127313 | 0.024970 | 0.024972 |
| 7 | 0.090946 | 0.090931 | 0.012862 | 0.012864 |
| 9 | 0.070736 | 0.070717 | 0.007811 | 0.007814 |

全高調波歪み（THD）は 42.88 % から 16.25 % に下がります。プログラムが数えるのは第 2〜9 高調波です。すべての高調波を
数えた方形波の THD は 48.34 % です。

## フィルタの熱雑音

```sh
build/kirimaspice examples/rc_noise.sp
```

![1、10、100 kΩ と 1 pF の出力の雑音の密度。抵抗が大きいほど高く始まり、早く下がる。合計はどれも約 64.3 µV。](../docs/figures/rc-noise.ja.svg)

1 kΩ の抵抗の雑音は、27 °C で √(4kTR) = 4.0714 nV/√Hz で、プログラムの値は 4.07137 です。すべての周波数で足し合わせた
キャパシタの雑音は √(kT/C) = 64.374 µV で、**この式に R はありません**。R が大きいと、雑音は大きくなりますが、帯域が
狭くなるためです。図では三つの抵抗で確かめています。プログラムが足し合わせるのは、掃引した 1 kHz〜100 GHz だけです。

## 線路の反射

```sh
build/kirimaspice examples/tline_reflection.sp --raw-out tline.raw
```

![回路（25 Ω の電源、50 Ω で 10 ns の線路、150 Ω の負荷）、両端の間を往復する波とその振幅、階段状に 0.857 V へ近づく両端の電圧。](../docs/figures/tline-reflection.ja.svg)

電源は 50/(25 + 50) = 2/3 V の波を線路に送ります。両端では、波の一部が (R − Z0)/(R + Z0) の割合で戻ります。負荷側で
1/2、電源側で −1/3 です。端の電圧は波が着くと変わり、20 ns 後に次の波が着くまでそのままです。

| 端に着いた波 | V(near) | V(far) |
| --- | ---: | ---: |
| 最初の波の前 | 0 V | 10 ns まで 0 V |
| 1 回目 | 0 ns から 0.666667 V | 10 ns から 1 V |
| 2 回目 | 20 ns から 0.888889 V | 30 ns から 0.833333 V |
| 3 回目 | 40 ns から 0.851852 V | 50 ns から 0.861111 V |
| 4 回目 | 60 ns から 0.858025 V | 70 ns から 0.856481 V |
| 最後 | 0.857143 V | 0.857143 V（150/175） |

負荷を 50 Ω にすると、反射はなくなります。デジタル信号の線路を整合させるのはこのためです。

## 一つの増幅器に五つの解析

```sh
build/kirimaspice examples/mos_amplifier.sp -o mos_amplifier --raw-out mos_amplifier.raw
```

![四つの図：回路と動作点、1 V での傾きが −3.13 の伝達特性、ゲートとドレインの正弦波、周波数に対する利得。3.128 の利得が 16.3 MHz で下がり始める。](../docs/figures/four-analyses.ja.svg)

それぞれの解析は、同じ回路に別のことを尋ねます。

| 解析 | 尋ねること | 答え | 手計算 |
| --- | --- | --- | --- |
| `.OP` | どこで落ち着くか | V(d) = 1.32029 V、47.97 µA | V(d) = 1.8 − R<sub>D</sub>·I<sub>D</sub> と二乗則 |
| `.TF` | 何倍に増幅するか | −3.12767、出力抵抗 9.78 kΩ | −g<sub>m</sub>(R<sub>D</sub> ∥ r<sub>o</sub>) |
| `.DC` | どの範囲で使えるか | 1 V での傾きがその利得。0.7 V より下ではオフ | しきい値 `VTO` |
| `.TRAN` | 信号はどんな形か | ゲートの 10 mV が、ドレインで −31.7〜+30.7 mV | 曲線がまっすぐなら ±31.2 mV |
| `.AC` | どの周波数まで使えるか | 16.27 MHz で −3 dB | 1/(2π·9.78 kΩ·1 pF) |

正弦波の上下の半波の大きさが違うのは、二乗則が曲線だからです。AC 解析ではこれは見えません。動作点での傾きだけを
使うためです。

## CMOS インバータ

```sh
build/kirimaspice examples/cmos_inverter.sp --raw-out cmos_inverter.raw
```

![左：インバータの伝達特性は 0.9 V で v(out) = v(in) の直線と交わる。右：入力のパルスと、127 ps 遅れて切り替わる反転した出力。](../docs/figures/cmos-inverter.ja.svg)

PMOS の幅が 2.5 倍なのは、`KP` が 2.5 分の 1 だからです。これで二つのトランジスタの強さがそろい、その対称性から三つの
結果が出ます。

| 測定 | 結果 | 理由 |
| --- | ---: | --- |
| `vm`：V(out) = V(in) となる電圧 | 0.9 V | 電源電圧の半分 |
| `tphl` と `tplh`：二つのエッジの遅延 | どちらも 127.19 ps | 同じ電流で `CL` を充電し、放電する |
| 掃引中の電源電流の最大値 | 0.9 V で 16.72 µA | 両方が導通する。二つのしきい値の外では、片方がオフ |

`.MEASURE ... TRIG ... TARG` は、二つの交差の間の時間を測ります
（[ユーザーマニュアル](../docs/USER_MANUAL.ja.md#解析を選ぶ)）。

## フィルタの S パラメータ

```sh
build/kirimaspice examples/lowpass_sparam.sp -o lowpass
```

2 行の `.port` が、3 次バターワースのローパスフィルタの両端に、50 Ω を通した電源を置きます。`.sp` は、周波数ごとの
S11、S21、S12、S22 を Touchstone のファイル `lowpass.s2p` に書きます。

| 周波数 | \|S21\| = 1/√(1 + (f / 1 GHz)⁶) | \|S11\| | 読み方 |
| --- | ---: | ---: | --- |
| 100 MHz | 1.0000（0.0 dB） | 0.0010 | 電力はほとんど通る |
| 1 GHz | 0.7071（−3.0 dB） | 0.7071 | 半分が通り、半分が戻る |
| 2 GHz | 0.1240（−18.1 dB） | 0.9923 | 通るのは 1.5 % |

抵抗のないフィルタは電力を失わないので、どの周波数でも |S11|² + |S21|² = 1 です。向きもないので S12 = S21 です。
CTest は両方を確かめます。

## 部品のばらつき

```sh
build/kirimaspice examples/rc_monte_carlo.sp -o tolerance
```

R1 と C1 の標準偏差は 2 % と 5 % で、`gauss` で書いてあります。`.mc 2000 ac seed=1` が、2000 組の値で AC 解析を
繰り返し、測定 `fc` の統計を表示します。

![2000 回のカットオフ周波数のヒストグラム。1591.55 Hz を中心とする、線形の見積もりの正規分布の曲線に沿う。](../docs/figures/monte-carlo.ja.svg)

| 量 | 結果 | 見積もり |
| --- | ---: | --- |
| 公称値でのカットオフ | 1591.55 Hz | 1/(2πRC) |
| 平均 | 1594.4 Hz | 1591.55 × (1 + 0.02² + 0.05²) = 1596.2 Hz。2000 回での誤差は ± 1.9 Hz |
| 標準偏差 | 86.1 Hz | 1591.55 × √(0.02² + 0.05²) = 85.7 Hz。誤差は ± 1.4 Hz |

大部分はキャパシタによるものです。R のばらつきがなくても 79.6 Hz が残ります。各回のカットオフ周波数は、ファイル
`tolerance_mc.csv` にあります。

## 限界と、ちょうどよい値

```sh
build/kirimaspice examples/divider_worst_case.sp
```

5 % の抵抗で、5 V から 3.3 V を作る分圧回路です。`.wcase` は、それぞれの抵抗に下限、公称値、上限を与え、全部で
9 通りを調べます。

| 場合 | R1 | R2 | V(out) = 5 V × R2/(R1 + R2) |
| --- | ---: | ---: | ---: |
| 公称値（Nominal） | 5.1 kΩ | 10 kΩ | 3.31126 V |
| 最悪（Worst）、最大 | 4.845 kΩ | 10.5 kΩ | 3.42131 V |
| 最良（Best）、最小 | 5.355 kΩ | 9.5 kΩ | 3.19758 V |

続いて `.optimize` が、ちょうど 3.3 V になる R1 を探します。9 回の実行で 5151.52 Ω を見つけます。
R2 × (5/3.3 − 1) も同じ値です。

## 温度でほとんど変わらない電圧

![左：−40 °C から 125 °C までに、接合の電圧は 0.80 V から 0.53 V に下がり、2 つの接合の電圧の差の 9.2 倍は 0.38 V から 0.66 V に上がる。右：2 つの和の変化は 2.95 mV で、40 °C の付近で最大の 1.191 V になる。](../docs/figures/bandgap.ja.svg)

```sh
build/kirimaspice examples/bandgap_reference.sp
```

`.dc TEMP -40 125 5` は、回路の温度を掃引します。バンドギャップ基準電圧の原理を示す例です。

- `Q1` には 50 µA が流れます。その接合の電圧 V(p) は、1 °C につき約 1.65 mV 下がります。
- `Q2` にも同じ電流が流れますが、`M=8` で 8 個を並列に置いているので、1 個あたりは 8 分の 1 です。2 つの接合の電圧の差は
  (kT/q) ln 8 で、1 °C につき 0.179 mV 上がります。
- `E1` は、この差の 9.2 倍を V(p) に加えます。2 つの傾きが打ち消し合い、`vmax` は 1.19113 V、`vmin` は 1.18818 V に
  なります。残る変化は、V(p) の曲がりによるものです。

## 次に変えてみる

どの行も、例題を 1 か所だけ変えるもので、結果を先に計算できます。はじめの 6 行は 2026-12-20 に v0.0.1 で、残りは
2026-12-23 に `c8575ad` で、最後の 4 行は 2026-12-24 に実行した値です。

| もとの例題 | 変えるところ | 予想される結果 |
| --- | --- | --- |
| `test_simple_divider.sp` | `R2 n2 0 2k` | V(n2) = 3.3 × 2/3 = 2.2 V |
| `params_subckt.sp` | `X1 in xout DIV` とし、`RTOP=3k` を消す | 既定の 1 kΩ になり、V(xout) = 1 V |
| `diode_iv.sp` | `.TEMP 27 100` を足す | スイープが 2 回になる。`IS` は 27 °C での値なので、同じ電圧なら熱いほうが多く流れる |
| `rc_step.sp` | `.MEASURE TRAN t50 WHEN v(out)=0.5` を足す | RC·ln 2 = 0.693147 ms。プログラムの値は 0.693202 ms |
| `rc_step.sp` | `.tran 100u 5m` | 1 ms での誤差が約 100 倍になる（[表](../docs/FAQ.ja.md#tstep-はどのくらい小さくすればよいですか)） |
| `rc_lowpass_ac.sp` | `.MEASURE AC f3db WHEN vdb(out)=-3.0103` を足す | 1/(2πRC) = 159.15 Hz。スイープの 2 点の間から読む |
| `rlc_step.sp` | `R1 in a 63.2455532` | ζ = 1。オーバーシュートはなく、`vpeak` = 1 V |
| `square_fourier.sp` | パルス幅を `0.249999m` にする | 周期の 4 分の 1。4 と 8 を除く偶数次の高調波が現れる。第 2 高調波は 1/π = 0.31831 V |
| `rc_noise.sp` | `C1 out 0 2p` | √(kT/C) = 45.52 µV。100 GHz までのプログラムの値は 45.50 µV |
| `tline_reflection.sp` | `RL far 0 50` | 反射なし。両端とも 2/3 V になり、そのまま変わらない |
| `mos_amplifier.sp` | `RD vdd d 5k` | V(d) = 1.55748 V、利得 −1.59882 |
| `cmos_inverter.sp` | `MP` を `W=2u` にする | PMOS が弱くなる。`vm` = 0.811 V、立ち上がりの遅延は 127 ps から 279 ps になる |
| `lowpass_sparam.sp` | 両方のポートを `Z=100` にする | 1 GHz で \|S21\| = 2/√5 = 0.8944。フィルタがポートと合わなくなる |
| `rc_monte_carlo.sp` | C1 を `unif(100n, 0.05)` にする | ± 5 % の一様分布のほうが狭い。1591.55 × √(0.02² + 0.05²/3) = 55.9 Hz。プログラムの値は 55.8 Hz |
| `divider_worst_case.sp` | `VAR=r1:1%,r2:1%` | 許容差が 5 分の 1 なら、範囲も約 5 分の 1 になる。3.28882 V から 3.33355 V |
| `bandgap_reference.sp` | `M=16` とし、利得を 6.9 にする | V(ref) は同じ。6.9 × ln 16 = 9.2 × ln 8 |
