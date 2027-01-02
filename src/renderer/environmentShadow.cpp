#include "renderer/environmentShadow.h"
#include "rasm/renderer.h"
#include "renderer/animation.h"
#include "renderer/gpuScene.h"
#include "renderer/pipelineWarmup.h"
#include "renderer/renderSpace.h"
#include "renderer/shadowCascades.h"
#include "renderer/uberMaterialTypes.h"

#include "glm/gtc/constants.hpp"
#include "spdlog/spdlog.h"

#include <algorithm>
#include <cmath>

namespace rasm
{
    namespace
    {
        // The depth map of one direction covers the grid's sphere, so a cell has about 2.3 texels on a side: a cell asks a
        // yes-or-no question, and a finer map would only draw more.
        constexpr uint32_t MAP_SIZE = 256;
        // What hides the light may stand outside the grid, up to this many times its half width away.
        constexpr float CASTER_REACH = 4.0f;
        // numthreads of cellsMain, on each axis.
        constexpr uint32_t CELLS_GROUP_SIZE = 4;
        constexpr uint64_t CELL_COUNT = static_cast<uint64_t>(ENVIRONMENT_GRID_CELLS) * ENVIRONMENT_GRID_CELLS * ENVIRONMENT_GRID_CELLS;
    }

    glm::vec3 getEnvironmentDirection(uint32_t i)
    {
        static_assert(ENVIRONMENT_DIRECTIONS == 64, "the bits of i are turned around as 6 bits");
        uint32_t turned = 0;
        for (uint32_t bit = 0; bit < 6; ++bit)
            turned |= ((i >> bit) & 1u) << (5u - bit);
        // Even steps in height are even steps in area on a sphere. Each next direction is on the other side, a 64th of a turn
        // further: of the odd steps this one spreads the directions best, all 64 as well as any few in a row
        // (tests/environmentShadowTests.cpp).
        const float y = 1.0f - (2.0f * static_cast<float>(turned) + 1.0f) / static_cast<float>(ENVIRONMENT_DIRECTIONS);
        const float radius = std::sqrt(1.0f - y * y);
        const float angle = static_cast<float>(i) * glm::two_pi<float>() * 33.0f / static_cast<float>(ENVIRONMENT_DIRECTIONS);
        return {radius * std::cos(angle), y, radius * std::sin(angle)};
    }

    void Renderer::setCameraEnvironmentShadows(CameraHandle camera, const EnvironmentShadows &shadows)
    {
        if (!isLive(camera))
        {
            spdlog::error("Invalid camera handle.");
            return;
        }
        if (!(shadows.distance > 0.0f) || !std::isfinite(shadows.distance) || !(shadows.strength >= 0.0f && shadows.strength <= 1.0f))
        {
            spdlog::error("A camera's environment shadows need a distance above 0 and a strength from 0 to 1, got {} and {}.", shadows.distance, shadows.strength);
            return;
        }
        registry.cameras[camera.index].environmentShadows = shadows;
    }

    EnvironmentShadows Renderer::getCameraEnvironmentShadows(CameraHandle camera)
    {
        if (!isLive(camera))
        {
            spdlog::error("Invalid camera handle.");
            return {};
        }
        return registry.cameras[camera.index].environmentShadows;
    }

    // The grid of a camera in a scene, made the first time a graph asks for it. It lives as long as both, so it is still
    // full when the graph is built again. UINT32_MAX when it can't be made.
    uint32_t Renderer::createEnvironmentGrid(SceneHandle scene, CameraHandle camera)
    {
        std::vector<EnvironmentShadowGrid> &grids = environmentGrids->grids;
        uint32_t slot = static_cast<uint32_t>(grids.size());
        for (uint32_t i = 0; i < grids.size(); ++i)
        {
            if (grids[i].scene == scene && grids[i].camera == camera)
                return i;
            if (!grids[i].camera.isValid())
                slot = i;
        }
        EnvironmentShadowGrid grid = {.scene = scene, .camera = camera};
        grid.answers = ctx.createBuffer({.name = "Environment Shadow Answers", .usage = BufferUsage::STORAGE, .size = CELL_COUNT * sizeof(glm::uvec4)});
        grid.cells = ctx.createBuffer({.name = "Environment Shadow Cells", .usage = BufferUsage::STORAGE, .size = CELL_COUNT * sizeof(uint32_t)});
        bool made = grid.answers.isValid() && grid.cells.isValid();
        for (BufferHandle &data : grid.data)
        {
            data = ctx.createBuffer({.name = "Environment Shadow Grid", .usage = BufferUsage::STORAGE, .size = sizeof(gfx::EnvironmentGrid) + ENVIRONMENT_DIRECTIONS * sizeof(glm::vec4), .hostVisible = true});
            made = made && data.isValid();
        }
        glm::vec4 directions[ENVIRONMENT_DIRECTIONS];
        for (uint32_t i = 0; i < ENVIRONMENT_DIRECTIONS; ++i)
            directions[i] = glm::vec4(getEnvironmentDirection(i), 0.0f);
        for (const BufferHandle &data : grid.data)
            made = made && ctx.fillBuffer(data, directions, sizeof(directions), sizeof(gfx::EnvironmentGrid));
        if (slot == grids.size())
            grids.emplace_back();
        grids[slot] = grid;
        if (made)
            return slot;
        spdlog::error("The buffers of a camera's environment shadows could not be made, so its view is not drawn.");
        destroyEnvironmentGrid(slot);
        return UINT32_MAX;
    }

    void Renderer::destroyEnvironmentGrid(uint32_t index)
    {
        EnvironmentShadowGrid &grid = environmentGrids->grids[index];
        for (const BufferHandle buffer : {grid.answers, grid.cells, grid.data[0], grid.data[1]})
        {
            if (buffer.isValid())
                ctx.destroyBuffer(buffer);
        }
        for (const RenderTargetHandle &map : grid.maps)
            ctx.destroyRenderTarget(map);
        grid = {};
    }

    void Renderer::destroyEnvironmentGrids(SceneHandle scene, CameraHandle camera)
    {
        for (uint32_t i = 0; i < environmentGrids->grids.size(); ++i)
        {
            const EnvironmentShadowGrid &grid = environmentGrids->grids[i];
            if (grid.camera.isValid() && (grid.scene == scene || grid.camera == camera))
                destroyEnvironmentGrid(i);
        }
    }

    // The depth-only view that draws the scene from one direction a frame, into a small map. UINT32_MAX when it can't be
    // made.
    uint32_t Renderer::addEnvironmentMapView(RenderGraph &graph, SceneHandle scene, CameraHandle camera)
    {
        const uint32_t grid = createEnvironmentGrid(scene, camera);
        if (grid == UINT32_MAX)
            return UINT32_MAX;
        // Another view of the camera in this graph has a map already.
        const auto used = static_cast<size_t>(std::count_if(graph.sceneViews.begin(), graph.sceneViews.end(), [&](uint32_t i)
                                                            { return gpuScene->views[i].depthOnly && gpuScene->views[i].environmentGrid == grid; }));
        std::vector<RenderTargetHandle> &maps = environmentGrids->grids[grid].maps;
        if (used == maps.size())
        {
            const RenderTargetHandle map = ctx.createRenderTarget({.name = "environment_shadow", .width = MAP_SIZE, .height = MAP_SIZE, .depthFormat = DEPTH_FORMAT});
            if (!map.isValid())
                return UINT32_MAX;
            maps.push_back(map);
        }
        const uint32_t view = createSceneView(scene, camera, maps[used], 0, nullptr, 0, true);
        if (view == UINT32_MAX)
            return UINT32_MAX;
        gpuScene->views[view].environmentGrid = grid;
        graph.sceneViews.push_back(view);
        graph.sceneViewJitter.push_back(std::make_shared<bool>(false));
        return view;
    }

    // The scene's depth from one direction, and the pass in which every cell asks it. Both are left out of a frame in which
    // another view of the camera fills the grid, or with nothing to draw.
    void Renderer::addEnvironmentShadowPasses(RenderGraph &graph, uint32_t mapView, const RenderTargetHandle *sampled, uint32_t sampledCount)
    {
        const SceneView &map = gpuScene->views[mapView];
        const EnvironmentShadowGrid &grid = environmentGrids->grids[map.environmentGrid];
        const std::function<bool()> isNeeded = [this, mapView]()
        { return gpuScene->views[mapView].ready; };
        graph.addPass(
            "Environment Shadow",
            [&](PassBuilder &builder)
            {
                // A cut-out may take its alpha from a view texture.
                for (uint32_t i = 0; i < sampledCount; ++i)
                    builder.read(sampled[i]);
                builder.read(gpuAnimation->transforms);
                builder.read(gpuAnimation->skinnedVertices);
                builder.read(map.visibleDraws);
                builder.write(map.renderTarget);
            },
            [this, mapView](RenderContext &)
            { drawSceneView(mapView, CULL_EARLY, true); });
        graph.passes.back().isNeeded = isNeeded;
        graph.addComputePass(
            "Environment Cells",
            [&](PassBuilder &builder)
            {
                builder.readDepth(map.renderTarget);
                builder.write(grid.answers);
                builder.write(grid.cells);
            },
            [this, mapView](RenderContext &)
            {
                // The map's view, not the shaded one: this pass runs when the map is ready, and then only its scene data is sure to be.
                const auto commandBuffer = frameResources[frameCount].commandBuffer;
                const gfx::PushConstants pushConstants{.scene = getSceneDataAddress(ctx, *gpuScene, static_cast<uint32_t>(frameCount), mapView)};
                ctx.bindPipeline(commandBuffer, environmentGrids->pipeline);
                ctx.bindTextures(commandBuffer, environmentGrids->pipeline);
                ctx.pushConstants(commandBuffer, environmentGrids->pipeline, &pushConstants, sizeof(pushConstants), 0);
                constexpr uint32_t groups = ENVIRONMENT_GRID_CELLS / CELLS_GROUP_SIZE;
                ctx.dispatch(commandBuffer, groups, groups, groups);
            });
        graph.passes.back().isNeeded = isNeeded;
    }

    // Places the grid around the camera for this frame, and fits the map of this frame's direction to it: the matrices of
    // the view that draws the map. False when the map is not drawn: another view of the camera filled the grid in this
    // frame, no view of it reads the grid (no strength, a debug view, clip planes), or the pass has no pipeline.
    bool Renderer::prepareEnvironmentGrid(const SceneView &map, const glm::dvec3 &origin, gfx::SceneData &sceneData)
    {
        EnvironmentShadowGrid &grid = environmentGrids->grids[map.environmentGrid];
        const Camera &camera = registry.cameras[map.camera.index];
        const EnvironmentShadows &settings = camera.environmentShadows;
        if (grid.filledSync == gpuScene->syncCount || settings.strength == 0.0f || camera.clipPlanes.count > 0 || debugView != DebugView::NONE)
            return false;
        PipelineHandle &pipeline = environmentGrids->pipeline;
        if (!pipeline.isValid())
            pipeline = createComputePipeline("environmentShadow", readShaderFile(config, "passes/environmentShadow.slang"), "cellsMain");
        if (!pipeline.isValid())
        {
            spdlog::error("Failed to create the environment shadow pipeline; the view has no such shadows until it compiles.");
            return false;
        }

        constexpr auto half = static_cast<int32_t>(ENVIRONMENT_GRID_CELLS / 2);
        const float cellSize = settings.distance / static_cast<float>(half);
        const glm::ivec3 firstCell = glm::ivec3(glm::floor(origin / static_cast<double>(cellSize))) - half;
        // Cells of another size are other places: every one enters the grid.
        const glm::ivec3 previousFirstCell = grid.cellSize == cellSize ? grid.firstCell : firstCell + static_cast<int32_t>(ENVIRONMENT_GRID_CELLS);
        const glm::dvec3 corner = glm::dvec3(firstCell) * static_cast<double>(cellSize);
        const glm::dvec3 center = corner + static_cast<double>(settings.distance);
        const float radius = settings.distance * std::sqrt(3.0f);
        const ShadowCascade box = fitShadowBox(center, radius, -getEnvironmentDirection(grid.direction), MAP_SIZE, CASTER_REACH * settings.distance);
        sceneData.projection = box.projection;
        sceneData.view = toRenderMatrix(box.view, origin);

        const glm::mat4 rows = glm::transpose(box.projection * sceneData.view);
        const float size = static_cast<float>(MAP_SIZE);
        const uint32_t frame = static_cast<uint32_t>(frameCount);
        const uint64_t data = ctx.getGpuReference(grid.data[frame]);
        const gfx::EnvironmentGrid values = {
            .mapX = (rows[0] + rows[3]) * (0.5f * size),
            .mapY = (rows[3] - rows[1]) * (0.5f * size),
            .mapDepth = rows[2],
            .corner = glm::vec3(corner - origin),
            .cellSize = cellSize,
            .firstCell = firstCell,
            .map = ctx.getBindlessTextureIndex(ctx.getRenderTargetDepthTexture(map.renderTarget)),
            .previousFirstCell = previousFirstCell,
            .direction = grid.direction,
            .answers = ctx.getGpuReference(grid.answers),
            .cells = ctx.getGpuReference(grid.cells),
            .directions = data + sizeof(gfx::EnvironmentGrid),
            .strength = settings.strength,
        };
        ctx.fillBuffer(grid.data[frame], &values, sizeof(values));
        grid.firstCell = firstCell;
        grid.cellSize = cellSize;
        grid.direction = (grid.direction + 1) % ENVIRONMENT_DIRECTIONS;
        grid.filledSync = gpuScene->syncCount;
        return true;
    }

    // The grid that this frame fills: the map's view fills it, and a shaded view reads it after that. 0 without one.
    uint64_t Renderer::getEnvironmentGridAddress(const SceneView &view)
    {
        if (view.environmentGrid == UINT32_MAX || !(view.depthOnly || view.environmentShadowed))
            return 0;
        const EnvironmentShadowGrid &grid = environmentGrids->grids[view.environmentGrid];
        return grid.filledSync == gpuScene->syncCount ? ctx.getGpuReference(grid.data[frameCount]) : 0;
    }
}
