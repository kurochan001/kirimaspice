# 開発引き継ぎ（2026年12月28日夜更新）

最新のリリースは v0.0.4（2026年12月28日）。その後の変更は `main` にだけあり、[リリースノート](CHANGELOG.ja.md) の「未リリース」にまとめてある。
書きかけのコードはない。この文書の前の最後のコミットは `1c54b60`。

## 再開の手順

1. [AGENTS.md](AGENTS.md) と [CLAUDE.md](CLAUDE.md) を読む。コミットの印は `Assisted-by: <ツール名>:<モデル名>`。
2. `git pull --ff-only` のあと、`gh run list --branch main` で、下の「検証」で未確認の CI の結果を見る。失敗があれば、それを先に直す。
3. 下の「人の返事を待っていること」を確かめてから、次の作業を始める。

**承認について。** 2026-12-28 の 6:30 から約 14 時間は、保守者が推奨案を事前に承認していた。その期間は終わった。
今後は、プッシュ、既存のテストや期待値の変更、仕様、依存、リリースのそれぞれについて、事前に承認を得る。

## 人の返事を待っていること

| 質問 | 推奨 |
| --- | --- |
| v0.0.5 の公開準備を始めてよいか | 始める。kirimasim-vscode の編集、一時停止、設定の変更は v0.0.4 では動かず、`main` のビルドが要る。タグと公開は、CI の合格後に改めて承認を得る |
| その次は、回路図の残り 2 つ（下の「次の候補」の 1 と 2）でよいか | よい。先に仕様案を示す |

## 検証

| 対象 | 結果 |
| --- | --- |
| `1c54b60` の `python3 tools/local_ci.py --history` | すべて合格。2,553 件成功、失敗・スキップ・無効は 0 件（macOS、GCC 16.2、ngspice 47） |
| `7ecaeb1` までの GitHub CI | [合格](https://github.com/kurochan001/kirimaspice/actions/runs/52272964277)（GCC、Clang、履歴の検査） |
| `b8125f5` の GitHub CI | **未確認。** 12-28 20:31 に[実行中](https://github.com/kurochan001/kirimaspice/actions/runs/52277669360) |
| `1c54b60` の GitHub CI | **未確認。** 12-28 20:31 に[順番待ち](https://github.com/kurochan001/kirimaspice/actions/runs/52283346066) |
| [12-28 のレビュー](docs/notes/review-2026-12-28.ja.md)のスクリプト `tools/kirimaspice-recheck.py` | `7ecaeb1` で 35 項目中、不一致 0 件 |
| v0.0.4 | ローカル CI は 2,525 件すべて成功。[GitHub CI](https://github.com/kurochan001/kirimaspice/actions/runs/52118224335) も GCC と Clang で成功 |

順番待ちが長いのは、kirimasim、kirimasim-vscode と、アカウントの同時実行数の上限を分け合うため。

## v0.0.4 の後に加えたもの（未リリース）

| 項目 | コミット |
| --- | --- |
| `inspect --stdin`、モデルのカードの一覧、素子の終わりの位置 | `1e692a9`、`0b2ae43` |
| エラーと警告に、ファイルの名前とその中の行番号 | `4ba0299`、`78fa4c7` |
| `--control=stdio`：実行の追跡、一時停止、伸びる raw ファイル（[プロトコル](docs/RUN_CONTROL.ja.md)） | `90e058d`、`bc2f94c` |
| `.NOISE` の結果と、入れ子の DC 掃引の両方の値を raw ファイルに | `a028372`〜`4a23880` |
| 実行中の設定、電源、抵抗の変更 | `916bedd`、`49cb2dd` |
| DC の枝電流の収束判定を `ABSTOL` に、ソルバーの手引きの訂正 | `a6ed7b9`、`ea00ec9` |
| `--set NAME=VALUE` | `8bd87fa` |
| `inspect` の、かっこのある名前と掃引の読み方 | `62bae09` |
| 12-28 のレビューの指摘への対応（16 コミット） | `05c3d76`〜`7ecaeb1` |
| `--probe=<信号>` | `b6ebc63` |
| `--result=<ファイル>`（[形式](docs/RUN_RESULT.ja.md)） | `b8125f5` |
| 動作点が収束しないときの警告に、ノードの名前 | `1c54b60` |

### 保守者にまだ見てもらっていない判断

事前の承認の間に決めたもの。異論があれば変える。

| 対象 | 決めたこと |
| --- | --- |
| 既存のテストの変更 | `inspect` の形式に `end` を追加（`0b2ae43`）、雑音のプロットが raw ファイルに入る（`fbdbf69`）、ngspice がエラーで止まったら BSIM4 の比較をスキップせず失敗にする（`a513071`） |
| `--set` | 設定は最後の `.OPTIONS` 行として働き、`.control` の `alter` と `option` はその後に効く。二重の名前、無い素子、波形を持つ電源は終了コード 2 |
| `--probe` | ネットリストの最後の `.PROBE` 行と同じ。無い信号は警告だけ。`@m1[gm]` は動作点の値を記録する（ngspice-47 は m1 の電流を記録する） |
| `--result` | `.MC`、`.WCASE`、`.OPTIMIZE` の結果は入れない。前の結果か空のファイルだけを置き換える |
| `.WCASE`、`.OPTIMIZE` | 名前を挙げた解析の測定を使い、無ければエラー |
| 入力の誤り | 同じパラメーターを 2 回書いた行と、0 以下の `TSTOP` は終了コード 2 |

## 12月20日版の残件の結果

| 項目 | 結果 |
| --- | --- |
| Statz MESFET のゲート接合導通 | `d9ffba1` で実装。ゲートの電荷は `d20be94` |
| 制御ブロックの出力順 | `63c8763` で、コマンドを書かれた順に実行し、結果もその順に出す |
| レベル 3 MOS のバルク容量 | `5822c08` で、接合とゲート容量を実装 |
| BSIM4 の `MOBMOD=3/4/6` | `5589e8a` で実装 |
| BSIM4 のゲートのトンネル電流 | `606797c` で実装。係数は BSIM4 のコードに従う |
| BSIM4 の残差検査の高速化 | `e292cde` で、検査する行を素子の端子に限った |
| 可変刻みを既定にするか | 固定刻みのままとする（2026-12-24 に決定）。比較は[過渡解析の手引き](docs/TRANSIENT_ANALYSIS.ja.md)にある |

## v0.0.3 で加えたもの

| 項目 | コミット |
| --- | --- |
| 電源 `E`・`G` の `FREQ`（AC と過渡解析） | `b6737a4`〜`80f667c` |
| 損失のある線路 `O` の過渡解析、`LTRA` のカード | `9aab179`〜`d4360b7` |
| ひずみの解析 `.DISTO` | `9170260` まで |
| BSIM4・BSIM3・ダイオード・バイポーラのカードのパラメーター、`VDMOS` のカード、自己発熱 | `4940007`〜`3f0ace4` |
| LTspice の書き方、式の中の積分と遅延、`TRNOISE`、トランジスタの動作点の値 | `9368f9d`〜`a32fd1f` |
| `.control`：結果・波形・複素数の計算、`alterparam`、`wrdata`、`meas` の値を使うこと | `f61664b` まで |
| `.DC PARAM`、`4k7`、`.OPTIONS SAVECURRENTS` | `ac8b278` まで |
| 過渡解析の速さ：反復の始めと終わり、BSIM4 と BSIM3 の接線、波形ファイルの書き出し、電流則の確認、線形素子の行列の使い回し | `9417831`〜`8f8e499`、`09233f3`、`44f70dc` |
| `.control`：波形の範囲、点への代入、`vector()` と `unitvec()` | `1dce0d3`〜`1acfdc6` |

## v0.0.4 で加えたもの

| 項目 | コミット |
| --- | --- |
| `.control` の `write`（ngspice-47 の形の raw ファイル） | `01f17d4` |
| `.control` の `option` と、`set` でのオプションの変更 | `9d42055` |
| 関数 `avg()` と `norm()` | `c09e9c6` |
| `print b`、`v1#branch` | `84e1a8a` |
| スペクトル：`linearize`、`fft`、`fourier`、窓 | `1c6325c` |
| `save` | `5f79260` |
| JFET の `LEVEL=2`（Parker と Skellern のモデル）と、対応していないレベルのエラー | `1554815`、`b38fbd0` |
| JFET の差動対の動作点：ゲート電圧の制限と、Gmin ステッピングの段の分割 | `e811bf7`、`4661d8b` |
| 疑似過渡の作り直しと、動作点の最後の補助として自動で試すこと | `c0c8771`、`acb01fb` |
| `.control`：`$x` とリスト、`continue`、`goto`、`altermod`、`define`、乱数、度の単位 | `3693028`〜`0b5663d` |
| `.control`：`setplot new`、`destroy`、`unlet`、`compose`、`strcmp`、`display`、`print line`、`> file` | `7540b41`、`947d53b` |
| `.control`：`noise`、`tf`、`pz`、`sens`、`sp`、`disto` の結果、`meas sp`、`psd`、`spec`、`setscale`、`load`、`wrs2p` | `6ec383a`〜`a60c7c2` |
| ネットリストの回路を JSON で出す `inspect` | `c8febb5`、`b0b1e20` |

## 次の候補

| 順 | 項目 | 状態 |
| --- | --- | --- |
| 1 | 収束しなかったノードを、回路図に印で示す（[計画](https://github.com/kurochan001/kirimasim-vscode/blob/main/docs/spice.ja.md)の S5 の残り、T50） | 未着手。仕様案から。名前は `solvers::unsettled_nodes` で求まるが、今は警告の文の中にだけ出る。`--result` か制御のプロトコルに、名前の項目を足す案が要る。最初の警告は、後の補助で動作点が求まったときにも出るので、印を付けるのは実行が失敗したときに限る |
| 2 | トランジスタの動作点の値を、回路図に表示する（S5 の残り） | 未着手。仕様案から。kirimaspice は `--probe '@m1[gm]'` で記録できる。拡張機能が受け付けるのは、まだ `i(...)` と `v(...)` だけ |
| 3 | 過渡解析の速さの残り：積分の式をトランジスタの全電荷について 1 回にまとめる | まだ試していない。[KNOWN_ISSUES](KNOWN_ISSUES.ja.md#解析) に測定がある。効果を測り、案を示してから |
| 4 | AC などの結果を raw ファイルに書く | 未着手。`--raw-out` と `--raw-binary-out` のファイルに入るのは、動作点、DC、過渡解析、雑音 |
| 保留 | SCR と TRIAC の、保持電流より下での式。時間ステップの既定値 | モデル式や方針を決めてから着手する |

プロジェクト全体の開発項目は [TODO](TODO.ja.md)、既知の問題は [KNOWN_ISSUES](KNOWN_ISSUES.ja.md)、既存のテストや公開文書を変える手順は [開発規則](AGENTS.md) にある。
拡張機能の側の状況は、[kirimasim-vscode の引き継ぎ](https://github.com/kurochan001/kirimasim-vscode/blob/main/HANDOFF.ja.md)にある。

## 手元の資料

`build/` は Git の追跡対象外。次のものは消さない。

- `build/pull-review/deps/prefix`：ローカル CI で使う SuiteSparse。`tools/local_ci.py` に `--cmake-arg=-DCMAKE_PREFIX_PATH=<この場所の絶対パス>` で渡す。
- `build/notes-20261217/`：12月17日の提案書、パッチ、測定の表。一覧は `FINAL.md`、測定条件は `STATUS.md`。これらの文書の中の `build/away-20261217/` は、このフォルダーに読み替える。
- `build/notes-20261228/`：文書のリンクを調べる `linkcheck2.py`（リポジトリの最上位で実行する。ここでは USER_MANUAL の 2 件が誤検出として出る）と、動作点が収束しない例 `c.sp`。

ローカル CI で非公開の名前も調べるには、環境変数 `KIRIMASPICE_PRIVATE_PATTERNS` に、追跡対象外の一覧の場所を渡す。
