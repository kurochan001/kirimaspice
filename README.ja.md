# kirimaspice

[English](README.md)

[文書の案内](docs/README.ja.md) · [ユーザーマニュアル](docs/USER_MANUAL.ja.md) · [リファレンスマニュアル](docs/REFERENCE_MANUAL.ja.md) · [回路方程式の解き方](docs/SOLVER_ALGORITHMS.ja.md) · [例題](examples/README.ja.md) · [用語集](docs/GLOSSARY.ja.md) · [FAQ](docs/FAQ.ja.md) · [既知の問題](KNOWN_ISSUES.ja.md) · [貢献の仕方](CONTRIBUTING.ja.md) · [第三者の著作物に関する表示](THIRD_PARTY_NOTICES.ja.md)

[![CI](https://github.com/kurochan001/kirimaspice/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/kurochan001/kirimaspice/actions/workflows/ci.yml?query=branch%3Amain)
[![Nightly](https://github.com/kurochan001/kirimaspice/actions/workflows/nightly.yml/badge.svg?branch=main)](https://github.com/kurochan001/kirimaspice/actions/workflows/nightly.yml?query=branch%3Amain)
[![C++23](https://img.shields.io/badge/C%2B%2B-23-00599C?logo=cplusplus&logoColor=white)](#ビルド)
[![Linux](https://img.shields.io/badge/OS-Linux-FCC624?logo=linux&logoColor=black)](#ビルド)
[![macOS](https://img.shields.io/badge/OS-macOS-000000?logo=apple&logoColor=white)](#ビルド)
[![License: Apache-2.0 WITH LLVM-exception](https://img.shields.io/badge/license-Apache--2.0%20WITH%20LLVM--exception-blue)](LICENSE)

kirimaspice は、開発初期のオープンソースの SPICE 回路シミュレータで、SystemVerilog シミュレータ
[kirimasim](https://github.com/kurochan001/kirimasim) の姉妹プロジェクトです。SPICE のネットリストを読み、
動作点、DC スイープ、過渡、AC、ノイズ、伝達関数、感度の解析を行い、結果を SPICE3 の raw ファイル、CSV、SSF、WAV で書き出します。
[v0.0.1](CHANGELOG.ja.md) は初の正式リリースです。Linux または macOS でソースからビルドできます。
設計判断に結果を使う前に、[既知の問題](KNOWN_ISSUES.ja.md)を確認してください。

コードの大部分は AI のツールが生成しています。仕様、テスト、レビューには、
[AI ポリシー](docs/spec/AI_POLICY.ja.md)のもとで人が責任を持ちます。

## 現状

![開発分野別の完了・残り件数と、検証済みのデジタル・アナログ混在シミュレーションのマイルストーン M1〜M5。](docs/figures/development-progress.ja.svg)

上段の四角一つが TODO の 1 項目です。塗りつぶしは完了、白抜きは残りの項目を表します。[開発項目の一覧](TODO.ja.md) · [M1〜M5 の検証結果](docs/MIXED_SIGNAL.ja.md#何を照合したか)

2026-12-20 にレベル 1 MOS のバルクダイオード導通を追加した macOS ビルドで、CTest 全 1,826 件に合格しました。以下の Ubuntu の結果は、この変更を加える前の公開コミット `012036c` のものです。[Nightly](https://github.com/kurochan001/kirimaspice/actions/runs/50540500970) では ngspice を実行して比較しました。[通常 CI](https://github.com/kurochan001/kirimaspice/actions/runs/50290114214) では履歴検査に合格し、各コンパイラのジョブでこの比較を 1 件スキップしました。

| CTest の実行環境 | 登録 | 合格 | 失敗 | スキップ | 無効 |
| --- | ---: | ---: | ---: | ---: | ---: |
| macOS 27.2.1 arm64、GCC 16.2.0、ngspice 47（`012036c` に MOS1 の変更を追加） | 1,826 | 1,826 | 0 | 0 | 0 |
| Ubuntu 24.04、GCC、ngspice 42（`012036c`） | 1,826 | 1,826 | 0 | 0 | 0 |
| Ubuntu 24.04、GCC・Clang の各ジョブ（`012036c`） | 1,826 | 1,825 | 0 | 1 | 0 |
| Debian 13、GCC 14.2、ngspice 44.2（`13e1dbe`、ローカル） | 1,809 | 1,809 | 0 | 0 | 0 |

ダイオードと BJT のテスト 6 件は、プロジェクトのモデルカードを使います。BSIM4 の 3 段インバータのテストは、
各段の出力を同梱の ngspice-47 の波形と照合します。許容誤差は 50 mV です。
[測定した誤差と既知の問題](KNOWN_ISSUES.ja.md#テスト)

C++ API と C API では、呼び出し側が固定ステップの過渡解析を進め、計算点を確定し、確定した点に戻せます。
kirimasim と組み合わせたデジタル・アナログ混在シミュレーションで、実数値による電圧源の駆動、双方向 GPIO、アナログとデジタルの波形の同一 FST への記録を検証しました。
[組み込み手順](docs/USER_MANUAL.ja.md#過渡解析を別のプログラムから使う) · [接続例・タイミング図・検証結果](docs/MIXED_SIGNAL.ja.md)

## 扱えるもの

パーサーが受け付ける素子：

| 文字 | 素子 |
| --- | --- |
| `A` | デジタル・アナログ混在のブリッジ（`adc_bridge`、`dac_bridge`）。呼び出し側のプログラムが動かす過渡解析のセッション用で、CLI は入力のエラーで止まる |
| `R`、`C`、`L` | 抵抗、キャパシタ、インダクタ |
| `K` | 相互インダクタンス |
| `V`、`I` | 独立電圧源、独立電流源 |
| `E`、`F`、`G`、`H` | 制御電源（VCVS、CCCS、VCCS、CCVS） |
| `B` | ビヘイビア電源 |
| `D` | ダイオード |
| `Q` | バイポーラトランジスタ（NPN、PNP） |
| `M` | MOSFET と関連するデバイス。モデルの `LEVEL` で選ぶ（下記） |
| `Z` | MESFET（`NMF`、`PMF`） |
| `J` | JFET（`NJF`、`PJF`） |
| `S`、`Y` | SCR、TRIAC |
| `T`、`O` | 無損失と有損失の伝送線路 |
| `X` | サブサーキットのインスタンス |

`M` では、`.model` の `LEVEL` でモデルを選びます。1（既定）、3、8 または 49（BSIM3）、
14 または 54（BSIM4）、10（SiC MOSFET）、11（GaN HEMT）、12（FinFET）、20（VDMOS）、21（IGBT）です。
どこまで実装されているかはモデルごとに違い、それぞれにテストがあります。

CLI は動作点、DC スイープ（入れ子も可）、過渡解析、AC 解析を実行します。解析の行が
1 つもなければ動作点を求めます。`.OP` と `.DC` を併記すると両方を実行します。
`.FOUR` は過渡解析の結果から高調波を求め、`.MEASURE` は過渡解析、DC スイープ、AC の波形を測ります。`.TEMP` で温度を複数指定すると各温度で、
`.STEP PARAM` ではパラメータの値ごとに解析を繰り返します。

`.MODEL`、`.PARAM`、`.SUBCKT` などは回路を定義します。CLI は `.TF`、`.SENS`、`.NOISE` と対応回路の極・零点解析（`.PZ`）を実行します。
`.MC` や `.DISTO` など、読み取った解析をスキップするときは警告を表示します。各ディレクティブの扱いは[リファレンスマニュアル](docs/REFERENCE_MANUAL.ja.md#ディレクティブ)、
ライブラリで利用できる解析は[設計](docs/ARCHITECTURE.ja.md#ライブラリにあるほかの解析)にあります。

電圧源と電流源には DC 値、AC 入力のほか、`PULSE`、`SIN`、`EXP`、`PWL`、`SFFM` の
波形を指定できます。線形ソルバーは SuiteSparse の KLU です。

## ほかの SPICE シミュレータとの比較

無料で使える SPICE シミュレータと kirimaspice を並べました。有償の商用製品は含めていません。
ほかのプログラムの項目は、2026-12-06 に表の下の出典で確認しました。「未確認」は確認していない項目で、
各プログラムの文書で確かめられます。

| | kirimaspice | ngspice | Xyce | LTspice | QSPICE | Spice3 | SPICE2 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 開発元 | The kirimaspice Authors | ngspice の開発者 | Sandia National Laboratories | Analog Devices（当初は Linear Technology） | Qorvo | UC Berkeley | UC Berkeley |
| 開始 | 2026 年 | 1999 年 | 1999 年。オープンソースは 6.0（2013 年）から | 1999 年 | 2023 年 | 1989 年 | 1975 年 |
| 最新のリリース | [v0.0.1](https://github.com/kurochan001/kirimaspice/releases/tag/v0.0.1) | 47（2026 年 8 月） | 7.10（2025 年） | 26.1.1（Windows x64）、26.0.2（macOS） | 未確認 | 3f5（1993 年） | 2G6（1983 年） |
| 開発 | 継続中（初期段階） | 継続中 | 継続中 | 継続中 | 継続中 | 3f5 の後のリリースはない | 終了。2G6 が FORTRAN 版の最後 |
| 言語 | C++23 | C | C++ | 未確認 | 未確認 | C | FORTRAN |
| ライセンス | Apache-2.0 WITH LLVM-exception | 修正 BSD（一部のファイルは異なる） | GPL-3.0-or-later | フリーウェア（ソース非公開） | フリーウェア（ソース非公開）。商用利用も無料 | BSD（現在） | パブリックドメイン |
| OS | Linux、macOS。Windows は未テスト | Linux、Windows、macOS、BSD | Windows 11（シリアル版のみ）、RHEL 8 と 9、macOS | Windows、macOS | Windows 10（64 ビット）と 11 | UNIX ワークステーション | 未確認 |
| 使い方 | コマンドライン（バッチ）。過渡解析のセッションを動かす C と C++ の API。Python のツール | コマンドライン（対話とバッチ）。共有ライブラリ | コマンドライン。C と Python のインターフェース | 回路図エディタと波形ビューア | 回路図エディタと波形ビューア | コマンドラインと X Window のプロット | テキストのネットリストを読み、ラインプリンタ用のリストを出力 |
| デジタル・アナログ混在 | kirimasim と、C API と VPI プラグインでつなぐ | XSPICE のデジタルモデル。`d_cosim` で Verilog や VHDL | Python か VPI で連携 | 理想論理ゲート（`A` デバイス） | Verilog と C++ のブロック | 未確認 | 未確認 |
| テスト | Ubuntu の `012036c` で ngspice を入れて CTest 全 1,826 件に合格 | 回帰テストの回路（`make check` で実行） | 回帰テスト一式を別に公開 | 非公開 | 非公開 | 未確認 | 未確認 |
| ソースからのビルド | CMake と Ninja | `configure` と `make` | CMake（Autotools は 7.10 で非推奨） | ソースなし（インストーラ） | ソースなし（インストーラ） | 未確認 | 未確認 |
| 主な用途 | kirimasim とのデジタル・アナログ混在。ソルバーを順に追う文書 | 汎用。KiCad や Qucs-S の裏で動く | 並列計算機（MPI）での大規模な回路 | Analog Devices のモデルを使うアナログ回路 | 電源回路とアナログ回路 | ngspice の土台 | SPICE を広く使われるものにした版 |

<details>
<summary>出典（2026-12-06 に確認）</summary>

- kirimaspice：[現状](#現状)、[KNOWN_ISSUES のプラットフォーム](KNOWN_ISSUES.ja.md#プラットフォーム)、[デジタル・アナログ混在シミュレーション](docs/MIXED_SIGNAL.ja.md)
- ngspice：[Wikipedia: Ngspice](https://en.wikipedia.org/wiki/Ngspice)（リリース 47、言語、OS、`d_cosim`、共有ライブラリ）、
  [リリースのファイル](https://sourceforge.net/projects/ngspice/files/ng-spice-rework/)、
  [FAQ](https://ngspice.sourceforge.io/faq.html)（ライセンス）、
  [Quality](https://ngspice.sourceforge.io/quality.html)（`make check`）、
  [Debian のソースパッケージの ChangeLog](https://sources.debian.org/src/ngspice/26-1/doc/ChangeLog)（1999 年からの記録）、
  [Wikipedia: List of free electronics circuit simulators](https://en.wikipedia.org/wiki/List_of_free_electronics_circuit_simulators)（KiCad、Qucs-S）
- Xyce：[About Xyce](https://xyce.sandia.gov/about-xyce/)（C++、1999 年から、MPI、ライセンス）、
  [Downloads](https://xyce.sandia.gov/downloads/)（OS）、
  [News](https://xyce.sandia.gov/news/)（7.10）、
  [Release Notes 7.10](https://www.osti.gov/servlets/purl/2585573)（CMake、Autotools）、
  [GOMACTech 2019 の発表資料](https://www.osti.gov/servlets/purl/1639584)（最初のオープンソース版は 2013 年の 6.0）、
  [デジタル・アナログ混在のアプリケーションノート](https://xyce.sandia.gov/files/xyce/AppNote-MixedSignal.pdf)、
  [リリース 7.5 のファイル](https://xyce.sandia.gov/?p=1391)（回帰テスト一式）、
  [GitHub](https://github.com/Xyce/Xyce)（バージョン 3 以降）
- LTspice：[analog.com/ltspice](https://www.analog.com/ltspice)（版、OS、回路図と波形ビューア、モデル）、
  [Wikipedia: LTspice](https://en.wikipedia.org/wiki/LTspice)（1999 年、Linear Technology、フリーウェア）、
  [An Introduction to Using Logic Gates in LTspice](https://www.allaboutcircuits.com/technical-articles/an-introduction-to-using-logic-gates-in-ltspice/)
- QSPICE：[Qorvo: QSPICE](https://qorvo.com/design-hub/design-tools/interactive/qspice)（商用利用も無料、OS）、
  [Qorvo のプレスリリース（2023-07-25）](https://www.qorvo.com/about/news-events/news-releases/2023/qorvo-qspice-revolutionizes-circuit-simulation-for-power-and-analog-designers)、
  [Qorvo のニュース（2025 年）](https://www.qorvo.com/newsroom/news/2025/qorvo-adds-modeling-capabilities-to-award-winning-qspice-circuit-simulation-software)、
  [Hackster.io](https://www.hackster.io/news/qorvo-s-qspice-is-a-free-next-generation-mixed-mode-spice-simulation-tool-bd3222ea0e77)（回路図エディタ、プロット）、
  [Hackaday](https://hackaday.com/2023/08/25/qspice-picks-up-where-ltspice-left-us)（Verilog と C++）
- Spice3 と SPICE2：[Wikipedia: SPICE](https://en.wikipedia.org/wiki/SPICE)

</details>

## ビルド

CMake 3.25 以上、C++23 のコンパイラ、Ninja、Python 3、SuiteSparse の開発用ファイル（KLU 2.3.2 以上。
SuiteSparse 7.6.1 に含まれる版）、Git が必要です。最初の configure にはネットワーク接続が必要です。CMake は
Boost のリリースアーカイブを取得してチェックサムを照合し、残りの依存は Git で指定のコミットを取得します。

Ubuntu 24.04 の場合（CI が入れるパッケージのうち Clang 以外と、CI のランナーには最初から入っている Git です）：

```sh
sudo apt install build-essential cmake ninja-build python3 libsuitesparse-dev git
```

そのうえで、ソースのディレクトリで次を実行します。

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

ビルドディレクトリはどこに置いてもかまいません。`tools/local_ci.py` は `build/` を使います。
SuiteSparse がほかの場所にある場合は、最初のコマンドに `-DCMAKE_PREFIX_PATH=<その場所>` を加えます。

## 実行

ビルドしたら、リポジトリの最上位で分圧回路の例を実行します。

```sh
build/kirimaspice examples/test_simple_divider.sp
```

1 kΩ の抵抗 2 本で 3.3 V を分圧するので、標準出力に `V(n2) = 1.65 V` と表示されます。
ほかの解析も `build/kirimaspice` に次の引数を渡して試せます。

| 調べたいこと | 同梱の例題と引数 | 結果の読み方 |
| --- | --- | --- |
| 動作点 `.OP` | `examples/test_simple_divider.sp` | 標準出力にノード電圧と電源電流が出ます。 |
| ダイオードの I–V 特性 `.DC` | `examples/diode_iv.sp --raw-out diode.raw` | 標準出力はスイープの要約です。各電圧での電源電流は `diode.raw` の `i(v1)` で読めます。 |
| RC の充電波形 `.TRAN` | `examples/rc_step.sp --raw-out step.raw` | `step.raw` の `time` と `v(out)` が時刻と出力電圧です。 |
| RC の周波数応答 `.AC` | `examples/rc_lowpass_ac.sp -o lowpass` | カレントディレクトリの `lowpass_ac.csv` に振幅（dB）と位相（度）が出ます。 |

ネットリストがこうした結果になるまでの計算は、[回路方程式の解き方](docs/SOLVER_ALGORITHMS.ja.md)で追えます。
充電波形の例題と同じ `R1`（1 kΩ）と `C1`（1 µF）の RC 回路で、ネットリストが行列になり、波形の 1 点になるまでを
たどり、ダイオードを加えてニュートン法が必要になるところも示します。

バイナリ raw、SSF、WAV の保存方法は[ユーザーマニュアル](docs/USER_MANUAL.ja.md#結果を保存する)にあります。
すべてのオプションは `build/kirimaspice --help` で確認できます。

## 文書

[文書の案内](docs/README.ja.md)で、したいことから文書を選べます。

- [ユーザーマニュアル](docs/USER_MANUAL.ja.md)：ビルド、ネットリストの書き方、実行、結果の読み方、Python のツール
- [リファレンスマニュアル](docs/REFERENCE_MANUAL.ja.md)：オプション、素子、ディレクティブ、出力形式、C のインターフェース
- [回路方程式の解き方](docs/SOLVER_ALGORITHMS.ja.md)：MNA、スタンプ、ニュートン法、時間積分、誤差推定を RC 回路で追う
- [例題](examples/README.ja.md)：解析解のある小さなネットリスト。CTest が確かめる
- [デジタル・アナログ混在シミュレーション](docs/MIXED_SIGNAL.ja.md)：kirimasim の SystemVerilog の信号と SPICE の節点のつなぎ方と、M1〜M5 の結果
- [ngspice からの移行](docs/PORTING.ja.md)：同じ点と、ネットリストの確認項目
- [用語集](docs/GLOSSARY.ja.md)：文書で使う用語
- [FAQ](docs/FAQ.ja.md)：ネットリストの実行から貢献まで、よくある質問
- [KNOWN_ISSUES.md](KNOWN_ISSUES.ja.md)：分かっている問題
- [設計](docs/ARCHITECTURE.ja.md)：ライブラリの部品と、ネットリストがそれらを通る道筋
- [開発](docs/DEVELOPMENT.ja.md)：開発用のビルド、テスト、push の前の確認、CI
- [CONTRIBUTING.md](CONTRIBUTING.ja.md)：受け付けるものと、コードの変え方
- [CLAUDE.md](CLAUDE.ja.md) と [AGENTS.md](AGENTS.ja.md)：コーディングエージェント（と人）の規則
- [SECURITY.md](SECURITY.ja.md)：脆弱性の報告
- [CODE_OF_CONDUCT.md](CODE_OF_CONDUCT.ja.md)：Contributor Covenant 2.1
- [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.ja.md)：依存とそのライセンス

## kirimasim シリーズ

このリポジトリは kirimasim シリーズの一つです。リポジトリどうしの関係は [kirimasim の README](https://github.com/kurochan001/kirimasim/blob/main/README.ja.md#関連リポジトリ)に、互いにどの版で動かしたかは[一緒に動かした版](https://github.com/kurochan001/kirimasim/blob/main/docs/COMPATIBILITY.ja.md)にあります。

| リポジトリ | 内容 |
| --- | --- |
| [kirimasim](https://github.com/kurochan001/kirimasim) | SystemVerilog シミュレータ本体 |
| [kirimasim-tests](https://github.com/kurochan001/kirimasim-tests) | シミュレータ向けの IEEE 1800-2023 の適合テスト |
| [kirimasim-uvm-tests](https://github.com/kurochan001/kirimasim-uvm-tests) | シミュレータ向けの IEEE 1800.2-2020（UVM）の適合テスト |
| [kirimasim-regress](https://github.com/kurochan001/kirimasim-regress) | 検証計画からの回帰テストと Excel の報告書 |
| [kirimasim-bench](https://github.com/kurochan001/kirimasim-bench) | 文書にした方法での SystemVerilog シミュレータの速度比較 |
| [kirimaspice](https://github.com/kurochan001/kirimaspice) | 姉妹プロジェクトの SPICE 回路シミュレータ（このリポジトリ） |
| [kirimasim-ams](https://github.com/kurochan001/kirimasim-ams) | kirimaspice とのミックスドシグナル・シミュレーションの VPI ブリッジ |
| [kirimasim-fmi](https://github.com/kurochan001/kirimasim-fmi) | FMI 3 の連成シミュレーションのマスター |
| [lsi-verification-handbook](https://github.com/kurochan001/lsi-verification-handbook) | 実行できる例で kirimasim も確かめる LSI 検証のハンドブック |
| [kurochan001/slang](https://github.com/kurochan001/slang) | kirimasim がフロントエンドに使う slang のフォーク |

## ライセンス

kirimaspice のライセンスは Apache License 2.0 with LLVM Exceptions（`Apache-2.0 WITH LLVM-exception`。
[LICENSE](LICENSE) を参照）です。BSIM4 4.8.3 のモデルのコードに基づく 6 つのファイルは、ヘッダに
書いてあるとおり ECL-2.0 にも従います。システムから動的にリンクする KLU と BTF は LGPL-2.1-or-later です。
すべての依存は [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.ja.md) にあります。
