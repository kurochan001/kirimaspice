# FAQ

[English](FAQ.md) · [プロジェクトの README](../README.ja.md) · この文書は英語版を正とします。日本語版はその訳で、両者が食い違う場合は英語版に従います。

**2026-12-06 に全体を確認**（`60c52d5`）。素子ごとの積分法は `bbf12e0` のコードで確認しました。
ここでの答えは、今の kirimaspice の振る舞いです。詳しくは
[ユーザーマニュアル](USER_MANUAL.ja.md)と[リファレンスマニュアル](REFERENCE_MANUAL.ja.md)に、分かっている
問題は [KNOWN_ISSUES](../KNOWN_ISSUES.ja.md) に、用語は[用語集](GLOSSARY.ja.md)にあります。

- [実行して確かめる](#実行して確かめる)
- [ネットリストと互換性](#ネットリストと互換性)
- [結果と精度](#結果と精度)
- [プラットフォームと性能](#プラットフォームと性能)
- [開発と貢献](#開発と貢献)

## 実行して確かめる

### 自分の回路で kirimaspice を使えますか？

[v0.0.1](../CHANGELOG.ja.md) は初の正式リリースです。まず解析解が分かる小さな回路で結果を照合してください。
プログラムは、ネットリストの
[動作点](GLOSSARY.ja.md#operating-point)、[DC スイープ](GLOSSARY.ja.md#dc-sweep)、
[過渡解析](GLOSSARY.ja.md#transient)、[AC 解析](GLOSSARY.ja.md#ac-analysis)、
[伝達関数](GLOSSARY.ja.md#transfer-function)、[感度](GLOSSARY.ja.md#sensitivity)、
[雑音解析](GLOSSARY.ja.md#noise-analysis)を実行し、その後に [`.MEASURE`](GLOSSARY.ja.md#measure) と
[`.FOUR`](GLOSSARY.ja.md#fourier) を求めます。`.TEMP` の温度ごと、[`.STEP PARAM`](GLOSSARY.ja.md#parameter-step)
の値ごとにも実行します。
パーサーが読むデバイスのパラメーターなど、実際に効いてくる制限が
いくつかあるので、結果に頼る前に [KNOWN_ISSUES](../KNOWN_ISSUES.ja.md) を読んでください。

### 結果を再現できるように、何を残せばよいですか？

版（`kirimaspice --version`、またはプログラムが最初にログに出す行
`kirimaspice: info: kirimaspice v0.0.1 - SPICE circuit simulator`）、ビルドしたコミット、ネットリスト、
コマンドライン、OS、コンパイラと SuiteSparse の版です。

### ログの行はどこに出ますか？

標準エラーに、`kirimaspice: <レベル>: <文>` の形（`info`、`warning`、`error`）で出ます。結果は標準出力に
出るので、`> out.txt` で結果だけを残せます。`--log-level warning` にすると、警告とエラーだけを出します。
警告は読んでください。知らない `.OPTIONS` の名前などの間違いは警告だけを出し、その設定なしで実行を
続けます。

### AC 解析の結果はどこにありますか？

`<base>_ac.csv` を開いてください。`<base>` は、`-o` のパス（なければネットリストのパス）から
拡張子を除いたものです。`.TEMP` に複数の温度を指定したときや `.STEP PARAM` があるときは、
`out_ac_27C.csv` のように実行ごとのファイルができます。`.PRINT AC vdb(out) vp(out)` があると、その信号を
表にして表示もします。詳しくは[結果を保存する](USER_MANUAL.ja.md#結果を保存する)をご覧ください。

### DC スイープの結果が表示されないのはなぜですか？

`.PRINT DC` がなければ、プログラムはスイープの要約だけを表示します。`.PRINT DC v(out) i(V1)` を書くと
その信号の表を表示し、`--raw-out <ファイル>` を付けるとすべての値を raw ファイルに書きます。

## ネットリストと互換性

### ngspice 向けに書いたネットリストを読めますか？

SPICE のネットリストを読みます。SPICE の方言が違うところのうち、倍率、AC の入力、電源の電流の符号、
入れ子の `.DC` の順、`gnd` では [ngspice](GLOSSARY.ja.md#ngspice) に合わせています
（[NETLIST_CONVENTIONS](spec/NETLIST_CONVENTIONS.ja.md)）。どれも ngspice-47 を動かして確かめました。
`PULSE` の立ち上がり・立ち下がり時間を省くと `TSTEP` になります。明示的に 0 を指定すると、
kirimaspice では瞬時に切り替わり、ngspice-47 では `TSTEP` をかけて変化します（どちらも 2026-12-06 に確認）。
ほかに、`.control` 内の解析を実行する順、過渡解析の固定の時間刻み、読み込むデバイスのパラメーターにも違いがあります。
[ngspice からの移行](PORTING.ja.md)と [KNOWN_ISSUES](../KNOWN_ISSUES.ja.md) に並べてあります。

### HSPICE や Spectre 向けに書いたネットリストを読めますか？

未確認です。SPICE の方言が違うところでは、kirimaspice は ngspice に合わせています
（[NETLIST_CONVENTIONS](spec/NETLIST_CONVENTIONS.ja.md)）。互換性を確かめるのに商用シミュレータを使ったことは
なく、これからも使いません（[商用シミュレータについての答え](#商用シミュレータと比べていますか)を参照）。

### `1M` が 1 ミリオームになるのはなぜですか？

SPICE と同じく、`M` は大文字でも小文字でもミリで、メガは `MEG` です。同じように、`10MHz` は 10 mHz、
`1A` は `A` がアトなので 10⁻¹⁸ です（[倍率](GLOSSARY.ja.md#scale-factor)）。

### 電源の電流が負になるのはなぜですか？

SPICE と同じく、電圧源の電流は `+` 端子から電源の中を通る向きを正とします。そのため、電流を供給して
いる電源の電流は負になります（[枝電流](GLOSSARY.ja.md#branch-current)）。

### 電源装置の分が AC の結果に出ないのはなぜですか？

AC 解析の入力になるのは、`AC` を書いた電源だけです。回路を駆動する電源に `AC 1`（または `AC` だけ）を
書いてください。

### `Undefined BJT model`（または MOSFET、diode、JFET、MESFET）が出るのはなぜですか？

その名前の `.MODEL` がネットリストにありません。モデル名は大文字と小文字を区別せず、これらの素子の
`.MODEL` は素子の前にも後ろにも置けます。綴りと、モデルのあるファイルを `.INCLUDE` や `.LIB` で読んでいるかを確かめてください。
4 端子の MOSFET では、メッセージにはモデルの代わりにバルクのノードの名前が出ます
（[ユーザーマニュアル](USER_MANUAL.ja.md#困ったとき)）。

## 結果と精度

### 結果が正しいかは、どうすれば分かりますか？

解析解があればそれと、または版を記録した ngspice と比べてください。プロジェクトのテストの
[期待値](GLOSSARY.ja.md#expected-value)は、モデルの仕様、解析解、記録した参照の実行から決めていて、
実装から決めることはありません。[例題](../examples/README.ja.md)は解析解のあるネットリストで、CTest が
それぞれを確かめます。たとえば、1 kHz での RC 低域通過フィルタ（−16.072 dB、−80.96°）や、1 ms での
RC の充電（理想ステップの解析解 0.632121 V に対して 0.632105 V）です。

### どの積分法を使えばよいですか？

まず固定刻みの既定値 `trap`（台形則）で解き、スイッチング後に点が交互に振れるなら `tr_bdf2` や `gear` と比べます。
発振器では振幅と位相を別々に確認します。[波形別の選び方](TRANSIENT_ANALYSIS.ja.md#波形を見て積分法を選ぶ)も参照してください。

[RC の放電例](../examples/rc_discharge.sp)で `.OPTIONS METHOD=<名前>` だけを変えた結果です。
初期値 1 V、時定数 1 ms、固定刻み 10 µs で、1 ms の厳密値は $e^{-1}$ V です。

| `METHOD` | 方法 | 理論次数 | 1 ms の V(out) [V] | 絶対誤差 [V] |
| --- | --- | ---: | ---: | ---: |
| `euler` | BE | 1 | 0.36971121 | 1.83177e-3 |
| `trap` | TRAP | 2 | 0.36789468 | 1.52375e-5 |
| `gear` | BDF2 | 2 | 0.36791326 | 3.38212e-5 |
| `gear3` | BDF3 | 3 | 0.36790544 | 2.60034e-5 |
| `ndf2` | NDF2 | 2 | 0.36790015 | 2.07137e-5 |
| `tr_bdf2` | TR-BDF2 | 2 | 0.36789624 | 1.67985e-5 |

`ADAPTIVE_STEP=1` でも明示した積分法は開始処理後に使われます。可変刻みで `METHOD` を省略するか
`auto` にすると、`MAXORD` の範囲で BE、BDF2、BDF3 から自動選択します。

### `METHOD` を指定すると、すべての素子がその方法で計算されますか？

いいえ。`METHOD` はソルバーが使う積分法を選びます。各素子のどの項に適用するかはモデルの実装で決まります。
例えば `METHOD=gear3` では、開始処理後にレベル 1・3 MOSFET の重なり容量に BDF3 を使います。
一方、`TOX` を指定しても、これらのモデルに真性ゲート容量は加わりません。
積分法を替えても波形の差が小さいときは、まず[対象の容量や電荷がモデルに含まれるか](TRANSIENT_ANALYSIS.ja.md#デバイスモデルの制約)を確認してください。

### 時間刻みは可変ですか？

既定では可変ではありません。`tstep`（`tmax` が短ければ `tmax`）で刻み、電源の角にも刻みを合わせます
（[TRANSIENT_ANALYSIS](TRANSIENT_ANALYSIS.ja.md)）。`.OPTIONS ADAPTIVE_STEP=1` を指定すると、
[LTE](GLOSSARY.ja.md#lte) から刻みを選び、`tmax` まで伸ばします。刻みを伸ばすには、`tstep` より長い `tmax` を
与えてください。どちらを既定にするかは、ngspice-47 と比べてから決めます。

### 商用シミュレータと比べていますか？

いいえ。このプロジェクトは、HSPICE（Synopsys）や Spectre（Cadence）のような商用の SPICE シミュレータの
ライセンスを持っていません。kirimaspice をそれらで確かめたことはなく、このプロジェクトのために動かしたり
比べたりすることもしません。その出力、ログ、波形、診断のメッセージは、テストの期待値にも、実装の判断にも
使いません。結果を非公開にしておけば使ってよい、ということにはなりません。期待値は、モデルの仕様、解析解、
版を記録して動かしたオープンソースのシミュレータ（ngspice など）から決めます。

このようなツールに適用される条件の、公開されている例を 2 つ挙げます。どちらも 2026-11-14 に、ログインせずに
読みました。

- [Synopsys Cloud Service Agreement 2024](https://www.synopsys.com/cloud/service-agreement.html)：9.3.2 節、
  9.3.5 節、9.3.7 節は、製品のリバースエンジニアリングや、製品に含まれるアルゴリズムやアイデアを引き出すこと、
  製品やその出力を Synopsys と競合する製品の開発や改良に使うこと、製品のベンチマークやその結果の開示を
  禁じています。
- Cadence の [Design Materials & Cloud Platform のクリックスルーの条件](https://www5.cadence.com/rs/070-BII-206/images/SOFTWARE%20LICENSE%20AGREEMENT_FNL.pdf)
  （文書の中の日付は 2020-07-29）：使えるのは評価と実演だけで、設計ツールのベンチマークには使えず、暗号化
  された部分のリバースエンジニアリングは禁じられ、そこから得たベンチマークや競合の分析は Cadence の機密情報
  とされています。

公開されている契約の文面を読むことと、製品のライセンスを持つことは別です。これらの例は、このプロジェクトが
その契約を結んだことも、その契約がこのプロジェクトに適用されることも意味しません。HSPICE と Spectre そのものの
ライセンスの条件は、公開されているものを見つけられませんでした（未確認）。条件は製品、契約、法域によって違い、
普通の使い方がすべて禁じられていると言うつもりもありません。商用シミュレータを使わないのは、このプロジェクトの
運用の方針です。商用シミュレータとの互換性や結果の一致は未確認です。投稿の決まりは
[下の質問](#商用シミュレータの出力を-issue-に載せてよいですか)にあります。

### スキップされる比較のテストがあるのはなぜですか？

`BSIM4ComprehensiveTest.NgspiceComparison` は、ngspice が入っていなければスキップされます。
比較のテスト 20 件は、参照データがない場所を探していたため以前はスキップされていましたが、今は
実行されます。BSIM4 の温度のテストはリポジトリに入れた ngspice-45.2 の参照データに対して、
VDSAT 分岐のテストは ngspice-45.2 で確認した参照値に対して、BSIM4 のインバーターチェーンの過渡解析は
保存した ngspice-47 の波形に対して実行されます（[KNOWN_ISSUES](../KNOWN_ISSUES.ja.md#テスト)）。
`9cd3e40` では、通常の CI の各ジョブで 1,808 件のうち 1 件をスキップし、ngspice 42 を入れた
[Nightly](https://github.com/kurochan001/kirimaspice/actions/runs/50168108329) では全件に合格しました。

## プラットフォームと性能

### どのプラットフォームで動きますか？

コミット `60c52d5` では、macOS 27.2.1（arm64）で GCC 16.2.0 を使って、CI では Ubuntu 24.04（x86-64）で
GCC 13.3.0 と clang 18.1.3 を使って、ビルドとテストを行いました。Homebrew の clang 23.1.4 と Apple clang 21.0.0
は 2026-11-14 には同じテストの結果でしたが、このコミットでは未確認です（`CMAKE_CXX_COMPILER` にそれぞれを
指定してビルドし、CTest を実行すれば確かめられます）。Windows は試していません。

### 複数のスレッドを使いますか？

configure のときに OpenMP が見つかると、AC 解析は周波数の点を並列に解き、大きな系のベクトルの演算の一部も
並列に行います（コードで読んだことです）。Apple clang では OpenMP なしでビルドされます。速くなる割合は
測っていません。

### どのくらい速いですか？

一般的なベンチマークは行っていません。[KNOWN_ISSUES](../KNOWN_ISSUES.ja.md#解析) に、測った例が 1 つ
あります。200 段の RC ラダーの過渡解析で、kirimaspice は ngspice-47 より時間がかかります。再現のための
コマンドもそこにあります。

## 開発と貢献

### コードは AI が書いているのですか？

大部分は AI のツールが生成しています。仕様、期待値、公開する文面は人が決め、承認します。決まりは
[AI_POLICY](spec/AI_POLICY.ja.md) にあります。AI と作ったコミットには `Assisted-by` のトレーラーを
付けます。

### プルリクエストを送れますか？

まだ送れません。当面、受け付けるのは Issue と仕様の提案だけです（[CONTRIBUTING](../CONTRIBUTING.ja.md)）。

### 商用シミュレータの出力を Issue に載せてよいですか？

いいえ。Issue の本文、コメント、添付には載せないでください。出力、ログ、スクリーンショット、波形、診断の
メッセージのほか、匿名にした抜粋、要約、ほかの人が動かした結果も同じです。商用のツールと一緒に配られたものや、
秘密保持契約のもとにあるネットリスト、モデル、文書（ファウンドリのモデルのパラメーターなど）も同じです。報告の
ために商用シミュレータを動かしたり、ほかの貢献者に動かしてもらったりもしないでください。

期待する振る舞いは、モデルの仕様の節か解析解、自分で書いた最小のネットリスト、必要なら版を書いたオープン
ソースのシミュレータの結果を添えて、自分の言葉で書いてください。そのようなものが投稿されていたら、引用も要約も
利用もせず、投稿した人かメンテナーに削除を頼んでください。

4 つの [Issue のフォーム](../.github/ISSUE_TEMPLATE/)は、どれもこの決まりを表示し、投稿の前に確認を求めます。
空の Issue は作れないようにしてあります。ただし、これらの仕組みは内容を調べるものではなく、メンテナーが空の
Issue として作ったもの、API やコマンドラインで作ったもの、後からのコメントや添付には効きません
（[GitHub のテンプレートの設定](https://docs.github.com/en/communities/using-templates-to-encourage-useful-issues-and-pull-requests/configuring-issue-templates-for-your-repository)を参照）。

### どうすれば手伝えますか？

できるだけ小さくしたネットリスト、コマンド、何を期待したかとその理由（モデルの仕様、解析解、版を
書いたオープンソースのシミュレータの結果）、何が得られたかを付けて、バグを報告してください。テストの
期待値の誤りの報告や、`docs/spec/` の文書への提案も歓迎します。規格書、論文、マニュアルの文章や、
ファウンドリのモデルのパラメーターのような機密の情報は貼らないでください。

### 脆弱性はどう報告すればよいですか？

[SECURITY](../SECURITY.ja.md) にあるとおり、GitHub の private vulnerability reporting で非公開で
報告してください。

### kirimaspice と kirimasim の関係は？

[kirimasim](https://github.com/kurochan001/kirimasim) は姉妹プロジェクトの SystemVerilog シミュレータです。
VPI ブリッジを介して kirimaspice の固定ステップ過渡解析を駆動し、結果を読み戻せます。
kirimasim では両側の信号を一つの FST に記録できます。[デジタル・アナログ混在シミュレーションの例と検証結果](MIXED_SIGNAL.ja.md)

### ライセンスは？

Apache License 2.0 with LLVM Exceptions です。BSIM4 のモデルのコードに基づくファイルは ECL-2.0 にも従い、
システムから動的にリンクする KLU と BTF は LGPL-2.1-or-later です（[README](../README.ja.md#ライセンス)、
[THIRD_PARTY_NOTICES](../THIRD_PARTY_NOTICES.ja.md)）。
