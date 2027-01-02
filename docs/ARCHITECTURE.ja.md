# 設計

[English](ARCHITECTURE.md) · [プロジェクトの README](../README.ja.md) · この文書は英語版を正とします。日本語版はその訳で、両者が食い違う場合は英語版に従います。

**2026-12-31 に `94cf1ba8` で CLI の解析の選択と出力を確認しました。**
全体は `60c52d5`（2026-12-06）、ファイル名とクラス名、関数名は `5f79260`（2026-12-27）、
積分法とモデルの関係は `bbf12e0` で確認しました。
この文書は、kirimaspice の作りを説明します。
ライブラリの部品、ネットリストがそれらを通る道筋、設計がまだ意図どおりになっていない箇所です。コードを
読んで書きました。実行しても確かめたものは、そう書いています。場所は行番号ではなく、ファイルと関数で
示します。コードに手を入れるときは [DEVELOPMENT](DEVELOPMENT.ja.md) を、用語は[用語集](GLOSSARY.ja.md)を
見てください。

## 目次

- [全体](#全体)
- [ディレクトリ](#ディレクトリ)
- [プログラムの 1 回の実行](#プログラムの-1-回の実行)
- [パーサー](#パーサー)
- [回路](#回路)
- [デバイス](#デバイス)
- [方程式と線形ソルバー](#方程式と線形ソルバー)
- [DC 解析](#dc-解析)
- [過渡解析](#過渡解析)
- [AC 解析](#ac-解析)
- [ライブラリにあるほかの解析](#ライブラリにあるほかの解析)
- [設計がまだ意図どおりでない箇所](#設計がまだ意図どおりでない箇所)

## 全体

kirimaspice は、静的ライブラリ `kirimaspice_lib` と、コマンドラインを読んでライブラリを呼ぶプログラム
`kirimaspice`（`src/main.cpp`）からなります。ライブラリはネットリストを回路と設定に変換し、デバイスから
修正節点解析（MNA）の方程式を組み立て、KLU で解き、結果を書き出します。

```mermaid
flowchart LR
    N[ネットリスト] --> P[NetlistParser<br/>parse_file]
    P --> C[CircuitGraph<br/>デバイス、ノード、枝]
    P --> S[SimulationConfig<br/>解析、オプション、モデル]
    C --> X[expand_all_subcircuits]
    X & S --> M{"main.cpp<br/>がパーサーの読んだ<br/>解析を実行する"}
    M --> DC[DCSolver]
    M --> PS[PeriodicSolver]
    PS --> TR[TransientSolver]
    M --> TR
    M --> AC[ACSolver]
    DC & TR & AC --> K[ISparseLinearSolver<br/>を通した KLU]
    DC & TR & AC -->|結果| W["main.cpp が src/output の<br/>書き出しを呼ぶ"]
```

ライブラリをリンクするターゲットは、プログラムのほかに 2 つあります。共有ライブラリ `kirimaspice_c` は
過渡解析のセッションの C のインターフェースをホストのプログラムに提供し、テストのプログラムはライブラリを直接リンクします。

![静的ライブラリ kirimaspice_lib は、CMake が取得する依存とシステムの SuiteSparse をリンクする。プログラム kirimaspice、共有ライブラリ kirimaspice_c、テストのプログラムがこれをリンクする。Python のツールはプログラムを実行し、kirimasim-ams の VPI プラグインは kirimaspice_c を読み込み、CTest はテストを実行する。](figures/build-targets.ja.svg)

## ディレクトリ

ヘッダーは `include/kirimaspice/<ディレクトリ>/`、ソースは `src/<ディレクトリ>/` にあり、名前空間は
おおむね `kirimaspice::<ディレクトリ>` です。例外は次のとおりです。`core/types.hpp` と `core/matrix_types.hpp`
は `kirimaspice` にあります。`FourierAnalyzer`、`PoleZeroSolver`、`TransferFunctionSolver`
は、`kirimaspice::solvers` ではなく `kirimaspice` にあります。`core/device_utils.hpp` の後半は
`kirimaspice::device_utils` にあります。`include/kirimaspice/` の直下にある `transient.h` は C のヘッダーで、
名前は `kirimaspice_` で始まります。

| ディレクトリ | 中身 |
| --- | --- |
| `parser` | `NetlistParser`。前処理、行、ディレクティブ、素子の行、式 |
| `circuit` | `CircuitGraph`。ノード、デバイス、枝。`SubcircuitDefinition` と展開 |
| `devices` | 基底クラス `Device` とデバイスモデル |
| `solvers` | DC、過渡、AC とほかの解析。`ConvergenceChecker`。線形ソルバーのインターフェースと KLU |
| `analysis` | モンテカルロ、ワーストケース、NLopt による最適化、BSIM4 のパラメータ抽出 |
| `measure` | `.MEASURE` 風の測定をする `MeasureEngine` |
| `output` | SPICE3 raw（ASCII とバイナリ、コマンド `write` のプロット）、AC と `.DISTO` と `.MC` の CSV、`wrdata` のテキストの表、Touchstone、WAV、オプションの HDF5 |
| `core` | 型（`SimulationConfig`、`IntegrationMethod`）、行列（`SparseMatrix`、`MNASystem`）、定数、デバイスの補助、導関数（`Dual`） |
| `util` | ヘッダーだけ。文字列の補助、式の定数と `.FUNC` の関数と名前、倍率（`units.hpp`）、電源の書式、`MemoryPool` |

`include/kirimaspice/transient.h` は、ミックスドシグナルの過渡解析のセッションの C インターフェースです
（[過渡解析](#過渡解析)を参照）。`src/solvers/transient_c.cpp` がそれを実装し、CMake が共有ライブラリ
`kirimaspice_c` にビルドします。

いくつもの場所で使う部品です。

| 部品 | 役割 |
| --- | --- |
| `circuit/behavioral_lines` | 解の式を含む `B`、`E`、`G`、`R`、`C`、`L` の行を、1 つの形に書き直す |
| `circuit/signal_expression` | その式と `par('...')` の式を 1 回だけコンパイルし、点ごとに評価する |
| `util/time_functions` | 時間についての関数の一覧：`ddt`、`sdt`、`idt`、`idtmod`、`delay`、`absdelay` |
| `solvers/output_signal` | `v(a,b)`、`i(V1)`、`@M1[gm]` のような出力を読み、解の中からその値を取り出す |
| `solvers/operating_point_table` | トランジスタとダイオードの動作点の値 |
| `solvers/fourier_analyzer` | 信号の高調波とその表。`.FOUR` とコマンド `fourier` に使う |
| `solvers/step_check` | 過渡解析の結果から、固定刻みが粗すぎる波形を探す（`find_long_steps`）。警告はプログラムが出す |
| `solvers/spectrum` | 等間隔の時刻への変換（`EvenTimes`）、窓、スペクトル（`Spectrum`）。コマンド `linearize`、`fft`、`psd`、`spec` に使う |
| `solvers/named_results` | 雑音、`.TF`、`.PZ`、`.SENS`、`.SP`、`.DISTO` の結果とファイルの中の結果を、名前の付いた信号として、コマンドに渡す（`NamedResults`） |
| `output/raw_plot_reader` | raw ファイルの中のプロット。コマンド `load` に使う（`read_raw_plots`） |
| `measure/analysis_measures` | 解析の測定。出力にも、`.control` ブロックのコマンドにも使う |
| `analysis/run_control` | 実行を追い、制御するほかのプログラムとのやり取り（[プロトコル](RUN_CONTROL.ja.md)） |
| `output/run_result` | `--result` のファイル（[形式](RUN_RESULT.ja.md)） |
| `output/output_paths` | 入出力ファイルのパスの衝突を検出する |
| `output/hdf5_writer` | [HDF5](notes/hdf5-output.ja.md) を有効にしたビルドで、実行ごとの結果を一つのファイルにまとめる |
| `devices/osdi_device` と `modules/osdi` | [OSDI](notes/verilog-a-osdi-plan.ja.md) を有効にしたビルドで、外部モデルを `N` 素子として回路に接続する |

## プログラムの 1 回の実行

`src/main.cpp` は次のことをします。

1. メッセージを、標準出力を書き出した後に `kirimaspice: <レベル>: <本文>` の形で標準エラーに書く
   ロガー（`StderrAfterStdout`）を設定し、オプション（`-o`、`--raw-out`、`--raw-binary-out`、
   `--osdi`、`--hdf5-out`、`--wav-*`、`--log-level`、`--control`、`--set`、`--probe`、`--result`、`--version`、`--help`）を読みます。知らないオプション、値のないオプション、
   2 つ目のネットリストは、終了コード 2 のエラーです。終了コードは kirimasim と同じで、0 は終了、1 は解析の
   失敗、2 はコマンドラインか入力の誤り（書けない出力ファイル、`output::OutputFileError` を含む）、3 は
   内部の誤りです。最初の語が `inspect` なら、残りは `parser::inspect_netlist` の仕事です。
   `--osdi` と `--hdf5-out` はバッチ実行専用で、`--control` と併用できません。
2. `--osdi` があれば、絶対パスで指定した信頼できるライブラリを `open_trusted_osdi` で開きます。
   続いて `NetlistParser::parse_file` を呼びます。これは回路と `SimulationConfig` を返します。`.STEP param` が
   あると、段階 2 から 5 をパラメータの値ごとに 1 回ずつ実行します。その値を与えてネットリストを解析し直し、
   各回の結果は `=== Step <名前> = <値> ===` の行の後に続きます。`.STEP` の行が複数あれば、最初の行を
   実行します。`.TEMP` があると、最初の温度が基準の温度になります。
3. `CircuitGraph::expand_all_subcircuits` を呼びます。展開はパーサーではなく、プログラムの仕事です。
   `A` の素子（ミックスドシグナルのブリッジ）があるネットリストは、ここで終了コード 2 のエラーになります。
   ミックスドシグナルのセッションが必要だからです。
4. 解析を、パーサーが `SimulationConfig` に記録したものから取ります。`control_sweeps.order` には、解析が一つずつ
   `AnalysisRequest` として、`.control` ブロックのコマンド、行の順に並びます。ネットリストが求める解析は、`op_requested`（`.OP`）、
   `dc_sweep_enabled`（完全な `.DC`）、`tran_requested`（完全な `.TRAN`）、`ac_requested`（`.AC`）、
   `pz.enabled`（`.PZ`）、`tf.enabled`（`.TF`）、`sensitivity.outputs` と `ac_sensitivity`（`.SENS`）、`sparam.enabled`（`.SP`）、
   `distortion.enabled`（`.DISTO`）、`noise.enabled`（`.NOISE`）です。`.control` の
   ブロックの `op`、`dc`、`tran`、`ac` のコマンドは、はじめの 4 つを、それぞれのディレクティブと同じに設定します。
   そのため解析の行は、継続行、`.INCLUDE`、`.LIB`、`.IF` の後で、
   ほかのディレクティブと同じに数えます。どれもないネットリストは、`.OP` と同じく動作点を実行します。
   `.OP` と DC スイープの両方があれば、両方を実行します。
5. `run_analyses` は、`periodic` が設定されていれば `run_periodic` から `solvers::PeriodicSolver` を呼び、
   [`.PSS`](PERIODIC_ANALYSIS.ja.md) だけを実行して戻ります。それ以外の場合は上記の順に解析し、結果を書き出します。`.TEMP` の値ごとに、その温度を入れた
   `SimulationConfig` で 1 回ずつ実行します（`.TEMP` がなければ 1 回です）。ネットリストの値が `TEMPER` を読むとき、
   パーサーは `SimulationConfig::read_at_temperature` を設定します。これは、同じ乱数でネットリストを読み直し、一つの温度の、
   展開済みの回路を返す関数です。ここでは `.TEMP` の値ごとに、`DCSolver::solve_sweep` では `.DC TEMP` の点ごとに、
   回路をこれから受け取ります。`.DC PARAM` は、どのネットリストにもある `SimulationConfig::read_with_parameters` から
   回路を受け取ります。これは、`.CONTROL` ブロックを実行し直さずに、パラメーターの別の値で行を読み、そのとき有効な `alter` の
   値を入れます。

| ネットリストにあるもの | 実行するもの | 標準出力 | ファイル |
| --- | --- | --- | --- |
| 完全な `.DC` | DC スイープ。続いて `.MEASURE DC` の測定 | 要約、続いて `.PRINT DC` の表、続いて測定 | raw（ASCII、バイナリ）、HDF5 |
| `.OP`、または解析の行がない | 動作点 | `V(...)` と `I(...)` | raw（ASCII、バイナリ）、HDF5 |
| `.PZ` | 極と零点 | 直流の伝達利得と、指定した根 | なし |
| `.TF` | 伝達関数 | 利得と、入力と出力の抵抗 | なし |
| `.SENS` | 感度 | DC の出力値とパラメータによる微分、または周波数ごとの AC の複素微分値 | なし |
| 完全な `.TRAN` | 過渡解析。その後に `.FOUR` を、その行の信号ごとに。続いて `.MEASURE TRAN` の測定 | `.FOUR` の結果、続いて `.PRINT TRAN` の表、続いて測定 | raw（ASCII、バイナリ）、WAV、HDF5 |
| `.PSS` 単独 | 駆動回路の周期定常解析 | 点数、補正回数、周期の評価回数、ステップ数、反復回数、残差比、経過時間 | 1 周期分の raw（ASCII、バイナリ） |
| `.AC` | AC。続いて `.MEASURE AC` の測定 | `.PRINT AC` の表、続いて測定 | 複素数の raw（ASCII、バイナリ）、必ず `<base>_ac.csv` |
| `.SP` | S パラメータ | なし | N ポートなら必ず `<base>.s<N>p`（Touchstone） |
| `.MC` | ほかのすべての後に、動作点、DC スイープ、過渡解析、AC を繰り返す（`analysis::run_monte_carlo`） | 結果の統計 | 必ず `<base>_mc.csv` |
| `.WCASE`、`.OPTIMIZE` | `.MC` の後に、パラメータの値の組ごとに、出力に必要な解析を実行する（`WCaseAnalyzer`、`CircuitOptimizer`） | 限界、最適な値 | |
| `.DISTO` | ひずみ | `.PRINT DISTO` の表 | 必ず `<base>_disto.csv` |
| `.NOISE` | ノイズ | 周波数ごとの出力の雑音と入力換算の雑音、続いて掃引全体のそれぞれの雑音 | スペクトル密度と積分雑音の 2 プロットを raw（ASCII、バイナリ）または HDF5 に保存 |

raw、WAV、HDF5 は出力先を指定したときに書きます。`--hdf5-out` には新しいファイル名を指定します。
複数の解析が raw ファイルに出力すると、各解析のプロットが順に追加されます。`.TEMP` に複数の値を並べると、raw ファイルにはすべての実行のプロットが入り、各実行の
WAV、CSV、Touchstone の名前には、その温度が付きます（`out_27C.wav`、`out_ac_27C.csv`）。`.STEP param` の
もとでは、パラメータの名前と値が付きます（`out_rv_1000.wav`）。`.FOUR` の行は、過渡解析のソルバーの中で
評価し、コマンド `fourier` は、過渡解析が残した結果を使います。どちらも `FourierAnalyzer` を呼びます。

`--control=stdio` のときは、`analysis::RunControl` がほかのプログラムと[プロトコル](RUN_CONTROL.ja.md)でやり取りします。
これは過渡解析の `solvers::TransientMonitor` です。`TransientSolver` は、受け入れた点を、次のステップの準備ができてから渡し、
呼び出しが戻るまで待ちます。ですから一時停止は、長くかかる呼び出しにすぎず、すべてが 1 つのスレッドで動きます。実行を途中で
終えるときは、そこから例外 `solvers::RunStopped` を投げます。点は、来るたびに `RunControl` がバイナリの raw ファイルのプロット
（`output::GrowingRawPlot`）に書きます。この呼び出しの中では、`TransientSolver::change` で設定と素子の値を変えられます。
`change` は、まず全部を調べてから適用し、ステップのループが残りの計画を立て直します。設定の名前は `.OPTIONS` と同じで、
`parser/transient_options` の表から取ります。`.OPTIONS` の行も同じ表で読みます。`std::cout` もここを通るので、結果の表示には `stdout` ではなく、必ず `std::cout` を使います。

v0.0.6 からは、固定刻みと可変刻みの両方が、最後の試行で反復の上限に達したときに
`TransientSolver::retry_failed_trial` を通ります。[`retryStep/1`](RUN_CONTROL.ja.md#収束しなかった過渡ステップを試し直す) が有効なら、
`RunControl::retry` が制御側の要求を待ちます。失敗した点を波形に書かず、再試行の最初の計算には
失敗したときと同じ時刻、幅、積分式を使います。次の点が確定すると再び一時停止します。

`--set` の値は 1 つの `parser::GivenValues` に入り、ネットリストを読むたびに使います。設定は、ほかの行の後ろに置く `.OPTIONS` の行になり、
時間は `.TRAN` の行の時間に代わります。素子の値は、回路ができてから、`.control` ブロックのコマンドが変える前に入れます。
`--probe` の信号もここに入り、ほかの行の後ろの `.PROBE` の行になります。

## パーサー

| `src/parser/` のファイル | 内容 |
| --- | --- |
| `netlist_parser.cpp` | 下の段階、サブサーキットの中の行、温度ごとの読み直し、`ExpressionEvaluator` |
| `netlist_text.cpp` | コメント、継続行、`.INCLUDE`、`.LIB`、`.IF` |
| `directives.cpp`、`option_directives.cpp`、`output_directives.cpp`、`optimization_directives.cpp` | 解析、設定、出力、最適化 |
| `given_values.cpp` | `--set` の値と `--probe` の信号 |
| `transient_options.cpp` | `.OPTIONS` のうち過渡解析のもの。表にしてあり、実行中の変更でも使う |
| `definitions.cpp` | `.MODEL`、`.SUBCKT` |
| `elements.cpp` | 素子の行。`B` と電源の波形を含む |
| `element_words.cpp` | 素子の行のどの語がノードか、素子の名前か、モデルか。サブサーキットの中の行と `inspect` で使う |
| `inspect.cpp` | コマンド `inspect`。ネットリストの行から、回路を [JSON](INSPECT.ja.md) にする。ファイルの中の位置は `SourceLines` が持つ |
| `semiconductors.cpp` | ダイオード、トランジスタ、スイッチ、サイリスタの行 |
| `current_probes.cpp` | 端子の電流を読む 0 V の電源。`B` の式と、出力のためのもの |
| `binned_models.cpp` | 寸法によるトランジスタのカードの選択（`nch.1`、`nch.2`） |
| `control_syntax.cpp`、`control_bindings.cpp`、`control_output.cpp`、`control_commands.cpp`、`control_alterations.cpp` | `.CONTROL` の読み込み、プロットの管理、出力、コマンドの実行 |
| `control_words.cpp` | `set` の変数と、その参照（`$x`、`$v[2]`） |
| `control_functions.cpp` | `define` の関数、乱数、角度の単位（`CommandFunctions`） |
| `control_results.cpp` | 結果を使うコマンドの式。波形の点、測定の値、波形全体の計算（`ComputedWaveform`） |
| `parse_state.cpp` | `ParseState` と、値の読み込み |

`NetlistParser::parse_file` は、段階を追って処理します。

1. テキストの前処理。ファイルを読むときに CR LF の行の終わりの CR を除き、次に `.INCLUDE`（再帰的で、循環を検出します。`.INC` はその短い形です）、`.LIB` の節
   （10 段まで入れ子にできます）、継続行です。インクルードしたファイルは差し込みます。つないだ継続行と、
   段階 2 で取り除く行は、代わりに空の行を残します。そのため、差し込んだ後のテキストの行番号は、最後まで変わりません。
   `.SUBCKT` の中の行も、自分の番号を保ちます（`SubcircuitDefinition::add_line`）。各行の元のファイルと、その中の番号は
   `SourceLines` にあります。警告は `LineNumber` を書き出すときに、エラーは `NetlistParser::parse_file` や本体の行の読み手を出るときに
   （`SourceLines::placed`）、この番号に変わります。
2. 呼び出し側が上書きした値を優先して、グローバルの `.PARAM` を解決します。
   その値で条件分岐を選び、解析や `.OPTIONS` などの行の `{...}` を値に書き換えます
   （`evaluate_directive_values`）。出力を書く行にある端子の電流は、`i(<ラベル>)` に書き直して、その端子を記録します
   （`read_output_probes`）。次に `.CONTROL` ブロックを取り出します。
3. 素子より先に 2 つを読みます。`B` の式の `I(...)` が電流を読む素子で、直列に 0 V の電源を受けるもの
   （`read_current_probes`。`I(R1)` は `v_R1` の電流を読みます）と、素子の行を読む前に必要な `.MODEL` カードです
   （`read_model_context`。`NPN` のような型の名前を付けたカードと、寸法ごとに分けた 1 つのトランジスタのカード）。
4. PEGTL による処理。文法はテキストをタイトルの行とほかの行に分けるだけで、それぞれの行は
   `process_line` に渡ります。その中の解析は、手書きの字句の切り出し（`util::split_netlist_tokens`）です。
   文法が読めないテキストは、捨てずに `ParseError` にします。
5. あとで定義されるモデルかサブ回路を指していたために後回しにした行（下の「後回しにする素子」）を、もう一度解析します。
6. 素子どうしの参照の解決。`F` と `H` の制御電源、`K` のインダクタです。
7. `.CONTROL` のコマンドを処理します。`ControlAlterations` は成功した `alter` の変更履歴と、
   `AnalysisRequest` はその前にある変更の数を記録します。`select` は、二つの解析の間にある変更だけを、戻すか再適用します。
   ネットリストの行の解析は、`run` の場所か最後に、`LineAnalyses` が加えます。`reset` は、`alterparam` のパラメーターで
   手順 2〜6 をもう一度行います。`option` は、そのオプションをネットリストの行の後に加えて同じことを行い、`alter` の変更も
   もう一度加えます（`ReadingChanges`）。続きのコマンドは新しい回路に対して働きます。プログラムは、読み込みごとの `ControlledNetlist` の
   解析を順に実行します（`ControlSweeps::before_reset`）。
   `let x=v(b)[3]` のように結果の要るコマンドは、直前の解析をその場で実行します（`solvers::run_requested_analysis`。そのために
   読み直した回路を使います）。結果は `AnalysisRequest::result` に残り、プログラムは後で、計算し直さずにそこから出力を書きます。
   `wrdata` と `write` も同じで、解析に `DataFileRequest` を残し、プログラムがほかの出力と一緒に、表（`output::write_data_table`）か
   プロット（`output::write_raw_plot`）を書きます。
   `linearize`、`fft`、`psd`、`spec` は、このような結果から別の結果を計算し（`solvers::EvenTimes`、`solvers::Spectrum`）、独立した要求として
   残します（`AnalysisRequest::derived`）。プログラムは、これについては解析を実行しません。

```mermaid
flowchart TD
  A[FileInsertion] --> C[preprocess_continuations]
  C --> P[read_global_definitions] --> D[preprocess_conditionals] --> E[preprocess_control_blocks]
  E --> R["read_current_probes、read_model_context"]
  R --> G["PEGTL による処理：行ごとに process_line"]
  G -->|ディレクティブ| H["parse_*_directive"]
  G -->|".SUBCKT の中"| I["本体をテキストのまま保存"]
  G -->|素子| J["parse_*_device"]
  J -->|"UnresolvedDefinition"| K["後回しにした素子をもう一度解析"]
  K --> L["F と H の制御電源、K のインダクタを解決"]
  L --> N["execute_control_commands"]
```

ディレクティブは `.SUBCKT` の本体かどうかを調べる前に処理するので、サブ回路の中の `.MODEL` はグローバルに
なります（モデル名の 2 つ目の定義は警告で名指しします）。そこにある `.PARAM` は本体と一緒に保存し、インスタンスごとにその中だけで効きます。`.SUBCKT` の中の素子の行はテキストのまま保存し、展開のときに同じ素子のパーサーで解析します（[回路](#回路)）。入れ子の
`.SUBCKT` の定義はエラーです。パーサーが読まないディレクティブは、1 回警告して無視します（`.TITLE` は
未対応として）。読んだディレクティブは `SimulationConfig::directives_read` に
記録し、プログラムはそこから、実行しないものを名指しします。`ABCDEFGHIJKLMOQRSTVXYZ` 以外の文字の素子は
`ParseError` です（`is_element_letter`）。

**使う前に定義されていないモデルとサブ回路。** モデルを指す素子（ダイオード、BJT、JFET、MOSFET、MESFET、
SCR、TRIAC、`A` のブリッジ）の解析はモデルがまだ分からないと、`X` の解析はサブ回路がまだ分からないと、
省いた引数の既定値を `.TRAN` から取る電源の波形は `.TRAN` をまだ読んでいないと、`UnresolvedDefinition` を
投げます。`process_line` はその行を保存し、PEGTL の処理の後で保存した行をもう一度解析します。そこでも
モデルかサブ回路がなければ `ParseError` で、`.TRAN` のないネットリストの波形は TSTEP = 0、上限のない
TSTOP を取ります。

**式**は ExprTk を使い、4 か所でそれぞれ別の記号表を用意します。中括弧の素子の値（`ExpressionEvaluator` を
通した `read_element_value`）、`.PARAM`（`evaluate_param_value`。すべての `.FUNC` を登録します。`read_global_definitions` が
グローバルの `.FUNC` と `.PARAM` の行をほかのどの行よりも先に読み、定義を解きます）、サブ回路の
パラメータ（`SubcircuitDefinition::substitute_parameters`。グローバルの `.PARAM` の値の上に、サブ回路の既定値、
インスタンスの値、本体の `.PARAM` の行が重なります）、
`B` 電源（`CircuitGraph`）です。
はじめの 3 つは同じ定数 `pi` と `e`（`util::kExpressionConstants`）を知っていて、ExprTk と同じく、名前の
大文字と小文字を区別しません。4 か所とも、`.FUNC` の関数を 1 か所、`util::ExpressionFunctions` から、それぞれの
スコープのパラメータとともに受け取ります。関数の本体はそのパラメータを使えます。本体の中の `B` の行の式は
そこでは評価しません。トップレベルがグローバルの値でするのと同じく、インスタンスのパラメータを値として
式に書き入れ（`util::substitute_parameter_names`）、`substitute_parameters` はその行をパラメータとともに渡します。

結果は `NetlistParseResult { std::unique_ptr<CircuitGraph>, SimulationConfig }` です。`SimulationConfig`
（`include/kirimaspice/core/types.hpp`）は、解析、オプション、モデルを持ちます。`find_model` は大文字と
小文字を区別せずにモデルを引きます。

## 回路

`CircuitGraph`（`src/circuit/circuit_graph.cpp`）は、ノードとデバイスを持ちます。
素子の生成は `add_semiconductors.cpp` と `add_elements.cpp` が担います。

- ノードは 0 から番号を付けます。ノード 0 がグラウンドで、名前は `0` です。`is_ground_name` は、大文字と
  小文字を問わず `gnd` もそこへ対応させます（[NETLIST_CONVENTIONS](spec/NETLIST_CONVENTIONS.ja.md) の
  規則 5）。
- ノードの名前は `add_node`、`get_node_id`、`has_node` で小文字にそろえるので、大文字小文字を区別せずに
  比べます。出力の書き手は、`include/kirimaspice/output/signal_names.hpp` を通して、信号を小文字の
  `v(<ノード>)`、`i(<電源>)` と名付けます。
- `i(M1:s)` のような出力のための 0 V の電源は、`M1` の行を読むときに入ります（`apply_output_probes`）。`label_branch` が、
  その電流に、`branch_names` と `current_branch` での名前 `M1:s` を付けます。電源の先のノードは `probe_nodes` に入り、
  出力ファイルには書きません。
- `unknown_name` は行の未知数を `V(<ノード>)` または `I(<電源>)` と名付けます。KLU が行列を特異と
  判定すると、ソルバーはその列を `solvers::factorization_failure` を通して
  `singular matrix: check V(b)` のように報告します。
- `prepare` は、ソルバーのために枝に番号を付け、[グラウンドへの経路がないノード](spec/FLOATING_NODES.ja.md)を探します。
  各デバイスが直流のときとそれ以外の `current_paths` を答え、`floating_groups` がつなぎ合わせます。浮いた組があるとき
  だけ、回路の最後のデバイスとして `devices::GroundPath` が加わり、グラウンドへのコンダクタンスを受け持ちます。
- デバイスは `std::shared_ptr<Device>` として、名前と順番で持ちます。
- 電流が方程式の未知数になるデバイスは、`voltage_sources_` にも入れ、その中の位置を枝の番号にします。
  独立電圧源（DC と波形、`read_current_probes` の 0 V の電源）、電圧の形の `B` 電源、`E`、`H`、`A` の
  ブリッジの D/A の側（`DacBridge`）です。インダクタには枝がなく、DC では 10⁶ S のコンダクタンスです。
- ノード k は方程式の k − 1 行目、枝 b は (ノードの数 − 1) + b 行目です。系の大きさは、グラウンドを除いた
  ノードの数と枝の数の和です。
- Boost.Graph の `adjacency_list` は、ノードごとの頂点とデバイスごとの辺を受け取りますが、どこからも
  読まれません。

`expand_all_subcircuits` は、サブ回路の定義を並べ、循環がないかを調べ（`SubcircuitRegistry`）、展開した
`X` の行がさらにインスタンスを足すことがあるので、なくなるまでインスタンスを展開します。
`expand_subcircuit_instance` は、パラメータを置き換え、ピンを外側のノードに対応させ、グラウンドと
グローバルなノードはそのまま残し、内側のノードとデバイスに `X1.n`、`X1.R1` という名前を付けます。本体の
行は、パーサーが回路に渡した `SubcircuitLineReader`（パーサーの `BodyLineReader`）に渡します。
`rename_body_line` が素子、そのノード、素子が参照するほかの素子の名前を変え、最上位と同じ素子のパーサー
`parse_element` が、ネットリスト全体のモデルとパラメータで行を読みます。展開の後に、追加した `F` と `H` の
制御、`B` の式の `I(...)` の電源、`K` のインダクタを解決します。

## デバイス

デバイスはすべて `Device`（`include/kirimaspice/devices/device.hpp`）から派生します。

| メソッド | 使い道 |
| --- | --- |
| `nodes()` | 端子 |
| `is_linear()`、`is_dynamic()` | ソルバーがどの書き込みを呼ぶか |
| `is_linear()`、`is_static()` | 過渡解析がステップの間で何を使い回すか。線形デバイスの行列の要素は、刻み幅と積分法だけで決まらなければならない。`is_static()` のデバイスは、どのステップでも要素が同じで、右辺には書かない |
| `stamp_dc_linear`、`stamp_dc_nonlinear`、`stamp_gmin` | DC。線形の部分、今の解での Newton 法の線形化、gmin のコンダクタンス |
| `stamp_transient(mna, v, dt, method, ...)` | 過渡解析。積分法のコンパニオンモデル |
| `stamp_ac`、`linearize_at` | AC。動作点での小信号の書き込み |
| `save_state`、`restore_state`、`reset_state`、`accept_solution` | 過渡解析の履歴。ステップごとに残すか戻す |
| `checkpoint` | ミックスドシグナルのセッションが、何ステップ進んでも戻れる履歴の復元点 |
| `rhs_rows_covered_by_matrix` | 書き込みが書く右辺のどの行にも行列の要素があるか。あれば電流則の判定で右辺全体を走査しなくてよい |
| `append_charges` | 可変刻みの制御が見る電荷と磁束 |
| `get_charge`、`get_flux` | 受理した電荷と磁束 |
| `get_noise_sources` | ノイズ |
| `get_parameter`、`set_parameter`、`get_perturbable_parameters` | 感度、ワーストケース、最適化 |

書き込み（スタンプ）はデバイスの線形化したコンパニオンを書くので、ソルバーは補正量ではなく新しい解に
ついて G·x = b を解きます。書き込みは `const` のメソッドで、必要な履歴は `mutable` のメンバーに持ちます。

温度はインターフェースに入っていません。温度に依存するモデルはそれぞれ `set_temperature` を持ち、
`apply_temperature_to_devices`（`src/solvers/temperature_utils.cpp`）が種類ごとにそれを呼びます。
`DCSolver::solve`、`DCSolver::solve_sweep`、`TransientSolver::solve` は、始めに
`SimulationConfig::temperature`（`.TEMP` か `.OPTIONS TEMP` がなければ 27 °C）でこれを呼ぶので、`.TEMP` が
なくても、すべての解析が回路の温度でデバイスを評価します。ほかの解析は動作点を `DCSolver::solve` から
取ります。MESFET、SCR、TRIAC には温度のモデルがなく、この関数はノイズ源のためだけに温度を
渡します。抵抗以外の受動素子、電源、`A` のブリッジはそこに入っておらず、この関数は飛ばします。
ダイオード、BJT、レベル 1 の MOSFET、抵抗は、`set_parameter` で設定したパラメーターを TNOM での値として
持ち、今の温度に合わせて変えます。

| 種類 | ファイル |
| --- | --- |
| 受動素子、結合、線路、スイッチ | resistor、capacitor、inductor、mutual_inductance、tline_lossless、tline_lossy（時間応答は line_exponentials）、switch |
| 電源 | voltage_source、current_source（どちらも `waveform.hpp` の波形と一緒に。`TRNOISE` と `TRRANDOM` は random_waveform）、behavioral_source（`FREQ` の表は frequency_response、過渡解析でのその応答は rational_response）、vcvs、vccs、cccs、ccvs |
| ダイオードとバイポーラ | diode、piecewise_diode（`RON`、`ROFF`、`VFWD` などのあるカード）、bjt（bjt_npn と bjt_pnp は別名）、epitaxial_layer（バイポーラトランジスタの `RCO` の層 `<名前>#rco`） |
| MOSFET | mosfet_base、mosfet_level1、mosfet_level3、mosfet_bsim3（bsim3_core と一緒に）、mosfet_bsim4（bsim4_core とそのパラメータと一緒に。bsim_equations は BSIM3 と BSIM4 に共通の方程式）、mosfet_sic、finfet |
| パワー素子とそのほか | power_mosfet（`VDMOS` 型のカード。チャネルと、ドレインの抵抗 `<名前>#rd`。ボディダイオードには diode を使う）、self_heating（`THERMAL`。`HeatedElement` は素子の一部分をノードの温度で計算し、`HeatPath`（`<名前>#thermal`）はその熱を周囲へ運ぶ）、gan_hemt、vdmos（`LEVEL=20`）、igbt、jfet、jfet_level2（Parker と Skellern のモデル）、mesfet、scr、triac |
| ミックスドシグナルの境界 | bridge（`DacBridge` と `AdcBridge`。`A` の素子） |

MOSFET のモデルは、`Polarity`（`polarity.hpp`）についてのクラステンプレートです。GaN HEMT、IGBT、JFET、
MESFET、SCR、VDMOS は、それぞれ自分の極性の列挙型（`GaNPolarity` など）についてのテンプレートで、ヘッダーに
だけあります。レベル 1、レベル 3、BSIM3、BSIM4、SiC、FinFET は、それぞれの `.cpp` で明示的に
実体化します。レベル 1 と 3 は、バルク接合の `MosBulkJunctions`（`mosfet_junctions.hpp`）、ゲートの重なり容量の
`GateOverlapHistory`（`mosfet_overlap.hpp`）、真性ゲート容量の `meyer_fractions` と `MeyerGateHistory`
（`mosfet_meyer.hpp`）、チャネルのノイズの `mos_channel_noise`（`mosfet_noise.hpp`）を共有します。バイポーラトランジスタは `BJT<BJTPolarity>` で、`bjt.cpp` で NPN と PNP を実体化します。
`BJT_NPN` と `BJT_PNP` はその別名です。DC、AC、過渡、ノイズ解析の電流と解析的な微分は
`BJT::evaluate` から取り、容量は接合の電荷から求めます。JFET（`J`、`NJF` と `PJF` のカード）は、ゲートの
接合の容量を、キャパシタと同じく `device_utils::CapacitorHistory` で積分します。レベル 2 の JFET は別のクラス `JfetLevel2` です。
チャネルを `core::Dual` で 1 回評価し、ゲートの電圧とその平均についての微分も一緒に求めます。平均は回路のノードなので、AC、`.PZ`、`.DISTO` に
専用のコードは要りません。MESFET とこの JFET は、ゲートの電荷の変化を `device_utils::split_gate_charge` でソース側とドレイン側に分けます。

BSIM3（`BSIM3Core`）、BSIM4（`BSIM4Core`）、レベル 3（`MOSFET_Level3::evaluate_forward`）のチャネルの式は、
数値の型についてのテンプレートです。`Real` では、BSIM4 のノイズの計算に使う電流などの値を求めます。
導関数を一緒に持つ値 `core::Dual`（`core/dual.hpp`）では、1 回の評価でドレイン電流と g<sub>m</sub>、g<sub>ds</sub>、
g<sub>mb</sub> を求めます。式を変えると、導関数も一緒に変わります。

1 回の反復では、同じ電圧でのトランジスタの電流と電荷が何度か必要です。行列への書き込み、キルヒホッフの
電流則の確認、受け入れた点の履歴です。`MOSFET_BSIM3` と `MOSFET_BSIM4` は、最後の電圧での結果を覚えておき
（`core::LastResult`、`core/last_result.hpp`）、温度やパラメータが変わると捨てます。複数のスレッドが
同じデバイスを使う AC 解析では、この仕組みを使いません。
過渡解析では、どちらも最後に評価した点のごく近くの電圧に対して、その点での接線を使います
（`evaluation_point`。範囲は `core::TangentReach` が決め、`RELTOL` はソルバーが `Device::set_transient_tolerance` で渡します）。どこで評価したかは
デバイスの状態の一部で、`save_state` と `checkpoint` が保存します。このため、やり直した歩は同じ数値になります。

## 方程式と線形ソルバー

- `SparseMatrix`（`include/kirimaspice/core/matrix_types.hpp`）は (行, 列, 値) の並びです。`add_entry` は
  0 も残すので、回路の非零の形は反復の間で変わりません。`to_csc` は重複を足し合わせて、KLU が受け取る
  圧縮列形式にします。`MNASystem` は G、b、x を持ち、`ComplexMNASystem` はその AC 版です。
- ソルバーは `ISparseLinearSolver` を通して線形ソルバーを使います。`choose_backend`
  （`src/solvers/solver_factory.cpp`）は、ライブラリの呼び出し側が設定した上書き（`set_cli_backend_override`。
  単体テスト 1 つとベンチマーク 1 つが使う）、ビルドの既定の順に選びます。プログラムは何も設定せず、
  環境変数は読みません。
  バックエンドは KLU だけです。DC と過渡解析の
  ソルバーは、バックエンド、並列の書き込み、`KIRIMASPICE_DEBUG_DUMP` によるデバッグの書き出しを
  `SolverExecution`（`default_solver_execution`）として受け取ります。ミックスドシグナルのセッションは、
  呼び出し側のスレッドで KLU を使い、ほかの 2 つは使いません。
- 要素の並びが変わらない間、`KLUSolver` は各値を前回の行列と同じ場所に足し込みます。並びが変わると
  変換し直し、圧縮列形式の構造を照合します。構造が同じなら、ニュートン反復や時間ステップを
  またいで構造解析の結果を再利用します。数値分解は前の行列のピボットを使い、ソルバーは求めた解を検算します。
  解が方程式を満たさなければ、ピボットを選び直します。
- `ParallelDeviceStamper` は、OpenMP のスレッドでデバイスをそれぞれ別の系に書き込み、まとめます。DC では
  デバイスが 10 000 個以上のときに使い、過渡解析のしきい値 1 000 000 は、実際には使わないのと同じです。

![行列構造が変わると構造解析・LU 分解・代入を行う。格納位置が同じで係数だけ変わると LU 分解から、右辺 b だけ変わると保存した LU 因子を使う代入から始める。](figures/klu-factor-reuse.ja.svg)

## DC 解析

図は `solve_standard` の主な反復です。この経路とステッピング・継続法への振り分けは後述し、
ほかの経路の内部の反復は図には示していません。一歩の制限と動的 gmin は省略していますが、
収束判定には変化量とデバイス電流の釣り合いを含みます。

```mermaid
flowchart TD
    I["初期推定値 x_old"] --> Q{"反復回数が残っているか"}
    Q -->|はい| S["デバイスを G と b に書き込む"]
    Q -->|いいえ| F["MAX_ITERATIONS"]
    S --> L["分解して G x_new = b を解く"]
    L --> V{"分解と求解に成功したか"}
    V -->|いいえ| E["SINGULAR_MATRIX / NUMERICAL_ERROR"]
    V -->|はい| C{"check_convergence"}
    C -->|はい| R["解を保存: SUCCESS"]
    C -->|いいえ| U["x_old = x_new として次の反復へ"]
    U --> Q
```

`DCSolver::solve`（`src/solvers/dc_solver.cpp`）は、オプションで求められていれば、この優先順で電源
ステッピング、gmin ステッピング、継続法を行い、そうでなければ Newton 法のループ `solve_standard` を行います。
`PSEUDO_TRANSIENT=1` のときは、それが失敗すると、ほかの補助より先に、すぐ疑似過渡法を試します。
これらが失敗すると、`OP_FALLBACK=0` でなければ、`solve_with_fallback` が gmin ステッピング、次に電源ステッピングを試します。
それでも反復が落ち着かないときは、10 mS から 1 桁ずつ下げる gmin ステッピングを試し、最後に、1 歩ごとに収束させる疑似過渡法（`solve_with_pseudo_transient`）を試します。
gmin ステッピングで失敗した段は、最後に収束した段から半分だけ進めてやり直します。
gmin ステッピングと動的 gmin は、グラウンドへのシャントを除いた回路の求解で終わるので、グラウンドへの
経路のない回路は、これらがあってもなくても失敗します。

- **初期推定値。** 0 と、`.NODESET` が名指すノードではその値です（`DCSolver::initialize_solution`）。
  デバイスの種類やつながり方からは何も推定しません。`.NODESET` があると、`DCSolver::solve` は、SPICE と
  同じく、まずそのノードをその値に固定して解き（`.IC` がノードを固定するのと同じ）、その点から固定を外して
  解き続けます。そのため、動作点がいくつもある回路で、`.NODESET` がその一つを選びます。
- **Newton 法のループ。** 書き込みから系を組み立て、分解し、解き、収束を調べます
  （`DCSolver::check_convergence`）。
- **収束。** まず一歩の大きさを調べます。ノードが不合格になるのは、変化が `vntol` と、値の `reltol` 倍の
  両方を超えたときだけです（枝の電流は `abstol`）。次に、新しい解でキルヒホッフの電流則を調べます
  （`src/solvers/kcl_residual.hpp` の `KclResidual`。`kirchhoff_current_law_holds` もこれを使います）。
  各デバイスをそこで空の系に書き込むと、その寄与
  G<sub>d</sub>·x − b<sub>d</sub> はデバイス自身の電流になります。各行の和は、その行で最大の寄与の
  `reltol` 倍に `abstol`（枝の行は `vntol`）と、丸めの分として項の大きさの 10<sup>−12</sup> 倍を加えた
  値より小さくなければなりません。反復で解いた gmin（gmin ステッピング、動的 gmin）と固定したノードも
  寄与に含めます。寄与は行列の要素のない右辺の行を書くことがある（電流源がそうです）ので、判定は
  それぞれの右辺全体を、0 の塊を飛ばしながら走査します。ただし、抵抗、キャパシタ、インダクタ、固定した
  ノード、gmin は、書く行のすべてに行列の要素があるので（`rhs_rows_covered_by_matrix`）、走査しません。
  過渡解析の 1 ステップの Newton 反復も、そのステップの各デバイスの `stamp_transient` で
  同じ判定をします（`TransientSolver::check_convergence`）。そのため、書き込みはデバイスの履歴を変えては
  いけません。履歴を進めるのは `accept_solution` です。線形デバイスはまとめて 1 つの和として加え
  （`LinearStamps::sum_at`）、残りのデバイスの寄与だけでは決まらないときに限り、1 つずつ調べます。
  過渡解析ではこの判定が先で、`KclResidual` は要素を残し、
  反復がもう 1 回要るときはそれが次の系になります。残差の和と手元の LU 因子から、次の反復で動く量を求め、
  それで合否を決めます（[規則](SOLVER_ALGORITHMS.ja.md#収束を判定する)）。
- **制限。** Newton 法の一歩全体は制限しません。SPICE と同じく、デバイスが自分の電圧を制限します。
  ダイオード、バイポーラトランジスタ（NPN と PNP）、レベル 1 と 3 の MOS のバルク接合は、反復の間に接合電圧が動く幅を
  制限し（`core::limit_junction_step`。SPICE と同じです）、IGBT は V<sub>CE</sub> を SPICE3 の FET の
  V<sub>DS</sub> の規則で制限します（`core::limit_fet_drain_step`）。レベル 1 と 3 の MOSFET、BSIM4、MESFET は、V<sub>GS</sub> を
  SPICE3 の FET のゲートの規則で（`core::limit_fet_gate_step`）、V<sub>DS</sub> をドレインの
  規則で制限します。どちらのレベルの JFET も、V<sub>GS</sub> と V<sub>GD</sub> を、
  接合の規則、その逆バイアス側の規則、ゲートの規則で制限します（`core::limit_jfet_gate_step`）。3 つの MOSFET は `core::limit_fet_steps` を共有し、逆モードでは V<sub>GS</sub> の代わりに
  V<sub>GD</sub> を制限します。レベル 3 のチャネルは、接合で制限した V<sub>BS</sub> を使います。また、V<sub>DSAT</sub> の上から下への変化は、
  中点がまだ上にあれば中点で評価します。`KAPPA` があると、電流がそこで平方根で増えるためです
  （`limit_saturation_step`）。BSIM4 が制限するのは
  チャネルだけで、接合は制限しません。BSIM4 とレベル 3 は、新しいデバイスの最初の評価ではチャネルを制限しません。制限した書き込みから得た解は収束と
  見なしません（`any_device_limited`）。制限の基にする電圧は、`reset_state`、`save_state`、
  `restore_state` が扱う状態に含まれます。
- **DC スイープ。** 入れ子の `.DC` では、最初の電源が内側のループです
  （[NETLIST_CONVENTIONS](spec/NETLIST_CONVENTIONS.ja.md) の規則 4）。SPICE と同じく、
  どの点も直前の点の解から始め（`DCSolver::solve_sweep_point`）、少なくとも 2 回反復します。それで収束しなければ、
  動作点と同じく初期推定値から解きます。内側のスイープの最初の点も、毎回、初期推定値から始めます。
  そのため、上げるスイープと下げるスイープでシュミットトリガーのヒステリシスが現れ、`.NODESET` が状態を選ぶのは
  最初の点だけです。電源ステッピング、gmin ステッピング、継続法をオプションで指定したときは、どの点もその方法で
  はじめから解きます。

## 過渡解析

`TransientSolver::solve`（`src/solvers/transient_solver.cpp`）は、回路の温度（既定は 27 °C）を設定し、始点を
求め、時間を進めます。

- **始点。** `UIC` があれば `initialize_uic_mode` が `.IC` と、キャパシタとインダクタの `IC=`
  （`apply_initial_condition`）から始め、それを保った回路を `solve_initial_point` が解いて、時刻 0 の点に
  します。なければ始点は動作点で、`.IC` の
  ノードをその値に固定して解き（`DCSolver::hold_node_voltages`。それぞれ 10¹⁰ S のコンダクタンス）、
  過渡解析ではそれを外します。
- **方法**（`IntegrationMethod`）。後退オイラー法、台形則（既定）、BDF2（`gear`、`gear2`、`bdf2`）、
  BDF3（`gear3`、`bdf3`）、NDF2、TR-BDF2 で、`.OPTIONS METHOD=` で選びます。
  `TransientSolver::stamp_devices_transient` は、そのステップの積分法、刻み幅、必要に応じて
  BDF 系の係数や TR-BDF2 の段の情報を各素子の `stamp_transient` に渡します。
  素子はこれらと履歴から、行列と右辺に加える値を求めます。
  線形の素子は、ほかの素子より先に、1 ステップに 1 回だけ書き込みます（`src/solvers/linear_stamps.hpp` の
  `LinearStamps`）。刻み幅、積分法、係数が同じ間は行列の要素を使い回し、右辺だけを計算し直します。
  ホストが `A` ブリッジを Z にすると行列が変わるので、`restart_integration` は要素を捨てます。
  線形の素子だけの回路では、LU 因子も使い回します。
  容量には `device_utils::capacitor_companion`、インダクタと相互インダクタンスには
  その双対の `device_utils::inductor_companion` が使えます。
  新しいモデルでも、[共通の履歴処理](../include/kirimaspice/core/device_utils.hpp)を使えば
  積分公式を 6 通り書く必要はありません。例えば `MultistepHistory` は BDF3 と NDF2 に必要な
  直近 3 ステップの終点と TR-BDF2 の中間点を分けて保持します。
  棄却時には試行前の状態を復元します。独自に更新する内部状態は[項ごとに確認します](TRANSIENT_ANALYSIS.ja.md#デバイスモデルの制約)。
- **固定刻み。プログラムの既定です。** 刻みは TSTEP と TMAX の短いほうです（`main.cpp`。TMAX が
  ないか 0 ならパーサーが TSTEP にします）。`run_timestepping_loop` は電源の折れ点（`Waveform::breakpoints`。
  `PULSE` の角、`PWL` の点、`SIN` と `EXP` の遅れ）ごとに区間を区切るので、そこに必ず点があります。
  その後、刻みは格子に戻り、`restart_integration` が次数と刻みの履歴をリセットし、予測用の履歴を折れ点の値だけにします。
  刻みの途中でスイッチが切り替わるときも、同じくそこで刻みを区切ります（`retry_at_switching`）。
  開始時は BE（BDF2 では最初の 2 歩）を使います。TR-BDF2 は入力変化直後の 1 歩に SDIRK2 を使います。
  BDF3 と NDF2 は最初の BE に続く 2 歩を
  BDF2 のステップで進みます。失敗したステップは、後退オイラー法でやり直し、それでも駄目なら刻みを半分にして、
  15 回までやり直します。半分にした後で元の刻みへ戻る歩は、多段階法には伸びが大きすぎるので、`fixed_step_method` が別の公式を
  選びます。打ち切り誤差による制御はありません。

  ```mermaid
  flowchart LR
    S["その方法で 1 ステップ"] -->|収束| OK["受け入れて次のステップへ"]
    S -->|失敗| B["同じ刻みで後退オイラー法"]
    B -->|収束| OK
    B -->|失敗| Q{"15 回半分にしたか、<br/>刻みが最小か"}
    Q -->|いいえ| H["刻みを半分にする"] --> S
    Q -->|はい| E["過渡解析は失敗"]
  ```
- **可変刻み。`ADAPTIVE_STEP=1` のときです。** `solve_timestep_adaptive` は、それまでの点を通る曲線と
  新しい点の距離から、使っている公式の局所誤差を見積もります（`error_factor`）。対象はノード電圧と、素子が報告する電荷です
  （`append_charges`、`charge_error`）。`ERROR_EST=physical` では、電圧だけはもう 1 つの解と比べます。次数を自動選択するのは
  `METHOD` を省略したときと `METHOD=auto` のときだけです。過渡解析のセッションは固定刻み専用です。
- **ステップの受け入れ。** `accept_timestep_solution` は、要素 0 をグラウンドにしたノードの電圧を、
  すべてのデバイスの `accept_solution` に渡します。相互インダクタンスは、そのインダクタの後、最後に
  受け入れます。
- **TR-BDF2** は、電源を t + γ·Δt で取る γ·Δt（γ = 2 − √2）の台形則の段と、Δt までの BDF2 の段を進めます。
  伝送線路は第 1 段の受理を無視します。予測には受理した終点だけを使います。
  KLU は行列の構造と全要素の値が変わらなければ LU 因子を再利用します。
- **セッション。ライブラリの中だけです。** `TransientSession`（`src/solvers/transient_session.cpp`）は、
  ミックスドシグナルのホストのために、固定刻みの `.TRAN` を 1 つ実行します。`advance` は、プログラムの経路と
  同じ `TransientSolver::fixed_step` で、多くとも 1 ステップ進めます。`commit` はその点を確定し、`rollback` は
  ソルバーの履歴と、各デバイスを `checkpoint` を通して、最後の確定の時点に戻します。`drive` と
  `drive_voltage` は、確定した点で、`A` のブリッジの入力と、一定の独立電圧源の値を変えます。
  `include/kirimaspice/transient.h` は同じことを C に提供します（[MIXED_SIGNAL](MIXED_SIGNAL.ja.md)）。

## AC 解析

動作点は全周波数で共通です。枠の中は周波数ごとに独立して実行し、OpenMP があれば分担できます。

```mermaid
flowchart TD
    D["DC 動作点を解く"] --> Q{"DC が収束したか"}
    Q -->|いいえ| E["AC 解析は失敗"]
    Q -->|はい| L["linearize_at: 動作点でデバイスを線形化"]
    L --> F["周波数の点を生成"]
    subgraph EACH["周波数ごとの処理"]
        S["stamp_ac: 大きさ n の複素数の系"]
        S --> C["大きさ 2n の実数の系へ変換"]
        C --> K["ISparseLinearSolver を通して解く"]
        K --> P["その周波数の複素数の解を得る"]
    end
    F --> S
    P --> R["点と失敗状態を ACResult にまとめる"]
```

`ACSolver::solve`（`src/solvers/ac_solver.cpp`）は、動作点を解き、そこでデバイスを線形化し
（`linearize_at`）、周波数ごとに `stamp_ac` を複素数の系に書き込みます。大きさ n の複素数の系は、
大きさ 2n の実数の系 [Re −Im; Im Re] として、実数のバックエンドで解きます。周波数は OpenMP で並列に、
それぞれ別のソルバーで解きます。入力は `AC` を書いた電源です（[NETLIST_CONVENTIONS](spec/NETLIST_CONVENTIONS.ja.md)
の規則 2）。

## ライブラリにあるほかの解析

| 解析 | 場所 | ネットリストから使えるか |
| --- | --- | --- |
| フーリエ（`.FOUR`） | 過渡解析のソルバーが呼ぶ `FourierAnalyzer` | 使える。`.TRAN` と一緒に |
| 温度スイープ（`.TEMP`） | DC と過渡解析のソルバーの `solve_temp_sweep` | `.TEMP` は使えるが、これらの関数は通らない。プログラムが `.TEMP` の値ごとに自分で解析を実行する（`main.cpp` の `run_analyses`） |
| ノイズ | `NoiseSolver`。`get_noise_sources` についての随伴法を、AC 解析の掃引の周波数（`solvers::ac_frequency_points`）で解く | 使える。`.NOISE`：入力換算の雑音は入力の電源からの利得で割る（電源の名前を取る `NoiseSolver::solve`）。全体は `solvers::integrated_noise` |
| DC 感度 | `SensitivityAnalyzer`。デバイスが公開するパラメーター（`set_parameter`）と独立電源の値のそれぞれについて、ω = 0 の小信号の回路（`ACSolver::solve_excited`）を、そのデバイスが方程式に加える分（`DCSolver::device_residual`）の差分による微分で励振する | 使える。`.SENS`。`SensitivityAnalyzer::analyze()` が、自分で求めた動作点で計算する |
| AC 感度 | `SensitivityAnalyzer::analyze_ac` がパラメータを変えて AC 解析を実行し、各周波数で複素出力の差分から微分値を求める | `.SENS <出力> AC ...` |
| 周期定常解析 | `PeriodicSolver` が `TransientSolver` で 1 周期ずつ計算し、始点と終点の状態を照合する | `.PSS` を単独で指定 |
| 伝達関数 | `TransferFunctionSolver`。ω = 0 の小信号の回路（`ACSolver::solve_excited`）に、入力に 1、次に出力に 1 A を与える | 使える |
| 極と零点 | `PoleZeroSolver`。動作点で、素子を AC のスタンプから線形化する。容量とインダクタが 5 個以上なら、`pencil_roots` が根を固有値として求める | `.PZ` |
| ひずみ | `DistortionSolver`。動作点のまわりの 3 次までのボルテラ級数。`DeviceCurvature` が、非線形素子ごとに、端子電圧を動かしたときの `stamp_ac` の差分から 2 次と 3 次の微分を求める。動かす幅は、隣り合う幅での値が最もよく合うものを、微分ごとに選ぶ。各成分は、これらの微分が混ぜ合わせた電流を与えた小信号の回路（`ACSolver::solve_excited`）の解。`B` 電源は、式が読む変数（`Device::unknowns_read`）と、スタンプにすべてが現れるか（`Device::missing_in_ac_stamps`）を答える | 使える。`.DISTO` |
| S パラメータ | `SParameterSolver`。小信号の回路（`ACSolver::solve_excited`）を、ポートを一つずつ駆動して解く。ポートは抵抗を内蔵した `VoltageSource` で、`PORTNUM` か `.PORT` で作る。ファイルは `TouchstoneWriter` が書く | 使える。`.SP` |
| パラメータスイープ（`.STEP`） | `ParameterSweepExecutor`。点ごとにネットリストを解析し直す | 使える。最初の `.STEP` の行を、`main.cpp` がネットリストを解析し直して実行する |
| モンテカルロ | `analysis::run_monte_carlo`。各回がネットリストを読み直し（`analysis::run_netlist`）、乱数の関数（`util::RandomFunction`）は回ごとの生成器から引く。そのシードは、基のシードと回の番号から `MonteCarloExecutor::run_seed` が作るので、結果はスレッドの数によらない。`MonteCarloExecutor` 自体は、設定で与えたデバイスのパラメータを変える | 使える。`.MC`。後者は使えない |
| ワーストケース | `WCaseAnalyzer`。パラメータの限界のすべての組み合わせ。公称値の場合が最初 | 使える。`.WCASE` |
| 最適化 | NLopt を使う `CircuitOptimizer`。これと `WCaseAnalyzer` は、`analysis::OutputEvaluator` から値を得る。`OutputEvaluator` は、パラメータの値の組に対する出力を、毎回読み直すネットリストか、メモリ上の回路から求める。解析は `run_netlist` と同じコードで実行する | 使える。`.OPTIMIZE` |
| BSIM4 の抽出 | NLopt を使う `BSIM4ParameterExtractor` | 使えない |
| 測定 | `MeasureEngine`（`src/measure`）。信号の名前で引く波形に対して測る。`measure::transient_measures`、`dc_sweep_measures`、`ac_measures` が、それぞれの解析の波形を渡す（`analysis_measures.hpp`） | 使える。`.MEASURE TRAN`、`DC`、`AC`。それぞれの解析の後 |
| ミックスドシグナルの過渡解析 | `TransientSession` と `A` のブリッジ、その C インターフェースの `transient.h`（[過渡解析](#過渡解析)を参照） | 使えない。プログラムは `A` の素子のあるネットリストをエラーにし、C インターフェースを呼ぶ HDL シミュレータの VPI プラグインのようなホストが実行する（[MIXED_SIGNAL](MIXED_SIGNAL.ja.md)） |

これらはライブラリの呼び出しとしてテストしています。プログラムが解析しても実行しないディレクティブは
[KNOWN_ISSUES](../KNOWN_ISSUES.ja.md#ネットリストの入力) にあります。

## 設計がまだ意図どおりでない箇所

- **温度を種類ごとに設定します。** `apply_temperature_to_devices` は、一覧にない種類を飛ばします
  （[デバイス](#デバイス)を参照）。
- **Newton 法のループを何度も書いています。** `solve_standard`、電源ステッピングと gmin ステッピング、
  過渡解析のステップ、TR-BDF2 の 2 つの段です。
- **ExprTk を 4 回、別々の記号表で用意しています。** そのため、式から見える名前が、書いた場所によって
  違います。
- **ソルバーが `const CircuitGraph&` のデバイスを変えます。** スイープの電源の値、温度、過渡解析の始めの
  状態のリセットです。続けて実行する解析は、その状態を共有します。
- **静的な状態があります。** ソルバーの工場は `set_cli_backend_override` などで設定した上書きを静的変数に持ちます。
- **使われていない部分。** `CircuitGraph` の Boost.Graph、BSIM4 が `extra_node_count` で宣言する内部ノード
  （ソルバーは 0 個として扱います）、テストだけが呼ぶ `CircuitGraph::add_sin_voltage_source`、
  `add_pulse_voltage_source`、`add_pwl_voltage_source` です（パーサーは `add_voltage_source_with_waveform`
  を使います）。
