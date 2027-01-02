# Changelog

All notable changes to RASM are documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and RASM follows [Semantic Versioning](https://semver.org/spec/v2.0.0.html). Before 1.0.0 the C++ API can change in any minor release. The C API (`include/rasm/rasm_c.h`) has its own version (`RASM_C_API_VERSION`) and stays compatible within a major version: a minor version only adds to it.

## [Unreleased]

### Added

- `EngineConfig::occlusionMinDraws` (1024): a view with fewer draws skips occlusion culling, which would cost it more than it saves. In the C API, `rasm_renderer_config::occlusion_min_draws`.
- Ambient occlusion: corners and the places under things are darker, as less of the sky reaches them, and polished surfaces no longer mirror a sky that something hides. Off by default (`EngineConfig::ambientOcclusion`, `View::ambientOcclusion`, `setCameraAmbientOcclusion`).
- Environment shadows: the sky no longer lights a room through its roof. A grid around the camera finds how much of the sky each place sees, and follows what moves over a second. Off by default, and a view without them pays nothing (`EngineConfig::environmentShadows`, `View::environmentShadows`, `setCameraEnvironmentShadows`). Scene files keep them. In the C API (now 2.8), `rasm_environment_shadows` and `rasm_render_graph_add_scene_passes_with_effects`.
- Auto exposure: a camera measures how bright its image is and adapts, as an eye does. Off by default (`setCameraAutoExposure`).
- A sky for every hour: `createSky` makes an environment from the sun's direction, the haze and the height, and `updateSky` moves the sun. `getSunColor` gives the sun's light the color the air leaves it. Scene files keep it. In the C API, `rasm_create_sky` and its siblings. Example `41_sky`.
- Fog by distance and height (`setSceneFog`): it fills a valley and leaves the towers, and the scene's sky lights it. Off by default, and a scene without it pays nothing. Scene files keep it. In the C API (2.6), `rasm_set_scene_fog`.
- Soft shadows (`ShadowDesc::lightSize`): a light with a size makes edges that are sharp where the caster stands and soft far from it, for the sun, spot and point lights. Off by default, and a view without them pays nothing. In the C API (2.7), `rasm_shadow_desc::light_size`.
- Root motion that turns: with `setRootMotion`'s `turn`, a clip that walks a curve or turns on the spot turns its entity too (`D64`). In the C API, `rasm_set_root_motion_with_turn` and `rasm_take_root_motion_with_turn`.
- `apps/fox_game`, a small game to play, to read and to start from (`-DRASM_BUILD_GAME=OFF` leaves it out): a fox lights five lanterns in a ruin until the sun rises. It has a character that runs, jumps and slides along walls, a camera that stays out of them, and enemies of smoke that see, chase and give up. It uses particles, decals and every effect above, and its sounds are computed in code and played by miniaudio, which only the game uses (the vcpkg feature `game`). `--demo` plays it alone, and `--wav` writes its sound to a file.
- Sockets: a named empty node under an animated one is kept at import, so `findAnimationNode` finds it and `attachEntity` can hang a sword on it (`D66`). Models must be cooked again for it.
- Filled sections: where a camera's clip planes cut a closed mesh, the cut shows the part's color under hatch lines, as on a technical drawing (`setCameraSectionFill`). Off by default, and a camera without it pays nothing. Scene files keep it. In the C API (now 2.10), `rasm_set_camera_section_fill`. Models must be cooked again for it.
- Three guides run RASM in the page: [shadows](docs/guides/cascaded-shadows.html), [many lights](docs/guides/clustered-lighting.html) and [anti-aliasing](docs/guides/msaa.html). The new example `43_guide_labs` draws their scenes.

### Changed

- A glTF mesh that several nodes place is in the geometry pool once, so an assembly of many equal parts loads faster and takes a small part of the memory (`P17`). Models must be cooked again for it.
- RASM starts on the system's own backend: Metal on a Mac, Vulkan on Windows and Linux, WebGPU in a web page. `Backend::DEFAULT` is the new default of `preferredBackend`, in place of `VULKAN`, and when a backend does not start, the next one of the build is tried. `RenderContext::getBackend` says which one runs. In the C API (2.9), `RASM_BACKEND_DEFAULT` and `rasm_get_backend`. An application that hands over its own SPIR-V must name `VULKAN`.
- The Metal backend is in every build on a Mac (`RASM_METAL` is on by default there, and so is the vcpkg port's `metal` feature).
- `takeRootMotion` returns a `RootMotion`, the travel (`translation`) and the turn, in place of the travel alone.
- The mips of a cut-out texture keep how much of it shows, so leaves and fences no longer get thin at a distance (`D25`). Models must be cooked again for it.
- Shadow maps are drawn without occlusion culling, which cost more than it saved in every scene measured. With `occlusionMinDraws`, a frame of Sponza takes 40 % less GPU time than in 0.3.0, one of FlightHelmet 60 % less, and one of 1,000 separate objects about 40 % less.
- A directional light's shadow is drawn faster: a cascade's map takes only the objects whose shadow can reach the part of the view it serves. The picture does not change. The Bistro street takes 26 % less GPU time a frame.
- Weighted see-through surfaces, glyphs and particles are drawn in one pass of their own, and a frame whose depth nothing reads does not store it. On a Mac, a frame full of smoke takes up to 2.5 % less GPU time (`P36`, `P13`). `RenderGraph::Pass::beforeRendering` takes the place of `restartsRendering`.
- Shadow maps read less of each vertex: the Bistro street takes another 4 % less.
- Opaque objects with plain materials (PBR, one UV set, no texture transform) are drawn by a shader without the code for the rest: 5 to 15 % less GPU time a frame in the scenes measured. It is chosen by itself, and the picture does not change.
- A point cloud in an octree is drawn faster: its coarse nodes take the compute path too. All 10.65 million points of the Autzen scan take 3.6 ms a frame in place of 6.0 (Metal, M4 Pro). The picture does not change.
- Small points take the compute path on every GPU, not only where it has 64-bit atomics: in web pages, and on an M1 or an M2. A page with 1.5 million points takes 9 ms a frame in Chrome in place of 19, and 7 in place of 43 in Safari's engine (M4 Pro). The viewer's page now draws scans as densely as the desktop app.
- Scenes with many lights are drawn faster: a light that does not reach a pixel is no longer shaded there. A test scene with 1000 lights takes 3.8 ms a frame in place of 5.4 (Metal, M4 Pro). The picture does not change.
- Web pages are drawn faster: an opaque material's textures are found without a search. Sponza takes 2.1 ms a frame in Chrome in place of 2.4 (M4 Pro).

### Fixed

- `exportView` draws the view's shadows (`D58`).
- On Metal, every GPU time of a frame read 0 when one of its timers had nothing to measure, as in `38_particles`.
- The simplified meshes that are drawn at a distance keep a surface's shading: folds in cloth and curved wood no longer turn smooth or blotchy close to the camera (`B65`). Models cooked with an earlier version must be cooked again.
- With `EngineConfig::occlusionCulling` off, each view logged a wrong error about its depth (`B62`).
- In Safari, picking found nothing and could drop the frame that asked: clicking a point in the viewer, and zooming toward the pointer, now work there as in Chrome (`B64`).
- One very bright pixel no longer makes a bloom that flashes as it comes and goes (`B70`). Very small lights glow less for it.
- Particles stay whole after a frame in which the GPU memory for their step could not be had (`B69`).

## [0.3.0] - 2026-12-28

The first application built on RASM, a viewer for LiDAR scans, and RASM in the browser. The API drops the names the viewer showed to be wrong.

### Upgrading from 0.2.0

- `find_package(rasm 0.2)` does not accept 0.3: write `0.3`.
- **The C API is 2.0.** A program built with a 1.x header gets `RASM_ERROR_VERSION`: build it against the new `rasm_c.h`, with the table under [Changed](#changed). **Check every `loop` of `rasm_animation_play`:** `RASM_TRUE` still compiles, but means `CLAMP` now, and `REPEAT` is 0.
- **Passes of your own:** what they call moved from `Engine` and `Renderer` to `RenderContext`, and the low-level API has new names in place of Vulkan's. Two tables under [Changed](#changed) give each old name and its new one.
- `FrameStats::cpuFrameMs` is `frameMs`.
- **The mouse buttons are swapped:** left moves and right turns. `setCameraButtons` puts them back.
- **An orbit camera's wheel zooms toward the pointer**, no longer toward the center.
- On WebGPU, a shader of yours that reads a storage image with `getStorageImage` must read it as a sampled texture in a later pass.
- **Cook your shader packs again.** A pack belongs to the RASM version that made it. Cooked models still load.
- `rasm-cook shaders --target wgsl|msl` writes a pack; the report it wrote before needs `--check`.

### Added

- A point cloud viewer, `apps/viewer` (`-DRASM_BUILD_VIEWER=OFF` leaves it out): drop a LAS or LAZ file on its window and look around in it, in the file's own coordinates. It is the start of the application that [apps/viewer/README.md](apps/viewer/README.md) describes.
- The viewer as a [web page](https://adel-elmala.github.io/rasm/live/rasm_viewer.html): open a LAS or LAZ file from your computer, which stays there, or a COPC file from a web address, also with a link (`?scan=`). Workers of the browser read and unpack the points.
- The viewer says where a scan is on Earth, in longitude and latitude: from UTM and other Transverse Mercator systems, Lambert Conformal Conic, Web Mercator and Earth-centered coordinates. For a scan without a system you can choose its UTM zone.
- The viewer draws a map under the scan: OpenStreetMap's, or that of another service whose tile address you give (`--map`), with its credit in the corner. A button turns it off. The desktop app keeps the images on the disk for as long as the service says.
- The viewer's map follows the ground: hills from Terrain Tiles on AWS, or from another service of Terrarium images (`--terrain`), moved to fit the scan and shaded. A button makes the map flat.
- The viewer colors a scan by height, intensity or class, with a legend that names the classes (`--color`).
- The viewer cuts a scan with a box and a plane, moved with handles in the picture or sliders in the panel (`--cut box|plane`).
- The viewer measures between points you click: distances, height differences and areas, from above and along the slope, in the file's units (`--measure`).
- The viewer counts the points that the cut keeps, by class: every point of the file, not only the drawn ones (`--count`).
- The viewer copies a link that opens the same view, with its coloring, cut and measurements, and saves the picture as a PNG (`--link`, `--print-link`, `--image`).
- The viewer as a download for macOS and Windows on the release page: `tools/package_examples.py` packs it beside the examples.
- A guide on [measuring in a scan](docs/guides/measuring.html), with labs.
- `TileStreamer::addScene` and `updateCuts`: one streamer for views that need other detail, as a main view and a map beside it. Each scene has its own tiles to draw, and a tile that several want is loaded once (C API `rasm_tile_streamer_add_scene`, `rasm_tile_streamer_update_cuts`; `D43`). `24_map_tiles` uses it for its corner map.
- `Renderer::takeCameraInput`: the frame's camera input for an application's own rig, with what the view shows under the pointer (`CameraInput::point`), so its pans and zooms work as those of the engine's cameras. `restartCameraInput` goes with it, for a camera that gets another pose. C API: `rasm_take_camera_input`, `rasm_camera_input_state_restart`, and `rasm_camera_input.has_point`, `point` and `aspect`.
- Clip planes on a camera: `Renderer::setCameraClipPlanes` cuts its views and picks with up to 8 planes (`rasm/clipPlanes.h`), and `makeClipBox` makes a box's six. They cut meshes at the pixel and point clouds by the point, on every backend. `Material::clipped = false` keeps a material whole. In scene files too, and in C API: `rasm_set_camera_clip_planes`, `rasm_get_camera_clip_planes`, `rasm_make_clip_box`, `rasm_material_desc.clipped`.
- A guide on [clipping planes](docs/guides/clipping-planes.html), with three labs.
- Up to three scalars for each point of a chunk (`PointCloudChunkDesc::scalarCount`), and `PointMaterial::scalar` picks the one that colors them, so a switch from height to class changes only the material. `PointCloudLoadOptions::moreScalars` and a `CopcFile::readNode` with options read them from a file. C API: `scalar_count`, `point_scalar`.
- `getColormapColor` (`rasm/colormap.h`): a preset's color at a position, for a legend.
- A guide on [map tiles from the web](docs/guides/web-map-tiles.html): the pyramid of images, which of them a view needs, the ground's heights, and how to be a good guest of the server.
- A guide on [map projections](docs/guides/map-projections.html): how the x and y of a scan become a place on Earth, with three labs.
- `PointCloudData::coordinateSystem` of a LAS file before 1.4 also says in which unit the heights are, when its GeoTIFF keys do.
- `readPointCloudFile` (`rasm/assetLoader.h`): `loadPointCloud` for a program without a loader or a renderer.
- `CopcFile::getNodeRange`: where a node's bytes are in the file, to fetch them before `readNode` asks for them.
- `CopcFile` (`rasm/copcFile.h`): opens a COPC scan, a LAZ file sorted into an octree, without reading its points, and reads one node at a time on any thread. A scan larger than memory opens as fast as a small one. The viewer streams COPC files with it.
- `CopcFile::open` with a `CopcSource`: a COPC scan from anywhere that can give a range of its bytes. The viewer opens one from a web address with it, and downloads only the parts in view: 26 MB of a 2 GB scan for its first picture.
- `writeCopcFile` (`rasm/copcWriter.h`): sorts a LAS or LAZ file of any size into a COPC file, on all cores and in about 1 GB of memory, with progress and cancel (`D51`). The viewer sorts every other scan with it once, into the user's cache folder, and opens the copy from then on.
- `PointCloudLoadOptions::headerOnly` and `PointCloudData::pointCount`: what a LAS or LAZ file says about itself, without reading its points.
- `measurePointSpacing` is public: the spacing a point chunk gets by itself, to cap it for a node of your own octree.
- `InputEventType::FILE_DROP` and `InputEvent::path` (C API `RASM_INPUT_EVENT_TYPE_FILE_DROP`, `rasm_input_event.path`): a file dropped on a window of the SDL platform.
- `PointCloudData::error` says why `loadPointCloud` could not read a file.
- WebGPU on macOS (`-DRASM_WEBGPU=ON`), through Dawn's Metal backend: every example and every image test runs, headless or in a window. It has no GPU timers there (`D82`). `RASM_WEBGPU_BACKEND` also takes `metal`. The vcpkg port's `webgpu` feature builds there too.

- Shader packs for WebGPU and Metal: `rasm-cook shaders --target wgsl|msl`, and `TARGET wgsl|msl` of `rasm_cook_shaders`. With one, a RASM built without Slang draws on them, and a first start on WebGPU takes a third of the time (`D81`).

- `NativeWindowType::CANVAS` (C API `RASM_NATIVE_WINDOW_TYPE_CANVAS`): a web page's canvas, named by its CSS selector, and the `web` preset, which builds RASM and examples 21, 24, 28 and 40 as pages with Emscripten. It runs in Chrome and in Safari (26, on a Mac; built with `RASM_WEB_SUSPEND=ASYNCIFY`). In Safari prefer TAA: MSAA is about 20 times slower there (`P56`).
- The `Engine` in a web page, with `PlatformType::NATIVE` and the page's canvas. Example 24's map and example 28's point cloud run there from the same `main.cpp`, and `tools/web_site.py` puts the pages into a folder a web server can serve. They are online with the docs: [a map](https://adel-elmala.github.io/rasm/live/24_map_tiles.html), [a point cloud](https://adel-elmala.github.io/rasm/live/28_point_cloud.html) and [a glTF model](https://adel-elmala.github.io/rasm/live/40_web_model.html).
- The `AssetLoader` in a web page: files are fetched from URLs into the page's in-memory file system and load as anywhere else (`examples/40_web_model`, `examples/webPage.h`). Without threads a load runs on the main thread, jobs for about 4 ms a frame, at least one.
- `24_map_tiles` hands its camera over when you drag or turn the wheel, and `40_web_model` opens a window on a desktop.
- `-DRASM_VULKAN=OFF` builds RASM without the Vulkan backend and its libraries (volk, vk-bootstrap, VMA), for a program that runs on another backend only.

### Changed

- **`FrameStats::cpuFrameMs` is now `frameMs`** (`C14`). It is the time from one frame to the next, so with vsync it is the display's refresh interval and not the CPU's work, which is `cpuWorkMs`. The `--stats` file of the examples has the new name too.
- **The C API is version 2.0** (`include/rasm/rasm_c.h`): it drops the second names and the rules for older callers that versions 1.1 to 1.39 had kept. A program built with a 1.x header gets `RASM_ERROR_VERSION`. To move one over:

  | 1.x | 2.0 |
  |---|---|
  | `rasm_transform` with a float position, and `rasm_transform_d` | one `rasm_transform`, with a `rasm_dvec3` position |
  | the functions that end in `_d` (`rasm_update_transform_d`, `rasm_camera_rig_create_d`, ...) | the same names without `_d` |
  | `rasm_get_light_position_d`, `rasm_set_light_position_d` | `rasm_get_light`, `rasm_update_light` |
  | `position` + `position_d` of a light, `track_ball_center` + `track_ball_center_d` of a camera controller | `position`, `track_ball_center`: a `rasm_dvec3` |
  | `format` and `more_color_formats[3]` of `rasm_render_target_desc` | `color_formats[RASM_MAX_COLOR_ATTACHMENTS]` |
  | `rasm_get_render_target_texture(renderer, target)` | `rasm_get_render_target_color(renderer, target, 0)` |
  | `loop` (a bool) and `loop_mode` of `rasm_animation_play` | `loop`, a `rasm_animation_loop`: `REPEAT` is 0, `CLAMP` 1, `ONCE` 2, `PING_PONG` 3; `FROM_FLAG` is gone. **Check every use:** `loop = RASM_TRUE` still compiles, but 1 is now `CLAMP`, and `RASM_FALSE` is `REPEAT` |
  | `loop_mode` of `rasm_animation_state` | `loop`, with the same numbers |
  | `reserved`, `reserved_2` of `rasm_material_desc` | gone |
  | `cpu_frame_ms` | `frame_ms` |
  | `rasm_get_buffer_device_address`, `RASM_BUFFER_USAGE_DEVICE_ADDRESS` | `rasm_get_gpu_reference`, `RASM_BUFFER_USAGE_GPU_REFERENCE` |

- **What a pass of your own needs is now on `RenderContext`**, which the pass callback already gets as `ctx`, and no longer on `Engine` and `Renderer` (`D87`). A callback needs no reference to the engine any more. Outside a callback, call them on `engine.getRenderContext()`.

  | Before | Now |
  |---|---|
  | `engine.getCurrentFrameResources().commandBuffer` | `ctx.getCommandBuffer()` |
  | `engine.getBindlessTextureIndex(texture)` | `ctx.getBindlessTextureIndex(texture)` |
  | `ctx.bindDescriptorSet(commandBuffer, pipeline, engine.getBindlessDescriptorSet(), 0)`, with either `getBindlessDescriptorSet()` | `ctx.bindTextures(commandBuffer, pipeline)` |
  | `engine.addBindlessTexture(set, texture, ...)`, `ctx.updateBindlessDescriptorSet(set, texture, ...)` | `ctx.addBindlessTexture(texture, ...)` |
  | `engine.getRenderTargetTexture(target)`, and `getPreviousRenderTargetTexture`, `getRenderTargetDepthTexture`, `getRenderTargetStorageIndex` | the same names on `ctx` |
  | `ctx.updateBindlessStorageImage(set, slot, ...)`, `ctx.addPassStorageImages(commandBuffer, set, ...)` | the same without `set` |
  | `rasm::FrameResources` | gone: it is the renderer's own |

- **The low-level API no longer uses Vulkan's words** (`D69`), and descriptor sets are gone from it: RASM has one set of textures, and `bindTextures` binds it.

  | Before | Now |
  |---|---|
  | `getBufferDeviceAddress(buffer)`, `BufferUsage::DEVICE_ADDRESS` | `getGpuReference(buffer)`, `BufferUsage::GPU_REFERENCE` |
  | `transitionImageLayout(...)` | `transitionTexture(...)` |
  | `TextureUsage::PRESENT_SRC`, `TRANSFER_SRC`, `TRANSFER_DST` | `PRESENT`, `COPY_SOURCE`, `COPY_DESTINATION` |
  | `TextureUsage::TRANSIENT_ATTACHMENT`, `INPUT_ATTACHMENT` | gone: nothing used them |
  | `PipelineDesc::descriptorSetLayout`, `getBindlessDescriptorSetLayout()` | gone: every pipeline can read the bindless textures |
  | `createBindlessDescriptorSetLayout`, `createDescriptorPool`, `allocateDescriptorSet`, and their descs, handles, `DescriptorType` and `MAX_DESCRIPTOR_TYPES` | gone |

- The first start on Metal is faster: Apple's compiler gets a seventh of the shader text. The viewer's longest first frame goes from about 4 s to 1.5 to 2 s on an M4 Pro, and a Metal shader pack from 506 MB to 69 MB (`P58`). Starts with RASM's shader cache in place and frame times are the same.
- The left mouse button moves the picture and the right one turns it, in place of the other way around (`CameraButtons`' defaults, and C's `rasm_camera_buttons_init`). Shift with the left button turns too. In a web page one finger moves the picture and two turn it. For the buttons of before: `setCameraButtons({.left = ORBIT, .right = PAN, .shiftLeft = PAN})`.
- Every orbit camera with a perspective view moves and zooms at what is under the pointer: what you grab stays under the mouse, and the wheel goes toward it, not toward the center. Before, a drag after a zoom could hardly move the picture (`D104`). RASM asks a small pick for it when a drag starts or the wheel turns. An application's own rig gets it with `Renderer::takeCameraInput`.
- On WebGPU a shader only writes storage images: reading one through `getStorageImage` no longer compiles there, so RASM does not need the `texture-formats-tier2` feature, which Safari lacks (`D76`). Read the texture as a sampled one in a later pass.
- On WebGPU the frame's reads of GPU results (stats, picks, readbacks) no longer wait for a mapping of their own: in Chrome on a Mac the CPU work of example 21 is 0.9 ms a frame in place of 1.3 (`P43`).
- A shader pack holds equal shaders once. The pack of the web pages is 73 MB, not the 153 it would be with the shaders of clipped views.
- `rasm-cook shaders --target wgsl|msl` writes a pack. The report it wrote before needs `--check`.
- In Chrome on a Mac the scene's pixels take a tenth of the time (example 21: a frame 2 ms in place of 24), because a texture lookup's cases no longer return from inside a switch (`P55`).
- WebGPU reads only the scene data a shader uses, not all of it for each field: on a Mac the first start of `02_gltf` with no cache takes 12 s in place of 61, and a frame 8 to 11 % less (`P54`).
- The three pages of the engine tour (the big picture, one frame, the GPU scene) have worked examples with real numbers, labs with tasks, common mistakes and questions, and describe all four backends and the web page.
- The other 15 foundations guides (graphics APIs, the swapchain, synchronization, memory, jobs, caches, the C ABI, and Direct3D 12, WebGPU and Metal) have the same parts. The three backend pages explain their API first, and no longer tell how RASM's backends were built.
- The other 13 GPU data guides (GPU memory, buffer addresses, struct layout, bindless textures, mipmaps, color spaces, mesh simplification, and how assets, tiles and scenes are loaded, cooked and saved) have the same parts. Color spaces and mesh simplification each have a new lab.
- The 12 guides on maps and visualization (coordinate spaces, projection, cameras, large worlds, picking, point clouds and their octree, glyphs, vectors, text, several views, tiled export) have the same parts. Vector lines have a new lab about lines thinner than a pixel.
- The guide index has four reading paths of about ten guides each: your first renderer, maps and point clouds, games, CAD and engineering tools.

### Fixed

- An orthographic zoom kept the point under the pointer only when the camera's box had the view's shape, and a pan moved at the wrong speed otherwise. `CameraInput::aspect`, which `takeCameraInput` fills in, tells the shape now (`D49`).
- A damaged LAZ file of the point formats of LAS 1.4 could crash or hang `loadPointCloud`: LASzip trusted its sizes and its table of chunks. Each chunk is checked first now (`B61`).
- A LAS file with a broken extended record could keep `loadPointCloud` reading for ever, and one whose LASzip record or scale is broken is refused with a reason.
- `PointCloudData::coordinateSystem` was empty for LAS files that name their system with GeoTIFF keys, as most files before LAS 1.4 do. RASM makes the WKT from the keys now, and `writeCopcFile` writes it into the sorted file. So the viewer turns such an Earth-centered scan upright, and refuses such a file in degrees (`D94` lists what is not known yet).
- `29_point_streaming` started with a relative path could not read the scan it had just written.
- A Windows build could fail now and then with "Permission denied" when several examples finished linking at once and copied the same DLL into one folder: they now copy one at a time.
- A `geometryPoolPoints` larger than the device's largest buffer (128 MiB on some that run WebGPU) made every point cloud fail to load: it is lowered to that now, and `getConfig` gives the size.
- On WebGPU `TileStreamerConfig::memoryBudget` counts the tiles' textures: `getTextureMemoryBytes` returned 0 there (`D86`).
- A tile that needs more room than `TileStreamerConfig::maxDropsPerFrame` drops give loads: its room is freed over several updates. Before, a large tile among small ones waited for ever once the budget was full, so `24_map_tiles` drew one of its landmarks on the flight (`B60`).

## [0.2.0] - 2026-12-25

Four backends in one release: Vulkan, Direct3D 12, Metal 4 and WebGPU. Linux builds, glTF models load as the specification asks, and RASM comes as a vcpkg port and as prebuilt examples.

### Upgrading from 0.1.0

- **The Tracy profiler is off** unless you configure with `-DRASM_TRACY=ON` or use a preset. A program built with it opens a network port.
- **`getMaterial` returns a copy.** Code that kept the reference to see later changes must call it again.
- **`updateBindlessDescriptorSet`, `addBindlessTexture` and `getBindlessTextureIndex` return a bindless index, no longer a slot.** The two are the same number on Vulkan only. Pass the index to shaders as it is. To ask for any free slot, pass `ANY_BINDLESS_SLOT` (the default), not `MAX_BINDLESS_TEXTURES`.
- **Your own shaders** that include `core.slang` or `gpuPtr.slang`: write `(*p).field` in place of `p->field`, read textures with `getTexture(index)`, and declare no bindless array yourself. The library functions no longer take the texture arrays, and `getInstanceIndex` takes the entry point's `SV_InstanceID`.
- **Cook again.** Shader packs of 0.1.0 are refused with a message. Cooked models still load, but keep the old smooth normals and samplers until you cook them again.
- **Models can look different, and right:** a mesh without normals is lit flat, `wrapT` and `minFilter` are followed, and 16-bit normal maps keep their bits.
- `find_package(rasm 0.1)` does not accept 0.2: write `0.2`.
- The C API is 1.33. A program written for 1.27 runs with it unchanged.

### Added

- `FrameStats::cpuWorkMs` (C API 1.28 `cpu_work_ms`): the frame's CPU time without its waits for the GPU and the swapchain, which `RenderContext::takeCpuWaitMs` sums. A frame bound by the GPU waits most of `cpuFrameMs`, which hid the CPU's own work.
- Examples take `--stats <file.json>` and `--stats-warmup N`: no validation or UI, 1920 x 1080, and each frame's GPU frame, CPU frame and CPU work times written as JSON.
- `FrameStats::cpuThreadMs` (C API 1.29 `cpu_thread_ms`): the CPU time the thread that runs the frames was scheduled for since the last frame, so waits and other processes add none; `--stats` writes it and `perf_compare.py` reports it.
- `shaders/lib/gpuPtr.slang`: `GpuPtr<T>`, the 64-bit GPU reference each graphics API reads its own way (`T*` on Vulkan, with the same SPIR-V), and per-API helpers for the draw and instance index and the bindless textures (phase 6, `D12` part 1). `tools/spirv_compare.py` proves a shader refactor leaves every Vulkan shader as it was.
- The DXIL shader target (phase 6, `D12` part 2): `rasm-cook shaders --target dxil` compiles every shader of the warm-up list to DXIL, shader model 6.6, and checks its structs against the C++ ones; `tools/dxil_check.py` runs it in a process per hardware thread (`rasm-cook shaders --shard i/n`), and CI does it on Windows. It needs DXC, which the new CMake option `RASM_D3D12` (off by default; the `d3d12` vcpkg feature, `directx-dxc`, and since PR 5 `directx-headers`, `directx12-agility` and `d3d12-memory-allocator`, which an installed RASM built with it finds with `find_dependency`) puts next to each executable. A shader pack's header names its target, and a renderer refuses a pack of another one.
- `shaders/lib/gpuPtr.slang`: `storeField` and `atomicAddField`, `atomicMinField`, `atomicMaxField`, `atomicCompareExchangeField`, `atomicAddElementField` for a store to, or an atomic on, one field through a reference (the field's name for SPIR-V, its byte offset for DXIL); `atomicMax` on a `GpuPtr<uint64_t>`; and the texture types `BindlessTexture` and `BindlessCubeTexture` for functions that take a texture.
- Examples, `rasm_image_tests` and `tools/image_tests.py` take `--backend vulkan|d3d12|metal|webgpu` (`EngineConfig::preferredBackend`, `RendererConfig::preferredBackend`, C `preferred_backend`). A backend the build does not have stops the start with one error that says so.
- The Direct3D 12 backend's bring-up (phase 6, PR 5), in a build with `-DRASM_D3D12=ON` (Windows) and picked with `--backend d3d12`: the Agility SDK 1.619 loaded from a `D3D12` folder beside the executable (copied there by the build, installed beside the C API's libraries), shader model 6.6, resource binding tier 3 and enhanced barriers or one error that names what the GPU lacks, the debug layer and GPU-based validation with `enableValidation`, D3D12MA, one root signature, render targets, readbacks, full-screen passes, timestamps and a DXGI flip-model swapchain. The environment variable `RASM_D3D12_WARP` runs it on WARP (a `d3d10warp.dll` of the `Microsoft.Direct3D.WARP` NuGet package).
- Image tests `backend_present`, `backend_clear` and `backend_fullscreen`: a `RenderContext` alone clears, draws a full-screen pass with push constants and presents through a hidden window, on any backend, against new lavapipe goldens. `tools/image_tests.py --backend d3d12 [--warp]` runs them on D3D12 (on WARP 1.0.22, fetched pinned by SHA-256, as CI does) and lists the renderer's tests as skipped. `rasm_image_tests --stats` times one of them at 1920 x 1080, and `tools/perf_compare.py --backend d3d12` compares D3D12's frame times with Vulkan's.
- `RenderContext::getIndirectDrawStride`: the bytes from one indexed indirect draw record to the next, the draw's five words last (20 on Vulkan). The engine sizes, addresses and draws every buffer of draw records with it, so a backend with longer records (D3D12's, with root constants first) needs no change above its device (phase 6, PR 4).
- The Direct3D 12 backend runs the renderer (phase 6, PR 6): buffers with raw SRV and UAV views in the shader-visible heap (their GPU references), sampled and storage textures, placed textures for the transient render targets, uploads from the staging ring (256-byte rows), readbacks on any device (padded rows repacked where the device lacks unrestricted copy pitches), compute pipelines, enhanced global barriers, `ExecuteIndirect` draws and dispatches, and a pipeline library in the cache folder. Examples 01 and 04 run on it (`--backend d3d12`), and image tests `render_graph` and `compute` (their graphs) run on D3D12 too, on WARP in CI. The device needs `ExecuteIndirect` tier 1.1 besides shader model 6.6, resource binding tier 3 and enhanced barriers.
- `ANY_BINDLESS_SLOT`: the `slot` argument of `RenderContext::updateBindlessDescriptorSet` and `Renderer::addBindlessTexture` that asks for any free slot, and their default. The argument also takes a bindless index they returned (`D70`).
- The Direct3D 12 backend runs the renderer's GPU-driven scene with its shadows (phase 6, PR 7): the sun's cascades and the local lights' shadows, culling, Hi-Z, light clusters and indirect draws, so examples 02, 05, 06, 09 and 11 (among others) draw on D3D12 what they draw on Vulkan. Where the device has a GPU upload heap (resizable BAR), the buffers the CPU writes each frame are mapped video memory there, as on Vulkan.
- `shaders/lib/gpuPtr.slang`: `loadArrayField(p, field, OFFSET, i, Type)`, an element of an array in a struct at a variable index, which DXIL loads alone instead of copying the whole array to scratch memory (example 09's GPU frame on D3D12: 7.1 → 1.7 ms), and `DXIL_UNROLL`; both leave the SPIR-V as it was.
- `rasm-cook shaders --from <file.rpak>`: keeps the shaders of other packs, so `tools/dxil_check.py` merges its shards into `build/dxil/shaders.rpak`; `rasm_image_tests --shader-pack <file>`, which `tools/image_tests.py --backend d3d12` passes that pack to. D3D12's image tests on WARP take under a minute (53 s here) instead of over 3 minutes, with four scenes more: `helmet_ibl`, `materials`, `many_lights` and `local_shadows`.
- `BufferDesc::gpuAtomics`: with `hostReadable`, a few counters the GPU's atomics add to all frame and the CPU reads once. They stay in memory where those atomics are fast (mapped video memory, or write-combined system memory on D3D12 without a GPU upload heap) instead of cached memory, where each atomic crosses the bus. The culling's stats and a view's weighted range use it: example 05's culling 0.40 → 0.31 ms on Vulkan, 5.3 → 0.31 ms on D3D12 (`P39`).
- Examples take `--stats-timers`: with `--stats`, every GPU timer's time per frame, by name; `tools/perf_compare.py --backend d3d12 --timers` prints them per pass for both backends.
- The Direct3D 12 backend's GPU features (phase 6, PR 8a): mesh shaders (task and mesh pipelines through a pipeline state stream, `DispatchMesh` through `ExecuteIndirect`) where the device has mesh shader tier 1, so `MeshletPath::MESH_SHADERS` and `AUTO` draw meshlets by mesh shaders on D3D12; 64-bit atomics on the heap's buffers (`AtomicInt64OnDescriptorHeapResourceSupported`), so the compute point rasterizer runs; a compute queue with `asyncCompute` and a copy queue for the loads' uploads (`transferQueue`, on by default), the textures a load fills handed to the graphics queue in the `COMMON` layout; and glyphs (`D71`). Image tests of meshlets, mesh shaders, compute points, glyphs, weighted transparency, animation, particles, decals and Sponza run on D3D12 too.
- `shaders/lib/gpuPtr.slang`: `loadElementArrayField(p, e, field, OFFSET, i, Type)`, `p[e].field[i]` loaded alone on DXIL, and `core.slang`'s `getIndirectInstanceIndex(draws, instanceId)`, an indirect draw's instance, which DXIL reads from the draw's own record.
- The Direct3D 12 backend runs every example and every image test (phase 6, PR 8b): each example draws Vulkan's frame on the same GPU up to texture filtering and MSAA's alpha-to-coverage, and CI runs every image test on WARP with the debug layer and GPU-based validation.
- `RenderContext::getMaxStorageBufferSize`: the largest buffer shaders may reach (Vulkan's `maxBufferSize`, D3D12's 512 MiB). `Engine::exportView` keeps a tile small enough that its sum fits it, so example 32's one-tile export draws in tiles on D3D12 (`D72`).
- Shader packs per backend: `"{target}"` in `RendererConfig::shaderPack` (and `--shader-pack`) is the backend's code, `spirv` or `dxil`, so one path names the pack of whichever backend runs (`shaders.{target}.rpak`). `rasm_cook_shaders` takes `TARGET spirv|dxil` and `JOBS <n>` (a `rasm-cook` process per share of the shaders, merged), and example 34 cooks `cooked/shaders.spirv.rpak` and, with `RASM_D3D12`, `cooked/shaders.dxil.rpak` (`RASM_EXAMPLE_DXIL_PACK`), so it reads its shaders from a pack on D3D12 too.
- `RenderContext::copyBuffer`: a buffer-to-buffer copy recorded in a command buffer, which the host sees after the fence. The frame's end copies the GPU's counters into host-cached memory with it (`P42`).
- `tools/image_tests.py --suite pr`: one or two tests per feature and path, as CI runs them on WARP for a pull request.
- `tools/image_tests.py --jobs N`: the tests in N processes at once, a test with those it is compared with (`rasm_image_tests --list` prints each test's group).
- The WebGPU backend's bring-up through Dawn (phase 6, PR 9), in a build with `-DRASM_WEBGPU=ON` (Windows; the `webgpu` vcpkg feature: `dawn` 20260219 with its D3D12 and Vulkan backends, and `directx-dxc`; an installed RASM built with it finds Dawn with `find_dependency`) and picked with `--backend webgpu`: an instance and adapter on the Dawn backend `RASM_WEBGPU_BACKEND` names (`d3d12`, `vulkan`, `null`; lavapipe as a fallback adapter), the adapter's limits, one queue, fences as the queue's futures, push constants as a 16-byte uniform ring bound at a dynamic offset, render targets, readbacks, full-screen passes, timestamps at pass boundaries, and a surface. The overlay port `ports/dawn` builds Tint's SPIR-V writer, which Dawn's Vulkan backend needs and vcpkg's port leaves out.
- The WGSL shader target compiles: the compiler binds Slang's push-constant uniform at group 0, binding 0, and `shaders/lib/gpuPtr.slang` has a first cut of WebGPU's tier B (a reference as two words, storage pools read with `Load<T>`, an atomic pool). `rasm-cook shaders --target wgsl` checks every warm-up shader with Slang, the C++ structs and Dawn's Tint and writes a report; `tools/wgsl_check.py` runs it in shards and sums the causes of the failures.
- `tools/image_tests.py --backend webgpu [--dawn d3d12|vulkan] [--lavapipe]` runs the `backend_*` tests on WebGPU, which CI runs on lavapipe in the Windows job; `tools/perf_compare.py --backend webgpu [--dawn ...]` (and `--backend d3d12,webgpu`) times them against Vulkan, a column per Dawn backend.
- `tools/perf_compare.py`: Release frame times of `main`, a branch and the v0.1.0 reference, built clean in worktrees and run interleaved, with regressions and drift flagged. The plan for the new backends (phase 6) is in `docs/log/development_plan_2026.md`.
- The WebGPU backend binds the renderer's shaders the tier B way (phase 6, PR 10), so examples 01 and 04 run on it (`--backend webgpu`, Dawn on D3D12, Vulkan or lavapipe): every buffer shaders reach is a range of up to 6 storage pools, a GPU reference being the pool's slot and an offset, and the frame's counters (`gpuAtomics`) a range of an atomic pool; compute pipelines and dispatches, indexed and indirect draws (one per record), sampled and storage textures; a pass's textures are a bind group of slots. The scene draws unculled on WebGPU until PR 11. Image tests `render_graph` and `compute` run on WebGPU, as CI does on lavapipe.
- `RenderContext::bindsPassTextures`, `setPassTextures`, `addPassTextures` and `addPassStorageImages`: on WebGPU, which has no bindless textures, the textures and storage images a pass's shaders sample; the render graph names every texture a pass reads, and a pass adds the others it samples. They do nothing on Vulkan and D3D12. `RenderContext::hasIndirectDrawCount` and `hasConservativeDepth`: what tier B lacks.
- `shaders/lib/gpuPtr.slang`: `GroupAtomic` and `groupAtomicLoad`, `groupAtomicStore`, `groupAtomicAdd`, `groupAtomicAddOut`, `groupAtomicMin`, `groupAtomicMax`, `groupAtomicOr` for groupshared counters (`Atomic<uint>` on WGSL), and `getIndexValue(vertexId, vertexOffset)`, the index buffer's value of an indexed draw's vertex on every target; Vulkan's SPIR-V is the same.
- `tools/wgsl_check.py` leaves out the task and mesh shaders (WebGPU has none) and checks the structs in the scalar layout `GpuPtr` reads on WGSL: 216 of the 243 WGSL shaders pass (PR 9: 10 of 291).
- The WebGPU backend runs the GPU-driven scene (phase 6, PR 11), so examples 02, 05, 06, 09 and 11 run on it (`--backend webgpu`, Dawn on D3D12, Vulkan or lavapipe) and draw what they draw on Vulkan and D3D12 within one level. Core WebGPU has no indirect draw count, so the scene is culled into draw slots, a stretch of a run's draws with one material and one geometry: culling counts each slot's visible draws per LOD with atomics and writes the slot's records, min(draws, LODs) instanced indirect draws, which the CPU draws one by one (`cull.slang`'s new `slotMain`). Each slot binds its material's textures as a bind group of their own. The sun's 4 shadow cascades, Hi-Z occlusion culling, LODs, TAA, bloom and sorted see-through draws work; picking, points, glyphs, particles, decals, meshlets, MSAA and point light shadows come with PR 12. The image tests of examples 02, 09 and 11 (`helmet_ibl`, `alpha_modes`, `materials`, `many_lights`, `ktx2`, `cooked_helmet`, `debug_normals`, `taa`, `bloom`, `determinism`) run on WebGPU, as CI does on lavapipe. The WGSL check: 220 of 244 pass.
- `RenderContext::setMaterialTextures`: on WebGPU, a material's textures for the next draws, a bind group beside the pass's; the scene binds them per draw slot. It does nothing on Vulkan and D3D12.
- `MeshGeometry::lodCount`: a sub-mesh's LODs, LOD 0 included.
- The WebGPU backend runs every example (phase 6, PR 12a): picking (a pick culls into the view's draw slots with records and counts of its own), points by triangles (WebGPU has no 64-bit atomics: the compute path stays Vulkan's and D3D12's), instanced glyphs (their cull's header and counts in the atomic pool), particles, decals, weighted transparency, animation, skinning and morph targets, terrain, vector maps and labels, export, several views and windows, MSAA, and point light shadows. A pass binds 12 2D textures of up to 6 samplers, 8 raw ones, 3 cubes, 4 raw cubes (a point light's shadow) and 3 multisampled colors; a material's group a raw slot for its terrain heights or a texture that does not filter. Meshlet runs draw whole on WebGPU, with one warning (`D80`). Every image test runs on WebGPU; CI runs them on lavapipe, a suite per feature on pull requests.
- `shaders/lib/gpuPtr.slang`: `atomicLoad`, a word of a buffer the GPU's atomics write, on every target (a plain load on SPIR-V and DXIL, an atomic one on WGSL).
- C API 1.30: `rasm_buffer_desc::gpu_atomics` (`BufferDesc::gpuAtomics`): a buffer shaders' atomics write, which WebGPU keeps where only atomics reach its words.
- `shaders/lib/gpuPtr.slang`: `atomicExchange` on every target, and `GROUP_UNIFORM` on WGSL (a value every thread of a group read alike, made uniform with `workgroupUniformLoad` so a barrier may follow a branch on it); `core.slang`'s `getSceneDrawIndex(instanceId)`, the index of a scene draw's `DrawInfo` (its instance index on WGSL).
- WebGPU keeps Dawn's blob cache on disk, a file per key in `<cacheDir>/webgpu-<backend>-<vendor>-<device>`: a later run makes its pipelines without Tint and DXC, and the three pipelines of each cull mode share one compile (`P46`). `rasm_image_tests --cache-dir <dir>` (EngineConfig::cacheDir), which `tools/image_tests.py --backend webgpu` passes.
- On a native Dawn, WebGPU takes Dawn's experimental `MultiDrawIndirect` (a draw slot set's records in one call; on Dawn's Vulkan backend only) and timestamps inside passes (GPU timers inside a render pass, and no empty pass per timestamp, `D82`) where the adapter has them; the environment variable `RASM_WEBGPU_CORE=1` keeps to what a browser has.
- `tools/perf_compare.py --on metal` compares revisions on Metal on a Mac. There the CPU is judged by its instructions per frame, because macOS moves a run between fast and slow cores and the CPU times follow (`P52`).
- `SamplerType`: twelve more, for a texture that wraps differently in u and in v, such as `LINEAR_REPEAT_CLAMP` (u's mode, then v's). C API 1.31: `RASM_SAMPLER_TYPE_LINEAR_REPEAT_MIRROR` to `RASM_SAMPLER_TYPE_NEAREST_CLAMP_MIRROR`.
- `Format::R16G16B16A16_UNORM` (C API 1.32: `RASM_FORMAT_R16G16B16A16_UNORM`), for 16-bit images.
- Linux x64: the presets `linux` and `linux-release`, and a CI job on Ubuntu 26.04 that builds everything and runs the unit tests, the image tests on lavapipe and the install check. Vulkan only, and not tried in a window yet.
- `EngineConfig::presentMode` and `RendererConfig::presentMode` (C API 1.33 `present_mode`): `PresentMode::FIFO` (vsync, the default), `MAILBOX` or `IMMEDIATE`, on every backend, with a fallback and a warning where a window lacks the mode. Examples take `--present-mode fifo|mailbox|immediate`.
- `tools/test_report.py`: runs every example without a window and packs the images, messages and GPU facts into a zip for a [platform report](https://github.com/adel-elmala/rasm/issues/new?template=platform_report.yml).
- `tools/package_examples.py`: packs the prebuilt examples into a zip that runs without a build, and `.github/workflows/package.yml` makes the Windows and macOS ones (CMake option `RASM_EXAMPLE_PORTABLE`).
- A vcpkg port, `ports/rasm`, with the features `imgui`, `slang`, `d3d12`, `metal` and `webgpu`; from release 0.2.0 on, this repository is a vcpkg registry (build guide, "With vcpkg"). `tools/check_port.py` checks it.

### Changed

- The examples' bunny model, whose license nobody knew, is replaced by a rubber duck (`assets/models/obj/rubber_duck`, CC0, from Poly Haven), 2 units high.
- Debug builds optimize the third-party code that loads assets (stb, tinygltf, tinyobjloader, and meshoptimizer outside Windows), so examples start faster in Debug: `02_gltf` in 1.2 s instead of 2.2 s, `18_meshlets` in 3.5 s instead of 7.6 s (M4 Pro).
- The Tracy profiler is in a build only with the new CMake option `RASM_TRACY` (`D16`), off by default and on in the presets: its client listens on a TCP port while a program runs. `cmake --install` warns when it is on; configure with `-DRASM_TRACY=OFF` for a program you ship.
- `getMaterial` returns a copy, no longer a reference that `createMaterial` or a load could leave dangling (`B31`). Code that copied it (`auto values = engine.getMaterial(m)`) is unchanged; `const Material &m = engine.getMaterial(...)` still compiles and now stays valid, but no longer follows later changes.
- TAA's push constants hold the whole bindless index of the history it samples, with its sampler's bits on D3D12, and only the slots of the textures it loads texels from (`TaaPushConstants::depthAndTarget`, `history`).
- The animation blend kernel samples a node's three paths in one loop, which WARP's shader compiler takes under GPU-based validation (`B45`); the same samples and images.
- CI: a third job, `d3d12-warp`, builds the image tests and example 34's DXIL pack (in place of the step that ran `tools/dxil_check.py`) and runs the image tests on D3D12 on WARP beside the Windows job: `--suite pr` (26 tests, one or two per feature) on a pull request, all 103 on a push to `main`, a manual run and weekly; the Windows job builds no DXIL pack (`RASM_EXAMPLE_DXIL_PACK=OFF`). Example 34's SPIR-V pack is `cooked/shaders.spirv.rpak` (was `cooked/shaders.rpak`).

- DXIL copies no array in a struct to scratch memory any more but in four small kernels (79 of the 291 shaders did): the particles' curves and lists, the animation blend's tracks and layers, the frustum planes and the meshlets' LODs are read an element at a time, and the small loops over matrix rows, axes and planes are unrolled (`P40`). SPIR-V is the same.
- A mesh pipeline's pixel shader reads its material's textures with non-uniform indices (`RASM_MESH_PIXELS`, `B44`): a wave of it may shade the triangles of several meshlets, so several materials.
- With async compute, a depth an async pass reads (the Hi-Z) leaves its attachment layout on the graphics queue, where it was drawn, instead of on the compute queue.
- Direct3D 12 performance (phase 6, PR 7b; RTX 3060, Release, 1920 x 1080): the GPU frame of examples 02, 05 and 09 is now shorter on D3D12 than on Vulkan, and 11's is 1.28 times Vulkan's (was 1.2 to 3.5 times); the CPU work is Vulkan's on 05 and 09 (`P39`, `P41`). The view's scene data is a root constant buffer view on D3D12 (`core.slang`'s `(*scene)` on DXIL), so each view's scene data starts at a multiple of 256 bytes in its buffer; and shaders read every buffer through its UAV on DXIL.
- `shaders/lib/gpuPtr.slang`: `loadWritten` is gone. Every load on DXIL goes through the buffer's UAV now, so `p[i]` sees what the same dispatch or draw wrote, as on SPIR-V.
- `FrameStats::cpuWorkMs` also leaves out the frame's waits for the GPU in its uploads (`UploadManager::flush` reusing a batch the GPU still runs), which it counted as work before (`P41`).

- The warnings for a device without mesh shaders or 64-bit buffer atomics name what each backend lacks, not only Vulkan's feature.
- `MAX_BINDLESS_TEXTURES` as the `slot` argument asks for any free slot only on a backend whose samplers add no bits to an index (Vulkan); on D3D12 it is refused with an error (it is also slot 0's index with sampler 1). Pass `ANY_BINDLESS_SLOT`, or leave the default (`D70`).
- On D3D12 an indexed indirect draw record is Vulkan's 20 bytes (`RenderContext::getIndirectDrawStride`), not 28: `ExecuteIndirect` counts each draw's index in its call itself.
- DXIL's `getStorageImage(index)` reads the heap past the bindless textures' slots, so storage images and textures no longer share heap indices.

- `RenderContext::updateBindlessDescriptorSet` and `getBindlessTextureIndex` return a texture's bindless index, which the backend makes from its slot and its sampler (the slot itself on Vulkan, so nothing changes there); pass the index to shaders, and a slot to the `slot` argument.
- The RHI no longer assumes Vulkan's numbers above the backend (phase 6, PR 4): texture copies follow the device's copy offset and row alignment (`rhi::DeviceFacts`), heaps group textures by an opaque heap kind instead of memory type bits, a buffer's GPU reference (`rhi::Buffer::gpuReference`, which `getBufferDeviceAddress` returns) and a texture's bindless index are made by the device, and the queue ownership transfer is an optional hook (`CommandBuffer::acquireTextures`). Vulkan's images and frame times are the same.
- Every shader and library, and the inline Slang of examples 01, 04, 06 and 33, now writes only the portable forms of `gpuPtr.slang` (`(*p).field`, `getTexture`, ...): `->` and `[[vk::binding]]` are gone, and Vulkan's SPIR-V is the same for every variant (`tools/spirv_compare.py`). A shader of an application that includes `gpuPtr.slang` or `core.slang` reads textures with `getTexture(index)`; the library functions (`shadePBR`, `getTerrainVertex`, `getDebugColor`, `getGlyphColor`, `shadeUnlit`, `sampleShadow`, `applyDecals`, `getEnvironmentLight`) no longer take the texture arrays. `ShaderCompiler::getCompilerVersion` takes the target, and the shader pack format is version 3: cook packs again.
- Shaders that include `shaders/lib/core.slang`: it now declares the bindless arrays (`gTextures`, `gCubeTextures`, `gMsTextures`, `gMsDepthTextures`, `gStorageImages`, in `gpuPtr.slang`), so such a shader declares none of its own; `sampleBaseColor` and `getBaseAlpha` no longer take the texture array, and `getInstanceIndex` takes the entry point's `SV_InstanceID`.
- On WebGPU the view's scene data is a uniform, as on D3D12 (`P44`): a `UNIFORM` buffer has a copy in a uniform pool, which group 0's binding 8 reads at the offset the push constants' scene reference names. The WGSL check takes 30 s instead of 92, and an example's first start on Dawn's D3D12 backend compiles its 93 shaders in 30 s instead of 224.
- WebGPU's pass texture group has 4 raw slots (depth, such as 4 shadow cascades) that share one nearest sampler, instead of 2 with a sampler each; the scene passes no longer put their materials' textures in it, only the sorted see-through ones (`D75`, `D77`). A stage sees 16 samplers and 21 sampled textures.
- `BufferDesc::gpuAtomics` also names a buffer the GPU's atomics write: WebGPU puts it in its atomic pool. The draw slot counts use it (`D74`).
- `SceneData` is 2520 bytes (was 2472): tier B's `drawSlotsPtr`, `slotRangesPtr`, `slotRecordsPtr`, `slotCountsPtr` and `slotCount`.
- `RenderContext::queryVRAMStats` (and `Renderer::queryMemoryStats`, `FrameStats::memory`) on Vulkan reads VMA's budget: the driver's usage and budget as VMA last fetched them (at the start, then after 30 allocations and frees or 250 ms, `MEMORY_BUDGET_REFRESH_MS`) plus the blocks it made or freed since, as D3D12 reads D3D12MA's. It asked the driver every time, a call into the kernel: 1.4 us of CPU work in every frame that measures its stats (`P42`).
- On WebGPU, draw slots group the draws of materials with the same textures (`Renderer::getTextureSets`), and a set's records are drawn in one indirect call; group 3's draw index is 0 for every draw.
- On Dawn's D3D12 backend, WebGPU turns Tint's robustness off (`disable_robustness`), as Vulkan and D3D12 have no bounds checks (not on Dawn's Vulkan backend, where Dawn then breaks a Vulkan rule, `B55`): example 05's scene pass 3.4 → 2.3 ms on Dawn's D3D12 backend. `RASM_WEBGPU_CORE=1` keeps it.
- Picks and `readbackTexture` read back through copy-only (`TRANSFER`) buffers, so WebGPU maps them with no copy submit and wait of its own; WebGPU keeps a readback's padded-rows buffer for the next one.
- CI runs WebGPU's full image tests weekly and by hand only; a pull request and a push to `main` run `--suite pr`.

### Fixed

- GCC refused `rasm/renderer.h` (and `rasm/rasm.h`), and MSVC a Debug build of RASM since the third-party code is optimized there. Both build now.
- `cmake --install` left out `slang-glslang`, the SPIR-V optimizer Slang loads at run time, so an installed `rasm_c`, `rasm_c_renderer` or `rasm-cook` could log `failed to load downstream compiler 'spirv-opt'`. It now goes beside Slang's library.
- `buildFontAtlas` and `loadFont` refuse a font file that is cut short, or whose table directory points past its end; it could make them read past the data (`B34`).
- On Vulkan, a window without `B8G8R8A8_SRGB` gets `R8G8B8A8_SRGB`, and one with neither logs a warning that its image will be too dark, or an error when RASM cannot draw to it at all. Both went without a message (`B27`).
- RASM no longer refuses a Vulkan GPU for `descriptorBindingVariableDescriptorCount` or `storagePushConstant8`, which it does not use (`C13`). The second is still on where the GPU has it.
- A pick of a point whose chunk was destroyed meanwhile no longer says it has a feature, which was always point 0 (`B37`).
- A render graph that fails to compile logs its error once, not every frame (`B28`). The C API's `rasm_render_graph_compile` and `rasm_render_graph_execute` still return `RASM_ERROR_FAILED` on every call.
- On Vulkan, a large `exportView` tile's sum buffer no longer asks for more memory than the driver allocates at once; the tile gets smaller (`B54`). A large tile with MSAA can still ask for too much for its color target.
- A 16-bit PNG in a data slot (a normal map, metallic-roughness, occlusion) keeps its 16 bits, from a glTF and from `loadTexture`; it was cut to 8 (`D36`). WebGPU, which does not filter 16-bit textures, still loads it with 8, and `rasm-cook` still encodes from 8.
- A glTF texture keeps the wrap mode of each direction (`wrapS` and `wrapT`; both took `wrapS`), and one that gives only `minFilter` takes its filter from it (`B29`). A model cooked before this keeps the old sampler until it is cooked again.
- A normal map under a rotated or mirrored `KHR_texture_transform`, on a mesh with tangents, was lit from the wrong side (`D26`).
- A mesh without normals is lit flat, by its triangles' own planes: a glTF primitive without `NORMAL`, as the specification asks (`B26`), one whose morph targets or skin bend it (`B32`), an OBJ file without `vn` lines, and a `createMesh` with zero normals. The last two were lit as if every triangle faced +Z. A model cooked before this keeps its smooth normals until it is cooked again.
- On Vulkan, a run whose pipelines were all in the pipeline cache no longer rewrites the cache file at exit. Some drivers (KosmicKrisp on macOS) give the same data back in another order, so every run rewrote the whole file.
- A Vulkan device with a window, made after a headless one in the same process, crashed in vk-bootstrap's surface query: a headless instance now takes the surface extensions too where the loader has them (`B41`).
- On WARP with GPU-based validation, the animation blend pass ended the process (WARP's shader compiler ran out of stack on its patched loops, `B45`).
- On D3D12 an export whose tile's sum needed a buffer over 512 MiB failed (example 32's one-tile export, `D72`).
- The CPU read the counters the GPU's atomics add to (the cull stats, the weighted ranges) from mapped video memory, uncached: 2 to 6 us more CPU work a frame since the counters moved there (`P42`). It reads host-cached copies now.
- On D3D12, `queryVRAMStats` kept the budget and usage D3D12MA fetched at the start until 30 allocations or frees, so a steady scene never saw memory made outside it (another process, a bigger swapchain): it asks again every 250 ms now, as on Vulkan (`P42`).
- `RenderContext::copyBuffer` from a buffer that shaders wrote (the frame's counter copy): its first barrier made the earlier writes visible to the copy's writes only, not to its reads, on Vulkan and D3D12 (`P42`). On D3D12 the stats missed counts: `15_debug_ui` showed 220 meshlets drawn and 0 culled, where Vulkan counts 223 and 21; both count 223 and 21 now.
- `19_embedding` crashed with `--stats` (the UI off), and `26_picking`'s morph cube pick check failed at 1920 x 1080 (`B46`, `C21`).
- An animation layer with additive blend broke the pose on D3D12: Slang 2026.2's HLSL read the layer's blend after its track loop with the loop's index (`B42`).
- Particles drawn after the weighted ones were tested against a discarded depth when no pass after Transparent read it: D3D12 on an RTX 3060 drew none. The Transparent pass now stores its depth (`Pass::restartsRendering`, `B43`).
- Example 06's inset pushed `uint[4]`, which DXIL spreads over 16-byte rows: it pushes a `uint4`.
- On WebGPU bloom, TAA and the MSAA resolve drew black: the render graph now names a compute pass's storage target as the pass's storage images.
- On WebGPU a point light's shadow cube, a depth cube, made an invalid bind group that ended the frame: it is left out with one error, and point lights cast no shadow on WebGPU until phase 6 PR 12 (`D78`).
- The light and decal tiles and the cull shader's weighted range failed Tint's uniformity check on WGSL (a barrier after a branch on a buffer's value).
- On WebGPU, frames with MSAA made a heap allocation each: the render graph copied a compute pass's target desc, name and all, to see whether it is a storage target (`B49`).
- On WebGPU a store to some of a vector's components (`color.rgb *= texel.rgb`) was dropped from the WGSL, so decals drew in their tint alone (`B50`).
- On Dawn's Vulkan backend a draw after a switch to or from a pipeline that writes depth or shades per sample lost the pass's and the material's textures, and the device was lost (`27_cad_views`, `30_glyphs`, `31_oit`, `32_export`; `B53`).
- After a lost device the renderer went on skipping frames, so a loop waiting for an export ran for ever; it now stops with one error (`B52`).
- On WebGPU a material given new textures kept its old ones in the sorted see-through and point runs.
- `RenderContext::hasConservativeDepth` and `DeviceFacts::conservativeDepth` are gone: the points' shaders write `SV_Depth` on WGSL and run on every backend.
- Decal textures are read with `getTextureNonUniform` (new in `shaders/lib/gpuPtr.slang`): neighbouring pixels sample different decals, which D3D12's GPU-based validation stopped on, and `NonUniformResourceIndex` around a whole index did not reach DXIL's texture and sampler heap indices.
- WebGPU's texture lookup read its slots' words at a variable index, which made every pass that samples a texture 0.2 to 0.3 ms slower on Dawn's Vulkan backend, and PR 12a's larger pass group slower still (`P45`, `P47`): example 09's GPU frame there 6.6 → 2.6 ms.
- `librasm_c.so` and `librasm_c_renderer.so` export only the `rasm_*` functions; a few templates of the C++ standard library left them too.

## [0.1.0] - 2026-12-02

The first release, cut from `main` at the end of phase 5 of the [development plan](docs/log/development_plan_2026.md) (pull requests up to #126). Vulkan 1.4 is the only backend. Windows x64 is built and tested in CI; macOS (through MoltenVK) is built and unit-tested in CI; Linux is not tested yet. The C API is at version 1.27.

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
- See the [code review of that time](docs/log/code_review_2026.md) for the full list.

[Unreleased]: https://github.com/adel-elmala/rasm/compare/v0.3.0...HEAD
[0.3.0]: https://github.com/adel-elmala/rasm/compare/v0.2.0...v0.3.0
[0.2.0]: https://github.com/adel-elmala/rasm/compare/v0.1.0...v0.2.0
[0.1.0]: https://github.com/adel-elmala/rasm/releases/tag/v0.1.0
