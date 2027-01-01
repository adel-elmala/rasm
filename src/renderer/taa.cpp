#include "renderer/taa.h"
#include "rasm/renderer.h"
#include "renderer/autoExposure.h"
#include "renderer/gpuScene.h"
#include "renderer/pipelineWarmup.h"
#include "renderer/uberMaterialTypes.h"

#include "spdlog/spdlog.h"

#include <cmath>
#include <memory>
#include <string>

namespace rasm
{
    namespace
    {
        // numthreads of taaMain in shaders/passes/taa.slang.
        constexpr uint32_t TAA_GROUP_SIZE = 8;
        // The flags above the storage slot in TaaPushConstants::depthAndTarget. Without a sky, nothing writes the motion
        // of the background, which holds the target's clear color, so the shader takes it as still.
        constexpr uint32_t TAA_RESET = 1u << 26;
        constexpr uint32_t TAA_NO_SKY = 1u << 27;
        static_assert(MAX_BINDLESS_STORAGE_IMAGES <= 1u << 10, "the history's storage slot takes bits 16 to 25 of depthAndTarget");

        float getHalton(uint32_t index, uint32_t base)
        {
            float result = 0.0f;
            float fraction = 1.0f;
            while (index > 0)
            {
                fraction /= static_cast<float>(base);
                result += fraction * static_cast<float>(index % base);
                index /= base;
            }
            return result;
        }

        // The distance a camera may move in one frame before its history is dropped: a perspective camera's scale is
        // its near plane, an orthographic camera's the width it shows.
        float getJumpDistance(const Camera &camera)
        {
            if (camera.projection.type == CameraProjection::Type::PERSPECTIVE)
                return TAA_JUMP_NEAR_PLANES * camera.projection.perspective.nearZ;
            return 0.5f * std::abs(camera.projection.orthographic.right - camera.projection.orthographic.left);
        }

        // Two slots in a push-constant word: a bindless index's slot is its low 16 bits (MAX_BINDLESS_TEXTURES), and the
        // bits above, a sampler's on D3D12, are left out. A texture the shader only loads texels from needs no sampler.
        uint32_t packSlots(uint32_t low, uint32_t high)
        {
            return (low & (MAX_BINDLESS_TEXTURES - 1)) | ((high & (MAX_BINDLESS_TEXTURES - 1)) << 16);
        }
    }

    // Frames 1 to TAA_JITTER_PHASES of the sequence: index 0 is (0, 0) in both bases, which would put the first
    // frame's samples on the pixels' centers twice in a cycle.
    glm::vec2 getTaaJitter(uint32_t frame)
    {
        const uint32_t index = frame % TAA_JITTER_PHASES + 1;
        return glm::vec2(getHalton(index, 2), getHalton(index, 3)) - glm::vec2(0.5f);
    }

    bool isCameraJump(const glm::dvec3 &previousPosition, const glm::quat &previousRotation, const glm::dvec3 &position, const glm::quat &rotation, float jumpDistance)
    {
        const float cosHalfAngle = std::min(std::abs(glm::dot(previousRotation, rotation)), 1.0f);
        const float angle = 2.0f * std::acos(cosHalfAngle);
        return angle > TAA_JUMP_ANGLE || glm::length(position - previousPosition) > static_cast<double>(jumpDistance);
    }

    // The history target's desc for a source: the source's size, one SCENE_COLOR_FORMAT storage color with history.
    RenderTargetDesc getTaaHistoryDesc(const RenderTargetDesc &source)
    {
        return {.name = source.name + "_taa",
                .width = source.width,
                .height = source.height,
                .swapchainScale = source.swapchainScale,
                .colorFormats = {SCENE_COLOR_FORMAT},
                .history = true,
                .storage = true};
    }

    // One compute pass that blends the source's color into a history target, a storage target with a copy per frame
    // slot, which it returns for the bloom and the tone map. The scene view that draws the source is jittered in
    // the frames of this graph. The pass drops its history when it was just made, when its textures were made again (a resize, a new
    // swapchain), after resetCameraHistory, and when the camera jumps (isCameraJump); it reads the camera when it
    // runs, so the result depends only on the frames.
    RenderTargetHandle Renderer::addTaaPass(RenderGraph &graph, const RenderTargetHandle &source, CameraHandle camera)
    {
        return addTaaPass(graph, source, camera, {}, std::make_shared<TaaState>());
    }

    // history and state from a caller that keeps them across graphs, as Renderer::render does for each view; an invalid
    // history is made in the graph and lives with it.
    RenderTargetHandle Renderer::addTaaPass(RenderGraph &graph, const RenderTargetHandle &source, CameraHandle camera, RenderTargetHandle history, std::shared_ptr<TaaState> state)
    {
        if (!isLive(camera))
        {
            spdlog::error("addTaaPass needs a valid camera handle.");
            return {};
        }
        if (!source.isValid())
        {
            spdlog::error("addTaaPass needs a valid render target.");
            return {};
        }
        const RenderTarget &sourceData = ctx.getRenderTarget(source);
        if (sourceData.samples > 1)
        {
            spdlog::error("addTaaPass takes a single-sample target: TAA and MSAA exclude each other.");
            return {};
        }
        if (sourceData.colorCount != 2 || sourceData.colorFormats[0] != SCENE_COLOR_FORMAT || sourceData.colorFormats[1] != MOTION_FORMAT ||
            sourceData.depthFormat != Format::D32_SFLOAT)
        {
            spdlog::error("addTaaPass needs a target with a SCENE_COLOR_FORMAT color, a MOTION_FORMAT color and D32_SFLOAT depth.");
            return {};
        }
        // The view that draws the source writes its motion; once the pass is added, it is jittered too in this graph's frames.
        SceneView *sourceView = nullptr;
        bool *jitter = nullptr;
        for (size_t i = 0; i < graph.sceneViews.size(); ++i)
        {
            SceneView &view = gpuScene->views[graph.sceneViews[i]];
            if (view.renderTarget != source || view.depthOnly)
                continue;
            sourceView = &view;
            jitter = graph.sceneViewJitter[i].get();
        }
        if (!sourceView)
        {
            spdlog::error("addTaaPass needs the scene passes of its source in the same graph: call addScenePasses first.");
            return {};
        }

        if (!history.isValid())
            history = graph.createRenderTarget(getTaaHistoryDesc(ctx.getRenderTargetDesc(source)));
        if (!history.isValid())
        {
            spdlog::error("addTaaPass could not create its history target.");
            return {};
        }

        *jitter = true;
        graph.addComputePass(

            "TAA",
            [source, history](PassBuilder &builder)
            {
                builder.read(source);
                builder.readDepth(source);
                builder.readPrevious(history);
                builder.write(history);
            },
            [this, source, history, camera, state, sourceView](RenderContext &)
            {
                if (!taaPipeline.isValid())
                {
                    taaPipeline = createComputePipeline("taa", readShaderFile(config, "passes/taa.slang"), "taaMain");
                    if (!taaPipeline.isValid())
                    {
                        spdlog::error("Failed to create the TAA pipeline; the frame shows what its history target held.");
                        return;
                    }
                }
                const Camera &cameraData = registry.cameras[camera.index];
                const RenderTarget &target = ctx.getRenderTarget(history);
                const glm::uvec2 size(target.width, target.height);
                const bool reset = !state->valid || size != state->size || target.version != state->version || cameraData.historyResets != state->historyResets ||
                                   isCameraJump(state->position, state->rotation, cameraData.rig.transform.position, cameraData.rig.transform.rotation, getJumpDistance(cameraData));
                *state = {.size = size, .version = target.version, .historyResets = cameraData.historyResets, .position = cameraData.rig.transform.position, .rotation = cameraData.rig.transform.rotation, .valid = true};

                const gfx::TaaPushConstants pushConstants{
                    .colorAndMotion = packSlots(ctx.getBindlessTextureIndex(ctx.getRenderTargetTexture(source, 0)), ctx.getBindlessTextureIndex(ctx.getRenderTargetTexture(source, 1))),
                    .depthAndTarget = packSlots(ctx.getBindlessTextureIndex(ctx.getRenderTargetDepthTexture(source)), ctx.getRenderTargetStorageIndex(history)) | (reset ? TAA_RESET : 0u) |
                                      (sourceView->sky ? 0u : TAA_NO_SKY),
                    .history = ctx.getBindlessTextureIndex(ctx.getPreviousRenderTargetTexture(history)),
                    .exposure = getShownExposure(cameraData)};
                const auto commandBuffer = frameResources[frameCount].commandBuffer;
                ctx.bindPipeline(commandBuffer, taaPipeline);
                ctx.bindTextures(commandBuffer, taaPipeline);
                ctx.pushConstants(commandBuffer, taaPipeline, &pushConstants, sizeof(pushConstants), 0);
                ctx.dispatch(commandBuffer, (size.x + TAA_GROUP_SIZE - 1) / TAA_GROUP_SIZE, (size.y + TAA_GROUP_SIZE - 1) / TAA_GROUP_SIZE);
            });
        return history;
    }
}
