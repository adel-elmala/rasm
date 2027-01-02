# Build Guide

## Common prerequisites
- Git.
- CMake 3.23 or newer.
- Ninja.
- A C++20 compiler: LLVM Clang on Windows and Linux, Apple Clang on macOS. On Windows, the MSVC STL of Visual Studio 18 needs Clang 22 or newer; CI uses 22.1.8.
- A GPU driver with Vulkan 1.4 (it brings the Vulkan loader, 1.3 or newer).
- The Vulkan SDK (1.4), for the validation layer and tools such as GFXReconstruct and RenderDoc captures. The build does not need it: the Vulkan headers come from vcpkg, and RASM loads the loader at run time with volk ([Vulkan loader guide](guides/vulkan-loader.html)).
- vcpkg.

## Windows (x64)

### 1. Install tools and dependencies

#### Install `cmake`, `ninja`, and `clang++` :
 Check that `cmake`, `ninja`, and `clang++` are on PATH

 ```ps
    Get-Command cmake, ninja, clang++
 ```

you can use `winget` if any of the previour tools are missing on your system.

For example, to install `ninja` :
```powershell
winget install ninja
```
> Make sure system `$PATH` varaible is updated and contians these tools bin directory

#### Install `vcpkg` :
```ps
git clone https://github.com/microsoft/vcpkg.git "$HOME\vcpkg"

cd $HOME\vcpkg

.\bootstrap-vcpkg.bat
```
Update enviroment variables (system-wide):
```ps
[Environment]::SetEnvironmentVariable("VCPKG_ROOT", "$HOME\vcpkg", [System.EnvironmentVariableTarget]::Machine)
```

#### Install `Vulkan`:

Download [LunarG's Vulkan SDK](https://vulkan.lunarg.com/sdk/home), for the validation layer and the tools.

And update you graphics drivers to be the latest.


### 2. Configure and build

from the engine repo. root:

```ps
cmake --preset x64-debug
cmake --build --preset x64-debug
```
other presets are also available, check `cmakepresets.json`.

### 3. Run
Examples executables can be found in `/build` folder under the `x64-debug` preset folder, in `examples/`. They can run from any directory, and read `shaders/` and `assets/` from the repo, so a shader edit shows up the next time an example starts:

```
.\build\x64-debug\examples\00_hello_scene.exe
.\build\x64-debug\examples\01_render_graph.exe
.\build\x64-debug\examples\02_gltf.exe
```

A Debug build starts an example more slowly than a Release one (`02_gltf`: 1.2 s against 0.4 s on an M4 Pro), because RASM's own code is not optimized. The third-party code that decodes images, parses glTF and builds meshlets and LODs is optimized in Debug too (`src/CMakeLists.txt`; meshoptimizer not on Windows), so stepping into it in a debugger is less exact.

Every example takes the run flags of `examples/exampleArgs.h`: `--headless --frames N --out <file.png>` renders N frames offscreen and writes the last, `--fixed-step`, `--wait-for-loads`, `--no-cache`, `--present-mode fifo|mailbox|immediate` for `EngineConfig::presentMode` (vsync on or off, in a window), and `--backend vulkan|d3d12|metal|webgpu` for `EngineConfig::preferredBackend`. Vulkan runs every example, and so does D3D12 (`--backend d3d12`, a build with `RASM_D3D12`): every example draws Vulkan's frame on it up to texture filtering ([Direct3D 12](guides/d3d12.html#in-rasm) lists the differences). WebGPU (`--backend webgpu`, a build with `RASM_WEBGPU`) and Metal (`--backend metal`, a build with `RASM_METAL`) run every example too ([WebGPU](guides/webgpu.html#in-rasm), [Metal](guides/metal.html#in-rasm)); both draw the scene by draw slots, as neither has a draw count.

## macOS (Apple silicon, macOS 26 or newer)


### 1. Install tools and dependencies

#### Install `cmake`, `ninja`, and `clang++` :

```bash
xcode-select --install
brew install cmake ninja git
```

> Make sure system `$PATH` varaible is updated and contians these tools bin directory


#### Install `vcpkg` :
```bash
git clone https://github.com/microsoft/vcpkg.git "$HOME/vcpkg"

"$HOME/vcpkg/bootstrap-vcpkg.sh"
```

Update enviroment variables:

1. open up your shell config file.
```bash
sudo nano /etc/zshrc
```
2. add the following line:
```bash
export VCPKG_ROOT="$HOME/vcpkg"
```

#### Install the Vulkan SDK (`KosmicKrisp`):

Download [LunarG's Vulkan SDK](https://vulkan.lunarg.com/sdk/home), and let it install the system-global files: the loader in `/usr/local/lib` and the driver manifests. A Mac has no Vulkan driver of its own. The SDK brings two, which both run on top of Metal: RASM needs **KosmicKrisp** (Apple silicon, macOS 26). It does not start on MoltenVK, which lacks `drawIndirectCount` (`D89`). When the log says `Missing feature ... drawIndirectCount`, the loader gave RASM MoltenVK: name the other one, as in `export VK_DRIVER_FILES=/usr/local/share/vulkan/icd.d/libkosmickrisp_icd.json`. You only need this for Vulkan: RASM starts on Metal on a Mac ([`RASM_METAL`](#dear-imgui) below), which needs no SDK, and `--backend vulkan` runs an example on Vulkan. RASM loads the loader at run time; without the global install, run `source setup-env.sh` from the SDK first.

And update you graphics drivers to be the latest.



### 2. Configure and build

from the engine repo. root:

```bash
cmake --preset macOS
cmake --build --preset macOS
```
other presets are also available, check `cmakepresets.json`.

### 3. Run
Examples executables can be found in `/build` folder under the `macOS` preset folder, in `examples/`. They can run from any directory, and read `shaders/` and `assets/` from the repo, so a shader edit shows up the next time an example starts:

```
./build/macOS/examples/00_hello_scene
./build/macOS/examples/01_render_graph
./build/macOS/examples/02_gltf
```

## Linux (x64)

CI builds and tests this on Ubuntu 26.04, on lavapipe (a software GPU) and without a window. Nobody has run RASM on a Linux desktop yet, so please [report](https://github.com/adel-elmala/rasm/issues/new?template=platform_report.yml) how it goes. Only the Vulkan backend builds here.

### 1. Install tools and dependencies

On Ubuntu: the compiler, Ninja, the packages vcpkg's SDL3 port needs to open windows on X11 and Wayland, and libcurl (7.87 or later) for the point cloud viewer:

```bash
sudo apt-get install git cmake ninja-build clang curl zip unzip tar pkg-config autoconf autoconf-archive automake libtool \
    libx11-dev libxft-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxfixes-dev libxss-dev libxtst-dev libxkbcommon-dev \
    libwayland-dev wayland-protocols libegl1-mesa-dev libltdl-dev libibus-1.0-dev libcurl4-openssl-dev
git clone https://github.com/microsoft/vcpkg.git "$HOME/vcpkg"
"$HOME/vcpkg/bootstrap-vcpkg.sh"
export VCPKG_ROOT="$HOME/vcpkg"      # also in your shell's config file
```

The GPU driver must have Vulkan 1.4: `vulkaninfo --summary` (package `vulkan-tools`) shows it. Mesa's drivers are in `mesa-vulkan-drivers`. The validation layer comes with [LunarG's Vulkan SDK](https://vulkan.lunarg.com/sdk/home).

### 2. Configure, build and run

```bash
cmake --preset linux                 # or linux-release
cmake --build --preset linux
./build/linux/examples/02_gltf
```

The dependencies are compiled for the x86-64 baseline (`cmake/triplets/x64-linux.cmake`), because Ubuntu 26.04's GCC builds for x86-64-v3 by default, which libktx's SSE code does not compile with. `vcpkg.json` takes D-Bus, which SDL uses, without systemd.

## Unit tests

The tests use [doctest](https://github.com/doctest/doctest) and need no GPU. Run them with the same preset you built:

```
ctest --preset x64-debug
```

To see the test output, or to run a subset, run the executable directly, for example `.\build\x64-debug\tests\rasm_tests.exe -tc="*trackball*"`. The tests that build an `Engine` log an expected `Window dimensions must be positive` error, because that is how they skip the window and GPU setup.

Pass `-DRASM_BUILD_TESTS=OFF` to leave them out, and `-DRASM_BUILD_VIEWER=OFF` for the point cloud viewer (`apps/viewer`), which is also the only part that needs libcurl. `rasm_viewer_http_tests` checks the viewer's web reader and its map's images against a small server on your own computer (`tests/viewer/http_test.py`), so it needs Python 3 and no network.

`RASM_BUILD_GAME` (on by default) builds the fox game, `apps/fox_game`, and adds the `game` feature of `vcpkg.json`: [miniaudio](https://miniaud.io), a single header that only the game uses, for its sound. It loads the system's audio library when the game starts, so a build needs no audio packages, on Linux either. RASM's libraries have no sound and never link it.

## Image tests

`rasm_image_tests` renders its scenes headless at 512 × 288 and compares each frame with a golden image in `tests/golden/lavapipe/` ([Image tests](guides/image-tests.html)). The goldens come from lavapipe, Mesa's CPU Vulkan driver, so the tests run on that driver, not on your GPU. `tools/image_tests.py` runs them (Windows; on Linux, `--lavapipe` takes the system's own Mesa):

```
python tools/image_tests.py --lavapipe                          # run every test, print a table
python tools/image_tests.py --lavapipe --scenes sponza,taa      # only these
python tools/image_tests.py --lavapipe --update --scenes taa    # render new goldens for these
python tools/image_tests.py --backend d3d12 --warp              # D3D12 on WARP, as CI runs it on main (RASM_D3D12 build)
python tools/image_tests.py --backend d3d12 --warp --suite pr   # as CI runs it on a pull request
python tools/image_tests.py --backend d3d12                     # D3D12 on this machine's GPU
python tools/image_tests.py --backend webgpu --lavapipe         # WebGPU: Dawn's Vulkan on lavapipe, as CI runs it weekly and by hand (RASM_WEBGPU build)
python tools/image_tests.py --backend webgpu --lavapipe --suite pr   # as CI runs it on a pull request and on main
python tools/image_tests.py --backend webgpu --dawn vulkan      # WebGPU: Dawn's Vulkan on this machine's GPU (default --dawn d3d12, on a Mac metal)
```

**`--lavapipe` downloads (once) and runs a third-party Mesa build**: lavapipe from [mesa-dist-win](https://github.com/pal1000/mesa-dist-win) 26.3.0, checked by its SHA-256, into `build/test-assets/`. Nothing is downloaded or run without that flag. Extracting it needs 7-Zip (`7z`) on the `PATH`. On Linux it downloads no driver: it runs the lavapipe that the system's Mesa package installed, and `--update` is refused, because that Mesa draws slightly other pixels. The script also fetches Sponza from a pinned commit of KhronosGroup/glTF-Sample-Assets (SHA-256 checked, into `build/test-assets/`): its license, the CRYENGINE Limited License, does not allow it in this repository. It runs `build/x64-release/tests/rasm_image_tests.exe` (`--preset`, `--build`), points the Vulkan loader at lavapipe with `VK_DRIVER_FILES`, and fails when the log names another device or has a validation or engine error. A failed test leaves `actual.png`, `expected.png` and `diff.png` (red: over the threshold) in `build/x64-release/image-tests/<test>/`.

The `ctest` presets leave the tests out (label `image`); `ctest --test-dir build/x64-release -L image` runs them on whatever driver the loader picks. An elevated process's loader ignores `VK_DRIVER_FILES`, so run the script from a normal prompt.

A change that changes a golden says why in its pull request, with the image before and after. `verify-change` runs the tests with `--images`, only when asked.

The first seven tests, named `backend_*`, need no renderer: a `RenderContext` alone clears the swapchain image, draws a full-screen triangle with push constants (`tests/image/backendTests.cpp`) and reads the frame back, and `backend_present` does it through a hidden window's real swapchain (`backend_present_mailbox` and `backend_present_immediate` with vsync off, where the window has the mode). Every backend runs them first and compares them with the same lavapipe goldens. D3D12 runs every other test too, against the same goldens, with a D3D12 tolerance written beside each test that needs one. WebGPU runs every other test too, with a WebGPU tolerance where needed; a test it cannot draw would be skipped with its reason (`webgpuSkip`). Metal runs every test too, with D3D12's tolerance where a test has one and its own where it needs more (`metalThreshold`, `metalFraction`); a test it cannot draw would be skipped with its reason (`metalSkip`). CI cannot run Metal (`D85`): run `tools/image_tests.py --backend metal` on a Mac with Apple silicon and macOS 26 before a Metal change. `--backend webgpu` runs them through Dawn, on the Dawn backend `--dawn` names (`d3d12` by default, `vulkan`; on a Mac `metal`), or on lavapipe with `--lavapipe` (the script sets `RASM_WEBGPU_BACKEND`, see below). `--backend d3d12 --warp` downloads (once) WARP, Microsoft's CPU rasterizer for D3D12, from the `Microsoft.Direct3D.WARP` NuGet package 1.0.22 (SHA-256 checked, into `build/test-assets/`; for testing only, RASM does not ship it), and sets `RASM_D3D12_WARP` to its `d3d10warp.dll` (see below). Without `--warp` D3D12 runs on the GPU. `--jobs N` runs the tests in N processes at once, each a share of them, a test with the tests it is compared with (`rasm_image_tests --list` prints each test's group); WARP draws on several threads itself, so on 4 hardware threads 4 processes take the WARP run only from 31 to 28 minutes, and CI runs one (`B47`); on the RTX 3060, 4 processes take the D3D12 run from 271 to 94 s (see [Image tests](guides/image-tests.html#in-rasm)). `--stats <file.json>` with one backend test renders it at 1920 × 1080 and writes its frame times, which `tools/perf_compare.py --backend d3d12` compares with Vulkan's ([Measuring frame times](#measuring-frame-times)).

## Dear ImGui

`RASM_IMGUI` (on by default) builds RASM with [Dear ImGui](https://github.com/ocornut/imgui) for `EngineConfig::ui`: the RASM window on F1 and the application's own windows (`Renderer::setUiCallback`). The option adds the `imgui` feature of `vcpkg.json` to `VCPKG_MANIFEST_FEATURES` before `project()`, so vcpkg installs the plain `imgui` port, with no backend: RASM feeds ImGui its own input events and draws it through its RHI. `-DRASM_IMGUI=OFF` installs nothing, compiles no UI code and links no ImGui; `EngineConfig::ui` then logs a warning, and `examples/15_debug_ui` is not built. Change the option in a new build folder or delete `CMakeCache.txt`, so vcpkg installs again.

RASM links ImGui PUBLIC as a static library and defines `RASM_IMGUI` for the application too. RASM owns the ImGui context, and the application's `ImGui::` calls go to the same library: use the one `find_package(rasm)` brings, never a second copy of ImGui. That ImGui is built with `IMGUI_DISABLE_OBSOLETE_FUNCTIONS` (the overlay `ports/imgui`, below), so ImGui's obsolete names do not compile: use the current ones. A project that links an installed RASM with its own vcpkg must build ImGui the same way (copy `ports/imgui` into its overlay ports); otherwise the engine logs which struct size differs and keeps the UI off.

`RASM_SLANG` (on by default) builds RASM with [Slang](https://shader-slang.org), which compiles the shaders at run time (and `rasm-cook shaders`, which cooks a shader pack). Like `RASM_IMGUI` it adds a feature of `vcpkg.json`, `slang`, which installs the `shader-slang` port. `-DRASM_SLANG=OFF` installs no Slang and links none: the renderer then reads every shader from a shader pack, `RendererConfig::shaderPack`, that a build with Slang cooked from the same shader files (`rasm_cook_shaders`, see [Asset cooking](guides/asset-cooking.html#shader-pack)). Without a pack the renderer does not start, and a shader the pack lacks fails with an error that names it. Such a build has no `rasm_c_tests` and no image tests (they draw), and its `rasm-cook` cooks models and textures but no shaders. Change the option in a new build folder.

`RASM_VULKAN` (on by default) builds the Vulkan backend (`src/rhi/vulkan/`). It adds the `vulkan` feature of `vcpkg.json`: volk, vk-bootstrap and VulkanMemoryAllocator. `-DRASM_VULKAN=OFF` leaves them and the backend out, for a RASM that runs on another backend only, as in a browser; it needs at least one of the options below. `Backend::DEFAULT` then starts on Metal, D3D12 or WebGPU, the first one built. The image tests take `--backend` as before. Change the option in a new build folder.

`RASM_D3D12` (off by default, Windows only) builds the D3D12 backend (`src/rhi/d3d12/`), which `EngineConfig::preferredBackend` (`--backend d3d12`) picks at run time. It adds the `d3d12` feature of `vcpkg.json`: the `directx-headers`, `directx12-agility` (1.619.1), `d3d12-memory-allocator` and `directx-dxc` ports. It runs every part of the renderer and every example; a device without mesh shaders or 64-bit atomics takes the renderer's fallback paths, as on Vulkan. Pipeline states are kept in a pipeline library in the cache folder (`d3d12-<vendor>-<device>.pipelines`). The device needs Windows 11 (or Windows 10 with its 2023 updates) and a GPU with shader model 6.6, resource binding tier 3, enhanced barriers and `ExecuteIndirect` tier 1.1; it says which of them a GPU lacks. With `enableValidation` it turns on the D3D12 debug layer and GPU-based validation, and their messages go to the log as `[D3D12 validation]` errors and warnings.

The device loads the Agility SDK's `D3D12Core.dll` from a `D3D12` folder beside the module RASM is linked into (the executable, or `rasm_c.dll` under a binding), through a device factory, so no executable needs a `D3D12SDKVersion` export. `rasm_copy_runtime_dlls` copies `D3D12Core.dll` and the debug layer, `d3d12SDKLayers.dll`, into `<exe folder>/D3D12/` for every executable of the build, and `cmake --install` puts them beside the C API's libraries. An application that links an installed RASM copies them the same way, from the `directx12-agility` package of its vcpkg. The option also copies `dxcompiler.dll` and `dxil.dll` next to each executable (and installs them beside `rasm-cook`).

`RASM_D3D12_WARP`, an environment variable, runs D3D12 on WARP, Microsoft's CPU rasterizer, instead of a GPU: set it to the path of a `d3d10warp.dll` and the device loads that file before it is made (the `Microsoft.Direct3D.WARP` NuGet package, 1.0.11 or newer: Windows' own WARP lacks enhanced barriers and shader model 6.6). The log names the file in its `D3D12 adapter:` line. `tools/image_tests.py --warp` sets it, as CI does. `RASM_D3D12_GPU_VALIDATION`, another one, makes the GPU-based part of `enableValidation` lighter, for a frame too heavy for WARP with all of it, as CI's run of the fox game (`B71`): at `states` it checks only the resources' states and layouts, at `0` it is off. The debug layer stays on.

Slang loads DXC from beside its own library to compile to DXIL, shader model 6.6: `rasm-cook shaders --target dxil --shaders shaders --out <file.rpak>` compiles every shader of the warm-up list to DXIL and checks its structs against the C++ ones. `python tools/dxil_check.py` does it in a `rasm-cook` process per hardware thread (`--shard i/n`): DXC runs inside the process that calls Slang, and gains little from more threads in one process (here one process on 16 threads had not finished after 19 minutes; 24 processes take about 4). It then merges the shards into `build/dxil/shaders.rpak` (`rasm-cook shaders --from`). The build does the same for example 34 (`rasm_cook_shaders(... TARGET dxil JOBS <n>)`: a shard per hardware thread, merged), into `build/<preset>/examples/cooked/shaders.dxil.rpak`, beside its SPIR-V pack `shaders.spirv.rpak`; `RASM_EXAMPLE_DXIL_PACK=OFF` leaves it out (CI's Windows job does, to save DXC's minutes; its `d3d12-warp` job cooks it). `tools/image_tests.py --backend d3d12` gives the image tests whichever of the two packs is newer than `shaders/`, so they compile none of the renderer's shaders. Nothing links DXC, and a build without the option has no DXC. Change the option in a new build folder.

`RASM_WEBGPU` (off by default; Windows and macOS) builds the WebGPU backend (`src/rhi/webgpu/`) through [Dawn](https://dawn.googlesource.com/dawn), which `EngineConfig::preferredBackend` (`--backend webgpu`) picks at run time. It adds the `webgpu` feature of `vcpkg.json`: the `dawn` port (20260219.200501) with its default features off and, on Windows, `d3d12` and `vulkan` on (no D3D11), on macOS `metal`; and on Windows `directx-dxc`, which Dawn's D3D12 backend compiles its HLSL with (the toggle `use_dxc`; `rasm_copy_runtime_dlls` copies DXC and `webgpu_dawn.dll` next to each executable). It binds the renderer's shaders the tier B way (storage pools, an atomic pool, a bind group of each pass's textures and of each material's) and culls the scene into draw slots, since core WebGPU has no indirect draw count: every example runs on it (phase 6 PR 12a), on Dawn's D3D12, Vulkan and Metal backends and on lavapipe, and draws what it draws on Vulkan and D3D12; points draw by triangles (no 64-bit atomics) and meshlet runs whole (`D80`) ([WebGPU](guides/webgpu.html)). An example's first start on WebGPU compiles its shaders to WGSL, which Dawn compiles again for its backend: 93 shaders in about 30 s on Dawn's D3D12 backend here (24 hardware threads); the shader cache keeps the WGSL for later starts. Dawn then compiles each render pipeline's WGSL when it is made (Tint, then DXC on its D3D12 backend), and keeps what it made in its blob cache, a file per key in `cache/webgpu-<backend>-<vendor>-<device>` beside the executable (`EngineConfig::cacheDir`; `P46`): an example with many pipelines (glyphs, picks, weighted variants) reaches its first frame after 1.5 to 2 minutes the first time here (`31_oit` 103 s, `30_glyphs` 81 s, `26_picking` 100 s; 10 to 21 minutes before the cache and with Tint's robustness on) and after 1 to 2 s with the cache. A Debug build's Dawn (Tint's checks) is slower still: run the WebGPU examples from `x64-release`. On other systems the option stops CMake with an error: nobody has tried Dawn's Vulkan backend on Linux with it. Dawn is the longest vcpkg build: 5.3 to 5.6 minutes here on 24 hardware threads (abseil, which it needs, 27 s), so about half an hour on CI's 4, once; the vcpkg cache keeps it. Change the option in a new build folder.

On a Mac (`cmake --preset macOS-release -DRASM_WEBGPU=ON`, with or without `RASM_METAL`) Dawn is a static library and takes 2.2 minutes to build on an M4 Pro. Three things differ there:

- **The first start with no cache takes a while:** about 12 s for `02_gltf`, against 0.4 s on later starts. Slang takes about half of it, Tint and Apple's compiler the rest (`P54`).
- **There are no GPU timers** (`D82`): `FrameStats::gpuFrameMs` is 0, so `perf_compare.py` compares the time from frame to frame.
- **A frame takes about 1.7 times as long as on RASM's Metal backend**, with Tint's checks on, as in a browser (1920 x 1080, M4 Pro: `05_city` 2.62 against 1.55 ms, `09_gltf_materials` 3.45 against 1.99, `11_many_lights` 6.80 against 4.15).

`ports/dawn` is vcpkg's `dawn` port at `VCPKG_COMMIT` with one change, marked `RASM` in its `portfile.cmake`: it builds Tint's SPIR-V writer with the `vulkan` feature. vcpkg's port turns it off, and Dawn's Vulkan backend needs it to turn WGSL into SPIR-V: without it every pipeline fails on Vulkan with `TINT_BUILD_SPV_WRITER is not defined`. Delete the overlay when vcpkg's port builds the writer.

`RASM_WEBGPU_CORE=1`, an environment variable, keeps a native Dawn to what a browser has: Tint's robustness on (a native device turns it off on Dawn's D3D12 backend), and none of Dawn's experimental features (`MultiDrawIndirect`, timestamps inside passes), which a native device otherwise takes where the adapter has them (`allow_unsafe_apis`); measure with it what a browser build would get. `RASM_WEBGPU_BACKEND`, an environment variable, picks Dawn's backend: `d3d12`, `vulkan` (on lavapipe when the Vulkan loader's `VK_DRIVER_FILES` names it), `metal` (macOS), or `null`, which draws nothing but checks every call and shader with no GPU. Unset, Dawn picks (D3D12 on Windows, Metal on macOS). The log's `WebGPU adapter:` line names the adapter and the backend, and the next line the limits the device got. With `enableValidation` Dawn turns on the backend's own validation (the D3D12 debug layer; Dawn's vcpkg build has no Vulkan validation layers); Dawn checks every WebGPU call either way, and its errors go to the log as `[WebGPU validation]`.

`python tools/wgsl_check.py` compiles every shader of the warm-up list to WGSL and gives it to Dawn's Tint, a `rasm-cook shaders --check --target wgsl` process per hardware thread (`--shard i/n`) on Dawn's Null backend: 29 s on an M4 Pro. It writes `build/wgsl/report.txt`, a line per shader (Slang, the structs against C++'s in the scalar layout `GpuPtr` reads, Tint, the first error), and prints how many pass each step and the causes of the failures. All 211 pass; the list leaves out what WebGPU never runs, the mesh shaders and the compute points (64-bit atomics). CI does not run it.

`rasm-cook shaders --target wgsl --shaders shaders --out <file.rpak>` writes WebGPU's shader pack, which a page needs, as it has no Slang: 649 shaders, 195 MB. With `--without occlusion --without fog --without soft-shadows` it holds no shaders for those three effects: 342 shaders, 80 MB, which `tools/web_site.py` packs into the 5.8 MB a page of the site downloads. A build with `RASM_WEBGPU` cooks it for example 34 (unless `-DRASM_EXAMPLE_WGSL_PACK=OFF`; CI cooks it in `windows-release` only), into `build/<preset>/examples/cooked/shaders.wgsl.rpak`, and `tools/image_tests.py --backend webgpu` reads its shaders from it while it is newer than `shaders/`. With the pack the first start of `02_gltf` with no cache takes 4 s on the Mac in place of 12.

**For a web page** the `web` preset builds `rasm::renderer` and `rasm::rasm` with [Emscripten](https://emscripten.org), on the browser's WebGPU: no Vulkan, no Slang, no SDL and no worker threads, so the page needs no special server headers. It runs in Chrome (159) and Safari (26.6), tried on a Mac. Serve the folder over HTTP, for example `python3 -m http.server`: a page opened as a file cannot fetch its shaders.

```bash
source <emsdk>/emsdk_env.sh          # Emscripten 7.0.5 was used
cmake --preset web                   # the packages come from cmake/triplets/wasm32-emscripten.cmake
cmake --build --preset web           # build/web/examples: 21_renderer.html, 24_map_tiles.html, 28_point_cloud.html, 40_web_model.html, 43_guide_labs.html and rasm_viewer.html, each with a .js and a .wasm
python3 tools/web_site.py --pack build/macOS-release/examples/cooked/shaders.wgsl.rpak --out build/site/live   # the pages, their shaders (from a build with RASM_WEBGPU) and their files
python3 -m http.server --bind 127.0.0.1 --directory build/site                                                 # http://127.0.0.1:8000/live/24_map_tiles.html
```

`tools/web_site.py` puts the five pages with an `Engine` (a map, a point cloud, a model, the scenes of the guides and the scan viewer) into a folder that any web server can serve: 49 MB with Asyncify, with the files the pages fetch and their licenses. Servers and Chrome have only gzip in common, which leaves the shader pack at 8.3 MB because the shaders repeat each other too far apart for it. So the script stores each different line once and compresses that: 5.4 MB, which `page.html` unpacks. A first visit then takes 6 to 7.3 MB before the models and pictures. On an M4 Pro the first frame came 5.5 s after the start on a first visit, almost all of it Chrome compiling the shaders, and 0.3 s after it on the next one.

**RASM inside a guide.** Three guides run `43_guide_labs` in an `iframe`, where a click loads it (`lab.live` in `docs/assets/lab.js`): the lab sends its settings with `postMessage`, and the program sends back its frame times. To try one, copy `docs/` to `build/site` first and `tools/web_site.py` into `build/site/live`, then open `http://127.0.0.1:8000/guides/msaa.html`. From a file the guides load the program of the online site.

**The docs site** is `docs/` with these pages in `live/`, built with Asyncify so that Safari runs them. CI's `web-chrome` job puts it together on every run and draws the five pages from it, and on `main` the `publish-site` job puts it online when that and the `linux` job have passed. So a change of the docs is online only after that part of CI, and a run of `main` first waits for the one before it: about half an hour, or more, not a minute.

The program draws into the page's canvas (`NativeWindowType::CANVAS`). A page has no SDL, so an `Engine` there takes `PlatformType::NATIVE`, the canvas and the page's input, as in a window of the application's own. The examples do it in `examples/webPage.h` (`applyPage`, `updatePage`), so an example's `main.cpp` is the same on a desktop and in a page. It waits for the GPU and for the next frame, and a page must not block, so the browser suspends it: `-DRASM_WEB_SUSPEND=JSPI` (the default) or `ASYNCIFY`. Example 21 is 0.44 MB with brotli (0.41 the program, 0.03 its JavaScript), and the pack with every shader 2.2 MB (brotli's highest level). Safari 26.6 has no JSPI, so a page for it needs `ASYNCIFY`; use TAA there and not MSAA, which makes its pixels about 20 times slower (`P56`; the examples ask `pageAntiAliasing`). An application links with the options of `examples/CMakeLists.txt`.

`python3 tools/web_test.py` opens the page in headless Chrome, compares its frame, and what the canvas shows, with the native program's and fails on any warning or error (about 10 s; `--example` with `24_map_tiles`, `28_point_cloud`, `40_web_model` or `43_guide_labs` (with `--scene shadows`, `lights` or `edges`) for another page, `--page build/web-asyncify/examples` for a second build). A page's frame is not equal to the native one bit for bit: a processor in a page rounds numbers slightly differently, so the simplified meshes (LODs) come out slightly different. The test draws whole meshes (`--no-lods`); then at most a few pixels differ by more than 3 of 255. In CI the `web-chrome` job does this on lavapipe. Chrome takes a software driver only when it is its own SwiftShader, which has too few texture bindings for RASM, so the job builds a small library (`tools/web_lavapipe.c`) that takes SwiftShader's place in the machine's Chrome and leads to lavapipe. Do not put it in a Chrome you use.

**The viewer's page** is two programs: `rasm_viewer`, and `rasm_viewer_reader`, which up to six browser workers run to read a scan ([Workers in a page](guides/webgpu.html#web-workers)). `python3 tools/web_test.py --example rasm_viewer --scan <file.copc.laz>` opens a scan from the test's own server, and `--scan <file.las> --pick` one that the user picked, which the page sorts first. The map under the scan and its hills are made-up ones from the test's server (`tools/map_server.py`, which also runs alone): no test loads a real service's images. `--color`, `--cut` and `--measure` start the page and the native program with a coloring, a cut or a measurement, and `--link` opens the page as a link to the scan. `--count` has both count the points by class, and fails when the numbers differ. The sorted copy depends on the memory each sorting thread has (`D97`). CI's scan of a million points gives the same picture as the page with up to 10 processor threads; on a machine with more, use a smaller scan (`29_point_streaming --points 500000` writes one). The test allows 1.5 % of the pixels to differ by more than 16 of 255, and leaves out the panel, which has a button more and other words in a page.

**Files come from URLs.** A page has no disk, so it fetches a file into Emscripten's in-memory file system, and the `AssetLoader` then loads it by its path as anywhere else. `examples/webPage.h` does it for a file or a `.gltf` with its buffers and images (`assetReady`), without stopping the frames; the browser's rules hold, so another site's files need its permission (CORS). `40_web_model` loads a 5.3 MB model this way, and `24_map_tiles` fetches a landmark's model when the `TileStreamer` asks for its tile. A page has no threads: a load's jobs run on the main thread, for about 4 ms a frame and at least one, and the longest frame of that load was 84 ms on an M4 Pro. The program is 1.3 MB larger than example 21's (0.6 MB with gzip), for the loaders.

`ports/ktx` is vcpkg's `ktx` port with one addition: it leaves out KTX's JavaScript bindings, which Emscripten builds always make and which do not compile with emsdk 7.

What is different in a page:

- **A pause can come inside a frame**, whenever RASM makes a pipeline or a texture. A canvas's texture does not survive one, so RASM draws into images of its own and `present` copies the frame into the canvas.
- **Do not call RASM from the page's event handlers** (a click, a timer): they run during a pause, when a RASM call has not returned. Store the event and handle it in the loop.
- **A thread cannot start.** `std::thread` ends the program, so an example that has threads does their work in the frame: `24_map_tiles` makes a tile when it is due.
- **Small points take two passes**: WebGPU has no 64-bit atomics, so the compute path keeps the depths first and the points second. 1.5 million points in two views take 9 ms a frame in Chrome on an M4 Pro.
- **Shaders are read from the pack on the main thread**, when they are first asked for (`shaderThreads` has no effect).
- **An export cannot write a file.** Export without a path and take the pixels with `takeExport`.
- **A damaged file can stop the page.** A page's program ends at a C++ exception. A damaged glTF, PNG or scene file fails with an error as anywhere else, but a library that throws on its own data (LASzip, for a `.laz`) ends the program.

`RASM_METAL` (on by default on macOS, and only there) builds the Metal backend (`src/rhi/metal/`), which `Backend::DEFAULT` starts on a Mac. Inside another project (`add_subdirectory`) it is off by default, because that project must bring metal-cpp: turn it on there, or a Mac runs on Vulkan. It is Metal 4, through Apple's [metal-cpp](https://developer.apple.com/metal/cpp/): the option adds the `metal` feature of `vcpkg.json`, which installs the header-only `metal-cpp` port (`ports/metal-cpp`, Apple's macOS 26 release), and links the Foundation, Metal and QuartzCore frameworks. The device needs macOS 26 and a GPU of the Metal 4 family (Apple silicon); elsewhere it logs one error and the next backend is tried, but there RASM does not run on a Mac at all today (`D89`). It runs every example and every image test. `enableValidation` turns on Metal's API validation (`MTL_DEBUG_LAYER`) and `enableGpuValidation` its shader validation (`MTL_SHADER_VALIDATION`), unless the environment already sets them.

```bash
cmake --preset macOS-release
cmake --build --preset macOS-release
python3 tools/image_tests.py --backend metal --scenes backend_clear,backend_fullscreen,backend_present
./build/macOS-release/examples/00_hello_scene
```

`python3 tools/wgsl_check.py --target msl` compiles every shader of the warm-up list to MSL in a `rasm-cook shaders --check --target msl` process per hardware thread, checks its structs in the scalar layout and compiles it with Metal's own compiler (`MTL4::Compiler`, so it needs the same Mac): all 476 pass (17 s on an M4 Pro). It writes `build/msl/report.txt`.

`RASM_C_IMGUI_EXAMPLE` (off by default, on in CI) downloads cimgui at the commit of its 1.92.6 tag (`cmake/RasmCimgui.cmake`) and builds it as a shared library of its own, a second copy of Dear ImGui as a binding has. `examples/33_c_render_graph` then draws a window through it from C, and `tools/check_install.py --ctypes` passes it to `tests/c_api/ctypes_smoke.py`, which draws one from Python. RASM's libraries never link it.

## Static and dynamic analysis

All of these run locally; CI does not run them. Each tool only looks at RASM's own code (`rasm`, `rasm_tests`, the examples), never at the vcpkg dependencies.

| Tool | Finds | How to run |
|---|---|---|
| Compiler warnings | conversions, shadowing, unused code | on by default (`RASM_WARNINGS`) in every preset |
| clang-tidy + clang static analyzer | bug patterns, null and leak paths, slow copies, naming | `x64-tidy` / `macOS-tidy` preset |
| AddressSanitizer + UndefinedBehaviorSanitizer | out-of-bounds, use-after-free, undefined behaviour | `x64-asan` / `macOS-asan` preset |
| ThreadSanitizer | data races | `macOS-tsan` preset |
| Vulkan synchronization validation, GPU-AV | missing barriers; bad bindless, indirect and BDA accesses in shaders | `EngineConfig` switches or environment variables |

A new build should have no warnings and no clang-tidy findings. Fix new ones, or turn a check off in `.clang-tidy` with a reason, rather than letting them pile up.

### Compiler warnings

`RASM_WARNINGS` (on when RASM is the top-level project) adds `-Wall -Wextra -Wshadow -Wconversion` with clang and GCC, and `/W4` with MSVC. Two are turned off: sign conversions (nearly all are tinygltf's `int` indices; `-Wsign-compare` still reports the comparisons), and missing field initializers (`{VK_STRUCTURE_TYPE_...}` and designated initializers leave the rest at zero or the default on purpose).

### clang-tidy

```
cmake --preset x64-tidy
cmake --build --preset x64-tidy
```

The tidy preset runs clang-tidy on every file it compiles, so findings show up as build warnings and a rebuild only checks the files that changed. It needs `clang-tidy` 19 or newer on `PATH` (it ships with LLVM; `.clang-tidy` uses `ExcludeHeaderFilterRegex`) and CMake 3.27 or newer (for `SKIP_LINTING`); configure stops with an error on an older CMake. The checks are in `.clang-tidy`: `bugprone-*`, `clang-analyzer-*` (the clang static analyzer), `performance-*` and `readability-identifier-naming`, which checks the [naming table](coding_style.md#2-naming). The file lists each check that is turned off and why. `src/thirdparty_impl.cpp` is skipped.

Every build writes `compile_commands.json`, so clang-tidy also runs on an existing build without the preset, for example on one file: `clang-tidy -p build/x64-debug src/engine.cpp`. To silence one finding that is wrong, add `// NOLINT(<check>): <reason>` on its line.

### Sanitizers

```
cmake --preset x64-asan
cmake --build --preset x64-asan
ctest --preset x64-asan
python .claude/skills/verify-change/scripts/verify.py run --preset x64-asan
```

The sanitizer presets set `RASM_SANITIZERS` (`address;undefined`, or `thread`). The first ASan or UBSan error stops the program with a report (`-fno-sanitize-recover=all`). The `x64-asan` / `macOS-asan` test presets add `UBSAN_OPTIONS=print_stacktrace=1` for a stack trace, and `macOS-tsan` sets `TSAN_OPTIONS=halt_on_error=1`, because TSan keeps running after a report by default. Set these yourself when running an example by hand.

- **Windows:** clang's ASan does not support the Debug C runtime, so `x64-asan` builds `RelWithDebInfo` against the release runtime and libraries, but with `-O1` and asserts still on. The ASan runtime DLL is copied next to each executable.
- **UBSan** skips four checks in `src/thirdparty_impl.cpp`, all for stb_image_resize2's deliberate tricks: `array-bounds` (it indexes before its sRGB table), `null` and `object-size` (`STBIR__FREE_AND_CLEAR` reads `info->user_data` after clearing `info`) and `alignment` (`STBIR_MOVE_*` copies coefficients with unaligned 8-byte stores). Every other UBSan check (shifts, overflow, enums, ...) and ASan still cover the file, so tinygltf, stb_image and tinyobjloader parsing stays checked.
- **Installing a sanitized build:** `rasm` then carries `-fsanitize=...` in its link interface, so a `find_package(rasm)` consumer links the sanitizer runtime too and must use clang.
- **GFXReconstruct:** its default page-guard memory tracking works through access violations, which ASan treats as crashes. `verify.py` sets `GFXRECON_MEMORY_TRACKING_MODE=unassisted` for `-asan` presets; do the same when capturing by hand.
- **Leaks:** LeakSanitizer is part of ASan on Linux. It does not exist on Windows, and Apple clang does not support it on macOS; with Homebrew LLVM, set `ASAN_OPTIONS=detect_leaks=1`. With validation on, the Vulkan layer reports every Vulkan object still alive at `vkDestroyDevice`, and VMA asserts on leaked allocations in builds with asserts on.
- **MemorySanitizer** is not set up. It only runs on Linux, and only when every library, the C++ standard library included, is built with it.
- **ThreadSanitizer** (`macOS-tsan`) cannot be combined with ASan, so it has its own preset. Windows has no TSan.

### Vulkan validation

`EngineConfig::enableValidation` turns on the Khronos validation layer with its core checks. Two slower checks can be added on top:

| `EngineConfig` field | Environment variable | Finds |
|---|---|---|
| `enableSyncValidation` | `VK_LAYER_VALIDATE_SYNC=1` | missing or wrong barriers, read/write hazards between passes |
| `enableGpuValidation` | `VK_LAYER_GPUAV_ENABLE=1` | out-of-bounds bindless indices, bad indirect draw arguments, bad buffer device address reads, in shaders as they run |

Both fields need `enableValidation` and installed validation layers; without them the engine logs a warning and ignores the fields. The engine enables `VK_EXT_layer_settings` (from the validation layer) to pass them. The environment variables need no rebuild; `verify.py --sync --gpu-av` sets them. Use the environment variables when the GFXReconstruct capture layer is loaded (as `verify.py` does): it drops the layer settings that the two fields pass to `vkCreateInstance`, so the fields have no effect under it. GPU-AV logs three expected warnings at startup: that it is slow next to core checks, which device features it turned on for itself, and which of its checks it turned off because the GPU lacks the feature (ray tracing, mesh shading).

## Continuous integration

`.github/workflows/ci.yml` runs on every pull request and every push to `main`. Its jobs run side by side (only `web-chrome` waits, for `linux` and `web`, and `publish-site` for it), so a run takes about as long as its slowest job: `windows-debug` builds `x64-debug` and runs `ctest`; `windows-release` builds `x64-release`, runs `ctest`, the image tests on lavapipe and the checks below; `macos-latest` builds `macOS` then `macOS-release` with `RASM_METAL` and `RASM_WEBGPU`, examples included, and runs `ctest` for each (the runners have no Metal 4 GPU, so nothing runs on Metal or on WebGPU there); `linux` builds `linux` then `linux-release` on Ubuntu 26.04 and runs `ctest` for each, then the image tests on Ubuntu's lavapipe and the install check; `web` builds the `web` preset on Ubuntu with both ways to wait, JSPI and Asyncify, and runs nothing (the only job without the Vulkan backend); `web-chrome` then puts the docs site together and draws the pages (`21_renderer` from both builds, `24_map_tiles`, `28_point_cloud`, `40_web_model`, `43_guide_labs`'s three scenes and the viewer as the site has them) in headless Chrome on lavapipe with `tools/web_test.py`, against the frames the `linux` job's native examples drew on Vulkan; eight `webgpu-N` jobs and two `d3d12-warp-N` jobs build `rasm_image_tests` and each run a share of the WebGPU or D3D12 image tests. The runners have no GPU, so CI runs few examples: those five and the viewer, for their pages' references and as the pages, `29_point_streaming`, which writes the scan for the viewer's page, and the fox game (`apps/fox_game`) on WARP; `publish-site`, on `main` only, puts the site online. Nothing links the Vulkan loader (`D24`): after the unit tests a step checks that no executable or DLL of the build imports it (`llvm-objdump` on Windows, `otool` on macOS, `readelf` on Linux), and the macOS job installs no Vulkan at all, so its tests show they start without a loader. Only the jobs that run tests on lavapipe install the Vulkan SDK (the validation layer and `vulkaninfo`); the Windows ones run on the runner's own loader (1.3), which is enough. After the Release tests, `windows-release` runs the [image tests](#image-tests) on lavapipe (about 1 minute: 5 s to restore the cached assets, 3 s to register lavapipe, 50 to 80 s for the tests; 20 s more when the cache is empty): it caches `build/test-assets/`, registers lavapipe and the validation layer in the registry (the runner's processes are elevated, and the loader of an elevated process ignores `VK_DRIVER_FILES` and `VK_LAYER_PATH`), and runs `tools/image_tests.py --lavapipe`. The `webgpu-N` jobs run the WebGPU tests on the same lavapipe through Dawn's Vulkan backend (`--backend webgpu --lavapipe`; every Windows job builds with `RASM_WEBGPU`): `--suite pr` on a pull request and a push to `main`, every test only in the weekly run and a manual one. lavapipe compiles Dawn's large uber shaders in LLVM, on one thread per process, and one process compiles each pipeline once (`P46`), so the tests took 48 to 145 minutes in one process, and the same 26 tests vary threefold between runners. Each job takes an eighth of them (`--shard N/8`) in one process, dealt by the time each test took on CI (`TEST_SECONDS` in `tools/image_tests.py`); two processes on a runner's 4 threads (2 cores) slowed each other's compiles. The slowest test is the floor: `weighted_ortho`, alone in its process, took 12 to 53 minutes on CI's runners, which differ up to four times in speed. The tests run with a cache folder, `build/x64-release/image-test-cache` (a subfolder per process), so Dawn's blob cache compiles each pipeline once per process. The `d3d12-warp-N` jobs build `rasm_image_tests` and example 34's DXIL pack (`RASM_EXAMPLE_DXIL_PACK`, which the other jobs leave out), so every shader compiles to DXIL there with its structs checked, and each runs half of the image tests (`--shard N/2`, dealt by the time each test took on CI, `TEST_SECONDS`) on D3D12 on WARP, in one process. A process that hangs there is stopped after one hour on a pull request and two on `main`, and the log names the test it was in (`--timeout`). The first of them also runs the example game on WARP, a moment of its demo with the debug layer on. WARP draws on the CPU, so all 103 take about 31 minutes on 4 hardware threads: a pull request runs `--suite pr`, one or two tests per feature and path (`PR_SUITE` in `tools/image_tests.py`), and a push to `main`, a manual run (`workflow_dispatch`) and the weekly scheduled run take every test. Each job that fails a test uploads `build/x64-release/image-tests/` as the `image-test-failures-<job>` artifact. Then `windows-release`, `macos-latest` and `linux` run `tools/check_install.py` on the release build: it installs it, builds the consumers in `tests/consumer/` (C++ against `rasm::renderer` and `rasm::rasm`, C against the C API with nothing but the install folder), runs the C ones, and checks that the C API's libraries export only `rasm_*` and that `rasm_c_renderer` holds no SDL3 or libktx. On Windows and Linux, on lavapipe, it also renders with the installed `rasm_c` from Python (`tests/c_api/ctypes_smoke.py`, `--ctypes --validation`). Run it locally the same way: `python tools/check_install.py --preset x64-release --ctypes`.

Besides vcpkg's packages (below), two caches keep the Windows jobs short. ccache (`hendrikmuhs/ccache-action`) keeps the compiled objects, one cache for `x64-debug` and one for `x64-release`: every Windows job configures with the same options, so the image test jobs restore the one `windows-release` saves, and only runs on `main` save, so a pull request starts from `main`'s objects. choco installs LLVM anew in each run, so ccache checks the compiler by its version (`CCACHE_COMPILERCHECK=string:<LLVM_VERSION>`), not by the file's time. The WARP jobs keep the shards of example 34's DXIL pack (`shaders.dxil.rpak.shard-*`): `rasm-cook shaders` keeps each shader of its output pack whose key and compiler still match, so DXC compiles only the shaders that changed, where all of them took 10 minutes. The compiler version hashes the size and write time of Slang's and DXC's DLLs beside `rasm-cook` (`hashFile`), and the build copies them there with a new write time each run, so the jobs build `rasm-cook` first, key the cache by the DLLs' contents and the shaders, and give the DLLs a fixed write time before the cook. The merged pack is not kept, so the build writes it anew, newer than `shaders/` and `rasm-cook`, as `tools/image_tests.py` wants.

vcpkg.json has no `builtin-baseline`, so the vcpkg commit picks the dependency versions. CI pins it in `VCPKG_COMMIT`. When you update your local vcpkg, put its commit (`git -C $VCPKG_ROOT rev-parse HEAD`) there too, so CI builds the same versions you do. Built packages are cached per OS and vcpkg commit. Every job restores the newest cache, and `windows-release`, `macos-latest` and `linux` save a new one only when they built packages, for example after a runner toolchain update (the other Windows jobs need the same packages). A new vcpkg commit makes the next run build all dependencies again.

`ports/` holds overlay ports, which `vcpkg-configuration.json` puts in front of the vcpkg commit's ports. `ports/tinygltf` is vcpkg's 2.9.7 port with a new SHA512, because GitHub regenerated the `v2.9.7` archive. Delete it when `VCPKG_COMMIT` moves past microsoft/vcpkg#53226. That commit also updates tinygltf to 3.0.0. `ports/dawn` builds Tint's SPIR-V writer for Dawn's Vulkan backend (see `RASM_WEBGPU` above). `ports/imgui` is vcpkg's imgui 1.92.6 port at `VCPKG_COMMIT` with one change, marked in its `portfile.cmake`: `IMGUI_DISABLE_OBSOLETE_FUNCTIONS` turned on in `imconfig.h` before the build, so Dear ImGui has the layout of cimgui's headers and a binding's own ImGui can share RASM's context (`docs/guides/library-copies.html`).

When you move `VCPKG_COMMIT`, check every overlay: copy vcpkg's `imgui`, `dawn` and `ktx` ports of the new commit into `ports/imgui`, `ports/dawn` and `ports/ktx` again and put each one's change back (delete `ports/dawn` when the port builds Tint's SPIR-V writer itself), and delete `ports/tinygltf` once the commit has the fix. A new Dear ImGui version also needs cimgui's commit of the same version in `cmake/RasmCimgui.cmake`, and the sizes in `tests/c_api/ctypes_smoke.py` (`IMGUI_SIZES`).

`cmake/triplets/` holds overlay triplets (`VCPKG_OVERLAY_TRIPLETS` in `CMakePresets.json`): vcpkg's `x64-windows`, `x64-linux`, `arm64-osx` and `x64-osx` triplets, plus build options for single ports. `tracy` gets `TRACY_ONLY_LOCALHOST` (see [Profiling with Tracy](#profiling-with-tracy)). `ktx` gets `KTX_FEATURE_ETC_UNPACK=OFF` and `KTX_FEATURE_GL_UPLOAD=OFF`: by default libktx compiles Ericsson's ETC decoder (`lib/etcdec.cxx`), whose license covers only OpenGL, OpenGL ES and WebGL products, and RASM transcodes on the CPU and never uploads through OpenGL. vcpkg hashes the triplet file into every package, so a change to it rebuilds all dependencies once.

## Using RASM from another project

`cmake --install` copies the library, public headers and shaders to `install/` in the repo. Debug and Release share that prefix, so install both if the project builds both. A project building `RelWithDebInfo` or `MinSizeRel` links the Release library:

```
cmake --install build/x64-debug
cmake --install build/x64-release
```

The presets build with the Tracy profiler, which a shipped program must not have: configure with `-DRASM_TRACY=OFF` first (see [Profiling with Tracy](#profiling-with-tracy)).

Then point the other project's `CMAKE_PREFIX_PATH` at that prefix:

```cmake
find_package(rasm 0.3 CONFIG REQUIRED)
target_link_libraries(my_app PRIVATE rasm::rasm)
```

An application that uses only the renderer (`rasm::Renderer`, no `Engine`, no `AssetLoader`) asks for that component and links that library, and needs none of SDL3, tinyobjloader and libktx:

```cmake
find_package(rasm 0.3 CONFIG REQUIRED COMPONENTS renderer)
target_link_libraries(my_app PRIVATE rasm::renderer)
```

- RASM is two static libraries, so the project also needs their link dependencies: for `rasm::renderer` volk, the Vulkan headers, vk-bootstrap and VulkanMemoryAllocator (with `RASM_VULKAN`, the default), glm, spdlog, meshoptimizer, Slang (with `RASM_SLANG`, the default), Dear ImGui (with `RASM_IMGUI`, the default) and Tracy (with `RASM_TRACY`); `rasm::rasm` adds SDL3, tinyobjloader, libktx and the Vulkan headers. With vcpkg, add `vulkan-headers`, `volk`, `vk-bootstrap` and `vulkan-memory-allocator` (for a RASM built with `RASM_VULKAN`), `glm`, `sdl3`, `spdlog`, `tracy` with the `on-demand` feature (for a RASM built with `RASM_TRACY`), `tinyobjloader`, `meshoptimizer`, `shader-slang` (for a RASM built with `RASM_SLANG`) and `ktx` to its manifest (and `imgui` for a RASM built with `RASM_IMGUI`, the default; `find_package(rasm)` then finds it with `find_dependency`), and copy the `ktx` block of `cmake/triplets/` into its own triplets to leave out the ETC decoder.
- Shaders are compiled at runtime, so the application needs them when it ships. By default the engine looks in a `shaders/` folder next to the executable. `find_package(rasm)` sets `rasm_SHADER_DIR` to the folder holding them, so a build step can copy them there:

  ```cmake
  add_custom_command(TARGET my_app POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_directory "${rasm_SHADER_DIR}" "$<TARGET_FILE_DIR:my_app>/shaders")
  ```

  To keep them elsewhere, set `EngineConfig::shaderDir`.
- Set `EngineConfig::assetRoot` to have relative `loadMesh` and `loadTexture` paths resolve against a folder of your choice. A relative `shaderDir` or `assetRoot` is resolved against the executable's directory.
- To use a build tree without installing, set `rasm_DIR` to it, for example `-Drasm_DIR=<repo>/build/x64-debug`.
- Pass `-DRASM_INSTALL=OFF` to skip the install rules, which is the default when RASM is added with `add_subdirectory`.

### With vcpkg

From release 0.2.0 on, a project that takes its dependencies from vcpkg can take RASM from there too, with no RASM build of its own. This repository is a vcpkg registry: `ports/rasm` is the port, and `versions/` names each release of it. Add a `vcpkg-configuration.json` beside your `vcpkg.json`:

```json
{
  "default-registry": {
    "kind": "builtin",
    "baseline": "4b77da7fed37817f124936239197833469f1b9a8"
  },
  "registries": [
    {
      "kind": "git",
      "repository": "https://github.com/adel-elmala/rasm",
      "baseline": "<a commit of RASM's main branch, from the release notes>",
      "packages": ["rasm", "dawn", "imgui", "metal-cpp", "tinygltf"]
    }
  ],
  "overlay-triplets": ["./triplets"]
}
```

- The first baseline is the vcpkg commit RASM's CI builds with (`VCPKG_COMMIT`). Another one gives other versions of the dependencies, which nobody has tested with RASM.
- `packages` also lists four ports that RASM changes, or that vcpkg does not have. vcpkg's own `imgui`, for example, has another layout (see [Continuous integration](#continuous-integration)). RASM's fifth port, `ktx`, needs no entry: it differs from vcpkg's only for web pages, which the `rasm` port does not build.
- `triplets/` is a copy of RASM's `cmake/triplets/`, which leaves out libktx's ETC decoder and its license. On Ubuntu 26.04 it is needed: libktx does not build with vcpkg's own `x64-linux`. Elsewhere you can leave the line out.

Then add `rasm` to the dependencies in `vcpkg.json`, and use `find_package(rasm CONFIG REQUIRED)` and copy the shaders as above:

```json
"dependencies": [
  { "name": "rasm", "features": [ { "name": "d3d12", "platform": "windows" } ] },
  { "name": "dbus", "default-features": false, "platform": "linux" }
]
```

The second line is for Linux: SDL uses D-Bus, whose vcpkg port builds systemd by default, which fails on Ubuntu 26.04. Only an application's own `vcpkg.json` can turn a default feature off, so the port cannot do it for you.

| Feature | What it adds |
|---|---|
| `imgui`, `slang` | On by default: Dear ImGui, and compiling shaders at run time |
| `d3d12` | The D3D12 backend (Windows) |
| `metal` | The Metal backend. On by default on macOS, after 0.3.0 |
| `webgpu` | The WebGPU backend (Windows, and macOS from 0.3.0 on). It builds Dawn, which takes long |

**On Windows**, copy some DLLs beside the program yourself. RASM and Slang load them by name, so vcpkg does not see that they are needed:

```cmake
if (WIN32)
    set(dlls "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/bin")
    add_custom_command(TARGET my_app POST_BUILD
        # Slang's SPIR-V optimizer: without it the log shows errors.
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:slang::slang-glslang> $<TARGET_FILE_DIR:my_app>
        # For the d3d12 feature: the shader compiler, and the Agility SDK, which must be in a folder named D3D12.
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${dlls}/dxcompiler.dll" "${dlls}/dxil.dll" $<TARGET_FILE_DIR:my_app>
        COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:my_app>/D3D12
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${dlls}/D3D12Core.dll" $<TARGET_FILE_DIR:my_app>/D3D12)
endif()
```

vcpkg builds RASM with the system's own compiler: MSVC on Windows, GCC on Linux and Apple Clang on macOS. The port has no Tracy profiler, no `rasm-cook` and no C API: build RASM itself for those.

`python3 tools/check_port.py [--features metal]` checks the port before a release: it builds it from the last commit of this checkout and runs `tests/consumer` against it. `.github/workflows/port.yml` does it on Windows, Linux and macOS, each week and for a pull request that changes the port or the dependencies. It builds the programs and does not draw with them. A new dependency of RASM goes into `ports/rasm/vcpkg.json` too.

### The C API

`RASM_C_API` (on by default, off when RASM is added with `add_subdirectory`) also builds the C API (`include/rasm/rasm_c.h`, [docs/api/c-api.html](api/c-api.html)) as two shared libraries: `rasm_c`, with the `Engine` and the `AssetLoader`, and `rasm_c_renderer`, the renderer alone. With the examples or the tests, it also enables C for the C example and the header checks, and the presets set `CMAKE_C_COMPILER` to `clang`. `cmake --install` puts them in `bin/` (Windows) or `lib/`, with the shaders beside them in `shaders/`, and the shared libraries they load. A C project needs nothing else, not even vcpkg:

```cmake
find_package(rasm 0.3 CONFIG REQUIRED COMPONENTS c)
target_link_libraries(my_app PRIVATE rasm::c)   # or rasm::c_renderer; never both
```

A binding loads the library directly (`ctypes.CDLL("<prefix>/bin/rasm_c.dll")`). Relative paths of the C API resolve against the library's own folder, so the shaders installed beside it are found under any host program; pass application assets as absolute paths. Pass `-DRASM_C_API=OFF` to build neither library.

## Measuring frame times

`tools/perf_compare.py` answers one question: is this branch slower than `main`? It is the check of every PR that touches the renderer, the RHI or the shaders ([development plan](development_plan.md#rules-for-every-pr)).

```
python tools/perf_compare.py                          # main, HEAD and the reference, 12 rounds
python tools/perf_compare.py --base HEAD --head HEAD  # the same build twice: the noise band
python tools/perf_compare.py --examples 05_city --rounds 4 --out perf.md
python tools/perf_compare.py --on metal               # on a Mac: the same comparison, on Metal
```

```
  build/perf/src/<sha>   a git worktree of each revision (only committed code is measured)
  build/perf/<sha>       its clean x64-release build (macOS-release on a Mac), examples only, made once and used again

  round 1:  base  head  ref    each: every example, --headless --fixed-step --wait-for-loads --stats
  round 2:  head  ref   base   (the order turns, so heat and background load fall on each alike;
                                each round has its own stack padding, the same for its three runs)
  ...
```

Each example runs with `--stats <file.json>` (`examples/exampleArgs.h`): no validation, no UI or stats overlay, 1920 × 1080, and every frame after `--stats-warmup` (200) writes its `FrameStats` times. Per example, three times:

| Time | What it is |
|---|---|
| GPU frame | `FrameStats::gpuFrameMs`: the frame's GPU timestamps |
| CPU work | `FrameStats::cpuWorkMs`: the time between two frame starts (`frameMs`) less the time the CPU waited for the GPU or the swapchain (`RenderContext::takeCpuWaitMs`: fence waits, acquire, present). A headless frame bound by the GPU has a `frameMs` equal to its GPU time, which would hide a slower CPU; this one does not. |
| CPU thread | `FrameStats::cpuThreadMs`: the CPU time the thread that runs the frames was scheduled for (`QueryThreadCycleTime` on Windows, `CLOCK_THREAD_CPUTIME_ID` on POSIX), so a wait or another process on its core adds none. `n/a` for a revision older than it (phase 6 PR 2). |

A run's value is the median of its frames; a revision's value is the median of its runs, with the IQR (the spread of the middle half) in brackets. The flags:

| Flag | When |
|---|---|
| `REGRESSION` | head is slower than base by more than max(1 % of base, base's IQR) |
| `DRIFT` | head is slower than the reference by more than max(1 % of the reference, its IQR). The reference is the first commit that has `perf_compare.py` (the v0.1.0 engine plus this harness), so losses too small to flag in one PR show once they add up. |

The IQR term keeps noise from being flagged. On an RTX 3060 the GPU frame of one build varies by about 0.2 % from run to run, so the 1 % limit decides; the CPU work, a few tenths of a millisecond, varies by 5 to 10 %, so only a larger CPU loss is seen. The CPU thread time moves just like the CPU work (its A/A is within ±4 %): the noise is the thread's own work, not its waits or other processes ([log of the first plan, reference numbers](log/development_plan_2026.md#reference-numbers)). The exit code is 1 when anything is flagged. `--out` also writes the table as Markdown for the PR body. Delete `build/perf` and run `git worktree prune` to free the space. Run it on an idle machine, plugged in: background work moves the CPU times. On a Mac the script keeps the machine awake while it runs (`caffeinate`; on battery a closed lid still puts it to sleep).

### On a Mac

Use `--on metal`. RASM's Vulkan driver on a Mac is itself a layer over Metal, and its own time hides much of RASM's. The script builds each revision with `-DRASM_METAL=ON` into `build/perf/<sha>-metal`. The reference is then the last commit of Metal's bring-up (`METAL_REFERENCE`, phase 6 PR 17), because v0.1.0 has no Metal.

The CPU times say little on a Mac. macOS moves a program that waits often and briefly to the slow efficiency cores, where the same work takes up to 6 times longer (`P52`), and one run lands there while the next does not. So on a Mac the table has a fourth row, and only it and the GPU frame are flagged:

| Row | What it is |
|---|---|
| CPU, million instructions | The instructions the program runs per frame, over all its threads, on either kind of core: `proc_pid_rusage`'s count over the measured frames, without the first 5 % and the last 15 % of them. It sees more or less work. It does not see the same work running slower, for example from more cache misses. The `backend_*` tests have none: they write no `frameMs`. |

A test commit with 0.15 million wasted instructions per frame was flagged in both examples it ran: `31_oit` +3.1 % and `11_many_lights` +1.6 %. The CPU work of the second read 5 % less in one measurement and 6 % more in the next.

The Mac's baseline: one build measured twice (M4 Pro, macOS 26.7, Metal, `191532d`, 6 rounds). The GPU frame repeats within 0.5 % and the instructions within 0.1 %. In an earlier run `20_views`' GPU frame differed by 1 %:

| Example | GPU frame, ms | head vs base | Instructions, millions | head vs base |
|---|---|---|---|---|
| `05_city` | 1.786 | -0.5 % | 11.890 | +0.1 % |
| `09_gltf_materials` | 1.957 | +0.2 % | 17.118 | 0.0 % |
| `11_many_lights` | 4.120 | 0.0 % | 9.468 | -0.1 % |
| `20_views` | 6.528 | -0.4 % | 26.731 | -0.1 % |
| `28_point_cloud` | 2.535 | +0.1 % | 4.633 | -0.1 % |
| `31_oit` | 2.476 | -0.1 % | 4.963 | 0.0 % |
| `36_animation_player` | 1.771 | 0.0 % | 6.351 | +0.1 % |
| `39_decals` | 1.936 | 0.0 % | 6.561 | 0.0 % |

### What moves the CPU times

Two builds can also differ in CPU time with no change in the code that runs. The size of the environment and of the program's path moves it, most likely through where the stack lands inside a memory page, and is the same in every run of a build. On an M4 Pro it moved example 11's CPU work by up to 7 % (`P51`). So each round runs its arms with another size of an unused environment variable (`stack_padding`), and the median is over many places. Do the same in a timing script of your own.

Background work moves them more than one would think. The frame's thread sleeps while it waits for the GPU, and the CPU lowers that core's clock and power state; the work after the wait then runs slower, the longer the sleep. With one other core kept busy, example 11's CPU work fell from 0.69 to 0.31 ms on Vulkan and from 0.88 to 0.35 ms on D3D12, and 09's from 0.22 to 0.08 ms (RTX 3060, Release, phase 6 PR 7b). So a frame bound by the GPU shows more CPU work the longer its GPU frame is, on any backend, and two builds compare only at the same GPU frame or interleaved, as the script runs them (`P41`). On an otherwise idle machine the CPU work of every revision is 3 to 4 times larger and its IQR up to half of it (31: 0.28 ms against 0.08 with a core busy), which hides any change: phase 6 PR 8c ran the gate with one core kept busy (`python -c "while True: pass"` beside it), as a stray process had done for PR 8b's runs.

`--backend d3d12 --timers` adds a table of every GPU timer (the passes) of the examples on both backends, from the examples' `--stats-timers`, to find the passes a gap is in.

`--backend webgpu` (a build with `-DRASM_WEBGPU=ON`) measures WebGPU once per Dawn backend that `--dawn` names (`d3d12,vulkan` by default, on a Mac `metal`, through `RASM_WEBGPU_BACKEND`), each in a column of its own against Vulkan; its default workloads are the `backend_*` tests and examples 01 and 04 (`WEBGPU_WORKLOADS`), and `--examples` names others that run on WebGPU: 02, 05, 06, 09 and 11. On a Mac `--backend metal,webgpu` compares it with RASM's Metal backend, with no GPU times (`D82`) but the time from frame to frame ("Frame, mean"), and without the `backend_*` tests, which write only GPU times. `--backend d3d12,webgpu` adds D3D12's column to the same run, built with both options into `build/perf/<sha>-d3d12-webgpu`.

`--backend metal` (on a Mac with Metal 4; the script builds with `-DRASM_METAL=ON` into `build/perf/<sha>-metal`, in the `macOS-release` preset as on every Mac) measures Metal beside Vulkan; its workloads are D3D12's: the backend tests and examples 01, 02, 04, 05, 09 and 11 (`METAL_WORKLOADS`).

## Reporting how RASM runs on your machine

`python3 tools/test_report.py` (`python` on Windows) runs every example of the Release build without a window (60 frames each, a fixed time step) and writes `rasm-report.zip`: `report.md` (the system, the GPU and driver, `vulkaninfo --summary` when it is installed, and a table of the examples), the last frame of each example in `images/`, and what each one printed in `logs/`. A crash, a hang (300 s), an error or a validation message shows in the table, and the exit code is then 1. When the images are more than GitHub takes in one file (25 MB), the last of them go into `rasm-report-2.zip`. Attach every zip to a [platform report](https://github.com/adel-elmala/rasm/issues/new?template=platform_report.yml).

`--examples <folder>` runs the examples of another folder, `--backend vulkan|d3d12|metal|webgpu` picks the backend, and `--only 02_gltf,05_city` runs some of them. The script needs Python 3.8 and nothing else, and sends nothing. It replaces your home folder, user name and computer name in the report and the logs, because a GitHub issue is public. Look through the zip all the same.

## Prebuilt examples, viewer and game

`python3 tools/package_examples.py --version 0.2.0` builds the examples, the viewer and the fox game as three folders that run on their own and packs them into `build/rasm-examples-0.2.0-<system>.zip`, `build/rasm-viewer-0.2.0-<system>.zip` and `build/rasm-fox-game-0.2.0-<system>.zip`, for the release page. It configures the Release preset in `build/<preset>-package` with `RASM_EXAMPLE_PORTABLE=ON` (the programs look for `assets/`, `shaders/` and their libraries beside themselves), every backend of this system (on macOS Vulkan and Metal, without WebGPU) and `RASM_TRACY=OFF`. On Windows the zips leave out D3D12's debug layer, so the programs run there without validation on D3D12. Each zip also holds the licenses of the libraries and a README, and the examples' has `test_report.py`. Then the script unpacks each zip into a temporary folder and tries it there, so a file that is missing from the package shows: it runs `test_report.py`, and it opens a small scan with the viewer, which writes `build/rasm-viewer-<version>-<system>.png`, and plays a moment of the game's demo, which writes `build/rasm-fox-game-<version>-<system>.png`.

`.github/workflows/package.yml` makes the Windows and macOS zips of all three for a tag `v*`, or by hand, as artifacts of its run. It publishes nothing, and its runners have no GPU, so run the zips on a real machine before you attach them to a release. The macOS programs are not signed by a registered developer: the README in each zip says how to allow them.

`cartoon-character` stays out of the examples, because its license is not known (`LEFT_OUT` in the script); `02_gltf` shows another model in its place. `tools/package_licenses/` holds the notices of the libraries built into Slang and Dawn and of `dxil.dll`, which their vcpkg ports do not install: when a port's version changes, check them again.

## Making a release

1. Set the version in `CMakeLists.txt`, `vcpkg.json` and `ports/rasm/vcpkg.json`, and in every `find_package(rasm 0.x ...)` (`tests/consumer/CMakeLists.txt`, the README, this guide, `docs/api/index.html` and `docs/api/c-api.html`), because a package of another minor version is refused. Turn the changelog's `[Unreleased]` into the version. Run `tools/check_port.py`, and merge that.
2. Every model in the prebuilt examples needs a known license. Then tag the commit `v<version>`. `package.yml` makes the zips of the examples and the viewer: run them on real machines, then attach them to the release.
3. The port downloads the tag's archive and checks its hash, which exists only now. Put `curl -sL https://github.com/adel-elmala/rasm/archive/v<version>.tar.gz | shasum -a 512` into `SHA512` in `ports/rasm/portfile.cmake` and commit it. Then write the port into `versions/`, and commit and merge that too:

   ```bash
   mkdir -p versions && [ -f versions/baseline.json ] || echo '{"default":{}}' > versions/baseline.json
   $VCPKG_ROOT/vcpkg x-add-version --all --x-builtin-ports-root=./ports --x-builtin-registry-versions-dir=./versions
   ```

   `versions/` names each port by the git hash of its folder, so the port's files must be committed first, and never change for a version that is out: a fix raises `port-version`.
4. Put the hash of the merged commit in the release notes, as the baseline for `vcpkg-configuration.json`, and try it in an empty project.

## Profiling with Tracy

A build with the CMake option `RASM_TRACY` is instrumented with [Tracy](https://github.com/wolfpld/tracy). The presets turn it on; everywhere else it is off (`add_subdirectory`, or a configure without a preset). **Do not ship a program with it:** the client listens on TCP port 8086 while the program runs. Before you install RASM for a program you ship, configure with `-DRASM_TRACY=OFF`; `cmake --install` warns when it is on. Without it the zones compile to nothing and no Tracy library is linked; building RASM still needs the `tracy` port, for its headers.

Tracy runs in on-demand mode: nothing is recorded until a profiler connects, so an unprofiled run does not buffer events. The client listens on `127.0.0.1` only (`TRACY_ONLY_LOCALHOST`, set for the `tracy` port in the overlay triplets in `cmake/triplets/`), so running an example does not make the firewall ask for network access. Connect from the same machine; to profile from another one, remove that option and rebuild. Zones from before the connection are lost, so start the profiler first to see startup work such as `createPipeline`, `fillTexture` and the first `syncGpuScene`.

The profiler must be the same version as the client that vcpkg installed (0.13.1 today), or it refuses the connection. Use the matching Tracy release, or build it from the port's `gui-tools` feature. For a capture without the GUI, the `cli-tools` feature builds `tracy-capture` and `tracy-csvexport`:

```
tracy-capture -a 127.0.0.1 -o trace.tracy -f -s 8
tracy-csvexport trace.tracy
```

`python .claude/skills/tracy-profile/scripts/tracy.py setup` builds both into `build/tracy-tools/` from the same vcpkg checkout, so their version always matches the client. The same script also captures an example and summarizes the trace.
