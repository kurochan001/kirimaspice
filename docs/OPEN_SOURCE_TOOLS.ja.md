# kirimaspice が認めているオープンソースツールと用途

[English](OPEN_SOURCE_TOOLS.md) · [文書の案内](README.ja.md) · [AI 開発方針](../AI_POLICY.ja.md)

**回路の計算結果を照合する参照シミュレータは ngspice です。**
[テストの期待値](DEVELOPMENT.ja.md#期待値と参照データ)は、モデルの仕様、解析解、または版を記録した ngspice の実行結果に基づきます。
以下の表は、ツールごとに認められている用途を示します。バージョン番号は、最低要件を示す場合を除いて使用例です。

## 回路の検証とツール連携

| ツール | kirimaspice での用途 | 確認例と利用条件 |
| --- | --- | --- |
| **ngspice** | 動作点や波形の照合、参照データの作成。 | 版、ネットリスト、実行条件を記録します。[参照データ一覧](../validation/README.ja.md)では作成時の記録と、後から ngspice 47 で照合した結果を区別しています。 |
| OpenVAF-Reloaded（`openvaf-r`） | 実験的な OSDI 連携用に Verilog-A モデルをコンパイル。 | [OSDI の検証手順](../.github/workflows/osdi.yml)では v24.0.3mob を使用。[信頼できるネイティブライブラリ](spec/OSDI.ja.md)だけを読み込みます。BSIM-CMG の比較では ngspice 47 が参照元です。 |
| kirimasim、kirimasim-ams | 混在回路のデジタル側を実行し、VPI ブリッジで kirimaspice の C API に接続。 | [混在シミュレーションの手順](MIXED_SIGNAL.ja.md)と、kirimasim `e8812898f6c5` での[照合結果](MIXED_SIGNAL.ja.md#何を照合したか)。 |
| Icarus Verilog | 別の HDL ホストでデジタル信号の遷移時刻とブリッジを介して渡すアナログ値を照合。 | [13.0 での照合結果](MIXED_SIGNAL.ja.md#何を照合したか)。どちらのホストでもアナログ側は kirimaspice が解きます。 |
| Surfer | FST ファイルのアナログ信号とデジタル信号を同じ画面に表示。 | [0.7.0 での波形表示例](notes/mixed-signal-cosim-plan.ja.md)。 |
| kirimasim-vscode | `kirimaspice inspect` の JSON から回路図を描画。 | [回路情報の取得](INSPECT.ja.md)では解析を実行しません。 |

たとえば、保存済みの RC ローパスフィルタの応答を照合するには、ngspice が入った環境でリポジトリのルートから次を実行します。
ngspice の版が表示され、一時ディレクトリで実行した結果と照合できます。保存済みの値は変わりません。

```sh
python3 tools/check_references.py rc_lowpass_ac
```

## 開発ツールとライブラリ

以下はビルド、テスト、結果の表示などに使います。これらの出力だけで回路の期待値を決めることはできません。

| ツール・ライブラリ | 用途 | 確認先 |
| --- | --- | --- |
| Git、CMake、Ninja、GCC、Clang | 依存関係の取得とビルド。CMake の最低要件は既定の C++26 で 3.30、C++23 で 3.25 です。 | [ビルド手順](../README.ja.md#ビルド) · [CI](../.github/workflows/ci.yml) |
| Python 3.12 以上、CTest、GoogleTest | テストとプロジェクトの検査を実行。 | [テスト構成](../tests/CMakeLists.txt) · [ローカル CI](../tools/local_ci.py) |
| AddressSanitizer、Google Benchmark | 夜間テストでメモリアクセスを検査。専用のビルドで性能を測定。 | [夜間テスト](../.github/workflows/nightly.yml) · [ベンチマーク](DEVELOPMENT.ja.md#ベンチマーク) |
| clang-format、Doxygen | ソースの書式を統一。Doxygen がある環境で API 文書を生成。 | [書式設定](../.clang-format) · [CMake のターゲット](../CMakeLists.txt) |
| SuiteSparse（KLU、BTF、AMD、COLAMD、SuiteSparse_config） | システムのライブラリで疎行列の連立一次方程式を解く。KLU と BTF は公開 API のみ使用。 | [ビルド設定](../CMakeLists.txt) · [クリーンルーム](spec/AI_POLICY.ja.md#クリーンルーム) |
| PEGTL、ExprTk、Boost.Graph、NLopt | ネットリストの読み取り、式の評価、回路のグラフ表現、パラメーターの最適化。`NLOPT_LUKSAN=OFF` を維持。 | [設計](ARCHITECTURE.ja.md) · [依存ライブラリの版](../THIRD_PARTY_NOTICES.ja.md) |
| {fmt}、spdlog、nlohmann/json | 文字列の整形、ログ出力、JSON の処理。 | [第三者の著作物に関する表示](../THIRD_PARTY_NOTICES.ja.md) |
| OpenMP、HDF5 C ライブラリ | OpenMP は利用可能な環境で並列処理に使用。HDF5 はビルド時に有効にすると波形を保存できます。 | [ビルド設定](../CMakeLists.txt) · [HDF5 出力](notes/hdf5-output.ja.md) |
| h5py、NumPy、pandas、Matplotlib | HDF5 の読み取り、波形の演算、表形式での処理、グラフの描画。使う機能に応じて必要なパッケージが変わります。 | [HDF5 の読み取り](../tools/read_hdf5.py) · [Python のツール](USER_MANUAL.ja.md#python-のツールを使う) |

## 一覧にないツールや用途

記載のないツールや用途については、ツール名、版、用途を添えて[メンテナーに確認できます](https://github.com/kurochan001/kirimaspice/issues/new/choose)。
比較表に名前があるだけでは、使用が認められたことにはなりません。どの用途にも[商用 EDA ツールに関する方針](../AI_POLICY.ja.md#商用シミュレータおよびその他の商用edaツールの取り扱い)が適用されます。

ツールの実行とソースコードの閲覧は別の扱いです。[ソースコードの取り扱い](../CLAUDE.ja.md#gpl-や-lgpl-のコード)に従い、
ngspice のソースを読む前にファイルごとのライセンスを確認してください。実装のために GPL・LGPL のソースを読んだり移植したりしないでください。
