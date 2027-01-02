cmake_minimum_required(VERSION 3.23)

# Before project(): the vcpkg toolchain installs the manifest's features when project() runs.
option(RASM_IMGUI "Build with Dear ImGui: EngineConfig::ui, the engine's debug window and the application's UI" ON)
if (RASM_IMGUI)
    list(APPEND VCPKG_MANIFEST_FEATURES "imgui")
endif()
# PROJECT_IS_TOP_LEVEL is project()'s.
string(COMPARE EQUAL "${CMAKE_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}" rasm_is_top_level)
option(RASM_BUILD_EXAMPLES "Build the example applications" ${rasm_is_top_level})
option(RASM_BUILD_GAME "Build the fox game (apps/fox_game), which needs miniaudio; not for a web page" ${rasm_is_top_level})
if (RASM_BUILD_GAME)
    list(APPEND VCPKG_MANIFEST_FEATURES "game")
endif()
option(RASM_BUILD_VIEWER "Build the point cloud viewer (apps/viewer), which needs RASM_IMGUI" ${rasm_is_top_level})
if (RASM_BUILD_VIEWER AND RASM_IMGUI)
    list(APPEND VCPKG_MANIFEST_FEATURES "viewer")
endif()
option(RASM_SLANG "Build with Slang, which compiles the shaders at run time; OFF: every shader comes from a shader pack (rasm-cook shaders)" ON)
if (RASM_SLANG)
    list(APPEND VCPKG_MANIFEST_FEATURES "slang")
endif()
# The Vulkan backend (src/rhi/vulkan/), Backend::DEFAULT's on Windows and Linux. OFF leaves out volk, vk-bootstrap and
# VMA, for a RASM that runs on another backend only, as in a browser.
option(RASM_VULKAN "Build the Vulkan backend; OFF needs another backend (RASM_D3D12, RASM_METAL or RASM_WEBGPU)" ON)
if (RASM_VULKAN)
    list(APPEND VCPKG_MANIFEST_FEATURES "vulkan")
endif()
# The D3D12 backend (src/rhi/d3d12/, development plan phase 6), chosen at run time with EngineConfig::preferredBackend.
# The option also brings DXC, which Slang needs to compile the shaders to DXIL (rasm-cook shaders --target dxil), and
# puts its DLLs and the Agility SDK's next to each executable.
option(RASM_D3D12 "Build the D3D12 backend (Windows), with DXC for the DXIL shader target" OFF)
if (RASM_D3D12)
    list(APPEND VCPKG_MANIFEST_FEATURES "d3d12")
endif()
# The WebGPU backend (src/rhi/webgpu/, development plan phase 6) through Dawn, chosen at run time like D3D12. On Windows
# Dawn has its D3D12 and Vulkan backends, on macOS its Metal one.
option(RASM_WEBGPU "Build the WebGPU backend through Dawn (Windows, macOS) or the browser (Emscripten), with the WGSL shader target" OFF)
if (RASM_WEBGPU)
    list(APPEND VCPKG_MANIFEST_FEATURES "webgpu")
endif()
# The Metal backend (src/rhi/metal/, development plan phase 6) through Metal 4 and Apple's metal-cpp, chosen at run time
# like D3D12, and Backend::DEFAULT's on a Mac. macOS only; the device needs macOS 26 and an Apple GPU (M1 or later), and
# the MSL shader target compiles with no other tool (the Metal framework compiles MSL at run time). On by default on a Mac,
# but not inside another project, which would have to bring metal-cpp.
set(rasm_metal_default OFF)
if (APPLE AND rasm_is_top_level)
    set(rasm_metal_default ON)
endif()
option(RASM_METAL "Build the Metal 4 backend (macOS), with the MSL shader target" ${rasm_metal_default})
if (RASM_METAL)
    list(APPEND VCPKG_MANIFEST_FEATURES "metal")
endif()

project(rasm VERSION 0.3.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# RASM uses no C++20 modules. Scanning for them puts @modmap arguments in compile_commands.json, which break clang-tidy.
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(RASM_ENABLE_AVX2 "Build the engine for AVX2-capable x86 CPUs" OFF)
option(RASM_BUILD_TESTS "Build the unit tests" ${PROJECT_IS_TOP_LEVEL})
option(RASM_INSTALL "Generate the install and export rules" ${PROJECT_IS_TOP_LEVEL})
option(RASM_BUILD_TOOLS "Build rasm-cook, the asset cooker (tools/cook)" ${PROJECT_IS_TOP_LEVEL})
# The client listens on a TCP port while the program runs, so a shipped program is built without it (D16).
option(RASM_TRACY "Build with the Tracy profiler's client, for developing RASM; never ship it" OFF)
option(RASM_C_API "Build the C API's shared libraries, rasm_c and rasm_c_renderer (include/rasm/rasm_c.h)" ${PROJECT_IS_TOP_LEVEL})
# Downloads cimgui (cmake/RasmCimgui.cmake) for 33_c_render_graph's window from C; never part of RASM's libraries.
# Example 34 ships a shader pack per backend; with RASM_D3D12 its build also cooks the DXIL one, which takes DXC several
# minutes of CPU on a first build (in a process per hardware thread). CI's Windows job leaves it out, and its
# d3d12-warp job cooks it for the D3D12 image tests.
option(RASM_EXAMPLE_DXIL_PACK "With RASM_D3D12: cook example 34's DXIL shader pack in the build" ON)
# The WGSL one takes 16 s of an M4 Pro in Release. CI cooks it in windows-release only.
option(RASM_EXAMPLE_WGSL_PACK "With RASM_WEBGPU: cook example 34's WGSL shader pack in the build" ON)
# For tools/package_examples.py: the examples look for assets/, shaders/ and their libraries beside themselves, not in this
# repository.
option(RASM_EXAMPLE_PORTABLE "Build the examples to run from a folder of their own (tools/package_examples.py)" OFF)
option(RASM_C_IMGUI_EXAMPLE "Draw a Dear ImGui window from C in 33_c_render_graph, through a cimgui built for it (downloaded)" OFF)
if (RASM_C_IMGUI_EXAMPLE AND NOT (RASM_C_API AND RASM_IMGUI AND RASM_BUILD_EXAMPLES))
    message(FATAL_ERROR "RASM_C_IMGUI_EXAMPLE needs RASM_C_API, RASM_IMGUI and RASM_BUILD_EXAMPLES")
endif()
# C for the C API's example and header checks, which compile as C. The libraries themselves are C++.
if (RASM_C_API AND (RASM_BUILD_EXAMPLES OR RASM_BUILD_TESTS))
    enable_language(C)
endif()
set(RASM_SHADER_DIR "shaders" CACHE STRING "Default shader directory, resolved against the executable's directory if relative")
# The value ends up in a C string literal, where a Windows backslash would start an escape sequence.
cmake_path(CONVERT "${RASM_SHADER_DIR}" TO_CMAKE_PATH_LIST RASM_SHADER_DIR)

if (RASM_ENABLE_AVX2)
    if (APPLE AND CMAKE_OSX_ARCHITECTURES)
        set(rasm_avx2_architecture "${CMAKE_OSX_ARCHITECTURES}")
    else()
        set(rasm_avx2_architecture "${CMAKE_SYSTEM_PROCESSOR}")
    endif()
    if (NOT rasm_avx2_architecture MATCHES "^(AMD64|amd64|x86_64|X86_64|x86|i[3-6]86)$")
        message(FATAL_ERROR "RASM_ENABLE_AVX2 requires an x86-only target architecture")
    endif()
endif()

list(APPEND CMAKE_MODULE_PATH "${PROJECT_SOURCE_DIR}/cmake")

if (RASM_D3D12)
    if (NOT WIN32)
        message(FATAL_ERROR "RASM_D3D12 is for Windows")
    endif()
    # The directx12-agility port's D3D12Core.dll, which the device loads from a D3D12 folder beside the executable
    # (rasm_copy_runtime_dlls), and its debug layer, d3d12SDKLayers.dll, installed with the Debug files only; nothing
    # links them. Found by name: the port's CMake package asks for d3d12.lib by a search that misses the Windows SDK.
    set(rasm_agility_dir "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}")
    find_file(RASM_D3D12_CORE_DLL D3D12Core.dll PATHS "${rasm_agility_dir}/bin" NO_DEFAULT_PATH REQUIRED)
    find_file(RASM_D3D12_LAYERS_DLL d3d12SDKLayers.dll PATHS "${rasm_agility_dir}/debug/bin" NO_DEFAULT_PATH REQUIRED)
endif()
if (NOT (RASM_VULKAN OR RASM_D3D12 OR RASM_METAL OR RASM_WEBGPU))
    message(FATAL_ERROR "RASM_VULKAN=OFF needs another backend: RASM_D3D12, RASM_METAL or RASM_WEBGPU")
endif()
if (RASM_WEBGPU AND NOT (WIN32 OR APPLE OR EMSCRIPTEN))
    message(FATAL_ERROR "RASM_WEBGPU is for Windows, macOS and Emscripten")
endif()
# A web page gets the renderer, the Engine without SDL and the AssetLoader on the browser's WebGPU, with its shaders from a WGSL pack (rasm-cook shaders).
if (EMSCRIPTEN AND (NOT RASM_WEBGPU OR RASM_VULKAN OR RASM_SLANG OR RASM_C_API OR RASM_BUILD_TESTS OR RASM_BUILD_TOOLS OR RASM_INSTALL))
    message(FATAL_ERROR "An Emscripten build has WebGPU only, no Slang, C API, tests, tools or install: configure with the web preset")
endif()
if (RASM_METAL AND NOT APPLE)
    message(FATAL_ERROR "RASM_METAL is for macOS")
endif()
# Slang loads dxcompiler.dll, which loads dxil.dll, to compile to DXIL, and Dawn's D3D12 backend to compile its HLSL;
# nothing links them. The port names dxil.dll's Release path wrong, so both are found beside dxcompiler.dll.
if (RASM_D3D12 OR (RASM_WEBGPU AND WIN32))
    find_package(directx-dxc CONFIG REQUIRED)
endif()

include(GNUInstallDirs)
include(RasmAnalysis)

add_subdirectory(src)
# The examples cook their package with rasm_cook_assets, and the tests link rasm_cook, so the tool comes first.
if (RASM_BUILD_TOOLS OR RASM_BUILD_TESTS)
    add_subdirectory(tools/cook)
endif()
include(RasmCook)

if (RASM_BUILD_EXAMPLES)
    add_subdirectory(examples)
endif()

if (RASM_BUILD_GAME AND NOT EMSCRIPTEN)
    add_subdirectory(apps/fox_game)
endif()

# Its web page links with the options of the examples' pages.
if (RASM_BUILD_VIEWER AND RASM_IMGUI AND (RASM_BUILD_EXAMPLES OR NOT EMSCRIPTEN))
    add_subdirectory(apps/viewer)
endif()

if (RASM_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

if (RASM_INSTALL)
    include(RasmInstall)
endif()
