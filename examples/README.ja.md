# 例題

[English](README.md) · [プロジェクトの README](../README.ja.md) · この文書は英語版を正とします。日本語版はその訳で、両者が食い違う場合は英語版に従います。

機能を 1 つずつ見せる小さなネットリストです。どれにも解析解があり、CTest がそれぞれを実行して、
表に書いたその例の許容誤差の範囲で解析解と比べます（`tests/scripts/test_examples.py`、テスト `example_*`）。
別記のない実測値は、2026-12-06 にコミット `60c52d5` で実行したときのものです。CTest が比べるのは解析解で、
これらの桁ではありません。[ビルド](../docs/USER_MANUAL.ja.md#ビルド)してから、ソースの最上位で
例を実行します。

| ファイル | 見せるもの | 解析 | 確かめる量 | 解析解 | プログラム | CTest の許容誤差 |
| --- | --- | --- | --- | --- | --- | --- |
| [test_simple_divider.sp](test_simple_divider.sp) | [ユーザーマニュアル](../docs/USER_MANUAL.ja.md#最初のシミュレーション)の最初の実行 | 動作点 | V(n2) | 1.65 V | 1.65 V | 1e-6 V |
| [params_subckt.sp](params_subckt.sp) | `.PARAM`、`.FUNC`、パラメータ付きのサブ回路 | 動作点 | V(out) | 1.33333 V | 1.33333 V | 1e-5 V |
| [diode_iv.sp](diode_iv.sp) | `.MODEL`、DC スイープ、電源の電流の符号 | DC スイープ | 0.6 V の i(v1) | −1.18719×10⁻⁴ A | −1.18719×10⁻⁴ A | 相対 1e-6 |
| [rc_step.sp](rc_step.sp) | `PULSE` 電源と raw 出力 | 過渡解析 | 1 ms の V(out) | 0.632121 | 0.632105 | 5e-5 |
| [rc_discharge.sp](rc_discharge.sp) | `UIC` 付きの `.IC` と、積分法 | 過渡解析 | 1 ms の V(out) | 0.367879 | 0.367895（trap） | 5e-5（trap）、1e-4（gear）、3e-3（euler） |
| [rc_lowpass_ac.sp](rc_lowpass_ac.sp) | AC 解析の入力と AC の CSV | AC | 1 kHz の \|V(out)\| | −16.0722 dB | −16.0722 dB | 1e-6 dB |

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

## 次に変えてみる

どの行も、例題を 1 か所だけ変えるもので、結果を先に計算できます。値は 2026-12-20 に v0.0.1 で実行したものです。

| もとの例題 | 変えるところ | 予想される結果 |
| --- | --- | --- |
| `test_simple_divider.sp` | `R2 n2 0 2k` | V(n2) = 3.3 × 2/3 = 2.2 V |
| `params_subckt.sp` | `X1 in xout DIV` とし、`RTOP=3k` を消す | 既定の 1 kΩ になり、V(xout) = 1 V |
| `diode_iv.sp` | `.TEMP 27 100` を足す | スイープが 2 回になる。`IS` は 27 °C での値なので、同じ電圧なら熱いほうが多く流れる |
| `rc_step.sp` | `.MEASURE TRAN t50 WHEN v(out)=0.5` を足す | RC·ln 2 = 0.693147 ms。プログラムの値は 0.693202 ms |
| `rc_step.sp` | `.tran 100u 5m` | 1 ms での誤差が約 100 倍になる（[表](../docs/FAQ.ja.md#tstep-はどのくらい小さくすればよいですか)） |
| `rc_lowpass_ac.sp` | `.MEASURE AC f3db WHEN vdb(out)=-3.0103` を足す | 1/(2πRC) = 159.15 Hz。スイープの 2 点の間から読む |
