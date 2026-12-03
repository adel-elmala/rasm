# Changelog

All notable changes to RASM are documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and RASM follows [Semantic Versioning](https://semver.org/spec/v2.0.0.html). Before 1.0.0 the C++ API can change in any minor release. The C API (`include/rasm/rasm_c.h`) has its own version (`RASM_C_API_VERSION`) and stays compatible within a major version: a minor version only adds to it.

## [Unreleased]

### Added

- `FrameStats::cpuWorkMs` (C API 1.28 `cpu_work_ms`): the frame's CPU time without its waits for the GPU and the swapchain, which `RenderContext::takeCpuWaitMs` sums. A frame bound by the GPU waits most of `cpuFrameMs`, which hid the CPU's own work.
- Examples take `--stats <file.json>` and `--stats-warmup N`: no validation or UI, 1920 x 1080, and each frame's GPU frame, CPU frame and CPU work times written as JSON.
- `FrameStats::cpuThreadMs` (C API 1.29 `cpu_thread_ms`): the CPU time the thread that runs the frames was scheduled for since the last frame, so waits and other processes add none; `--stats` writes it and `perf_compare.py` reports it.
- `shaders/lib/gpuPtr.slang`: `GpuPtr<T>`, the 64-bit GPU reference each graphics API reads its own way (`T*` on Vulkan, with the same SPIR-V), and per-API helpers for the draw and instance index and the bindless textures (phase 6, `D12` part 1). `tools/spirv_compare.py` proves a shader refactor leaves every Vulkan shader as it was.
- The DXIL shader target (phase 6, `D12` part 2): `rasm-cook shaders --target dxil` compiles every shader of the warm-up list to DXIL, shader model 6.6, and checks its structs against the C++ ones; `tools/dxil_check.py` runs it in a process per hardware thread (`rasm-cook shaders --shard i/n`), and CI does it on Windows. It needs DXC, which the new CMake option `RASM_D3D12` (off by default; the `d3d12` vcpkg feature, `directx-dxc`, and since PR 5 `directx-headers`, `directx12-agility` and `d3d12-memory-allocator`, which an installed RASM built with it finds with `find_dependency`) puts next to each executable. A shader pack's header names its target, and a renderer refuses a pack of another one.
- `shaders/lib/gpuPtr.slang`: `storeField` and `atomicAddField`, `atomicMinField`, `atomicMaxField`, `atomicCompareExchangeField`, `atomicAddElementField` for a store to, or an atomic on, one field through a reference (the field's name for SPIR-V, its byte offset for DXIL); `atomicMax` on a `GpuPtr<uint64_t>`; and the texture types `BindlessTexture` and `BindlessCubeTexture` for functions that take a texture.
- Examples, `rasm_image_tests` and `tools/image_tests.py` take `--backend vulkan|d3d12|metal|webgpu` (`EngineConfig::preferredBackend`, `RendererConfig::preferredBackend`, C `preferred_backend`). Only Vulkan runs the renderer yet: another backend stops the start with one error that says so.
- The Direct3D 12 backend's bring-up (phase 6, PR 5), in a build with `-DRASM_D3D12=ON` (Windows) and picked with `--backend d3d12`: the Agility SDK 1.619 loaded from a `D3D12` folder beside the executable (copied there by the build, installed beside the C API's libraries), shader model 6.6, resource binding tier 3 and enhanced barriers or one error that names what the GPU lacks, the debug layer and GPU-based validation with `enableValidation`, D3D12MA, one root signature, render targets, readbacks, full-screen passes, timestamps and a DXGI flip-model swapchain. The renderer does not run on it yet: it stops at its first buffer with one error naming the PR that brings it. The environment variable `RASM_D3D12_WARP` runs it on WARP (a `d3d10warp.dll` of the `Microsoft.Direct3D.WARP` NuGet package).
- Image tests `backend_present`, `backend_clear` and `backend_fullscreen`: a `RenderContext` alone clears, draws a full-screen pass with push constants and presents through a hidden window, on any backend, against new lavapipe goldens. `tools/image_tests.py --backend d3d12 [--warp]` runs them on D3D12 (on WARP 1.0.22, fetched pinned by SHA-256, as CI does) and lists the renderer's tests as skipped. `rasm_image_tests --stats` times one of them at 1920 x 1080, and `tools/perf_compare.py --backend d3d12` compares D3D12's frame times with Vulkan's.
- `RenderContext::getIndirectDrawStride`: the bytes from one indexed indirect draw record to the next, the draw's five words last (20 on Vulkan). The engine sizes, addresses and draws every buffer of draw records with it, so a backend with longer records (D3D12's, with root constants first) needs no change above its device (phase 6, PR 4).
- `tools/perf_compare.py`: Release frame times of `main`, a branch and the v0.1.0 reference, built clean in worktrees and run interleaved, with regressions and drift flagged. The plan for phase 6 (D3D12 and WebGPU backends) is in `docs/development_plan.md`.

### Changed

- `RenderContext::updateBindlessDescriptorSet` and `getBindlessTextureIndex` return a texture's bindless index, which the backend makes from its slot and its sampler (the slot itself on Vulkan, so nothing changes there); pass the index to shaders, and a slot to the `slot` argument.
- The RHI no longer assumes Vulkan's numbers above the backend (phase 6, PR 4): texture copies follow the device's copy offset and row alignment (`rhi::DeviceFacts`), heaps group textures by an opaque heap kind instead of memory type bits, a buffer's GPU reference (`rhi::Buffer::gpuReference`, which `getBufferDeviceAddress` returns) and a texture's bindless index are made by the device, and the queue ownership transfer is an optional hook (`CommandBuffer::acquireTextures`). Vulkan's images and frame times are the same.
- Every shader and library, and the inline Slang of examples 01, 04, 06 and 33, now writes only the portable forms of `gpuPtr.slang` (`(*p).field`, `getTexture`, ...): `->` and `[[vk::binding]]` are gone, and Vulkan's SPIR-V is the same for every variant (`tools/spirv_compare.py`). A shader of an application that includes `gpuPtr.slang` or `core.slang` reads textures with `getTexture(index)`; the library functions (`shadePBR`, `getTerrainVertex`, `getDebugColor`, `getGlyphColor`, `shadeUnlit`, `sampleShadow`, `applyDecals`, `getEnvironmentLight`) no longer take the texture arrays. `ShaderCompiler::getCompilerVersion` takes the target, and the shader pack format is version 3: cook packs again.
- Shaders that include `shaders/lib/core.slang`: it now declares the bindless arrays (`gTextures`, `gCubeTextures`, `gMsTextures`, `gMsDepthTextures`, `gStorageImages`, in `gpuPtr.slang`), so such a shader declares none of its own; `sampleBaseColor` and `getBaseAlpha` no longer take the texture array, and `getInstanceIndex` takes the entry point's `SV_InstanceID`.

## [0.1.0] - 2026-12-02

The first release, cut from `main` at the end of phase 5 of the [development plan](docs/development_plan.md) (pull requests up to #126). Vulkan 1.4 is the only backend. Windows x64 is built and tested in CI; macOS (through MoltenVK) is built and unit-tested in CI; Linux is not tested yet. The C API is at version 1.27.

### GPU-driven core

- The scene lives in GPU tables (instances, materials, geometry, draw lists), one buffer per frame in flight, and a frame uploads only the rows that changed (#33).
- A persistent geometry pool: meshes share mega vertex and index buffers, and entities that share a mesh share its geometry.
- GPU frustum culling and two-pass hierarchical-Z occlusion culling into compacted indirect draw lists (#35, #38).
- Automatic mesh LODs built with meshoptimizer as meshes load, chosen on the GPU by screen-space error (#39).
- Meshlets with meshlet culling, drawn with mesh shaders where the device has `VK_EXT_mesh_shader`, and by vertex pulling otherwise (#85, #86).
- Bindless textures and buffer device addresses: a handful of indirect draws per frame, not one per object.
- A render graph with automatic barriers and layout transitions, imported and transient resources with memory aliasing, per-pass attachment load and store ops, async compute, a graph dump and a GPU timestamp per pass (#41, #45, #46, #47, #48).
- A backend-neutral RHI with typed descriptors, generational handle pools and deferred destruction, and a destroy call for every object (#26, #78, #79).
- Vulkan is loaded at run time with volk: a clear error when the loader or a Vulkan 1.4 device is missing (#76).
- Shaders in Slang, compiled at run time on worker threads at start-up, with SPIR-V and pipeline caches on disk (#80, #108).
- Zero heap allocations in a steady Release frame (#84).

### Rendering

- Physically based materials (glTF metallic-roughness), with alpha modes (opaque, cut-out, sorted blending), vertex colors, `KHR_texture_transform`, `KHR_materials_emissive_strength` and `KHR_mesh_quantization` (#10, #59).
- Image-based lighting baked on the GPU from an equirectangular HDR environment (#56).
- Cascaded shadow maps for directional lights, and shadows for spot and point lights (#54, #55).
- Clustered forward lighting, with 16,384 lights by default (#62).
- An HDR color target with AgX tone mapping and exposure, bloom, MSAA with alpha-to-coverage, and TAA with motion vectors (#52, #64, #65, #66).
- Reversed-Z with an infinite far plane by default (#31).
- Optional Dear ImGui integration (`RASM_IMGUI`), a stats overlay, debug views (normals, overdraw, LODs, culling, light counts), frozen culling and a GPU buffer inspector (#36, #70, #71, #72).
- Weighted blended order-independent transparency: a `BLEND` material picks `Material::blendMethod`, `SORTED` (the default), `WEIGHTED` (no sort, no order errors, for nested iso-surfaces, slices in one mesh and see-through CAD parts) or `ADDITIVE` (light added in any order). The weight follows each fragment's place between the nearest and the farthest weighted draw in view, measured on the GPU, so it works the same at 1 m and at 10 km, with reversed-Z and in orthographic views. A view makes its weighted target the first frame it has weighted draws, so a scene without them pays nothing. A `GLYPHS` material with `BLEND` is always weighted. C API 1.15: `rasm_blend_method`, `rasm_material_desc::blend_method`. Example `31_oit`; guide `docs/guides/weighted-oit.html`; image tests `weighted`, `weighted_msaa4`, `weighted_taa`, `weighted_ortho`, `far_weighted` (#112).
- Shadows per view: `View::shadows` (up to `MAX_VIEW_SHADOWS`) makes `render(views, count)` draw each view's shadows fitted to its own camera, so split screen, a map and editor viewports have shadows without a graph of their own. Views of different cameras draw one set of maps per light, size and count in turn, so the memory does not grow with the views (C API 1.18: `shadow_count` and `shadows` at the end of `rasm_view`). `examples/20_views` and `examples/22_c_api` show them; image test `views_shadows` (#117).
- GPU particles: `createParticleEmitter(scene, ParticleEmitterDesc)` (`include/rasm/particles.h`) spawns fire, smoke, sparks and mist on the animation clock, by rate and bursts, from a point, a ball, a box, a cone or a mesh's surface (by area), each particle at its own time inside the frame where the emitter was then, so a fast or attached emitter (`parent`, `node`: a sword's tip) leaves an even trail. Each emitter has a fixed ring in one pool of `RendererConfig::maxParticles` (C API `max_particles`, 262,144 by default, made at the first emitter); its random numbers come from a hash of its seed and each spawn index, so the same desc and clock give the same particles on every run. The GPU moves them (gravity, drag, curl noise, a bounce off or an end at the depth a view saw two frames before) and draws camera-facing quads, stretched by speed if asked, with flipbooks and color and size curves: `ADDITIVE`, `WEIGHTED` (with the see-through surfaces) or `SORTED` back to front, soft where they meet the scene. Positions are kept from an anchor near the emitter, so they are exact far from the origin; with TAA they write their motion. No pass is added: a frame with no emitter costs what it did. `updateParticleEmitter`, `setParticleEmitterTransform`, `getParticleEmitter`, `destroyParticleEmitter`; scene files save emitters by their desc. C API 1.26 (`rasm_create_particle_emitter`, ...). Example `38_particles`; image tests `particles`, `particles_taa`, `particles_far`, `particles_determinism`; guide `docs/guides/gpu-particles.html` (#125).
- Decals: `createDecal(scene, DecalDesc)` (`include/rasm/decal.h`) paints the opaque and MASK surfaces inside an oriented box (its center in doubles): an albedo (sRGB, alpha its shape) times a tint, a normal map laid in the box's frame and an occlusion-roughness-metallic map, with an opacity and strengths, faded where a surface turns away from the box's axis and by the distance to the camera, ordered by `priority` (then the later decal). The mips come from the position's change across the pixel, so UV seams and box edges show no line. Decals are binned into the light clusters (`MAX_CLUSTER_DECALS` per cluster, the lowest priorities dropped first, `FrameStats::decalsDropped`), and only a scene with decals draws with the decal pipelines: a scene without decals costs what it did. `Entity::receivesDecals` (`setReceivesDecals`, `DecalReceive`): `AUTO` is off for skinned, morphed and animated meshes. `updateDecal`, `getDecal`, `destroyDecal`; scene files save decals (textures by path). C API 1.27 (`rasm_create_decal`, ..., the frame stats' `decals_visible` and `decals_dropped`). Example `39_decals` (textures from `assets/decals/generate.py`); image tests `decals`, `decals_taa`, `decals_msaa4`, `decals_far`; guide `docs/guides/decals.html` (#126).

### Animation

- glTF node animation, skinning and morph targets, all evaluated on the GPU once per frame for every view (#67, #68, #69).
- Animation playback: an entity plays up to `MAX_ANIMATION_TRACKS` (8) clips on `MAX_ANIMATION_LAYERS` (4) layers. `playAnimation` cross-fades a layer's clips over `AnimationPlay::fadeTime` (from where their fades are), or plays a clip beside them (`crossFade = false`) for a blend by weights (`setAnimationWeight`); `setAnimationLayer` gives a layer a weight (with a fade), an `OVERRIDE` or `ADDITIVE` blend (the change from the clip's first key) and a mask node (`findAnimationNode`, `getAnimationNodeNames`: the node and those below it); `setAnimationSpeed` (0 pauses), `seekAnimation`, `stopAnimationLayer` and `getAnimationState`. `AnimationLoop` adds `CLAMP`, `ONCE` (plays to the end, then fades out to what lies below) and `PING_PONG`; negative speeds work with all. Rotations blend by nlerp with the hemisphere fix. Clip events: `setAnimationEvents` gives a clip its times, and after each `setAnimationTime` `getAnimationEvents` lists those the step passed, by entity, then layer, then clock, with the track's weight. All on the GPU: an entity that blends gets a row of a blend table, and a `blendMain` dispatch poses it instead of `animateMain`; one that plays one clip at full weight is posed by the same code as before, to the bit and at the same cost. Scene files save the tracks and the layers; cooked meshes keep the node names (format 1.1). C API 1.24: `rasm_animation_play` gains `loop_mode`, `layer`, `fade_time`, `weight`, `cross_fade`; `rasm_set_animation_layer`, `rasm_stop_animation_layer`, `rasm_set_animation_speed`, `rasm_seek_animation`, `rasm_set_animation_weight`, `rasm_get_animation_state`, `rasm_set_animation_events`, `rasm_get_animation_event_count`, `rasm_get_animation_event`, `rasm_get_animation_node_count`, `rasm_get_animation_node_name`, `rasm_find_animation_node`. New example `36_animation_player`; guide `docs/guides/animation-blending.html`; image test `animation_blend` (#123).
- Attachments, pose queries and root motion: `attachEntity(child, parent, node)` makes an entity's transform local to a node of an animated one (`findAnimationNode`), and the `Animate` pass places it on the GPU after the pose of the same frame (`attachMain`), with motion vectors and no CPU work per frame; a parent that plays nothing is posed at rest; `detachEntity`, or destroying the parent, leaves the child where it is. `getAnimationNodeTransform` samples a node's world matrix at the clock now on the CPU, by the GPU's rules, in doubles. `setRootMotion` keeps a root node's translation at each clip's first key and `takeRootMotion` gives its blended travel since the last call, across loops, for the application to move the entity by (translation only, `D64`). Scene files save attachments and root motion nodes. C API 1.25: `rasm_attach_entity`, `rasm_detach_entity`, `rasm_get_attachment`, `rasm_get_animation_node_transform`, `rasm_set_root_motion`, `rasm_take_root_motion`, `rasm_dmat4`. New example `37_attachments`, test asset `RootMotionWalker`; guide `docs/guides/attachments-root-motion.html`; image tests `attachments`, `attachments_taa`, `far_attachments` (picks checked against the CPU sampler). Fixes `D28` (#124).

### Assets and streaming

- glTF 2.0 and GLB, OBJ, KTX2 and Basis textures (transcoded to the block formats the device samples), Radiance HDR environments, and LAS and LAZ point clouds (#6, #61, #106).
- Background loading on one bounded worker pool with a memory budget, and a job per glTF image (#82).
- Texture mips generated on the workers, sub-allocated textures and optional host image copy (#81).
- Load uploads on a dedicated transfer queue where the GPU has one, with queue ownership transfers (#83).
- Tile streaming under a GPU memory budget, showing a parent tile while a finer one loads (`TileStreamer`) (#97).
- Scene files: `saveScene` and `loadScene` (`include/rasm/sceneFile.h`, `rasm::rasm`) write a scene to a `.rscene` JSON file and make it again: entities, the application's PBR and UNLIT materials, cameras (projection, controller, exposure, bloom, grid), lights, the environment, playing animations and morph weights. Assets are named by their source path against `assetRoot`, so with `cookedRoot` the same file loads the cooked package. A mesh made in code is written with `saveMeshFile` and named in `SceneSaveOptions::meshFiles`; a save that can't name something fails with a list of it, unless `skipUnsaved`. A load checks the whole file first and refuses paths that are absolute or leave `assetRoot`, makes a new scene (`LoadedScene`, `findLoadedEntity`, `destroyLoadedScene`), and makes nothing when anything fails. Numbers are written in their shortest exact form in a fixed key order, so save → load → save gives the same bytes. `Renderer::getAnimationTime`. C API 1.22: `rasm_scene_save`, `rasm_scene_load` and `rasm_loaded_scene`, `rasm_save_mesh_file`, `rasm_get_animation_time`. New example `35_scene_file`; guide `docs/guides/scene-files.html` (#121).

### Cooking and shipping

- Asset cooking: `rasm-cook` (built with RASM, `rasm::cook` once installed) turns glTF, GLB and OBJ models into `.rmesh` files (the geometry in the geometry pool's layout with its LODs and meshlets built, the materials, the animation, the textures as KTX2) and PNG and JPEG textures into `.ktx2`, with a manifest `rasm-cook.json`. Textures are BC7, BC5 and BC4 with zstd by default (`--textures bc`: no transcode at load), or UASTC or ETC1S for any device; a KTX2 source image is kept as it is. The output is the same bytes for the same input (any thread count, Debug or Release), and a run cooks only the inputs whose files or options changed (content hashes, and a cache of encoded textures). `rasm_cook_assets` (`cmake/RasmCook.cmake`) runs it in a game's build, with a depfile. `loadMesh` reads `.rmesh` files, and `AssetLoaderConfig::cookedRoot` (and `EngineConfig::cookedRoot`) makes a source path load its cooked file, so a game's code is the same with sources and with the package; `cookedOnly` fails a path the package lacks. A `.rmesh` of another format major or geometry layout is refused with the reason, and a device without BC gets one error that says to cook with `--textures uastc`. Sponza loads in 82 ms instead of 210 ms, at 1455 instead of 1990 MiB peak memory (Release, RTX 3060). C API 1.20: `rasm_asset_loader_config`'s `cooked_root` and `cooked_only`. New example `34_cooked_assets`; every example takes `--cooked <dir>`. Guide: `docs/guides/asset-cooking.html`. RASM now depends on nlohmann-json (`rasm` component) (#119).
- Precompiled shaders: `rasm-cook shaders` (and `rasm_cook_shaders` in CMake) cooks a shader pack, `shaders.rpak`, with the SPIR-V and struct layouts of every shader the renderer can ask for on any device (every anti-aliasing, MSAA, mesh shaders, debug views and exports), plus an application's own shaders from a list file. `RendererConfig::shaderPack` (and `EngineConfig`; C API 1.21 `shader_pack`) reads shaders from it before the disk cache and the compiler, so a first start compiles nothing. Its key is the shader's source, variant, entry point and `shaders/lib` files, not the compiler, so a game can ship a RASM built with `-DRASM_SLANG=OFF`, which has no Slang at all. The cook is deterministic and incremental. Example `34_cooked_assets` starts from the pack; every example takes `--shader-pack <file>` (#120).
- A shader pack without the shader sources: `RendererConfig::shaderPackOnly` (C API 1.23 `shader_pack_only`, `--shader-pack-only` in the examples) finds every shader in the pack by its name, entry point and `#define` lines, reads no shader file and uses no disk cache or compiler, so a game ships the pack and no `.slang` file. The pack must come from the same RASM build: its engine version and GPU struct layouts are checked once at start, and a mismatch stops the start with an error that says to cook it again (#122).
- Shader records: `RendererConfig::shaderRecord` (C API 1.23 `shader_record`, `--record-shaders` in the examples) writes each shader the pack does not hold, with its text, to a file at shutdown, and `rasm-cook shaders --record` (`RECORD` in `rasm_cook_shaders`) packs them, so an application's shaders made in code reach the pack (`D60`) (#122).
- Cooked environments: `rasm-cook --environment <file.hdr>` (`ENVIRONMENTS` in `rasm_cook_assets`) cooks an environment into an RGBA16F KTX2 with zstd, and `loadEnvironment` loads it through `cookedRoot`: the same pixels, a smaller file and a faster decode than the `.hdr` (#122).

### Large worlds and maps

- Double-precision world positions on the CPU and camera-relative rendering on the GPU: a scene 6,370 km from the origin renders without jitter (#95, #96).
- Terrain from height-map tiles, with seamless edges, normals and draped imagery (#98).
- Anti-aliased vector lines, polygons and points, draped on the terrain, with meshes built off the main thread (#99, #103).
- SDF text labels placed per view, with halos, priorities and decluttering (#100).
- Picking: the entity and vector feature under a pixel or a rectangle, with its world position in double precision (#101).

### Visualization

- Orthographic views with pan and zoom at the cursor, turntable and arcball trackballs, and anti-aliased reference grids (#102).
- Colormaps (viridis, turbo, magma, inferno, plasma, cividis, gray) and point clouds in GPU memory (#104).
- A compute rasterizer for small points, used up to the point size where it stops paying off (#105, #107).
- Point-cloud octree streaming of LAS and LAZ files larger than the GPU memory budget (#106).
- Instanced glyphs (arrows, spheres or any mesh), culled per instance on the GPU, and data lines (#110).
- Offscreen export at any size: `Renderer::exportView` draws a still of a view (an 8K, a 16K, a poster larger than the device's biggest image) in tiles with an off-center projection, with no seams at tile borders (guard bands, labels and transparency ranges decided once for the whole image, a frozen streaming cut), anti-aliased by averaging jittered samples, and streams it to a PNG (8 or 16 bits) or an EXR (half or float) file, with a transparent background and scene-linear HDR as options; `getExportProgress` polls it without blocking. C API 1.16: `rasm_export_view` and its calls. Example `32_export`. zlib is a new dependency of `rasm::renderer` (#114).

### Embedding

- `rasm::renderer`, the renderer alone, with no SDL and no file loaders; `rasm::rasm` adds the `Engine`, the SDL platform and the `AssetLoader` (#91, #92).
- Native window handles (Win32, Metal layer, X11, XCB, Wayland) and one input event stream; only Win32 and Metal are tested so far (#87).
- Several windows, several views per window, viewports and render-to-texture (#89, #90).
- Headless rendering with frame and texture readback (#73).
- Camera controller helpers that the application drives (#88).
- Install and export: `find_package(rasm)` with the `renderer` component.

### C API 1.27

- `include/rasm/rasm_c.h` and the shared libraries `rasm_c` (`rasm::c`) and `rasm_c_renderer` (`rasm::c_renderer`): a stable C ABI over the renderer, the `Engine` and the `AssetLoader`, for bindings in other languages (#93, #94).
- Each feature above that applications use from C was added in a minor version, up to 1.27: double-precision positions, tile streaming, terrain, vector data, labels, picking, orthographic views and grids, colormaps, point clouds and their streaming, glyphs, weighted transparency, export, view shadows, cooked assets and shader packs, scene files, animation playback, attachments and root motion, particles and decals.
- The render graph from C (C API 1.17): a C program or a binding builds its own frame with `rasm_render_graph`, RASM's passes (shadows, scene, MSAA resolve, TAA, bloom, tone map, UI) and passes of its own, each a C function the graph calls with a `rasm_commands` that records draws, dispatches (indirect too), push constants, viewports, scissors, barriers and GPU timers, valid only during the call. Also buffers, pipelines from Slang source or SPIR-V (with a blend mode, depth and a topology), bindless slots, a render target's textures and the GPU timers. Calls that would start a frame or free what it uses are refused inside a pass callback, and destroying a renderer detaches its graphs. Example `33_c_render_graph`; a Python ctypes pass in the CI smoke test. C++: `Renderer::createShader` compiles one Slang entry point for a `PipelineDesc` of your own (#116).
- Debug views and the buffer inspector from C (C API 1.18): `rasm_set_debug_view`, `rasm_get_debug_view`, `rasm_set_culling_frozen`, `rasm_set_meshlet_path`, `rasm_get_meshlet_path`, `rasm_set_inspection` and `rasm_get_inspection`; `Renderer::getDebugView` in C++. `examples/33_c_render_graph --debug-view normals` (#117).
- Dear ImGui from C and bindings (C API 1.19): `rasm_set_ui_callback` runs a C function each frame between ImGui's `NewFrame` and `Render`, with the rules of a pass callback, and `rasm_get_ui_texture` gives a texture's `ImTextureID`. RASM ships no ImGui wrapper: a binding's own Dear ImGui (cimgui, ImGui.NET, imgui-rs) checks its layout with `rasm_check_imgui_layout` (`IMGUI_CHECKVERSION`'s sizes, an error naming the first difference instead of an assert), takes RASM's allocator and context (`rasm_get_imgui_allocator_functions`, `rasm_get_imgui_context`, `rasm_get_imgui_version`) and draws into RASM's frame. `Renderer::getUiContext` in C++. `examples/33_c_render_graph` draws a window with sliders through cimgui when built with `-DRASM_C_IMGUI_EXAMPLE=ON`, which downloads cimgui for the example and the tests only; `tests/c_api/ctypes_smoke.py --cimgui` draws one from Python (#118).

### Tooling, docs and CI

- CI on Windows and macOS for every pull request: Debug and Release builds and unit tests, golden-image tests on lavapipe (Windows), a check that nothing links the Vulkan loader, the C UI example on lavapipe, a renderer built with `-DRASM_SLANG=OFF` that draws from a cooked shader pack, and an install check with C++ and C consumers and a Python (ctypes) smoke test of the C API (#32, #57, #74, #118, #120).
- About 520 unit tests (doctest, no GPU) and 67 golden images.
- Every example runs headless: `--headless --frames N --out frame.png` (#75).
- Warning-free builds, clang-tidy and ASan/UBSan presets (#44).
- Tracy profiling zones and GPU timers.
- HTML documentation in `docs/`: an API reference, and 88 concept guides with interactive figures, checked against the code by `docsync.py` (#111).
- 40 examples, from `00_hello_scene` to `39_decals`.
- A README with a gallery, the RASM logo, and community files: `CONTRIBUTING.md`, `CODE_OF_CONDUCT.md`, `SECURITY.md`, issue forms and a pull request template (#111, #113).

### Changed

These change behaviour or break code for anyone who built against `main` before 0.1.0.

- Dear ImGui is built with `IMGUI_DISABLE_OBSOLETE_FUNCTIONS` (the overlay port `ports/imgui`), the layout of cimgui's headers, so bindings share RASM's context. **This can break C++ code that uses ImGui's obsolete names** (for example `io.FontGlobalScale` or `ImGuiIO::GetClipboardTextFn`): use the current names (`style.FontScaleMain`, `ImGuiPlatformIO::Platform_GetClipboardTextFn`). An application of an installed RASM must link a Dear ImGui of the same version built with that define; when it does not, the engine logs which struct size differs and keeps the UI off instead of asserting (#118).
- The error of a call refused inside a callback says "this renderer is recording a frame: call it outside the pass and UI callbacks" (#118).
- `MAX_GPU_TIMERS` is 256 (was 64), since a frame with shadowed views has more passes (`D21`) (#117).
- With `cookedRoot`, `loadEnvironment` looks its `.hdr` up in the package like a model: a package cooked without it logs a warning and loads the source, or fails under `cookedOnly`. Cook the environment too (`--environment`) (#122).
- The shader pack format is version 2 (a second index by name, entry point and defines; the engine version; the struct layouts): a pack cooked before is refused with "cook it again" (#122).
- **`AnimationPlay::loop` is an `AnimationLoop`, no longer a `bool`.** Code that sets `.loop = true` or `.loop = false` no longer compiles: write `.loop = rasm::AnimationLoop::REPEAT` or `.loop = rasm::AnimationLoop::CLAMP`. The C API keeps `loop` and adds `loop_mode`, so C callers need no change (#123).
- `playAnimation` on an entity that already plays replaces only the clips of the play's layer (layer 0 by default), as before for a one-layer entity; `stopAnimation` drops every layer's clips (#123).

### Fixed

- A point cloud drawn after other scenes could lose the device (a page fault on an RTX 3060, a crash on lavapipe): the point resolve's empty pixels, which `discard` leaves running as helpers, read the point of instance row 0, a mesh there, and followed it out of the point buffer (`B39`) (#115).
- A scene with no light crashed on lavapipe: its light loops indexed a null pointer, which lavapipe loads even for a loop of 0 lights (`B38`) (#115).

### Known limits

- Vulkan 1.4 only; Metal, Direct3D 12 and WebGPU backends are planned.
- Only FIFO (vsync) present mode, as a workaround for a crash on NVIDIA (`B21`).
- Point clouds and glyphs cast no shadows (`D50`, `D52`), and point clouds cannot be drawn see-through (`D54`); the environment light is not shadowed (`D23`).
- Text is laid out without shaping, so scripts such as Arabic do not join (`D46`).
- An export draws no view shadows (`D58`).
- Scene files name assets by their files and hold no frame setup such as views, render graphs or anti-aliasing choices (`D61`, `D63`).
- Root motion moves entities by translation only (`D64`), and particle collision sees one view's depth of two frames before (`D67`).
- See [`docs/code_review.md`](docs/code_review.md) for the full list.

[Unreleased]: https://github.com/adel-elmala/rasm/compare/v0.1.0...HEAD
[0.1.0]: https://github.com/adel-elmala/rasm/releases/tag/v0.1.0
