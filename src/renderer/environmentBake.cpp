#include "renderer/environmentBake.h"
#include "rasm/renderer.h"
#include "renderer/pipelineWarmup.h"
#include "renderer/uberMaterialTypes.h"
#include "rhi/device.h"

#include "glm/gtc/constants.hpp"
#include "spdlog/spdlog.h"
#include "tracy/Tracy.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <string>

namespace rasm
{
    namespace
    {
        // numthreads of every entry point in shaders/passes/environment.slang.
        constexpr uint32_t BAKE_GROUP_SIZE = 8;

        // As in shaders/lib/atmosphere.slang.
        constexpr glm::uvec2 SKY_TABLE_SIZES[SKY_TABLES] = {{256, 64}, {32, 33}, {192, 128}};
        constexpr const char *SKY_TABLE_NAMES[SKY_TABLES] = {"skyTransmittance", "skyScattering", "skyView"};
        constexpr const char *SKY_TABLE_ENTRY_POINTS[SKY_TABLES] = {"transmittanceMain", "scatteringMain", "skyViewMain"};
        constexpr double GROUND_RADIUS = 6360.0;
        constexpr float MIN_HEIGHT = 0.001f;
        constexpr float SUN_RADIUS = 0.004675f;
        // The sun's real brightness is 15000 times its light on a surface. This much is as white in the image, and leaves the
        // bloom a glow and not a white screen.
        constexpr float MAX_SUN_DISK = 200.0f;

        float getSkyHeight(const SkyDesc &desc)
        {
            return std::max(desc.altitude * 1e-3f, MIN_HEIGHT);
        }

        // Every environment needs the filters, an image the pass that makes its cube, and a sky its own.
        bool bakePipelinesReady(const Environments &environments, bool lut, const Environment *environment)
        {
            if (lut && !environments.brdfPipeline.isValid())
                return false;
            if (!environment)
                return true;
            if (!environments.downsamplePipeline.isValid() || !environments.specularPipeline.isValid() || !environments.irradiancePipeline.isValid())
                return false;
            if (!environment->isSky)
                return environments.cubePipeline.isValid();
            return environments.skyCubePipeline.isValid() &&
                   std::all_of(std::begin(environments.skyTablePipelines), std::end(environments.skyTablePipelines), [](const PipelineHandle &pipeline)
                               { return pipeline.isValid(); });
        }

        // A shader error logs and retries next frame, like the scene's pipelines, so a fix on disk is picked up. The LUT
        // needs only its own entry point, so an application without environments compiles only that one.
        bool createBakePipelines(Renderer &engine, Environments &environments, const RendererConfig &config, bool lut, const Environment *environment)
        {
            if (bakePipelinesReady(environments, lut, environment))
                return true;
            const std::string source = readShaderFile(config, "passes/environment.slang");
            if (lut && !environments.brdfPipeline.isValid())
                environments.brdfPipeline = engine.createComputePipeline("brdfLut", source, "brdfMain");
            if (environment && !bakePipelinesReady(environments, false, environment))
            {
                if (environment->isSky)
                {
                    const std::string sky = readShaderFile(config, "passes/skyAtmosphere.slang");
                    for (uint32_t i = 0; i < SKY_TABLES; ++i)
                        environments.skyTablePipelines[i] = engine.createComputePipeline(SKY_TABLE_NAMES[i], sky, SKY_TABLE_ENTRY_POINTS[i]);
                    environments.skyCubePipeline = engine.createComputePipeline("skyCube", sky, "skyCubeMain");
                }
                else
                {
                    environments.cubePipeline = engine.createComputePipeline("environmentCube", source, "cubeMain");
                }
                environments.downsamplePipeline = engine.createComputePipeline("environmentDownsample", source, "downsampleMain");
                environments.specularPipeline = engine.createComputePipeline("environmentSpecular", source, "specularMain");
                environments.irradiancePipeline = engine.createComputePipeline("environmentIrradiance", source, "irradianceMain");
            }
            if (bakePipelinesReady(environments, lut, environment))
                return true;
            spdlog::error("Failed to create the environment bake pipelines; the bake waits for them.");
            return false;
        }

        // One texel per thread, on every layer: 6 for a cube, 1 for the LUT. Tier B binds what the dispatch reads and writes:
        // the sampled source, or the storage image of the mip before for a downsample, and the target.
        void dispatchBake(RenderContext &ctx, const CommandBufferHandle &commandBuffer, const PipelineHandle &pipeline,
                          const gfx::EnvironmentPushConstants &pushConstants, uint32_t layers, const TextureHandle &source = {}, bool storageSource = false)
        {
            const uint32_t groups = (pushConstants.size + BAKE_GROUP_SIZE - 1) / BAKE_GROUP_SIZE;
            if (ctx.bindsPassTextures())
            {
                const uint32_t slots[2] = {pushConstants.target, pushConstants.source | rhi::STORAGE_SLOT_READ};
                ctx.setPassTextures(commandBuffer, &source, source.isValid() ? 1 : 0);
                ctx.addPassStorageImages(commandBuffer, slots, storageSource ? 2 : 1);
            }
            ctx.bindPipeline(commandBuffer, pipeline);
            ctx.bindTextures(commandBuffer, pipeline);
            ctx.pushConstants(commandBuffer, pipeline, &pushConstants, sizeof(pushConstants), 0);
            ctx.dispatch(commandBuffer, groups, groups, layers);
        }

        // A sky's tables, each from the ones before, and its cube from the last. The cube is in STORAGE.
        bool recordSkyBake(RenderContext &ctx, const CommandBufferHandle &commandBuffer, const Environments &environments, const Environment &environment)
        {
            const SkyBake &sky = environment.sky;
            const SkyDesc &desc = sky.baked;
            const gfx::SkyParams params{.sunDirection = glm::normalize(desc.sunDirection),
                                        .sunIntensity = desc.sunIntensity,
                                        .groundColor = desc.groundColor,
                                        .height = getSkyHeight(desc),
                                        .haze = desc.haze,
                                        .transmittance = sky.slots[0],
                                        .scattering = sky.slots[1],
                                        .skyView = sky.slots[SKY_VIEW_TABLE]};
            if (!ctx.fillBuffer(sky.params, &params, sizeof(params), 0))
                return false;
            gfx::SkyPushConstants pushConstants{.params = ctx.getGpuReference(sky.params)};
            for (uint32_t i = 0; i <= SKY_TABLES; ++i)
            {
                const bool cube = i == SKY_TABLES;
                pushConstants.target = cube ? ENVIRONMENT_STORAGE_SLOT : SKY_STORAGE_SLOT + i;
                pushConstants.size = environment.cubeSize;
                if (!cube && (!ctx.updateBindlessStorageImage(pushConstants.target, sky.tables[i], 0) || !ctx.transitionTexture(commandBuffer, sky.tables[i], TextureUsage::STORAGE, true)))
                    return false;
                const PipelineHandle pipeline = cube ? environments.skyCubePipeline : environments.skyTablePipelines[i];
                const glm::uvec2 size = cube ? glm::uvec2(environment.cubeSize) : SKY_TABLE_SIZES[i];
                if (ctx.bindsPassTextures())
                {
                    ctx.setPassTextures(commandBuffer, cube ? &sky.tables[SKY_VIEW_TABLE] : sky.tables, cube ? 1 : i);
                    ctx.addPassStorageImages(commandBuffer, &pushConstants.target, 1);
                }
                ctx.bindPipeline(commandBuffer, pipeline);
                ctx.bindTextures(commandBuffer, pipeline);
                ctx.pushConstants(commandBuffer, pipeline, &pushConstants, sizeof(pushConstants), 0);
                ctx.dispatch(commandBuffer, (size.x + BAKE_GROUP_SIZE - 1) / BAKE_GROUP_SIZE, (size.y + BAKE_GROUP_SIZE - 1) / BAKE_GROUP_SIZE, cube ? CUBE_FACES : 1);
                if (!cube && !ctx.transitionTexture(commandBuffer, sky.tables[i], TextureUsage::SAMPLED))
                    return false;
            }
            return true;
        }

        // The cube from the image or the sky, its mips each from the one before, then the two filtered cubes from the cube. Every
        // texture starts discarded, so a bake recorded again after a dropped frame starts the same way.
        bool recordEnvironmentBake(RenderContext &ctx, const CommandBufferHandle &commandBuffer, const Environments &environments,
                                   const Environment &environment)
        {
            const uint32_t cubeMips = getMipCount(environment.cubeSize);
            const uint32_t specularSlot = ENVIRONMENT_STORAGE_SLOT + cubeMips;
            const uint32_t irradianceSlot = specularSlot + SPECULAR_MIPS;
            bool ok = true;
            for (uint32_t mip = 0; mip < cubeMips; ++mip)
                ok = ctx.updateBindlessStorageImage(ENVIRONMENT_STORAGE_SLOT + mip, environment.cube, mip) && ok;
            for (uint32_t mip = 0; mip < SPECULAR_MIPS; ++mip)
                ok = ctx.updateBindlessStorageImage(specularSlot + mip, environment.specular, mip) && ok;
            ok = ctx.updateBindlessStorageImage(irradianceSlot, environment.irradiance, 0) && ok;
            ok = ok && ctx.transitionTexture(commandBuffer, environment.cube, TextureUsage::STORAGE, true);
            if (!ok)
                return false;

            if (environment.isSky)
            {
                if (!recordSkyBake(ctx, commandBuffer, environments, environment))
                    return false;
            }
            else
            {
                dispatchBake(ctx, commandBuffer, environments.cubePipeline,
                             {.source = environment.sourceSlot, .target = ENVIRONMENT_STORAGE_SLOT, .size = environment.cubeSize}, CUBE_FACES, environment.source);
            }
            for (uint32_t mip = 1; mip < cubeMips; ++mip)
            {
                // Each mip reads the one the dispatch before wrote; the cube stays in STORAGE meanwhile.
                ctx.memoryBarrier(commandBuffer, PipelineStage::COMPUTE, PipelineStage::COMPUTE);
                dispatchBake(ctx, commandBuffer, environments.downsamplePipeline,
                             {.source = ENVIRONMENT_STORAGE_SLOT + mip - 1, .target = ENVIRONMENT_STORAGE_SLOT + mip, .size = environment.cubeSize >> mip}, CUBE_FACES, {}, true);
            }

            ok = ctx.transitionTexture(commandBuffer, environment.cube, TextureUsage::SAMPLED) &&
                 ctx.transitionTexture(commandBuffer, environment.specular, TextureUsage::STORAGE, true) &&
                 ctx.transitionTexture(commandBuffer, environment.irradiance, TextureUsage::STORAGE, true);
            if (!ok)
                return false;
            for (uint32_t mip = 0; mip < SPECULAR_MIPS; ++mip)
            {
                const float roughness = static_cast<float>(mip) / static_cast<float>(SPECULAR_MIPS - 1);
                dispatchBake(ctx, commandBuffer, environments.specularPipeline,
                             {.source = environment.cubeSlot, .target = specularSlot + mip, .roughness = roughness, .size = environment.specularSize >> mip}, CUBE_FACES,
                             environment.cube);
            }
            dispatchBake(ctx, commandBuffer, environments.irradiancePipeline,
                         {.source = environment.cubeSlot, .target = irradianceSlot, .size = IRRADIANCE_CUBE_SIZE}, CUBE_FACES, environment.cube);
            return ctx.transitionTexture(commandBuffer, environment.specular, TextureUsage::SAMPLED) &&
                   ctx.transitionTexture(commandBuffer, environment.irradiance, TextureUsage::SAMPLED);
        }

        bool checkSkyDesc(const SkyDesc &desc, const char *function)
        {
            const float length = glm::length(desc.sunDirection);
            if (std::isfinite(length) && length > 0.0f && std::isfinite(desc.sunIntensity) && desc.sunIntensity >= 0.0f && std::isfinite(desc.altitude) && desc.altitude >= 0.0f &&
                std::isfinite(desc.haze) && desc.haze >= 0.0f && glm::all(glm::greaterThanEqual(desc.groundColor, glm::vec3(0.0f))) && glm::all(glm::lessThanEqual(desc.groundColor, glm::vec3(1.0f))))
                return true;
            spdlog::error("{}: a sky needs a direction to its sun, an intensity, an altitude and a haze from 0 up, and a ground color from 0 to 1.", function);
            return false;
        }
    }

    bool isBakeUsable(BakeState state)
    {
        return state == BakeState::RECORDED || state == BakeState::READY;
    }

    bool isEnvironmentPending(const Environments &environments, EnvironmentHandle environment)
    {
        if (!environment.isValid() || environment.index >= environments.environments.size())
            return false;
        const BakeState state = environments.environments[environment.index].state;
        return state == BakeState::LOADING || state == BakeState::WAITING;
    }

    bool writeSceneEnvironment(const Environments &environments, const SceneEnvironment &environment, gfx::SceneData &sceneData)
    {
        sceneData.environmentSpecular = INVALID_TEXTURE_INDEX;
        sceneData.environmentIrradiance = INVALID_TEXTURE_INDEX;
        sceneData.environmentSky = INVALID_TEXTURE_INDEX;
        sceneData.brdfLut = INVALID_TEXTURE_INDEX;
        sceneData.environmentSpecularMips = 0;
        sceneData.environmentIntensity = 0.0f;
        sceneData.environmentRotation = glm::vec2(1.0f, 0.0f);
        sceneData.environmentOrientation = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
        sceneData.skyView = INVALID_TEXTURE_INDEX;
        sceneData.skyHorizonAngle = 0.0f;
        sceneData.sunDirection = glm::vec3(0.0f);
        sceneData.sunDiskColor = glm::vec3(0.0f);

        const uint64_t index = environment.environment.index;
        if (!environment.environment.isValid() || index >= environments.environments.size() || !isBakeUsable(environments.brdfLutState))
            return false;
        const Environment &source = environments.environments[index];
        if (!isBakeUsable(source.state))
            return false;

        sceneData.environmentSpecular = source.specularSlot;
        sceneData.environmentSpecularMips = SPECULAR_MIPS;
        sceneData.environmentIrradiance = source.irradianceSlot;
        sceneData.brdfLut = environments.brdfLutSlot;
        sceneData.environmentIntensity = environment.intensity;
        sceneData.environmentRotation = glm::vec2(std::cos(environment.rotation), std::sin(environment.rotation));
        const glm::quat orientation = glm::normalize(environment.orientation);
        sceneData.environmentOrientation = glm::vec4(orientation.x, orientation.y, orientation.z, orientation.w);
        if (!environment.sky)
            return false;
        sceneData.environmentSky = source.cubeSlot;
        if (source.isSky)
        {
            const SkyDesc &desc = source.sky.baked;
            const double height = getSkyHeight(desc);
            sceneData.skyView = source.sky.slots[SKY_VIEW_TABLE];
            sceneData.skyHorizonAngle = static_cast<float>(std::acos(-std::sqrt(height * (2.0 * GROUND_RADIUS + height)) / (GROUND_RADIUS + height)));
            sceneData.sunDirection = glm::normalize(desc.sunDirection);
            // The sun's light on a surface is its disk's brightness times the part of the sky it covers.
            if (desc.sunDisk)
                sceneData.sunDiskColor = getSunColor(desc) * (desc.sunIntensity * std::min(1.0f / (glm::pi<float>() * SUN_RADIUS * SUN_RADIUS), MAX_SUN_DISK));
        }
        return true;
    }

    // A sky is an environment the GPU makes from a description in place of an image. It is there from the next frame on.
    EnvironmentHandle Renderer::createSky(const SkyDesc &desc)
    {
        if (!checkSkyDesc(desc, "createSky"))
            return {};
        const EnvironmentHandle handle = createEnvironment("sky");
        Environment &environment = environments->environments[handle.index];
        environment.isSky = true;
        environment.sky.desc = desc;
        environment.sky.params = ctx.createBuffer({.name = "Sky Params", .usage = BufferUsage::STORAGE, .size = sizeof(gfx::SkyParams), .hostVisible = true});
        bool created = environment.sky.params.isValid();
        for (uint32_t i = 0; i < SKY_TABLES && created; ++i)
        {
            TextureHandle &table = environment.sky.tables[i];
            table = ctx.createTexture({.name = SKY_TABLE_NAMES[i], .width = SKY_TABLE_SIZES[i].x, .height = SKY_TABLE_SIZES[i].y, .format = Format::R16G16B16A16_SFLOAT, .usage = TextureUsage::SAMPLED_STORAGE});
            environment.sky.slots[i] = table.isValid() ? ctx.addBindlessTexture(table, SamplerType::LINEAR_CLAMP) : UINT32_MAX;
            created = environment.sky.slots[i] != UINT32_MAX;
        }
        if (!created || !createEnvironmentCubes(environment, SKY_CUBE_SIZE, SKY_SPECULAR_CUBE_SIZE))
        {
            spdlog::error("createSky: its textures can't be created.");
            destroyEnvironment(handle);
            return {};
        }
        environment.state = BakeState::WAITING;
        return handle;
    }

    bool Renderer::updateSky(EnvironmentHandle sky, const SkyDesc &desc)
    {
        if (!isLive(sky) || !environments->environments[sky.index].isSky)
        {
            spdlog::error("updateSky: not a sky of createSky, or it was destroyed.");
            return false;
        }
        if (!checkSkyDesc(desc, "updateSky"))
            return false;
        SkyBake &state = environments->environments[sky.index].sky;
        state.changed = state.changed || desc != state.desc;
        state.desc = desc;
        return true;
    }

    bool Renderer::getSky(EnvironmentHandle sky, SkyDesc &desc) const
    {
        if (!isLive(sky) || !environments->environments[sky.index].isSky)
            return false;
        desc = environments->environments[sky.index].sky.desc;
        return true;
    }

    // The LUT depends on no environment, so it is made with the engine and baked in its first frame.
    bool Renderer::createEnvironments()
    {
        environments->brdfLut = ctx.createTexture({.name = "BRDF LUT", .width = BRDF_LUT_SIZE, .height = BRDF_LUT_SIZE, .format = Format::R16G16B16A16_SFLOAT, .usage = TextureUsage::SAMPLED_STORAGE});
        if (!environments->brdfLut.isValid())
        {
            spdlog::error("Failed to create the BRDF LUT.");
            return false;
        }
        environments->brdfLutSlot = ctx.addBindlessTexture(environments->brdfLut, SamplerType::LINEAR_CLAMP);
        return environments->brdfLutSlot != UINT32_MAX;
    }

    // Runs at the start of the frame, before any pass, into its first graphics batch. It bakes the LUT and at most one
    // environment per frame, since every bake writes the same storage slots, and only once the frames that last
    // wrote them are done. The textures end SAMPLED, in the states RenderContext tracks, so the passes after it and
    // the graph start from there.
    void Renderer::recordEnvironmentBakes()
    {
        ZoneScoped;

        Environments &state = *environments;
        const uint64_t completed = ctx.getFenceValue(frameFence);

        // A baked environment no longer needs its image once the frame that baked it is done.
        Environment *waiting = nullptr;
        for (Environment &environment : state.environments)
        {
            if (environment.state == BakeState::READY && environment.source.isValid() && completed >= environment.bakeValue)
            {
                ctx.destroyTexture(environment.source);
                environment.source = {};
            }
            if (!waiting && environment.state == BakeState::WAITING && ctx.isLoadUploadDone(environment.uploadValue))
                waiting = &environment;
        }
        // Then the sky that waits longest since it changed, so several that change all the time take turns.
        if (!waiting)
        {
            for (Environment &environment : state.environments)
            {
                if (environment.state == BakeState::READY && environment.sky.changed && (!waiting || environment.bakeValue < waiting->bakeValue))
                    waiting = &environment;
            }
        }

        const bool bakeLut = state.brdfLutState == BakeState::WAITING;
        if ((!bakeLut && !waiting) || completed < state.storageFreeValue || !createBakePipelines(*this, state, config, bakeLut, waiting))
            return;

        const CommandBufferHandle commandBuffer = frameResources[frameCount].commandBuffer;
        const uint32_t timer = beginGpuTimer(commandBuffer, "Environment Bake");
        if (bakeLut)
        {
            const bool ok = ctx.updateBindlessStorageImage(BRDF_LUT_STORAGE_SLOT, state.brdfLut, 0) &&
                            ctx.transitionTexture(commandBuffer, state.brdfLut, TextureUsage::STORAGE, true);
            if (ok)
                dispatchBake(ctx, commandBuffer, state.brdfPipeline, {.target = BRDF_LUT_STORAGE_SLOT, .size = BRDF_LUT_SIZE}, 1);
            state.brdfLutState = ok && ctx.transitionTexture(commandBuffer, state.brdfLut, TextureUsage::SAMPLED) ? BakeState::RECORDED : BakeState::FAILED;
            if (state.brdfLutState == BakeState::FAILED)
                spdlog::error("Failed to record the BRDF LUT; scenes have no environment light.");
        }
        if (waiting)
        {
            waiting->sky.baked = waiting->sky.desc;
            waiting->sky.changed = false;
            waiting->state = recordEnvironmentBake(ctx, commandBuffer, state, *waiting) ? BakeState::RECORDED : BakeState::FAILED;
            if (waiting->state == BakeState::FAILED)
                spdlog::error("Failed to record the bake of environment {}.", waiting->path);
        }
        endGpuTimer(commandBuffer, timer);
    }

    // Runs after the frame's submits. A bake in a frame that was dropped had its textures' states put back
    // (RenderContext::discardRecording) and waits for the next frame, which bakes the same textures again.
    void Renderer::finishEnvironmentBakes(bool submitted)
    {
        Environments &state = *environments;
        const uint64_t frameValue = frameResources[frameCount].fenceValue;
        if (state.brdfLutState == BakeState::RECORDED)
        {
            state.brdfLutState = submitted ? BakeState::READY : BakeState::WAITING;
            if (submitted)
                state.storageFreeValue = std::max(state.storageFreeValue, frameValue);
        }
        // The frame may still write the storage slots for a bake whose environment was destroyed during it.
        if (state.bakeDestroyed)
        {
            state.storageFreeValue = frameValue;
            state.bakeDestroyed = false;
        }
        for (Environment &environment : state.environments)
        {
            if (environment.state != BakeState::RECORDED)
                continue;
            // A sky that was baked before still has that bake.
            environment.state = submitted || environment.bakeValue > 0 ? BakeState::READY : BakeState::WAITING;
            if (!submitted)
            {
                environment.sky.changed = environment.isSky;
                continue;
            }
            environment.bakeValue = frameValue;
            state.storageFreeValue = std::max(state.storageFreeValue, frameValue);
            spdlog::debug("Baked environment {}.", environment.path);
        }
    }
}
