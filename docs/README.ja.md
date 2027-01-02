# kirimaspice 文書の案内

[English](README.md) · [プロジェクトの README](../README.ja.md) · この文書は英語版を正とします。日本語版はその訳で、両者が食い違う場合は英語版に従います。

**2027-01-01 更新**　[公開版 v0.0.6](https://github.com/kurochan001/kirimaspice/releases/tag/v0.0.6) では、過渡解析を制御し、
[収束しなかったステップを再試行](RUN_CONTROL.ja.md#収束しなかった過渡ステップを試し直す)して、実行結果を JSON で取得できます。
結果を報告するときは `kirimaspice --version` の出力を添えてください。開発版では、ビルドしたコミットも表示します。
過去の測定値には測定時の版やコミットを記しています。

v0.0.6 では [`.PSS`](PERIODIC_ANALYSIS.ja.md) で駆動回路の定常波形を 1 周期分保存できます。
コンパイル済みの Verilog-A モデルには [`--osdi`](notes/verilog-a-osdi-plan.ja.md#run)、波形の圧縮保存には
[`--hdf5-out`](notes/hdf5-output.ja.md) を使います。後者 2 つはビルド時に有効にします。
AC の複素数 raw 出力と SSF からの移行については[リリースノート](../CHANGELOG.ja.md)をご覧ください。

![README から五つの道が分かれる。使う：例題、ユーザーマニュアル、リファレンス。ngspice から：ngspice からの移行、ネットリストの決まり、既知の問題。モデルを選ぶ：素子モデル、モデルごとの対応、既知の問題。仕組みを知る：回路方程式の解き方、過渡解析、設計。つなぐ・変える：混在シミュレーション、開発、CLAUDE.md。](figures/documents-map.ja.svg)

| 知りたいこと | まず読む | 次に |
| --- | --- | --- |
| うまく動かない、結果がおかしい。どうする？ | [FAQ の短い答え](FAQ.ja.md#短い答え) | [困ったとき](USER_MANUAL.ja.md#困ったとき) |
| ngspice、Xyce、LTspice などとどう違う？ | [README](../README.ja.md#ほかの-spice-シミュレータとの比較) | [FAQ](FAQ.ja.md#ngspice-と結果が違うのはなぜですか) |
| ビルドして、最初のネットリストを動かすには？ | [ユーザーマニュアル](USER_MANUAL.ja.md) | [例題](../examples/README.ja.md) |
| オプション、素子、ディレクティブ、出力ファイルの意味は？ | [リファレンスマニュアル](REFERENCE_MANUAL.ja.md) | [用語集](GLOSSARY.ja.md) |
| ngspice 用のネットリストがある。何を変える？ | [ngspice からの移行](PORTING.ja.md) | [NETLIST_CONVENTIONS](spec/NETLIST_CONVENTIONS.ja.md) |
| この結果は正しい？ 間違っていると分かっていることは？ | [KNOWN_ISSUES](../KNOWN_ISSUES.ja.md) | [FAQ](FAQ.ja.md#結果と精度) |
| ネットリストから行列を作り、次の時刻の電圧をどう求める？ | [回路方程式の解き方](SOLVER_ALGORITHMS.ja.md) | [設計](ARCHITECTURE.ja.md) |
| SPICE と Spectre の関係は？ どんな参考文献がある？ | [電子回路シミュレーションの歴史](CIRCUIT_SIMULATION_HISTORY.ja.md) | [参考図書と論文](CIRCUIT_SIMULATION_HISTORY.ja.md#reading) |
| 過渡解析の設定を選び、波形の精度を確かめるには？ | [過渡解析](TRANSIENT_ANALYSIS.ja.md)（草案） | |
| SystemVerilog の信号と SPICE の節点をどうつなぐ？ | [デジタル・アナログ混在シミュレーション](MIXED_SIGNAL.ja.md) | [セッション API](USER_MANUAL.ja.md#過渡解析を別のプログラムから使う) |
| どのダイオードやトランジスタのモデルを使う？ パラメーターで曲線はどう変わる？ | [図で見る素子モデル](DEVICE_MODELS.ja.md) | [リファレンスマニュアル：モデル](REFERENCE_MANUAL.ja.md#モデル) |
| 知りたいことには、どの解析を使う？ | [解析を選ぶ](USER_MANUAL.ja.md#解析を選ぶ) | [一つの増幅器に五つの解析](../examples/README.ja.md#一つの増幅器に五つの解析) |
| デバイスモデルに雑音、電荷、温度は入っている？ | [素子のモデルに含まれるもの](REFERENCE_MANUAL.ja.md#素子のモデルに含まれるもの) | [KNOWN_ISSUES](../KNOWN_ISSUES.ja.md#デバイスモデル) |
| ネットリストの中で解析を繰り返し、結果を使って計算するには？ | [ユーザーマニュアル：結果を使って計算する](USER_MANUAL.ja.md#結果を使って計算する) | [リファレンスマニュアル](REFERENCE_MANUAL.ja.md#control-ブロックで結果の値を使う) |
| 波形の高調波やスペクトルを求めるには？ | [FAQ](FAQ.ja.md#波形のスペクトルはどうすれば求められますか) | [リファレンスマニュアル](REFERENCE_MANUAL.ja.md#control-ブロックでスペクトルを求める) |
| ほかのプログラムからネットリストの回路を読むには？ | [回路を JSON で出す](INSPECT.ja.md) | |
| ほかのプログラムから過渡解析を一時停止し、途中の波形を描くには？ | [実行を追い、制御する](RUN_CONTROL.ja.md) | |
| 収束しなかったステップを設定変更後に試し直すには？ | [v0.0.6 の `retryStep/1`](RUN_CONTROL.ja.md#収束しなかった過渡ステップを試し直す) | [最終結果のノード名](RUN_RESULT.ja.md#収束しなかったノード) |
| ほかのプログラムから測定結果や失敗の理由を読むには？ | [実行結果の JSON](RUN_RESULT.ja.md) | |
| Python から動かすには？ | [ユーザーマニュアル：Python のツール](USER_MANUAL.ja.md#python-のツールを使う) | |
| コードはどう組み立てられている？ | [設計](ARCHITECTURE.ja.md) | |
| コードを変え、テストし、push するには？ | [開発](DEVELOPMENT.ja.md) | [CONTRIBUTING](../CONTRIBUTING.ja.md)、[CLAUDE.md](../CLAUDE.ja.md) |
| 検証にはどのオープンソースツールを使える？ | [ツール一覧と認められている用途](OPEN_SOURCE_TOOLS.ja.md) | [期待値と参照データ](DEVELOPMENT.ja.md#期待値と参照データ) |
| 決まりとして合意したことは？ | [docs/spec/](spec/) | |

## kirimaspice を使う

- [ユーザーマニュアル](USER_MANUAL.ja.md)：ビルド、ネットリストの書き方、解析の選び方、`.control` ブロックでの計算、結果の保存と読み方、
  Python のツール、収束、終了コード、困ったとき。
- [例題](../examples/README.ja.md)：解析解と図のある 20 の小さなネットリスト。分圧回路から、増幅器、インバータ、
  線路の反射まであります。CTest がそれぞれを確かめます。
- [図で見る素子モデル](DEVICE_MODELS.ja.md)：ダイオードとトランジスタのモデルの選び方、曲線のどの部分がどの
  パラメーターで決まるか、ngspice-47 とどのくらい一致するか。
- [リファレンスマニュアル](REFERENCE_MANUAL.ja.md)：コマンドライン、環境変数、終了コード、ネットリストの書式、
  素子、モデル、ディレクティブ、オプション、出力形式、ビルドのオプション、過渡解析のセッションの C のインターフェース。
- [回路方程式の解き方](SOLVER_ALGORITHMS.ja.md)：RC 回路をネットリストから行列、波形の 1 点までたどり、
  ダイオードを加えてニュートン法を示します。
- [過渡解析](TRANSIENT_ANALYSIS.ja.md)（草案）：過渡解析の設定の選び方と、波形の精度の確かめ方。
- [デジタル・アナログ混在シミュレーション](MIXED_SIGNAL.ja.md)：kirimasim の SystemVerilog の信号と
  SPICE の節点のつなぎ方と、M1〜M5 の結果。
- [ネットリストの回路を JSON で出す](INSPECT.ja.md)：回路図を描くプログラムのための、`kirimaspice inspect` の出力。
- [ほかのプログラムから実行を追い、制御する](RUN_CONTROL.ja.md)：一時停止と、伸びていく波形のための `--control=stdio`。
- [実行結果の JSON](RUN_RESULT.ja.md)：`--result` が書く、終了コード、読んだファイル、測定結果、メッセージ。
- [ngspice からの移行](PORTING.ja.md)：同じ点、コマンドの対応、ネットリストの確認項目。
- [FAQ](FAQ.ja.md) と[用語集](GLOSSARY.ja.md)：よくある質問と、文書で使う用語。
- [KNOWN_ISSUES](../KNOWN_ISSUES.ja.md)：間違っていることや足りないことと、それぞれを測ったコミット。
- [開発項目](../TODO.ja.md)は全 146 件が完了しました。[開発計画と結果](../README.ja.md#開発計画と結果)には OSDI の検証結果もあります。

## kirimaspice を変える

- [開発](DEVELOPMENT.ja.md)：開発用のビルド、テスト、push の前の確認、CI、デバイスモデルの足し方、不具合の
  直し方、期待値の決まり。
- [設計](ARCHITECTURE.ja.md)：ライブラリの部品と、ネットリストがそれらを通る道筋。
- [CONTRIBUTING](../CONTRIBUTING.ja.md)：受け付ける貢献。
- [CLAUDE.md](../CLAUDE.ja.md) と [AGENTS.md](../AGENTS.ja.md)：コーディングエージェントの決まりで、人にも
  適用されます。

## 決まりと仕様

[spec/](spec/) の文書は決定事項で、それぞれに状態が書いてあります。

- [周期駆動回路の定常解](PERIODIC_ANALYSIS.ja.md)にコマンドラインと C++ での RC の例と[仕様](spec/PSS.ja.md)があります。
- [PDK のモデルライブラリ](spec/MODEL_LIBRARIES.ja.md)を読むときの規則を記します。
- [グラウンドへの直流経路がないノード](spec/FLOATING_NODES.ja.md)の電圧を、解析ごとに記します。
- [固定刻みが粗すぎる場合](spec/FIXED_STEPS.ja.md)の警告の規則と、反復をどこから始めるかを記します。
- [SCR と TRIAC の動作領域](spec/THYRISTOR.ja.md)に点弧、保持、ラッチの履歴を記します。
- [NETLIST_CONVENTIONS](spec/NETLIST_CONVENTIONS.ja.md)：SPICE の方言が分かれるところで、kirimaspice が
  ngspice に従う規則。規則 1〜5 は 2026-11-14 に承認されました。デジタル・アナログ混在の境界素子についての
  規則 6 は 2026-12-03 に加わり、2026-12-06 に承認されました。行末のコメントについての規則 7 は 2026-12-20 に
  加わり、承認されています。
- [AI_POLICY](spec/AI_POLICY.ja.md)：AI ツールの使い方と、誰が何を承認するか（承認）。

## 計画

[notes/](notes/) の文書と検証改善計画は計画と提案で、それぞれに状態が書いてあります。人が
承認するまで、どれも決定事項ではありません。

- [開発計画 6 件の結果](notes/status-plan.ja.md)に、測定結果、判断事項、完了条件をまとめています。
- [線形ソルバーは KLU だけで十分か](notes/klu-and-sparse.ja.md)に、RC 回路の雑音の比較と Sparse 1.3 を再検討する条件をまとめています。
- [Verilog-A モデルの OSDI 対応](notes/verilog-a-osdi-plan.ja.md#run)では、分圧回路の実行方法と、BSIM-CMG を含む macOS arm64 と [Linux x86-64 の検証結果](notes/verilog-a-osdi-plan.ja.md#linux-x86-64-での検証)を説明します。
- [SSF からの移行](notes/ssf-migration.ja.md)と [任意の HDF5 出力と読み出し例](notes/hdf5-output.ja.md)。
- [デジタル・アナログ混在シミュレーションの開発計画](notes/mixed-signal-cosim-plan.ja.md)には、当初の設計案、M1〜M5 の完了条件と実装結果があります。
- [2026-12-07 のハンドオフ](notes/claude-code-handoff-2026-12-07.ja.md)：kirimasim シリーズのレビューがここに残したこと。
- [検証改善計画](VALIDATION_PLAN.ja.md)：既存の実装の検証を進める優先順位と、その完了条件（草案）。

## プロジェクト

- [SECURITY](../SECURITY.ja.md)：脆弱性の報告。
- [CODE_OF_CONDUCT](../CODE_OF_CONDUCT.ja.md)：Contributor Covenant 2.1。
- [THIRD_PARTY_NOTICES](../THIRD_PARTY_NOTICES.ja.md)：依存とそのライセンス。
