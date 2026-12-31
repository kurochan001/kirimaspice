# AGENTS.md: rules for coding agents working on kirimaspice

[日本語](AGENTS.ja.md) · This English text is the main version; the Japanese version follows it, and where they differ, this text holds.

This file only points to the rules and says how they apply to a tool other
than Claude Code. It does not restate them, so that it cannot drift away
from them.

## Where the rules are

Read these two before changing anything. They are the sources of truth:
where this file differs from them, they hold.

- [CLAUDE.md](CLAUDE.md): the working rules. Its title names Claude Code,
  but they bind every coding agent: layout, build and test commands, where
  meaning is decided, expected values, and what must not go in the public
  repository.
- [docs/spec/AI_POLICY.md](docs/spec/AI_POLICY.md): what humans decide, how
  commits are marked, and the clean room.

For the present state of the project, read [README.md](README.md) and
[KNOWN_ISSUES.md](KNOWN_ISSUES.md).

## Marking commits

- Add the trailer `Assisted-by: <tool>:<model and version>`, with the name
  of the tool that did the work. Where CLAUDE.md writes `Claude Code` in
  this trailer, write your own tool's name.
- Do not add `Co-Authored-By` or `Signed-off-by`.
- Add `Approved-by` or `Reviewed-by` only to a commit that a person has
  explicitly approved or read. Never infer them.

## What to ask a person first

Show the proposal and its diff, and wait, before changing any of these:
the specifications in `docs/spec/`, existing expected values,
`tests/known_failures.txt`, published text, CI policy, dependencies, or the
tools to install.

Push only when a person says so, after running `python3 tools/local_ci.py`,
and report its summary.

Do not post to another project's issues or pull requests without a
person's go.

## AI assistance and verification evidence

Follow the [AI policy](AI_POLICY.md). Record AI assistance with `Assisted-by: <tool>:<model and version>`. Do not credit AI as a co-author. Separate changes to existing test expectations from implementation.

### Use of commercial simulators and other commercial EDA tools

Commercial software licenses may restrict reverse engineering, use of a product to develop competing products, and publication of comparisons and evaluation results.

To avoid license violations, keep development independent and make verification reproducible, this project prohibits the following activities regardless of the license terms of any individual product.

- Running commercial simulators or other commercial electronic design automation (EDA) tools for the purpose of development, investigation, comparison, or verification within this project
- Comparing behavior, performance or results with those of these products
- Reverse engineering these products or investigating how they work internally
- Asking a third party to perform any of the above activities
- Using or posting output or diagnostics from these products

This prohibition also covers third-party results, anonymized excerpts and summaries. Sharing this material through file attachments or external links is also prohibited.

Base implementation and verification on published standards and specifications, minimal examples you create to reproduce the behavior, analytical solutions, independent reference models and [open-source tools approved by the project](docs/OPEN_SOURCE_TOOLS.md).

When reporting a problem, cite the relevant clause or specification section and provide your own minimal example.
