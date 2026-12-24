---
name: finish-task
description: Wrap up a RASM change before calling it done. Verify it, format it, find docs that no longer match the code, update code_review.md / development_plan.md / architecture.md in the project's own style, and draft a commit message with review IDs. Use at the end of any engine, renderer, shader or build change, when fixing a code_review.md item, or when the user says "finish", "wrap up" or "ready to commit".
---

# Finish task

## 1. Verify

- Rendering, RHI, shader or engine change → `verify-change` skill (`run` against the baseline taken at the start). For barrier or pass changes add `--sync`.
- GPU struct change → walk the `gpu-struct-sync` checklist once more.
- CPU-only change → `ctest --preset x64-debug` is enough (`macOS` on a Mac).
- Renderer, RHI or shader change → `python tools/perf_compare.py` (`--on metal` on a Mac) on the committed branch, with its table for the PR body (development plan, "Rules for every PR").
- Performance claim → a before/after `compare` from the `tracy-profile` skill. Mention run-to-run noise.

## 2. Format

`clang-format -i` every changed `.cpp` (list: `git status --short`, `git diff --name-only main`).
Headers are skipped by the formatter, so check new header lines by eye: inside the `// clang-format off` guard, hand-aligned columns,
`&`/`*` on the type, no doc comments.

## 3. Find stale docs

```sh
python .claude/skills/finish-task/scripts/doccheck.py [--base main]
```

| Section | Means | Action |
|---|---|---|
| 1. changed files | everything this branch touched | input for steps 2 and 4 |
| 2. broken code links | `[x](../src/a.cpp#L10)` to a missing file or past the end | fix links this change broke |
| 2b. links into edited files | open-entry links whose target file this change edited | open each one and check the lines still show what the text describes. Line shifts are invisible otherwise. |
| 3. missing paths | backticked `src/...` paths that don't exist | fix |
| 4. removed names | names this change deleted that docs still mention | update the doc, or leave it if it's history |
| 5. review IDs | IDs in the branch's commits or diff, with review and plan status | make both docs agree with what was done |

"(historical)" lines sit in Fixed/Resolved review entries or done plan items. They describe the
old code on purpose, so leave them. Problems that existed before this change: tell the user,
don't silently fix them in an unrelated change.

## 4. Update the docs (house style)

Get the date with `date +%F`. Never guess it.

**`docs/code_review.md`**
- Fixed: right after the bold title add `*Fixed YYYY-MM-DD:* <what the code does now>. The original finding follows.` and keep the original text.
- Partly: `*Partly fixed YYYY-MM-DD:* <what is done>. Still open: <what is not>.` Other markers in use: `*Mostly fixed*`, `*Resolved*`, `*Worked around YYYY-MM-DD; root cause unknown:*`, `*Extended YYYY-MM-DD:*`.
- New finding: the next free ID of its kind, never one that `docs/log/code_review_2026.md` holds (`B` bug, `D` design, `P` performance, `C` code health). Bugs go under "RASM's own", "Seen, not understood yet" or "In Dawn, worked around", other kinds under their topic. Bold one-sentence title, then the evidence with a link to the file, `[file.cpp](../src/dir/file.cpp)`, and the function's name, with no line numbers (they move), the fix direction, then `*Confirmed.*` or `*Likely.*`.

**`docs/development_plan.md`**
- Done item: `- [x] ... (`ID`, done YYYY-MM-DD).`
- Part of an open item done: keep `- [ ]` and add `(done YYYY-MM-DD)` after the finished part.
- New work found: add an item to a phase only if the user agrees. Otherwise it goes to "Open work outside the phases", with its review ID.

**`docs/architecture.md`**: describes how the engine works *today*, in present tense, with no history. Update the sections whose behavior changed (frame loop, uploads, struct contract sizes, materials, limits, Tracy zones).

**HTML docs (`docs/guides/`, `docs/api/`)**: run the `sync-docs` skill. It lists the pages that describe the
files this change touched, and its `check` must pass. Every change to engine code, shaders, examples or the
public API goes through it, so the HTML docs never fall behind `main`. A change that adds a new concept,
algorithm or technique also gets a new concept guide (see `sync-docs`); write it without waiting to be asked, and
name it in the report.

**`CLAUDE.md`, `docs/coding_style.md`**: only when a rule or workflow changed.

**Skills** that quote engine facts: `frame-debug` (SceneData offsets, resource names), `tracy-profile` (zone list), `gpu-struct-sync` (places, `B23`/`C11`/`C12` notes), `verify-change` (GFXR filter).

## 5. Commit message (draft only, commit when the user asks)

Style from `git log`: `type: summary` in lowercase, types `feat`, `fix`, `refactor`, `perf`, `docs`. Name the review IDs:

```
fix: run the struct check in every build (B23)

<what and why, 1-3 lines>

Co-Authored-By: ...   (the attribution line from the system reminder)
```

PRs are squash-merged with the branch commits listed in the body, so one commit per logical step is fine.

## 6. Report to the user

- what changed (files, behavior),
- verification results (verdicts, image same/DIFF, validation counts),
- docs updated, with IDs, and the new guide (or why none was needed),
- problems found that already existed before this change,
- the drafted commit message.
