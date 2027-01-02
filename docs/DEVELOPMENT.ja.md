# kirimaspice の開発

[English](DEVELOPMENT.md) · [プロジェクトの README](../README.ja.md) · この文書は英語版を正とします。日本語版はその訳で、両者が食い違う場合は英語版に従います。

**2026-12-06 更新**、コミット `60c52d5` に合わせ、その後もプログラムに合わせて直しています。この手引きは、kirimaspice を変える人のための
ものです。開発用のビルド、テストの構成と実行、push の前に確かめること、プロジェクトの決まりの中で
デバイスモデルを足したり不具合を直したりする方法を書きます。受け付ける貢献は
[CONTRIBUTING](../CONTRIBUTING.ja.md) に、人にもエージェントにも等しく適用される決まりは
[CLAUDE.md](../CLAUDE.ja.md) に、コードの説明は [ARCHITECTURE](ARCHITECTURE.ja.md) にあります。

## 目次

- [開発用にビルドする](#開発用にビルドする)
- [テスト](#テスト)
- [push の前に](#push-の前に)
- [継続的インテグレーション](#継続的インテグレーション)
- [版とリリース](#版とリリース)
- [デバイスモデルを足す、変える](#デバイスモデルを足す変える)
- [不具合を直す](#不具合を直す)
- [期待値と参照データ](#期待値と参照データ)
- [ベンチマーク](#ベンチマーク)
- [文書の図](#文書の図)
- [デバッグの助け](#デバッグの助け)

## 開発用にビルドする

コマンドは [README](../README.ja.md#ビルド) と同じです。

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

- ビルドディレクトリはどこに置いてもかまいません。テストは、データをソースのツリーから絶対パスで読みます
  （`tests/support/source_path.hpp`）。プログラムを動かすテストには、そのビルドのプログラムを渡します。
  `tools/local_ci.py` は `build/` を使います。
- SuiteSparse（KLU）はシステムのものを使います。ほかの場所に入れたものは `-DCMAKE_PREFIX_PATH=<prefix>` で
  渡します。`tools/local_ci.py` には `--cmake-arg=-DCMAKE_PREFIX_PATH=<prefix>` として渡します。
- CMake のオプション（`BUILD_TESTS`、`BUILD_BENCHMARKS`、`SANITIZE_ADDRESS`、`ENABLE_COVERAGE` など）は
  [リファレンスマニュアル](REFERENCE_MANUAL.ja.md#ビルドのオプション)にあります。
  `-DSANITIZE_ADDRESS=ON` は、夜間の AddressSanitizer のジョブが使うものです。
- macOS では、Homebrew の GCC（`-DCMAKE_C_COMPILER=gcc-16 -DCMAKE_CXX_COMPILER=g++-16`）、Homebrew の clang、
  Apple clang でビルドします。Apple clang では OpenMP なしでビルドされます。
- コードは、リポジトリの `.clang-format` で整形します。プロジェクト自身のコードのファイルは、著作権の行と
  SPDX の行で始めます。`python3 tools/check_spdx.py --add` がそれを書きます。

<a id="compare-standards"></a>

### C++23 と C++26 の比較

同じソースツリーで、両規格に対応する同じコンパイラを使います。既定の C++26 は CMake 3.30 以上が必要です。
Apple Clang などで CMake が C++26 モードを認識しない場合は、C++23 を指定するか、Homebrew の GCC などを選びます。
ngspice を用意し、空のビルド先から始めます。

```sh
set -e
for std in 23 26; do
    cmake -S . -B "build-$std" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_STANDARD="$std"
    cmake --build "build-$std" --parallel 4
    ctest --test-dir "build-$std" --output-on-failure --no-tests=error --output-junit ctest.xml
done
python3 tools/compare_examples.py build-23/kirimaspice build-26/kirimaspice
```

CTest は各規格で同じ期待値を検査します。さらに比較用スクリプトが、同じ例題を両方の実行ファイルに渡し、
バイナリ raw の軸と実数・複素数成分をビット単位で照合します。測定値、CSV、Touchstone、標準出力は出力時の精度で比べます。
日付や処理時間は除きます。外部モデルを要する OSDI の例は対象外です。

#### 移行時の検証結果

`0a939818`、Debian 13 x86-64、GCC 14.2.0、CMake 3.31.6、KLU 2.3.5、Python 3.12.16、ngspice 44.2 での結果です。
Release の標準機能構成で、実行ファイルのリンクには両方とも `-s` を指定し、OpenMP は 1 スレッドとしました。
GoogleTest の 19 件は表示名にアドレスを含むため、実行時の `--gtest_filter` で対応付けました。
ビルド先を除く全実行コマンドと各テストの合否を照合した結果、既存の 2,575 件と温度表示の新規 1 件がすべて合格しました。スキップと無効は 0 件です。
テスト入力を生成する 4 か所は、浮動小数点の `std::to_string` の規格差を避けて小数点以下 6 桁に固定しました。
これにより、過渡解析で電流が急変するテストの全 120 実行で時間ステップ数と反復回数が一致しました。
テスト出力の 19 ファイルも日時と所要時間を除いて一致しました。
別途、OSDI モジュールの単独テストも両規格で 3 件すべて合格しました。

| 比較対象 | 入力 | 一致した結果 |
| --- | --- | --- |
| 例題 | 21 ファイル | 26 プロットの倍精度値 1,909,417 個、測定値 25 件、CSV・Touchstone 6 ファイル |
| 検証用回路 | 46 ファイル、BSIM4 の 4 通りのバイアスを含む 49 実行 | 49 プロットの倍精度値 787,486 個、補助出力 34 ファイル |
| 混在回路の C API | 2 ファイル、17,009 時点 | 倍精度値 665,245 個、A/D 論理値 128,041 個 |

この環境では CLI の実行ファイルと C API の共有ライブラリもそれぞれ両規格でバイト単位で一致しました。
倍精度値の合計 3,362,148 個はビット単位で一致しました。これは上記の固定入力に対する比較で、
各単体テストの内部変数をすべて記録したものではありません。検証用回路は参照ファイルを上書きしないように一時ディレクトリで実行します。
混在回路では同名の A/D 出力と D/A 入力を伝搬遅延を考慮して接続し、確定時点の電圧、電流、時刻、交差時刻と遅延を調べます。
外部 HDL シミュレータは使いません。次の 2 コマンドは Linux での追加比較です。自分でビルドしたライブラリを指定します。

```sh
python3 tools/compare_validation.py build-23/kirimaspice build-26/kirimaspice
python3 tools/compare_bridges.py build-23/libkirimaspice_c.so build-26/libkirimaspice_c.so
```

## テスト

### 構成

| ディレクトリ | 中身 | CTest が実行するか |
| --- | --- | --- |
| `tests/unit/` | GoogleTest のプログラム。おおむねソースファイル 1 つに 1 つで、それぞれ 1 つのクラスか関数を調べる。過渡解析のセッションの C インターフェースを動かす C のプログラム `test_transient_c.c` | する。すべてのケース |
| `tests/integration/` | ネットリストを読んで解析を走らせる GoogleTest のプログラム | する |
| `tests/validation/` | 動作点と波形を ngspice と比べる GoogleTest のプログラム。多くは `validation/` にある参照データを使う | する |
| `tests/scripts/` | Python のテスト。コマンドライン、Python のツール、[例題](../examples/README.ja.md)、BSIM4 の DC の簡単な確認。インストールの確認 `check_install.cmake` | する |
| `tests/netlists/` | コマンドラインと Python のテストが使うネットリスト | — |
| `tests/benchmarks/` | Google Benchmark のプログラム。`BUILD_BENCHMARKS=ON` のときだけビルドされる | しない |

GoogleTest のプログラムは `gtest_discover_tests` で登録するので、CTest はテストケースを 1 つずつ
`Suite.Name` として並べます。コマンドラインのテスト（`cli_*`。`.TEMP` の実行を調べる `cli_temperature_*`
もその中にあります）、例題（`example_*`）、Python のツール（`python_tools_*`）、`bsim4_dc_smoke`、
`install_program_only`、`transient_c_api`（C のプログラム）、`MutualInductanceFixTest` は `add_test` で登録し、
それぞれが CTest の 1 つのテストです。
macOS の実測件数は [README の「現状」](../README.ja.md#現状) にあります。

テストは、ファイルをビルドのツリーの下の、テストごとのディレクトリに書きます。GoogleTest のケースは
`<build>/tests/test_output/<Suite.Name>/`、それ以外は `<build>/tests/test_output/<テストかプログラムの名前>/` です
（[tests/support/test_output.hpp](../tests/support/test_output.hpp)。プログラムが最初に求めたときに、その
ディレクトリを空にします）。ソースのツリーや `/tmp` の決まった名前に書くテストはありません。

### テストの一部を実行する

```sh
ctest --test-dir build -R '^example_'          # 正規表現で選ぶ
ctest --test-dir build -R 'BSIM4' -j 8          # 並列に
build/tests/test_parser --gtest_filter='*Ground*' # GoogleTest のプログラムを直接
```

3 段インバータのテストは、同梱の参照波形がなければ失敗します。ngspice を直接起動する BSIM4 の
比較テストは、ngspice がなければスキップします。[テストの詳細](../KNOWN_ISSUES.ja.md#テスト)

### 既知の失敗

`tests/known_failures.txt` には、今失敗するテストを 1 行に 1 つ、理由をコメントにして並べます。
`tools/local_ci.py` と CI は、ここにない失敗があると失敗します。また、ここにあるテストが合格すると、
一覧から外せるように報告します。CTest がテストを起動できなかったとき（実行ファイルがないなど）は、
そのテストが一覧にあってもなくても失敗します。読める結果が残らなかったときと、テストが 1 件も
なかったときも失敗します。自分でスキップするテストと無効のテストは、要約に件数を出すだけで、
失敗にはしません。一覧に名前を足すには、期待値を変えるのと同じ承認が要ります
（[下](#期待値と参照データ)を見てください）。

## push の前に

```sh
python3 tools/local_ci.py
python3 tools/local_ci.py --history   # すべてのコミットも調べる
```

![tools/local_ci.py はビルド、CTest、既知の失敗との照合、check_banned.py、check_spdx.py を順に行う。同じスクリプトが、push の前に手元で、CI の GCC と Clang で、毎晩の AddressSanitizer と ngspice を入れたジョブで動く。](figures/local-ci.ja.svg)

`tools/local_ci.py` は、`build/` で構成、ビルド、テストを行い（Release、Ninja）、失敗を
`tests/known_failures.txt` と比べ、`tools/check_banned.py` と `tools/check_spdx.py` を実行します。
要約を表示し、ログを `build/local-ci/` に書きます。変更を報告するときは、要約を付けてください。

`tools/check_banned.py` は、公開してはいけないものを探します。ホームディレクトリへのパス、GitHub の
noreply 以外のメールアドレス、半導体ファウンドリの名前、バイナリや大きなファイル、`--history` を付けると
noreply でないコミットの作者です。マージのコミッターが GitHub 自身（`noreply@github.com`）の場合と、コミットメッセージに
`CODE_OF_CONDUCT.md` で公開している連絡先を書いた場合は認めます。出てはいけない名前は、リポジトリに書けません。追跡しないファイルに
1 行に 1 つ書き、`--private <ファイル>` か環境変数 `KIRIMASPICE_PRIVATE_PATTERNS` で渡します。その最後の
行と、`tools/local_ci.py` の要約の `check_banned` と `check_banned_history` の行は、
`private patterns: yes` か `no` を示します。パターンなしの検査は、その名前を探さずに合格します。コメントと
空の行だけのファイルは no と数えます。

## 継続的インテグレーション

| ワークフロー | いつ | ジョブ |
| --- | --- | --- |
| `.github/workflows/ci.yml` | `main` への push、または手動 | Ubuntu 24.04 に ngspice を入れ、GCC 14（C++23 と C++26）および Clang 18（C++26）で `tools/local_ci.py` を実行。`tools/check_banned.py --history` による履歴の検査 |
| `.github/workflows/nightly.yml` | 毎日 18:17 UTC、または手動 | AddressSanitizer 付きの `tools/local_ci.py`。ngspice を入れた `tools/local_ci.py`（ngspice との比較が実行される） |
| [`ai-policy.yml`](../.github/workflows/ai-policy.yml) | プルリクエスト、`main` への push | 方針文書とコミットのトレーラーを検査 |
| [`osdi.yml`](../.github/workflows/osdi.yml) | 手動で [OSDI on Linux](notes/verilog-a-osdi-plan.ja.md#linux-x86-64-での検証) を実行 | `suite` は単独・結合試験、`bsim-cmg` はコンパイル済み Verilog-A モデルの回路試験と ngspice 47 との照合 |

ワークフローは GitHub の標準のランナーで動き、セルフホストのランナーは使いません。ジョブの公開ログに、
実行したマシンの名前が出るためです。履歴の検査の非公開パターンは、リポジトリのシークレット
`PRIVATE_PATTERNS` から取ります。

## 版とリリース

版は `CMakeLists.txt` にあります。`project(... VERSION ...)` の数字と、`KIRIMASPICE_VERSION_SUFFIX` です。
後者は `main` では `-dev`、リリースのコミットでは空です。`main` の数字は次のリリースのものです。版を出す箇所は、
どれもここから値を取ります。`--version`、ログ、CSV と HDF5 のファイル、`--result`、`inspect`、`--control` の JSON です。

`--version` とログの最初の行は、`0.0.7-dev (1234abcd)` のようにコミットも表示します。`tools/write_build_commit.cmake` が
ビルドのたびに調べます。リポジトリのファイルを変更してビルドすると、後ろに `-dirty` が付きます。
Git がないときと、ソースのアーカイブからのビルドでは、表示しません。

リリースの手順です。push、タグ、公開には、それぞれメンテナーの承認が要ります。

1. 1 つのコミットで、`KIRIMASPICE_VERSION_SUFFIX` を `""` にし、必要なら数字を変え、両方の変更履歴の「未リリース」に版と日付を付け、
   最新のリリースを名指しする文書を直します。
2. `python3 tools/local_ci.py --history` を実行し、コミットを push して CI の合格を待ちます。
3. このコミットにタグ `v<数字>` を付け、GitHub でリリースを公開します。
4. 次のコミットで、数字を上げ、`KIRIMASPICE_VERSION_SUFFIX` を `"-dev"` に戻し、「未リリース」の節を新しく作ります。
   これより後のビルドが、リリース済みの版を表示しないようにするためです。

## デバイスモデルを足す、変える

デバイスの式は 1 か所にだけ書きます。どの解析（動作点、DC スイープ、AC、過渡、ノイズ）も、同じモデルの
コードを通してデバイスを評価するので、1 つの解析のために式の写しを足さないでください。BSIM4 のパラメータ抽出が
トランジスタを回路として解くのも、同じ理由です。`tests/unit/test_small_signal_consistency.cpp` は、デバイスの AC の利得が DC の
伝達特性の傾きに等しいことを調べます。新しいデバイスには、そこにケースを足してください。

手順です。クラスとファイルは [ARCHITECTURE](ARCHITECTURE.ja.md#デバイス) で説明しています。

1. `include/kirimaspice/devices/` と `src/devices/` にデバイスを実装します。デバイスの基底クラスから派生し、
   そのデバイスが加わる解析の書き込み（スタンプ）を実装します。
2. 回路（`src/circuit/` の `CircuitGraph`）に足します。ネットリストから使えるようにするなら、パーサー
   （`src/parser/`）にも足します。`.SUBCKT` の中の行は、同じ素子のパーサーが読みます。
3. テストを書きます。期待値は、モデルの仕様か解析解、または版を記録した ngspice の実行から決めます。
4. [リファレンスマニュアル](REFERENCE_MANUAL.ja.md#素子)に素子を書きます。

新しいデバイスが関わる場所です。

| 場所 | 足すもの |
| --- | --- |
| `include/kirimaspice/core/types.hpp` | 極性ごとの `DeviceType` の値 |
| `include/kirimaspice/devices/`、`src/devices/` | クラス。ヘッダーだけでないテンプレートなら、`.cpp` のファイルでの明示的な実体化 |
| `CMakeLists.txt` | `kirimaspice_lib` のソースへの `.cpp` のファイル（ソースはグロブで集めず、列挙しています） |
| `src/parser/semiconductors.cpp`、`elements.cpp`、`definitions.cpp` | 素子、または `.MODEL` カードの `LEVEL` と、そのパラメータ |
| `is_element_letter`（`src/parser/elements.cpp`）、`rename_body_line`（`src/parser/netlist_parser.cpp`） | 新しい素子の文字と、その字句のどれがノードやほかの素子の名前か。これで `.SUBCKT` の中でも使える |
| `apply_temperature_to_devices`（`src/solvers/temperature_utils.cpp`） | 温度に依存するなら（ノイズ源の 4kT だけでも）、デバイスの `set_temperature` の呼び出し |
| クラスの `save_state`、`restore_state`、`checkpoint`、`tests/unit/test_device_state_restore.cpp` | 過渡解析の履歴を持つデバイスなら、書き込みと `accept_solution` が変える状態のすべて。あきらめたステップやセッションの巻き戻しが何も残さないように。テストにはそのケース |
| `tests/unit/`、`tests/CMakeLists.txt` | テストとその登録 |
| `tools/check_spdx.py` の `ECL_FILES`、[THIRD_PARTY_NOTICES](../THIRD_PARTY_NOTICES.ja.md) | BSIM のモデルのコードに基づくコードのときだけ |
| [リファレンスマニュアル](REFERENCE_MANUAL.ja.md#素子)（英語版と日本語版） | 素子、そのパラメータ、その既定値 |

BSIM のモデルのコードに基づくコードは、その告知（ECL-2.0）を残し、`tools/check_spdx.py` の `ECL_FILES` の
SPDX の式を付け、[THIRD_PARTY_NOTICES](../THIRD_PARTY_NOTICES.ja.md) に載せます。GPL や LGPL の
ソースコードは読まず、移植もしません。ngspice のファイルは、読む前にそれぞれのライセンスを確かめます
（[CLAUDE.md](../CLAUDE.ja.md#gpl-や-lgpl-のコード)）。

## 不具合を直す

次の流れを、既存の決まりと合わせて使います。保護対象の変更とは、CLAUDE.md が定める仕様、
既存の期待値、既知の失敗の一覧、CI 方針、公開文書、依存、ツールのインストールです。
その変更を行う前に承認を得ます。

```mermaid
flowchart TD
    R["最小の再現例"] --> G["期待結果とその根拠を確定"]
    G --> Q{"保護対象の変更が必要か"}
    Q -->|いいえ| I["共通の実装箇所を修正"]
    Q -->|はい| P["提案と差分を提示"]
    P --> A{"人の承認"}
    A -->|見直し| P
    A -->|承認| I
    I --> T["関係する経路の回帰テストを追加"]
    T --> C["関係する検証とローカル CI を実行"]
    C --> V["差分をレビューし、目的ごとにコミット"]
```

症状の形を条件にしないでください。テストの回路、ノード名、ファイル名、issue の番号を `if` に書きません。
不具合を直すコミットには、次を書きます。

1. 破っていた規則。モデルの仕様の節、または解析解。
2. その規則を実装している 1 か所。関数の名前で。
3. 同じ場所を通るほかの経路。

シミュレータは、ファイル名やパスで振る舞いを変えず、テストのことを知りません。

## 期待値と参照データ

- 期待値は、モデルの仕様、解析解、または版を記録した ngspice の参照の実行から決めます。実装そのものから
  決めることはありません。
- テストを通すために、期待値やテストを書き換えないでください。実装と期待値が食い違うときは、まず、
  どちらが仕様や解析解に従っているかを人に見せます。
- 既存の期待値を変える、消す、緩める変更、テストを消すか名前を変える変更、`tests/known_failures.txt` に
  テストを足す変更は、`src/` の変更とは別のコミットにし、理由を書き、人の承認を得て、それを
  `Approved-by` のトレーラーに記録します。新しいテストとその期待値は、実装と一緒でかまいません。
- [validation/README.ja.md](../validation/README.ja.md) に、参照データ、そのデッキ、再現した ngspice の版の
  一覧があります。`tools/check_references.py` は、デッキを実行して比べます。新しい参照データは、デッキと
  一緒に置き、この一覧に 1 行を足します。`scripts/` のスクリプトは、ngspice を実行して BSIM4 の
  参照データを作ります。

  | スクリプト | 書き出すもの |
  | --- | --- |
  | `scripts/bench/generate_bsim4_bias_refs.py` | `/tmp/bsim4_bias_refs.json`、13 のバイアス点 |
  | `scripts/bench/generate_bsim4_temperature_refs.py` | `tests/validation/bsim4_temperature_refs.json`。`BSIM4TemperatureValidationTest` が読む |
  | `scripts/generate_bsim4_tran_ref.py` | `validation/bsim4_inv_chain_tran_ref.txt`。`test_bsim4_transient.cpp` が読む |

- 商用シミュレータの出力、ログ、波形は使いません（[FAQ](FAQ.ja.md#商用シミュレータと比べていますか)）。

## ベンチマーク

```sh
cmake -S . -B build-bench -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_BENCHMARKS=ON
cmake --build build-bench --target bench_device_stamping
```

`BUILD_BENCHMARKS=ON` にすると、Google Benchmark を取ってきて、`tests/benchmarks/` のプログラムをビルド
します。`bench_large_circuit`、`bench_solver_backends_ac`、`bench_sparse_refactorize`、
`bench_sparse_matrix_zero`、`bench_device_stamping`、`bench_dc_thread_profile` です。CTest は実行せず、CI は
ビルドせず、その結果は公開していません。`tests/benchmarks/rc_ladder.py` は 200 段の RC ラダー、
`tests/benchmarks/ring_oscillator.py` は BSIM3 か BSIM4 のインバータのリング発振器、
`tests/benchmarks/logic_at_rest.py` は同じインバータを並べて 1 列だけを動かす回路のネットリストを
書き出します。ソルバーを変えたときは、動き続ける回路と止まっている回路の両方で測ってください。どれも、このプログラムと ngspice の両方が実行します。それぞれにかかる時間と、比較の
やり直し方は [KNOWN_ISSUES](../KNOWN_ISSUES.ja.md#解析) にあります。

## 文書の図

図は `docs/figures/` の SVG ファイルです。文字のある図には、日本語の文書で必要なら、日本語版の `<名前>.ja.svg` があります。

| スクリプト | 描くもの | 必要なもの |
| --- | --- | --- |
| `tools/guide_figures.py` | README、マニュアル、例題の図（日本語と英語） | 波形の図には `build/kirimaspice` |
| `tools/device_figures.py` | [図で見る素子モデル](DEVICE_MODELS.ja.md)の図 | `build/kirimaspice` |
| `tools/solver_figures.py` | [回路方程式の解き方](SOLVER_ALGORITHMS.ja.md)の、回路図以外の図 | `build/kirimaspice` と `build/tests/solver_guide_runs` |
| `tools/progress_figure.py <日付>` | 日英の [TODO](../TODO.ja.md) と[開発計画](notes/status-plan.ja.md)から README の進捗と着手順の図を描く | — |

スクリプトを変えたら図を描き直し、両方の言語で見てください。片方だけ文字が枠からはみ出すことがあります。SVG は
`rsvg-convert` かブラウザで見られます。文書に引用している数値は、スクリプトが表示します。

## デバッグの助け

- ログの既定値は通常の実行で `info`、`inspect` で `warning` です。`--log-level error|warning|info|debug` で標準エラーに
  出す最低のレベルを選べます（`src/main.cpp`）。コードの中の `trace` のメッセージを出すには、`main.cpp` を
  変える必要があります。
- `KIRIMASPICE_DEBUG_DUMP` は、どんな値でも設定すると、DC の解を求めるたびに、Newton 法の 2 回目の反復の
  MNA の系を、今のディレクトリの `debug_coo.txt`、`debug_csc.txt`、`debug_b.txt`、`debug_x.txt` に書きます
  （[リファレンスマニュアル](REFERENCE_MANUAL.ja.md#環境変数)）。ミックスドシグナルのセッションは、これを
  読みません。
- `--raw-out` と `--raw-binary-out` は動作点、DC スイープ、AC、過渡解析、周期定常解析の信号を書きます。
  `.SAVE` で信号を絞れます。雑音解析では `.SAVE` にかかわらず密度と積分値を別々のプロットに書きます。
  [Python のツール](USER_MANUAL.ja.md#python-のツールを使う)では ASCII のプロットを番号で選べます。REPL は最初の実数プロットを読みます。
- `--result run.json` で[最終結果](RUN_RESULT.ja.md)を確認できます。実行制御と再試行を調べるには
  `ctest --test-dir build -R '^cli_(run_control|run_result|nonconvergence|retry_step)$' --output-on-failure` を実行します。
