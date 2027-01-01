// clang-format off
#pragma once

#include "rasm/types.h"
#include "renderer/shaderCompiler.h"

#include <string>
#include <vector>

namespace rasm
{
    // The variant of the shaded pipelines an export's view draws with: its tile window and pixel scale (core.slang).
    constexpr const char*       EXPORT_VIEW_DEFINE      = "#define RASM_EXPORT_VIEW 1\n";
    // The opaque and MASK pipelines of a view whose scene has decals: only they pay for the decal loop.
    constexpr const char*       DECALS_DEFINE           = "#define RASM_DECALS 1\n";
    // The pipeline of opaque runs whose materials are all plain (isPlain in gpuScene.cpp).
    constexpr const char*       PLAIN_DEFINE            = "#define RASM_PLAIN 1\n";
    // The rasm.slang pipelines of a view whose camera has clip planes: their discard costs the early depth test.
    constexpr const char*       CLIP_DEFINE             = "#define RASM_CLIP 1\n";
    // The rasm.slang pipelines of a view with ambient occlusion: reading it costs registers also where there is none.
    constexpr const char*       OCCLUSION_DEFINE        = "#define RASM_OCCLUSION 1\n";
    // The rasm.slang, sky and particle pipelines of a view whose scene has fog: only they pay for it.
    constexpr const char*       FOG_DEFINE              = "#define RASM_FOG 1\n";
    // A view with soft shadows (ShadowDesc::lightSize): with fog and ambient occlusion in the same shaders, which ask
    // whether the view has them, so the three effects do not double each other's variants.
    constexpr const char*       SOFT_SHADOWS_DEFINE     = "#define RASM_SOFT_SHADOWS 1\n#define RASM_OCCLUSION 1\n#define RASM_FOG 1\n";
    // The compute path for points on a GPU without 64-bit atomics (RenderContext::hasBufferInt64Atomics): two words a pixel.
    constexpr const char*       POINT_WORDS_DEFINE      = "#define RASM_POINT_WORDS 1\n";
    // Put before a mesh pipeline's source for its pixel shader: a wave of it may shade triangles of several meshlets, so
    // several draws and materials, and it reads the textures with non-uniform indices (gpuPtr.slang's getTexture).
    constexpr const char*       MESH_PIXELS_DEFINE      = "#define RASM_MESH_PIXELS 1\n";

    struct ShaderCaps
    {
        bool                    meshShaders             = false;    // Renderer::hasMeshShaderPipelines
        bool                    bufferInt64Atomics      = false;
        bool                    independentBlend        = false;
        bool                    sampleRateShading       = false;
        bool                    encodedSwapchain        = false;    // the UI draws through the swapchain's UNORM view
        bool                    drawSlots               = false;    // tier B culls into draw slots (cull.slang's slotMain): WebGPU, no indirect draw count
    };

    // The effects whose shaders a pack holds. A view that uses one the pack left out is not drawn by a pack-only renderer.
    struct PackEffects
    {
        bool                    occlusion               = true;     // Camera::ambientOcclusion
        bool                    fog                     = true;     // Scene::fog
        bool                    softShadows             = true;     // ShadowDesc::lightSize
    };

    std::string                 getShaderVariant(const std::string& defines, const std::string& file);
    std::string                 readShaderFile(const RendererConfig& config, const std::string& file);
    void                        listWarmupShaders(const RendererConfig& config, const ShaderCaps& caps, std::vector<ShaderCompiler::Request>& requests);
    void                        listSceneShaders(const RendererConfig& config, bool motion, bool multisampled, bool exported, const ShaderCaps& caps,
                                                 std::vector<ShaderCompiler::Request>& requests);
    void                        listClipShaders(const RendererConfig& config, bool motion, bool multisampled, bool exported, const ShaderCaps& caps,
                                                std::vector<ShaderCompiler::Request>& requests);
    void                        listOcclusionShaders(const RendererConfig& config, bool motion, bool multisampled, const ShaderCaps& caps, std::vector<ShaderCompiler::Request>& requests);
    void                        listFogShaders(const RendererConfig& config, bool motion, bool multisampled, bool exported, bool occluded, const ShaderCaps& caps,
                                               std::vector<ShaderCompiler::Request>& requests);
    void                        listSoftShadowShaders(const RendererConfig& config, bool motion, bool multisampled, bool exported, const ShaderCaps& caps,
                                                      std::vector<ShaderCompiler::Request>& requests);
    void                        listDebugShaders(const RendererConfig& config, bool motion, bool clipped, const ShaderCaps& caps, std::vector<ShaderCompiler::Request>& requests);
    void                        listPackShaders(const std::string& shaderDir, ShaderCompiler::Target target, const PackEffects& effects, std::vector<ShaderCompiler::Request>& requests);
}
// clang-format on
