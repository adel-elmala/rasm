#include "renderer/pipelineWarmup.h"

#include "rasm/renderer.h"
#include "core/utils.h"
#include "platform/paths.h"
#include "renderer/geometryPool.h"
#include "renderer/gpuScene.h"
#include "renderer/shaderCompiler.h"
#include "renderer/weightedBlend.h"

#include "tracy/Tracy.hpp"

#include <string>
#include <vector>

namespace rasm
{
    namespace
    {
        constexpr const char *MOTION_DEFINE = "#define RASM_MOTION_VECTORS 1\n";
        constexpr const char *MASK_DEFINE = "#define RASM_ALPHA_MASK 1\n";
        constexpr const char *COVERAGE_DEFINES = "#define RASM_ALPHA_MASK 1\n#define RASM_ALPHA_TO_COVERAGE 1\n";
    }

    namespace
    {
        // The stages' module names and entry points as createGraphicsPipeline, createMeshScenePipeline and
        // createComputePipeline compile them, so a warmed shader has the key the pipeline asks for.
        void addGraphics(std::vector<ShaderCompiler::Request> &requests, const std::string &name, const std::string &source, const char *vertexEntryPoint, const char *fragmentEntryPoint)
        {
            requests.push_back({.source = source, .outputPath = name + ".vert.slang", .entryPoint = vertexEntryPoint});
            requests.push_back({.source = source, .outputPath = name + ".frag.slang", .entryPoint = fragmentEntryPoint});
        }

        void addMesh(std::vector<ShaderCompiler::Request> &requests, const std::string &name, const std::string &source, const char *meshEntryPoint, const char *fragmentEntryPoint)
        {
            requests.push_back({.source = source, .outputPath = name + ".task.slang", .entryPoint = "taskMain"});
            requests.push_back({.source = source, .outputPath = name + ".mesh.slang", .entryPoint = meshEntryPoint});
            requests.push_back({.source = MESH_PIXELS_DEFINE + source, .outputPath = name + ".frag.slang", .entryPoint = fragmentEntryPoint});
        }

        void addCompute(std::vector<ShaderCompiler::Request> &requests, const std::string &name, const std::string &source, const char *entryPoint)
        {
            requests.push_back({.source = source, .outputPath = name + ".comp.slang", .entryPoint = entryPoint});
        }

        // The defines of a scene target's kind, as getMotionDefine gives them.
        std::string getTargetDefine(bool motion, bool exported)
        {
            return exported ? EXPORT_VIEW_DEFINE : (motion ? MOTION_DEFINE : "");
        }

        // Particles (particles.cpp): without independentBlend every emitter is drawn sorted.
        void addParticleShaders(std::vector<ShaderCompiler::Request> &requests, const std::string &particles, const std::string &defines, const ShaderCaps &caps)
        {
            if (caps.independentBlend)
            {
                addGraphics(requests, "particlesAdditive", getShaderVariant(defines + "#define RASM_PARTICLE_ADDITIVE 1\n", particles), "vertMain", "fragMain");
                addGraphics(requests, "particlesWeighted", getShaderVariant(defines + "#define RASM_PARTICLE_WEIGHTED 1\n", particles), "vertMain", "fragMain");
            }
            addGraphics(requests, "particlesSorted", getShaderVariant(defines + "#define RASM_PARTICLE_SORTED 1\n", particles), "vertMain", "fragMain");
        }

        // Every shaded variant of rasm.slang for one kind of view, defines first.
        void addSurfaceShaders(std::vector<ShaderCompiler::Request> &requests, const std::string &rasm, const std::string &defines, bool multisampled, const ShaderCaps &caps)
        {
            const std::string maskDefines = defines + (multisampled ? COVERAGE_DEFINES : MASK_DEFINE);
            const std::string shaded = getShaderVariant(defines, rasm);
            addGraphics(requests, "rasm", shaded, "vertMain", "fragMain");
            addGraphics(requests, "rasmPlain", getShaderVariant(defines + PLAIN_DEFINE, rasm), "vertMain", "fragMain");
            if (caps.meshShaders)
            {
                addMesh(requests, "rasmMesh", shaded, "meshMain", "fragMain");
                addMesh(requests, "rasmPlainMesh", getShaderVariant(defines + PLAIN_DEFINE, rasm), "meshMain", "fragMain");
            }
            addGraphics(requests, "rasmMask", getShaderVariant(maskDefines, rasm), "vertMain", "fragMain");
            addGraphics(requests, "rasmPlainMask", getShaderVariant(defines + PLAIN_DEFINE + (multisampled ? COVERAGE_DEFINES : MASK_DEFINE), rasm), "vertMain", "fragMain");
            addGraphics(requests, "rasmBlend", getShaderVariant(defines + "#define RASM_ALPHA_BLEND 1\n", rasm), "vertMain", "fragMain");
            addGraphics(requests, "glyphs", getShaderVariant(defines + "#define RASM_GLYPHS 1\n", rasm), "vertMain", "fragMain");
            // Weighted and additive see-through materials (weightedBlend.cpp), where the device can blend their targets apart.
            if (caps.independentBlend)
            {
                addGraphics(requests, "rasmWeighted", getShaderVariant(defines + WEIGHTED_DEFINES, rasm), "vertMain", "fragMain");
                addGraphics(requests, "rasmWeightedGlyphs", getShaderVariant(defines + WEIGHTED_DEFINES + "#define RASM_GLYPHS 1\n", rasm), "vertMain", "fragMain");
                addGraphics(requests, "rasmAdditive", getShaderVariant(defines + WEIGHTED_ADDITIVE_DEFINES, rasm), "vertMain", "fragMain");
            }
            if (caps.meshShaders)
            {
                addMesh(requests, "rasmMeshMask", getShaderVariant(maskDefines, rasm), "meshMain", "fragMain");
                addMesh(requests, "rasmPlainMeshMask", getShaderVariant(defines + PLAIN_DEFINE + (multisampled ? COVERAGE_DEFINES : MASK_DEFINE), rasm), "meshMain", "fragMain");
            }
            // A scene with decals draws its opaque and MASK runs with these (decals.cpp).
            const std::string decalDefines = defines + DECALS_DEFINE;
            const std::string decalMaskDefines = decalDefines + (multisampled ? COVERAGE_DEFINES : MASK_DEFINE);
            addGraphics(requests, "rasmDecals", getShaderVariant(decalDefines, rasm), "vertMain", "fragMain");
            addGraphics(requests, "rasmDecalsMask", getShaderVariant(decalMaskDefines, rasm), "vertMain", "fragMain");
            if (caps.meshShaders)
            {
                addMesh(requests, "rasmDecalsMesh", getShaderVariant(decalDefines, rasm), "meshMain", "fragMain");
                addMesh(requests, "rasmDecalsMeshMask", getShaderVariant(decalMaskDefines, rasm), "meshMain", "fragMain");
            }
        }

        void addDebugShaders(std::vector<ShaderCompiler::Request> &requests, const std::string &rasm, const std::string &targetDefines, const ShaderCaps &caps)
        {
            const std::string defines = targetDefines + "#define RASM_DEBUG_VIEW 1\n";
            addGraphics(requests, "rasmDebug", getShaderVariant(defines, rasm), "vertMain", "fragMain");
            addGraphics(requests, "rasmDebugMask", getShaderVariant(defines + MASK_DEFINE, rasm), "vertMain", "fragMain");
            addGraphics(requests, "rasmDebugBlend", getShaderVariant(defines + "#define RASM_ALPHA_BLEND 1\n", rasm), "vertMain", "fragMain");
            if (caps.meshShaders)
            {
                addMesh(requests, "rasmDebugMesh", getShaderVariant(defines, rasm), "meshMain", "fragMain");
                addMesh(requests, "rasmDebugMeshMask", getShaderVariant(defines + MASK_DEFINE, rasm), "meshMain", "fragMain");
            }
        }

        ShaderCaps getShaderCaps(RenderContext &ctx, bool meshShaderPipelines)
        {
            return {.meshShaders = meshShaderPipelines,
                    .bufferInt64Atomics = ctx.hasBufferInt64Atomics(),
                    .independentBlend = ctx.hasIndependentBlend(),
                    .sampleRateShading = ctx.hasSampleRateShading(),
                    .encodedSwapchain = ctx.getSwapchainEncodedFormat() != Format::UNKNOWN,
                    .drawSlots = !ctx.hasIndirectDrawCount()};
        }
    }

    // A file of the shader folder; with shaderPackOnly none is read, as a game that ships only the pack has none (a
    // shader is then found by its name, entry point and the defines before the file).
    std::string readShaderFile(const RendererConfig &config, const std::string &file)
    {
        return config.shaderPackOnly ? std::string() : readFile(pathFromUtf8(config.shaderDir) / file);
    }

    // A variant's defines go before the file, and #line keeps the diagnostics' line numbers those of the file.
    std::string getShaderVariant(const std::string &defines, const std::string &file)
    {
        return defines.empty() ? file : defines + "#line 1\n" + file;
    }

    // The meshlet pipelines with task and mesh shaders can be made: the device has mesh shaders and the geometry pool
    // keeps the meshlet data they read.
    bool Renderer::hasMeshShaderPipelines() const
    {
        return ctx.hasMeshShaders() && geometryPool->meshletDataBuffer().isValid();
    }

    // Every shader a frame can need, in about the order the first frames ask for them: what the renderer queues at startup
    // for the shader workers (warmPipelines), and what rasm-cook puts in a shader pack for each variant
    // (listPackShaders). The variants and names must be the ones the pipelines are made with (gpuScene.cpp,
    // renderer.cpp, ...): a shader asked for under another key is compiled on the main thread, which the log says, and
    // is missing from a pack. Pure: it reads the shader files, nothing of a renderer.
    void listWarmupShaders(const RendererConfig &config, const ShaderCaps &caps, std::vector<ShaderCompiler::Request> &requests)
    {
        ZoneScoped;

        // What the first frame makes: the BRDF LUT, the tone map and the culling.
        const std::string environment = readShaderFile(config, "passes/environment.slang");
        addCompute(requests, "brdfLut", environment, "brdfMain");
        const std::string toneMap = readShaderFile(config, "passes/toneMap.slang");
        addGraphics(requests, "toneMap", toneMap, "vertMain", "fragMain");
        const std::string cull = readShaderFile(config, "passes/cull.slang");
        addCompute(requests, "cullCount", cull, "countMain");
        addCompute(requests, "cullWrite", cull, "writeMain");
        if (caps.drawSlots)
            addCompute(requests, "cullSlots", cull, "slotMain");
        if (config.occlusionCulling)
            addCompute(requests, "hiz", readShaderFile(config, "passes/hiz.slang"), "hizMain");
        const std::string lights = readShaderFile(config, "passes/lightClusters.slang");
        addCompute(requests, "lightCull", lights, "lightsMain");
        addCompute(requests, "lightTiles", lights, "tilesMain");
        addCompute(requests, "lightClusters", lights, "clustersMain");
        addCompute(requests, "decalClusters", lights, "decalClustersMain");

        const AntiAliasing antiAliasing = config.antiAliasing;
        listSceneShaders(config, antiAliasing == AntiAliasing::TAA, antiAliasing == AntiAliasing::MSAA_2X || antiAliasing == AntiAliasing::MSAA_4X || antiAliasing == AntiAliasing::MSAA_8X,
                         false, caps, requests);

        // What a scene asks for once it has shadows, an environment, see-through or animated meshes, labels or points.
        const std::string shadow = readShaderFile(config, "passes/shadow.slang");
        addGraphics(requests, "shadow", shadow, "vertMain", "fragMain");
        addGraphics(requests, "shadowMask", shadow, "vertMask", "fragMask");
        addGraphics(requests, "shadowPlainMask", getShaderVariant(PLAIN_DEFINE, shadow), "vertMask", "fragMask");
        // Whatever the configured meshlet path: setMeshletPath can choose another one at any frame.
        if (caps.meshShaders)
        {
            addMesh(requests, "shadowMesh", shadow, "meshMain", "fragMain");
            addMesh(requests, "shadowMeshMask", shadow, "meshMask", "fragMask");
            addMesh(requests, "shadowPlainMeshMask", getShaderVariant(PLAIN_DEFINE, shadow), "meshMask", "fragMask");
        }
        addCompute(requests, "meshletCount", cull, "meshletCountMain");
        addCompute(requests, "meshletWrite", cull, "meshletWriteMain");
        addCompute(requests, "environmentCube", environment, "cubeMain");
        addCompute(requests, "environmentDownsample", environment, "downsampleMain");
        addCompute(requests, "environmentSpecular", environment, "specularMain");
        addCompute(requests, "environmentIrradiance", environment, "irradianceMain");
        const std::string sky = readShaderFile(config, "passes/skyAtmosphere.slang");
        addCompute(requests, "skyTransmittance", sky, "transmittanceMain");
        addCompute(requests, "skyScattering", sky, "scatteringMain");
        addCompute(requests, "skyView", sky, "skyViewMain");
        addCompute(requests, "skyCube", sky, "skyCubeMain");
        const std::string sort = readShaderFile(config, "passes/sort.slang");
        for (const char *entryPoint : {"sortKeysMain", "sortMergeMain", "sortLocalMergeMain", "sortWriteMain"})
            addCompute(requests, "blendSort", sort, entryPoint);
        addCompute(requests, "animate", readShaderFile(config, "passes/animate.slang"), "animateMain");
        addCompute(requests, "animation blend", readShaderFile(config, "passes/animate.slang"), "blendMain");
        addCompute(requests, "animation attach", readShaderFile(config, "passes/animate.slang"), "attachMain");
        addCompute(requests, "skin", readShaderFile(config, "passes/skin.slang"), "skinMain");
        addCompute(requests, "labelDepth", readShaderFile(config, "passes/labelDepth.slang"), "labelDepthMain");
        const std::string bloom = readShaderFile(config, "passes/bloom.slang");
        addCompute(requests, "bloomFirstDownsample", bloom, "firstDownsampleMain");
        addCompute(requests, "bloomDownsample", bloom, "downsampleMain");
        addCompute(requests, "bloomUpsample", bloom, "upsampleMain");
        addCompute(requests, "autoExposure", readShaderFile(config, "passes/autoExposure.slang"), "meterMain");
        const std::string pointRaster = getShaderVariant(caps.bufferInt64Atomics ? "" : POINT_WORDS_DEFINE, readShaderFile(config, "passes/pointRaster.slang"));
        addCompute(requests, "pointReset", pointRaster, "resetMain");
        addCompute(requests, "pointClear", pointRaster, "clearMain");
        addCompute(requests, "pointRaster", pointRaster, "rasterMain");
        if (!caps.bufferInt64Atomics)
            addCompute(requests, "pointCopy", pointRaster, "copyMain");
        // Last: what a debug view shows its pixels with, the Inspect pass of the RASM window, and the picks.
        const std::string glyphCull = readShaderFile(config, "passes/glyphCull.slang");
        addCompute(requests, "glyphReset", glyphCull, "resetMain");
        addCompute(requests, "glyphCount", glyphCull, "countMain");
        addCompute(requests, "glyphWrite", glyphCull, "writeMain");
        const std::string particles = readShaderFile(config, "passes/particles.slang");
        const char *particleKernels[][2] = {{"particleSimulate", "simulateMain"}, {"particleDepth", "depthMain"}, {"particleCount", "countMain"}, {"particleScan", "scanMain"}, {"particleWrite", "writeMain"}, {"particleSortKeys", "sortKeysMain"}, {"particleSortMerge", "sortMergeMain"}, {"particleSortLocalMerge", "sortLocalMergeMain"}, {"particleSortWrite", "sortWriteMain"}};
        for (const auto &kernel : particleKernels)
            addCompute(requests, kernel[0], particles, kernel[1]);
        addGraphics(requests, "toneMapDebug", toneMap, "vertMain", "fragDebug");
        addGraphics(requests, "toneMapDebugHeat", toneMap, "vertMain", "fragDebugHeat");
        if (config.ui)
            addCompute(requests, "inspect", readShaderFile(config, "passes/inspect.slang"), "inspectMain");
        const std::string rasm = readShaderFile(config, "passes/rasm.slang");
        addGraphics(requests, "rasmPick", getShaderVariant("#define RASM_PICK 1\n", rasm), "vertMain", "pickMain");
        addGraphics(requests, "rasmPickMask", getShaderVariant(std::string("#define RASM_PICK 1\n") + MASK_DEFINE, rasm), "vertMain", "pickMain");
        addGraphics(requests, "rasmPickBlend", getShaderVariant("#define RASM_PICK 1\n#define RASM_ALPHA_BLEND 1\n", rasm), "vertMain", "pickMain");
        addGraphics(requests, "pointsPick", getShaderVariant("#define RASM_PICK 1\n", readShaderFile(config, "passes/points.slang")), "vertMain", "pickMain");
        addGraphics(requests, "rasmPickGlyphs", getShaderVariant("#define RASM_PICK 1\n#define RASM_GLYPHS 1\n", rasm), "vertMain", "pickMain");
        addCompute(requests, "export", readShaderFile(config, "passes/export.slang"), "exportMain");
        // The stats overlay and the UI, whose pipelines the renderer's constructor makes right after the warm-up, on the
        // main thread, which takes them off the queue: listed for the pack.
        addGraphics(requests, "statsOverlay", readShaderFile(config, "passes/statsOverlay.slang"), "vertMain", "fragMain");
#if defined(RASM_IMGUI)
        if (config.ui)
            addGraphics(requests, "ui", std::string(caps.encodedSwapchain ? "#define RASM_UI_ENCODED 1\n" : "") + readShaderFile(config, "passes/ui.slang"), "vertMain", "fragMain");
#endif
    }

    // Every shader the renderer can ask for, on any device of the target: the warm-up's with each capability that changes a
    // shader's source, every kind of scene target and every debug variant. rasm-cook writes them into a shader pack; a
    // request listed twice is one shader there. WebGPU has no mesh shaders and no 64-bit atomics (points by compute).
    void listPackShaders(const std::string &shaderDir, ShaderCompiler::Target target, const PackEffects &effects, std::vector<ShaderCompiler::Request> &requests)
    {
        RendererConfig config;
        config.shaderDir = shaderDir;
        config.occlusionCulling = true;
        config.ui = true;
        const bool wgsl = target == ShaderCompiler::Target::WGSL;
        // A GPU of the other targets may have no 64-bit atomics (an M1), and WGSL has none.
        for (uint32_t variant = 0; variant < (wgsl ? 4u : 8u); ++variant)
        {
            const ShaderCaps caps = {.meshShaders = !wgsl,
                                     .bufferInt64Atomics = !wgsl && (variant & 4u) == 0,
                                     .independentBlend = true,
                                     .sampleRateShading = (variant & 1u) != 0,
                                     .encodedSwapchain = (variant & 2u) != 0,
                                     .drawSlots = wgsl || target == ShaderCompiler::Target::MSL};
            listWarmupShaders(config, caps, requests);
            for (uint32_t kind = 0; kind < 8; ++kind)
            {
                listSceneShaders(config, (kind & 2u) != 0, (kind & 1u) != 0, (kind & 4u) != 0, caps, requests);
                listClipShaders(config, (kind & 2u) != 0, (kind & 1u) != 0, (kind & 4u) != 0, caps, requests);
                if (kind < 4 && effects.occlusion)
                    listOcclusionShaders(config, (kind & 2u) != 0, (kind & 1u) != 0, caps, requests);
                if (effects.fog)
                    listFogShaders(config, (kind & 2u) != 0, (kind & 1u) != 0, (kind & 4u) != 0, false, caps, requests);
                if (effects.softShadows)
                    listSoftShadowShaders(config, (kind & 2u) != 0, (kind & 1u) != 0, (kind & 4u) != 0, caps, requests);
                if (kind < 4 && effects.fog && effects.occlusion)
                    listFogShaders(config, (kind & 2u) != 0, (kind & 1u) != 0, false, true, caps, requests);
            }
            for (const bool motion : {false, true})
            {
                listDebugShaders(config, motion, false, caps, requests);
                listDebugShaders(config, motion, true, caps, requests);
            }
        }
    }

    // Queued at startup for the shader workers; the ones a debug view adds are compiled when it is chosen
    // (prepareSceneView). A pipeline then finds its shaders ready, or waits only for the ones still compiling.
    void Renderer::warmPipelines()
    {
        ZoneScoped;

        const AntiAliasing antiAliasing = config.antiAliasing;
        const bool motion = antiAliasing == AntiAliasing::TAA;
        const bool multisampled = antiAliasing == AntiAliasing::MSAA_2X || antiAliasing == AntiAliasing::MSAA_4X || antiAliasing == AntiAliasing::MSAA_8X;
        const uint32_t variant = 1u << ((motion ? 2u : 0u) + (multisampled ? 1u : 0u));
        const ShaderCaps caps = getShaderCaps(ctx, hasMeshShaderPipelines());
        std::vector<ShaderCompiler::Request> requests;
        // First, since the views draw with them in place of the others.
        if (config.ambientOcclusion || config.environmentShadows)
        {
            listOcclusionShaders(config, motion, multisampled, caps, requests);
            warmedOcclusionVariants |= variant;
        }
        listWarmupShaders(config, caps, requests);
        warmedSceneVariants |= variant;
        shaderCompiler->prefetch(requests.data(), static_cast<uint32_t>(requests.size()), false);
    }

    // The shaded pipelines of one kind of scene target: with a motion target (TAA) or not, with several samples or one,
    // an export's view (RASM_EXPORT_VIEW) or not.
    void listSceneShaders(const RendererConfig &config, bool motion, bool multisampled, bool exported, const ShaderCaps &caps, std::vector<ShaderCompiler::Request> &requests)
    {
        const std::string motionDefine = getTargetDefine(motion, exported);
        addSurfaceShaders(requests, readShaderFile(config, "passes/rasm.slang"), motionDefine, multisampled, caps);
        addGraphics(requests, "sky", getShaderVariant(motionDefine, readShaderFile(config, "passes/sky.slang")), "vertMain", "fragMain");
        addGraphics(requests, "grid", getShaderVariant(motionDefine, readShaderFile(config, "passes/grid.slang")), "vertMain", "fragMain");
        const std::string points = readShaderFile(config, "passes/points.slang");
        addGraphics(requests, "points", getShaderVariant(motionDefine + (multisampled ? "#define RASM_ALPHA_TO_COVERAGE 1\n" : ""), points), "vertMain", "fragMain");
        addGraphics(requests, "pointResolve", getShaderVariant(motionDefine + (caps.bufferInt64Atomics ? "" : POINT_WORDS_DEFINE), readShaderFile(config, "passes/pointRaster.slang")), "resolveVert", "resolveFrag");
        // The weighted composite's variant follows the samples.
        if (caps.independentBlend)
        {
            addGraphics(requests, "weightedComposite",
                        getShaderVariant(motionDefine + getCompositeDefines(multisampled ? 2 : 1, caps.sampleRateShading), readShaderFile(config, "passes/weightedComposite.slang")), "vertMain",
                        "fragMain");
        }
        addParticleShaders(requests, readShaderFile(config, "passes/particles.slang"), motionDefine, caps);
        if (motion)
            addCompute(requests, "taa", readShaderFile(config, "passes/taa.slang"), "taaMain");
        if (multisampled)
            addCompute(requests, "msaaResolve", readShaderFile(config, "passes/msaaResolve.slang"), "resolveMain");
    }

    // What a view with clip planes draws with in place of listSceneShaders' surfaces; its other passes are the same.
    void listClipShaders(const RendererConfig &config, bool motion, bool multisampled, bool exported, const ShaderCaps &caps, std::vector<ShaderCompiler::Request> &requests)
    {
        addSurfaceShaders(requests, readShaderFile(config, "passes/rasm.slang"), getTargetDefine(motion, exported) + CLIP_DEFINE, multisampled, caps);
        // And what fills their cuts (Renderer::setCameraSectionFill).
        const std::string section = readShaderFile(config, "passes/section.slang");
        addGraphics(requests, "section", section, "countVert", "countFrag");
        addGraphics(requests, "sectionFill", getShaderVariant(getTargetDefine(motion, exported) + getCompositeDefines(multisampled ? 2 : 1, caps.sampleRateShading), section), "fillVert", "fillFrag");
    }

    // What a view with ambient occlusion draws with in place of listSceneShaders' surfaces, and the two passes that find
    // it. An export's view has none.
    void listOcclusionShaders(const RendererConfig &config, bool motion, bool multisampled, const ShaderCaps &caps, std::vector<ShaderCompiler::Request> &requests)
    {
        const std::string occlusion = readShaderFile(config, "passes/ambientOcclusion.slang");
        addCompute(requests, "ambientOcclusion", occlusion, "occlusionMain");
        addCompute(requests, "ambientOcclusionBlur", occlusion, "blurMain");
        addCompute(requests, "environmentShadow", readShaderFile(config, "passes/environmentShadow.slang"), "cellsMain");
        addSurfaceShaders(requests, readShaderFile(config, "passes/rasm.slang"), getTargetDefine(motion, false) + OCCLUSION_DEFINE, multisampled, caps);
    }

    // What a view of a scene with fog draws with in place of listSceneShaders' surfaces, sky and particles, or with
    // occluded in place of listOcclusionShaders' surfaces.
    void listFogShaders(const RendererConfig &config, bool motion, bool multisampled, bool exported, bool occluded, const ShaderCaps &caps, std::vector<ShaderCompiler::Request> &requests)
    {
        const std::string defines = getTargetDefine(motion, exported) + std::string(FOG_DEFINE);
        addSurfaceShaders(requests, readShaderFile(config, "passes/rasm.slang"), occluded ? defines + OCCLUSION_DEFINE : defines, multisampled, caps);
        if (occluded)
            return;
        addGraphics(requests, "sky", getShaderVariant(defines, readShaderFile(config, "passes/sky.slang")), "vertMain", "fragMain");
        addParticleShaders(requests, readShaderFile(config, "passes/particles.slang"), defines, caps);
    }

    // What a view with a soft shadow draws with in place of any of the surfaces above but a clipped view's.
    void listSoftShadowShaders(const RendererConfig &config, bool motion, bool multisampled, bool exported, const ShaderCaps &caps, std::vector<ShaderCompiler::Request> &requests)
    {
        addSurfaceShaders(requests, readShaderFile(config, "passes/rasm.slang"), getTargetDefine(motion, exported) + SOFT_SHADOWS_DEFINE, multisampled, caps);
    }

    // Queued once per kind of scene target, at startup for the configured anti-aliasing and when a view of another kind is
    // made, then first, since that view draws in this frame.
    void Renderer::warmScenePipelines(bool motion, bool multisampled, bool exported, bool first)
    {
        ZoneScoped;

        const uint32_t variant = 1u << ((exported ? 4u : 0u) + (motion ? 2u : 0u) + (multisampled ? 1u : 0u));
        if ((warmedSceneVariants & variant) != 0)
            return;
        warmedSceneVariants |= variant;

        std::vector<ShaderCompiler::Request> requests;
        listSceneShaders(config, motion, multisampled, exported, getShaderCaps(ctx, hasMeshShaderPipelines()), requests);
        shaderCompiler->prefetch(requests.data(), static_cast<uint32_t>(requests.size()), first);
        if (clipPlanesUsed)
            warmClipPipelines();
        if (fogUsed)
            warmFogPipelines();
        if (debugView != DebugView::NONE)
            warmDebugPipelines(motion);
    }

    // The clipped views' shaders for each kind of target warmed so far, queued first with the first clip planes a camera
    // gets (setCameraClipPlanes), and with a new kind after that.
    void Renderer::warmClipPipelines()
    {
        ZoneScoped;

        std::vector<ShaderCompiler::Request> requests;
        for (uint32_t kind = 0; kind < 8; ++kind)
        {
            if ((warmedSceneVariants & ~warmedClipVariants & (1u << kind)) != 0)
                listClipShaders(config, (kind & 2u) != 0, (kind & 1u) != 0, (kind & 4u) != 0, getShaderCaps(ctx, hasMeshShaderPipelines()), requests);
        }
        warmedClipVariants |= warmedSceneVariants;
        for (const bool motion : {false, true})
        {
            if ((warmedDebugVariants & (motion ? 2u : 1u)) != 0)
                listDebugShaders(config, motion, true, getShaderCaps(ctx, hasMeshShaderPipelines()), requests);
        }
        if (!requests.empty())
            shaderCompiler->prefetch(requests.data(), static_cast<uint32_t>(requests.size()), true);
    }

    // The same for the views of scenes with fog, queued with the first fog a scene gets (setSceneFog). The low bits of
    // warmedFogVariants are warmedSceneVariants' kinds, and the ones over them warmedOcclusionVariants'.
    void Renderer::warmFogPipelines()
    {
        ZoneScoped;

        constexpr uint32_t OCCLUDED_SHIFT = 8;
        const uint32_t kinds = warmedSceneVariants | warmedOcclusionVariants << OCCLUDED_SHIFT;
        std::vector<ShaderCompiler::Request> requests;
        for (uint32_t bit = 0; bit < OCCLUDED_SHIFT + 4; ++bit)
        {
            if ((kinds & ~warmedFogVariants & (1u << bit)) != 0)
                listFogShaders(config, (bit & 2u) != 0, (bit & 1u) != 0, (bit & 4u) != 0, bit >= OCCLUDED_SHIFT, getShaderCaps(ctx, hasMeshShaderPipelines()), requests);
        }
        warmedFogVariants |= kinds;
        if (!requests.empty())
            shaderCompiler->prefetch(requests.data(), static_cast<uint32_t>(requests.size()), true);
    }

    // The same for the views with a soft shadow, queued with the first one of a kind.
    void Renderer::warmSoftShadowPipelines(bool motion, bool multisampled, bool exported)
    {
        ZoneScoped;

        const uint32_t variant = 1u << ((exported ? 4u : 0u) + (motion ? 2u : 0u) + (multisampled ? 1u : 0u));
        if ((warmedSoftShadowVariants & variant) != 0)
            return;
        warmedSoftShadowVariants |= variant;

        std::vector<ShaderCompiler::Request> requests;
        listSoftShadowShaders(config, motion, multisampled, exported, getShaderCaps(ctx, hasMeshShaderPipelines()), requests);
        shaderCompiler->prefetch(requests.data(), static_cast<uint32_t>(requests.size()), true);
    }

    // Queued once per kind of scene target, at startup with RendererConfig::ambientOcclusion, else first when the first
    // view with ambient occlusion is made.
    void Renderer::warmOcclusionPipelines(bool motion, bool multisampled)
    {
        ZoneScoped;

        const uint32_t variant = 1u << ((motion ? 2u : 0u) + (multisampled ? 1u : 0u));
        if ((warmedOcclusionVariants & variant) != 0)
            return;
        warmedOcclusionVariants |= variant;

        std::vector<ShaderCompiler::Request> requests;
        listOcclusionShaders(config, motion, multisampled, getShaderCaps(ctx, hasMeshShaderPipelines()), requests);
        shaderCompiler->prefetch(requests.data(), static_cast<uint32_t>(requests.size()), true);
        if (fogUsed)
            warmFogPipelines();
    }

    // A debug view's shaders, for scene targets with a motion target or without (an export's view draws no debug view), or
    // what a view with clip planes draws with in place of its surfaces.
    void listDebugShaders(const RendererConfig &config, bool motion, bool clipped, const ShaderCaps &caps, std::vector<ShaderCompiler::Request> &requests)
    {
        const std::string motionDefine = motion ? MOTION_DEFINE : "";
        const std::string rasm = readShaderFile(config, "passes/rasm.slang");
        addDebugShaders(requests, rasm, clipped ? motionDefine + CLIP_DEFINE : motionDefine, caps);
        if (!clipped)
            addGraphics(requests, "debugGhosts", getShaderVariant(motionDefine, readShaderFile(config, "passes/debugGhosts.slang")), "vertMain", "fragMain");
    }

    // Queued first when a debug view is chosen (setDebugView), for each kind of target warmed so far, and with a new kind
    // while one is on. Until they are ready the views draw shaded; Renderer::waitForLoads waits for them
    // (AssetLoader::waitForLoads does not).
    void Renderer::warmDebugPipelines(bool motion)
    {
        ZoneScoped;

        const uint32_t variant = motion ? 2u : 1u;
        if ((warmedDebugVariants & variant) != 0)
            return;
        warmedDebugVariants |= variant;

        std::vector<ShaderCompiler::Request> requests;
        const ShaderCaps caps = getShaderCaps(ctx, hasMeshShaderPipelines());
        listDebugShaders(config, motion, false, caps, requests);
        if (clipPlanesUsed)
            listDebugShaders(config, motion, true, caps, requests);
        shaderCompiler->prefetch(requests.data(), static_cast<uint32_t>(requests.size()), true);
    }
}
