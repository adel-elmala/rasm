#include "renderer/autoExposure.h"
#include "rasm/renderer.h"
#include "renderer/pipelineWarmup.h"
#include "renderer/uberMaterialTypes.h"

#include "spdlog/spdlog.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace rasm
{
    float getMeteredExposure(float *tiles, uint32_t count, const AutoExposure &settings)
    {
        const auto ignored = static_cast<uint32_t>(static_cast<float>(count) * METER_IGNORED_SHARE);
        float *first = tiles + ignored;
        float *last = tiles + count - ignored;
        std::nth_element(tiles, first, tiles + count);
        std::nth_element(first, last - 1, tiles + count);
        float sum = 0.0f;
        for (const float *tile = first; tile < last; ++tile)
            sum += *tile;
        const float mean = sum / static_cast<float>(last - first);
        return std::clamp(METER_MIDDLE_GRAY * std::exp2(-mean), settings.minimum, settings.maximum);
    }

    float adaptExposure(float current, float metered, const AutoExposure &settings, float seconds)
    {
        const float time = metered > current ? settings.brightenSeconds : settings.darkenSeconds;
        if (time <= 0.0f)
            return metered;
        const float stops = std::log2(metered / current);
        return current * std::exp2(stops * (1.0f - std::exp(-seconds / time)));
    }

    float getShownExposure(const Camera &camera)
    {
        return camera.autoExposure.enabled ? camera.exposure * camera.meteredExposure : camera.exposure;
    }

    void Renderer::setCameraAutoExposure(CameraHandle camera, const AutoExposure &settings)
    {
        if (!isLive(camera))
        {
            spdlog::error("Invalid camera handle.");
            return;
        }
        if (!(settings.minimum > 0.0f) || !(settings.maximum >= settings.minimum) || !std::isfinite(settings.maximum) || !(settings.brightenSeconds >= 0.0f) || !(settings.darkenSeconds >= 0.0f))
        {
            spdlog::error("A camera's auto exposure needs a minimum above 0, a maximum from it up, and times from 0 up, got {} to {}, {} s and {} s.", settings.minimum, settings.maximum,
                          settings.brightenSeconds, settings.darkenSeconds);
            return;
        }
        Camera &data = registry.cameras[camera.index];
        // It starts from the image as it is, and takes the first measurement at once.
        if (settings.enabled && !data.autoExposure.enabled)
        {
            data.meteredExposure = 1.0f;
            if (camera.index < exposureMeters->cameras.size())
                exposureMeters->cameras[camera.index].started = false;
        }
        data.autoExposure = settings;
    }

    AutoExposure Renderer::getCameraAutoExposure(CameraHandle camera)
    {
        if (!isLive(camera))
        {
            spdlog::error("Invalid camera handle.");
            return {};
        }
        return registry.cameras[camera.index].autoExposure;
    }

    float Renderer::getCameraShownExposure(CameraHandle camera)
    {
        if (!isLive(camera))
        {
            spdlog::error("Invalid camera handle.");
            return 1.0f;
        }
        return getShownExposure(registry.cameras[camera.index]);
    }

    // Before the tone map, in every graph with one: it measures the image the tone map is about to show. The frame leaves
    // it out while the camera's auto exposure is off, and where the image does not hold light (a debug view). A camera in
    // several views is measured in the first.
    void Renderer::addExposurePass(RenderGraph &graph, const RenderTargetHandle &source, const RenderTargetHandle &bloom, CameraHandle camera)
    {
        std::vector<ExposureMeter> &meters = exposureMeters->cameras;
        if (meters.size() <= camera.index)
            meters.resize(camera.index + 1);
        ExposureMeter &meter = meters[camera.index];
        if (meter.generation != camera.generation)
        {
            destroyExposureMeter(camera.index);
            meter.generation = camera.generation;
        }
        if (!meter.tiles.isValid())
            meter.tiles = ctx.createBuffer({.name = "Exposure Tiles", .usage = BufferUsage::STORAGE, .size = METER_TILES * sizeof(float)});
        if (!meter.tiles.isValid())
        {
            spdlog::error("The buffer of a camera's auto exposure could not be made; the camera keeps its own exposure.");
            return;
        }
        graph.addComputePass(
            "Exposure",
            [&](PassBuilder &builder)
            {
                builder.read(source);
                // Only for the order: the bloom's passes share a GPU timer, which a pass between them would split.
                if (bloom.isValid())
                    builder.read(bloom);
                builder.write(meter.tiles);
            },
            [this, source, camera](RenderContext &)
            { recordExposure(source, camera); });
        graph.passes.back().isNeeded = [this, camera]()
        {
            return isLive(camera) && registry.cameras[camera.index].autoExposure.enabled && getDrawnDebugView(camera) == DebugView::NONE &&
                   !exposureMeters->cameras[camera.index].measured[frameCount];
        };
    }

    void Renderer::recordExposure(const RenderTargetHandle &source, CameraHandle camera)
    {
        PipelineHandle &pipeline = exposureMeters->pipeline;
        if (!pipeline.isValid())
            pipeline = createComputePipeline("autoExposure", readShaderFile(config, "passes/autoExposure.slang"), "meterMain");
        ExposureMeter &meter = exposureMeters->cameras[camera.index];
        BufferHandle &read = meter.read[frameCount];
        if (!read.isValid())
            read = ctx.createBuffer({.name = "Exposure Readback", .usage = BufferUsage::TRANSFER, .size = METER_TILES * sizeof(float), .hostReadable = true});
        if (!pipeline.isValid() || !read.isValid())
        {
            spdlog::error("Auto exposure could not be made ready; the camera keeps the exposure it has until it is.");
            return;
        }
        const auto commandBuffer = frameResources[frameCount].commandBuffer;
        const gfx::MeterPushConstants pushConstants{.tiles = ctx.getGpuReference(meter.tiles), .source = ctx.getBindlessTextureIndex(ctx.getRenderTargetTexture(source))};
        ctx.bindPipeline(commandBuffer, pipeline);
        ctx.bindTextures(commandBuffer, pipeline);
        ctx.pushConstants(commandBuffer, pipeline, &pushConstants, sizeof(pushConstants), 0);
        ctx.dispatch(commandBuffer, METER_COLUMNS / 8, (METER_ROWS + 7) / 8);
        meter.measured[frameCount] = ctx.copyBuffer(commandBuffer, meter.tiles, read, METER_TILES * sizeof(float));
        meter.resets[frameCount] = registry.cameras[camera.index].historyResets;
    }

    // After the slot's fence wait: each camera takes what the slot's last frame measured, and goes one step toward it. The
    // first measurement, and the first one after a cut (resetCameraHistory), counts at once.
    void Renderer::readExposures(uint32_t slot)
    {
        std::vector<float> &values = exposureMeters->values;
        for (uint32_t i = 0; i < exposureMeters->cameras.size(); ++i)
        {
            ExposureMeter &meter = exposureMeters->cameras[i];
            // Frames of other graphs measure other cameras, and their time counts too.
            meter.elapsed += deltaTime;
            if (!meter.measured[slot])
                continue;
            meter.measured[slot] = false;
            const float elapsed = std::exchange(meter.elapsed, 0.0f);
            Camera &camera = registry.cameras[i];
            values.resize(METER_TILES);
            if (!camera.autoExposure.enabled || !ctx.readBuffer(meter.read[slot], values.data(), values.size() * sizeof(float)))
                continue;
            const float metered = getMeteredExposure(values.data(), METER_TILES, camera.autoExposure);
            const bool cut = !meter.started || meter.resets[slot] != meter.seenResets;
            camera.meteredExposure = cut ? metered : adaptExposure(camera.meteredExposure, metered, camera.autoExposure, elapsed);
            meter.started = true;
            meter.seenResets = meter.resets[slot];
        }
    }

    // A dropped frame measured nothing: its slot's buffer holds an older image, or none.
    void Renderer::finishExposureSubmit(bool submitted)
    {
        for (size_t i = 0; i < exposureMeters->cameras.size() && !submitted; ++i)
            exposureMeters->cameras[i].measured[frameCount] = false;
    }

    void Renderer::destroyExposureMeter(uint64_t cameraIndex)
    {
        if (cameraIndex >= exposureMeters->cameras.size())
            return;
        ExposureMeter &meter = exposureMeters->cameras[cameraIndex];
        if (meter.tiles.isValid())
            ctx.destroyBuffer(meter.tiles);
        for (const BufferHandle &read : meter.read)
        {
            if (read.isValid())
                ctx.destroyBuffer(read);
        }
        meter = {};
    }
}
