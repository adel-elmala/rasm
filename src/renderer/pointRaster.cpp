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
    namespace
    {
        // Two words before the pixels: the rect that copyMain leaves for the resolve on a GPU without 64-bit atomics. Must
        // match POINT_RASTER_RECT_WORDS in shaders/passes/pointRaster.slang.
        constexpr uint64_t POINT_RASTER_RECT_WORDS = 2;
        // Frames until a view asks again for atomics it had no memory for, at first and at most.
        constexpr uint32_t FIRST_ATOMICS_WAIT = 8;
        constexpr uint32_t LAST_ATOMICS_WAIT = 4096;
    }

    namespace
    {
        // The atomics of every frame slot, or of none: a view whose frames took turns between the compute path and the
        // triangles would flicker, as only the first fills the LOD's holes. After a failure the points are triangles, and the
        // buffers are asked for again later: the memory may be that of a view, or of a window's old size, that goes soon.
        bool createPointAtomics(RenderContext &ctx, SceneView &view, uint64_t bytes)
        {
            if (view.pointAtomicsWait > 0)
            {
                --view.pointAtomicsWait;
                return false;
            }
            bool made = true;
            for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i)
            {
                if (view.pointAtomics[i].isValid())
                    ctx.destroyBuffer(view.pointAtomics[i]);
                view.pointAtomics[i] = made ? ctx.createBuffer({.name = "Point Raster Atomics", .usage = BufferUsage::INDIRECT, .size = bytes, .gpuAtomics = true}) : BufferHandle{};
                view.pointRasterStarted[i] = false;
                made = made && view.pointAtomics[i].isValid();
            }
            view.pointAtomicBytes = made ? bytes : 0;
            if (made)
            {
                view.pointAtomicsDelay = 0;
                return true;
            }
            for (BufferHandle &buffer : view.pointAtomics)
            {
                if (buffer.isValid())
                    ctx.destroyBuffer(buffer);
                buffer = {};
            }
            view.pointAtomicsDelay = std::clamp(2 * view.pointAtomicsDelay, FIRST_ATOMICS_WAIT, LAST_ATOMICS_WAIT);
            view.pointAtomicsWait = view.pointAtomicsDelay;
            spdlog::warn("No room for {} bytes of point raster atomics a frame in flight: the view's points are triangles, and it asks again in {} frames.", bytes, view.pointAtomicsWait);
            return false;
        }
    }

    // A batch per POINT_BATCH_POINTS points of each chunk of the run, up to the raster dispatch's group limit; past it a
    // chunk goes to the triangles (appendPointBatches in shaders/lib/points.slang).
    uint32_t getPointBatchCapacity(uint32_t chunks)
    {
        return static_cast<uint32_t>(std::min(static_cast<uint64_t>(chunks) * gfx::POINT_BATCHES_PER_CHUNK, static_cast<uint64_t>(gfx::POINT_MAX_BATCHES)));
    }

    // The header, the batches (a uint2 each), the rect and a 64-bit word per pixel, which the batches' size keeps 8-byte aligned.
    PointRasterLayout getPointRasterLayout(uint32_t batchCapacity, uint32_t width, uint32_t height)
    {
        PointRasterLayout layout;
        layout.batches = sizeof(gfx::PointRasterHeader);
        layout.pixels = layout.batches + static_cast<uint64_t>(batchCapacity) * 2 * sizeof(uint32_t);
        layout.size = layout.pixels + (POINT_RASTER_RECT_WORDS + static_cast<uint64_t>(width) * height) * sizeof(uint64_t);
        return layout;
    }

    // On a GPU without 64-bit atomics, what the culls and the raster write with atomics: the header, then two words a
    // pixel.
    uint64_t getPointAtomicsBytes(uint32_t width, uint32_t height)
    {
        return sizeof(gfx::PointRasterHeader) + static_cast<uint64_t>(width) * height * 2 * sizeof(uint32_t);
    }

    void Renderer::setComputePoints(bool on)
    {
        config.computePoints = on;
    }

    bool Renderer::getComputePoints() const
    {
        return config.computePoints;
    }

    // Whether this frame's culls send the view's small points to the compute path, and the buffer they write. A shaded,
    // culled view with a point run, no debug view (it shows the triangles' overdraw and the like) and the buffers of
    // createSceneView. A GPU without 64-bit atomics (WebGPU, M1 and M2) runs the raster twice, for two words a pixel, and
    // copies them for the resolve (shaders/passes/pointRaster.slang). A shader error retries every frame, as the other pipelines'.
    void Renderer::preparePointRaster(uint32_t viewIndex, gfx::SceneData &sceneData)
    {
        SceneView &view = gpuScene->views[viewIndex];
        view.rasterPoints = false;
        const auto frame = static_cast<uint32_t>(frameCount);
        const bool culled = gpuScene->cullCountPipeline.isValid() && gpuScene->cullWritePipeline.isValid();
        if (!config.computePoints || view.depthOnly || !culled || view.debugView != DebugView::NONE || sceneData.pointRun == gfx::MAX_DRAW_RUNS || !view.pointRaster[frame].isValid())
            return;

        const bool words = !ctx.hasBufferInt64Atomics();
        if (!gpuScene->pointResetPipeline.isValid() || !gpuScene->pointClearPipeline.isValid() || !gpuScene->pointRasterPipeline.isValid() || (words && !gpuScene->pointCopyPipeline.isValid()))
        {
            const std::string source = getShaderVariant(words ? POINT_WORDS_DEFINE : "", readShaderFile(config, "passes/pointRaster.slang"));
            if (!gpuScene->pointResetPipeline.isValid())
                gpuScene->pointResetPipeline = createComputePipeline("pointReset", source, "resetMain");
            if (!gpuScene->pointClearPipeline.isValid())
                gpuScene->pointClearPipeline = createComputePipeline("pointClear", source, "clearMain");
            if (!gpuScene->pointRasterPipeline.isValid())
                gpuScene->pointRasterPipeline = createComputePipeline("pointRaster", source, "rasterMain");
            if (words && !gpuScene->pointCopyPipeline.isValid())
                gpuScene->pointCopyPipeline = createComputePipeline("pointCopy", source, "copyMain");
            if (!gpuScene->pointResetPipeline.isValid() || !gpuScene->pointClearPipeline.isValid() || !gpuScene->pointRasterPipeline.isValid() || (words && !gpuScene->pointCopyPipeline.isValid()))
            {
                spdlog::error("Failed to create the point raster pipelines; every point is drawn by triangles.");
                return;
            }
        }
        PipelineHandle &resolvePipeline = getShadedPipelines(*gpuScene, ctx, view).pointResolvePipeline;
        if (!resolvePipeline.isValid())
        {
            resolvePipeline = createScenePipeline("pointResolve", "passes/pointRaster.slang", getMotionDefine(ctx, view) + std::string(words ? POINT_WORDS_DEFINE : ""), view.renderTarget, "resolveVert", "resolveFrag", BlendMode::NONE, true);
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
        const uint64_t atomicBytes = words ? getPointAtomicsBytes(sceneData.viewportWidth, sceneData.viewportHeight) : 0;
        if (view.pointAtomicBytes < atomicBytes && !createPointAtomics(ctx, view, atomicBytes))
            return;
        view.pointBatchCapacity[frame] = capacity;
        const uint64_t address = ctx.getGpuReference(view.pointRaster[frame]);
        sceneData.pointRasterPtr = words ? ctx.getGpuReference(view.pointAtomics[frame]) : address;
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

    // After the view's last cull, which wrote the batches: the pixels cleared, then every batch's points written; without
    // 64-bit atomics twice, the nearest depths and then their points, and the pixels copied to where the resolve reads
    // them. Every dispatch is indirect, so a frame with no chunk on the compute path runs no group.
    void Renderer::recordPointRaster(uint32_t viewIndex)
    {
        const SceneView &view = gpuScene->views[viewIndex];
        if (!view.rasterPoints)
            return;
        const auto frame = static_cast<uint32_t>(frameCount);
        const auto commandBuffer = frameResources[frame].commandBuffer;
        gfx::PushConstants pushConstants{.scene = getSceneDataAddress(ctx, *gpuScene, frame, viewIndex)};
        const BufferHandle header = view.pointAtomics[frame].isValid() ? view.pointAtomics[frame] : view.pointRaster[frame];
        // Tier B binds the textures a pass samples: the points' colormaps.
        if (ctx.bindsPassTextures())
        {
            const std::vector<TextureHandle> &textures = gpuScene->drawLists[view.scene.index].passTextures;
            ctx.addPassTextures(commandBuffer, textures.data(), static_cast<uint32_t>(textures.size()));
        }
        ctx.memoryBarrier(commandBuffer, PipelineStage::COMPUTE, PipelineStage::COMPUTE);
        ctx.bindPipeline(commandBuffer, gpuScene->pointClearPipeline);
        ctx.pushConstants(commandBuffer, gpuScene->pointClearPipeline, &pushConstants, sizeof(pushConstants), 0);
        ctx.dispatchIndirect(commandBuffer, header, offsetof(gfx::PointRasterHeader, clearGroups));
        ctx.memoryBarrier(commandBuffer, PipelineStage::COMPUTE, PipelineStage::COMPUTE);
        ctx.bindPipeline(commandBuffer, gpuScene->pointRasterPipeline);
        ctx.bindTextures(commandBuffer, gpuScene->pointRasterPipeline);
        ctx.pushConstants(commandBuffer, gpuScene->pointRasterPipeline, &pushConstants, sizeof(pushConstants), 0);
        ctx.dispatchIndirect(commandBuffer, header, offsetof(gfx::PointRasterHeader, rasterGroups));
        if (!view.pointAtomics[frame].isValid())
            return;
        pushConstants.argument = 1;
        ctx.memoryBarrier(commandBuffer, PipelineStage::COMPUTE, PipelineStage::COMPUTE);
        ctx.pushConstants(commandBuffer, gpuScene->pointRasterPipeline, &pushConstants, sizeof(pushConstants), 0);
        ctx.dispatchIndirect(commandBuffer, header, offsetof(gfx::PointRasterHeader, rasterGroups));
        ctx.memoryBarrier(commandBuffer, PipelineStage::COMPUTE, PipelineStage::COMPUTE);
        ctx.bindPipeline(commandBuffer, gpuScene->pointCopyPipeline);
        ctx.pushConstants(commandBuffer, gpuScene->pointCopyPipeline, &pushConstants, sizeof(pushConstants), 0);
        ctx.dispatchIndirect(commandBuffer, header, offsetof(gfx::PointRasterHeader, clearGroups));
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
