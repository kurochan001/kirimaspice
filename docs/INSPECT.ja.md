# ネットリストの回路を JSON で出す

[English](INSPECT.md) · 英語版が主で、日本語版はそれに合わせています。食い違うところは英語版に従います。

```sh
kirimaspice inspect --format=json examples/cmos_inverter.sp
```

`inspect` は、ネットリストの回路を標準出力に書きます。回路図を描いたり、元の行へ移動したりするプログラムのための
コマンドです。解析はせず、`.control` のコマンドも実行せず、ファイルも書きません。このページは、形式
`kirimaspice.inspect/1` を説明します。[kirimasim-vscode](https://github.com/kurochan001/kirimasim-vscode/blob/main/docs/spice.ja.md)
は、これを使って回路図を描きます。

## コマンドライン

| 引数 | はたらき |
| --- | --- |
| `inspect` | 最初の語に限ります。同じ名前のネットリストは `./inspect` と書きます |
| `--format=json` | 必須です。ほかの形式はまだありません |
| `--stdin` | ネットリストの文章を標準入力から読みます（[下の説明](#保存していない文章)） |
| `--log-level <レベル>` | 標準エラーに出すメッセージ。解析のときと同じ指定で、省くと `warning` です |
| `<ネットリスト>` | 一つだけ |

終了コードは、ネットリストを読めれば 0、読めないときとコマンドラインの誤りは 2 です。読めないネットリストでも、
[`error`](#エラー) の入った文書を出します。コマンドラインの誤りでは何も出しません。文書は UTF-8 の 1 行です。

### 保存していない文章

```sh
kirimaspice inspect --format=json --stdin deck.cir < edited-text
```

`--stdin` を付けると、標準入力の文章を終わりまで読み、それをネットリストとします。エディターで編集し、まだ
保存していない文章を渡せます。`<ネットリスト>` はこのときも必要です。`files` での名前になり、`.INCLUDE`、`.LIB`、
`PWL FILE=` のファイル名は、そのフォルダーから探します。このファイル自体は読まないので、なくてもかまいません。
出力は、同じ文章のファイルを読んだときと同じで、`sha256` は文章のダイジェストです。ネットリストが取り込む
ファイルは、ディスクから読みます。0.0.4 までのリリースには `--stdin` がありません。

## 例

CMOS インバーター `inverter.sp`：

```spice
inverter
VDD vdd 0 1.8
VIN in 0 PULSE(0 1.8 1n)
MP out in vdd vdd PCH W=5u L=1u
MN out in 0 0 NCH W=2u L=1u
.model NCH NMOS(LEVEL=1)
.model PCH PMOS(LEVEL=1)
.tran 1n 10n
.end
```

出力です。見やすいように改行を入れ、二つのモデルのうち一つ、四つの素子のうち一つと、その四つの端子のうち一つだけを示します。

```json
{"schema": "kirimaspice.inspect/1",
 "tool": {"name": "kirimaspice", "version": "0.0.6"},
 "files": [{"path": "inverter.sp", "sha256": "…"}],
 "circuits": [{"name": "", "ports": [], "models": [
   {"name": "NCH", "kind": "nmos", "location": {"file": 0, "line": 6, "column": 8},
    "end": {"file": 0, "line": 6, "column": 25}}], "elements": [
   {"name": "MP", "kind": "pmos", "location": {"file": 0, "line": 4, "column": 1},
    "end": {"file": 0, "line": 4, "column": 32},
    "terminals": [{"name": "d", "net": "out", "location": {"file": 0, "line": 4, "column": 4}}],
    "model": {"name": "PCH", "location": {"file": 0, "line": 4, "column": 19}},
    "value": {"text": "W=5u L=1u", "location": {"file": 0, "line": 4, "column": 23},
              "end": {"file": 0, "line": 4, "column": 32}}}]}],
 "instances": [],
 "supplies": [{"net": "vdd", "source": "VDD", "volts": 1.8}],
 "globals": [],
 "analyses": [{"kind": "tran", "text": ".tran 1n 10n", "location": {"file": 0, "line": 8, "column": 1}}],
 "unused": []}
```

## 文書

| 項目 | 内容 |
| --- | --- |
| `schema` | `kirimaspice.inspect/1`。項目は増えることがあり、読む側は知らない項目を読み飛ばします。読む側が動かなくなる変更では、番号を上げます |
| `tool` | プログラムの名前とバージョン。`0.0.6` など。リリースとリリースの間のビルドでは `0.0.7-dev` など |
| `files` | 読んだすべてのファイルを、読んだ順に。ネットリスト、`.INCLUDE` と `.LIB` のファイル、`PWL FILE=` の点のファイルです。`path` は、ネットリストではコマンドラインに書かれたとおり、取り込んだファイルでは絶対パスです。`sha256` は、読んだバイト列のダイジェストです |
| `circuits` | 最初が最上位の回路で、名前は `""` です。その後に[サブサーキット](#回路)が続きます |
| `instances` | サブサーキットのすべてのインスタンス。別のインスタンスの中のものも含みます |
| `supplies` | 電圧源が、グラウンドに対して一定の電圧に保つネット |
| `globals` | `.GLOBAL` のネット |
| `analyses` | 解析を求める行と `.control` のコマンドを、ネットリストの順に |
| `unused` | `circuits` に入れなかったサブサーキットの名前 |

### 位置

`location` は、語の始まる位置です。`file` は `files` の中の番号です。`line` と `column` は 1 から数え、桁は
kirimasim と同じくバイト単位です。`.INCLUDE` や `.LIB` で取り込んだ行、継続行、サブサーキットの中の行でも、
元のファイルの行を示します。プログラムが読む形ではファイルに書かれていない語の `location` は `null` です。

`end` は、最後の文字の次の位置です。素子、`.SUBCKT`、モデルのカードでは、最後の継続行の、コメントを除いた終わりです。
これを使うと、ネットリストを自分で解釈しなくても、行を置き換えたり、後ろに行を加えたりできます。0.0.4 までの
リリースでは、`end` は値にだけあります。

### 回路

`circuits` には、ネットリスト自身が定義するサブサーキットと、それらや最上位の回路が使うものが入ります。
ライブラリの残りなど、ほかのものは `unused` に名前だけを出します。

| 項目 | 内容 |
| --- | --- |
| `name` | `.SUBCKT` の後に書かれたとおり。`a` の本体の中で定義した `b` は `a.b` |
| `location`、`end` | `.SUBCKT` のファイルと行と、ピンとパラメーターの[終わり](#位置)。最上位の回路にはありません |
| `ports` | ピンのネットを、並びの順に |
| `models` | その回路が定義する[モデル](#モデル) |
| `elements` | [素子](#素子)を、行の順に。`.IF` で選ばれなかった側の素子は入りません。サブサーキットの本体では、パラメーターの既定値で選びます。既定値では条件の値が決まらないときは、すべての側の素子が入ります |

### モデル

`models` には、素子の行に名前を書けるモデルが入ります。最上位の回路のモデルは、どの回路でも使えます。
サブサーキットのモデルは、その中の素子と、その本体の中で定義したサブサーキットの素子だけが使い、同じ名前なら最上位のものより優先します。0.0.4 までのリリースには、この一覧がありません。

| 項目 | 内容 |
| --- | --- |
| `name` | 書かれたとおり。寸法ごとに分かれた MOSFET のカード `nch.1`、`nch.2`、…（`LMIN`、`LMAX`、`WMIN`、`WMAX` のあるもの）は、一つのモデル `nch` とし、位置は最初のカードのものです |
| `kind` | そのモデルを使う素子の[種類](#種類)。`SW` のカードは `voltage_switch`、`CSW` は `current_switch`、`LTRA` は `lossy_line` です |
| `location`、`end` | `.MODEL` の行の名前の位置と、カードの終わり |

同じ名前のカードが二つあれば、解析のときと同じく、最初のものを使います。`.IF` で選ばれなかった側のカードは入りません。

### 素子

| 項目 | 内容 |
| --- | --- |
| `name` | 書かれたとおり |
| `kind` | 記号を選ぶための種類（[下の表](#種類)） |
| `location`、`end` | 名前の位置と、素子の[終わり](#位置) |
| `terminals` | 行の順に、端子の名前 `name`（[下の表](#種類)）、`net`、ネットを書いた語の `location` |
| `elements` | `F`、`H`、`W` では制御元の電圧源、`K` ではインダクターの `name` と `location` |
| `model` | 書かれたとおりの `name` と、`location` |
| `value` | ノードとモデルの後ろにあるもの。書かれたとおりの `text`、`location`、最後の文字の次の位置 `end` です。継続行は、コメントを除いて空白でつなぎます。式は計算しません |
| `circuit` | `X` の素子で、サブサーキットの `circuits` の中の番号 |

`elements`、`model`、`value`、`circuit` は、行に対応するものがなければ省きます。`R`、`C`、`L` の行では、モデルを値の
後ろにも書けます。そのとき `value` の `text` には、モデルの名前も入ります。

ネットの名前は、結果に出る名前と同じです。小文字で、グラウンドは、ネットリストに `gnd` とあっても `0` です。
サブサーキットの中では、その中だけの名前です。インスタンス `x1.x2` のネット `mid` は、結果では `x1.x2.mid` に
なります。ポートは、インスタンスの同じ位置にあるネットです。グラウンドと `globals` のネットは、名前が変わりません。

### 種類

| 文字 | `kind` | 端子の名前 |
| --- | --- | --- |
| `R`、`C`、`L` | `resistor`、`capacitor`、`inductor` | `+`、`-` |
| `K` | `coupling` | なし |
| `V`、`I` | `voltage_source`、`current_source` | `+`、`-` |
| `B`、式を書いた `E` と `G` | `behavioral_voltage`、`behavioral_current` | `+`、`-` |
| `E`、`G` | `vcvs`、`vccs` | `+`、`-`、`c+`、`c-`。`POLY(n)` では `+`、`-`、`c+1`、`c-1`、`c+2`、… |
| `F`、`H` | `cccs`、`ccvs` | `+`、`-` |
| `D` | `diode` | `a`、`k`。温度のノードがあれば `tj` |
| `Q` | `npn`、`pnp` | `c`、`b`、`e`、`s` |
| `J` | `njf`、`pjf` | `d`、`g`、`s` |
| `Z` | `nmf`、`pmf` | `d`、`g`、`s` |
| `M` | `nmos`、`pmos`。`VDMOS` のカードでは `power_nmos`、`power_pmos` | `d`、`g`、`s`、`b`。温度のノードがあれば `d`、`g`、`s`、`tj`、`tc` |
| `S` | `voltage_switch`。ノードが三つなら `scr` | `+`、`-`、`c+`、`c-`。`scr` では `a`、`k`、`g` |
| `W` | `current_switch` | `+`、`-` |
| `Y` | `triac` | `mt2`、`mt1`、`g` |
| `T`、`O` | `transmission_line`、`lossy_line` | `1+`、`1-`、`2+`、`2-` |
| `A` | `dac_bridge`、`adc_bridge` | `in1`、`in2`、…、`out1`、`out2`、… |
| `N` | `osdi` | 接続順に `1`、`2`、…。モジュール名を `model` に記録。検査時はライブラリの読み込みやインターフェースの検証を行わない |
| `X` | `subcircuit` | サブサーキットのピン |

トランジスタの型は、`LEVEL` にかかわらず、`.MODEL` のカードに書かれた語で決まります。どのインスタンスも使わない
サブサーキットには、ネットリストで定義されていないものが書かれていることがあります。カードのないトランジスタは
`bjt`、`jfet`、`mesfet`、`mosfet`、カードのないブリッジは `bridge` です。サブサーキットのない `X` の端子は
`1`、`2`、… で、どの素子にも当たらない行は、端子のない `unknown` です。

### インスタンス

| 項目 | 内容 |
| --- | --- |
| `path` | 最上位からのインスタンスの名前を、小文字にして点でつないだもの。結果の名前と同じ `x1.x2` の形です |
| `circuit` | サブサーキットの `circuits` の中の番号 |
| `nets` | 各ポートにつながるネットの、結果での名前 |
| `parameters` | `X` の行で与えた値を、計算したもの |

インスタンスは、その中のインスタンスより前に来ます。

### 電源

`net`、それを保つ電圧源 `source`、電圧 `volts` です。電源の記号に使えます。波形や AC の値を持つ電圧源、`.DC` の行や
`dc` コマンドで掃引する電圧源、`A` ブリッジの出力は入りません。サブサーキットの中の電圧源は、`x1.vb` と `X1.Vb` のように、
インスタンスの名前を付けて入れます。

### 解析

`kind` は `op`、`dc`、`ac`、`tran`、`pss`、`noise`、`disto`、`tf`、`pz`、`sens`、`sp` のいずれかです。
`text` には元の表記や式が残ります。`.control` のコマンドには先頭の点がありません。
条件によって実行されない可能性があるコマンドも一覧に入ります。

[`.PSS`](PERIODIC_ANALYSIS.ja.md) はトップレベルの解析指定です。[周期定常解析の RC 回路](../examples/periodic_rc.sp)では、
ファイル入力でも `--stdin` でも、解析を実行せずに次の `analyses` 配列を返します。

```json
[
  {
    "kind": "pss",
    "text": ".pss {period} {step}",
    "location": {
      "file": 0,
      "line": 7,
      "column": 1
    }
  }
]
```

解析指定がなければ `analyses` は空です。公開版 v0.0.6 では `.PSS` を指定した場合も空になります。
[#12 の修正](https://github.com/kurochan001/kirimaspice/issues/12)後もスキーマは `kirimaspice.inspect/1` のままです。
`kind` で処理を分ける側では `pss` も扱ってください。

## エラー

```json
{"schema": "kirimaspice.inspect/1", "tool": {"name": "kirimaspice", "version": "0.0.6"},
 "files": [{"path": "deck.cir", "sha256": "…"}, {"path": "/work/parts.inc", "sha256": "…"}],
 "error": {"message": "Error parsing device 'R9': Invalid resistor syntax", "location": {"file": 1, "line": 2}}}
```

回路の代わりに `error` が入ります。`location` に桁はなく、プログラムに行が分からないときは `location` ごと省きます。
同じメッセージを標準エラーにも出します。

## 制限

- 回路は、ネットリストの行が表すものです。`.control` の中の `alter`、`altermod`、`alterparam` による変更は入りません。
  `.STEP` のパラメーターをネットリストが定義していないときは、最初の値を使います。
- 乱数の関数は、中心の値になります。
- UTF-8 でない名前の文字は、置換文字 U+FFFD になります。桁は、元のファイルのバイトで数えます。
- 計算の結果、警告、テキストの形式は、この形式に含みません。
