# kirimaspice の線形ソルバーは KLU だけで十分か

[English](klu-and-sparse.md) · [文書の案内](../README.ja.md) · [開発計画](status-plan.ja.md)

**推奨案 · 2026-12-29**　当面は疎行列の線形ソルバーを KLU のみにし、数値計算の安定性と
[現在の開発計画](status-plan.ja.md)を優先します。Sparse 1.3 を追加すると、両方のソルバーについてビルド、精度の検証、保守が必要になります。

## KLU で雑音解析（`.NOISE`）ができる理由

[SuiteSparse の KLU](https://people.engr.tamu.edu/davis/suitesparse.html) は回路方程式のような疎行列に適しています。
kirimaspice の[線形ソルバー](../SOLVER_ALGORITHMS.ja.md#連立一次方程式を解く)は、ニュートン反復や時間ステップをまたいで
行列の構造解析の結果を再利用します。以前のピボットで求めた解が残差の検査に通らなければ、ピボットを選び直します。

[ngspice 47 のマニュアル 11.1.1 節](https://ngspice.sourceforge.io/docs/ngspice-47-manual.pdf#page=320)によると、
既定は Sparse 1.3 で、[雑音解析（11.3.4 節）](https://ngspice.sourceforge.io/docs/ngspice-47-manual.pdf#page=331)には Sparse 1.3 が必要です。
この制約は ngspice 47 の実装によるものです。kirimaspice の [NoiseSolver](../../src/solvers/noise_solver.cpp) は、
周波数ごとに複素数の随伴方程式を組み立て、実数の連立方程式に変換して KLU で解きます。

## RC 回路の熱雑音で検証

[RC ローパスフィルター](../../examples/rc_noise.sp)を 1 kΩ、1 pF、27 °C の条件で解析しました。
周波数は 1 kHz〜100 GHz、1 ディケードに 20 点で計 161 点です。
macOS arm64 で kirimaspice [`336ef99b`](https://github.com/kurochan001/kirimaspice/commit/336ef99b1a54739f3872b9e55fff3d9fce060d5f)
と KLU 2.3.3 を使いました。ngspice 47 は実行ログで Sparse 1.3 の使用を確認しました。

| 帯域内の雑音の実効値 | 解析解 | kirimaspice ＋ KLU | ngspice 47 ＋ Sparse 1.3 |
|---|---:|---:|---:|
| 出力（`onoise_total`） | 64.341298 µV | 64.323523 µV | 64.323512 µV |
| 入力換算（`inoise_total`） | 1.287481 mV | 1.287481 mV | 1.363576 mV |

解析解は電圧雑音の片側パワースペクトル密度を上記の帯域で積分し、平方根を取った値です。
`T = 300.15 K` とすると、入力換算の密度は `4kTR`、出力の密度は `4kTR / (1 + (2πfRC)²)` です。

出力雑音の差は ngspice を基準に約 0.000017% で、どちらも解析解より約 0.028% 小さい値です。
入力換算雑音は各周波数でスペクトルの差が 0.000018% 以内でしたが、積分値には差があります。
kirimaspice の入力換算値は表の桁数で解析解と一致します。
[既知の問題](../../KNOWN_ISSUES.ja.md#解析)にも、周波数によって利得が変わる別の回路の例があります。
今回は一つの回路で二つのシミュレータ全体を比較したため、線形ソルバーだけの影響や速度の優劣は判定できません。

## Sparse 1.3 を再検討する条件

- **精度・収束**　解が一意に決まる連立一次方程式で、残差が大きくなる場合や行列の分解に失敗する場合を再現します。
  [SCR・TRIAC の例](status-plan.ja.md#devices)のように、線形方程式を解けても非線形回路に動作点が存在しない場合があります。
- **性能**　代表回路で処理ごとの時間を測ります。[BSIM4 のリング発振器の測定](../../KNOWN_ISSUES.ja.md#解析)では、
  行列の分解・求解・検算を合わせて全体の約 6 分の 1 でした。ngspice のマニュアルでは大規模な MOS 回路に KLU、
  ビヘイビアモデルに Sparse を推奨しています。どちらが速いかは回路に依存します。
- **比較方法**　線形方程式の求解が性能や精度を制限する場合は、[`ISparseLinearSolver`](../../include/kirimaspice/solvers/isparse_solver.hpp)
  を通じて候補に同じ行列と右辺を渡し、残差、回路の波形、時間、最大メモリ使用量を比べます。
  大規模回路では測定結果に応じて並列ソルバーも候補に加えます。

## 検証の再現手順

[Release ビルド](../../README.ja.md#ビルド)と ngspice 47 がある環境で、リポジトリの最上位から実行します。
各 ASCII raw ファイルの最後のプロットに二つの実効値が V 単位で入ります。上記のコミットでは対象のテスト 86 件が合格しました。

```sh
out=$(mktemp -d)
build/kirimaspice examples/rc_noise.sp --raw-out "$out/klu.raw"
awk '/^\.noise/ {print ".options sparse"} {print}' examples/rc_noise.sp > "$out/sparse.sp"
SPICE_ASCIIRAWFILE=1 ngspice -n -b -r "$out/sparse.raw" "$out/sparse.sp"
tail -n 3 "$out/klu.raw" "$out/sparse.raw"
ctest --test-dir build --output-on-failure -R '([Nn][Oo][Ii][Ss][Ee]|[Kk][Ll][Uu]|SingularMatrixReport|Repivot|Refactoriz)'
```
