# ほかのプログラムから実行を追い、制御する

[English](RUN_CONTROL.md) · 英語版が主で、日本語版はそれに合わせています。食い違うところは英語版に従います。

```sh
kirimaspice --control=stdio --raw-binary-out=out.raw deck.cir
```

`--control=stdio` を付けると、ほかのプログラムが、過渡解析の進み具合を見る、伸びていく波形を読む、一時停止して続ける、
途中で設定を変える、計算した点を残したまま途中で終える、といったことをできます。要求を標準入力に送り、応答とイベントを標準出力から読みます。
このページは、プロトコル `kirimaspice.control/1` を説明します。v0.0.5 から使えます。回路をほかのプログラムのシミュレーションに
組み込むときは、[C のインターフェース](REFERENCE_MANUAL.ja.md#c-のインターフェース)を使ってください。

**一時停止しても結果は変わりません。** ソルバーは、ステップとステップの間で、状態を保ったまま待ちます。値は、
`--control` なしの実行と 1 ビットも違いません。

以下は v0.0.6 で開始時の一時停止を待ってから `hello` を送った例です。`progress` イベントと `settings` の詳細は省略しました。
[`retryStep/1`](#収束しなかった過渡ステップを試し直す) への対応は、開発版を含め `result.extensions` で判定してください。

## 例

RC 回路 `deck.cir`：

```spice
rc
V1 in 0 PULSE(0 1 0 1n 1n 5u 10u)
R1 in out 1k
C1 out 0 1n
.tran 10n 20u
.measure tran top max v(out)
.end
```

両方向の行です。`>` は相手のプログラムが送る行、`<` は kirimaspice が書く行です。

```text
< {"event":"started","analysis":"tran","plot":0,"start":0.0,"stop":2e-05}
< {"event":"paused","reason":"start","time":0.0,"points":1}
> {"id":1,"method":"hello"}
< {"id":1,"result":{"schema":"kirimaspice.control/1","tool":{"name":"kirimaspice","version":"0.0.6"},"methods":["hello","status","run","step","pause","pace","get","set","finish"],"extensions":{"retryStep/1":{"enabled":false,"settings":["ITL4","RELTOL","ABSTOL","VNTOL"]}},"settings":{…}}}
> {"id":2,"method":"run","params":{"until":3e-6}}
< {"id":2,"result":{"state":"running"}}
< {"event":"paused","reason":"until","time":2.9999999999999814e-06,"points":302}
> {"id":3,"method":"step","params":{"count":2}}
< {"id":3,"result":{"state":"running"}}
< {"event":"paused","reason":"step","time":3.0199999999999812e-06,"points":304}
> {"id":4,"method":"run"}
< {"id":4,"result":{"state":"running"}}
< {"event":"output","text":"\n=== Measurements for Transient Analysis ===\ntop = 0.993314 at= 1.5001e-05\n"}
< {"event":"completed","analysis":"tran","plot":0,"time":2e-05,"points":2007}
< {"event":"finished","reason":"end","exit":0}
```

`hello` の `settings` は[後で](#実行中の設定)説明します。`paused` のたびに、`out.raw` は、その点数の入った正しい raw ファイルになっています。

## 状態

以下は既定の動作です。ステップの再試行は、ホストが明示的に有効にした場合だけ使えます。

```mermaid
stateDiagram-v2
  [*] --> pausing: プログラムの開始
  pausing --> paused: 過渡解析の次の点
  paused --> running: run、step
  running --> pausing: pause
  running --> paused: until か count に達した
  paused --> [*]: finish
  running --> [*]: finish、または実行の終わり
```

- **最初の過渡解析は、時刻 0 の最初の点で一時停止します。** その前に `run` か `step` を受け取っていれば、停止しません。
  停止が要らないプログラムは、はじめに `run` を送ってください。
- 一時停止するのは過渡解析だけです。ほかの解析は最後まで進み、`pause` は次の過渡解析まで待ちます。
- kirimaspice は、約 1 ミリ秒ごとに要求が来ているかを見ます。ただし、見るのはステップの間と、各解析の前だけです。答えが返るまでに、
  計算中のステップか解析の時間がかかります。

## メッセージ

メッセージは、1 行に 1 つの JSON オブジェクトで、UTF-8 です。kirimaspice が書く行には、`event` か、答える要求の `id` が
あります。読む側は、知らない項目があっても受け入れてください。人に向けたメッセージは、ふつうの実行と同じように
標準エラーに出ます（[`--log-level`](REFERENCE_MANUAL.ja.md#コマンドライン)）。

### 要求

要求には、整数か文字列の `id` と、`method`、必要ならその `params` を書きます。処理した要求には、来た順に、同じ `id` の答えを
1 つずつ返します。答えは `result` か [`error`](#エラー) です。

| メソッド | `params` | はたらき |
| --- | --- | --- |
| `hello` | 任意の `enable`（v0.0.6 以降） | `schema`、`tool`、`methods`、[`settings`](#実行中の設定) と、対応する場合は [`extensions`](#利用を申し込む) を返す |
| `status` | | 実行中の `analysis` とその `plot`、過渡解析の `time` と `points`、`pace` を返す。このとき raw ファイルには、その点数が入っている |
| `run` | `until`：時刻（秒） | `until` 以後の最初の点まで続ける。省くと最後まで |
| `step` | `count`：省くと 1 | この数だけステップを進める |
| `pause` | | 次の点で一時停止する |
| `pace` | `rate`：1 秒の間に進める回路の時間（秒）、または `null` | 目で追えるように、これより速く計算しない。`null` は、はじめと同じで、できるだけ速く |
| `get` | `elements`：名前の並び | 過渡解析の今の `settings` と、名前を挙げた素子の今の値 `elements` を返す |
| `set` | `settings`：名前と値のオブジェクト、`elements`：同じ | 過渡解析の残りの設定を変える（[実行中の設定](#実行中の設定)） |
| `retry` | `failureId` | `retryStep/1` を有効にし、収束失敗時の一時停止中に設定を変えた場合に、同じステップを試し直す |
| `finish` | | 実行をここで終える（[終わり方](#終わり方)） |

- `hello` と `finish` のほかの結果には、要求の後の `state`（`running`、`pausing`、`paused`）が入ります。
- 新しい `run` や `step` は、前のものに置き換わります。`until` と `count` は、その過渡解析の間だけ有効です。ネットリストの次の
  過渡解析（`.STEP`、2 つ目の `.tran`）は、停止せずに進みます。
- **`step` が数えるのはソルバーのステップです。** 幅はソルバーが決め、波形の変わり目では短く、変化の少ないところでは長くなります。
  `.tran 10n 20u 7u` では、7 µs より前のステップも数えます。
- `until` は、ソルバーが計算した点で止まります。点を加えることはありません。加えると結果が変わるからです。
- ソルバーが `pace` に間に合わなくても、後で取り戻そうとはしません。

### 実行中の設定

`set` は、一時停止中の点、または実行中のステップとステップの間で、過渡解析の設定を変えます。それまでに計算した点はそのままです。

```text
> {"id":5,"method":"set","params":{"settings":{"METHOD":"gear2","RELTOL":1e-4},"elements":{"R1":2000}}}
< {"id":5,"result":{"changes":[{"setting":"METHOD","old":"auto","new":"gear2"},{"setting":"RELTOL","old":0.001,"new":0.0001},{"element":"R1","old":1000.0,"new":2000.0}],"restart":true,"time":3.0199999999999812e-06,"points":304,"state":"paused"}}
```

| 設定 | 値 | その後の動き |
| --- | --- | --- |
| `METHOD` | 語 | [積分法](TRANSIENT_ANALYSIS.ja.md) |
| `TSTEP`、`TMAX` | 0 より大きい秒数 | ステップの幅。[`.TRAN`](TRANSIENT_ANALYSIS.ja.md) の行と同じ。今の `TMAX` より大きい `TSTEP` は、`TMAX` を同時に指定しなければ、`TMAX` も広げる。素子の都合で短く抑えることがあり、答えには実際に使う `TMAX` が入る |
| `TSTOP` | 今の時刻と結果の開始時刻より後の秒数 | 過渡解析の終わり。早めることも延ばすこともできる |
| `ADAPTIVE_STEP` | `true` か `false` | 可変刻みか固定刻み |
| `MAXORD` | 1〜6 | 可変刻みの最高次数 |
| `ERROR_EST` | 語 | 可変刻みの誤差の見積もり方 |
| `TRTOL`、`CHGTOL`、`LTE_RELTOL`、`LTE_ABSTOL` | 0 より大きい値 | 可変刻みで許す誤差 |
| `RELTOL`、`ABSTOL`、`VNTOL` | 0 より大きい値。`RELTOL` は 1 未満 | 解が収束したとみなす条件 |
| `ITL4` | 1 以上 | 1 ステップの反復の上限 |
| `ITL5` | 0、またはここまでのステップ数より大きい値 | ステップ数の上限。0 は上限なし。ネットリストに無ければ、`get` は `null` を返す |

- 名前と意味は [`.OPTIONS`](REFERENCE_MANUAL.ja.md#オプション) と同じで、大文字で書きます。`hello` の `settings` には、それぞれの `type`
  （`number`、`integer`、`boolean`、または `values` の付いた `word`）が入っています。
- `elements` に書けるのは、電圧源、電流源、抵抗の名前と、新しい値（V、A、Ω）です。サブサーキットの中の素子は
  `X1.R1` と書きます。抵抗値は 0 より大きくなければなりません。素子の行に書く値のことで、温度係数と `M` は引き続き効きます。
  波形のある電源の値は変えられません。
- **1 つの要求は、全部が効くか、何も変わらないかのどちらかです。** 1 つでも断られる値があれば、どれも変わりません。
- `changes` には、値の変わったものだけが並びます。今と同じ値を渡しても、何も変わりません。
- `restart` は、信号の角の後と同じように、この点から積分をやり直すかどうかです。積分法、ステップの幅、素子の値を変えると
  `true` になります。コンデンサの電圧とインダクタの電流は、飛ばずにつながります。素子の値を変えた後は、すぐ次に点を置くので、
  波形にはその場の飛びがそのまま現れます。
- 時刻 0 の最初の点で設定を変えると、結果は、そのオプションをネットリストに書いたときと同じになります。ただし、最初の点はもう
  計算してあり、`PULSE` などの波形は、ネットリストの `TSTEP` と `TSTOP` から決まった既定値のままです。
- `TRNOISE` や `TRRANDOM` があると、`TSTOP` をネットリストの値より後にはできません。乱数がそこまでしか用意されていないからです。
- **設定が効くのは、その過渡解析の間だけです。** 次の解析は、ネットリストのオプションと値に戻ります。ネットリストは変わりません。
  同じ値で最初から実行し直すには、[`--set`](REFERENCE_MANUAL.ja.md#ネットリストと異なる値) で渡してください。

### イベント

| イベント | いつ | `event` のほかの項目 |
| --- | --- | --- |
| `started` | 各解析の前 | `analysis`：`op`、`dc`、`tran`、`ac`、`noise`、`tf`、`pz`、`sens`、`sp`、`disto`。`plot`。過渡解析では `start` と `stop`（結果の時刻の範囲） |
| `progress` | 過渡解析の間、多くて 1 秒に約 20 回 | `time`、`points`、`step`：直前のステップの幅（秒） |
| `paused` | 一時停止したとき | `time`、`points`、`reason`（`start`、`until`、`step`、`request`）。再試行を有効にすると [`nonconvergence`](#失敗時の一時停止) もある |
| `output` | 結果を表示するとき | `text`：ふつうの実行が標準出力に書く文章を、64 KiB までに分けたもの（表、測定、`echo`） |
| `completed` | 各解析の後 | `analysis`、`plot`。`op`、`dc`、`ac`、`tran` では `points` も、過渡解析では `time` も |
| `finished` | 最後 | `reason`：`end`、`request`、`error`。`exit`：[終了コード](REFERENCE_MANUAL.ja.md#終了コード)。解析の途中で終わったときは `analysis`、`plot`、`time`、`points` も |

- `points` は、結果に入っている点の数です。`.tran` の開始時刻より前は、`time` が進んでも 0 のままです。
- `plot` は、バイナリの raw ファイルの中でのプロットの番号で、0 から数えます。`--raw-binary-out` があり、このファイルに
  プロットを書く `op`、`dc`、`ac`、`tran`、`noise` のときだけ入ります。ノイズ解析のプロットは、密度とその後の合計の 2 つで、`plot` は
  初めのものの番号です。

### エラー

断った要求は何も変えません。実行もそのままです。

```json
{"id":7,"error":{"code":"INVALID_PARAMS","message":"until must be after the present time"}}
```

| コード | 意味 |
| --- | --- |
| `INVALID_REQUEST` | 1 行の JSON オブジェクトでない、`id` か `method` がない、知らない項目がある、1 行が 1 MiB を超える。`id` を読めないときの `id` は `null` |
| `UNKNOWN_METHOD` | そのメソッドはない |
| `INVALID_PARAMS` | 知らないパラメーター、またはメソッドが受け付けない値 |
| `NO_TRANSIENT` | 過渡解析の実行中でも一時停止中でもないときの `get` や `set` |
| `INVALID_STATE` | 最初の `run` または `step` の後で初めて再試行を有効にしようとした、または収束失敗時の一時停止中に `run`、`step` を送った |
| `STALE_FAILURE` | 指定した `failureId` に対応する失敗が現在の再試行対象ではない |
| `NO_CHANGE` | 直近の失敗時から Newton の設定が変わっていない |

## 収束しなかった過渡ステップを試し直す

**v0.0.6 から使えます。** `kirimaspice.control/1` の任意の拡張 `retryStep/1` です。
通常の制御、バッチ、C API、[実行結果](https://github.com/kurochan001/kirimaspice/blob/v0.0.5/docs/RUN_RESULT.ja.md)の形式は変えません。

### 利用を申し込む

1. ホストは最初の `run` または `step` を送る前に、引数なしで `hello` を送ります。開始のイベントが先に来ても受け取ります。
   応答の `schema` が `kirimaspice.control/1` で、`result.extensions["retryStep/1"]` があれば利用できます。
   値は `{"enabled":false,"settings":["ITL4","RELTOL","ABSTOL","VNTOL"]}` です。型は従来の `result.settings` に従います。
   この段階では従来の `methods` のままです。項目がなければ従来どおり続けます。
2. 利用するホストだけが `{"id":2,"method":"hello","params":{"enable":["retryStep/1"]}}` を送ります。
   通常の応答で同じ拡張の `enabled` が `true` になり、`methods` に `retry` が加わります。これを確かめてから先に進めます。
   `hello` 自体は実行を進めません。開始時に停止したい場合は `run` を送りません。
3. 有効化はこのプロセスの全過渡解析で有効です。同じ申し込みは何度でも同じ結果です。引数なしの `hello` で解除されません。
   未知の指定は `INVALID_PARAMS`、最初の `run` または `step` を受理した後での初回の申し込みは `INVALID_STATE` です。
   有効化前の `retry` は `UNKNOWN_METHOD` です。未対応なら新しい要求を送らず、失敗時も自動で終了します。

### 失敗時の一時停止

対象は制御できる過渡解析で、初期点の確定後に通常の回復手段を使い切り、最後の試行が Newton 反復上限
（`ITL4`）に達したときです。固定刻みと可変刻みの両方に適用します。途中の再計算、初期動作点、
`.op`、`ITL5`、特異行列、数値エラー、局所打ち切り誤差や刻みの限界だけによる失敗には適用しません。

```text
< {"event":"paused","reason":"nonconvergence","analysis":"tran","plot":0,"time":9.999996185302734e-10,"points":13,"failureId":"f1","canRetry":false,"nonconvergence":{"analysis":"tran","phase":"step","time":9.999996185302734e-10,"dt":1e-15,"nodes":["a"]}}
> {"id":4,"method":"set","params":{"failureId":"f1","settings":{"ITL4":50}}}
< {"id":4,"result":{"state":"paused","failureId":"f1","canRetry":true,"time":9.999996185302734e-10,"points":13,"changes":[{"setting":"ITL4","old":1,"new":50}],"restart":false}}
> {"id":5,"method":"retry","params":{"failureId":"f1"}}
< {"id":5,"result":{"state":"running","retryOf":"f1"}}
< {"event":"paused","reason":"step","retryOf":"f1","time":1.0000006185302733e-9,"points":14}
```

最後の行は元の幅で点が確定した場合の例です。失敗時は次のように扱います。

- 失敗した試行を取り消し、確定済みの raw を書き出してから停止を知らせます。`time` は直前の確定時刻、
  `points` は保存済みの点数で、記録開始前は 0 です。`plot` は従来と同じ条件でだけ付きます。
  失敗した点を追加せず、既存の点も書き換えません。`until` と `count` は通常の一時停止と同じく解除します。
- `failureId` はプロセス内で再利用しない 1〜64 文字の ASCII 英数字です。要求の `id` とは別です。
  `status` は待機中、通常の項目と `state:"paused"`、同じ理由、識別子、`canRetry`、診断、利用できれば入力一覧を返します。
- `nonconvergence` は実行中だけの診断です。[最終結果](https://github.com/kurochan001/kirimaspice/blob/v0.0.5/docs/RUN_RESULT.ja.md)の `tran`、`step` と同じ規則で
  時刻、幅、ノードを渡します。内側の `time` は外側と同じ値です。`dt` は最後に失敗したステップの幅です。
  可変刻みの誤差推定で試す半ステップは数えません。該当する場合は診断内に `step` と `temperature` を入れます。
  ノードは最大 3 件で、実行中に限り候補がなければ空配列です。失敗した原因とは断定しません。
- 任意の `files` は、解析が実際に読んだ全入力のパスと SHA-256 を実行結果と同じ配列で示します。
  完全な一覧がない、1,000 件を超える、または配列の UTF-8 表現が 512 KiB を超える場合は全体を省きます。
  1 行は 1 MiB までとします。省略が必要な長いノード名は途中で切らずに除きます。
- この停止だけでは最終エラーを出さず、`completed` も `finished` も送りません。`--result` のファイルは終了時まで初期状態のままです。

### 変更と再試行

- `hello`、`status`、`get`、`pace`、`finish` は従来どおりです。`pause` は停止したままです。
  この停止中だけ `run` と `step` は `INVALID_STATE` です。
  有効化後の `status` は再試行の受理から次の停止を抜けるまで `retryOf` も返します。
  これにより、要求の応答を待ち切れなかった場合も、再試行中か停止済みかを確認できます。
- この停止中の `set` は `failureId` と `settings` を取ります。変更できるのは拡張が示す Newton 反復の上限と許容誤差だけです。
  通常の値の検査と一括適用を使い、刻み、積分法、素子などを含む組は丸ごと拒否します。
  値はすぐに `get` に反映され、この過渡解析の終わりまで有効です。`restart` は `false` です。
  `canRetry` は直近の失敗時と現在で許可された設定に差があるときだけ `true` です。元に戻せば `false` です。
- `retry` は `failureId` だけを取ります。`canRetry:false` なら `NO_CHANGE` です。受理すると識別子を消費し、
  計算の前に `state:"running"` と `retryOf` を返します。この応答は収束を保証しません。
  必須項目の欠落や形式違反は `INVALID_PARAMS`、過去または別の失敗の識別子は `STALE_FAILURE` です。
  失敗待ち以外での識別子付き `set` や `retry` も `STALE_FAILURE` です。拒否しても状態は変わりません。
- 最初に、直前の確定解、素子状態、積分履歴、次数、予測、乱数位置と折れ点を復元した状態から、
  最後に失敗した試行と同じ時刻、同じ幅、同じ公式で試します。丸めた表示値から再構成しません。
  同じ試行が再び反復上限に達したら、使い切った自動回復を最初から繰り返さず、新しい識別子で停止します。
  収束しても誤差やスイッチの規則が要求する刻みの調整は守ります。無理に元の終点を確定しません。
- 最初の 1 ステップが確定すると、実際の `time` と `points` で `paused`（`reason:"step"`）を 1 回送り、
  通常の一時停止に戻ります。記録前のステップも数えます。最後の点でも、続行の `run` を待ちます。
  再失敗時の一時停止にも、成功時と同じく `retryOf` に消費した識別子を入れます。対象外のエラーは通常どおり終了します。
- `finish` と入力の終了は確定点まで残し、従来どおり `finished` の `reason:"request"`、終了コード 0 です。
  出力に失敗した場合は従来のエラー処理に従います。正常終了や中止で最終結果に `nonconvergence` は残りません。

## 伸びていく波形

`--raw-binary-out` があると、過渡解析のプロットは、最初の点から
[バイナリの raw ファイル](REFERENCE_MANUAL.ja.md#spice3-rawバイナリ--raw-binary-out)の中で伸びていきます。
ヘッダーの `No. Points:` は、点を書いた後に更新します。ですから、このファイルはいつでも読めます。プログラムが強制終了された後でも読めます。

`progress`、`paused`、`completed`、`finished` のどれが来たときにも、ファイルには、そのイベントの `points` 以上の点が入っています。
実行を追うには、はじめにヘッダーを 1 度読み、その後はイベントのたびに新しい点だけを読みます。過渡解析の 1 点は変数の数 × 8 バイトです。
前にある AC のプロットを読み飛ばすときは、周波数ごとに変数の数 × 16 バイトと数えます。AC の完了時の `points` は周波数の数です。
プロットがファイルに入るのは、`points` が 0 でなくなったときからです。それまでは、ファイルがないか、前の実行のものが残っていることがあります。
変数は、`--control` がないときと同じように `.SAVE` で選べます。ヘッダーの点数の後ろには空白があります。
この空白と日付を除けば、できあがったファイルは、ふつうの実行のファイルと同じです。

ほかのファイル（`--raw-out`、`-o`、`--wav-out`）は、これまでどおり、過渡解析が終わったときに書きます。

## 終わり方

| 起きたこと | バイナリの raw ファイルの点 | `finished` | 終了コード |
| --- | --- | --- | --- |
| 実行が最後まで進んだ | すべて | `end` | 0 |
| `finish` | そこまでのすべて | `request` | 0 |
| 標準入力が終わった、または標準出力を読む相手がいなくなった | そこまでのすべて | `request` | 0 |
| 解析に失敗した | そこまでのすべて | `error` | 1 |
| ネットリストに誤りがある、またはファイルを書けない | それまでに書いた点 | `error` | 2 |
| プログラムが強制終了された | 最後のイベントの点か、それより多く | なし | シグナルによる |

`finish` の後は、計算も表示もしません。その過渡解析のほかのファイルも、測定も、後の解析もありません。
間に合わなかった要求には答えません。最後の行は、いつも `finished` です。

## できないこと

- `tran` の後の `meas` や `let` のように、`.control` ブロックのコマンドが結果を読む過渡解析は、ネットリストを読む間に、
  最初のイベントより前に計算します。一時停止はできません。`started` と `completed` は、その結果を書くときに出ます。同じ解析でも、
  `.tran` の行に書いたものや、結果を読むコマンドのないものは追えます。
- `.MC`、`.WCASE`、`.OPTIMIZE` の実行では、`output` のほかのイベントがなく、その間の要求には答えません。
- 実行の途中で変えられるのは、[上の設定](#実行中の設定)と、電源と抵抗の値だけです。容量やパラメーターなど、ほかの値を変えるには、
  実行し直してください。
- 使えるのは Linux と macOS だけです。ほかの環境では、`--control` はエラーになります。
