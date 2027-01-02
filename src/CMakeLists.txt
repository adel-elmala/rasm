# required external libs
# The Vulkan headers come from vcpkg, at the version volk is generated for, so volk, VMA, vk-bootstrap and RASM see one
# header version. Nothing links the Vulkan loader: volk loads it at run time (D24), so the SDK is not needed to build.
# ktxImage.cpp names Vulkan formats, so every build with the loaders needs the headers.
find_package(VulkanHeaders CONFIG REQUIRED)
if (RASM_VULKAN)
    # Without this, volk's config adds the SDK's headers (VULKAN_SDK) to its targets.
    set(VOLK_PULL_IN_VULKAN OFF)
    find_package(volk CONFIG REQUIRED)
    find_package(vk-bootstrap CONFIG REQUIRED)
    find_package(VulkanMemoryAllocator CONFIG REQUIRED)
endif()
find_package(glm CONFIG REQUIRED)
find_package(Tracy CONFIG REQUIRED)
find_package(Stb REQUIRED)
find_package(spdlog CONFIG REQUIRED)
find_path(EARCUT_HPP_INCLUDE_DIRS "mapbox/earcut.hpp" REQUIRED)
find_package(meshoptimizer CONFIG REQUIRED)
if (RASM_SLANG)
    find_package(slang CONFIG REQUIRED)
endif()
find_package(ZLIB REQUIRED)
# rasm::rasm's: the SDL platform and the file loaders.
if (NOT EMSCRIPTEN)
    find_package(SDL3 CONFIG REQUIRED)
endif()
find_package(tinyobjloader CONFIG REQUIRED)
find_package(Ktx CONFIG REQUIRED)
if (EMSCRIPTEN)
    # KTX passes its own page's link options on to every program: a 96 KB stack, another allocator, WebGL emulation.
    set_property(TARGET KTX::ktx PROPERTY INTERFACE_LINK_OPTIONS "")
endif()
find_package(laszip REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)
find_path(TINYGLTF_INCLUDE_DIRS "tiny_gltf.h" REQUIRED)
if (RASM_IMGUI)
    find_package(imgui CONFIG REQUIRED)
endif()
# The D3D12 backend (src/rhi/d3d12/, Windows): the DirectX headers of the Agility SDK it loads, and D3D12MA.
if (RASM_D3D12)
    find_package(directx-headers CONFIG REQUIRED)
    find_package(D3D12MemoryAllocator CONFIG REQUIRED)
endif()
# The WebGPU backend (src/rhi/webgpu/): Dawn's webgpu_dawn library on Windows and macOS. In a page it is the browser's,
# through Dawn's port for Emscripten.
if (RASM_WEBGPU AND NOT EMSCRIPTEN)
    find_package(Dawn CONFIG REQUIRED)
endif()
# The Metal backend (src/rhi/metal/, macOS): Apple's metal-cpp headers, which have no CMake package.
if (RASM_METAL)
    find_path(RASM_METAL_CPP_DIR Metal/Metal.hpp PATH_SUFFIXES metal-cpp REQUIRED)
endif()

# Two libraries. rasm::renderer is the renderer alone (rasm::Renderer, RenderContext, the UI, the native and headless
# platforms, the camera and input helpers): it links no SDL3, tinygltf, tinyobjloader or libktx. rasm::rasm adds the
# all-in-one Engine, the SDL platform and the AssetLoader with the file loaders' libraries, and links rasm::renderer.
add_library(rasm_renderer STATIC)
add_library(rasm::renderer ALIAS rasm_renderer)
set_target_properties(rasm_renderer PROPERTIES EXPORT_NAME renderer)
set(rasm_targets rasm_renderer)
# For a page rasm::rasm has no SDL: an Engine there draws into the page's canvas.
add_library(rasm STATIC)
add_library(rasm::rasm ALIAS rasm)
list(APPEND rasm_targets rasm)

# Every header in include/ is public and installed, so a new one needs no list entry. The C API's header belongs to its
# shared libraries.
file(GLOB_RECURSE RASM_PUBLIC_HEADERS CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/include/*.h")
list(FILTER RASM_PUBLIC_HEADERS EXCLUDE REGEX "/rasm_c\.h$")
target_sources(rasm_renderer PUBLIC FILE_SET HEADERS BASE_DIRS "${PROJECT_SOURCE_DIR}/include" FILES ${RASM_PUBLIC_HEADERS})

target_sources(rasm_renderer PRIVATE
    "thirdparty_impl.cpp"
    "core/cacheFile.cpp"
    "core/handle.cpp"
    "core/pageBuffer.cpp"
    "core/rangeAllocator.cpp"
    "core/threadClock.cpp"
    "core/threadPriority.cpp"
    "core/utils.cpp"
    "core/workerPool.cpp"
    "platform/paths.cpp"
    "platform/headlessPlatform.cpp"
    "platform/cameraInput.cpp"
    "platform/input.cpp"
    "platform/nativePlatform.cpp"
    "assets/mesh.cpp"
    "assets/closedMesh.cpp"
    "assets/meshLod.cpp"
    "assets/meshlets.cpp"
    "assets/texture.cpp"
    "assets/environment.cpp"
    "assets/material.cpp"
    "scene/scene.cpp"
    "scene/sky.cpp"
    "scene/entity.cpp"
    "scene/camera.cpp"
    "scene/cameraController.cpp"
    "scene/light.cpp"
    "scene/transform.cpp"
    "scene/terrain.cpp"
    "scene/vector.cpp"
    "scene/text.cpp"
    "scene/pointCloud.cpp"
    "scene/glyphs.cpp"
    "scene/pointCloudOctree.cpp"
    "scene/colormap.cpp"
    "scene/tileResidency.cpp"
    "scene/tileStreamer.cpp"
    "renderer/blendSort.cpp"
    "renderer/ambientOcclusion.cpp"
    "renderer/autoExposure.cpp"
    "renderer/bloom.cpp"
    "renderer/environmentBake.cpp"
    "renderer/environmentShadow.cpp"
    "renderer/frameStats.cpp"
    "renderer/geometryPool.cpp"
    "renderer/gpuScene.cpp"
    "renderer/clipPlanes.cpp"
    "renderer/fog.cpp"
    "renderer/grid.cpp"
    "renderer/lightClusters.cpp"
    "renderer/animation.cpp"
    "renderer/animationPlayback.cpp"
    "renderer/animationAttachment.cpp"
    "renderer/animationPose.cpp"
    "renderer/animationTime.cpp"
    "renderer/gpuTable.cpp"
    "renderer/labelPlacement.cpp"
    "renderer/renderGraph.cpp"
    "renderer/renderer.cpp"
    "renderer/renderSpace.cpp"
    "renderer/pipelineWarmup.cpp"
    "renderer/shaderCache.cpp"
    "renderer/shaderCompiler.cpp"
    "renderer/wgslPrune.cpp"
    "renderer/shaderPack.cpp"
    "renderer/localShadows.cpp"
    "renderer/msaaResolve.cpp"
    "renderer/cameraAim.cpp"
    "renderer/picking.cpp"
    "renderer/pointRaster.cpp"
    "renderer/glyphCull.cpp"
    "renderer/particleRules.cpp"
    "renderer/particles.cpp"
    "renderer/decals.cpp"
    "renderer/export.cpp"
    "renderer/imageWriter.cpp"
    "renderer/sectionFill.cpp"
    "renderer/weightedBlend.cpp"
    "renderer/readback.cpp"
    "renderer/shadowCascades.cpp"
    "renderer/statsOverlay.cpp"
    "renderer/debugViews.cpp"
    "renderer/taa.cpp"
    "renderer/toneMap.cpp"
    "renderer/view.cpp"
    "renderer/viewGraph.cpp"
    "rhi/device.cpp"
    "rhi/memoryAliasing.cpp"
    "rhi/offscreenSwapchain.cpp"
    "rhi/mipChain.cpp"
    "rhi/renderContext.cpp"
    "rhi/resource.cpp"
    "rhi/releaseQueue.cpp"
    "rhi/textureStates.cpp"
    "rhi/uploadManager.cpp"
)
# The default backend; left out only with RASM_VULKAN=OFF.
if (RASM_VULKAN)
    target_sources(rasm_renderer PRIVATE
        "rhi/vulkan/vulkanCommandBuffer.cpp"
        "rhi/vulkan/vulkanDevice.cpp"
        "rhi/vulkan/vulkanPipelineCache.cpp"
        "rhi/vulkan/vulkanQueue.cpp"
        "rhi/vulkan/vulkanSurface.cpp"
        "rhi/vulkan/vulkanSwapchain.cpp"
        "rhi/vulkan/vulkanUtils.cpp"
    )
    target_link_libraries(rasm_renderer PRIVATE Vulkan::Headers volk::volk GPUOpen::VulkanMemoryAllocator vk-bootstrap::vk-bootstrap)
    # Every Vulkan function comes from volk (D24): no prototypes from vulkan.h, no global device functions (each VulkanDevice
    # calls through its own table), and VMA takes its pointers from vmaImportVulkanFunctionsFromVolk.
    # volk::volk is built without VK_USE_PLATFORM_* defines, and the VolkDeviceTable it fills must have RASM's layout, so
    # RASM never defines them (a platform's functions would need volk::volk_headers and VOLK_IMPLEMENTATION instead).
    target_compile_definitions(rasm_renderer PRIVATE RASM_VULKAN=1 VK_NO_PROTOTYPES VOLK_NO_DEVICE_PROTOTYPES VMA_STATIC_VULKAN_FUNCTIONS=0 VMA_DYNAMIC_VULKAN_FUNCTIONS=0)
endif()
# Chosen at run time (EngineConfig::preferredBackend); built only with RASM_D3D12. d3d12.lib and dxgi.lib come with
# D3D12MA, and Agility's D3D12Core.dll is loaded from the D3D12 folder beside the module (RasmRuntimeDlls.cmake).
if (RASM_D3D12)
    target_sources(rasm_renderer PRIVATE
        "rhi/d3d12/d3d12CommandBuffer.cpp"
        "rhi/d3d12/d3d12DescriptorHeap.cpp"
        "rhi/d3d12/d3d12Device.cpp"
        "rhi/d3d12/d3d12PipelineCache.cpp"
        "rhi/d3d12/d3d12Queue.cpp"
        "rhi/d3d12/d3d12Swapchain.cpp"
        "rhi/d3d12/d3d12Utils.cpp"
    )
    target_link_libraries(rasm_renderer PRIVATE Microsoft::DirectX-Headers Microsoft::DirectX-Guids GPUOpen::D3D12MemoryAllocator)
    target_compile_definitions(rasm_renderer PRIVATE RASM_D3D12=1)
endif()
# Chosen at run time like D3D12; built only with RASM_WEBGPU. Dawn picks its own D3D12, Vulkan or Metal
# underneath (RASM_WEBGPU_BACKEND), and loads the Vulkan loader itself when it runs on Vulkan.
if (RASM_WEBGPU)
    target_sources(rasm_renderer PRIVATE
        "rhi/webgpu/webgpuBindings.cpp"
        "rhi/webgpu/webgpuCommandBuffer.cpp"
        "rhi/webgpu/webgpuDevice.cpp"
        "rhi/webgpu/webgpuQueue.cpp"
        "rhi/webgpu/webgpuSwapchain.cpp"
        "rhi/webgpu/webgpuUtils.cpp"
    )
    if (EMSCRIPTEN)
        target_compile_options(rasm_renderer PRIVATE --use-port=emdawnwebgpu)
        target_link_options(rasm_renderer INTERFACE --use-port=emdawnwebgpu)
    else()
        target_link_libraries(rasm_renderer PRIVATE dawn::webgpu_dawn)
    endif()
    target_compile_definitions(rasm_renderer PRIVATE RASM_WEBGPU=1)
endif()
# Chosen at run time like D3D12; built only with RASM_METAL. metal-cpp is header-only (its implementation is in
# thirdparty_impl.cpp) and the frameworks come with macOS, so a consumer needs no package for them.
if (RASM_METAL)
    target_sources(rasm_renderer PRIVATE
        "rhi/metal/metalCommandBuffer.cpp"
        "rhi/metal/metalDevice.cpp"
        "rhi/metal/metalQueue.cpp"
        "rhi/metal/metalSwapchain.cpp"
        "rhi/metal/metalUtils.cpp"
    )
    target_include_directories(rasm_renderer SYSTEM PRIVATE "$<BUILD_INTERFACE:${RASM_METAL_CPP_DIR}>")
    target_link_libraries(rasm_renderer PRIVATE "-framework Foundation" "-framework Metal" "-framework QuartzCore")
    target_compile_definitions(rasm_renderer PRIVATE RASM_METAL=1)
endif()

if (NOT EMSCRIPTEN)
    target_sources(rasm PRIVATE "platform/sdlPlatform.cpp")
endif()
target_sources(rasm PRIVATE
    "engine.cpp"
    "thirdparty_loaders_impl.cpp"
    "assets/assetLoader.cpp"
    "assets/fontLoad.cpp"
    "assets/lasFormat.cpp"
    "assets/geoKeys.cpp"
    "assets/pointCloudLoad.cpp"
    "assets/copcFile.cpp"
    "assets/copcWriter.cpp"
    "assets/lazChunkTable.cpp"
    "assets/meshLoad.cpp"
    "assets/materialImport.cpp"
    "assets/textureLoad.cpp"
    "assets/environmentLoad.cpp"
    "assets/environmentImage.cpp"
    "assets/meshImport.cpp"
    "assets/gltfAccessor.cpp"
    "assets/animationImport.cpp"
    "assets/morphImport.cpp"
    "assets/skinImport.cpp"
    "assets/ktxImage.cpp"
    "assets/cookedMesh.cpp"
    "assets/cookedAssets.cpp"
    "assets/sceneFile.cpp"
    "assets/sceneFormat.cpp"
)

# Dear ImGui: the UI renderer, the RASM window and its input from RASM's InputEvents. PUBLIC, so the application's ImGui calls use the same
# static library and context as RASM's, and RASM_IMGUI tells its code that the UI exists.
if (RASM_IMGUI)
    target_sources(rasm_renderer PRIVATE
        "platform/uiPlatform.cpp"
        "renderer/engineUi.cpp"
        "renderer/inspector.cpp"
        "renderer/ui.cpp"
    )
    target_link_libraries(rasm_renderer PUBLIC imgui::imgui)
    target_compile_definitions(rasm_renderer PUBLIC RASM_IMGUI)
endif()

# Debug and Release share one install prefix, and their libraries can't be swapped: the Windows runtimes differ.
set_target_properties(${rasm_targets} PROPERTIES DEBUG_POSTFIX "d")

target_compile_features(rasm_renderer PUBLIC cxx_std_20)

target_link_libraries(rasm_renderer PUBLIC glm::glm)
# Slang compiles the shaders at run time. Without it (RASM_SLANG off) every shader comes from a shader pack
# (RendererConfig::shaderPack) that a build with Slang cooked, and a shader the pack lacks fails with an error naming it.
if (RASM_SLANG)
    target_sources(rasm_renderer PRIVATE "renderer/slangCompiler.cpp")
    target_link_libraries(rasm_renderer PRIVATE slang::slang)
    target_compile_definitions(rasm_renderer PRIVATE RASM_SLANG=1)
else()
    target_compile_definitions(rasm_renderer PRIVATE RASM_SLANG=0)
endif()
target_link_libraries(rasm_renderer PRIVATE meshoptimizer::meshoptimizer)
# The export writes PNG and EXR files a band at a time through deflate (src/renderer/imageWriter.cpp).
target_link_libraries(rasm_renderer PRIVATE ZLIB::ZLIB)

target_link_libraries(rasm PUBLIC rasm_renderer)
# ktxImage.cpp names Vulkan formats (vulkan_core.h); rasm_renderer's PRIVATE Vulkan::Headers does not reach rasm.
target_link_libraries(rasm PRIVATE Vulkan::Headers)
target_link_libraries(rasm PRIVATE tinyobjloader::tinyobjloader)
target_link_libraries(rasm PRIVATE KTX::ktx)
target_link_libraries(rasm PRIVATE laszip::laszip)
target_link_libraries(rasm PRIVATE nlohmann_json::nlohmann_json)
if (EMSCRIPTEN)
    # A page's program ends at a throw, so a damaged file must fail without one (parseSceneFile does the same).
    target_compile_definitions(rasm PRIVATE TINYGLTF_NOEXCEPTION)
endif()
if (NOT EMSCRIPTEN)
    target_link_libraries(rasm PRIVATE SDL3::SDL3)
endif()

# Library configuration macros live here, never in a .cpp (B2). PUBLIC so every consumer that
# includes glm sees the same definitions (ODR) and gets a Vulkan [0, 1] clip-space depth range.
target_compile_definitions(rasm_renderer PUBLIC GLM_FORCE_DEPTH_ZERO_TO_ONE)
target_compile_definitions(rasm_renderer PRIVATE RASM_SHADER_DIR="${RASM_SHADER_DIR}" RASM_VERSION="${PROJECT_VERSION}")

# What both libraries share: the private headers under src/, stb, tinygltf and earcut (header-only: the renderer
# compiles stb_image, stb_image_write and stb_image_resize2 and the vector builders' earcut, rasm tinygltf, which calls
# stb_image), spdlog, Tracy, the flags.
foreach (rasm_target ${rasm_targets})
    target_link_libraries(${rasm_target} PRIVATE spdlog::spdlog)
    # Without RASM_TRACY only its headers are used, whose zone macros are then empty.
    if (RASM_TRACY)
        target_link_libraries(${rasm_target} PRIVATE Tracy::TracyClient)
    else()
        target_include_directories(${rasm_target} SYSTEM PRIVATE $<TARGET_PROPERTY:Tracy::TracyClient,INTERFACE_INCLUDE_DIRECTORIES>)
    endif()
    target_compile_definitions(${rasm_target} PRIVATE STBI_WINDOWS_UTF8 GLM_FORCE_EXPLICIT_CTOR)
    target_include_directories(${rasm_target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    # SYSTEM, like the imported targets' directories, so RASM_WARNINGS does not report warnings inside these headers.
    target_include_directories(${rasm_target} SYSTEM PRIVATE ${Stb_INCLUDE_DIR} ${TINYGLTF_INCLUDE_DIRS} ${EARCUT_HPP_INCLUDE_DIRS})
    # The instrumented static library needs the sanitizer runtime in whatever links it, including find_package(rasm) consumers.
    if (RASM_SANITIZERS)
        target_link_options(${rasm_target} INTERFACE -fsanitize=${rasm_sanitizers})
    endif()
    if (RASM_ENABLE_AVX2)
        if (MSVC)
            target_compile_options(${rasm_target} PRIVATE /arch:AVX2)
        elseif (CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
            target_compile_options(${rasm_target} PRIVATE -mavx2)
        else()
            message(FATAL_ERROR "RASM_ENABLE_AVX2 is not supported by this compiler")
        endif()
    endif()
endforeach()

# The C API (include/rasm/rasm_c.h): two shared libraries for C programs and language bindings, each with a static RASM
# inside. rasm_c_renderer holds the renderer alone (rasm::renderer); rasm_c adds the Engine and the AssetLoader (rasm::rasm).
# They export only the rasm_* functions.
if (RASM_C_API)
    # Linked into the shared libraries, so their code must be position independent where that is not the default.
    set_target_properties(rasm_renderer rasm PROPERTIES POSITION_INDEPENDENT_CODE ON)

    add_library(rasm_c_objects OBJECT "c/cApi.cpp" "c/cRenderer.cpp" "c/cScene.cpp" "c/cInput.cpp" "c/cViews.cpp" "c/cAnimation.cpp" "c/cParticles.cpp" "c/cDecals.cpp" "c/cTiles.cpp" "c/cTerrain.cpp" "c/cVector.cpp" "c/cText.cpp" "c/cPicking.cpp" "c/cPointCloud.cpp" "c/cGlyphs.cpp" "c/cExport.cpp" "c/cGraph.cpp" "c/cResources.cpp" "c/cDebug.cpp" "c/cUi.cpp")
    target_link_libraries(rasm_c_objects PRIVATE rasm_renderer spdlog::spdlog)

    add_library(rasm_c_renderer SHARED)
    add_library(rasm::c_renderer ALIAS rasm_c_renderer)
    target_link_libraries(rasm_c_renderer PRIVATE rasm_c_objects rasm_renderer)
    add_library(rasm_c SHARED "c/cLoader.cpp")
    add_library(rasm::c ALIAS rasm_c)
    target_link_libraries(rasm_c PRIVATE rasm_c_objects rasm spdlog::spdlog)
    set_target_properties(rasm_c_renderer PROPERTIES EXPORT_NAME c_renderer)
    set_target_properties(rasm_c PROPERTIES EXPORT_NAME c)

    foreach (rasm_target rasm_c_objects rasm_c_renderer rasm_c)
        target_compile_definitions(${rasm_target} PRIVATE RASM_C_BUILD GLM_FORCE_EXPLICIT_CTOR)
        target_include_directories(${rasm_target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
        set_target_properties(${rasm_target} PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON POSITION_INDEPENDENT_CODE ON)
    endforeach()
    foreach (rasm_target rasm_c_renderer rasm_c)
        target_sources(${rasm_target} PUBLIC FILE_SET HEADERS BASE_DIRS "${PROJECT_SOURCE_DIR}/include" FILES "${PROJECT_SOURCE_DIR}/include/rasm/rasm_c.h")
        set_target_properties(${rasm_target} PROPERTIES DEBUG_POSTFIX "d")
        # The static libraries inside have default visibility: only the C functions leave the library.
        if (APPLE)
            target_link_options(${rasm_target} PRIVATE "LINKER:-exported_symbol,_rasm_*")
        elseif (UNIX)
            # --exclude-libs would leave the C++ standard library's templates, which its headers make visible.
            target_link_options(${rasm_target} PRIVATE "LINKER:--version-script=${CMAKE_CURRENT_SOURCE_DIR}/c/exports.map")
            set_target_properties(${rasm_target} PROPERTIES LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/c/exports.map")
        endif()
    endforeach()
endif()

# They hold only the third-party *_IMPLEMENTATION code, so clang-tidy has nothing of RASM's to check there.
set_source_files_properties("thirdparty_impl.cpp" "thirdparty_loaders_impl.cpp" PROPERTIES SKIP_LINTING ON)
# A Debug build optimizes them: image decoding, mip chains and glTF parsing are most of a Debug start without it, and
# RASM's own code stays as easy to debug. meshoptimizer the same way, by its Release library; on Windows a Debug build
# cannot link that one (another C++ runtime).
set_property(SOURCE "thirdparty_impl.cpp" "thirdparty_loaders_impl.cpp" APPEND PROPERTY COMPILE_OPTIONS "$<$<AND:$<CONFIG:Debug>,$<NOT:$<CXX_COMPILER_ID:MSVC>>>:-O2>")
if (NOT WIN32)
    set_target_properties(meshoptimizer::meshoptimizer PROPERTIES MAP_IMPORTED_CONFIG_DEBUG Release)
endif()
# stb_image_resize2's deliberate tricks: it indexes before its sRGB table (array-bounds), reads info->user_data after
# clearing info in STBIR__FREE_AND_CLEAR (null, object-size) and copies with unaligned 8-byte stores in STBIR_MOVE_* (alignment).
# The other UBSan checks and ASan still cover the file.
if ("undefined" IN_LIST RASM_SANITIZERS)
    set_property(SOURCE "thirdparty_impl.cpp" APPEND PROPERTY COMPILE_OPTIONS "-fno-sanitize=array-bounds,null,object-size,alignment")
endif()
