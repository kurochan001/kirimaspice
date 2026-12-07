# 2026-12-07 のハンドオフ

[English](claude-code-handoff-2026-12-07.md) · 英語版が正本で、これはその日本語版です。食い違ったときは英語版に従います。

2026-12-07 に保守者の依頼で、コミット `1c614ff` の時点で、何もビルドしていないクラウドの作業環境の Claude Opus 5.5 のセッションが書きました。kirimasim シリーズの公開リポジトリのレビューを受けたもので、保守者はおすすめの方針を選び（「おすすめで」）、変更のプッシュを依頼しました。[CLAUDE.md](../../CLAUDE.ja.md) がこのノートより優先します。

## このセッションが変えたこと

- README に kirimasim シリーズの表を足しました。シリーズのすべてのリポジトリと、kirimasim の[一緒に動かした版](https://github.com/kurochan001/kirimasim/blob/main/docs/COMPATIBILITY.ja.md)へリンクします。
- このノートを足し、[文書の案内](../README.ja.md)からリンクしました。
- `tools/check_spdx.py` と `tools/check_banned.py`（非公開の名前の一覧なし）を実行しました。`tools/local_ci.py` は実行していません。作業環境に無い SuiteSparse でビルドするもので、コードも変えていないためです。

## 残っていること

- K1：kirimaspice はまだリリースしていないので、kirimasim-ams と kirimasim の互換表はコミットでしか示せません（kirimasim-ams は CI で `60c52d5b` に固定）。最初のリリース 0.1.0 の提案を用意します。通すべきもの、現状の `KNOWN_ISSUES.md`、`CHANGELOG.md` とその日本語版、それに kirimasim の [2026-12-07 のハンドオフ](https://github.com/kurochan001/kirimasim/blob/main/docs/notes/claude-code-handoff-2026-12-07.ja.md)が kirimasim に提案しているようにリリースのアーカイブを作るかどうかです。提案を書いたら止まります。リリースとそのタグは保守者が決めます。
- K2：リリースの後、kirimasim-ams は固定をそのタグに移し、kirimasim の互換表もそれを示します。
