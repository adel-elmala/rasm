// clang-format off
#pragma once

#include "rasm/handle.h"

#include "glm/glm.hpp"

#include <cstdint>
#include <string>
#include <variant>
#include <vector>

namespace rasm
{
    constexpr uint32_t  MAX_FRAMES_IN_FLIGHT        = 2;
    constexpr uint32_t  MAX_COLOR_ATTACHMENTS       = 4;
    // The most slots of binding 0 of the bindless set RendererConfig::maxBindlessTextures may ask for: a slot fits the
    // low 16 bits of a bindless index, and a backend may put its sampler's bits above them (D3D12).
    constexpr uint32_t  MAX_BINDLESS_TEXTURES       = 1u << 16;
    // The slot argument of RenderContext::addBindlessTexture that asks for any
    // free slot. No bindless index is this value.
    constexpr uint32_t  ANY_BINDLESS_SLOT           = 0xFFFFFFFF;
    // Binding 1 of the bindless set: storage images, each one mip of a texture, that compute shaders write. The slots
    // below RESERVED_STORAGE_IMAGES are the environment bake's; storage render targets take the others.
    constexpr uint32_t  MAX_BINDLESS_STORAGE_IMAGES = 1024;
    constexpr uint32_t  RESERVED_STORAGE_IMAGES     = 32;
    constexpr uint32_t  PUSH_CONSTANTS_SIZE         = 16;
    // Sentinel written by the CPU when a material slot has no texture bound; the shader must
    // never sample the bindless array with this index.
    constexpr uint32_t  INVALID_TEXTURE_INDEX       = 0xFFFFFFFF;

    // DEFAULT: the system's own. Of the backends in this build, the first that starts on this machine, in this order:
    // METAL, VULKAN, DX12, WEBGPU. So Metal on a Mac, Vulkan on Windows and Linux, and WebGPU in a web page.
    // RenderContext::getBackend says which one runs.
    enum class Backend
    {
        VULKAN,
        DX12,
        METAL,
        WEBGPU,
        DEFAULT
    };

    // Who owns the window and the input. SDL: RASM opens a window and reads its events. HEADLESS: no window and no
    // events; each frame renders into an offscreen swapchain of windowWidth x windowHeight pixels, which
    // Engine::readFrame copies back. NATIVE: the application's window (EngineConfig::nativeWindow), its event loop and
    // its input, which it passes on with Engine::addInputEvent, setWindowSize and setWindowContentScale.
    enum class PlatformType
    {
        SDL,
        HEADLESS,
        NATIVE,
    };

    enum class NativeWindowType
    {
        NONE,
        WINDOWS,
        X11,
        XCB,
        WAYLAND,
        METAL,
        CANVAS,
    };

    // Windows an engine draws into at once, the main one included; a handle index of 0 is never used, so 7 fit.
    constexpr uint32_t   MAX_WINDOWS             = 8;
    // The main window's handle index: the engine makes it first.
    constexpr uint32_t   MAIN_WINDOW_INDEX       = 1;

    // A window of the application's, which RASM draws into. RASM never changes it, and it must live longer than the
    // engine (or than Engine::removeWindow). An X11 or XCB window is its id cast to a pointer.
    struct NativeWindow
    {
        NativeWindowType type                = NativeWindowType::NONE;
        void*            display             = nullptr;  // WINDOWS: HINSTANCE (nullptr: the executable's); X11: Display*; XCB: xcb_connection_t*; WAYLAND: wl_display*
        void*            window              = nullptr;  // WINDOWS: HWND; X11: Window; XCB: xcb_window_t; WAYLAND: wl_surface*; METAL: CAMetalLayer*; CANVAS: const char*, a page's canvas as a CSS selector ("#canvas")
        uint32_t         pixelWidth          = 0;        // the drawable's size in pixels; 0: the config's windowWidth x windowHeight
        uint32_t         pixelHeight         = 0;
        float            contentScale        = 1.0f;     // the display's scale setting (1.5 at 150 %), which sizes the UI
        bool             operator==(const NativeWindow&) const = default;
    };

    enum class Format
    {
        UNKNOWN,
        R8G8B8A8_UNORM,
        R8G8B8A8_SRGB,
        B8G8R8A8_SRGB,
        B8G8R8A8_UNORM,         // the swapchain's encoded view, which the UI draws through (Swapchain::getEncodedFormat)
        R8G8B8_UNORM,
        R16G16B16A16_SFLOAT,
        R32G32B32_SFLOAT,
        R32G32B32A32_SFLOAT,
        D24_UNORM_S8_UINT,
        D32_SFLOAT,
        D32_SFLOAT_S8_UINT,
        R32G32_SFLOAT,
        U16_UINT,
        U32_UINT,
        BC4_UNORM,
        BC5_UNORM,
        BC7_UNORM,
        BC7_SRGB,
        ASTC_4x4_UNORM,
        ASTC_4x4_SRGB,
        ETC2_R8G8B8A8_UNORM,
        ETC2_R8G8B8A8_SRGB,
        EAC_R11_UNORM,
        EAC_R11G11_UNORM,
        R16G16_SFLOAT,
        R16_UNORM,              // one channel: a terrain tile's heights (rasm/terrain.h)
        R32_SFLOAT,
        R8_UNORM,               // one byte: a font's distance atlas (rasm/text.h)
        R32G32B32A32_UINT,      // four words: the pick pass's ids and positions (rasm/picking.h)
        R16G16B16A16_UNORM,     // a 16-bit image in a data slot, such as a normal map; the last value: VulkanDevice::FORMAT_COUNT
    };

    // The scene passes' HDR color, and a scene target's optional second color: each pixel's motion since the last frame,
    // in UV units, for addTaaPass.
    constexpr Format    SCENE_COLOR_FORMAT          = Format::R16G16B16A16_SFLOAT;
    constexpr Format    MOTION_FORMAT               = Format::R16G16_SFLOAT;

    enum class ShaderType
    {
        VERTEX,
        FRAGMENT,
        VERTEX_FRAGMENT,
        COMPUTE,
        ALL,            // every stage
        TASK,
        MESH,
    };

    enum class PrimitiveTopology
    {
        TRIANGLE_LIST,
        LINE_LIST,
        POINT_LIST,
        TRIANGLE_STRIP,
        LINE_STRIP,
    };

    enum class CullMode
    {
        NONE,
        FRONT,
        BACK,
    };

    enum class BlendMode
    {
        NONE,
        PREMULTIPLIED_ALPHA,
        ADDITIVE,
        WEIGHTED,               // color 1 blends as PREMULTIPLIED_ALPHA and the other colors add: weighted blended OIT's sums
        WEIGHTED_MOTION,        // as WEIGHTED, but color 1's color channels add and only its alpha blends as PREMULTIPLIED_ALPHA
        ADDITIVE_COLOR,         // color 0 adds and the other colors blend as PREMULTIPLIED_ALPHA: added light over the motion behind it
    };

    // Result of acquire, present and swapchain recreation.
    enum class SwapchainStatus
    {
        OK,
        SUBOPTIMAL,     // the image was acquired/presented, but the swapchain should be recreated
        OUT_OF_DATE,    // the swapchain is unusable (or the surface is 0x0) until it is recreated
        FAILURE
    };

    // How Renderer::render smooths edges. MSAA_nX draws the scene with n samples per pixel and resolves them in a pass of
    // the graph (Renderer::addMsaaResolvePass). TAA jitters the view and blends the frames (Renderer::addTaaPass).
    enum class AntiAliasing
    {
        NONE,
        MSAA_2X,
        MSAA_4X,
        MSAA_8X,
        TAA,
        DEFAULT,    // View::antiAliasing: the EngineConfig value; in EngineConfig, NONE
    };

    // When a window shows a finished frame. Where a window lacks a mode, IMMEDIATE becomes MAILBOX and MAILBOX
    // becomes FIFO, which every window has, with a warning in the log. A headless run shows no frame, so it has no effect there.
    enum class PresentMode
    {
        FIFO,       // vsync: a frame waits for the screen's refresh, so the frame rate is at most the refresh rate
        MAILBOX,    // at a refresh the screen takes the newest frame, and older ones are dropped: no cap and no tearing
        IMMEDIATE,  // vsync off: the screen takes a frame at once, so the image can tear
    };

    enum class DebugView
    {
        NONE,
        NORMALS,
        UVS,
        OVERDRAW,
        LODS,
        CULLING,
        LIGHT_COUNT,
        MESHLETS,
    };

    enum class MeshletPath
    {
        OFF,
        VERTEX_PULLING,
        MESH_SHADERS,
        AUTO,
    };

    // What the RASM window's Buffers section shows of a frame resource (Renderer::setInspection).
    enum class InspectKind
    {
        COLOR,              // a color of a render target: a motion color as a direction and length, any other one with exposure
        DEPTH,              // a render target's depth, as view depth
        HIZ,                // a scene view's Hi-Z level, as view depth
        LIGHT_CLUSTERS,     // a scene view's lights per cluster of a depth slice, or per screen tile, as heat
    };

    constexpr uint32_t  INSPECT_ALL_SAMPLES     = UINT32_MAX;   // Inspection::sample: the samples' average
    constexpr uint32_t  INSPECT_TILES           = 24;           // Inspection::level of LIGHT_CLUSTERS: the screen tiles' counts, after the 24 slices

    struct Inspection
    {
        std::string  target                  = {};       // the render target's RenderTargetDesc::name, for HIZ and LIGHT_CLUSTERS the view's; empty: nothing
        InspectKind  kind                    = InspectKind::COLOR;
        uint32_t     attachment              = 0;        // COLOR: which color
        uint32_t     face                    = 0;        // a cube target's face; HIZ, LIGHT_CLUSTERS: the view's face
        uint32_t     level                   = 0;        // HIZ: the level; LIGHT_CLUSTERS: the depth slice, or INSPECT_TILES
        uint32_t     sample                  = 0;        // a multisampled target's sample, or INSPECT_ALL_SAMPLES
        uint32_t     channel                 = 0;        // COLOR: 0 all, 1 to 4 red, green, blue or alpha alone as gray
        float        exposure                = 1.0f;     // COLOR: the value's multiplier before it is clamped to 0..1; motion: its gain
        float        depthRange              = 50.0f;    // DEPTH, HIZ: the view depth shown black, of a perspective view
        EntityHandle entity                  = {};       // the GPU tables' rows of this entity
    };

    // What an AssetLoader is made with: the EngineConfig fields of loading.
    struct AssetLoaderConfig
    {
        std::string  assetRoot               = {};       // relative load paths resolve against it; a relative one against the executable's folder
        uint32_t     loadThreads             = 0;        // workers that read and decode loads; 0: the hardware's threads minus one for the main thread (at least 1)
        uint64_t     loadMemoryBudget        = 512ull << 20; // decoded loads in memory at once (in jobs, or waiting for upload); a load that would pass it waits in the queue
        std::string  cookedRoot              = {};       // rasm-cook's output folder (its rasm-cook.json): a source path loads its cooked file; relative: against the executable's folder
        bool         cookedOnly              = false;    // with cookedRoot: a path the package lacks fails, instead of loading its source with a warning
    };

    // What a Renderer is made with: EngineConfig without the platform, which a Renderer does not choose (its windows are
    // the application's, or offscreen images), and without the AssetLoaderConfig fields. A field added here goes into
    // EngineConfig too, and into toRendererConfig, toEngineConfig and tests/rendererConfigTests.cpp.
    struct RendererConfig
    {
        std::string  appName                 = {};
        int          windowWidth             = 0;        // in points, which mouse positions use; headless: the offscreen swapchain's size in pixels
        int          windowHeight            = 0;
        NativeWindow nativeWindow            = {};       // the application's window to draw into; type NONE: offscreen images (headless)
        bool         enableValidation        = false;
        bool         enableSyncValidation    = false;
        bool         enableGpuValidation     = false;
        Backend      preferredBackend        = Backend::DEFAULT;
        std::string  shaderDir               = {};
        std::string  cacheDir                = "cache";  // compiled shaders and the pipeline cache, beside the executable (an absolute path as is); "": no disk caches
        std::string  shaderPack              = {};       // rasm-cook's shader pack (shaders.rpak): its shaders are read, not compiled; relative: against the executable's folder. {target} in it is the backend's code: spirv, dxil, wgsl or msl (shaders.{target}.rpak)
        bool         shaderPackOnly          = false;    // with shaderPack: every shader comes from the pack, found by its name, entry point and defines; shaderDir is not read, so a game ships no .slang. The pack must be this RASM's
        std::string  shaderRecord            = {};       // a file: the shaders compiled from source (an application's own, made in code) are added to it at shutdown, for rasm-cook shaders --record; "": none
        uint32_t     shaderThreads           = 0;        // shaders compiled in the background; 0: half the hardware threads, at most 8. A cold cache costs about 100 MB a thread for about 1 s
        // The geometryPool* sizes are limits: each buffer starts small and grows with the meshes (only the sub-mesh table and the points are made whole).
        uint32_t     geometryPoolVertices    = 1u << 21; // 64 B each: 128 MiB, and 12 B for a copy of the position alone, which shadow maps read: 24 MiB
        uint32_t     geometryPoolColors      = 1u << 20; // 4 B each: 4 MiB, made with the first mesh that has some
        uint32_t     geometryPoolSkins       = 1u << 20; // a skinned vertex's joints and weights, 16 B each: 16 MiB, made with the first skinned mesh
        uint32_t     geometryPoolMorphs      = 1u << 20; // a morph target's change to a vertex, 24 B each: 24 MiB, made with the first mesh that has some
        uint32_t     geometryPoolIndices     = 1u << 24; // 4 B each: 64 MiB
        uint32_t     geometryPoolSubMeshes   = 1u << 14; // 200 B each
        uint32_t     geometryPoolMeshlets    = 1u << 17; // a meshlet's bounds and index range, 48 B each: 6 MiB
        uint32_t     geometryPoolMeshletData = 1u << 23; // with mesh shaders: meshlets' vertices and triangles, 4 B each (32 MiB, about 50k meshlets)
        uint32_t     geometryPoolPoints      = 1u << 20; // point cloud chunks, 8 B each: a point takes one, half of one more for its color and for its second scalar, 8 MiB; lowered to the device's largest buffer
        uint32_t     maxInstances            = 1u << 16; // 164 B each, twice (one copy per frame slot)
        uint32_t     maxLights               = 1u << 14; // 68 B each, twice
        uint32_t     maxMaterials            = 1u << 12; // materials alive at once, 352 B each, twice
        uint32_t     maxBindlessTextures     = 1u << 14; // sampled textures at once (slots of the bindless set), at most MAX_BINDLESS_TEXTURES and what the device allows
        uint32_t     maxAnimatedEntities     = 1u << 14; // entities that play a clip, 120 B each, twice
        uint32_t     animationPoolBytes      = 16u << 20; // the nodes, key times and values of every loaded animation
        uint32_t     maxMorphWeights         = 1u << 16; // the morph weights of every posed entity, 4 B each, four times
        uint32_t     maxParticles            = 1u << 18; // the particle pool of every emitter, 32 B each, twice; made at the first emitter (16 MiB)
        bool         showStats               = false;
        float        fixedDeltaTime          = 0.0f;     // seconds per frame for the cameras, the UI and the stats' refresh; 0: the measured frame time
        bool         occlusionCulling        = true;     // two-pass Hi-Z culling in the shaded views' scene passes; false keeps frustum culling only
        uint32_t     occlusionMinDraws       = 1024;     // a view with fewer draws, a big mesh counting one per 64 meshlets, skips occlusion culling: it would cost more than it saves. So does one where it hides next to nothing, for 32 frames at a time; 0: never skipped
        bool         meshLods                = true;
        float        lodErrorPixels          = 1.0f;
        int32_t      forcedLod               = -1;
        MeshletPath  meshletPath             = MeshletPath::AUTO; // Renderer::setMeshletPath; AUTO: MESH_SHADERS where the GPU has them, else OFF
        uint32_t     maxViewMeshlets         = 1u << 16; // VERTEX_PULLING: meshlet draws per scene view and frame slot, 20 B each (1.3 MiB); past it a mesh is drawn whole
        bool         asyncCompute            = false;
        bool         transferQueue           = true;     // loads copy their data on a queue family that only copies (the copy engine), where the GPU has one; else on the graphics queue
        bool         clusteredLighting       = true;     // false: every pixel shades every light of the scene
        bool         hostImageCopy           = true;     // where the device copies a format on the host into video memory at full speed; false: every texture comes from the staging ring
        bool         bloom                   = false;    // Renderer::render adds the bloom passes (Camera::bloomStrength)
        bool         ambientOcclusion        = false;    // Renderer::render darkens the environment's light in corners and under things (Camera::ambientOcclusion)
        bool         environmentShadows      = false;    // Renderer::render shadows the environment's light: under a roof less of the sky arrives (Camera::environmentShadows)
        bool         ui                      = false;    // Dear ImGui (CMake RASM_IMGUI): the RASM window on F1 and Renderer::setUiCallback
        AntiAliasing antiAliasing            = AntiAliasing::NONE; // Renderer::render's scene target: MSAA draws it with several samples per pixel
        PresentMode  presentMode             = PresentMode::FIFO; // when a window shows a frame: MAILBOX or IMMEDIATE turn vsync off
        bool         computePoints           = true;     // Renderer::setComputePoints: small points by the compute rasterizer (up to 6 pixels at a chunk's centre and 8 at its nearest point; 4 in an orthographic view, 2 under MSAA); false: by triangles
    };

    // What an Engine is made with: the RendererConfig and AssetLoaderConfig fields, flat (designated initializers), and
    // the platform. A field added here goes into its part's struct too, and into the conversions below.
    struct EngineConfig
    {
        std::string  appName                 = {};
        PlatformType platform                = PlatformType::SDL;
        int          windowWidth             = 0;        // in points, which mouse positions use; headless: the offscreen swapchain's size in pixels
        int          windowHeight            = 0;
        NativeWindow nativeWindow            = {};       // PlatformType::NATIVE: the window to draw into
        bool         enableValidation        = false;
        bool         enableSyncValidation    = false;
        bool         enableGpuValidation     = false;
        Backend      preferredBackend        = Backend::DEFAULT;
        std::string  assetRoot               = {};
        std::string  shaderDir               = {};
        std::string  cacheDir                = "cache";  // compiled shaders and the pipeline cache, beside the executable (an absolute path as is); "": no disk caches
        std::string  shaderPack              = {};       // rasm-cook's shader pack (shaders.rpak): its shaders are read, not compiled; relative: against the executable's folder. {target} in it is the backend's code: spirv, dxil, wgsl or msl (shaders.{target}.rpak)
        bool         shaderPackOnly          = false;    // with shaderPack: every shader comes from the pack, found by its name, entry point and defines; shaderDir is not read, so a game ships no .slang. The pack must be this RASM's
        std::string  shaderRecord            = {};       // a file: the shaders compiled from source (an application's own, made in code) are added to it at shutdown, for rasm-cook shaders --record; "": none
        uint32_t     shaderThreads           = 0;        // shaders compiled in the background; 0: half the hardware threads, at most 8. A cold cache costs about 100 MB a thread for about 1 s
        // The geometryPool* sizes are limits: each buffer starts small and grows with the meshes (only the sub-mesh table and the points are made whole).
        uint32_t     geometryPoolVertices    = 1u << 21; // 64 B each: 128 MiB, and 12 B for a copy of the position alone, which shadow maps read: 24 MiB
        uint32_t     geometryPoolColors      = 1u << 20; // 4 B each: 4 MiB, made with the first mesh that has some
        uint32_t     geometryPoolSkins       = 1u << 20; // a skinned vertex's joints and weights, 16 B each: 16 MiB, made with the first skinned mesh
        uint32_t     geometryPoolMorphs      = 1u << 20; // a morph target's change to a vertex, 24 B each: 24 MiB, made with the first mesh that has some
        uint32_t     geometryPoolIndices     = 1u << 24; // 4 B each: 64 MiB
        uint32_t     geometryPoolSubMeshes   = 1u << 14; // 200 B each
        uint32_t     geometryPoolMeshlets    = 1u << 17; // a meshlet's bounds and index range, 48 B each: 6 MiB
        uint32_t     geometryPoolMeshletData = 1u << 23; // with mesh shaders: meshlets' vertices and triangles, 4 B each (32 MiB, about 50k meshlets)
        uint32_t     geometryPoolPoints      = 1u << 20; // point cloud chunks, 8 B each: a point takes one, half of one more for its color and for its second scalar, 8 MiB; lowered to the device's largest buffer
        uint32_t     maxInstances            = 1u << 16; // 164 B each, twice (one copy per frame slot)
        uint32_t     maxLights               = 1u << 14; // 68 B each, twice
        uint32_t     maxMaterials            = 1u << 12; // materials alive at once, 352 B each, twice
        uint32_t     maxBindlessTextures     = 1u << 14; // sampled textures at once (slots of the bindless set), at most MAX_BINDLESS_TEXTURES and what the device allows
        uint32_t     maxAnimatedEntities     = 1u << 14; // entities that play a clip, 120 B each, twice
        uint32_t     animationPoolBytes      = 16u << 20; // the nodes, key times and values of every loaded animation
        uint32_t     maxMorphWeights         = 1u << 16; // the morph weights of every posed entity, 4 B each, four times
        uint32_t     maxParticles            = 1u << 18; // the particle pool of every emitter, 32 B each, twice; made at the first emitter (16 MiB)
        uint32_t     loadThreads             = 0;        // workers that read and decode loads; 0: the hardware's threads minus one for the main thread (at least 1). A game with threads of its own sets fewer
        uint64_t     loadMemoryBudget        = 512ull << 20; // decoded loads in memory at once (in jobs, or waiting for upload); a load that would pass it waits in the queue
        std::string  cookedRoot              = {};       // AssetLoaderConfig::cookedRoot
        bool         cookedOnly              = false;
        bool         showStats               = false;
        float        fixedDeltaTime          = 0.0f;     // seconds per frame for the cameras, the UI and the stats' refresh; 0: the measured frame time
        bool         occlusionCulling        = true;     // two-pass Hi-Z culling in the shaded views' scene passes; false keeps frustum culling only
        uint32_t     occlusionMinDraws       = 1024;     // a view with fewer draws, a big mesh counting one per 64 meshlets, skips occlusion culling: it would cost more than it saves. So does one where it hides next to nothing, for 32 frames at a time; 0: never skipped
        bool         meshLods                = true;
        float        lodErrorPixels          = 1.0f;
        int32_t      forcedLod               = -1;
        MeshletPath  meshletPath             = MeshletPath::AUTO; // Renderer::setMeshletPath; AUTO: MESH_SHADERS where the GPU has them, else OFF
        uint32_t     maxViewMeshlets         = 1u << 16; // VERTEX_PULLING: meshlet draws per scene view and frame slot, 20 B each (1.3 MiB); past it a mesh is drawn whole
        bool         asyncCompute            = false;
        bool         transferQueue           = true;     // loads copy their data on a queue family that only copies (the copy engine), where the GPU has one; else on the graphics queue
        bool         clusteredLighting       = true;     // false: every pixel shades every light of the scene
        bool         hostImageCopy           = true;     // where the device copies a format on the host into video memory at full speed; false: every texture comes from the staging ring
        bool         bloom                   = false;    // Renderer::render adds the bloom passes (Camera::bloomStrength)
        bool         ambientOcclusion        = false;    // Renderer::render darkens the environment's light in corners and under things (Camera::ambientOcclusion)
        bool         environmentShadows      = false;    // Renderer::render shadows the environment's light: under a roof less of the sky arrives (Camera::environmentShadows)
        bool         ui                      = false;    // Dear ImGui (CMake RASM_IMGUI): the RASM window on F1 and Renderer::setUiCallback
        AntiAliasing antiAliasing            = AntiAliasing::NONE; // Renderer::render's scene target: MSAA draws it with several samples per pixel
        PresentMode  presentMode             = PresentMode::FIFO; // when a window shows a frame: MAILBOX or IMMEDIATE turn vsync off
        bool         computePoints           = true;     // Renderer::setComputePoints: small points by the compute rasterizer (up to 6 pixels at a chunk's centre and 8 at its nearest point; 4 in an orthographic view, 2 under MSAA); false: by triangles
        bool         operator==(const EngineConfig&) const = default;
    };

    // The renderer's part of an EngineConfig. tests/rendererConfigTests.cpp checks that every field arrives.
    inline RendererConfig toRendererConfig(const EngineConfig& config)
    {
        return {
            .appName                 = config.appName,
            .windowWidth             = config.windowWidth,
            .windowHeight            = config.windowHeight,
            .nativeWindow            = config.nativeWindow,
            .enableValidation        = config.enableValidation,
            .enableSyncValidation    = config.enableSyncValidation,
            .enableGpuValidation     = config.enableGpuValidation,
            .preferredBackend        = config.preferredBackend,
            .shaderDir               = config.shaderDir,
            .cacheDir                = config.cacheDir,
            .shaderPack              = config.shaderPack,
            .shaderPackOnly          = config.shaderPackOnly,
            .shaderRecord            = config.shaderRecord,
            .shaderThreads           = config.shaderThreads,
            .geometryPoolVertices    = config.geometryPoolVertices,
            .geometryPoolColors      = config.geometryPoolColors,
            .geometryPoolSkins       = config.geometryPoolSkins,
            .geometryPoolMorphs      = config.geometryPoolMorphs,
            .geometryPoolIndices     = config.geometryPoolIndices,
            .geometryPoolSubMeshes   = config.geometryPoolSubMeshes,
            .geometryPoolMeshlets    = config.geometryPoolMeshlets,
            .geometryPoolMeshletData = config.geometryPoolMeshletData,
            .geometryPoolPoints      = config.geometryPoolPoints,
            .maxInstances            = config.maxInstances,
            .maxLights               = config.maxLights,
            .maxMaterials            = config.maxMaterials,
            .maxBindlessTextures     = config.maxBindlessTextures,
            .maxAnimatedEntities     = config.maxAnimatedEntities,
            .animationPoolBytes      = config.animationPoolBytes,
            .maxMorphWeights         = config.maxMorphWeights,
            .maxParticles            = config.maxParticles,
            .showStats               = config.showStats,
            .fixedDeltaTime          = config.fixedDeltaTime,
            .occlusionCulling        = config.occlusionCulling,
            .occlusionMinDraws       = config.occlusionMinDraws,
            .meshLods                = config.meshLods,
            .lodErrorPixels          = config.lodErrorPixels,
            .forcedLod               = config.forcedLod,
            .meshletPath             = config.meshletPath,
            .maxViewMeshlets         = config.maxViewMeshlets,
            .asyncCompute            = config.asyncCompute,
            .transferQueue           = config.transferQueue,
            .clusteredLighting       = config.clusteredLighting,
            .hostImageCopy           = config.hostImageCopy,
            .bloom                   = config.bloom,
            .ambientOcclusion        = config.ambientOcclusion,
            .environmentShadows      = config.environmentShadows,
            .ui                      = config.ui,
            .antiAliasing            = config.antiAliasing,
            .presentMode             = config.presentMode,
            .computePoints           = config.computePoints,
        };
    }

    // An Engine's config from its parts: its renderer's, its platform and its AssetLoader's (Engine::getConfig).
    inline EngineConfig toEngineConfig(const RendererConfig& config, PlatformType platform, const AssetLoaderConfig& loader)
    {
        return {
            .appName                 = config.appName,
            .platform                = platform,
            .windowWidth             = config.windowWidth,
            .windowHeight            = config.windowHeight,
            .nativeWindow            = config.nativeWindow,
            .enableValidation        = config.enableValidation,
            .enableSyncValidation    = config.enableSyncValidation,
            .enableGpuValidation     = config.enableGpuValidation,
            .preferredBackend        = config.preferredBackend,
            .assetRoot               = loader.assetRoot,
            .shaderDir               = config.shaderDir,
            .cacheDir                = config.cacheDir,
            .shaderPack              = config.shaderPack,
            .shaderPackOnly          = config.shaderPackOnly,
            .shaderRecord            = config.shaderRecord,
            .shaderThreads           = config.shaderThreads,
            .geometryPoolVertices    = config.geometryPoolVertices,
            .geometryPoolColors      = config.geometryPoolColors,
            .geometryPoolSkins       = config.geometryPoolSkins,
            .geometryPoolMorphs      = config.geometryPoolMorphs,
            .geometryPoolIndices     = config.geometryPoolIndices,
            .geometryPoolSubMeshes   = config.geometryPoolSubMeshes,
            .geometryPoolMeshlets    = config.geometryPoolMeshlets,
            .geometryPoolMeshletData = config.geometryPoolMeshletData,
            .geometryPoolPoints      = config.geometryPoolPoints,
            .maxInstances            = config.maxInstances,
            .maxLights               = config.maxLights,
            .maxMaterials            = config.maxMaterials,
            .maxBindlessTextures     = config.maxBindlessTextures,
            .maxAnimatedEntities     = config.maxAnimatedEntities,
            .animationPoolBytes      = config.animationPoolBytes,
            .maxMorphWeights         = config.maxMorphWeights,
            .maxParticles            = config.maxParticles,
            .loadThreads             = loader.loadThreads,
            .loadMemoryBudget        = loader.loadMemoryBudget,
            .cookedRoot              = loader.cookedRoot,
            .cookedOnly              = loader.cookedOnly,
            .showStats               = config.showStats,
            .fixedDeltaTime          = config.fixedDeltaTime,
            .occlusionCulling        = config.occlusionCulling,
            .occlusionMinDraws       = config.occlusionMinDraws,
            .meshLods                = config.meshLods,
            .lodErrorPixels          = config.lodErrorPixels,
            .forcedLod               = config.forcedLod,
            .meshletPath             = config.meshletPath,
            .maxViewMeshlets         = config.maxViewMeshlets,
            .asyncCompute            = config.asyncCompute,
            .transferQueue           = config.transferQueue,
            .clusteredLighting       = config.clusteredLighting,
            .hostImageCopy           = config.hostImageCopy,
            .bloom                   = config.bloom,
            .ambientOcclusion        = config.ambientOcclusion,
            .environmentShadows      = config.environmentShadows,
            .ui                      = config.ui,
            .antiAliasing            = config.antiAliasing,
            .presentMode             = config.presentMode,
            .computePoints           = config.computePoints,
        };
    }

    // The AssetLoader's part of an EngineConfig.
    inline AssetLoaderConfig toAssetLoaderConfig(const EngineConfig& config)
    {
        return {.assetRoot = config.assetRoot, .loadThreads = config.loadThreads, .loadMemoryBudget = config.loadMemoryBudget, .cookedRoot = config.cookedRoot, .cookedOnly = config.cookedOnly};
    }

    // What the engine-wide pools hold now: live objects, and the used part of each pool. A destroyed object's share comes
    // back once the GPU has finished the frames that may use it, so a streaming application stays flat.
    struct PoolStats
    {
        uint32_t     entities                = 0;
        uint32_t     meshes                  = 0;
        uint32_t     materials               = 0;
        uint32_t     lights                  = 0;
        uint32_t     textures                = 0;        // textures and render target attachments
        uint32_t     bindlessTextures        = 0;        // slots of binding 0 held by a texture
        uint64_t     vertices                = 0;        // of EngineConfig::geometryPoolVertices
        uint64_t     indices                 = 0;        // of geometryPoolIndices
        uint64_t     subMeshes               = 0;        // of geometryPoolSubMeshes
        uint64_t     meshlets                = 0;        // of geometryPoolMeshlets
        uint64_t     instances               = 0;        // instance rows, of maxInstances
        uint64_t     animationPoolBytes      = 0;        // of animationPoolBytes
        uint32_t     releasesWaiting         = 0;        // destroyed objects the GPU may still use
        uint64_t     points                  = 0;        // 8 B units of geometryPoolPoints
    };

    // The load workers now. Decoded bytes are those of the loads that started and are not uploaded yet.
    struct LoadStats
    {
        uint32_t     workers                 = 0;
        uint32_t     queued                  = 0;        // jobs that wait for a worker or for the budget
        uint32_t     running                 = 0;
        uint64_t     decodedBytes            = 0;        // of EngineConfig::loadMemoryBudget
        uint64_t     peakDecodedBytes        = 0;        // since the engine started
    };

    struct Swapchain
    {
        std::vector<TextureHandle>      imageHandles;
        Format                          imageFormat;
        uint32_t                        width   = 0; // swapchain extent in pixels
        uint32_t                        height  = 0;
    };

    struct EnvironmentRaw
    {
        uint32_t                width   = 0;
        uint32_t                height  = 0;
        std::vector<uint16_t>   pixels;         // RGBA16F, linear
    };

    struct RenderTargetAttachments
    {
        TextureHandle color[rasm::MAX_COLOR_ATTACHMENTS];
        TextureHandle depth;
    };

    struct RenderTarget
    {
        RenderTargetAttachments attachments[rasm::MAX_FRAMES_IN_FLIGHT];
        uint32_t width;
        uint32_t height;
        Format colorFormats[rasm::MAX_COLOR_ATTACHMENTS];
        uint32_t colorCount;
        Format depthFormat;
        glm::vec4 clearColor;
        bool history;
        uint32_t samples = 1;
        uint32_t version = 0;   // counts the times its textures were made: a resize or a new placement keeps their handles but not their contents
        uint32_t storageSlots[rasm::MAX_FRAMES_IN_FLIGHT][rasm::MAX_COLOR_ATTACHMENTS] = {}; // binding 1 slot of each color of a storage target per frame slot, UINT32_MAX otherwise
    };

} // namespace rasm
// clang-format on
