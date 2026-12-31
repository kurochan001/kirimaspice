# Contributing to kirimaspice

[日本語](CONTRIBUTING.ja.md) · This English text is the main version; the Japanese version follows it, and where they differ, this text holds.

Thank you for your interest. kirimaspice is in early development; the
README gives the status and [KNOWN_ISSUES.md](KNOWN_ISSUES.md) the known
problems.

## What we accept for now

For now, kirimaspice accepts **issues and specification proposals only**.
Pull requests are not accepted; collaborators push to `main`. When the
project starts accepting more, this file and the README will say so.

We accept:

- **Bug reports**: a netlist (as small as you can make it), the command
  you ran, what you expected and why (the model's specification, an
  analytic solution, or the result and version of an
  [open-source simulator approved for that use](docs/OPEN_SOURCE_TOOLS.md)), and what you got.
- **Reports of wrong expected values** in tests, with the grounds.
- **Feature requests**: a device model, an analysis or a netlist feature to
  support.
- **Specification proposals**: changes or additions to the documents under
  `docs/spec/`.

In issues, do not paste text or figures from standards, papers, manuals or
code written by others, and do not include confidential information from
your employer, such as foundry model parameters. Cite section numbers,
describe things in your own words, and write your own minimal netlists.

Do not include the output, logs, waveforms or diagnostics of commercial
simulators, including anonymized excerpts or summaries. Do not run
commercial simulators for a report or ask others to do so.

## Use of AI tools

AI tools are welcome, and most of kirimaspice's code is AI-generated. If an
AI tool helped with a commit, say so with an `Assisted-by` trailer:

```text
Assisted-by: <tool>:<model and version>
```

Do not use `Co-authored-by` for AI tools. You remain responsible for every
line you submit: review it, test it, and be ready to explain it. See
[docs/spec/AI_POLICY.md](docs/spec/AI_POLICY.md).

## Changing expected results

Test expectations are the project's definition of correct behaviour, so
they are protected:

- A change that modifies, removes or loosens an existing expectation, that
  deletes or renames a test, or that adds a test to
  `tests/known_failures.txt` must be its own commit, separate from
  implementation changes under `src/`. Explain the reason and the grounds
  in the commit message.
- Adding new tests and their expectations in the same commit as the
  implementation is fine. Reviewers check where the expectation comes from.

## Building and testing

The default build needs CMake 3.30 or later and a compiler with C++26 mode
(such as GCC 14 or later). For C++23 use CMake 3.25 or later and
`-DCMAKE_CXX_STANDARD=23`. Both builds use Ninja and Git. SuiteSparse (KLU) is taken
from the system and Python 3.12 or later is needed for the tests. See the README for the commands. Before pushing, run:

```sh
python3 tools/local_ci.py
```

It configures, builds and tests in `build/`, compares the failures with
`tests/known_failures.txt`, and runs `tools/check_banned.py` and
`tools/check_spdx.py`. Attach its summary when you report a change.
[DEVELOPMENT](docs/DEVELOPMENT.md) describes the tests, CI and the steps
to add a device model, and [ARCHITECTURE](docs/ARCHITECTURE.md) the code.

## Code

- Each file of the project's own code starts with two comment lines, the
  copyright line and the SPDX line; `python3 tools/check_spdx.py --add`
  writes them.
- Format with the repository's `.clang-format`.
- Follow [CLAUDE.md](CLAUDE.md), which binds people as well as agents:
  device equations are written once, fixes state the rule they restore,
  and nothing in the simulator knows about the tests.

## Commits

- One commit per purpose. Messages in English, the first line at most 72
  characters.
- The author email is your GitHub noreply address.
- Do not add `Signed-off-by`: the project does not use the DCO.

The trailers a commit may carry ([AI_POLICY](docs/spec/AI_POLICY.md#record-of-human-contributions)):

| Trailer | When |
| --- | --- |
| `Assisted-by: <tool>:<model and version>` | an AI tool helped with the commit |
| `Approved-by: <name> <noreply address>` | the commit records a person's approval of a specification or of an expected value |
| `Reviewed-by: <name> <noreply address>` | a person read the commit, made with AI, before it was pushed |
| `Co-authored-by`, `Signed-off-by` | never: not for AI tools, and the project does not use the DCO |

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
