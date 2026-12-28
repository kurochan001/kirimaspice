# 実行結果の JSON

[English](RUN_RESULT.md) · 英語版が主で、日本語版はそれに合わせています。食い違うところは英語版に従います。

```sh
kirimaspice --result=result.json --raw-binary-out=out.raw deck.cir
```

`--result=<ファイル>` は、ほかのプログラムのために、実行のまとめを書きます。どう終わったか、どのファイルを読んだか、何を測定したか、
どんなメッセージを出したかです。波形は [raw ファイル](REFERENCE_MANUAL.ja.md#出力形式)に入ります。このページは、形式
`kirimaspice.result/1` を説明します。

## 例

ファイルは UTF-8 の 1 行です。改行を加えて示します。

```json
{"schema": "kirimaspice.result/1",
 "tool": {"name": "kirimaspice", "version": "0.0.4"},
 "arguments": ["--result=result.json", "deck.cir"],
 "exitCode": 0,
 "files": [{"path": "deck.cir", "sha256": "c4089a87…"}],
 "measures": [
   {"name": "half", "analysis": "tran", "value": 9.19e-07, "at": 9.19e-07},
   {"name": "none", "analysis": "tran", "value": null, "error": "No crossing found matching criteria"}],
 "messages": [{"level": "warning", "text": ".MEASURE none failed: No crossing found matching criteria"}]}
```

## メンバー

| メンバー | 内容 |
| --- | --- |
| `schema` | `kirimaspice.result/1`。後の版でメンバーが増えることはある。いまあるメンバーを変えるときは、番号を変える |
| `tool` | プログラムとその版 |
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

## 書く時点

- **ネットリストを読む前に**、`"exitCode": null` と空の一覧で書きます。前の実行の結果を今回の結果と取り違えることがなく、
  書けないファイルは、解析の前にエラーになります（終了コード 2）。
- **実行が終わったときに**書き直します。エラーで終わったときも同じです。強制終了したときは、最初の形のまま残ります。
- **コマンドラインに誤りがあるとき**は、ファイルを書きません。
- **置き換えるのは、結果のファイルだけです。** ネットリストなど、ほかの内容のファイルを指定すると、終了コード 2 のエラーになり、
  そのファイルは変わりません。空のファイルは置き換えます。
- **[`--control=stdio`](RUN_CONTROL.ja.md) のとき**も同じファイルを書きます。標準出力に出るのは、イベントだけです。
