# kirimaspice

本プロジェクトの開発に AI を利用しています。人が仕様と変更の採否を判断します。[AI 開発方針](AI_POLICY.ja.md)

[English](README.md)

[文書の案内](docs/README.ja.md) · [ユーザーマニュアル](docs/USER_MANUAL.ja.md) · [リファレンスマニュアル](docs/REFERENCE_MANUAL.ja.md) · [回路方程式の解き方](docs/SOLVER_ALGORITHMS.ja.md) · [例題](examples/README.ja.md) · [素子モデル](docs/DEVICE_MODELS.ja.md) · [用語集](docs/GLOSSARY.ja.md) · [電子回路シミュレーションの歴史](docs/CIRCUIT_SIMULATION_HISTORY.ja.md) · [FAQ](docs/FAQ.ja.md) · [既知の問題](KNOWN_ISSUES.ja.md) · [貢献の仕方](CONTRIBUTING.ja.md) · [第三者の著作物に関する表示](THIRD_PARTY_NOTICES.ja.md)

[![CI](https://github.com/kurochan001/kirimaspice/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/kurochan001/kirimaspice/actions/workflows/ci.yml?query=branch%3Amain)
[![Nightly](https://github.com/kurochan001/kirimaspice/actions/workflows/nightly.yml/badge.svg?branch=main)](https://github.com/kurochan001/kirimaspice/actions/workflows/nightly.yml?query=branch%3Amain)
[![C++26](https://img.shields.io/badge/C%2B%2B-26-00599C?logo=cplusplus&logoColor=white)](#ビルド)
[![Linux](https://img.shields.io/badge/OS-Linux-FCC624?logo=linux&logoColor=black)](#ビルド)
[![macOS](https://img.shields.io/badge/OS-macOS-000000?logo=apple&logoColor=white)](#ビルド)
[![License: Apache-2.0 WITH LLVM-exception](https://img.shields.io/badge/license-Apache--2.0%20WITH%20LLVM--exception-blue)](LICENSE)

### 商用シミュレータおよびその他の商用EDAツールの取り扱い

商用製品のライセンス契約では、リバースエンジニアリング、競合製品の開発を目的とした利用、比較・評価結果の公開などが制限されている場合があります。

本プロジェクトでは、ライセンス契約への抵触を防ぎ、開発の独立性と検証の再現性を確保するため、個々の製品のライセンス条件にかかわらず、以下の行為を禁止します。

- 本プロジェクトの開発・調査・比較・検証を目的として、商用シミュレータやその他の商用EDAツールを実行すること
- これらの製品との動作・性能・実行結果の比較
- リバースエンジニアリングや内部動作の調査
- 上記の行為を第三者に依頼すること
- これらの製品の出力や診断情報を利用・投稿すること

第三者が取得した結果や、匿名化した抜粋・要約も禁止の対象です。ファイルの添付や外部リンクによる共有も禁止します。

実装や検証の根拠には、公開された規格・仕様、自作の最小再現例、解析解、独立した参照モデル、[プロジェクトが認めたオープンソースツール](docs/OPEN_SOURCE_TOOLS.ja.md)を使用してください。

## プロジェクトの概要

kirimaspice は、開発初期のオープンソースの SPICE 回路シミュレータで、SystemVerilog シミュレータ
[kirimasim](https://github.com/kurochan001/kirimasim) の姉妹プロジェクトです。SPICE のネットリストを読み、
動作点、DC スイープ、過渡、AC、ノイズ、伝達関数、感度の解析を行い、結果を SPICE3 の raw ファイル、CSV、WAV で書き出します。
Linux または macOS でソースからビルドできます。
設計判断に結果を使う前に、[既知の問題](KNOWN_ISSUES.ja.md)を確認してください。

**[v0.0.6](https://github.com/kurochan001/kirimaspice/releases/tag/v0.0.6) への移行**　SSF 出力を廃止しました。
波形は `--raw-binary-out waves.raw` で保存します。`-o` は CSV と Touchstone の基底名を指定します。
[移行手順](docs/notes/ssf-migration.ja.md) · [リリースノート](CHANGELOG.ja.md)

**Verilog-A モデル対応（[OSDI 0.5 経由](docs/notes/verilog-a-osdi-plan.ja.md#run)・実験的機能）**
OpenVAF などでモデルを事前にコンパイルし、信頼できるネイティブライブラリを `--osdi` で読み込みます。
OSDI と [HDF5 出力](docs/notes/hdf5-output.ja.md)は[ビルド時に有効にします](#ビルド)。

周期が既知の駆動回路には [`.PSS`](docs/PERIODIC_ANALYSIS.ja.md) を使えます。AC 掃引では電圧と電流を複素数で raw ファイルに保存します。
制御側は `hello` の応答で [`retryStep/1`](docs/RUN_CONTROL.ja.md#収束しなかった過渡ステップを試し直す) への対応を確認し、
過渡解析で収束しなかったステップを設定変更後に再試行できます。

コードの大部分は AI のツールが生成しています。仕様、テスト、レビューには、
[AI ポリシー](docs/spec/AI_POLICY.ja.md)のもとで人が責任を持ちます。

![ネットリストをプログラム kirimaspice に渡すと、読み取り、素子を行列に書き込み、ニュートン法と KLU で解いて、標準出力と raw、AC の CSV、WAV のファイルに結果を出す。下段では、ホストのプログラムが C のインターフェースで kirimaspice_c を 1 点ずつ進める。](docs/figures/overview.ja.svg)

入り口は二つあります。プログラム `kirimaspice` は、ネットリストを受け取って結果とファイルを書き出します。
共有ライブラリ `kirimaspice_c` を使うと、SystemVerilog シミュレータの kirimasim のような別のプログラムから、
過渡解析を 1 点ずつ進められます。

| したいこと | 行き先 |
| --- | --- |
| ビルドして最初の回路を動かす | [ビルド](#ビルド)、[実行](#実行) |
| 使いたい素子と解析があるか確かめる | [扱えるもの](#扱えるもの) |
| 答えの分かっている小さな回路で学ぶ | [例題](examples/README.ja.md) |
| SPICE と Spectre の歴史や参考文献を調べる | [電子回路シミュレーションの歴史](docs/CIRCUIT_SIMULATION_HISTORY.ja.md) · [参考図書と論文](docs/CIRCUIT_SIMULATION_HISTORY.ja.md#reading) |
| トランジスタのモデルを選び、パラメーターの効き方を見る | [図で見る素子モデル](docs/DEVICE_MODELS.ja.md) |
| 信頼済みのコンパイル済み Verilog-A モデルを試す | [OSDI の分圧回路](docs/notes/verilog-a-osdi-plan.ja.md#run)（実験用） |
| ほかのシミュレータと比べて選ぶ | [ほかの SPICE シミュレータとの比較](#ほかの-spice-シミュレータとの比較) |
| ngspice のネットリストを持ってくる | [ngspice からの移行](docs/PORTING.ja.md) |
| 実行で困ったことを解決する | [FAQ](docs/FAQ.ja.md)、[困ったとき](docs/USER_MANUAL.ja.md#困ったとき) |
| 誤りや足りないものを知る | [既知の問題](KNOWN_ISSUES.ja.md) |

## 現状

![開発分野別の完了・残り件数、検証済みの混在シミュレーション M1〜M5、開発計画の各項目の進捗。](docs/figures/development-progress.ja.svg)

上段の四角一つが TODO の 1 項目です。塗りつぶしは完了、白抜きは残りの項目を表します。[開発項目の一覧](TODO.ja.md) · [開発計画と結果](#開発計画と結果) · [M1〜M5 の検証結果](docs/MIXED_SIGNAL.ja.md#何を照合したか)

2027-01-01 に macOS arm64 で `7c84adfe` の既定構成（C++26）を検証し、全 2,576 件が合格しました。
下表の OSDI と HDF5 を有効にした結果は、2026-12-31 に `94cf1ba8` で測定したものです。
C++26 移行時の[全件テストと数値比較](docs/DEVELOPMENT.ja.md#compare-standards)では、C++23 と C++26 の両方で全 2,576 件が合格しました。
移行前の Ubuntu の通常 CI では ngspice が必要な 1 件をスキップしていました。現在は通常 CI でも ngspice を入れます。

| CTest の実行環境 | 登録 | 合格 | 失敗 | スキップ | 無効 |
| --- | ---: | ---: | ---: | ---: | ---: |
| macOS arm64、GCC 16.2.0、ngspice 47、C++26 既定（`7c84adfe`、ローカル） | 2,576 | 2,576 | 0 | 0 | 0 |
| Debian 13 x86-64、GCC 14.2、ngspice 44.2、C++26 既定（`0a939818`、ローカル） | 2,576 | 2,576 | 0 | 0 | 0 |
| Debian 13 x86-64、GCC 14.2、ngspice 44.2、C++23（`0a939818`、ローカル） | 2,576 | 2,576 | 0 | 0 | 0 |
| macOS arm64、GCC 16.2.0、ngspice 47（`94cf1ba8`、ローカル） | 2,575 | 2,575 | 0 | 0 | 0 |
| macOS arm64、Apple Clang 21、ngspice 47、OSDI・HDF5 有効（`94cf1ba8`、ローカル） | 2,583 | 2,583 | 0 | 0 | 0 |
| macOS arm64、GCC 16.2.0、ngspice 47（v0.0.6、ローカル） | 2,575 | 2,575 | 0 | 0 | 0 |
| Ubuntu 24.04、GCC・Clang の各ジョブ（[v0.0.6](https://github.com/kurochan001/kirimaspice/actions/runs/52874111165)） | 2,575 | 2,574 | 0 | 1 | 0 |
| Ubuntu 24.04、GCC、ngspice 42（[`85872dd4`、Nightly](https://github.com/kurochan001/kirimaspice/actions/runs/52863306782)） | 2,575 | 2,575 | 0 | 0 | 0 |
| Ubuntu 24.04、GCC、ngspice 42、OSDI 有効（[`94d725ff`、suite](https://github.com/kurochan001/kirimaspice/actions/runs/52749882765)） | 2,583 | 2,583 | 0 | 0 | 0 |
| Ubuntu 24.04、GCC・Clang の各ジョブ（[v0.0.5](https://github.com/kurochan001/kirimaspice/actions/runs/52318526316)） | 2,554 | 2,553 | 0 | 1 | 0 |
| Ubuntu 24.04、GCC・Clang の各ジョブ（[v0.0.3](https://github.com/kurochan001/kirimaspice/actions/runs/51963581216)） | 2,424 | 2,423 | 0 | 1 | 0 |
| Ubuntu 24.04、GCC、ngspice 42（[v0.0.3、Nightly](https://github.com/kurochan001/kirimaspice/actions/runs/52013331292)） | 2,424 | 2,424 | 0 | 0 | 0 |
| Debian 13、GCC 14.2、ngspice 44.2（`13e1dbe`、ローカル） | 1,809 | 1,809 | 0 | 0 | 0 |

ダイオードと BJT のテスト 6 件は、プロジェクトのモデルカードを使います。BSIM4 の 3 段インバータのテストは、
各段の出力を同梱の ngspice-47 の波形と照合します。許容誤差は 50 mV です。
[測定した誤差と既知の問題](KNOWN_ISSUES.ja.md#テスト)

C++ API と C API では、呼び出し側が固定ステップの過渡解析を進め、計算点を確定し、確定した点に戻せます。
kirimasim と組み合わせたデジタル・アナログ混在シミュレーションで、実数値による電圧源の駆動、双方向 GPIO、アナログとデジタルの波形の同一 FST への記録を検証しました。
[組み込み手順](docs/USER_MANUAL.ja.md#過渡解析を別のプログラムから使う) · [接続例・タイミング図・検証結果](docs/MIXED_SIGNAL.ja.md)

<a id="今後の開発計画"></a>

## 開発計画と結果

**8 項目中 8 項目完了**　`main` · 2026-12-30

[開発計画](docs/notes/status-plan.ja.md)は **6 件中 6 件完了**。別に管理する [OSDI 対応](docs/notes/verilog-a-osdi-plan.ja.md)は **2 段階とも検証済み** です。

| 順 | 開発項目 | 進捗と結果 |
| ---: | --- | --- |
| 1 | [既定の時間刻み](docs/notes/status-plan.ja.md#step) | **✓ 完了**　既定は固定刻み。`ADAPTIVE_STEP=1` で可変刻みに切り替えられます。 |
| 2 | [SCR・TRIAC の動作点](docs/notes/status-plan.ja.md#devices) | **✓ 完了**　保持電流を下回る遷移領域に対応し、解の受け入れ時にラッチを確定します。 |
| 3 | [過渡解析の性能](docs/notes/status-plan.ja.md#performance) | **✓ 評価完了**　積分係数を共有する試作で BSIM4 リングと RC ラダーが遅くなったため、現行の実装を維持しました。 |
| 4 | [大きなファイルの分割](docs/notes/status-plan.ja.md#files) | **✓ 完了**　5 ファイルを役割ごとに分割。テストと代表回路の出力が一致しました。 |
| 5 | [OSDI の単独試験と DC 解析](docs/notes/status-plan.ja.md#osdi-dc) | **✓ 検証済み**　M0〜M3 で分圧回路の 1.65 V 出力とダイオードの DC 掃引を確認。 |
| 6 | [周期定常解析（PSS）](docs/notes/status-plan.ja.md#pss) | **✓ 完了**　[`.PSS`](docs/PERIODIC_ANALYSIS.ja.md) で周期が既知の駆動回路を解析し、収束後の 1 周期を保存できます。 |
| 7 | [HDF5 出力](docs/notes/status-plan.ja.md#hdf5) | **✓ 完了**　[HDF5 出力](docs/notes/hdf5-output.ja.md)を有効にすると、倍精度で保存した波形の一部を読み出せます。 |
| 8 | [OSDI の対応拡大](docs/notes/status-plan.ja.md#osdi-more) | **✓ 検証済み**　M4〜M7 で AC・過渡解析と状態復元を確認し、BSIM-CMG 112.1.0 の DC・AC・過渡解析と雑音スペクトルを ngspice 47 と照合しました。 |

OSDI の両段階は macOS arm64 と [Linux x86-64](docs/notes/verilog-a-osdi-plan.ja.md#linux-x86-64-での検証) で検証しました。

[v0.0.6 のリリースノート](CHANGELOG.ja.md) · [既知の問題](KNOWN_ISSUES.ja.md)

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
| `J` | JFET（`NJF`、`PJF`。レベル 1 と 2） |
| `S`、`W` | 電圧か電流で制御するスイッチ |
| ノードが 3 つの `S`、`Y` | SCR、TRIAC |
| `T`、`O` | 無損失と有損失の伝送線路 |
| `N` | `--osdi` で指定した信頼できる [OSDI 0.5 ライブラリ](docs/notes/verilog-a-osdi-plan.ja.md#run)のコンパイル済み Verilog-A モデル（実験用、既定は無効） |
| `X` | サブサーキットのインスタンス |

`M` では、`.model` の `LEVEL` でモデルを選びます。1（既定）、3、8 または 49（BSIM3）、
14 または 54（BSIM4）、10（SiC MOSFET）、11（GaN HEMT）、12（FinFET）、20（簡単な VDMOS）、21（IGBT）です。
`VDMOS` 型の `.model` は、ngspice や LTspice のパワー MOSFET です。
どこまで実装されているかはモデルごとに違い、それぞれにテストがあります。
[図で見る素子モデル](docs/DEVICE_MODELS.ja.md)で、曲線を比べて選べます。

CLI は動作点、DC スイープ（入れ子も可）、過渡解析、AC 解析を実行します。解析の行が
1 つもなければ動作点を求めます。`.OP` と `.DC` を併記すると両方を実行します。
`.FOUR` は過渡解析の結果から高調波を求め、`.MEASURE` は過渡解析、DC スイープ、AC の波形を測ります。`.TEMP` で温度を複数指定すると各温度で、
`.STEP PARAM` ではパラメータの値ごとに解析を繰り返します。

`.MODEL`、`.PARAM`、`.SUBCKT` などは回路を定義します。CLI は `.TF`、`.SENS`、`.NOISE`、ひずみ解析 `.DISTO`、極・零点解析 `.PZ`、S パラメータ解析 `.SP` にも対応します。
駆動回路の定常波形を 1 周期分保存するには、[`.PSS`](docs/PERIODIC_ANALYSIS.ja.md) を単独で実行します。
`.MC` は、部品の値を乱数で変えながら解析を繰り返し、結果の統計を出します。`.WCASE` は結果の限界を求め、`.OPTIMIZE` は
ほしい結果になる部品の値を探します。
`.control` ブロックでは、解析を繰り返しや条件の中で実行し、その間に回路を変え（`alter`、`alterparam`）、
結果を使って計算し（`let p = v(a)*i(V1)`、`if vecmax(p) > 1`）、スペクトルを求め（`fft`）、テキストの表（`wrdata`）と raw ファイル（`write`）に書き出せます。
`.PLOT` など、使わないディレクティブは警告で名指しします。各ディレクティブの扱いは[リファレンスマニュアル](docs/REFERENCE_MANUAL.ja.md#ディレクティブ)、
ライブラリで利用できる解析は[設計](docs/ARCHITECTURE.ja.md#ライブラリにあるほかの解析)にあります。

電圧源と電流源には DC 値、AC 入力のほか、`PULSE`、`SIN`、`EXP`、`PWL`、`SFFM`、`AM`、`TRNOISE`、`TRRANDOM` の
波形を指定できます。線形ソルバーは SuiteSparse の KLU です。

## ほかの SPICE シミュレータとの比較

無料で使える SPICE シミュレータを比べます。kirimaspice の列は v0.0.6 が対象です。
[公開版 v0.0.5](https://github.com/kurochan001/kirimaspice/releases/tag/v0.0.5) との差は[v0.0.6 のリリースノート](CHANGELOG.ja.md)にまとめています。
ほかの列は節末の資料に基づき、旧版のマニュアルを使った箇所は出典に示しました。
「未確認」は資料で確認できなかった項目で、非対応という意味ではありません。同じ指令名やモデル名でも、既定値や結果が異なることがあります。

| 必要なもの | まず見るもの | 理由 |
| --- | --- | --- |
| 回路図エディタと波形の画面 | LTspice、QSPICE | どちらも回路図エディタと波形ビューアを内蔵。ngspice では KiCad や Qucs-S で回路図を描ける |
| デバイスモデルの多い、成熟したオープンソースのシミュレータ | ngspice | BSIM3、BSIM4、SOI、HiSIM のモデルがあり、OSDI で Verilog-A も使える |
| 計算機クラスタでの非常に大きな回路 | Xyce | MPI の並列計算機向けに作られている |
| SystemVerilog シミュレータと SPICE を同じ時間軸で動かす | kirimaspice と [kirimasim](https://github.com/kurochan001/kirimasim) | [kirimasim-ams](https://github.com/kurochan001/kirimasim-ams) が VPI で接続し、kirimasim が両方の波形を 1 つの FST ファイルに書く |
| SPICE が回路を解く手順を追う | kirimaspice | [回路方程式の解き方](docs/SOLVER_ALGORITHMS.ja.md)で、ネットリストから波形の 1 点までをたどれる |
| 今日の設計判断に使う結果 | すでに検証してあるシミュレータ | kirimaspice は初期段階。[既知の問題](KNOWN_ISSUES.ja.md)を参照 |

### プロジェクトと使い方

| | kirimaspice | ngspice | Xyce | LTspice | QSPICE | Spice3 | SPICE2 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 開発元 | The kirimaspice Authors | ngspice の開発者 | Sandia National Laboratories | Analog Devices（当初は Linear Technology） | Qorvo | UC Berkeley | UC Berkeley |
| 開始 | 2026-11-14 | 1999 年 | 1999 年。オープンソースは 6.0（2013 年）から | 1999 年 | 2023 年 | 1985 年（3A1） | 1975 年 |
| 確認した配布版 | [v0.0.6](https://github.com/kurochan001/kirimaspice/releases/tag/v0.0.6) | 47（2026 年 8 月） | 7.10（2025 年） | 26.2.1（Windows x64、macOS）、26.0.2（Windows 11 ARM64） | 未確認 | 3f5 | 2G6（1983 年） |
| 開発 | 継続中（初期段階） | 継続中 | 継続中 | 継続中 | 継続中 | 過去の配布版 | 終了。2G6 が FORTRAN 版の最後 |
| 言語 | v0.0.6 の既定は C++23 | C | C++ | 未確認 | 未確認 | C | FORTRAN |
| ライセンス | Apache-2.0 WITH LLVM-exception | 修正 BSD（一部のファイルは異なる） | GPL-3.0-or-later | フリーウェア（ソース非公開） | フリーウェア（ソース非公開）。商用利用も無料 | BSD（現在） | パブリックドメイン |
| OS | Linux、macOS。Windows は未テスト | Linux、Windows、macOS、BSD | Windows 11（シリアル版のみ）、RHEL 8 と 9、macOS | Windows、macOS | Windows 10（64 ビット）と 11 | UNIX、MS-DOS | UNIX、VMS |
| 使い方 | コマンドライン（バッチ）。過渡解析のセッションを動かす C と C++ の API。Python のツール | コマンドライン（対話とバッチ）。共有ライブラリ | コマンドライン。C と Python のインターフェース | 回路図エディタと波形ビューア | 回路図エディタと波形ビューア | コマンドラインと X Window のプロット | テキストのネットリストを読み、ラインプリンタ用のリストを出力 |
| デジタル・アナログ混在 | kirimasim と VPI・固定刻みの C API で連携。`A` ブリッジにはホストが必要 | XSPICE のデジタルモデル。`d_cosim` で Verilog や VHDL | `U` デジタル素子。外部とは Python や VPI で連携 | 理想論理ゲート（`A` デバイス） | Verilog と C++ のブロック | 未確認 | 未確認 |
| 公開されたテスト結果・テスト一式 | [構成ごとの結果](#現状)と[テスト一式](tests/) | 回帰テストの回路（`make check` で実行） | 回帰テスト一式を別に公開 | 未確認 | 未確認 | 未確認 | 未確認 |
| ソースからのビルド | CMake と Ninja | `configure` と `make` | CMake（Autotools は 7.10 で非推奨） | ソースなし（インストーラ） | ソースなし（インストーラ） | 未確認 | 未確認 |
| 主な用途 | kirimasim とのデジタル・アナログ混在。ソルバーを順に追う文書 | 汎用。KiCad や Qucs-S の裏で動く | 並列計算機（MPI）での大規模な回路 | Analog Devices のモデルを使うアナログ回路 | 電源回路とアナログ回路 | ngspice の土台 | SPICE を広く使われるものにした版 |

### 解析

| | kirimaspice | ngspice | Xyce | LTspice | QSPICE | Spice3 | SPICE2 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 動作点 | あり | あり | あり | あり | あり | あり | あり |
| DC スイープ | あり（入れ子は 2 つまで）。電源、抵抗、温度、パラメーター | 電源、抵抗、温度。2 重まで | 複数の電源、多くの素子パラメータ、温度 | あり（3 電源まで） | あり | あり（入れ子は 2 電源まで） | 電源を 2 重まで |
| 過渡解析 | あり | あり | あり | あり | あり | あり | あり |
| 初期条件 | [`.IC`、`UIC`](docs/TRANSIENT_ANALYSIS.ja.md#初期条件)、動作点の初期推定には `.NODESET` | `.IC`、`UIC`、`.NODESET` | `.IC`、`UIC` または `NOOP`、`.NODESET` | `.IC`、`UIC`、`.NODESET` | `.IC`、`UIC` | `.IC`、`UIC`、`.NODESET` | `.IC`、`UIC`、`.NODESET` |
| 小信号 AC | あり | あり | あり | あり | あり | あり | あり |
| 周波数ごとの雑音 | `.NOISE`（素子の雑音） | `.NOISE`（Sparse 1.3 使用時） | あり | あり | `.NOISE` | あり | あり |
| 過渡解析での雑音・乱数の与え方 | 明示的に指定した電源のみ（`TRNOISE`、`TRRANDOM`） | `TRNOISE` と `TRRANDOM` の電源 | 未確認 | 未確認 | あり（線形回路） | 未確認 | 未確認 |
| 伝達関数（`.TF`） | あり | あり | 未確認 | あり | 未確認 | あり | あり |
| 感度（`.SENS`） | DC と AC | DC と AC | DC、AC、過渡 | 未確認 | 未確認 | DC と AC | DC |
| 極と零点（`.PZ`） | あり（伝送線路を除く） | あり（伝送線路を除く） | 未確認 | 未確認 | 未確認 | あり（伝送線路を除く） | 未確認 |
| 小信号のひずみ（`.DISTO`） | あり | あり | 未確認 | 未確認 | 未確認 | あり | あり |
| 過渡解析の高調波とスペクトル | `.FOUR`。`.control` ブロックの [`fourier` と `fft`](docs/FAQ.ja.md#波形のスペクトルはどうすれば求められますか) | `.FOUR`。`.control` スクリプトの `fourier` と `fft` | `.FOUR`、`.FFT` | `.FOUR` とビューアの FFT | `.FOUR` とビューアの FFT | `.FOUR` と対話コマンド `fourier` | `.FOUR` |
| S パラメータ解析 | `.SP`（雑音パラメータは計算しない） | `.SP`（雑音解析も指定可） | `.LIN` | `.NET` | `.NET` | 未確認 | 未確認 |
| 周期定常解析（PSS） | [`.PSS` と C++ API](docs/PERIODIC_ANALYSIS.ja.md)（周期が既知の駆動回路） | `.PSS`（自励回路向けの実験的なシューティング法） | ハーモニックバランス（`.HB`） | 未確認 | 未確認 | 未確認 | 未確認 |
| パラメータのスイープ | `.STEP PARAM`（1 行だけ）、`.DC PARAM`、`.control` の繰り返し | `.control` のスクリプトで繰り返す | `.STEP` | `.STEP` | `.STEP` | ループ内で `alter` | 未確認 |
| 温度のスイープ | `.TEMP` に複数の値、`.DC TEMP` | `.DC TEMP` | `.STEP TEMP`、`.DC TEMP` | `.TEMP`、`.STEP TEMP` | あり | 未確認 | `.TEMP` |
| モンテカルロ | [`.MC`](docs/FAQ.ja.md#モンテカルロ解析はどうすればできますか) | `.control` のスクリプトで繰り返す | `.SAMPLING` | `.STEP` と `mc()` | `.STEP` と `Random()` または `Gauss()` | 未確認 | 未確認 |
| 乱数シード | `.MC … SEED=n`（正の整数）、乱数電源は `.OPTIONS SEED`、`.control` 内は `setseed` | `setseed` | サンプリングの `SEED`。コマンドラインの `-randseed` が優先 | モンテカルロの乱数列を再現可能。時計でシードを更新する設定もある | `.OPTION SEED=n` または `SEEDCLOCK` | 未確認 | 未確認 |
| ワーストケース解析 | [`.WCASE`](docs/REFERENCE_MANUAL.ja.md#ワーストケースと最適化) で下限・公称値・上限の全組み合わせを調べる（最大 10 変数） | `.control` の多重ループで列挙 | `.STEP DATA=` に組み合わせの表を指定 | `.STEP` とユーザー定義関数 | `.STEP` とユーザー定義関数 | 未確認 | 未確認 |
| パラメータの最適化 | [`.OPTIMIZE`](docs/REFERENCE_MANUAL.ja.md#ワーストケースと最適化) で範囲内の最小値・最大値・目標値を局所探索 | ASCO などの外部ツール | `.MEASURE … ERROR` で外部の最適化に使う誤差を求める | 未確認 | 未確認 | 未確認 | 未確認 |
| 測定 | DC スイープ・過渡・AC の `.MEASURE`。`meas` コマンドでは SP も可 | `.MEAS` | DC・過渡・AC・雑音・FFT の `.MEASURE` | AC・DC・OP・過渡・TF・雑音の `.MEAS` | `.MEAS` | 未確認 | 未確認 |

2 素子の公差を調べる場合、`.WCASE` は 3 × 3 の 9 通り、出典の LTspice の例と同じ方法なら四隅と公称値の 5 通りです。
どちらも調べた点の間にあるピークを見逃すことがあります。kirimaspice では、`.control` ブロックがあると
`.MC`、`.WCASE`、`.OPTIMIZE` は警告を出してスキップします。

### デバイスモデル

| | kirimaspice | ngspice | Xyce | LTspice | QSPICE | Spice3 | SPICE2 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| MOSFET | レベル 1 と 3、BSIM3v3.3、BSIM4 4.8.3 | レベル 1〜6 と 9、BSIM3、BSIM4、BSIMSOI、HiSIM2、HiSIM_HV | Spice3 のモデルの大部分、BSIM の各モデル、PSP | レベル 1〜3、BSIM3、BSIM4、BSIMSOI、EKV（IV の資料） | MOS3、BSIM3（利用例） | レベル 1〜6（BSIM1、BSIM2 を含む） | レベル 1〜3 |
| FinFET | 簡略なモデル（`LEVEL=12`）、または OSDI 有効時に BSIM-CMG 112.1.0 | OSDI で BSIM-CMG | BSIM-CMG | 未確認 | 未確認 | なし | なし |
| Verilog-A のモデル | 実験用の [OSDI 0.5](docs/notes/verilog-a-osdi-plan.ja.md#run) で動作点・DC・AC・過渡・ノイズ解析に対応 | OpenVAF でコンパイルし OSDI で読む | ADMS で C++ に変換 | 未確認 | 未確認 | なし | なし |
| パワーデバイス | VDMOS、IGBT、SiC MOSFET、GaN HEMT、SCR、TRIAC | VDMOS | VDMOS（`LEVEL=18`） | VDMOS、IGBT | SiC と GaN のトランジスタ、縦型 MOSFET | 未確認 | 未確認 |
| 素子の自己発熱（例） | ダイオードと VDMOS の [`THERMAL`](docs/REFERENCE_MANUAL.ja.md#パワー素子の自己発熱) | ダイオード、VDMOS、VBIC | MEXTRAM（`LEVEL=505`） | 未確認 | 未確認 | 未確認 | 未確認 |
| バイポーラ | Gummel–Poon | Gummel–Poon、VBIC、HICUM | Spice3 のモデル、VBIC、HICUM、FBH | 修正 Gummel–Poon、VBIC | 未確認 | Gummel–Poon | 修正 Gummel–Poon |
| JFET と MESFET | 両方（`J` はレベル 1 と 2、`Z` は Statz） | 両方 | 両方 | 両方 | JFET。MESFET は未確認 | 両方 | JFET |
| 伝送線路 | 無損失 `T`、有損失 `O` | `T`、`O`、`Y`、結合線路 `P`、RC 線路 `U` | `T`、`O`（小信号 AC では集中定数の `YTRANSLINE` で近似） | `T`、`O`、RC 線路 `U` | 未確認 | `T`、`O`、RC 線路 `U` | 無損失 `T` |
| スイッチ | [`S`、`W`](docs/FAQ.ja.md#スイッチはどう書けばよいですか) | `S`、`W` | `S`、`W`、式で制御する `S` | `S`、`W` | 電圧制御スイッチ | `SW`、`CSW` モデル | 未確認 |
| ビヘイビア電源と多項式電源 | `B`、`E`・`F`・`G`・`H` の `POLY` | `B`、XSPICE による `POLY` | `B`、`POLY` | `B` | `B` | `B` | `E`・`F`・`G`・`H` の `POLY` |

**モデルを移植するときは、`LEVEL` がどのモデルを選ぶか確認してください。**
たとえば MOSFET の `LEVEL=10` は kirimaspice では SiC MOSFET、ngspice 47 では B4SOI です。
波形を比べる前に[モデルとパラメータ](docs/REFERENCE_MANUAL.ja.md#モデル)を照合してください。

### 数値計算

| | kirimaspice | ngspice | Xyce | LTspice | QSPICE | Spice3 | SPICE2 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 積分法 | 台形則（固定刻みの既定）、後退オイラー、BDF2、BDF3、NDF2、TR-BDF2 | 台形則（既定）、後退オイラー、Gear（2〜6 次） | 後退オイラーと台形則の自動切替（既定）、2 次 Gear | 台形則（26 の既定）、修正台形則、Gear | 台形則（既定）、後退オイラー、Gear | 台形則（既定）、Gear | 台形則（既定）、Gear（2〜6 次） |
| 時間刻み | 既定は固定刻み。折れ点や再試行では短縮。`ADAPTIVE_STEP=1` で局所打ち切り誤差を使う | 可変。上限は `TMAX` | 既定は局所打ち切り誤差。`ERROPTION=1` でニュートン反復回数を使う | 可変。上限は `dTmax` | 誤差から選ぶ | 可変。上限は `TMAX` | 既定は打ち切り誤差。2 次までなら `LVLTIM=1` で反復回数を使える |
| `.TRAN TSTEP TSTOP …` の `TSTEP` | [固定刻みの間隔または可変刻みの初期値](docs/TRANSIENT_ANALYSIS.ja.md#時間とコマンドライン) | 刻みの目安。`TMAX` の既定値にも影響 | 初期刻みの計算に使用 | 初期刻みの目安（IV の資料） | Berkeley 形式では無視。第 4 引数 `MAXSTEP` が上限 | 印字間隔または刻みの目安 | 印字間隔または刻みの目安 |
| 線形ソルバー | [KLU](docs/notes/klu-and-sparse.ja.md) | Sparse 1.3（既定）、KLU（`.NOISE` は対象外） | KLU、KSparse、AztecOO、Belos、オプションで SuperLU と ShyLU | 独自の疎行列ソルバー（Normal と Alternate） | 未確認 | Sparse 1.3 | 未確認 |
| 動作点の収束を助ける方法 | Gmin ステッピング、ソースステッピング、疑似過渡を順に自動で試す | Gmin と電源のステッピング、`optran` も選択可 | Gmin と電源のステッピング、MOSFET の連続法、疑似過渡解析 | Gmin と電源のステッピング、減衰付き疑似過渡解析 | Gmin と電源のステッピング、疑似過渡解析 | 未確認 | ソースステッピング |
| 並列処理 | OpenMP で AC と `.DISTO` の周波数点、`.MC` の各回、`.WCASE` の各条件、一部のベクトル演算を並列化 | BSIM3、BSIM4、B4SOI の一部の版で OpenMP | MPI（KLU、KSparse、SuperLU の線形ソルバーは直列） | CPU のマルチスレッド（`.OPTIONS THREADS=n`） | 未確認 | 未確認 | 未確認 |

たとえば kirimaspice で `.tran 1u 10m 0 100u` と書くと、既定では 1 µs 刻みです。
`ADAPTIVE_STEP=1` では初期刻みが 1 µs、上限が 100 µs です。
可変刻みの `METHOD=auto` は既定で後退オイラーと BDF2 を使い、`MAXORD=3` なら BDF3 も選べます。
[素子モデルの一部の項](docs/TRANSIENT_ANALYSIS.ja.md#デバイスモデルの制約)は独自の積分法を使います。

速度は比べていません。[どのくらい速いですか？](docs/FAQ.ja.md#どのくらい速いですか)を参照してください。

### 入力と出力

| | kirimaspice | ngspice | Xyce | LTspice | QSPICE | Spice3 | SPICE2 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| ネットリスト・モデルの取り込み | 方言が違うところは ngspice に合わせる。[LTspice の書き方も多くを読む](docs/PORTING.ja.md#ltspice-用のネットリスト)。ほかは未確認 | PSPICE、LTspice、HSPICE 向けのモード | XDM で PSpice、HSPICE と Spectre の一部を変換 | 他社の `.MODEL`、`.SUBCKT` ファイル | SPICE のネットリストと他社のモデル | SPICE2 | — |
| 出力ファイル | SPICE3 raw（ASCII、バイナリ）、WAV、CSV（AC、`.DISTO`、`.MC`）、Touchstone、テキストの表、任意の HDF5 | raw、テキストの表、WAV | `.prn` のテキスト、CSV、raw（ASCII、バイナリ） | raw（バイナリ、ASCII）、WAV | `.qraw`、等間隔の時刻で書き出し | raw（ASCII、バイナリ） | 印字したリスト |
| Touchstone の書き出し | `.SP` で `.sNp`（基準インピーダンスが共通なら v1、異なる場合は v2.0） | `wrs2p`（2 ポート、v1） | `.LIN`（v1 または v2） | 未確認 | 未確認 | 未確認 | 未確認 |
| 波形を見る | [Python のツール](docs/USER_MANUAL.ja.md#python-のツールを使う)で描画。VS Code では回路図と波形を相互参照 | 組み込みのプロット、matplotlib を使う `pyplot` | ほかのプログラム | 組み込みのビューア | 組み込みのビューア | nutmeg | ラインプリンタのプロット |
| 出力信号の選択 | raw に保存する信号は `.SAVE` で指定。`.PROBE` で電流を追加 | `.SAVE`、`.PROBE` | `.PRINT`（`.SAVE` は動作点の保存） | `.SAVE` | `.SAVE` | `.SAVE` | `.PRINT`、`.PLOT` |
| 回路図の作成・編集 | kirimasim-vscode 開発版でネットリストから回路図を自動生成し、図から元のネットリストを編集 | KiCad、Qucs-S、XSCHEM と組み合わせる | gEDA、Qucs-S と組み合わせる | 組み込みのエディタ | 組み込みのエディタ | 未確認 | なし |
| VS Code 連携の例 | [kirimasim-vscode 開発版](https://github.com/kurochan001/kirimasim-vscode/blob/b90b03bb928c083525f82abb595570416c47c4bf/README.ja.md#kirimaspice-の対応バージョン)で実行、過渡解析の一時停止・設定変更・再開 | [DSpice](https://marketplace.visualstudio.com/items?itemName=DSpice-VSCode.dspice-circuit-simulator) で回路図作成、実行、波形表示 | 未確認 | [LTspice for VSCode](https://marketplace.visualstudio.com/items?itemName=whyfz399.vscode-ltspice) でネットリストを色分け | 未確認 | 未確認 | 未確認 |
| 自動化 | Python のツール、`.control` の一部、[標準入出力による制御](docs/RUN_CONTROL.ja.md) | `.control` のスクリプト、共有ライブラリ | C と Python のインターフェース | コマンドラインのバッチモード | コマンドライン、Python | nutmeg のコマンド | 未確認 |
| 過渡解析の再開 | 同じプロセスで[一時停止・再開](docs/RUN_CONTROL.ja.md)。[API セッション](docs/USER_MANUAL.ja.md#過渡解析を別のプログラムから使う)内で確定・巻き戻し | `snsave` と `snload` でファイルに保存・復元（XSPICE 素子と多項式電源を除く） | `.OPTIONS RESTART` のチェックポイントファイル | `.SAVESTATE` と `.LOADSTATE` のファイル（24.1 以降） | 未確認 | 中断後に `resume` | 未確認 |

**VS Code で使う場合**　kirimaspice v0.0.5 または v0.0.6 と、[kirimasim-vscode の `main` からビルドした拡張機能](https://github.com/kurochan001/kirimasim-vscode/blob/b90b03bb928c083525f82abb595570416c47c4bf/README.ja.md#インストール)を組み合わせます。
公開済みの拡張機能 v0.1.0 には SPICE 機能がありません。
本体の [`kirimaspice inspect`](docs/INSPECT.ja.md) が回路の接続を JSON で出力し、拡張機能が回路図を描きます。
解析後は[回路図に電圧と電流を表示](https://github.com/kurochan001/kirimasim-vscode/blob/b90b03bb928c083525f82abb595570416c47c4bf/README.ja.md#回路図に値を表示するs5)できます。

<details>
<summary>出典（比較表を 2026-12-29 に更新）</summary>

- kirimaspice：[現状](#現状)、[KNOWN_ISSUES のプラットフォーム](KNOWN_ISSUES.ja.md#プラットフォーム)、[デジタル・アナログ混在シミュレーション](docs/MIXED_SIGNAL.ja.md)、[リファレンスマニュアル](docs/REFERENCE_MANUAL.ja.md)、[ライブラリにあるほかの解析](docs/ARCHITECTURE.ja.md#ライブラリにあるほかの解析)
- kirimaspice の [v0.0.6 リファレンス](docs/REFERENCE_MANUAL.ja.md)（指令、モデル、出力形式）と[過渡解析](docs/TRANSIENT_ANALYSIS.ja.md)
- 2026-12-29 に確認した資料
  - ngspice の[リリース 47](https://ngspice.sourceforge.io/news.html)（WAV、`pyplot`）と[マニュアル 47](https://ngspice.sourceforge.io/docs/ngspice-47-manual.pdf) の 1.2、4〜5、7.6、11〜13 節（解析、電源、モデル、ソルバー、OpenMP、状態保存、`wrs2p`）
  - Xyce の [Reference Guide 7.10](https://xyce.sandia.gov/download/2068/?tmstv=1754510749) の 2.1〜2.3、5.1、6.2 節（解析、再開、出力、素子、積分法、AC の制限）と [XDM 2.7](https://xyce.sandia.gov/files/xyce/XDM_User_Guide_2.7.pdf) の 1、6 章（ネットリスト変換）
  - Analog Devices の[早見表](https://www.analog.com/media/en/news-marketing-collateral/solutions-bulletins-brochures/ltspice-keyboard-shortcuts.pdf) 2〜4 ページ（指令、素子、ソルバーの既定値）、[積分法の変更](https://ez.analog.com/design-tools-and-calculators/ltspice/f/q-a/602383/different-results-with-modified-trap-in-26-0-1)、[時間刻み](https://ez.analog.com/design-tools-and-calculators/ltspice/f/q-a/604125/is-it-possible-to-force-a-fixed-internal-time-step-in-ltspice-transient-simulation/599802)、[スレッド](https://ez.analog.com/design-tools-and-calculators/ltspice/f/q-a/592257/option-to-limit-the-maximum-number-of-threads)、[乱数シード](https://www.analog.com/en/resources/technical-articles/random-numbers-in-ltspice.html)、[他社モデル](https://www.analog.com/en/resources/technical-articles/ltspice-how-to-import-third-party-models.html)
  - Qorvo Tech Forum の開発者回答と利用例 — [MOSFET モデル](https://forum.qorvo.com/t/defining-mos-with-attributes-or-model-setting-level/20379)、 [`.NOISE` とスイッチ](https://forum.qorvo.com/t/noise-analysis-vcsw-issue/16207)、[`.NET`](https://forum.qorvo.com/t/net-network-parameters-simulation-with-touchstone-s2p-file/24862)、[`.FOUR`](https://forum.qorvo.com/t/fourier-component/16045)、[`B` 電源](https://forum.qorvo.com/t/behavioral-impedances-r-l-and-c/15098)、[`.qraw`](https://forum.qorvo.com/t/file-extensions-used-by-qspice/14296)、[`.SAVE`](https://forum.qorvo.com/t/is-there-a-way-to-save-internal-node-voltages-of-an-hierarchical-entry/22263)、
  [`.TRAN`](https://forum.qorvo.com/t/data-points-sample-rate/15346)、[初期条件](https://forum.qorvo.com/t/initial-conditions-not-working/14331)、[積分法](https://forum.qorvo.com/t/solvers-in-qspice/22610)、[収束](https://forum.qorvo.com/t/pseudo-transient-analysis/22323)、[公差解析](https://forum.qorvo.com/t/monte-carlo-and-worst-case-analysis/14200)、[乱数シード](https://forum.qorvo.com/t/alternate-version-of-monte-carlo-schematic-capture/25111)
  - Berkeley の[リリース履歴（UCB/ERL M90/112、付録 A）](https://digicoll.lib.berkeley.edu/nanna/record/137677/files/ERL-90-112.pdf?registerDownload=1&version=1&withMetadata=0&withWatermark=0#page=116)、[配布版](https://ptolemy.berkeley.edu/projects/embedded/pubs/downloads/spice/)、[Spice3 の OS](https://ptolemy.berkeley.edu/projects/embedded/pubs/downloads/spice/spice.html)。SPICE2G の手引きの[素子](https://www.eecg.utoronto.ca/~ali/spice/part2.html)、[制御文](https://www.eecg.utoronto.ca/~ali/spice/part4.html)、[付録 B](https://www.eecg.utoronto.ca/~ali/spice/appendices.html)
- 2026-12-27 に追加で確認した資料
  - ngspice の[制御言語の解説 9 節](https://ngspice.sourceforge.io/ngspice-control-language-tutorial.html)（多重ループ）、[マニュアル 46](https://ngspice.sourceforge.io/docs/ngspice-46-manual.pdf)（`TRRANDOM`、`setseed`、自己発熱）、[マニュアル 44](https://ngspice.sourceforge.io/docs/ngspice-44-manual.pdf)（ASCO）
  - Xyce の [Reference Guide 7.9](https://xyce.sandia.gov/files/xyce/Xyce_Reference_Guide_7.9.pdf)（`.STEP DATA`、`.MEASURE`、`TIMEINT`、サンプリングのシード、MEXTRAM）
  - Analog Devices の [LTspice のワーストケース解析例](https://www.analog.com/en/resources/technical-articles/ltspice-worst-case-circuit-analysis-with-minimal-simulations-runs.html)（`mc()`、`.STEP`、公差の上下限の組み合わせ）
- ngspice：[Wikipedia: Ngspice](https://en.wikipedia.org/wiki/Ngspice)（リリース 47、言語、OS、`d_cosim`、共有ライブラリ、XSCHEM）、
  [リリースのファイル](https://sourceforge.net/projects/ngspice/files/ng-spice-rework/)、
  [FAQ](https://ngspice.sourceforge.io/faq.html)（ライセンス）、
  [Quality](https://ngspice.sourceforge.io/quality.html)（`make check`）、
  [Debian のソースパッケージの ChangeLog](https://sources.debian.org/src/ngspice/26-1/doc/ChangeLog)（1999 年からの記録）、
  [Wikipedia: List of free electronics circuit simulators](https://en.wikipedia.org/wiki/List_of_free_electronics_circuit_simulators)（KiCad、Qucs-S）、
  [マニュアル](https://ngspice.sourceforge.io/docs/ngspice-html-manual/manual.xhtml)。Ubuntu の `ngspice-doc` パッケージにある版 42 を読み（解析 1.2 と 15.3、MOSFET のレベル 11.2、オプション 15.1、動作点 15.3.5、OpenMP 16.10、互換モード 16.14、Verilog-A 13.2）、2026 年 3 月の版 47+ の目次と合わせた。
  `fourier` と `fft` は、2026-12-27 に ngspice-47 を動かして確かめた
- Xyce：[About Xyce](https://xyce.sandia.gov/about-xyce/)（C++、1999 年から、MPI、ライセンス、デバイスモデル、ADMS、式）、
  [Downloads](https://xyce.sandia.gov/downloads/)（OS）、
  [News](https://xyce.sandia.gov/news/)（7.10、XDM、HICUM、サンプリング）、
  [Release Notes 7.10](https://www.osti.gov/servlets/purl/2585573)（CMake、Autotools）、
  [Users' Guide 7.9](https://www.osti.gov/servlets/purl/2480112)（解析 7 章、連続法 8 章、線形ソルバー 11.4、出力 9 章、GUI がないこと 2.2）、
  [2014 年の MOS-AK ワークショップの発表資料](https://www.osti.gov/servlets/purl/1319760)（BSIM-CMG）、
  [GOMACTech 2019 の発表資料](https://www.osti.gov/servlets/purl/1639584)（最初のオープンソース版は 2013 年の 6.0）、
  [デジタル・アナログ混在のアプリケーションノート](https://xyce.sandia.gov/files/xyce/AppNote-MixedSignal.pdf)、
  [リリース 7.5 のファイル](https://xyce.sandia.gov/?p=1391)（回帰テスト一式）、
  [GitHub](https://github.com/Xyce/Xyce)（バージョン 3 以降）
- LTspice：[analog.com/ltspice](https://www.analog.com/en/resources/design-tools-and-calculators/ltspice-simulator.html)（版、OS、回路図と波形ビューア、モデル）、
  [コマンドとショートカットの一覧](https://www.analog.com/en/resources/technical-articles/ltspice-keyboard-shortcuts.html)（解析、`.STEP`、`.MEAS`、`.NET`、WAV、バッチモード、ソルバー）、
  [SPICE Differentiation](https://www.analog.com/cn/resources/technical-articles/spice-differentiation.html)（積分法、疎行列ソルバー）、
  [LTspice IV のユーザーガイド](https://www.ee.columbia.edu/~dvallancourt/LTspiceIV/LTspice_User_Guide.pdf)（旧版。97、127〜156 ページと伝送線路・スイッチの項）、
  [Wikipedia: LTspice](https://en.wikipedia.org/wiki/LTspice)（1999 年、Linear Technology、フリーウェア）、
  [An Introduction to Using Logic Gates in LTspice](https://www.allaboutcircuits.com/technical-articles/an-introduction-to-using-logic-gates-in-ltspice/)
- QSPICE：[Qorvo: QSPICE](https://www.qorvo.com/design-hub/calculators-simulation/qspice)（商用利用も無料、OS）、
  [Qorvo のプレスリリース（2023-07-25）](https://www.qorvo.com/about/news-events/news-releases/2023/qorvo-qspice-revolutionizes-circuit-simulation-for-power-and-analog-designers)、
  [Qorvo のニュース（2025 年）](https://www.qorvo.com/newsroom/news/2025/qorvo-adds-modeling-capabilities-to-award-winning-qspice-circuit-simulation-software)、
  [QSPICE: A Mission to Get SPICE Right](https://www.powersystemsdesign.com/articles/qspice-a-mission-to-get-spice-right/22/22315)（積分法、モンテカルロ、FFT、時間領域の雑音、SiC と GaN、コマンドライン）、
  [Electronics For You（2026-07-21）](https://www.electronicsforu.com/technology-trends/qorvo-qspice-a-guide-to-circuit-simulation)（解析、JFET、Python）、
  [時間刻みについての Qorvo の記事](https://www.qorvo.com/design-hub/technical-articles/spicier-spice-free-fast-circuit-simulation-for-mixed-analog-and-digital)、
  [Qorvo のフォーラム](https://forum.qorvo.com/c/qspice/9)（`.MEAS`）、
  [Hackster.io](https://www.hackster.io/news/qorvo-s-qspice-is-a-free-next-generation-mixed-mode-spice-simulation-tool-bd3222ea0e77)（回路図エディタ、プロット）、
  [Hackaday](https://hackaday.com/2023/08/25/qspice-picks-up-where-ltspice-left-us)（Verilog と C++）
- Spice3 と SPICE2：[Wikipedia: SPICE](https://en.wikipedia.org/wiki/SPICE)、
  [Spice3f のマニュアル](https://intra.ece.ucr.edu/~rlake/EE135/SPICE/BerkeleySpice/doc.pdf)（1.1.4、3.2.3、4、5 節。解析、電源、オプション、対話コマンド）、
  [SPICE3 Version 3C1 User’s Guide、UCB/ERL M89/46](https://www2.eecs.berkeley.edu/Pubs/TechRpts/1989/Archive/ERL-89-46.pdf)（SPICE2 の入力）、
  [SPICE 2G のユーザーガイド](https://www.eecg.utoronto.ca/~ali/spice/part1.html)（解析と素子）。Spice3 の Sparse 1.3 は ngspice のマニュアル 1.1.2 による

</details>

## ビルド

[公開版 v0.0.6](https://github.com/kurochan001/kirimaspice/tree/v0.0.6) と `main` では、ビルドの既定値が異なります。
手元のソースに合わせて選んでください。どちらのビルドかは `kirimaspice --version` で分かります。公開版は `0.0.6`、`main` は `0.0.7-dev` とビルドしたコミットを表示します。

| ソース | C++ 規格 | CMake の最低版 | 選び方 |
| --- | --- | --- | --- |
| `main` | C++26 | 3.30 | 既定 |
| `main` | C++23 | 3.25 | 構成時に `-DCMAKE_CXX_STANDARD=23` を指定 |
| v0.0.6 | C++23 | 3.25 | 既定 |

選んだ規格に対応したコンパイラ、Ninja、Git、SuiteSparse の開発用ファイル（KLU 2.3.2 以上。SuiteSparse 7.6.1 に含まれる版）が必要です。
`main` では既定でテストが有効になり、Python 3.12 以上が必要です。[プログラムだけをビルドする](docs/FAQ.ja.md#テストを除いてプログラムだけをビルドできますか)こともできます。
初回の構成にはネットワーク接続が必要です。CMake は Boost のアーカイブのチェックサムを照合し、ほかの依存ライブラリは Git で指定のコミットを取得します。

Ubuntu 24.04 で GCC 14 を使う例です。CMake が 3.30 より古い場合は、次のように仮想環境で更新します。
全テストを実行するために ngspice も入れます。

```sh
sudo apt install build-essential g++-14 cmake ninja-build python3-venv libsuitesparse-dev git ngspice
python3 -m venv build-venv
. build-venv/bin/activate
python3 -m pip install cmake==3.31.6
export CC=gcc-14 CXX=g++-14
```

規格やコンパイラを変える際はビルド先を分けてください。
[両規格でのテストと数値比較](docs/DEVELOPMENT.ja.md#compare-standards)

ソースのディレクトリで次を実行します。

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

ビルドディレクトリはどこに置いてもかまいません。`tools/local_ci.py` は `build/` を使います。
SuiteSparse がほかの場所にある場合は、最初のコマンドに `-DCMAKE_PREFIX_PATH=<その場所>` を加えます。

v0.0.6 では次の 2 機能を選べます。既定はどちらも無効です。使う機能の指定を `cmake -S` の行に追加して再ビルドします。

| CMake での指定 | 有効になる機能 |
| --- | --- |
| `-DKIRIMASPICE_WITH_OSDI=ON` | `--osdi` で信頼できるネイティブライブラリを 1 個読み込みます。[分圧回路のコンパイルと実行](docs/notes/verilog-a-osdi-plan.ja.md#run) |
| `-DKIRIMASPICE_WITH_HDF5=ON` | `--hdf5-out` で[波形を保存](docs/notes/hdf5-output.ja.md)します。Shuffle と DEFLATE に対応した HDF5 の C ライブラリとヘッダーが必要です。 |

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
| RC の熱雑音 `.NOISE` | `examples/rc_noise.sp --raw-out noise.raw` | `noise.raw` に雑音密度と積分値の 2 つのプロットが入ります。 |
| RC の周波数応答 `.AC` | `examples/rc_lowpass_ac.sp -o lowpass --raw-out ac.raw` | `ac.raw` に複素数の `v(out)`、`lowpass_ac.csv` に振幅（dB）と位相（度）が出ます。 |

ネットリストがこうした結果になるまでの計算は、[回路方程式の解き方](docs/SOLVER_ALGORITHMS.ja.md)で追えます。
充電波形の例題と同じ `R1`（1 kΩ）と `C1`（1 µF）の RC 回路で、ネットリストが行列になり、波形の 1 点になるまでを
たどり、ダイオードを加えてニュートン法が必要になるところも示します。

バイナリ raw、WAV の保存方法は[ユーザーマニュアル](docs/USER_MANUAL.ja.md#結果を保存する)にあります。
すべてのオプションは `build/kirimaspice --help` で確認できます。

## 文書

[文書の案内](docs/README.ja.md)で、したいことから文書を選べます。

- [ユーザーマニュアル](docs/USER_MANUAL.ja.md)：ビルド、ネットリストの書き方、実行、結果の読み方、Python のツール
- [例題](examples/README.ja.md)：解析解と図のある 20 の小さなネットリスト。CTest が確かめる
- [図で見る素子モデル](docs/DEVICE_MODELS.ja.md)：どのモデルを選ぶか、曲線のどの部分がどのパラメーターで決まるか
- [リファレンスマニュアル](docs/REFERENCE_MANUAL.ja.md)：オプション、素子、ディレクティブ、出力形式、C のインターフェース
- [回路方程式の解き方](docs/SOLVER_ALGORITHMS.ja.md)：MNA、スタンプ、ニュートン法、時間積分、誤差推定を RC 回路で追う
- [線形ソルバーは KLU だけで十分か](docs/notes/klu-and-sparse.ja.md) · RC 回路の雑音解析の比較と Sparse 1.3 を再検討する条件
- [デジタル・アナログ混在シミュレーション](docs/MIXED_SIGNAL.ja.md)：kirimasim の SystemVerilog の信号と SPICE の節点のつなぎ方と、M1〜M5 の結果
- [ネットリストの回路を JSON で出す](docs/INSPECT.ja.md)：回路図を描くプログラムのための、`kirimaspice inspect` の出力
- [ほかのプログラムから実行を追い、制御する](docs/RUN_CONTROL.ja.md)：一時停止と、伸びていく波形のための `--control=stdio`
- [実行結果の JSON](docs/RUN_RESULT.ja.md)：`--result` が書く、終了コード、読んだファイル、測定結果、メッセージ、収束失敗時のノード名（取得できた場合）
- [ngspice からの移行](docs/PORTING.ja.md)：同じ点と、ネットリストの確認項目
- [用語集](docs/GLOSSARY.ja.md)：文書で使う用語
- [FAQ](docs/FAQ.ja.md)：ビルドとネットリストの実行から、協調シミュレーション、貢献まで、よくある質問。短い答えの一覧表つき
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
[LICENSE](LICENSE) を参照）です。BSIM4 4.8.3 のモデルのコードに基づく 7 つのファイルは、ヘッダに
書いてあるとおり ECL-2.0 にも従います。システムから動的にリンクする KLU と BTF は LGPL-2.1-or-later です。
すべての依存は [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.ja.md) にあります。
