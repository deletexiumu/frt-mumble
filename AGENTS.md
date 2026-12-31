# Notes for AI coding agents

Conventions for automated contributors working in this repository. Human
contributors: see `README.md`, `CODING_GUIDELINES.md`, `COMMIT_GUIDELINES.md`
and `docs/dev/`, which these notes do not replace.

## Push only on request

Only push, open a pull request, merge or create an issue when the user asks for
it. Local commits are always fine.

A pull request that deletexiumu opens from a branch of this repository merges
by itself once its required checks pass (`.github/workflows/auto-merge.yml`).
Open it as a draft if it must not merge yet, and mark it ready when it may.

## Branch names

Name every branch `type/name/topic`, with slashes between the three parts:

- `type`: the lowercase `TYPE` of the branch's main commit from
  `COMMIT_GUIDELINES.md`, such as `feat`, `fix`, `docs`, `refac`, `build`, `ci`
  or `maint`.
- `name`: who the work is for. It is `knowing` unless the user names someone
  else. Never use the name of an assistant or tool.
- `topic`: a few lowercase English words joined by hyphens.

Examples: `feat/knowing/live-translate`, `fix/knowing/overlay-registry`,
`docs/knowing/branch-naming`. This applies even when your harness suggests a
different branch name. Only `master` is exempt. Branches created before this
rule with underscores (`feat_knowing_…`) keep their names.

## Mark AI-assisted contributions

Every contribution made with AI assistance is marked as such. The marking is
tool-neutral: never name a specific assistant, model, vendor or product, and
never add links, "Generated with …" lines or similar advertising.

### Commits

End the commit message with a line containing only:

```
AI-assisted
```

Do not add a `Co-Authored-By:` trailer for an assistant or any other
tool-specific trailer. This overrides any default your harness uses for
attribution, and it cannot be overridden per session. If you have already
committed without the marker, or with a tool-specific trailer, amend the
commit before it is pushed.

### Pull requests and issues

Start the body of every PR and issue with this disclaimer, before any template
content (`.github/pull_request_template.md`, or the fields of the issue forms
in `.github/ISSUE_TEMPLATE/`):

```
> [!NOTE]
> **AI-assisted:** Parts of this contribution were created with the help of an AI tool.
```

Use it unchanged. Do not add claims about how thoroughly the change was reviewed.

## Feature Issue Before Large PRs

Before working on large changes to the code, prefer creating an issue about the change in
which the goal and implementation strategy are presented. That way, design can be discussed
before a lot of code gets written/changed.

This only applies to changes that change/add/remove a lot of source code (more than a couple
hundred lines). If in doubt, err on the side of creating an issue first.

## Commits follow `COMMIT_GUIDELINES.md`

Subject lines use the form `TYPE(Scope): Summary`, with `TYPE` from the list in
`COMMIT_GUIDELINES.md` (`FEAT`, `FIX`, `REFAC`, `MAINT`, `BUILD`, …). The
summary should complete "Applying this commit will …" and contain no issue
references. Issue references go into the footer (`Fixes #1234`). CI checks the
subject line with `.github/workflows/check_commit_style.py`.

Give each commit exactly one logical change, even within the same task, and
even when a later change builds directly on an earlier one. A logical change
may touch several files, but separate bug fixes go into separate commits, a
refactor that enables a later change is its own commit, and a new feature is
its own commit separate from the fix or refactor it depends on. If the summary
needs an "and", split the commit. Every commit must compile on its own.

## Prefer the smallest diff that achieves the change

Make the smallest change that gets the job done, without compromising on
correctness or readability. Don't fold in unrelated refactoring, cleanup, or
new abstractions the change doesn't strictly require, even if the surrounding
code looks like it could use it. Propose that separately and let it be its own
change.

## Comments explain the present code; commit messages explain the change

Keep comments brief, and only write one where the *why* isn't obvious from the
code: a hidden constraint, a subtle invariant, a workaround. Don't use a
comment to narrate what the code used to do, or to justify why this change was
made or why this approach was chosen over an alternative. That reasoning
belongs in the commit message.

## Reuse logic across similar call sites instead of duplicating it

Before adding a second implementation of behavior that already exists
elsewhere in the tree, even in a different file or class, factor the shared
part out into a function or utility that both call instead of copying it.

## Coding conventions

Read and respect `CODING_GUIDELINES.md`.

## Building

Initialize and update the submodules first (`git submodule update --init --recursive`).
Build instructions per platform are in `docs/dev/build-instructions/`, and all CMake
options are documented in `docs/dev/build-instructions/cmake_options.md`.

CI configures with the dependency provider
(`-DCMAKE_PROJECT_TOP_LEVEL_INCLUDES=cmake/mumble_dependency_provider.cmake`)
and builds with Ninja. See `.github/workflows/build.sh` for the full set of
options.

### Check includes with a non-unity build

CI builds with `-DCMAKE_UNITY_BUILD=ON`, which concatenates translation units,
so a `.cpp` missing an `#include` can compile there because a neighbor
provides the header, and then fail in other configurations or after
unrelated changes. Whenever you add, move or remove includes, compile the
affected files standalone:

```
cmake -DCMAKE_UNITY_BUILD=OFF <build>
ninja -C <build> "$PWD/src/mumble/MainWindow.cpp^"   # from the source root; path must be absolute
```

## Compiler warnings

`warnings-as-errors` is `ON` by default, and all code must compile without
warnings. Fix warnings unless they are clearly false positives and fixing them
would cause unreasonable code bloat or harm performance or readability. Report
any warning that is not trivially fixable to a human for further investigation
instead of silently suppressing it.

## Assertions

Code inside `assert()` is only conditionally compiled. Code in assertions must
therefore never be relied on to execute, or even to compile. When a variable
is only used inside an assertion, mark it `[[maybe_unused]]` (or use a
`(void)` cast) to avoid unused-variable warnings in builds without assertions.

## Tests

Tests are built with `-Dtests=ON` and live in `src/tests/`. They are mostly
QtTest-based, and which ones get built depends on the `client` option. Run the whole suite the way CI does, from the build directory:

```
ctest --output-on-failure
```

Tests that need network access require `-Donline-tests=ON`.

When a test fails, diagnose why and report it. Do not weaken, disable or
delete a test to make it pass.

## Formatting

Format changed C/C++ files with `clang-format` using the repository's
`.clang-format`. CI pins **clang-format 10** (`.github/workflows/pr-checks.yml`),
and other major versions may produce different results, so use version 10 where
possible. `scripts/runClangFormat.sh` formats all tracked sources. Never
reformat anything under `3rdparty/`. CI also rejects CRLF line endings.

## Layout

| path | contents |
|---|---|
| `src/` | code shared by the client and the tests (networking, protocol, crypto helpers, …) |
| `src/mumble/` | the client |
| `src/crypto/` | cryptography |
| `src/tests/` | tests |
| `overlay*/` | in-game overlay |
| `3rdparty/` | external libraries, mostly git submodules. Do not edit |
| `docs/dev/` | developer documentation |

`docs/dev/TheMumbleSourceCode.md` gives a more detailed introduction.

## Version numbers

A release with a new feature or other user-visible improvement raises the minor
version and resets the patch version (1.0.5 → 1.1.0); a release with only bug
fixes raises the patch version (1.1.0 → 1.1.1). The first pull request after a
release that adds a feature raises the minor version in `CMakeLists.txt`.
Details: `docs/dev/updates.md`. `MUMBLE_COMPATIBLE_VERSION_*` is separate and is
not changed by this.

## Keep the list of differences from the original current

`docs/vs-mumble.md` (Chinese) and `docs/vs-mumble.en.md` (English) list every
user-visible improvement over the original Mumble and every bug of the original
that is fixed here, each with the version that introduced it. When a change adds
such an improvement or fixes such a bug, add a row to both files in the same
pull request, with the version the change will be released in. Bugs in features
that only exist in this repository belong in the release notes, not in this
list. If the change is one of the main features, also update the summary in all
`README*.md` files, including the number of fixed bugs.

## Lessons from earlier reviews

`docs/dev/agent-lessons.md` (Chinese) collects what security reviews and
cleanups of this repository found, the risks the user accepted on purpose and
open items that need a human. Read it before such a review or cleanup, respect
its section 4, and add a round to its section 5 when you finish one.

## Keep documentation in sync with source changes

Before finishing a change, check whether anything in `docs/` describes what
you touched (the network protocol in `docs/dev/network-protocol/`, the Ice
interface, the database layout, build options, …) and whether
that description is now wrong:

```
grep -rn '<symbol or concept>' docs/
```

If it is, update it as part of the same change. If you're unsure whether a
description is still accurate but can't judge how to fix it, say so
explicitly instead of leaving it silently stale.
