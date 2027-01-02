# RASM Development Plan

What RASM builds next. IDs such as `B26` and `D44` refer to the [code review](code_review.md), which holds the details of every open finding. How the engine works today is in [architecture.md](architecture.md). The first plan (phases 0 to 6, October to December 2026, all done) is kept as a [log](log/development_plan_2026.md).

## Where RASM stands (2026-12-24)

| Part | State |
|---|---|
| Renderer | GPU-driven scene, render graph, PBR and IBL, shadows, clustered lights, TAA, bloom, particles, decals, animation |
| Maps and visualization | Double-precision world, terrain, vectors, labels, picking, streamed point clouds, glyphs, export at any size |
| Embedding | `Engine` or `Renderer` alone, several windows and views, headless, a stable C API |
| Backends | Vulkan, Direct3D 12, Metal 4 and WebGPU (Dawn, on Windows and macOS) run every example and every image test |
| Tested on | Windows with an NVIDIA GPU, macOS on Apple silicon, and software GPUs in CI. **Linux only in CI, and never on AMD or Intel GPUs** |
| Released | 0.3.0 (2026-12-28), with the viewer and the browser version. 0.2.0 (2026-12-25) had all four backends. 0.1.0 (2026-12-02) had Vulkan only |

## The target

The first plan built the engine. This one gets it used. Three goals, side by side:

| Goal | What it means here |
|---|---|
| **Users** | Someone new can try RASM in a minute, install it in an hour, and trust the release |
| **Learning** | The guides are the best place to learn how a modern renderer works: exact, detailed, easy to read, with pictures and labs that react |
| **A product** | One real application, built on RASM's public API only, that people use for their own data |

**Audiences.** Point clouds and maps come first, because few engines do them well in a browser and RASM has the hard parts already. Indie games and CAD follow, each with a phase of its own.

```
 7 Release 0.2 ──► 8 In the browser ──► 9 The viewer ──► 10 Benchmarks ──► 11 Games ──► 12 CAD
   (try it)          (a link)            (maps, points)   (other engines)   (images)     (sections, edges)
 ──────────────────────────────── G  Better guides, a part in every phase ────────────────────────────────►
```

Phases are numbered on from the first plan's, so "phase 6" in code comments still means the old one. An item is in one place only: in a phase, or in the open work after them.

**Not in this plan:** ray tracing, a fifth backend, and an editor.

### What can be checked where

The owner has one machine, a Mac (Apple M4 Pro). Items carry a mark when that is not enough:

| Mark | Meaning |
|---|---|
| (none) | Built and checked on the Mac: Metal, Vulkan (through KosmicKrisp; RASM does not start on MoltenVK, `D89`), and WebGPU (Dawn on Metal) |
| **[CI]** | Checked in CI only, on software GPUs: Linux, Windows, D3D12 on WARP |
| **[hardware]** | Needs a machine the owner does not have: a Windows PC, or an NVIDIA, AMD or Intel GPU. It waits for a tester and blocks no phase |

A mark belongs to the part it stands behind, not to the whole item. "All four backends" in an exit criterion means Metal, Vulkan and WebGPU on the Mac, and D3D12 on WARP in CI. An item with sub-items is done one sub-item, one PR, at a time.

## Phase 7: Release 0.2

**Goal:** a stranger can install RASM on Windows, macOS or Linux, and the first model they load looks right.

- [x] A speed check that works on the Mac, first, because every later PR needs it: `perf_compare.py --on metal` compares revisions on Metal, and judges the CPU by its instructions per frame, which do not depend on the core macOS picks (`P52`). The Mac's baseline is in the [build guide](build_guide.md#on-a-mac).
- [x] glTF import:
  - [x] Flat normals where a primitive has none (`B26`), and normals of morphed primitives without any (`B32`).
  - [x] Wrap and filter modes of samplers (`B29`), and a normal map under a rotated texture transform (`D26`).
  - [x] 16-bit images (`D36`).
- [x] Small API bugs: `getMaterial`'s reference (`B31`), a point pick's stale flag (`B37`), a failed render graph's repeated error (`B28`), an export over the allocation limit (`B54`).
- [x] Starting on more machines: the swapchain format check (`B27`), and no unused device feature that keeps a GPU out (`C13`).
- [x] A font file's table directory is checked before the font is parsed (`B34`).
- [x] Linux: a preset, a CI job, and the image tests on lavapipe. **[CI]**
- [x] A present mode in the config, so vsync can be turned off, with FIFO as the default (`B21`). D3D12 and Dawn on Windows: **[CI]**. The crash behind `B21` was seen only with NVIDIA's overlay on, and its cause is not known: the docs say so until someone can test again **[hardware]**.
- [x] Tracy off in a shipped build (first part of `D16`): the CMake option `RASM_TRACY`, on only in the presets.
- [x] A test report anyone can send: one script (`tools/test_report.py`) that runs every example headless and packs images, messages and GPU facts, and the platform report form takes its file. This is how RASM reaches AMD, Intel and Linux desktops.
- [x] Prebuilt examples for the release page, so RASM can be tried without a build: `tools/package_examples.py`, and a workflow that makes the macOS and Windows zips **[CI]**. They go up with release 0.2.0.
- [x] A vcpkg port in a registry of RASM's own, this repository: `ports/rasm`, checked on the three systems by `tools/check_port.py` **[CI]**. The official registry cannot take it yet, because RASM changes four other ports (Dawn, Dear ImGui, metal-cpp, tinygltf). `versions/`, which makes the repository a registry, comes with release 0.2.0, because the port needs the hash of the release's archive ([Making a release](build_guide.md#making-a-release)).
- [x] Release 0.2.0 with all four backends and upgrade notes, which say on which real GPUs each backend last ran.

**Done when:** CI is green on Windows, macOS and Linux; 0.2.0 is out; and a small project outside the repo builds against the port on all three systems (Windows and Linux in CI).

## Phase 8: In the browser

**Goal:** a link opens a RASM scene, with nothing to install. This is the riskiest phase, so it does only what a test needs, then the test, then a decision.

- [x] WebGPU on macOS: Dawn's Metal backend, a surface from a `CAMetalLayer`, and the image tests.
- [x] A faster first start on WebGPU, with no cache, as every visitor's first start in a browser: `02_gltf` on the Mac from 61 to 12 s (`P54`). Slang takes about half of the 12, which a WGSL shader pack saves (next item).
- [x] A WGSL shader pack, because a page cannot carry the Slang compiler (`D81`): the first start takes 4 s with it.
- [x] A build without the Vulkan backend (`RASM_VULKAN`).
- [x] A canvas as a window type, with the library built by Emscripten (the `web` preset).
- [x] **The test:** one simple scene through `rasm::renderer` and Emscripten, in Chrome and Safari. The owner's limits: at most 16.7 ms a frame for a simple scene at 1920 x 1080 on the owner's Mac, and at most 15 MB for the first download without 3D models. Run on 2026-12-26 on an M4 Pro, example 21, Chrome 159 and Safari 26.6.2:

  | | Chrome | Safari |
  |---|---|---|
  | Draws the scene | yes | yes, with Chrome's image, since `B57`, `B58` and `D76` are fixed (in the test it refused the shaders) |
  | A frame (limit 16.7 ms) | **2.0 ms**; 8.3 ms on the screen, its 120 Hz (24 ms before `P55`) | **5 ms** with TAA, 3 with no anti-aliasing; 57 with 4x MSAA, which Safari draws 20 times slower (`P56`) |
  | First download (limit 15 MB) | **2.7 MB** (JSPI) | **2.8 MB** (Asyncify) |

  | Question | Answer |
  |---|---|
  | Can the renderer wait for the GPU? | Yes. A frame pauses about three times (two waits for the GPU, one for the next frame) and the pauses cost nothing that shows. JSPI and Asyncify are equally fast in Chrome. Safari 26.6 has no JSPI, so a page for both browsers is built with Asyncify |
  | Do the worker threads run? | Not tried, and not needed: the page has none, so it works on a host without special headers, such as GitHub Pages |
  | Which limits and features do the browsers give? | Chrome: 48 sampled textures and tier 2, all RASM asks for. Safari: 44 sampled textures, which is enough, and no tier 2 (`D76`, fixed since: RASM no longer asks for it) |
  | How big is the download? | 2.2 MB of shaders and 0.44 MB of program with JSPI, 0.55 with Asyncify (brotli at its highest level) |
  | How fast is a frame, next to the Metal backend on the same Mac? | Chrome 2.0 ms, Dawn without a browser 1.7, RASM's Metal backend 1.4 |

- [x] **The decision** (2026-12-26): go on, Chrome first and then Safari.
- [x] A CI job that draws the page in headless Chrome and compares the frame with the native program's (`tools/web_test.py`). **[CI]**
- [x] Assets loaded from URLs in a page (`examples/40_web_model`): the page fetches them into the in-memory file system, and the `AssetLoader` loads them on the main thread, jobs for about 4 ms a frame, at least one.
- [x] Reads without a wait (`P43`): a buffer is mapped right after the submit that writes it. The CPU work of example 21 in Chrome went from 1.3 to 0.9 ms a frame.
- [x] A tile budget that counts textures (`D86`): their size is computed from the format, the extent, the mips, the cube faces and the samples.
- [x] Three live examples on the docs site: a glTF model, a map, a point cloud.
  - [x] The pages: examples 40, 24 and 28 with the visitor's mouse, 8.3 ms a frame in Chrome on the owner's Mac (its screen's 120 Hz), 15 for the point cloud, and `tools/web_site.py`, which puts them together.
  - [x] Published with the docs, and linked from the README: CI builds the site, draws its three pages in Chrome, and only then puts it online.
- [x] Safari:
  - [x] The shaders it refused: push constants (`B57`) and variables (`B58`), rewritten in the WGSL that Slang gives.
  - [x] Storage images without the tier 2 feature (`D76`): a shader only writes them, and the one image a pass reads is a sampled texture.
  - [x] A frame within the limit: 5 ms. The slow part was MSAA, so the example pages use TAA in Safari (`P56`). The three live pages draw there, the map in 8 ms a frame, the model in 3 and the point cloud in 24.

Not in this phase (the owner's decision, 2026-12-26): browsers and GPUs with fewer than 39 sampled textures (`D79`), which need a second set of shaders. The page tells such a visitor why it stops.

**Done when:** the README's first link opens a live scene in Chrome and Safari on the Mac, or the decision to stop is written here with its reasons.

**Done (2026-12-26).** The README's first link opens the [live map](https://adel-elmala.github.io/rasm/live/24_map_tiles.html). All three pages draw on the owner's Mac: in Chrome from that address, and in Safari from a local copy of the published files. The point cloud is still over the frame limit in Safari (`P56`).

## Phase 9: The viewer

**Goal:** a real application. Open a LiDAR scan, see it on a map, measure it, and share the view. It lives in `apps/viewer` and uses only the public API, so every place where the API is not enough becomes a review entry.

- [x] A one-page description first: who it is for, the one job it does, and what it leaves out. It is [apps/viewer/README.md](../apps/viewer/README.md), approved by the owner on 2026-12-26.
- [x] Opening a scan:
  - [x] Drop a LAS or LAZ file on the desktop app's window.
  - [x] The viewer as a web page: open a file from the page, and publish it with the live pages. Browser workers read and unpack the points, so the picture stays smooth.
  - [x] Clouds larger than RAM, from an octree on disk that streams:
    - [x] A COPC file, which is one already (`CopcFile`).
    - [x] Any other LAS or LAZ file, sorted once into a COPC file on disk (`writeCopcFile`, `D51`).
  - [x] From a URL, a range of bytes at a time (`CopcSource`): a COPC file only.
- [x] The map under the cloud:
  - [x] The file's coordinates to the map's: UTM and other Transverse Mercator systems, Lambert Conformal Conic, Web Mercator and Earth-centered, without a library (`apps/viewer/coordinateSystem.h`). Older files that name their system only by an EPSG code other than UTM's are `D94`.
  - [x] Map images: OpenStreetMap's by default, with a field for another service's tile address, a button that turns the map off, and the source's credit always visible (the owner's decision, 2026-12-27). A disk cache keeps them, as OpenStreetMap's tile policy asks. They are the viewer's (`apps/viewer/mapView.h`, `mapImages.h`): RASM has no HTTP client.
  - [x] Terrain tiles: the map lies on the ground's heights, moved to fit the scan (`apps/viewer/mapGround.h`, done 2026-12-27). Terrain Tiles on AWS by default, with a field for another service, a button that turns them off, and the credit beside the map's (the owner's decision, 2026-12-27).
- [x] Color by height, class and intensity, with a legend (`apps/viewer/scanColors.h`, done 2026-12-27). A point keeps up to three scalars, so a switch reads nothing again.
- [x] Clip box and clip planes in the engine, for points and meshes (`rasm/clipPlanes.h`, done 2026-12-27), and in the viewer with handles to drag (`apps/viewer/cut.h`). Phase 12 builds on them. Shadows and particles are not cut: `D102`.
- [x] Measure:
  - [x] Distance, height and area from points the user clicks (`apps/viewer/measure.h`, done 2026-12-28), in the file's units and with the file's own positions, not the GPU's rounded ones.
  - [x] Count the points in the box by class, all of them and not only the drawn ones (done 2026-12-28). It reads the file and not the picture, so it needs no larger pick; `D48` stays open for applications.
- [x] Share: a link that opens the same view with its cuts and measurements, and an image (`apps/viewer/shareLink.h`, `imageSaver.h`, done 2026-12-28).
- [x] Cameras: a perspective zoom toward the point under the pointer (`CameraInput::point`; every trackball camera picks it, for a pan too, `D104`), and an orthographic zoom that uses the view's own shape (`D49`, done 2026-12-28).
- [x] A set of drawn tiles per view, for a map and a detail view side by side (`D43`, done 2026-12-28): a scene for each view, and one streamer for both.
- [x] A smooth start: measure a cloud's first frames on the Mac (done 2026-12-28: `P35`; the viewer's first start on Metal froze for 4 s in Apple's shader compiler, now 1.5 to 2 s, `P58`). The long frame of `P35` on Windows stays open **[hardware]**.
- [x] The same frame in every run of `29_point_streaming` (`C19`, seen on Windows and on the Mac; done 2026-12-28).
- [x] The API the viewer showed to be wrong (done 2026-12-28). These break names, so they go into one release, 0.3. The old names go away, in C too: RASM has no users yet, so the C API is version 2 and carries nothing of version 1 (decided by the owner, 2026-12-28).
  - [x] A smaller public surface for `Engine` and `Renderer`: what a custom pass needs is on the `RenderContext` its callback gets (`D87`, done 2026-12-28).
  - [x] Backend-neutral names in the low-level API, and in the C API (`D69`, `C3`, done 2026-12-28).
  - [x] `cpuFrameMs` is `frameMs` (`C14`), and the C API without its second names and its rules for 1.x callers (done 2026-12-28).

**Done when:** the viewer is public, it opens a cloud larger than the Mac's memory, and the owner has tried it.

**Done (2026-12-28).** The [viewer](https://adel-elmala.github.io/rasm/live/rasm_viewer.html) is online. The desktop app opened a generated LAS file of 731.7 million points and 26.3 GB on an M4 Pro with 24 GiB: 2 min 4 s from start to picture the first time, sorting included, with at most 3.5 GB of memory, and 2.2 s from then on. The owner tried the viewer and found it good. Five people from outside the project who open a scan of their own were part of this list; the owner put that off for now, and it is under [Visualization](#visualization).

## Phase 10: Benchmarks against other engines

**Goal:** know where RASM is fast and where it is slow, next to engines people already use, in the same scenes on the same machine. It comes before the games phase, so the weak spots are known before new effects add their cost. Approved by the owner on 2026-12-27.

| Engine | Runs on | Why this one |
|---|---|---|
| Filament | Metal | The nearest to RASM: a renderer in C++ |
| Godot | Metal | An engine many indie games use |
| Bevy | Metal (wgpu) | GPU-driven, as RASM is |
| three.js | WebGPU, in Chrome | The most used on the web |
| Babylon.js | WebGPU, in Chrome | A whole engine for the web |
| Potree | WebGL, in Chrome | The reference for point clouds; it opens COPC |

| | Scene | Size | What it tests |
|---|---|---|---|
| 1 | FlightHelmet | small | Materials and light, and what a frame costs at least |
| 2 | Sponza | medium | Textures and shadows |
| 3 | Bistro, a whole street | large | A real scene: many materials, culling |
| 4 | 1,000 to 100,000 objects | grows | GPU-driven drawing, and the CPU's work |
| 5 | Sponza with 10 to 1,000 lights | grows | Many lights |
| 6 | 100 to 1,000 animated characters | grows | Animation and skinning |
| 7 | Autzen, 10.65 million points | large | Point clouds, against Potree |

An engine takes only the scenes it is made for. A script fetches the scenes that are not in the repository and keeps their licenses: Bistro is CC BY 4.0 and comes as FBX, so it is converted to glTF once. The scenes that grow are made by code, the same for every engine.

**No engine's code comes into this repository** (decided by the owner, 2026-12-28). The benchmarks get a repository of their own, and even that one holds no engine: it has one small program per engine, the scene descriptions, the script that runs them all and the results. The script downloads each engine at a pinned version into a folder that git ignores: RASM from its source at a pinned commit of `main`, since this phase's fixes are newer than 0.3.0, and the others from their own releases or package managers. Here there is only a link to the report. The trial below stays in a local folder, and the owner says yes before a public repository is made.

- [x] A trial first: Sponza in RASM, Filament and three.js (done 2026-12-28). The engines' own GPU timers do not measure the same thing, but the wall time of a run does, with the GPU always busy and no display to wait for: five runs in turns agree within 1.5 % (three.js's within 3.4 %). The pictures are 1.4 to 3.7 of 255 apart. RASM was the slowest, 2.66 ms a frame, or 1.73 without occlusion culling, against 1.07 and 1.15 (`P59`, fixed since; `P60`, `P61`). Equal pictures do not prove equal work: at first three.js reused its shadow maps between frames, and only RASM filtered its textures at 8x, which made RASM look worse than it is. So a fair run also counts each engine's passes and triangles.
- [x] The rules of a fair run, written down (done 2026-12-29):
  - [x] The same models, camera path, 1920 x 1080, no vsync, and the same features on. The pictures are compared too, which finds wrong settings but does not prove equal work: the report lists the known differences.
  - [x] Each engine at a pinned version, set up as its own docs advise, in a release build.
  - [x] One engine at a time, in turns: three scan pages open at once made Chrome's frame 82 ms in place of 30 (the viewer's page, 2026-12-27).
- [x] One command that runs it all: the time per frame, the CPU's time, memory, the time to the first frame, and the download on the web (done 2026-12-29). The time is the run's own, since the engines' GPU timers do not measure the same thing.
- [x] The scenes, in RASM and the engines that take them (done 2026-12-29). They are in the benchmarks' repository, not in PRs here. At 1920 x 1080 RASM is the fastest in 5 of the 12 scenes that several engines draw: 64 halls that hide each other, 100,000 objects, 1,000 lights (without Filament, which draws at most 256 of them), and 100 and 1,000 animated characters. Three of the five need its simpler meshes far away: without them Bevy is faster with 100,000 objects and 1,000 characters, and Filament with 100 characters. In the points' scene Potree draws faster than RASM in Chrome.
- [x] Sponza and Bistro once more on Vulkan, in RASM, Filament and Godot (done 2026-12-29, `P65`). In a table of its own: on a Mac Vulkan runs through a layer on Metal, not the same one for every engine, so the numbers measure the layer too.
- [x] [The report](https://github.com/adel-elmala/rasm-benchmarks): every result, the ones RASM loses too, with the code to repeat them (public since 2026-12-29). Each loss is a review entry with its cause, as far as it is known: the shadow maps in FlightHelmet and Sponza and the cut-out leaves in Bistro (`P60`), simpler meshes with 1,000 and 10,000 objects, and occlusion culling with 10,000 (`P69`), most likely GPU culling's own passes with few lights (`P67`), and points in a page (`P57`). Also `P65` (Vulkan on a Mac), `P66` (draws issued by the CPU) and `P68` (memory). Measured again after the fixes of 2026-12-30: RASM is the fastest in 7 of the 12 scenes (5 before), and level with Godot in Bistro.

**Left out:** Unreal and Unity, until it is clear that their licenses let the numbers be published. The numbers hold for the owner's Mac: other GPUs and D3D12 wait for a tester **[hardware]**.

**Done when:** one command repeats every number, the report is public, and each scene RASM loses has a known cause.

**Done (2026-12-29).** The report is public. `run.py` repeats every number in its tables, and `why.py` those behind the causes. The shader tests behind `P60` and the other Vulkan scenes of `P65` were run by hand. What the report found was then worked on (`P13`, `P60`, `P67`, `P68`, `P69`, 2026-12-30): run again beside the other engines, RASM takes 0.5 to 14 % less time in the 12 mesh scenes, and is now the fastest in 7 of them (before, 5). Its memory was worked on again (`P68`, 2027-01-01): in the four scenes measured, the process now holds less than Filament and Godot. The report still has the numbers from before. Every loss has a cause, two of them only likely (`P67`, `P69`), and a part of Bistro's gap to Godot is not explained (`P60`).

## Phase 11: Better images, for games

**Goal:** an indie game made with RASM looks finished without custom shaders.

- [x] Light that is blocked (`D23`): (done 2027-01-01)
  - [x] Ambient occlusion. (done 2027-01-01)
  - [x] Specular occlusion. (done 2027-01-01)
  - [x] Shadowed environment light. (done 2027-01-01)
- [x] Auto exposure. (done 2027-01-01)
- [x] Sky and fog, for a game level and a map's horizon: (done 2027-01-01)
  - [x] The sky, as an atmosphere. (done 2027-01-01)
  - [x] Fog, by distance and height. (done 2027-01-01)
- [x] Soft shadows whose blur grows with the distance to the caster. (done 2027-01-01)
- [x] Coverage-preserving mips for cut-out materials (`D25`), and a TAA jitter that stays in its own graph (`D27`). (done 2027-01-01)
- [x] Passes that cost nothing when empty, for tiled GPUs such as the Mac's (`P13`, `P36`). (done 2027-01-01)
- [x] Animation a game needs: root turns (`D64`), empty socket nodes kept at import (`D66`). (done 2027-01-01)
- [x] A small playable game as an example: (done 2027-01-01; in `apps/fox_game` since 2027-01-02, the owner's decision)
  - [x] A character, a level and a camera. (done 2027-01-01)
  - [x] Enemies, particles and decals. (done 2027-01-01)
  - [x] Sound from a library outside RASM. (done 2027-01-01)

**Done when:** the game runs on all four backends, each new effect can be turned off and has its cost in the docs, and the Mac's frame times are in the PRs.

## Phase 12: CAD

**Goal:** an engineer can inspect an assembly: cut it, select a part, and read its edges.

- [x] Section planes with filled cuts, on phase 9's clip planes (`Renderer::setCameraSectionFill`, done 2027-01-03). What they leave out is `D106`.
- [ ] Outlines for selected and hovered parts.
- [ ] Feature edges, and drawings with hidden lines removed or dashed.
- [x] Assemblies of many repeated parts: one copy of a glTF mesh that many nodes use (`P17`) (done 2027-01-02).
- [x] Prints: an export with the view's shadows (`D58`) (done 2027-01-02).
- [ ] Flat normals that stay clean in a deep orthographic zoom (`D88`): CAD exports often have no normals.
- [ ] A CAD example on a real assembly, in orthographic views with dimensions, sections and a part list.

RASM draws triangles and does not read STEP or other CAD formats: the application converts them.

**Done when:** the example shows a real assembly with a section, a selection and hidden lines, on all four backends.

## Track G: Better guides

**Goal:** a reader who knows C++ but no graphics can learn one idea per page, test it by hand, and trust every number. There are 94 guides, and each has at least one lab. What is missing: about 37 seem to have no worked example in the concept part, none lets readers check themselves, and almost none says what to read first (a text search, 2026-12-24).

**The bar.** A guide is done when it has all of these:

| | A guide has | So that |
|---|---|---|
| 1 | The question it answers, and what to read first | the reader knows if this is the right page |
| 2 | A picture before each rule or formula | the idea comes before the notation |
| 3 | A worked example with real numbers, the same as the lab's | the reader can follow each step |
| 4 | A lab with a task: "make the shadow detach, then fix it" | the reader does something, not only looks |
| 5 | What goes wrong, with a picture of each mistake | the reader recognizes it in their own renderer |
| 6 | Three questions with hidden answers | the reader finds out what they missed |
| 7 | Facts checked against the code and a primary source, with links | the page is exact |
| 8 | No project history, and a short "In RASM" part | the page is about the idea |

A "G" item is taken after the items of the phase it names, and before the next phase. One PR changes one page, or a few short ones.

- [x] **G1, with phase 7.** The bar goes into the `sync-docs` skill, and `docsync.py check` tests what a script can (1, 3, 4, 6), only on pages that `SECTIONS` marks as meeting the bar. `shadow-mapping`, the model page, meets it first, and the owner approved it on 2026-12-25.
- [x] **G2, with phase 7.** The thinnest pages, one by one: `shader-warmup`, `gpu-sorting`, `texture-uploads`, `library-copies`, `vulkan-loader`, `attachments-root-motion`, `reference-grid`, `skinning`, `texture-compression`, `terrain`, `taa`.
- [x] **G3, with phase 8.** Three groups:
  - [x] The engine tour (3 pages).
  - [x] The foundations (18 pages, less those done in G2). Phase and PR history is removed from `graphics-apis-rhi`, `webgpu` and `d3d12`, and the long "In RASM" parts of the last two get shorter.
  - [x] GPU data (15 pages, less those done in G2). History is removed from `portable-gpu-references` and `mesh-simplification`.
- [x] **G4, with phase 8.** Reading paths on the guide index: first renderer, maps, games, CAD. Each is an ordered list of about ten pages.
- [x] **G5, with phase 11** (moved from phase 8 by the owner, 2026-12-26; done 2027-01-02, `examples/43_guide_labs`). Labs that run RASM itself, for a few guides where the real renderer shows more than a drawing: shadows, lighting, anti-aliasing. A real scene adds several MB to its page, so only those that need it.
- [x] **G6, with phase 9** (done 2026-12-28). Maps and visualization: point clouds, octrees, tiles, vectors, text, large worlds, picking, cameras.
- [x] **G9, with phase 10** (done 2026-12-29, [benchmarking](guides/benchmarking.html)). A new guide: how to measure a renderer, and how to compare two fairly.
- [x] **G7, with phase 11** (done 2027-01-02, 16 pages). Light, materials, shadows, post-processing and animation.
- [ ] **G8, with phase 12.** All the rest: culling, the frame, and tools. History is removed from `image-tests`.

**Done when:** every guide is marked as meeting the bar, those the phases add included, and three readers who are new to graphics have followed a path and reported where they got stuck.

## Guiding principles

1. **Examples drive features.** Every phase ends with at least one new or updated example that shows it.
2. **GPU-driven by default.** The CPU uploads changes and records a handful of commands, and the GPU decides what to draw. CPU cost does not grow with the number of instances.
3. **Validation-clean is part of "done".** Every example runs without validation messages, in Debug and Release.
4. **Every feature runs on every backend.** Code above `src/rhi/<backend>/` is written against the capability tiers below. A backend that lacks something takes a fallback that the plan item names.
5. **Embeddable.** The engine works without owning the window, the event loop, the asset pipeline or the working directory.

## Rules for every PR

These started as phase 6's rules and hold for all work now.

| Rule | What it means |
|---|---|
| Nothing gets slower | `tools/perf_compare.py` ([build guide](build_guide.md#measuring-frame-times)) on `main`, the branch and the v0.1.0 reference, for every change to the renderer, the RHI or the shaders. A regression or a drift it flags is fixed before the PR is ready, and the table goes into the PR body. On the Mac the check runs on Metal (`--on metal`, against the end of Metal's bring-up instead of v0.1.0). Vulkan on NVIDIA, and D3D12 and Dawn on Windows, cannot be timed without a tester **[hardware]**. |
| No hot-path cost | No new virtual call per draw, dispatch or barrier on Vulkan's path, no `if (backend == ...)` in hot paths, and backend facts read once when the device is made. |
| Same image | A change that should not alter the image keeps every image (`verify-change`), and a shader refactor keeps the SPIR-V (`tools/spirv_compare.py`). |
| Images match across backends | The image tests compare every backend with the lavapipe goldens. Each tolerance is as tight as the backend allows, with its reason written next to the test. |
| Metal is checked by hand | CI cannot run Metal (`D85`), so `tools/image_tests.py --backend metal` runs on a Mac before a change to shared rendering code is merged. |

## Capability tiers

| Feature | Vulkan 1.4 | D3D12 (SM 6.6) | Metal 4 | WebGPU |
|---|---|---|---|---|
| Textures | bindless | bindless (descriptor heap) | bindless (a table of IDs) | bind groups per pass and per material |
| GPU data | buffer addresses | heap index and offset | buffer addresses | a few storage pools |
| Indirect draws | multi-draw with a draw count | `ExecuteIndirect` with a count | draw slots, no count | draw slots, no count |
| Mesh shaders | where the GPU has them | where the GPU has them | yes | no |
| 64-bit atomics (compute points) | where the GPU has them | where the GPU has them | M3 and later | no: compute points in two passes |

The data model (GPU scene tables, instance and material indices, draw lists) is the same on all four. Only the binding and the submission differ.

## Open work outside the phases

What the first plan and review left open and no phase takes yet, by topic, not by priority. An item with an ID has its details in the [code review](code_review.md).

### Correctness
- [ ] WARP's layout message (`B47`). **[CI]**
- [ ] Seen on the RTX 3060 and not understood: one hung run (`B40`), D3D12's write warning between queues (`B51`). **[hardware]**

### Platforms, backends and releases
- [ ] AMD and Intel GPUs: a first run of every example, through phase 7's test report. **[hardware]**
- [ ] A first run in a window on Linux, on X11 and Wayland. A virtual machine on the Mac may do for a software GPU; a real one needs a tester **[hardware]**.
- [ ] WebGPU on GPUs that give a page 16 textures per stage (`D79`): two smaller texture layouts, a second set of cooked shaders, fewer shadow maps.
- [ ] WebGPU, smaller: meshlets (`D80`), a draw's index in its call (`D83`), Dawn's port (`C22`). GPU timers inside a pass wait for the API (`D82`).
- [ ] Dawn's Vulkan and D3D12 backends: the UI's blending (`D73`), Dawn's own bugs (`B55`, `B56`). **[hardware]**
- [ ] Metal in CI (`D85`), Slang's MSL fixes sent upstream (`D84`).

### API and engine structure
- [ ] GPU zones in Tracy (the rest of `D16`).
- [ ] Consistent error handling (`D14`), limits from the config (`D15`), a typed PBR material (`C9`), a struct check that compares types (`C11`).
- [ ] Picks of more than 256 × 256 pixels, for box selection in an application (`D48`).
- [ ] No GPU waits on resize and graph rebuilds (`D35`).
- [ ] Python bindings on the C API, for visualization users.
- [ ] C API: streamers that outlive their renderer (`D57`), a shader pack in the C examples, errors only from RASM (`D41`, a Windows DLL: **[CI]**).
- [ ] Dear ImGui: its own context (`D59`), more than one window and UNORM blending (`D31`), the input method's window (`D38`).
- [ ] Windows without a native handle, such as `kmsdrm` (`D39`).

### Image quality
- [ ] Mips for view textures (`D40`), reflections beyond the environment map, clear coat and glass materials.

### Maps
- [ ] Terrain on the ellipsoid for a whole globe (`D44`).
- [ ] Text shaping for Arabic, Indic and other scripts (`D46`), placement that knows depth (`D47`).
- [ ] See-through lines without double blending (`D45`), values on draped bands (`D53`).

### Visualization
- [ ] The viewer: five people from outside the project open a scan of their own and say what was missing (put off by the owner, 2026-12-28).
- [ ] See-through clouds (`D54`), shadows and debug views for points and glyphs (`D50`, `D52`).
- [ ] A grid that can be picked.
- [ ] Export: bloom that scales (`D55`), an application's own graph and several samples a frame (`D56`).

### Games
- [ ] Animation: morph weights under a mask (`D65`), LODs that know the skin and the morphs (`D29`), meshlets for them (`D37`).
- [ ] Particles: collision off screen (`D67`), curl noise without jumps (`D68`).
- [ ] Scene files: materials and textures made in code (`D61`), imported materials as overrides (`D62`), views and shadow settings (`D63`), a faster parse (`P37`).
- [ ] Cooking: a meshopt codec for smaller files, compressed shader packs, a public `rasm/cook.h`, tiles that an application makes in code.

### Speed and memory
- [ ] Kept from closed entries, details in the log: one draw for many instances of a mesh (`P3`), uploads recorded off the main thread (`D13`), the cost of D3D12's light loop (`P39`) and of its upload heap (`P38`) **[hardware]**, the WARP bug sent to Microsoft (`B45`).
- [ ] Vertices ordered for coarse levels of detail too.
- [ ] A texture cache across models, defragmenting the geometry pool, streaming single LODs.
- [ ] Loading: a priority per load, a model's geometry in parts (`P24`), both stages of a pipeline linked in one step (`P23`), a pipeline cache file that costs a start less (`P53`).
- [ ] Animation: skip still and unseen entities (`P18`), a compact skin dispatch (`P19`), packed morph weights (`P20`).
- [ ] Lights: finer far clusters (`P15`), light preparation in groups (`P16`). Shadows: one view for all maps of a light (`D20`).
- [ ] Scenes that change a lot (`P7`), adaptive points (`P33`), meshlets by vertex pulling (`P28`), async compute (`P11`), the material copy (`P9`).

### Tests and tools
- [ ] WARP's two images: confirm the cause from the CPU that CI now prints (`C25`). **[CI]**
- [ ] Soft edges in lavapipe's references: read the scene without anisotropy in the tone map, and render the references again (`C26`). **[CI]**
- [ ] Frames that are the same in every run: `sponza` on Metal (`C24`), `30_glyphs` (`C20`, seen on the RTX 3060; check the Mac first).
- [ ] Names in the Buffers section that do not repeat (`D32`), `12_animation --bench`'s average (`C17`), one file reader (`C4`).
- [ ] On a Windows machine: steady-frame allocations in Debug (`P29`), fresh DLLs beside examples (`C18`). **[hardware]**
