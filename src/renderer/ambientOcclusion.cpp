#include "rasm/renderer.h"
#include "renderer/animation.h"
#include "renderer/gpuScene.h"
#include "renderer/pipelineWarmup.h"
#include "renderer/uberMaterialTypes.h"

#include "spdlog/spdlog.h"

#include <cmath>

namespace rasm
{
    namespace
    {
        // numthreads of every entry point in shaders/passes/ambientOcclusion.slang.
        constexpr uint32_t OCCLUSION_GROUP_SIZE = 8;
    }

    void Renderer::setCameraAmbientOcclusion(CameraHandle camera, const AmbientOcclusion &occlusion)
    {
        if (!isLive(camera))
        {
            spdlog::error("Invalid camera handle.");
            return;
        }
        if (!(occlusion.radius > 0.0f) || !std::isfinite(occlusion.radius) || !(occlusion.strength >= 0.0f && occlusion.strength <= 1.0f))
        {
            spdlog::error("A camera's ambient occlusion needs a radius above 0 and a strength from 0 to 1, got {} and {}.", occlusion.radius, occlusion.strength);
            return;
        }
        registry.cameras[camera.index].ambientOcclusion = occlusion;
    }

    AmbientOcclusion Renderer::getCameraAmbientOcclusion(CameraHandle camera)
    {
        if (!isLive(camera))
        {
            spdlog::error("Invalid camera handle.");
            return {};
        }
        return registry.cameras[camera.index].ambientOcclusion;
    }

    // Three targets of half the view's size, which live in the graph: the depth of the view's opaque and MASK draws, the
    // occlusion found from it, and that one blurred. False when one can't be made.
    bool Renderer::createOcclusionTargets(RenderGraph &graph, const RenderTargetHandle &renderTarget, OcclusionTargets &targets)
    {
        const RenderTargetDesc source = ctx.getRenderTargetDesc(renderTarget);
        RenderTargetDesc desc = {.name = source.name + "_ao_depth", .depthFormat = Format::D32_SFLOAT};
        if (source.swapchainScale > 0.0f)
            desc.swapchainScale = 0.5f * source.swapchainScale;
        else
        {
            desc.width = (source.width + 1) / 2;
            desc.height = (source.height + 1) / 2;
        }
        targets.depth = graph.createRenderTarget(desc);
        desc.depthFormat = Format::UNKNOWN;
        desc.colorFormats[0] = SCENE_COLOR_FORMAT;
        desc.storage = true;
        desc.name = source.name + "_ao";
        targets.occlusion = graph.createRenderTarget(desc);
        desc.name = source.name + "_ao_blurred";
        targets.blurred = graph.createRenderTarget(desc);
        if (targets.depth.isValid() && targets.occlusion.isValid() && targets.blurred.isValid())
            return true;
        spdlog::error("The render targets of a view's ambient occlusion could not be made.");
        return false;
    }

    // Before the view's first draw pass: its visible draws again, as depth alone at half its size, then the occlusion and
    // its blur. The draws are those the early cull kept, so with occlusion culling what comes into view hides no light in
    // its first frame. The passes are in the graph while the view's setting is on, and do nothing in a frame that
    // prepareAmbientOcclusion leaves out.
    void Renderer::addAmbientOcclusionPasses(RenderGraph &graph, uint32_t viewIndex, const OcclusionTargets &targets, const RenderTargetHandle *sampled, uint32_t sampledCount)
    {
        const SceneView &view = gpuScene->views[viewIndex];
        graph.addPass(
            "AO Depth",
            [&](PassBuilder &builder)
            {
                // A cut-out may take its alpha from a view texture.
                for (uint32_t i = 0; i < sampledCount; ++i)
                    builder.read(sampled[i]);
                builder.read(gpuAnimation->transforms);
                builder.read(gpuAnimation->skinnedVertices);
                builder.read(view.visibleDraws);
                if (ctx.hasMeshShaders() && view.meshletVisibility.isValid())
                    builder.readPrevious(view.meshletVisibility);
                builder.write(targets.depth);
            },
            [this, viewIndex](RenderContext &)
            {
                if (gpuScene->views[viewIndex].ambientOcclusion)
                    drawSceneView(viewIndex, CULL_EARLY, true);
            });
        graph.addComputePass(
            "AO",
            [&](PassBuilder &builder)
            {
                builder.readDepth(targets.depth);
                builder.write(targets.occlusion);
            },
            [this, viewIndex, targets](RenderContext &)
            { recordAmbientOcclusion(viewIndex, gpuScene->occlusionPipeline, ctx.getRenderTargetDepthTexture(targets.depth), targets.occlusion); });
        graph.addComputePass(
            "AO Blur",
            [&](PassBuilder &builder)
            {
                builder.read(targets.occlusion);
                builder.readDepth(targets.depth);
                builder.write(targets.blurred);
            },
            [this, viewIndex, targets](RenderContext &)
            { recordAmbientOcclusion(viewIndex, gpuScene->occlusionBlurPipeline, ctx.getRenderTargetTexture(targets.occlusion), targets.blurred); });
    }

    // Whether the view finds its occlusion this frame, and what its shaders read of it.
    bool Renderer::prepareAmbientOcclusion(uint32_t viewIndex, gfx::SceneData &sceneData)
    {
        const SceneView &view = gpuScene->views[viewIndex];
        sceneData.occlusionTexture = INVALID_TEXTURE_INDEX;
        const AmbientOcclusion &settings = registry.cameras[view.camera.index].ambientOcclusion;
        if (!view.occluded || settings.strength <= 0.0f || !gpuScene->depthPipeline.isValid())
            return false;
        if (!gpuScene->occlusionPipeline.isValid() || !gpuScene->occlusionBlurPipeline.isValid())
        {
            const std::string source = readShaderFile(config, "passes/ambientOcclusion.slang");
            if (!gpuScene->occlusionPipeline.isValid())
                gpuScene->occlusionPipeline = createComputePipeline("ambientOcclusion", source, "occlusionMain");
            if (!gpuScene->occlusionBlurPipeline.isValid())
                gpuScene->occlusionBlurPipeline = createComputePipeline("ambientOcclusionBlur", source, "blurMain");
            if (!gpuScene->occlusionPipeline.isValid() || !gpuScene->occlusionBlurPipeline.isValid())
            {
                spdlog::error("Failed to create the ambient occlusion pipelines; the view has none until they compile.");
                return false;
            }
        }
        sceneData.occlusionTexture = ctx.getBindlessTextureIndex(ctx.getRenderTargetTexture(view.occlusionTargets.blurred));
        sceneData.occlusionDepthTexture = ctx.getBindlessTextureIndex(ctx.getRenderTargetDepthTexture(view.occlusionTargets.depth));
        sceneData.occlusionRadius = settings.radius;
        sceneData.occlusionStrength = settings.strength;
        sceneData.occlusionPixelsPerUnit = 0.5f * std::abs(sceneData.projection[1][1]) * static_cast<float>(ctx.getRenderTarget(view.occlusionTargets.depth).height);
        return true;
    }

    void Renderer::recordAmbientOcclusion(uint32_t viewIndex, PipelineHandle pipeline, TextureHandle source, const RenderTargetHandle &target)
    {
        if (!gpuScene->views[viewIndex].ambientOcclusion)
            return;
        const auto commandBuffer = frameResources[frameCount].commandBuffer;
        const gfx::PushConstants pushConstants{.scene = getSceneDataAddress(ctx, *gpuScene, static_cast<uint32_t>(frameCount), viewIndex), .firstDraw = ctx.getBindlessTextureIndex(source), .argument = ctx.getRenderTargetStorageIndex(target)};
        const RenderTarget &targetData = ctx.getRenderTarget(target);
        ctx.bindPipeline(commandBuffer, pipeline);
        ctx.bindTextures(commandBuffer, pipeline);
        ctx.pushConstants(commandBuffer, pipeline, &pushConstants, sizeof(pushConstants), 0);
        ctx.dispatch(commandBuffer, (targetData.width + OCCLUSION_GROUP_SIZE - 1) / OCCLUSION_GROUP_SIZE, (targetData.height + OCCLUSION_GROUP_SIZE - 1) / OCCLUSION_GROUP_SIZE);
    }
}
