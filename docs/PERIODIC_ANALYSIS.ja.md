# 周期駆動回路の定常解を求める

[English](PERIODIC_ANALYSIS.md) · [仕様](spec/PSS.ja.md) · [実装](../src/solvers/periodic_solver.cpp)

`PeriodicSolver` は、周期的に駆動する回路の初期過渡が収まった後の波形を求めます。
コマンドラインと `kirimaspice_lib` の C++ API で利用できます。

## コマンドラインで 1 周期を保存する

[RC 回路の例](../examples/periodic_rc.sp)を実行します。

```sh
build/kirimaspice examples/periodic_rc.sp --raw-out rc.raw --raw-binary-out rc-bin.raw
```

```spice
.param period=100u step=1u
.save v(out)
.pss {period} {step}
```

`.PSS <周期> <刻み> [MAXITER=n]` の時間は秒単位です。周期を先に書きます。
補正上限の既定は 12 回です。0 なら初期推定値を補正せずに判定します。
この例では両方のファイルに `Periodic Steady-State Analysis` が 1 つずつ入り、
0、50、100 µs で V(out) は順に約 0.487509、0.512491、0.487509 V です。
`.SAVE` でインダクタ電流を選ぶには `i(L1)` と書きます。

温度は 1 点とし、解析は `.PSS` のみを指定します。掃引、`.CONTROL`、`.MEASURE`、
`.FOUR`、`.PRINT`、WAV、実行中の制御は使えません。入力の誤りや未対応の回路は終了コード 2、
積分の失敗や補正上限への到達は 1 です。失敗時は波形を書きません。
同名の古いファイルを誤って読まないように終了コードを確認してください。

<a id="first-period"></a>

## 矩形波とキャパシタ

電源は 50 µs ごとに 0 V と 1 V の間で切り替わります。時定数は 1 ms です。
最初の推定値は通常の過渡解析で求めます。シューティング法で 1 周期後に同じ状態に戻るよう初期値を補正します。
その終点からもう 1 周期を計算し、検証した 1 周期の両端を含む波形を返します。

![最初の周期では出力が 0 mV から 46.37 mV に上昇する。定常状態では両端とも 487.51 mV になる。](figures/periodic-rc.ja.svg)

どちらも刻み 1 µs の後退オイラー法です（`7c84adfe`、macOS arm64、GCC 16.2.0）。
縦軸の幅はどちらも 60 mV で、下端の値が異なります。
水平の破線は終点の電圧です。左では、最初の 1 周期を終えてもコンデンサには充電した電荷が残ります。
右では電圧が許容差内で始点に戻ります。`.PSS` の時刻 0 は、検証した周期での電源の位相の起点です。

左の波形を再現するには、[例題](../examples/periodic_rc.sp)のコピーで `.pss` の行を次の 2 行に置き換え、
別の raw ファイル名を指定して実行します。

```spice
.options method=euler
.tran {step} {period}
```

### C++ から周期定常解析を実行する

```cpp
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/periodic_solver.hpp"
#include <iostream>

int main() {
    using namespace kirimaspice;
    auto input = parser::NetlistParser().parse_string(R"(Periodic RC
V1 in 0 PULSE(0 1 0 0 0 50u 100u)
R1 in out 1k
C1 out 0 1u
.end
)");
    auto& circuit = *input.circuit;
    circuit.expand_all_subcircuits();
    const auto row = circuit.get_node_id("out") - 1;
    solvers::PeriodicSolver solver(circuit, input.config);
    auto run = solver.solve({.period = 100e-6, .step = 1e-6});
    if (run.status != solvers::PeriodicStatus::success) {
        std::cerr << run.diagnostic << '\n';
        return 1;
    }
    for (const auto& point : run.timepoints)
        std::cout << point.time << ' ' << point.node_voltages.at(row) << '\n';
}
```

出力は時刻と V(out) です。0、50、100 µs の電圧は順に 0.487509、0.512491、0.487509 V です。
[RC と RL のテスト](../tests/unit/test_periodic_solver.cpp)では後退オイラー法の漸化式の厳密解と比較します。
RC の刻みを半分にすると連続時間の解との差が小さくなります。

## 結果の読み方

- 波形を使う前に `status` を確認します。入力の誤り、未対応の回路、過渡解析の失敗、補正上限への到達は
  別々の状態で、波形は空です。`diagnostic` に理由が入ります。
- `residual_ratio` は周期の両端の差を成分ごとの許容誤差で割った値の最大です。検証の周期でも 1 以下で
  成功です。これは周期ごとの再現性を表します。積分精度は刻みを縮めて別に確かめます。
- `inductor_currents[k][j]` は `timepoints[k]` における `inductor_names[j]` の電流です。
  第 1 端子から第 2 端子に流れる向きを正とし、単位は A です。
- `corrections` はシューティングの補正回数です。`period_evaluations`、`accepted_steps`、
  `transient_iterations`、`elapsed_seconds` は試行した周期も含みます。補正のたびにヤコビ行列を
  見積もるため、状態変数ごとにさらに 1 周期の計算が必要になることがあります。小規模回路向きです。

呼び出し中は展開済みの回路を専有します。過渡解析で可変刻みを設定していても固定刻みの後退オイラー法を使います。
定値の電源のほかに、無期限で遅延のないパルス列か、無減衰で無期限かつ遅延のない正弦波を一つ以上含めてください。
対応素子と許容誤差は[仕様](spec/PSS.ja.md)にあります。自励発振の周期は求めません。

## 降圧コンバーターの検証

[100 kHz の降圧コンバーター](../examples/buck_converter.sp)では `{.period = 10e-6, .step = 10e-9}` を使います。
V(out) を時間積分して平均値を求め、L1 の電流の最大値と最小値の差を求めます。可変刻みの過渡解析の
200 周期目と、検証した 1 周期を同じ位相で比較しました。2026-12-30、macOS arm64、Apple Clang 21 での結果です。

| 量 | 長時間の過渡解析 | シューティング法 | 過渡解析に対するテストの相対許容差 |
|---|---:|---:|---:|
| V(out) の平均 | 4.680501 V | 4.679524 V | 0.1% |
| L1 の電流の最大値と最小値の差 | 0.637166 A | 0.637241 A | 0.5% |

補正 3 回、周期評価 81 回、受け入れた刻み 81,405 回、過渡解析の反復 93,178 回で約 0.30 秒でした。
`ctest --test-dir build -R 'DrivenPeriodic|cli_pss' --output-on-failure` で検証できます。
