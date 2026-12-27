# 開発引き継ぎ（2026年12月28日更新）

最新のリリースは v0.0.4（2026年12月28日）で、変更点は [リリースノート](CHANGELOG.ja.md) にある。

## 検証

- `python3 tools/local_ci.py` は v0.0.4 で 2,525 件すべて成功。既知の失敗・スキップ・無効は各 0 件（macOS、ngspice 47、2026-12-28）。
- リリースノートの前の `97380e4` の [GitHub CI](https://github.com/kurochan001/kirimaspice/actions/runs/52118224335) は、GCC と Clang の両方で成功（2,525 件のうち、ngspice が要る 1 件をスキップ）。
- v0.0.3 の [GitHub CI](https://github.com/kurochan001/kirimaspice/actions/runs/51963581216) は、GCC と Clang の両方で成功。ngspice がないため 1 件をスキップする。ngspice 42 を入れた [Nightly](https://github.com/kurochan001/kirimaspice/actions/runs/52013331292) は 2,424 件すべて成功。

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

| 項目 | 状態 |
| --- | --- |
| kirimasim-vscode の S7：回路図を描いてネットリストにする | ネットリストの回路図の表示（S2）は、[`inspect`](docs/INSPECT.ja.md) を使って拡張機能の `main` に入った（`3175e38`）。S7 は仕様案と承認から始める |
| メッセージの行番号を、取り込んだファイルの中の行にする | [KNOWN_ISSUES](KNOWN_ISSUES.ja.md#コマンドラインと出力)。`inspect` の `error` と同じ対応表（`SourceLines`）を使える。案を示してから |
| 過渡解析の速さの残り：積分の式をトランジスタの全電荷について 1 回にまとめる | まだ試していない。[KNOWN_ISSUES](KNOWN_ISSUES.ja.md#解析) に測定がある。効果を測り、案を示してから |
| SCR と TRIAC の、保持電流より下での式 | 保留。モデル式を決めてから着手する |

プロジェクト全体の開発項目は [TODO](TODO.ja.md)、既知の問題は [KNOWN_ISSUES](KNOWN_ISSUES.ja.md)、既存のテストや公開文書を変える手順は [開発規則](AGENTS.md) にある。

## 手元の資料

`build/` は Git の追跡対象外。12月17日の提案書、パッチ、測定の表は `build/notes-20261217/` にあり、一覧は `FINAL.md`、測定条件は `STATUS.md` に書いてある。これらの文書の中の `build/away-20261217/` は、このフォルダーに読み替える。
