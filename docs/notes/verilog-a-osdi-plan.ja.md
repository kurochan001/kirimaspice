# Verilog-A モデルを OSDI で使うための開発計画

[English](verilog-a-osdi-plan.md) · [プロジェクト](../../README.ja.md) · [文書の案内](../README.ja.md)

**開発計画 · 2026-12-30 · macOS arm64 で M0～M3 を検証**　日英で異なる場合は英語版を優先します。
任意のモジュールを有効にすると、外部でコンパイルしたモデルで動作点解析と直流掃引ができます。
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

**制限**　Linux での動作は未確認です。状態変数、電流未知数、
組み込みの制限関数には未対応です。macOS でホストと試験用ライブラリの両方に
AddressSanitizer を適用すると、ライブラリの入れ替え時に大域変数の重複が報告されました。
ホストだけに適用した場合と、両方に適用して各試験中にライブラリを開いたままにした場合は合格しました。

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
AC、過渡、ノイズは別の段階で扱います。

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
  コンパイルと読み込みは別に確認し、未実行、未対応、失敗を区別します。両環境での動作は未確認です。
- 電圧、電流、電荷の絶対・相対許容誤差を単位ごとに先に定めます。過渡波形は同じ観測時刻で比較し、
  最大誤差と時刻、最初に許容範囲を外れた点、棄却回数を残します。外部モデルとパラメーターは配布条件を確認します。
- [小信号の整合性](../../tests/unit/test_small_signal_consistency.cpp)、[状態復元](../../tests/unit/test_device_state_restore.cpp)、
  [セッション](../../tests/unit/test_transient_session.cpp)の既存テストに対応するケースを加えます。
  モジュールだけの試験には本体のテスト環境を持ち込みません。

**切り出しの条件**　M0 から、`modules/osdi/` だけを空の作業場所にコピーしてビルドと単体試験を行います。
M6 後に、独立したモデル検査ツールなど二つ目の利用先が必要になった時点で、外部パッケージとしても本体にリンクします。
公開 API の版と互換性の方針を定め、同梱版と外部版で同じ結合テストが通れば、別リポジトリへの移行を判断できます。
移すのはモジュール、単体試験、API 文書です。`OsdiDevice`、積分法、回路の比較テストは本体に残します。
