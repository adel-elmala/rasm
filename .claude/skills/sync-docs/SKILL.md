---
name: sync-docs
description: Keep RASM's HTML docs (docs/index.html, the visual guides in docs/guides/, the API reference in docs/api/) in sync with the code on main. Finds the pages a code change made stale, checks names/paths/links/API coverage, updates the pages in their visual style, and moves the sync stamp. Use after any change to include/, src/, shaders/, examples/ or cmake/ (finish-task runs it), when the docs stamp is behind main, when adding a guide or an API page, or when the user says "sync docs" / "update the guides".
---

# Sync docs

The HTML docs must describe the code on `main`. `docs/assets/sync.js` holds the stamp: the commit on `main` whose
code the pages describe (shown at the bottom of every page). Each page lists the files it describes in
`<meta name="rasm-sources" content="...">`.

```sh
python .claude/skills/sync-docs/scripts/docsync.py status [--target main]   # what changed, which pages
python .claude/skills/sync-docs/scripts/docsync.py check                    # names, paths, links, API coverage
python .claude/skills/sync-docs/scripts/docsync.py labs [page]              # run the interactive pictures in Chrome
python .claude/skills/sync-docs/scripts/docsync.py stamp [--rev main]       # docs now match --rev (a main commit)
```

| Where | Find stale pages | Stamp |
|---|---|---|
| Feature branch (from `finish-task`) | `status`: the working tree, uncommitted changes included | no: update the pages in the feature's change |
| `main` (session start, after a merge) | `status --target main` | `stamp --rev main`, committed as `docs: ...` |

## 1. Find what is stale

- **On a feature branch** (normal case, from `finish-task`): run `status` with no `--target`. It diffs the stamp
  against the working tree, so it lists your uncommitted and committed changes (and anything main changed since
  the last sync).
- **On main**: run `status --target main`. Pages a merged branch already updated only need a quick look.
- If the stamp commit is missing from the clone, review every page.

`status` prints, for each changed file, the pages that list it. Files under "no page lists" are either a new topic
(add it to the closest page's `rasm-sources`, or write a new guide) or something no page needs (tests, cmake
helpers): say which.

## 2. Update each stale page

Read the diff of each changed source (`git diff <stamp> <target> -- <file>`) and the page. Then:

- Fix every sentence, table, number and **diagram** that no longer matches. Diagrams are the main content: a
  renamed buffer, a new step or a new pointer must appear in the SVG too, not only in the text.
- New behaviour gets a picture, not a paragraph: extend the existing diagram or add one.
- New public function, type or constant → its `.api` block on the right API page (signature copied from the
  header), and its row in the `engine.html` index table if it is an `Engine` method.
- A removed name must disappear from every page (`check` finds them).
- A new concept, algorithm or technique in the change (one a contributor would need explained to follow the
  code) gets its own concept guide, written in the same change without asking. Only a small variation of a topic a
  guide already covers extends that guide instead. Add the page to `SECTIONS` in `docs/assets/site.js` (the only
  list of pages), add a row to the "Find a guide by topic" table in `docs/guides/index.html` (a new API page: a card and
  a row in the API part of `docs/index.html`), and link to it from the API entries and guides that mention it.
- Keep `docs/architecture.md` in step through `finish-task`; this skill owns the HTML pages only.

### House style (keep every page consistent)

- Copy the structure of an existing page (`docs/guides/shadow-mapping.html` for guides, any `docs/api/` page for
  the reference): same `<head>`, shared arrowhead `<defs>`, `layout`/`sidebar`/`main`, eyebrow, `h1`, `lead`.
- Two kinds of guide. **Concept guides** (Foundations, GPU data, Drawing, Culling and the frame) explain one idea
  each, like a textbook: the problem, how it works, the math, variants, pitfalls, a worked example, with no RASM
  names. Their last section, `<h2 id="in-rasm">`, ties back to the code: a diagram of what RASM does, a
  short table of what it chose, a code map, the rules to keep, further reading. A code change
  usually only touches that section. **Engine tour** pages (`big-picture`, `frame-loop`, `gpu-scene`) are about
  RASM itself and link to the concept guides instead of explaining concepts again.
- **The bar.** A new concept guide meets all of it; an old one gets there page by page (track G of
  `docs/development_plan.md`). A page that does has `bar: true` in `SECTIONS`, and `check` then tests 1, 3, 4 and 6:
  1. `div.before` under the lead: the question it answers, and links to what to read first.
  2. A picture before each rule or formula.
  3. A worked example with real numbers (`<h2 id="example">`), the same as a lab's start values.
  4. A lab with a task (`lab.task`): a state to reach, not only a picture to look at.
  5. What goes wrong: a `.vcard.bad` with a small picture for each mistake, its cause and its fix.
  6. Three questions with hidden answers (`details.quiz`) that need the idea, not a sentence of the page.
  7. Facts checked against the code and a primary source, with links in "Further reading".
  8. No project history, and a short "In RASM": the diagram, what RASM chose, the code map, the rules.
- One idea per guide. A new technique gets its own concept guide, not a new section in a neighbour's page.
- Visual first; short, plain sentences (the main reader's English is a second language). Present tense, today's
  code only, no history. Known issues by ID from `docs/code_review.md`. Read `visuals.md` (next to this file)
  before writing or changing a guide: it says which block fits which content (picture cards, wrong/right pairs,
  flows, steppers, stat tiles, pitfalls) and how to draw the SVGs. `docs/guides/shadow-mapping.html` is the model.
- An idea with a parameter gets a **lab**, an interactive picture (`figure.lab`, built by `docs/assets/lab.js`
  from the page's own `docs/assets/labs/<page>.js`). `visuals.md` has the helpers and the rules. A code change
  that changes a number or a rule a lab computes must change the lab's script too.
- Only classes from `docs/assets/style.css`; no inline styles, no `<style>`/`<script>` inside SVGs, no libraries.
  Colors keep their meaning: `cpu` blue, `gpu` green, `mem` amber (buffers), `shader` purple.
- `site.js` builds the sidebar, the "On this page" list (from the page's `<h2>`s), the figure numbers, the
  zoom and copy buttons and the home page catalog. A page writes none of that by hand. Give each `<h2>` an
  `id` and a `<span class="n">` number. A new page's entry in `SECTIONS` has a one-line `blurb`.
- Code blocks are `<pre><code>` (signatures `<pre class="sig">`), plain escaped text with no markup inside;
  `site.js` highlights them. Format code like RASM code: snippets like the examples' `.cpp` code, i.e. unchanged
  by `clang-format` with the repo's `.clang-format` (`check` runs it: Allman braces, `&`/`*` on the name, and
  `addPass(` with the name and each lambda on their own lines as in `examples/01_render_graph`); signatures like
  the headers they are copied from (`&`/`*` on the type). C++/Slang is the default and CMake/shell are detected; mark output, logs or
  math with `<code class="lang-text">` (or force a language with `lang-cmake`, `lang-shell`, `lang-slang`).
- Every identifier in inline `<code>` must exist in the code; never invent names or numbers. In running text,
  example values that are not repo names (an asset path, a user's file name) go in `<samp>`, which `check` does not
  test. Inside a code block they stay plain text: `check` does not test names there, and `site.js` would drop the tag.

## 3. Check

```sh
python .claude/skills/sync-docs/scripts/docsync.py check
```

Fix everything it reports. If the page has labs, run `docsync.py labs <page>` too. Then screenshot each page you edited and read the image; fix text that overflows
its box or crosses an arrow:

```sh
"/c/Program Files/Google/Chrome/Application/chrome.exe" --headless=new --disable-gpu --hide-scrollbars \
  --window-size=1000,4000 --screenshot="<scratchpad>/page.png" "file:///E:/projects/rasm/docs/guides/page.html"
```

Use a smaller window (900x1600) to see diagram details; the image is shown downscaled. On macOS use
`/Applications/Google Chrome.app/Contents/MacOS/Google Chrome` with the same flags.

## 4. Stamp

Only on `main`, and only when every page in the `status --target main` list was reviewed and `check` passes:
`stamp --rev main`. Commit `docs/assets/sync.js` (with any page fixes) as `docs: ...`.

Never stamp on a branch: `stamp` refuses a commit that is not on `main`, because a squash merge drops branch
commits from the history. On a branch, the page updates go in the feature's own change, and the stamp moves after
the merge.

## 5. Report

Pages updated (what changed in each), new pages or API blocks, files no page covers, and the new stamp.
