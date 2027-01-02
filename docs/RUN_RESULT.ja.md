# 実行結果の JSON

[English](RUN_RESULT.md) · 英語版が主で、日本語版はそれに合わせています。食い違うところは英語版に従います。

```sh
kirimaspice --result=result.json --raw-binary-out=out.raw deck.cir
```

`--result=<ファイル>` は、ほかのプログラムのために、実行のまとめを書きます。どう終わったか、どのファイルを読んだか、何を測定したか、
どんなメッセージを出したかです。波形は [raw ファイル](REFERENCE_MANUAL.ja.md#出力形式)に入ります。このページは、形式
`kirimaspice.result/1` を説明します。

## 例

上のコマンドを試すには、次の内容を `deck.cir` に保存します。ハッシュを再現するには改行を LF にし、`.end` の後にも改行を入れます。

```spice
RC transient
V1 in 0 PULSE(0 1 0 1n 1n 5u 10u)
R1 in out 1k
C1 out 0 1n
.tran 10n 20u
.measure tran half when v(out)=0.5
.measure tran none when v(out)=2
.end
```

v0.0.6 では `half` は約 693 ns です。`v(out)` は 2 V に達しないため、`none` は `null` になります。
出力は UTF-8 の 1 行です。ここでは読みやすいように改行しています。

```json
{"schema": "kirimaspice.result/1",
 "tool": {"name": "kirimaspice", "version": "0.0.6"},
 "arguments": ["--result=result.json", "--raw-binary-out=out.raw", "deck.cir"],
 "exitCode": 0,
 "files": [{"path": "deck.cir", "sha256": "cde71604d6f907a991e111ac48d35dec0565b6d5a9f13022da8d81eac111e7e2"}],
 "measures": [
   {"name": "half", "analysis": "tran", "value": 6.931931001128656e-07, "at": 6.931931001128656e-07},
   {"name": "none", "analysis": "tran", "value": null, "error": "No crossing found matching criteria"}],
 "messages": [{"level": "warning", "text": ".MEASURE none failed: No crossing found matching criteria"}]}
```

## メンバー

| メンバー | 内容 |
| --- | --- |
| `schema` | `kirimaspice.result/1`。後の版でメンバーが増えることはある。いまあるメンバーを変えるときは、番号を変える |
| `tool` | プログラムとその版。`0.0.6` など。リリースとリリースの間のビルドでは `0.0.7-dev` など |
| `arguments` | コマンドラインの引数。プログラムの名前は含まない |
| `exitCode` | [終了コード](REFERENCE_MANUAL.ja.md#終了コード)。実行が自分で終わらなかったときは `null`（[下を参照](#書く時点)） |
| `files` | 最初がネットリストで、その後に `.INCLUDE`、`.LIB`、`PWL FILE=` のファイル。それぞれに、中身の SHA-256 が付く。書き方は [`inspect`](INSPECT.ja.md) と同じなので、結果がいまのファイルのものかどうかを確かめられる |
| `measures` | `.MEASURE` とコマンド `meas` のすべての結果。プログラムが表示する順 |
| `messages` | 標準エラーの警告とエラー `{"level", "text"}`。出た順。失敗の理由は、最後の `error`。`--log-level error` では、警告はここにも入らない |

測定のメンバーは次のとおりです。

| メンバー | 内容 |
| --- | --- |
| `name` | ネットリストに書いた名前 |
| `analysis` | `dc`、`tran`、`ac`、`sp`。複数の解析にまたがる `PARAM` は `param` |
| `value` | 値。測定が失敗したときと、有限の数にならないときは `null` |
| `error` | 失敗の理由。失敗したときだけある |
| `at`、`with`、`trig`、`targ`、`from`、`to` | プログラムが値の後ろに表示する数。あるときだけ |
| `outer` | 入れ子の `.DC` スイープで、外側の電源とその値 `{"name", "value"}` |
| `step` | `.STEP` のとき、パラメーターとその値 `{"name", "value"}` |
| `temperature` | `.TEMP` に温度が複数あるとき、その実行の温度（°C） |

`.MC`、`.WCASE`、`.OPTIMIZE` の実行は、このファイルに入りません。その表は標準出力にあり、`.MC` は
[CSV ファイル](REFERENCE_MANUAL.ja.md#モンテカルロの-csvmc)にもあります。

## 収束しなかったノード

任意のメンバー `nonconvergence` は、動作点または過渡解析で Newton 反復が最終的に失敗したときの情報です。
`exitCode` が 1 で、収束しなかったネットリストのノードがある場合にだけ入ります。ログのレベルには依存しません。
後の試行で収束した場合、前の試行のノードは残りません。

```json
{"analysis":"op","phase":"bias","nodes":["b"]}
```

- `analysis` は `op` または `tran` です。動作点では、過渡解析の初期動作点も含めて `phase` は `bias` です。
  過渡解析のステップでは `phase` は `step` で、最後の確定時刻 `time` と最後に試した刻み幅 `dt` が秒単位で入ります。
- `nodes` には、展開後のノード名を `v(...)` で包まず、重複なしで 3 件まで入れます。最後の反復で電圧の変化が
  許容範囲を外れたものを変化の絶対値が大きい順に、同値なら行番号順に並べます。変化の大きなノードが
  原因とは限りません。接地、素子内部のノード、プローブ用のノード、枝電流は含みません。
- `step` と `temperature` は、該当するときに測定と同じ形で実行を識別します。ほかの失敗や旧版の結果では、
  このメンバーがなくても読めるようにしてください。

v0.0.6 で [`retryStep/1`](RUN_CONTROL.ja.md#収束しなかった過渡ステップを試し直す) を有効にすると、収束失敗時の一時停止中は
`paused` イベントまたは `status` の応答から診断を読みます。この時点では結果ファイルの `exitCode` は `null` です。
再試行で解消した失敗や、`finish` で中止したステップは最終結果の `nonconvergence` に残りません。

## 書く時点

- **ネットリストを読む前に**、`"exitCode": null` と空の一覧で書きます。前の実行の結果を今回の結果と取り違えることがなく、
  書けないファイルは、解析の前にエラーになります（終了コード 2）。
- **実行が終わったときに**書き直します。エラーで終わったときも同じです。強制終了したときは、最初の形のまま残ります。
- **コマンドラインに誤りがあるとき**は、ファイルを書きません。
- **置き換えるのは、結果のファイルだけです。** ネットリストなど、ほかの内容のファイルを指定すると、終了コード 2 のエラーになり、
  そのファイルは変わりません。空のファイルは置き換えます。
- **[`--control=stdio`](RUN_CONTROL.ja.md) のとき**も同じファイルを書きます。標準出力には要求への応答とイベントが出ます。
