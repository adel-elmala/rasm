#include "renderer/pointRaster.h"

#include "rasm/renderer.h"
#include "renderer/gpuScene.h"
#include "renderer/pipelineWarmup.h"
#include "renderer/uberMaterialTypes.h"

#include "spdlog/spdlog.h"

#include <algorithm>
#include <cstddef>
#include <string>

namespace rasm
{
    // A batch per POINT_BATCH_POINTS points of each chunk of the run, up to the raster dispatch's group limit; past it a
    // chunk goes to the triangles (appendPointBatches in shaders/lib/points.slang).
    uint32_t getPointBatchCapacity(uint32_t chunks)
    {
        return static_cast<uint32_t>(std::min(static_cast<uint64_t>(chunks) * gfx::POINT_BATCHES_PER_CHUNK, static_cast<uint64_t>(gfx::POINT_MAX_BATCHES)));
    }

    // The header, the batches (a uint2 each) and a 64-bit word per pixel, which the batches' size keeps 8-byte aligned.
    PointRasterLayout getPointRasterLayout(uint32_t batchCapacity, uint32_t width, uint32_t height)
    {
        PointRasterLayout layout;
        layout.batches = sizeof(gfx::PointRasterHeader);
        layout.pixels = layout.batches + static_cast<uint64_t>(batchCapacity) * 2 * sizeof(uint32_t);
        layout.size = layout.pixels + static_cast<uint64_t>(width) * height * sizeof(uint64_t);
        return layout;
    }

    void Renderer::setComputePoints(bool on)
    {
        if (on && !ctx.hasBufferInt64Atomics())
            spdlog::warn("setComputePoints: this device has no 64-bit buffer atomics (Vulkan: shaderBufferInt64Atomics; D3D12: AtomicInt64OnDescriptorHeapResourceSupported; Metal: the Apple9 GPU family, M3 or later); every point is drawn by triangles.");
        config.computePoints = on;
    }

    bool Renderer::getComputePoints() const
    {
        return config.computePoints;
    }

    // Whether this frame's culls send the view's small points to the compute path, and the buffer they write. A shaded,
    // culled view with a point run, no debug view (it shows the triangles' overdraw and the like) and the buffers, which
    // createSceneView made where the GPU has the atomics. A shader error retries every frame, as the other pipelines'.
    void Renderer::preparePointRaster(uint32_t viewIndex, gfx::SceneData &sceneData)
    {
        SceneView &view = gpuScene->views[viewIndex];
        view.rasterPoints = false;
        const auto frame = static_cast<uint32_t>(frameCount);
        const bool culled = gpuScene->cullCountPipeline.isValid() && gpuScene->cullWritePipeline.isValid();
        if (!config.computePoints || view.depthOnly || !culled || view.debugView != DebugView::NONE || sceneData.pointRun == gfx::MAX_DRAW_RUNS || !view.pointRaster[frame].isValid())
            return;

        if (!gpuScene->pointResetPipeline.isValid() || !gpuScene->pointClearPipeline.isValid() || !gpuScene->pointRasterPipeline.isValid())
        {
            const std::string source = readShaderFile(config, "passes/pointRaster.slang");
            if (!gpuScene->pointResetPipeline.isValid())
                gpuScene->pointResetPipeline = createComputePipeline("pointReset", source, "resetMain");
            if (!gpuScene->pointClearPipeline.isValid())
                gpuScene->pointClearPipeline = createComputePipeline("pointClear", source, "clearMain");
            if (!gpuScene->pointRasterPipeline.isValid())
                gpuScene->pointRasterPipeline = createComputePipeline("pointRaster", source, "rasterMain");
            if (!gpuScene->pointResetPipeline.isValid() || !gpuScene->pointClearPipeline.isValid() || !gpuScene->pointRasterPipeline.isValid())
            {
                spdlog::error("Failed to create the point raster pipelines; every point is drawn by triangles.");
                return;
            }
        }
        PipelineHandle &resolvePipeline = getShadedPipelines(*gpuScene, ctx, view).pointResolvePipeline;
        if (!resolvePipeline.isValid())
        {
            resolvePipeline = createScenePipeline("pointResolve", "passes/pointRaster.slang", getMotionDefine(ctx, view), view.renderTarget, "resolveVert", "resolveFrag", BlendMode::NONE, true);
            if (!resolvePipeline.isValid())
            {
                spdlog::error("Failed to create the point resolve pipeline; every point is drawn by triangles.");
                return;
            }
        }

        // Only this slot's last frame used the buffer, and the fence wait covered it.
        const auto &drawList = gpuScene->drawLists[view.scene.index];
        // The batches grow to twice what they held: a scene whose chunks come in a few at a time (a TileStreamer) would
        // otherwise make the buffer, the view's pixels with it, again at each new count, and wait on each allocation.
        const uint32_t need = getPointBatchCapacity(drawList.runs[sceneData.pointRun].count);
        uint32_t capacity = view.pointBatchCapacity[frame];
        if (need > capacity)
            capacity = std::min(std::max(need, 2 * capacity), gfx::POINT_MAX_BATCHES);
        const PointRasterLayout layout = getPointRasterLayout(capacity, sceneData.viewportWidth, sceneData.viewportHeight);
        if (view.pointRasterBytes[frame] < layout.size)
        {
            if (!ctx.resizeBuffer(view.pointRaster[frame], layout.size))
            {
                spdlog::error("Failed to grow a point raster buffer to {} bytes; every point is drawn by triangles.", layout.size);
                return;
            }
            view.pointRasterBytes[frame] = layout.size;
            view.pointRasterStarted[frame] = false;
        }
        view.pointBatchCapacity[frame] = capacity;
        const uint64_t address = ctx.getGpuReference(view.pointRaster[frame]);
        sceneData.pointRasterPtr = address;
        sceneData.pointBatchesPtr = address + layout.batches;
        sceneData.pointPixelsPtr = address + layout.pixels;
        sceneData.pointBatchCapacity = capacity;
        view.rasterPoints = true;
    }

    // Before the view's first cull: no batches, the clear and the resolve off. The culls turn them on. The reset first
    // reads the chunks of small points that the slot's last frame counted, if it had any (argument).
    void Renderer::recordPointReset(uint32_t viewIndex)
    {
        SceneView &view = gpuScene->views[viewIndex];
        if (!view.rasterPoints)
            return;
        const auto frame = static_cast<uint32_t>(frameCount);
        const auto commandBuffer = frameResources[frame].commandBuffer;
        const gfx::PushConstants pushConstants{.scene = getSceneDataAddress(ctx, *gpuScene, frame, viewIndex), .argument = view.pointRasterStarted[frame] ? 1u : 0u};
        view.pointRasterStarted[frame] = true;
        ctx.memoryBarrier(commandBuffer, PipelineStage::COMPUTE, PipelineStage::COMPUTE);
        ctx.bindPipeline(commandBuffer, gpuScene->pointResetPipeline);
        ctx.pushConstants(commandBuffer, gpuScene->pointResetPipeline, &pushConstants, sizeof(pushConstants), 0);
        ctx.dispatch(commandBuffer, 1);
        ctx.memoryBarrier(commandBuffer, PipelineStage::COMPUTE, PipelineStage::COMPUTE);
    }

    // After the view's last cull, which wrote the batches: the pixels cleared, then every batch's points written. Both
    // dispatches are indirect, so a frame with no chunk on the compute path runs no group.
    void Renderer::recordPointRaster(uint32_t viewIndex)
    {
        const SceneView &view = gpuScene->views[viewIndex];
        if (!view.rasterPoints)
            return;
        const auto frame = static_cast<uint32_t>(frameCount);
        const auto commandBuffer = frameResources[frame].commandBuffer;
        const gfx::PushConstants pushConstants{.scene = getSceneDataAddress(ctx, *gpuScene, frame, viewIndex)};
        ctx.memoryBarrier(commandBuffer, PipelineStage::COMPUTE, PipelineStage::COMPUTE);
        ctx.bindPipeline(commandBuffer, gpuScene->pointClearPipeline);
        ctx.pushConstants(commandBuffer, gpuScene->pointClearPipeline, &pushConstants, sizeof(pushConstants), 0);
        ctx.dispatchIndirect(commandBuffer, view.pointRaster[frame], offsetof(gfx::PointRasterHeader, clearGroups));
        ctx.memoryBarrier(commandBuffer, PipelineStage::COMPUTE, PipelineStage::COMPUTE);
        ctx.bindPipeline(commandBuffer, gpuScene->pointRasterPipeline);
        ctx.bindTextures(commandBuffer, gpuScene->pointRasterPipeline);
        ctx.pushConstants(commandBuffer, gpuScene->pointRasterPipeline, &pushConstants, sizeof(pushConstants), 0);
        ctx.dispatchIndirect(commandBuffer, view.pointRaster[frame], offsetof(gfx::PointRasterHeader, rasterGroups));
    }

    // In the view's last draw pass, before the sky: a quad over the rect the compute path's chunks reach, which writes
    // each pixel's point. Its vertex stage collapses it while no chunk took the compute path. (An indirect draw of a
    // count in the header drew nothing on lavapipe, where the indirect dispatches work.)
    void Renderer::drawPointResolve(uint32_t viewIndex)
    {
        const SceneView &view = gpuScene->views[viewIndex];
        if (!view.rasterPoints)
            return;
        const auto frame = static_cast<uint32_t>(frameCount);
        const auto commandBuffer = frameResources[frame].commandBuffer;
        const PipelineHandle &pipeline = getShadedPipelines(*gpuScene, ctx, view).pointResolvePipeline;
        const gfx::PushConstants pushConstants{.scene = getSceneDataAddress(ctx, *gpuScene, frame, viewIndex)};
        ctx.bindPipeline(commandBuffer, pipeline);
        ctx.bindTextures(commandBuffer, pipeline);
        ctx.pushConstants(commandBuffer, pipeline, &pushConstants, sizeof(pushConstants), 0);
        ctx.setCullMode(commandBuffer, CullMode::NONE);
        ctx.draw(commandBuffer, 6);
    }
}
