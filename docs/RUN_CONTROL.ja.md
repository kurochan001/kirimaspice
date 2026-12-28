# ほかのプログラムから実行を追い、制御する

[English](RUN_CONTROL.md) · 英語版が主で、日本語版はそれに合わせています。食い違うところは英語版に従います。

```sh
kirimaspice --control=stdio --raw-binary-out=out.raw deck.cir
```

`--control=stdio` を付けると、ほかのプログラムが、過渡解析の進み具合を見る、伸びていく波形を読む、一時停止して続ける、
途中で設定を変える、計算した点を残したまま途中で終える、といったことをできます。要求を標準入力に送り、イベントを標準出力から読みます。
このページは、プロトコル `kirimaspice.control/1` を説明します。0.0.4 より後の版で使えます。回路をほかのプログラムのシミュレーションに
組み込むときは、[C のインターフェース](REFERENCE_MANUAL.ja.md#c-のインターフェース)を使ってください。

**一時停止しても結果は変わりません。** ソルバーは、ステップとステップの間で、状態を保ったまま待ちます。値は、
`--control` なしの実行と 1 ビットも違いません。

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
< {"event":"started","analysis":"tran","plot":0,"start":0.0,"stop":1.9999999999999998e-05}
> {"id":1,"method":"hello"}
< {"id":1,"result":{"schema":"kirimaspice.control/1","tool":{"name":"kirimaspice","version":"0.0.4"},"methods":["hello","status","run","step","pause","pace","get","set","finish"],"settings":{…}}}
< {"event":"paused","reason":"start","time":0.0,"points":1}
> {"id":2,"method":"run","params":{"until":3e-6}}
< {"id":2,"result":{"state":"running"}}
< {"event":"progress","time":1e-09,"points":2,"step":1e-09}
< {"event":"paused","reason":"until","time":2.9999999999999814e-06,"points":302}
> {"id":3,"method":"step","params":{"count":2}}
< {"id":3,"result":{"state":"running"}}
< {"event":"paused","reason":"step","time":3.0199999999999812e-06,"points":304}
> {"id":4,"method":"run"}
< {"id":4,"result":{"state":"running"}}
< {"event":"output","text":"\n=== Measurements for Transient Analysis ===\ntop = 0.993314 at= 1.5001e-05\n"}
< {"event":"completed","analysis":"tran","plot":0,"time":1.9999999999999998e-05,"points":2007}
< {"event":"finished","reason":"end","exit":0}
```

`hello` の `settings` は[後で](#実行中の設定)説明します。`paused` のたびに、`out.raw` は、その点数の入った正しい raw ファイルになっています。

## 状態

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
| `hello` | | `schema`、`tool`（版を含む）、この版が知っている `methods` と [`settings`](#実行中の設定) を返す |
| `status` | | 実行中の `analysis` とその `plot`、過渡解析の `time` と `points`、`pace` を返す。このとき raw ファイルには、その点数が入っている |
| `run` | `until`：時刻（秒） | `until` 以後の最初の点まで続ける。省くと最後まで |
| `step` | `count`：省くと 1 | この数だけステップを進める |
| `pause` | | 次の点で一時停止する |
| `pace` | `rate`：1 秒の間に進める回路の時間（秒）、または `null` | 目で追えるように、これより速く計算しない。`null` は、はじめと同じで、できるだけ速く |
| `get` | `elements`：名前の並び | 過渡解析の今の `settings` と、名前を挙げた素子の今の値 `elements` を返す |
| `set` | `settings`：名前と値のオブジェクト、`elements`：同じ | 過渡解析の残りの設定を変える（[実行中の設定](#実行中の設定)） |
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
| `paused` | 一時停止したとき | `reason`：`start`、`until`、`step`、`request`。`time`、`points` |
| `output` | 結果を表示するとき | `text`：ふつうの実行が標準出力に書く文章を、64 KiB までに分けたもの（表、測定、`echo`） |
| `completed` | 各解析の後 | `analysis`、`plot`。`op`、`dc`、`tran` では `points` も、過渡解析では `time` も |
| `finished` | 最後 | `reason`：`end`、`request`、`error`。`exit`：[終了コード](REFERENCE_MANUAL.ja.md#終了コード)。解析の途中で終わったときは `analysis`、`plot`、`time`、`points` も |

- `points` は、結果に入っている点の数です。`.tran` の開始時刻より前は、`time` が進んでも 0 のままです。
- `plot` は、バイナリの raw ファイルの中でのプロットの番号で、0 から数えます。`--raw-binary-out` があり、このファイルに
  プロットを書く `op`、`dc`、`tran`、`noise` のときだけ入ります。ノイズ解析のプロットは、密度とその後の合計の 2 つで、`plot` は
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

## 伸びていく波形

`--raw-binary-out` があると、過渡解析のプロットは、最初の点から
[バイナリの raw ファイル](REFERENCE_MANUAL.ja.md#spice3-rawバイナリ--raw-binary-out)の中で伸びていきます。
ヘッダーの `No. Points:` は、点を書いた後に更新します。ですから、このファイルはいつでも読めます。プログラムが強制終了された後でも読めます。

`progress`、`paused`、`completed`、`finished` のどれが来たときにも、ファイルには、そのイベントの `points` 以上の点が入っています。
実行を追うには、はじめにヘッダーを 1 度読み、その後はイベントのたびに新しい点だけを読みます。1 点の大きさは、変数の数 × 8 バイトです。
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
