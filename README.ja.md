# kirimaspice

[English](README.md)

[文書の案内](docs/README.ja.md) · [ユーザーマニュアル](docs/USER_MANUAL.ja.md) · [リファレンスマニュアル](docs/REFERENCE_MANUAL.ja.md) · [回路方程式の解き方](docs/SOLVER_ALGORITHMS.ja.md) · [例題](examples/README.ja.md) · [素子モデル](docs/DEVICE_MODELS.ja.md) · [用語集](docs/GLOSSARY.ja.md) · [FAQ](docs/FAQ.ja.md) · [既知の問題](KNOWN_ISSUES.ja.md) · [貢献の仕方](CONTRIBUTING.ja.md) · [第三者の著作物に関する表示](THIRD_PARTY_NOTICES.ja.md)

[![CI](https://github.com/kurochan001/kirimaspice/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/kurochan001/kirimaspice/actions/workflows/ci.yml?query=branch%3Amain)
[![Nightly](https://github.com/kurochan001/kirimaspice/actions/workflows/nightly.yml/badge.svg?branch=main)](https://github.com/kurochan001/kirimaspice/actions/workflows/nightly.yml?query=branch%3Amain)
[![C++23](https://img.shields.io/badge/C%2B%2B-23-00599C?logo=cplusplus&logoColor=white)](#ビルド)
[![Linux](https://img.shields.io/badge/OS-Linux-FCC624?logo=linux&logoColor=black)](#ビルド)
[![macOS](https://img.shields.io/badge/OS-macOS-000000?logo=apple&logoColor=white)](#ビルド)
[![License: Apache-2.0 WITH LLVM-exception](https://img.shields.io/badge/license-Apache--2.0%20WITH%20LLVM--exception-blue)](LICENSE)

kirimaspice は、開発初期のオープンソースの SPICE 回路シミュレータで、SystemVerilog シミュレータ
[kirimasim](https://github.com/kurochan001/kirimasim) の姉妹プロジェクトです。SPICE のネットリストを読み、
動作点、DC スイープ、過渡、AC、ノイズ、伝達関数、感度の解析を行い、結果を SPICE3 の raw ファイル、CSV、WAV で書き出します。
最新の [v0.0.5](https://github.com/kurochan001/kirimaspice/releases/tag/v0.0.5) では、ほかのプログラムから過渡解析を一時停止し、設定を変えて再開できます。
小さな枝電流の収束判定や、刻みより短いパルスの計算も修正しました。
Linux または macOS でソースからビルドできます。
設計判断に結果を使う前に、[既知の問題](KNOWN_ISSUES.ja.md)を確認してください。

**開発版の出力変更**　SSF 出力は削除しました。波形は `--raw-binary-out waves.raw` で保存します。
`-o` は CSV と Touchstone の基底名を指定します。[移行手順](docs/notes/ssf-migration.ja.md)

**開発版 `main` で追加した機能**　過渡解析で Newton 反復が上限に達し、自動復旧も尽きたときに、
制御側のプログラムで設定を変え、[同じステップを試し直せます](docs/RUN_CONTROL.ja.md#収束しなかった過渡ステップを試し直す)。
この機能は v0.0.5 には含まれません。どちらも `--version` では `0.0.5` と表示されるため、`hello` の応答に `retryStep/1` があるかを確認します。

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
| トランジスタのモデルを選び、パラメーターの効き方を見る | [図で見る素子モデル](docs/DEVICE_MODELS.ja.md) |
| ほかのシミュレータと比べて選ぶ | [ほかの SPICE シミュレータとの比較](#ほかの-spice-シミュレータとの比較) |
| ngspice のネットリストを持ってくる | [ngspice からの移行](docs/PORTING.ja.md) |
| 実行で困ったことを解決する | [FAQ](docs/FAQ.ja.md)、[困ったとき](docs/USER_MANUAL.ja.md#困ったとき) |
| 誤りや足りないものを知る | [既知の問題](KNOWN_ISSUES.ja.md) |

## 現状

![開発分野別の完了・残り件数と、検証済みのデジタル・アナログ混在シミュレーションのマイルストーン M1〜M5。](docs/figures/development-progress.ja.svg)

上段の四角一つが TODO の 1 項目です。塗りつぶしは完了、白抜きは残りの項目を表します。[開発項目の一覧](TODO.ja.md) · [残り5件の完了計画案（2026-12-29）](docs/notes/status-plan.ja.md) · [M1〜M5 の検証結果](docs/MIXED_SIGNAL.ja.md#何を照合したか)

2026-12-29 に、開発版 `60f1a7ae` は macOS で CTest 全 2,555 件に合格しました。
Ubuntu の通常の CI では ngspice を入れないため、ngspice を直接実行する比較テスト 1 件をスキップします。

| CTest の実行環境 | 登録 | 合格 | 失敗 | スキップ | 無効 |
| --- | ---: | ---: | ---: | ---: | ---: |
| macOS arm64、GCC 16.2.0、ngspice 47（`60f1a7ae`、ローカル） | 2,555 | 2,555 | 0 | 0 | 0 |
| Ubuntu 24.04、GCC・Clang の各ジョブ（[`60f1a7ae`](https://github.com/kurochan001/kirimaspice/actions/runs/52329748268)） | 2,555 | 2,554 | 0 | 1 | 0 |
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

`.MODEL`、`.PARAM`、`.SUBCKT` などは回路を定義します。CLI は `.TF`、`.SENS`、`.NOISE`、ひずみの解析 `.DISTO`、極・零点解析の `.PZ` を実行します。
`.MC` は、部品の値を乱数で変えながら解析を繰り返し、結果の統計を出します。`.WCASE` は結果の限界を求め、`.OPTIMIZE` は
ほしい結果になる部品の値を探します。
`.control` ブロックでは、解析を繰り返しや条件の中で実行し、その間に回路を変え（`alter`、`alterparam`）、
結果を使って計算し（`let p = v(a)*i(V1)`、`if vecmax(p) > 1`）、スペクトルを求め（`fft`）、テキストの表（`wrdata`）と raw ファイル（`write`）に書き出せます。
`.PLOT` など、使わないディレクティブは警告で名指しします。各ディレクティブの扱いは[リファレンスマニュアル](docs/REFERENCE_MANUAL.ja.md#ディレクティブ)、
ライブラリで利用できる解析は[設計](docs/ARCHITECTURE.ja.md#ライブラリにあるほかの解析)にあります。

電圧源と電流源には DC 値、AC 入力のほか、`PULSE`、`SIN`、`EXP`、`PWL`、`SFFM`、`AM`、`TRNOISE`、`TRRANDOM` の
波形を指定できます。線形ソルバーは SuiteSparse の KLU です。

## ほかの SPICE シミュレータとの比較

無料で使える SPICE シミュレータを比べます。kirimaspice の列は、版を明記した箇所以外は [v0.0.5](https://github.com/kurochan001/kirimaspice/releases/tag/v0.0.5) が対象です。
「未確認」はこの節の出典で確認できなかった項目です。非対応という意味ではありません。

| 必要なもの | まず見るもの | 理由 |
| --- | --- | --- |
| 回路図エディタと波形の画面 | LTspice、QSPICE | どちらも組み込まれている。kirimaspice と ngspice はテキストのネットリストを読む |
| デバイスモデルの多い、成熟したオープンソースのシミュレータ | ngspice | BSIM3、BSIM4、SOI、HiSIM のモデルがあり、OSDI で Verilog-A も使える |
| 計算機クラスタでの非常に大きな回路 | Xyce | MPI の並列計算機向けに作られている |
| SystemVerilog シミュレータと SPICE を同じ時間軸で動かす | kirimaspice と [kirimasim](https://github.com/kurochan001/kirimasim) | C のインターフェースとブリッジをそのために作った。ngspice と Xyce にもそれぞれの方法がある（下の表） |
| SPICE が回路を解く手順を追う | kirimaspice | [回路方程式の解き方](docs/SOLVER_ALGORITHMS.ja.md)で、ネットリストから波形の 1 点までをたどれる |
| 今日の設計判断に使う結果 | すでに検証してあるシミュレータ | kirimaspice は初期段階。[既知の問題](KNOWN_ISSUES.ja.md)を参照 |

### プロジェクトと使い方

| | kirimaspice | ngspice | Xyce | LTspice | QSPICE | Spice3 | SPICE2 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 開発元 | The kirimaspice Authors | ngspice の開発者 | Sandia National Laboratories | Analog Devices（当初は Linear Technology） | Qorvo | UC Berkeley | UC Berkeley |
| 開始 | 2026 年 | 1999 年 | 1999 年。オープンソースは 6.0（2013 年）から | 1999 年 | 2023 年 | 1989 年 | 1975 年 |
| 最新のリリース | [v0.0.5](https://github.com/kurochan001/kirimaspice/releases/tag/v0.0.5) | 47（2026 年 8 月） | 7.10（2025 年） | 26.1.1（Windows x64）、26.0.2（macOS） | 未確認 | 3f5（1993 年） | 2G6（1983 年） |
| 開発 | 継続中（初期段階） | 継続中 | 継続中 | 継続中 | 継続中 | 3f5 の後のリリースはない | 終了。2G6 が FORTRAN 版の最後 |
| 言語 | C++23 | C | C++ | 未確認 | 未確認 | C | FORTRAN |
| ライセンス | Apache-2.0 WITH LLVM-exception | 修正 BSD（一部のファイルは異なる） | GPL-3.0-or-later | フリーウェア（ソース非公開） | フリーウェア（ソース非公開）。商用利用も無料 | BSD（現在） | パブリックドメイン |
| OS | Linux、macOS。Windows は未テスト | Linux、Windows、macOS、BSD | Windows 11（シリアル版のみ）、RHEL 8 と 9、macOS | Windows、macOS | Windows 10（64 ビット）と 11 | UNIX ワークステーション | 未確認 |
| 使い方 | コマンドライン（バッチ）。過渡解析のセッションを動かす C と C++ の API。Python のツール | コマンドライン（対話とバッチ）。共有ライブラリ | コマンドライン。C と Python のインターフェース | 回路図エディタと波形ビューア | 回路図エディタと波形ビューア | コマンドラインと X Window のプロット | テキストのネットリストを読み、ラインプリンタ用のリストを出力 |
| デジタル・アナログ混在 | kirimasim と、C API と VPI プラグインでつなぐ | XSPICE のデジタルモデル。`d_cosim` で Verilog や VHDL | Python か VPI で連携 | 理想論理ゲート（`A` デバイス） | Verilog と C++ のブロック | 未確認 | 未確認 |
| テスト | [v0.0.5](#現状) は Ubuntu で 2,553 件合格、1 件スキップ | 回帰テストの回路（`make check` で実行） | 回帰テスト一式を別に公開 | 非公開 | 非公開 | 未確認 | 未確認 |
| ソースからのビルド | CMake と Ninja | `configure` と `make` | CMake（Autotools は 7.10 で非推奨） | ソースなし（インストーラ） | ソースなし（インストーラ） | 未確認 | 未確認 |
| 主な用途 | kirimasim とのデジタル・アナログ混在。ソルバーを順に追う文書 | 汎用。KiCad や Qucs-S の裏で動く | 並列計算機（MPI）での大規模な回路 | Analog Devices のモデルを使うアナログ回路 | 電源回路とアナログ回路 | ngspice の土台 | SPICE を広く使われるものにした版 |

### 解析

| | kirimaspice | ngspice | Xyce | LTspice | QSPICE | Spice3 | SPICE2 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 動作点 | あり | あり | あり | あり | あり | あり | あり |
| DC スイープ | あり（入れ子は 2 つまで）。電源、抵抗、温度、パラメーター | あり（温度も振れる） | あり | あり（3 電源まで） | あり | あり（入れ子は 2 電源まで） | あり |
| 過渡解析 | あり | あり | あり | あり | あり | あり | あり |
| 小信号 AC | あり | あり | あり | あり | あり | あり | あり |
| 周波数ごとの雑音 | あり | あり | あり | あり | 未確認 | あり | あり |
| 時間領域の雑音 | `TRNOISE` と `TRRANDOM` の電源 | `TRNOISE` と `TRRANDOM` の電源 | 未確認 | 未確認 | あり（線形回路） | 未確認 | 未確認 |
| 伝達関数（`.TF`） | あり | あり | 未確認 | あり | 未確認 | あり | あり |
| 感度（`.SENS`） | DC と AC | DC と AC | あり | 未確認 | 未確認 | DC と AC | DC |
| 極と零点（`.PZ`） | あり | あり | 未確認 | 未確認 | 未確認 | あり | 未確認 |
| 小信号のひずみ（`.DISTO`） | あり | あり | 未確認 | 未確認 | 未確認 | あり | あり |
| 過渡解析の高調波とスペクトル | `.FOUR`。`.control` ブロックの [`fourier` と `fft`](docs/FAQ.ja.md#波形のスペクトルはどうすれば求められますか) | `.FOUR`。`.control` スクリプトの `fourier` と `fft` | `.FOUR`、`.FFT` | `.FOUR` | 波形の FFT | `.FOUR` | `.FOUR` |
| S パラメータ（`.SP`） | あり。Touchstone のファイル | `.SP` | `.LIN` | `.NET`（回路網パラメータ） | 未確認 | 未確認 | 未確認 |
| 周期定常解析 | なし | `.PSS`（実験的） | ハーモニックバランス | 未確認 | 未確認 | 未確認 | 未確認 |
| パラメータのスイープ | `.STEP PARAM`（1 行だけ）、`.DC PARAM`、`.control` の繰り返し | `.control` のスクリプトで繰り返す | `.STEP` | `.STEP` | あり | 未確認 | 未確認 |
| 温度のスイープ | `.TEMP` に複数の値、`.DC TEMP` | `.DC TEMP` | `.STEP TEMP` | `.TEMP` | あり | 未確認 | `.TEMP` |
| モンテカルロ | [`.MC`](docs/FAQ.ja.md#モンテカルロ解析はどうすればできますか) | `.control` のスクリプトで繰り返す | `.SAMPLING` | `.STEP` と `mc()` | あり | 未確認 | 未確認 |
| 乱数シード | `.MC … SEED=n`（正の整数）、乱数電源は `.OPTIONS SEED`、`.control` 内は `setseed` | `setseed` | サンプリングの `SEED`。コマンドラインの `-randseed` が優先 | 未確認 | 未確認 | 未確認 | 未確認 |
| ワーストケース解析 | [`.WCASE`](docs/REFERENCE_MANUAL.ja.md#ワーストケースと最適化) で下限・公称値・上限の全組み合わせを調べる（最大 10 変数） | `.control` の多重ループで列挙 | `.STEP DATA=` に組み合わせの表を指定 | `.STEP` とユーザー定義関数 | 未確認 | 未確認 | 未確認 |
| パラメータの最適化 | [`.OPTIMIZE`](docs/REFERENCE_MANUAL.ja.md#ワーストケースと最適化) で範囲内の最小値・最大値・目標値を局所探索 | ASCO などの外部ツール | `.MEASURE … ERROR` で外部の最適化に使う誤差を求める | 未確認 | 未確認 | 未確認 | 未確認 |
| 測定 | DC スイープ・過渡・AC の `.MEASURE`、`.MEAS` | `.MEAS` | DC・過渡・AC・雑音の `.MEASURE` | `.MEAS` | `.MEAS` | 未確認 | 未確認 |

2 素子の公差を調べる場合、`.WCASE` は 3 × 3 の 9 通り、出典の LTspice の例と同じ方法なら四隅と公称値の 5 通りです。
どちらも調べた点の間にあるピークを見逃すことがあります。kirimaspice では、`.control` ブロックがあると
`.MC`、`.WCASE`、`.OPTIMIZE` は警告を出してスキップします。

### デバイスモデル

| | kirimaspice | ngspice | Xyce | LTspice | QSPICE | Spice3 | SPICE2 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| MOSFET | レベル 1 と 3、BSIM3v3.3、BSIM4 4.8.3 | レベル 1〜6 と 9、BSIM3、BSIM4、BSIMSOI、HiSIM2、HiSIM_HV | Spice3 のモデルの大部分、BSIM の各モデル、PSP | 未確認 | 未確認 | レベル 1〜6（BSIM1、BSIM2 を含む） | レベル 1〜3 |
| FinFET | 簡略なモデル（`LEVEL=12`） | OSDI で BSIM-CMG | BSIM-CMG | 未確認 | 未確認 | なし | なし |
| Verilog-A のモデル | なし | OpenVAF でコンパイルし OSDI で読む | ADMS で C++ に変換 | 未確認 | 未確認 | なし | なし |
| パワーデバイス | VDMOS、IGBT、SiC MOSFET、GaN HEMT、SCR、TRIAC | VDMOS | VDMOS | VDMOS | SiC と GaN のトランジスタ、縦型 MOSFET | 未確認 | 未確認 |
| 素子の自己発熱（例） | ダイオードと VDMOS の [`THERMAL`](docs/REFERENCE_MANUAL.ja.md#パワー素子の自己発熱) | ダイオード、VDMOS、VBIC | MEXTRAM（`LEVEL=505`） | 未確認 | 未確認 | 未確認 | 未確認 |
| バイポーラ | Gummel–Poon | Gummel–Poon、VBIC、HICUM | Spice3 のモデル、VBIC、HICUM、FBH | 未確認 | 未確認 | Gummel–Poon | あり |
| JFET と MESFET | 両方（`J` はレベル 1 と 2、`Z` は Statz） | 両方 | Spice3 のモデルの大部分 | MESFET。JFET は未確認 | JFET。MESFET は未確認 | 両方 | JFET |
| 伝送線路 | 無損失 `T`、有損失 `O` | `T`、`O`、`Y`、結合線路 `P`、RC 線路 `U` | `T`、`O` | `T`、`O`、RC 線路 `U` | 未確認 | `T`、`O`、RC 線路 `U` | あり |
| スイッチ | [`S`、`W`](docs/FAQ.ja.md#スイッチはどう書けばよいですか) | `S`、`W` | 未確認 | `S`、`W` | 未確認 | `SW`、`CSW` モデル | 未確認 |
| ビヘイビア電源 | `B`、`E`・`F`・`G`・`H` の `POLY` | `B`、`POLY` | ユーザー定義の関数を使える式 | 未確認 | C++ と Verilog のブロック | 未確認 | 未確認 |

Spice3 と SPICE2 の「なし」は、その機能が最後のリリース（1993 年と 1983 年）より新しいものです。

### 数値計算

| | kirimaspice | ngspice | Xyce | LTspice | QSPICE | Spice3 | SPICE2 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 積分法 | 後退オイラー、台形則、BDF2、BDF3、NDF2、TR-BDF2 | 台形則、Gear（6 次まで） | 可変次数の台形則（既定）、Gear | 修正台形則（既定）、台形則、Gear | 台形則、Gear | 台形則、Gear | 未確認 |
| 時間刻み | 既定は固定。`ADAPTIVE_STEP=1` で打ち切り誤差から選ぶ | プログラムが選ぶ | 既定は局所打ち切り誤差。`ERROPTION=1` でニュートン反復回数を使う | 未確認 | 誤差から選ぶ | 未確認 | 未確認 |
| 線形ソルバー | KLU | Sparse 1.3（既定）、KLU | KLU、KSparse、SuperLU、AztecOO、Belos、ShyLU | 独自の疎行列ソルバー（Normal と Alternate） | 未確認 | Sparse 1.3 | 未確認 |
| ニュートン法で動作点が求まらないとき | Gmin ステッピング、ソースステッピング、疑似過渡を自動で試す | Gmin ステッピング、ソースステッピングを自動で試す | Gmin と電源のステッピング、MOSFET の連続法、疑似過渡解析 | 未確認 | 未確認 | 未確認 | 未確認 |
| 並列処理 | OpenMP で AC と `.DISTO` の周波数点、`.MC` の各回、`.WCASE` の各条件、一部のベクトル演算を並列化 | OpenMP：BSIM3、BSIM4、SOI のモデル。GPU 向けの CUSPICE | MPI | 未確認 | 未確認 | 未確認 | 未確認 |

速度は比べていません。[どのくらい速いですか？](docs/FAQ.ja.md#どのくらい速いですか)を参照してください。

### 入力と出力

| | kirimaspice | ngspice | Xyce | LTspice | QSPICE | Spice3 | SPICE2 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| ほかのプログラムのネットリスト | 方言が違うところは ngspice に合わせる。[LTspice の書き方も多くを読む](docs/PORTING.ja.md#ltspice-用のネットリスト)。ほかは未確認 | PSPICE、LTspice、HSPICE 向けのモード | XDM が HSPICE と PSPICE のネットリストを変換 | 未確認 | SPICE のネットリストと他社のモデル | SPICE2 | — |
| 出力ファイル | SPICE3 raw（ASCII、バイナリ）、WAV、CSV（AC、`.DISTO`、`.MC`）、テキストの表、Touchstone | raw、テキストの表、Touchstone | `.prn` のテキスト、raw（ASCII、バイナリ） | raw（バイナリ、ASCII）、WAV | 等間隔の時刻で書き出し | raw | 印字したリスト |
| 波形を見る | 画面はない。[Python のツール](docs/USER_MANUAL.ja.md#python-のツールを使う)が matplotlib で描く | 組み込みのプロット | ほかのプログラム | 組み込みのビューア | 組み込みのビューア | nutmeg | ラインプリンタのプロット |
| 回路図を描く | なし | KiCad、Qucs-S、XSCHEM と組み合わせる | gEDA、Qucs-S と組み合わせる | 組み込みのエディタ | 組み込みのエディタ | 未確認 | なし |
| 自動化 | Python のツール、`.control` の一部、[標準入出力による制御](docs/RUN_CONTROL.ja.md) | `.control` のスクリプト、共有ライブラリ | C と Python のインターフェース | コマンドラインのバッチモード | コマンドライン、Python | nutmeg のコマンド | 未確認 |

<details>
<summary>出典（概要は 2026-12-06、詳細は 2026-12-20、追記分は 2026-12-27 に確認）</summary>

- kirimaspice：[現状](#現状)、[KNOWN_ISSUES のプラットフォーム](KNOWN_ISSUES.ja.md#プラットフォーム)、[デジタル・アナログ混在シミュレーション](docs/MIXED_SIGNAL.ja.md)、[リファレンスマニュアル](docs/REFERENCE_MANUAL.ja.md)、[ライブラリにあるほかの解析](docs/ARCHITECTURE.ja.md#ライブラリにあるほかの解析)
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
- LTspice：[analog.com/ltspice](https://www.analog.com/ltspice)（版、OS、回路図と波形ビューア、モデル）、
  [コマンドとショートカットの一覧](https://www.analog.com/en/resources/technical-articles/ltspice-keyboard-shortcuts.html)（解析、`.STEP`、`.MEAS`、`.NET`、WAV、バッチモード、ソルバー）、
  [SPICE Differentiation](https://www.analog.com/cn/resources/technical-articles/spice-differentiation.html)（積分法、疎行列ソルバー）、
  [LTspice IV のユーザーガイド](https://www.ee.columbia.edu/~dvallancourt/LTspiceIV/LTspice_User_Guide.pdf)（VDMOS、MESFET、伝送線路、スイッチ。古い版）、
  [Wikipedia: LTspice](https://en.wikipedia.org/wiki/LTspice)（1999 年、Linear Technology、フリーウェア）、
  [An Introduction to Using Logic Gates in LTspice](https://www.allaboutcircuits.com/technical-articles/an-introduction-to-using-logic-gates-in-ltspice/)
- QSPICE：[Qorvo: QSPICE](https://qorvo.com/design-hub/design-tools/interactive/qspice)（商用利用も無料、OS）、
  [Qorvo のプレスリリース（2023-07-25）](https://www.qorvo.com/about/news-events/news-releases/2023/qorvo-qspice-revolutionizes-circuit-simulation-for-power-and-analog-designers)、
  [Qorvo のニュース（2025 年）](https://www.qorvo.com/newsroom/news/2025/qorvo-adds-modeling-capabilities-to-award-winning-qspice-circuit-simulation-software)、
  [QSPICE: A Mission to Get SPICE Right](https://www.powersystemsdesign.com/articles/qspice-a-mission-to-get-spice-right/22/22315)（積分法、モンテカルロ、FFT、時間領域の雑音、SiC と GaN、コマンドライン）、
  [Electronics For You（2026-07-21）](https://www.electronicsforu.com/technology-trends/qorvo-qspice-a-guide-to-circuit-simulation)（解析、JFET、Python）、
  [時間刻みについての Qorvo の記事](https://www.qorvo.com/design-hub/technical-articles/spicier-spice-free-fast-circuit-simulation-for-mixed-analog-and-digital)、
  [Qorvo のフォーラム](https://forum.qorvo.com/c/qspice/9)（`.MEAS`）、
  [Hackster.io](https://www.hackster.io/news/qorvo-s-qspice-is-a-free-next-generation-mixed-mode-spice-simulation-tool-bd3222ea0e77)（回路図エディタ、プロット）、
  [Hackaday](https://hackaday.com/2023/08/25/qspice-picks-up-where-ltspice-left-us)（Verilog と C++）
- Spice3 と SPICE2：[Wikipedia: SPICE](https://en.wikipedia.org/wiki/SPICE)、
  [Spice3f のマニュアル](https://www.ee.iitm.ac.in/~ravia/ee540/spice3.manual.pdf)（4.4.3 節まで読んだ）、
  [SPICE3 の実装の手引き UCB/ERL M89/44](https://www2.eecs.berkeley.edu/Pubs/TechRpts/1989/ERL-89-46.pdf)（SPICE2 の入力）、
  [SPICE 2G のユーザーガイド](https://www.eecg.utoronto.ca/~ali/spice/part1.html)（解析と素子）。Spice3 の Sparse 1.3 は ngspice のマニュアル 1.1.2 による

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
| RC の熱雑音 `.NOISE` | `examples/rc_noise.sp --raw-out noise.raw` | `noise.raw` に雑音密度と積分値の 2 つのプロットが入ります。 |
| RC の周波数応答 `.AC` | `examples/rc_lowpass_ac.sp -o lowpass` | カレントディレクトリの `lowpass_ac.csv` に振幅（dB）と位相（度）が出ます。 |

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
