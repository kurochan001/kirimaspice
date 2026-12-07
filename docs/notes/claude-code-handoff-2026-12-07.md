# Handoff of 2026-12-07

[日本語](claude-code-handoff-2026-12-07.ja.md) · This English text is the main version; the Japanese version follows it, and where they differ, this text holds.

Written on 2026-12-07 at the maintainer's request, at commit `1c614ff`, by a Claude Opus 5.5 session in a cloud workspace that built nothing. It follows a review of the public repositories of the kirimasim series, for which the maintainer chose the recommended direction ("おすすめで") and asked for the changes to be pushed. [CLAUDE.md](../../CLAUDE.md) holds over this note.

## What this session changed

- The README has a table of the kirimasim series, which links every repository of the series and kirimasim's [Revisions run together](https://github.com/kurochan001/kirimasim/blob/main/docs/COMPATIBILITY.md).
- This note, linked from the [documentation guide](../README.md).
- `tools/check_spdx.py` and `tools/check_banned.py` (without the private list of names) were run. `tools/local_ci.py` was not run: it builds with SuiteSparse, which the workspace did not have, and no code changed.

## What is left

- K1: kirimaspice has made no release, so kirimasim-ams and kirimasim's compatibility table can name it only by commit (kirimasim-ams pins `60c52d5b` in CI). Prepare a proposal for a first release, 0.1.0: what it must pass, `KNOWN_ISSUES.md` as it stands, a `CHANGELOG.md` with its Japanese version, and whether release archives are made, as kirimasim's [handoff of 2026-12-07](https://github.com/kurochan001/kirimasim/blob/main/docs/notes/claude-code-handoff-2026-12-07.md) proposes for kirimasim. Stop after the proposal: the release and its tag are the maintainer's decision.
- K2: after a release, kirimasim-ams moves its pin to the tag and kirimasim's compatibility table names it.
