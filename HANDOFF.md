# 開発引き継ぎ（2026年12月17日）

再開地点は `main` の `4f40198`。不在中開発は20:24 JSTに終了し、23:01 JSTの確認でローカルとリモートの先頭が一致した。次の実装候補は、レベル1 MOSのバルクダイオード導通とStatz MESFETのゲート接合導通。いずれもngspice 47との照合と試作が済み、既存試験で何を測るかの判断と、現在の `main` への移植が残っている。

## CIの確定結果

| 対象 | 結果 |
| --- | --- |
| `4f40198` のローカルCI | `python3 tools/local_ci.py --history` で1,808件成功。失敗・既知失敗・スキップ・無効は各0件。ビルド、禁止文字列の現行・履歴検査、SPDX検査も成功。 |
| 作業時間内に起動したGitHub CI | 06:24〜20:24 JSTの106件すべて成功。終了時に待機していた10件も完了した。[最終コミットのCI](https://github.com/kurochan001/kirimaspice/actions/runs/50040266121) |

## main に入った主な変更

| 対象 | コミットと検証結果 |
| --- | --- |
| レベル1 MOS | `513b4f3`、`1901307` でバルク接合の空乏層電荷と順方向境界の計算を修正。過渡96回路・1,344点でngspice 47との最大電圧差が353.561 mVから0.022 mVに減少した。 |
| JFET・レベル3 MOS | `47e0cb5`、`63b232e` でJFETの両ゲート接合の電荷を過渡積分と刻み幅の誤差予測に反映。`8c52777` でレベル3 MOSのシート抵抗を端子に接続した。 |
| BSIM4・FinFET | BSIM4の端子電荷、接合、温度依存、雑音、分布ゲート抵抗、移動度モデル5を拡張。FinFETの逆方向チャネルと極零点解析を `d7b705c`、`60dc895` で修正した。 |
| 感度・極零点・制御ブロック | DC・AC感度、4次までの `.PZ`、`.MEASURE WHEN` の式に対応。制御ブロックでは解析引数の変数展開（`2fa6d98`）と、繰り返し指定された動作点の出力（`3b754a5`）を修正した。 |
| 速度・測定精度 | `20c8b13` で1,536段の混合電源ベンチの中央値が0.443秒から0.161秒に短縮。比較12回路のRAW出力はビット単位で一致した。`4f40198` の補償加算により、正負の電流が打ち消し合う120回路で積分値・時間平均と解析解との差が2.01 ppm以内になった。 |

## 最初に再開する作業

1. **レベル1 MOSのバルクダイオード導通。** 試作では `IS`・`JS` と既定の `GMIN` を含めると、チャネル単独の解析式と比較する既存5検査に接合電流またはその微分が加わる。試験入力2か所で `GMIN=0` を明示する案では、期待値・許容差を維持して試作時の1,802件が成功した。負荷過渡48回路でngspice 47との最大差は192.611 mVから0.04424 mVになった。まず [該当の単体試験](tests/unit/test_mosfet_level1_spice.cpp) と試験入力差分をレビューする。
2. **Statz MESFETのゲート接合導通。** 面積・並列数と端子抵抗は反映済み。ショットキー接合導通の試作では、容量だけを検証する2試験に `IS=0` を指定すると、既存のRC期待値を維持して試作時の1,802件が成功した。過渡64回路・1,024点でngspice 47との最大差は197.021 mVから0.073 mVになった。対象は [積分法の試験](tests/unit/test_device_capacitor_methods.cpp) と [ゲート容量の試験](tests/unit/test_gate_capacitances.cpp)。
3. **現行の main へ移植して再検証する。** MOS1案の基点は `513b4f3`、MESFET案は `77d42cf`。`4f40198` では両方の実装パッチが `src/parser/netlist_parser.cpp` と `tests/scripts/test_cli_analyses.py` でそのまま適用できないことを `git apply --check` で確認した。採用した案ごとに現在のパーサーとCLI回帰に変更を合わせ、ngspice 47との比較と `python3 tools/local_ci.py --history` を再実行する。

試作の実装差分と既存試験の差分は別ファイルにある。以下のパスはリポジトリ直下からの相対パス。これらを含む `build/away-20261217/` はGitの追跡対象外のため、検証データと作業ツリーはこのチェックアウトに保存されている。

| 提案の保存先 | 実装と試験の差分 |
| --- | --- |
| `build/away-20261217/mos1-bulk-current/` | `proposal.md`、`implementation.patch`、`protected-channel-tests.patch` |
| `build/away-20261217/mesfet-gate/` | `gate-proposal.md`、`gate-implementation.patch`、`isolated-capacitor-tests.patch` |

## その他の残件

次の表の資料名はすべて `build/away-20261217/` からの相対パス。

| 項目 | 再開点・必要な判断 | 資料 |
| --- | --- | --- |
| 制御ブロックの `alter` | 抵抗や電源を解析の間で変更した40回路で、120値中80値に最後の設定が使われた。解析要求時の設定を保持することと、異種解析のRAW出力順をどう定めるかが残る。既存の再現回路で個別に確認できる。 | `control-plot-state/proposal.md` |
| レベル3 MOSのバルク容量 | 150回路と外付け容量の150対照を測定済み。対応するモデル項目の警告と順方向容量の既存2検査を見直す提案があり、実装と新規回帰はこれから。 | `mos3-bulk-review/proposal.md` |
| BSIM4の移動度・トンネル電流 | `MOBMOD=3/4/6` の統合試作は2,280回路で照合済み。既存の代替動作の警告を更新する判断が残る。ゲート端トンネル電流は、モデル文書とngspice 47で係数が異なり、単位と互換方針の確認が必要。 | `bsim4-mobility346/proposal.md`、`bsim4-gate-tunnel/proposal.md` |
| 可変刻み・BSIM4の残差検査 | 精度と計算時間の両方を評価して既定の最大刻みを決める。BSIM4の追加高速化候補は測定差が小さく、採否は保留。 | `transient-settings/maximum-step-proposal.md`、`kcl-bsim4/proposal.md` |
| 公開文書 | 日英のREADME、KNOWN_ISSUES、TODO、過渡解析などの更新案がある。並行して反映された記述と突き合わせてレビューする。 | `final-review/documentation.patch`、`finfet-reverse/pending-documentation-sections.md` |

日中の個別コミット・測定条件・その他の境界条件の提案は `build/away-20261217/STATUS.md`、20:24時点の一覧は同ディレクトリの `FINAL.md`、最終コミットの検証ログは `final-review/local-ci-history.log` にある。プロジェクト全体の開発項目は [TODO](TODO.ja.md)、既存試験や公開文書の変更手順は [開発規則](AGENTS.md) に従う。
