# Verilog-A モデルを OSDI で使うための開発計画

[English](verilog-a-osdi-plan.md) · [プロジェクト](../../README.ja.md) · [文書の案内](../README.ja.md)

**開発計画 · 2026-12-30 · macOS arm64 で M0～M7、Linux x86-64 で単体・結合試験と実モデルを検証**　日英で異なる場合は英語版を優先します。
任意のモジュールを有効にすると、外部でコンパイルしたモデルで動作点解析、直流掃引、AC 解析、過渡解析、ノイズ解析ができます。
[既存の開発計画](status-plan.ja.md)とは別に進捗を管理します。

最初の試験では、[分圧回路](../../examples/test_simple_divider.sp)の抵抗を一つだけ Verilog-A で書いた抵抗に替え、
同じ 1.65 V が得られることを確かめました。モデルは OpenVAF などで事前にコンパイルします。
kirimaspice は OSDI（Open Source Device Interface）を通じてその共有ライブラリを実行時に読み込みます。
新しいモデルを試すたびに kirimaspice をビルドし直す必要はありません。

## 1. どこで分けるか

`modules/osdi/` に専用の CMake ターゲット `kirimaspice_osdi` を置きます。
本体の `OsdiDevice` がこのモジュールを呼びます。依存は一方向です。
コンパイラの自作、Verilog-AMS の言語処理、デジタルとの時刻同期の変更は対象外です。

```mermaid
flowchart TD
    VA["Verilog-A ソース"] --> CC["外部コンパイラ"]
    CC --> LIB["対象環境用の .osdi"]
    subgraph CORE["切り出せる範囲　modules/osdi"]
        LOAD["版の検査・モデル登録"] --> EVAL["素子ごとの評価"]
    end
    LIB --> LOAD
    subgraph HOST["kirimaspice 本体"]
        NET["ネットリストと回路"] --> DEV["OsdiDevice"]
        DEV --> MNA["行列と右辺の組み立て"]
        BUILT["組み込み素子"] --> MNA
        MNA --> SOLVE["Newton 反復・KLU"]
        SOLVE --> STEP["刻みの受理・棄却"]
        STEP --> DEV
    end
    DEV -->|"端子電圧・時刻・試行状態"| EVAL
    EVAL -->|"電流・電荷・偏微分・状態フラグ"| DEV
```

図の矢印はデータの流れです。評価結果を返すときも、モジュールは本体の型を使いません。

| 置き場所（案） | 責務 | 単独で確かめること |
| --- | --- | --- |
| `modules/osdi/` 内の `include/` と `src/` | ライブラリの寿命、版ごとの ABI、記述子、パラメーター、モデルとインスタンス、評価と診断 | 回路を解かずに端子、単位、電流、電荷、偏微分を確認する |
| `modules/osdi/tests/` | 独自に書いた最小モデル、異常系、外部から公開ヘッダーだけを使う小さなプログラム | 本体のソースや KLU がない環境でビルドし、テストする |
| 本体の `src/parser/`、`src/circuit/`、`src/devices/osdi_device.cpp` | モデルの選択、節点の割り当て、[Device](../../include/kirimaspice/devices/device.hpp) への接続、スタンプ、履歴 | 組み込み素子との混在、サブ回路、温度変更、解析のやり直しを試す |
| 本体の `src/solvers/` と `tests/` | 積分係数、収束判定、誤差推定、ステップの採否、セッションの巻き戻し | 解析解、組み込み素子、版を記録した ngspice と照合する |

モジュールの公開 API では、モデルとインスタンスのハンドル、端子やパラメーターの情報、
素子内の番号で表した配列、評価条件、診断情報を受け渡します。
生の OSDI 構造体と共有ライブラリの関数ポインターは内部に隠します。
本体のヘッダー、`CircuitGraph`、`MNASystem`、KLU、ロガーには依存させません。
モデルやインスタンスがある間はライブラリを保持し、試行状態や評価用の領域をセッション間で共有しません。
並列評価の安全性を確認できるまでは、同じライブラリの評価を直列で実行します。

## 2. 着手順と完了条件

**M0 の検証**　2026-12-30、macOS arm64 の Release ビルド。`modules/osdi/` だけを別の場所へコピーし、
Apple Clang 21 で単独ビルドと試験を実施しました。GCC 16 での単独試験も合格しました。
本体を含む別々のビルドで、既定の無効時は GCC 16 で 2,557 件、有効時は Apple Clang 21 で 2,558 件が合格しました。

```sh
cmake -S modules/osdi -B build/osdi -DCMAKE_BUILD_TYPE=Release
cmake --build build/osdi
ctest --test-dir build/osdi --output-on-failure
```

**M1 と M2 の検証（macOS arm64）**　2026-12-30 に
[OpenVAF-Reloaded v24.0.3mob の配布物](https://github.com/OpenVAF/OpenVAF-Reloaded/releases/tag/v24.0.3mob)で
[自作の 3 モデル](../../modules/osdi/tests/devices.va)をコンパイルしました。
実行ファイルの版表示は `unknown` です。出力は OSDI 0.5、記述子 3 件、間隔 400 バイトでした。
[Catalog](../../modules/osdi/include/kirimaspice/osdi/catalog.hpp) がモデル名、端子、パラメーターを読みます。
0.3 専用の関数が調べるのはスカラーの値と表の有無だけです。ネットリストからはどちらも開けません。

[Instance](../../modules/osdi/include/kirimaspice/osdi/instance.hpp) は指定した電位で
内部状態のない電気素子を評価します。モデルとインスタンスの領域は素子ごとに分け、
モデル呼び出しは直列化します。単独 Release ビルド（Apple Clang 21 と GCC 16）で
3 件の試験と以下の手動[数式照合](../../modules/osdi/tests/equations.cpp)が
[指定した誤差の範囲内](../spec/OSDI.ja.md)で合格しました。抵抗 1 kΩ と 500 Ω × 3、
容量 2.2 nF、飽和電流 250 fA のダイオードを使い、温度は 250、300、373.15 K です。
−1.5 V から 0.7 V までの 7 点で、電流、電荷、両者の微分を確認しました。

次のコマンドは信頼できるコンパイラー、入力、出力先でのみ実行してください。
ファイルを開くとネイティブコードが実行され得ます。CTest に外部コンパイラーは不要です。

```sh
openvaf-r -o build/osdi/devices.osdi modules/osdi/tests/devices.va
build/osdi/tests/test_osdi_equations "$PWD/build/osdi/devices.osdi"
```

**制限**　状態変数、電流未知数、
組み込みの制限関数には未対応です。macOS でホストと試験用ライブラリの両方に
AddressSanitizer を適用すると、ライブラリの入れ替え時に大域変数の重複が報告されました。
ホストだけに適用した場合と、両方に適用して各試験中にライブラリを開いたままにした場合は合格しました。
Apple Clang 21.0.0 では別の小さな読み込みプログラムでも、長さが異なる配列のアドレスを
次のライブラリが再利用したときに範囲外アクセスの報告がありました。
Homebrew Clang 23.1.4 では両方に `-fsanitize=address,undefined` を指定し、単独試験 3 件が 10 回連続で合格しました。

<a id="run"></a>

### M3　分圧回路の実行

実験用モジュールを有効にして別の場所で[ビルド](../../README.ja.md)します。
[仕様](../spec/OSDI.ja.md)に沿って、上記のソースを実行環境と同じ環境でコンパイルします。
ネイティブコードを実行するため、**`--osdi` には信頼できるファイルの絶対パスだけを指定してください。**
C++ では `NetlistParser::open_trusted_osdi` を使います。既定のビルドではこのオプションを拒否します。
ネットリストからはライブラリを開くこともコンパイルすることもできません。

```sh
cmake -S . -B build/external -DKIRIMASPICE_WITH_OSDI=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build/external --target kirimaspice
openvaf-r -o build/external/devices.osdi modules/osdi/tests/devices.va
build/external/kirimaspice --osdi "$PWD/build/external/devices.osdi" examples/osdi_divider.sp

openvaf-r -o build/external/internal.osdi modules/osdi/tests/internal.va
python3 -B tests/scripts/test_cli_osdi.py --binary build/external/kirimaspice \
    --library build/external/devices.osdi --series build/external/internal.osdi
```

[実行例](../../examples/osdi_divider.sp)では `N1 high out k_resistor r=500 scale=2` と書きます。
端子の後にモジュール名を置き、500 Ω × 2 で 1 kΩ とします。組み込みの 1 kΩ の抵抗と
組み合わせ、macOS arm64 で `out` が 1.65 V、V1 の電流が −1.65 mA になりました。
[試験](../../tests/scripts/test_cli_osdi.py)では下側も外部抵抗にした回路、サブ回路、
内部節点の縮約の有無、両 raw 形式を確認しました。ダイオードの直流掃引は
26.85 ℃ と 100 ℃ でそれぞれ −0.2 V から 0.6 V の全 9 点で収束しました。
制限中の反復は収束とせず、致命的エラーで解析を中断しました。停止と終了は収束後に処理しました。

最初の対象は `.OP` と独立電源 1 つの `.DC` です。ライブラリは 1 つ、全端子を接続し、
パラメーターは有限の実数スカラーで指定します。未対応の解析や `.CONTROL` は拒否します。
他の対応解析は M4～M7 に記載しています。

### M4　小信号利得の確認

同じライブラリ指定で `.AC` を使います。[RC 回路](../../examples/rc_lowpass_ac.sp)なら、
受動素子 2 つを `N1 in out k_resistor r=1k` と `N2 out 0 k_capacitor c=1u` に置き換えます。
上記の試験では、遮断周波数の 0.5 倍から 1.5 倍までの 101 点を掃引しました。
159.154943 Hz で −3.010300 dB、−45° です。各周波数の計算では動作点の微分値を読み取り専用で共有します。

0.55 V の電源から 1 kΩ を介してダイオードに電圧を与えると、1 Hz の利得は
0.2455072173 でした。直流の中心差分との差は 1e-8 以内です。電圧の差を 20 µV で割るため、
試験では `.options reltol=1e-9 vntol=1e-12 abstol=1e-15` としています。
既定の収束条件での利得の差は約 0.0014 でした。

### M5　容量の充放電

[rc_step.sp](../../examples/rc_step.sp) の `C1 out 0 1u` を
`N1 out 0 k_capacitor c=1u` に置き換え、同じ `--osdi` を指定します。
固定刻みの例は `.options method=trap adaptive_step=0` です。
動作点から開始します。UIC、モデル固有の状態変数領域、モデルによる刻み幅の制限は未対応です。
端子電荷を積分に使い、ニュートン反復ごとにその微分値を使って電流を線形化します。

上記の試験では、後退オイラー、台形則、BDF2、BDF3、NDF2、TR-BDF2 の順に、
容量の向きを入れ替えて組み込み容量と比較しました。固定刻みを 10 µs から 5 µs にすると、
全方式で指数関数解との最大誤差が減りました。組み込み容量との最大電圧差は
固定刻みで 4.14e-14 V 以内（NDF2、4.745 ms）、折れ線入力の可変刻みで
1.22e-13 V 以内（後退オイラー、3.210 ms）でした。後者の棄却回数は両モデルとも
順に 8、9、10、9、10、10 回で、許容誤差を超えた点はありません。
[別の試験](../../tests/unit/test_device_state_restore.cpp)では電荷が電圧の 3 次式で表されるモデルで
途中段階の棄却と再試行を確認します。

### M6　過渡解析セッションの巻き戻し

固定刻みの [C++ セッション](../MIXED_SIGNAL.ja.md)では、信頼できるライブラリを
パーサーで開いてからネットリストを読み込み、その結果を `TransientSession` に渡します。
復元点には端子電荷と積分履歴、試行前に保存した状態、時刻、制限の有無を含めます。
C インターフェースにはライブラリを指定する機能がありません。

[セッション試験](../../tests/unit/test_transient_session.cpp)では、初期電圧がゼロでなく、
固定刻みの格子から外れる折れ点がある回路で、各方式 390 点を連続実行と比較しました。
6 方式とも再実行の時刻、全節点電圧、全枝電流はビット単位で一致しました。
別の試験では 1 nF と 2 nF のセッションを交互に進め、それぞれ異なる時点へ戻して
デジタル出力のしきい値通過時刻と遅延を検査しました。対象は M5 の電荷モデルです。
モデル固有の状態変数領域は引き続き未対応です。

### M7　コンパクトモデルの比較

カリフォルニア大学バークレー校が開発した [BSIM-CMG](https://www.bsim.berkeley.edu/models/bsimcmg/)
の 112.1.0（2026-04-28）を使用しました。利用前に配布物の `LICENSE.txt`（ECL-2.0）と
`NOTICE.txt` を確認してください。モデルとマニュアルは別途入手します。
検証した配布ファイルの SHA-256 は
`9c70a7c9fcfafe66fb1582655bbfd36714b90ecba137a9dd83c76b3a0bd9e50a` です。

展開先を `CMG_DIR` とし、上記と同じコンパイラーで `code/bsimcmg.va` を改変せずに
コンパイルします。プロジェクトのルートで[比較試験](../../tests/scripts/compare_osdi_cmg.py)
を実行します。両シミュレーターがライブラリを実行するため、信頼できる環境で作った
ライブラリと実行ファイルを使ってください。

```sh
openvaf-r -o build/external/cmg.osdi "$CMG_DIR/code/bsimcmg.va"
python3 -B tests/scripts/compare_osdi_cmg.py --binary build/external/kirimaspice \
    --library build/external/cmg.osdi --ngspice "$(command -v ngspice)"
```

macOS arm64 の OpenVAF-Reloaded が出力したモジュールは `bsimcmg_va`、端子は
`d g s e t` です。[比較条件](../spec/OSDI.ja.md)はゲート長 30 nm、フィン 2 本とし、
ソース・基板・熱端子を接地しました。モデル設定は既定値です。両者の収束条件は
`reltol=1e-8 vntol=1e-11 abstol=1e-14` です。ngspice 47 との比較で
許容誤差を超えた点はありませんでした。

| 解析 | 点数 | 最大差 |
| --- | ---: | --- |
| DC、温度 2 条件 × ドレイン電圧 2 条件 | 68 | ゲート電圧 0.6 V で 4.58e-20 A 以内（26.85 °C、ドレイン 0.5 V）。ゲート電流は両者ともゼロ |
| AC、1 kHz～1 GHz | 25 | 17.783 MHz で複素利得の差は 1.12e-16 以内 |
| 過渡、台形則、5 ps 刻み | 2,001 | 5 ps で 7.66e-8 V、7.66e-11 A 以内。参照側の最大刻みは 5 ps で、2,008 点を線形補間 |

一つの設定でホスト間の差を検証した結果です。実測への適合性やファウンドリのパラメーター、
別のモデル設定での精度は未検証です。

### M7　雑音スペクトルの確認

独自の[雑音モデル](../../modules/osdi/tests/noise.va)をコンパイルし、
先ほどのライブラリと合わせて回路試験を実行します。

```sh
openvaf-r -o build/external/noise.osdi modules/osdi/tests/noise.va
python3 -B tests/scripts/test_cli_osdi.py --binary build/external/kirimaspice \
    --library build/external/devices.osdi --series build/external/internal.osdi \
    --noise build/external/noise.osdi
```

[試験](../spec/OSDI.ja.md)では独立な電流源を使います。白色雑音と 1/f 雑音を
1 Hz～1 MHz の 25 点、温度 2 条件、両端子の向きを入れ替えて検証しました。
接地基準の 1 端子モデルも含めて全点が理論式との許容誤差内でした。
雑音源別の値を出すには掃引指定の末尾に `1` を付けます。N1 の第 1 雑音源は
`onoise_n1_osdi0`、第 2 雑音源は `onoise_n1_osdi1`、合成した密度は
`onoise_n1` です。同名や無名の雑音源も番号で区別します。
帯域全体の値は[雑音源ごとに電力を積分](../spec/NOISE.ja.md)して求めます。

上記の BSIM-CMG 比較では同じ周波数帯でソース接地回路の雑音スペクトルも
ngspice 47 と比較します。最大差は 1 MHz で出力が 6.76e-16 V/√Hz 以内、
入力換算が 9.32e-15 V/√Hz 以内で、全 25 点が合格しました。入力換算の積分値は
64.76036 µV と 64.76053 µV で約 0.00025% の差があります。利得が周波数で
変化する場合の[既知の差](../../KNOWN_ISSUES.ja.md)も参照してください。
表で指定する雑音、雑音源間の明示的な相関、試験範囲外のモデル設定は未検証です。

| 段階 | 作業 | 完了を示すテスト |
| --- | --- | --- |
| M0　単独ビルド | モジュールだけのビルドと本体からの組み込みを用意する。`KIRIMASPICE_WITH_OSDI` は既定で `OFF` とする | モジュール単体、無効の本体、有効の本体を別々にビルドする。無効時は外部コンパイラやモデルを要求せず、既存の回帰テストが通る |
| M1　読み込み | 対象 ABI を一つ選び、ライブラリを開いてモデルと端子、パラメーターを列挙する | 正常な複数モデルを識別する。未対応の版、必須シンボルの欠落、名前の衝突を区別し、失敗後に登録を残さない |
| M2　単体評価 | 抵抗、容量、ダイオードを独自に記述する。温度とモデル別・素子別の値を設定する | 抵抗の電流と傾き、容量の電荷と傾き、ダイオードの I–V 特性を式と比較する。二つのインスタンスを交互に評価しても干渉しない |
| M3　動作点と DC | ネットリストからモデルを選択し、内部節点、接地、節点の縮約を本体に対応付ける | 3.3 V を 1 kΩ ずつで分圧して 1.65 V、枝電流の大きさ 1.65 mA を得る。ダイオードの DC 掃引で電流の向きと収束を確認する |
| M4　AC | 動作点で電流と電荷の偏微分を取り、小信号行列を組み立てる | DC 曲線の傾きと低周波利得を比べる。[RC ローパス](../../examples/rc_lowpass_ac.sp)に遮断周波数（約 159.155 Hz）の測定点を加え、利得が約 −3.01 dB、位相が −45° になることを確かめる |
| M5　過渡解析 | まず固定刻みの後退オイラーで [RC 充電](../../examples/rc_step.sp)を解く。次に台形則、BDF2、BDF3、NDF2、TR-BDF2 と可変刻みに広げる | 各方式で組み込み容量と比較する。刻みを半分にしたときの誤差、折れ点、棄却後の再試行、2 段法の中間点を検査する |
| M6　混在解析と再現性 | [過渡解析セッション](../MIXED_SIGNAL.ja.md)の復元点にモデルの状態を含める | 同じ入力と刻みで、連続実行と、複数の受理点を越えて巻き戻した後の再実行の時刻・電圧・電流が一致する。二つのセッションも独立に動く |
| M7　実用モデルとノイズ | 利用条件とパラメーターを確認した BSIM-CMG などを一つ選び、対応する解析を一つずつ評価する。ノイズは別に判定する | 同じモデルと条件で ngspice と比較する。ノイズはまず抵抗の熱雑音密度を式と照合し、対応した雑音源、周波数範囲、未対応項目を明記する |

M3 までを最初の実用例とします。M4 と M5 は M3 の後に並行して進められます。
M6 は M5 の状態復元が前提です。M7 の DC 比較は M3 から始め、AC、過渡、ノイズの合否は個別に記録します。

### Linux x86-64 での検証

2026-12-30 に Ubuntu 24.04.5 LTS x86-64 と GCC 13.3.0 で次の 2 構成を確認しました。
再実行するには GitHub Actions の [OSDI on Linux](../../.github/workflows/osdi.yml) で試験を選びます。
プッシュ時と Nightly は OSDI を無効にしています。手動実行では選んだジョブだけが動きます。
次のコマンドはそれぞれ別の試験を開始します。2 行目ではコンパイラ、モデル、比較用の実行ファイルを取得します。

```sh
gh workflow run osdi.yml --ref main -f test=suite
gh workflow run osdi.yml --ref main -f test=bsim-cmg
```

- [`suite`](https://github.com/kurochan001/kirimaspice/actions/runs/52747575872)（`bce8df6c`、CMake 3.31.6、ngspice 42）
  では単独ビルドの 3 件が合格しました。本体を `KIRIMASPICE_WITH_OSDI=ON` でビルドすると、
  この 3 件と CLI、小信号、電荷の巻き戻し、セッションを含む全 2,583 件が合格しました。
  スキップ、無効はともに 0 件です。
  出力先の検査を変更したあとの [`94d725ff`](https://github.com/kurochan001/kirimaspice/actions/runs/52749882765) でも同じ試験に合格しました。
- [`bsim-cmg`](https://github.com/kurochan001/kirimaspice/actions/runs/52748288577)（`2b47b5b6`）
  では OpenVAF-Reloaded 配布版 v24.0.3mob、BSIM-CMG 112.1.0、ngspice 47 の SHA-256 を照合してから
  ランナー上で展開しました。コンパイラの版表示は `unknown` です。その場でコンパイルした同じ OSDI 0.5
  ライブラリを両シミュレーターで読み込み、すべての比較点が M7 の許容範囲に収まりました。
- [`9743a7fc` の `bsim-cmg`](https://github.com/kurochan001/kirimaspice/actions/runs/52753734383) では[プロジェクトの試験用モデル](../../modules/osdi/tests)
  `devices.va`、`internal.va`、`noise.va` もコンパイルしました。ライブラリの選択、接続の確認、26.85 ℃ と 100 ℃ でのダイオードの掃引、
  内部節点、AC・過渡・雑音解析を含む [CLI 試験](../../tests/scripts/test_cli_osdi.py)全 9 件に合格し、BSIM-CMG の照合にも再度合格しました。

| 比較量 | 点数 | 最大絶対誤差 |
| --- | ---: | ---: |
| DC ドレイン電源電流 | 68 | 4.40457e-20 A |
| AC 複素利得（CSV と raw） | 25 | 1.53638e-16 |
| 過渡ドレイン電圧 | 2,001 | 7.65288e-8 V |
| 出力雑音密度 | 25 | 6.75092e-16 V/√Hz |
| 入力換算雑音密度 | 25 | 9.31559e-15 V/√Hz |

## 3. 実装時に守る境界

- **読み込み**　`.osdi` はネイティブコードです。利用者が信頼して明示的に指定したファイルだけを開きます。
  無効なビルドで OSDI を要求した場合や指定モデルが見つからない場合は、原因を示して停止します。
  ネットリストを読んだだけで探索、ダウンロード、コンパイル、ロードを行わない設計にします。
  ファイルを開く時点でコードが動き得ます。ABI 検査の目的は互換性の確認です。
- **版と設定**　[OSDI 0.3 公開草案](https://openvaf.github.io/osdi/osdi_v0p3.pdf)の 2〜4 節を出発点にします。
  [OpenVAF-Reloaded](https://github.com/OpenVAF/OpenVAF-Reloaded) が説明する 0.5 では記述子のサイズの扱いが変わります。
  M1 で実際の出力の版と必須シンボルを検査し、対応する形式を確認してから記述子を読みます。
  版をまたぐ互換性は未確認です。版ごとに複数の記述子を含むライブラリで検証します。
- **回路との接続**　温度とパラメーターを設定した後で、素子内の番号と本体の行列の行・列を結びます。
  掃引で縮約が変われば対応を作り直し、未対応なら理由を示して止めます。行列の再確保後に古い書き込み先を使いません。
- **評価と収束**　各解析は同じモデル評価を使います。0.3 草案 6.6 節の `LIM` が立った反復では収束させず、
  `FATAL` で解析を止めます。`FINISH` と `STOP` は収束時にだけ本体で扱います。未対応の解析をゼロ値で代用しません。
- **電荷と履歴**　0.3 草案 3.11、3.14 節の方式では、電荷の時間微分を本体の[積分法](../TRANSIENT_ANALYSIS.ja.md)で計算し、
  右辺に一度だけ反映します。ヤコビ行列にも同じ段の係数を使います。前の Newton 反復解、モデルの内部状態、
  受理済みの電荷履歴を分け、TR-BDF2 の中間点を終点の履歴に入れません。棄却時は試行分だけを破棄します。

## 4. 検証の記録と切り出しの判断

[開発手順](../DEVELOPMENT.ja.md)と [AI ポリシー](../spec/AI_POLICY.ja.md)に従います。
最初に決めるのは、コンパイラと対象 ABI、ライブラリを許可する方法、ネットリストの書式、試験ごとの許容誤差です。
実装は公開仕様と実行結果に基づき、外部コンパイラのソースや他のプロジェクトのテストは取り込みません。
この計画だけでは依存関係、既存の期待値、CI 設定を変更しません。

- Linux x86-64 と macOS arm64 で、コンパイラ、ABI、モデル、パラメーター、解析条件、比較先の版を記録します。
  コンパイルと読み込みは別に確認し、未実行、未対応、失敗を区別します。
- 電圧、電流、電荷の絶対・相対許容誤差を単位ごとに先に定めます。過渡波形は同じ観測時刻で比較し、
  最大誤差と時刻、最初に許容範囲を外れた点、棄却回数を残します。外部モデルとパラメーターは配布条件を確認します。
- [小信号の整合性](../../tests/unit/test_small_signal_consistency.cpp)、[状態復元](../../tests/unit/test_device_state_restore.cpp)、
  [セッション](../../tests/unit/test_transient_session.cpp)の既存テストに対応するケースを加えます。
  モジュールだけの試験には本体のテスト環境を持ち込みません。

**切り出しの条件**　M0 から、`modules/osdi/` だけを空の作業場所にコピーしてビルドと単体試験を行います。
M6 後に、独立したモデル検査ツールなど二つ目の利用先が必要になった時点で、外部パッケージとしても本体にリンクします。
公開 API の版と互換性の方針を定め、同梱版と外部版で同じ結合テストが通れば、別リポジトリへの移行を判断できます。
移すのはモジュール、単体試験、API 文書です。`OsdiDevice`、積分法、回路の比較テストは本体に残します。
