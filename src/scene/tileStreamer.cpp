#include "rasm/tileStreamer.h"

#include "rasm/renderer.h"
#include "renderer/export.h"
#include "renderer/gpuScene.h"
#include "renderer/uberMaterialTypes.h"
#include "scene/tileResidency.h"

#include "spdlog/spdlog.h"
#include "tracy/Tracy.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace rasm
{
    namespace
    {
        // The device budget is read every this many updates: often enough to follow other programs, and the frees of
        // the last frames (the release queue) do not make it jump.
        constexpr uint32_t BUDGET_REFRESH = 30;
        // Without a device-local heap budget: the automatic budget.
        constexpr uint64_t FALLBACK_BUDGET = 512ull << 20;

        struct TileContentLists
        {
            std::vector<EntityHandle> entities;
            std::vector<MeshHandle> meshes;
            std::vector<MaterialHandle> materials;
            std::vector<TextureHandle> textures;
        };

        enum class ContentState
        {
            WAITING,
            WAITING_FOR_ROWS, // every mesh and texture is in, an entity has no instance rows yet
            READY,
            FAILED,
        };

        // Updates a loaded tile's entity may wait for its instance rows (they come in the next frame's syncGpuScene)
        // before the tile fails: a full instance table never gives them.
        constexpr uint32_t ROWLESS_UPDATES = 4;
    }

    namespace
    {
        uint64_t &unit(TileCost &cost, TileUnit which)
        {
            return cost.units[static_cast<uint32_t>(which)];
        }

        // Left, right, bottom and top of a view-projection matrix (Gribb and Hartmann), in world space.
        void getSidePlanes(const glm::dmat4 &viewProjection, glm::dvec4 planes[4])
        {
            const glm::dvec4 row0(viewProjection[0][0], viewProjection[1][0], viewProjection[2][0], viewProjection[3][0]);
            const glm::dvec4 row1(viewProjection[0][1], viewProjection[1][1], viewProjection[2][1], viewProjection[3][1]);
            const glm::dvec4 row3(viewProjection[0][3], viewProjection[1][3], viewProjection[2][3], viewProjection[3][3]);
            planes[0] = row3 + row0;
            planes[1] = row3 - row0;
            planes[2] = row3 + row1;
            planes[3] = row3 - row1;
            for (uint32_t i = 0; i < 4; ++i)
            {
                const double length = glm::length(glm::dvec3(planes[i]));
                planes[i] = length > 0.0 ? planes[i] / length : glm::dvec4(0.0, 0.0, 0.0, 1.0);
            }
        }
    }

    struct TileStreamer::Impl
    {
        Impl(Renderer &renderer, SceneHandle scene, const TileStreamerConfig &config)
            : renderer(renderer), scenes{scene}, residency(config)
        {
            this->config = residency.getConfig();
        }

        Renderer &renderer;
        std::vector<SceneHandle> scenes; // the constructor's first; TileRecord::drawn has a bit for each
        TileResidency residency;
        TileStreamerConfig config;              // the residency's, its limits clamped
        std::vector<TileContentLists> contents; // by tile index
        std::vector<uint32_t> rowlessUpdates;   // by tile index: updates its loaded meshes' entities got no instance rows
        TileView views[MAX_SCENE_VIEWS] = {};
        uint32_t viewCount = 0;
        std::vector<TileSceneCut> cuts;
        std::vector<TileHandle> toLoad;
        std::vector<uint32_t> polled;
        uint64_t budget = 0;
        uint32_t budgetAge = BUDGET_REFRESH;
        VRAMStats memory = {};
        TileStreamerStats stats;

        Exports &getExports() const
        {
            return *renderer.exports;
        }

        bool sceneLive(SceneHandle scene) const
        {
            return renderer.isLive(scene);
        }

        // The scene's index in scenes, or ANY_TILE_SCENE when it is not the streamer's.
        uint32_t findScene(SceneHandle scene) const
        {
            const auto found = std::find(scenes.begin(), scenes.end(), scene);
            return found != scenes.end() ? static_cast<uint32_t>(found - scenes.begin()) : ANY_TILE_SCENE;
        }

        // A scene the streamer does not have shows nothing.
        double getScreenError(SceneHandle scene, const glm::dvec3 &center, double radius, double geometricError) const
        {
            const uint32_t index = findScene(scene);
            return index != ANY_TILE_SCENE ? getTileScreenError(views, viewCount, center, radius, geometricError, index) : 0.0;
        }

        TileContentLists &contentOf(uint64_t index)
        {
            if (contents.size() <= index)
                contents.resize(index + 1);
            return contents[index];
        }

        // Bytes: the textures' allocations and the meshes' share of the geometry pools, the point pool's included. Rows: of
        // each fixed pool. A point chunk's Mesh::pointOrder (2 B a point) is in CPU memory, not counted.
        TileCost measure(const TileContentLists &content) const
        {
            TileCost cost;
            RenderContext &ctx = renderer.ctx;
            for (const TextureHandle &texture : content.textures)
            {
                unit(cost, TileUnit::BYTES) += ctx.getTextureMemoryBytes(texture);
                ++unit(cost, TileUnit::TEXTURES);
            }
            for (const MeshHandle &handle : content.meshes)
            {
                if (!renderer.isLive(handle))
                    continue;
                const Mesh &mesh = renderer.registry.meshes[handle.index];
                for (const SubMesh &subMesh : mesh.subMeshes)
                {
                    const MeshGeometry &geometry = subMesh.geometry;
                    // It draws another sub-mesh's ranges.
                    if (!geometry.allocated)
                        continue;
                    // A point chunk's indices are the range every chunk shares, a glyph chunk has none; their units in
                    // the point pool are their own.
                    const uint64_t indices = geometry.pointCount > 0 || geometry.glyphCount > 0 ? 0 : static_cast<uint64_t>(geometry.indexCount) + geometry.lodIndexCount;
                    unit(cost, TileUnit::BYTES) += static_cast<uint64_t>(geometry.pointUnits) * 2 * sizeof(uint32_t);
                    unit(cost, TileUnit::POINTS) += geometry.pointUnits;
                    unit(cost, TileUnit::BYTES) += geometry.vertexCount * sizeof(Vertex) + geometry.colorCount * sizeof(uint32_t) + geometry.skinCount * sizeof(SkinVertex) +
                                                   geometry.morphCount * sizeof(MorphDelta) + indices * sizeof(uint32_t) + geometry.meshletCount * sizeof(gfx::GeometryMeshlet) +
                                                   geometry.meshletDataCount * sizeof(uint32_t);
                    unit(cost, TileUnit::VERTICES) += geometry.vertexCount;
                    unit(cost, TileUnit::INDICES) += indices;
                    unit(cost, TileUnit::MESHLETS) += geometry.meshletCount;
                    ++unit(cost, TileUnit::SUB_MESHES);
                }
                unit(cost, TileUnit::MATERIALS) += mesh.ownedMaterials.size();
                for (const TextureHandle &texture : mesh.ownedTextures)
                {
                    unit(cost, TileUnit::BYTES) += ctx.getTextureMemoryBytes(texture);
                    ++unit(cost, TileUnit::TEXTURES);
                }
            }
            unit(cost, TileUnit::MATERIALS) += content.materials.size();
            for (const EntityHandle &entity : content.entities)
            {
                const MeshHandle mesh = renderer.isLive(entity) ? renderer.registry.entities[entity.index].mesh : MeshHandle{};
                if (renderer.isLive(mesh))
                    unit(cost, TileUnit::INSTANCES) += renderer.registry.meshes[mesh.index].subMeshes.size();
            }
            return cost;
        }

        // The renderer's own state, not the loader's: a mesh READY with its import's textures filled, a texture out of
        // the loading set, and each entity with its instance rows and its textures, so it draws once it is in the scene.
        ContentState poll(const TileContentLists &content) const
        {
            for (const MeshHandle &mesh : content.meshes)
            {
                if (!renderer.isLive(mesh) || renderer.registry.meshes[mesh.index].state == MeshState::FAILED)
                    return ContentState::FAILED;
                if (!renderer.isLoaded(mesh))
                    return ContentState::WAITING;
            }
            for (const TextureHandle &texture : content.textures)
            {
                if (!renderer.ctx.isAlive(texture))
                    return ContentState::FAILED;
                if (!renderer.isLoaded(texture))
                    return ContentState::WAITING;
            }
            ContentState state = ContentState::READY;
            for (const EntityHandle &entity : content.entities)
            {
                if (!renderer.isLive(entity))
                    return ContentState::FAILED;
                const MeshHandle mesh = renderer.registry.entities[entity.index].mesh;
                if (!mesh.isValid())
                    continue;
                if (!renderer.isLive(mesh) || renderer.registry.meshes[mesh.index].state == MeshState::FAILED)
                    return ContentState::FAILED;
                if (!renderer.isLoaded(mesh))
                    return ContentState::WAITING;
                const std::vector<EntityDrawState> &states = renderer.gpuScene->entities;
                if (entity.index >= states.size() || states[entity.index].instanceCount == 0)
                    state = ContentState::WAITING_FOR_ROWS;
                else if (states[entity.index].waitingForTextures)
                    return ContentState::WAITING;
            }
            return state;
        }

        bool isLive(const TileContent &content) const
        {
            for (uint32_t i = 0; i < content.entityCount; ++i)
            {
                if (!renderer.isLive(content.entities[i]))
                    return false;
            }
            for (uint32_t i = 0; i < content.meshCount; ++i)
            {
                if (!renderer.isLive(content.meshes[i]))
                    return false;
            }
            for (uint32_t i = 0; i < content.materialCount; ++i)
            {
                if (!renderer.isLive(content.materials[i]))
                    return false;
            }
            for (uint32_t i = 0; i < content.textureCount; ++i)
            {
                if (!renderer.ctx.isAlive(content.textures[i]))
                    return false;
            }
            return true;
        }

        // The entities first, so nothing draws a mesh or a material that is gone. Handles the application destroyed
        // already are skipped.
        void destroy(const EntityHandle *entities, uint32_t entityCount, const MeshHandle *meshes, uint32_t meshCount, const MaterialHandle *materials, uint32_t materialCount,
                     const TextureHandle *textures, uint32_t textureCount)
        {
            for (uint32_t i = 0; i < entityCount; ++i)
            {
                if (renderer.isLive(entities[i]))
                    renderer.destroyEntity(entities[i]);
            }
            for (uint32_t i = 0; i < meshCount; ++i)
            {
                if (renderer.isLive(meshes[i]))
                    renderer.destroyMesh(meshes[i]);
            }
            for (uint32_t i = 0; i < materialCount; ++i)
            {
                if (renderer.isLive(materials[i]))
                    renderer.destroyMaterial(materials[i]);
            }
            for (uint32_t i = 0; i < textureCount; ++i)
            {
                if (renderer.ctx.isAlive(textures[i]))
                    renderer.destroyTexture(textures[i]);
            }
        }

        void destroyContent(uint64_t index)
        {
            if (index >= contents.size())
                return;
            TileContentLists &content = contents[index];
            destroy(content.entities.data(), static_cast<uint32_t>(content.entities.size()), content.meshes.data(), static_cast<uint32_t>(content.meshes.size()),
                    content.materials.data(), static_cast<uint32_t>(content.materials.size()), content.textures.data(), static_cast<uint32_t>(content.textures.size()));
            content.entities.clear();
            content.meshes.clear();
            content.materials.clear();
            content.textures.clear();
        }

        // sceneBits: the scenes to add its entities to, or to take them out of.
        void show(uint64_t index, uint32_t sceneBits, bool shown)
        {
            if (index >= contents.size())
                return;
            for (uint32_t i = 0; i < scenes.size(); ++i)
            {
                if ((sceneBits & (1u << i)) == 0 || !renderer.isLive(scenes[i]))
                    continue;
                for (const EntityHandle &entity : contents[index].entities)
                {
                    if (!renderer.isLive(entity))
                        continue;
                    if (shown)
                        renderer.addEntityToScene(scenes[i], entity);
                    else
                        renderer.removeEntityFromScene(scenes[i], entity);
                }
            }
        }

        bool makeView(const View &view, TileView &tileView)
        {
            tileView.scene = findScene(view.scene);
            if (tileView.scene == ANY_TILE_SCENE || !renderer.isLive(view.camera))
                return false;
            uint32_t width = 0;
            uint32_t height = 0;
            if (view.output.target.isValid())
            {
                if (!renderer.ctx.isAlive(view.output.target))
                    return false;
                const RenderTarget &target = renderer.ctx.getRenderTarget(view.output.target);
                width = target.width;
                height = target.height;
            }
            else
            {
                const Window &window = renderer.getWindow(view.output.window);
                width = window.pixelWidth;
                height = window.pixelHeight;
            }
            const ViewPixels pixels = getViewPixels(view.output.rect, width, height);
            return makeView(view.camera, pixels.width, pixels.height, 1.0, tileView);
        }

        // A camera's view of width x height pixels, its errors in pixels of pixelScale output pixels each (an export's).
        bool makeView(CameraHandle cameraHandle, uint32_t width, uint32_t height, double pixelScale, TileView &tileView)
        {
            if (width == 0 || height == 0 || !renderer.isLive(cameraHandle))
                return false;
            const Camera &camera = renderer.registry.cameras[cameraHandle.index];
            const glm::mat4 projection = renderer.getProjectionMatrix(cameraHandle, static_cast<float>(width) / static_cast<float>(height));
            const glm::dmat4 viewMatrix = renderer.getViewMatrix(cameraHandle);
            getSidePlanes(glm::dmat4(projection) * viewMatrix, tileView.planes);
            tileView.origin = camera.rig.transform.position;
            tileView.forward = glm::normalize(-glm::dvec3(viewMatrix[0][2], viewMatrix[1][2], viewMatrix[2][2]));
            tileView.pixelsPerUnit = std::abs(static_cast<double>(projection[1][1])) * 0.5 * static_cast<double>(height) / pixelScale;
            tileView.orthographic = camera.projection.type == CameraProjection::Type::ORTHOGRAPHIC;
            return true;
        }

        // What the tiles may hold: the byte budget, and of each pool what nothing else holds.
        TileCost getLimits()
        {
            if (++budgetAge >= BUDGET_REFRESH)
            {
                budgetAge = 0;
                memory = renderer.queryMemoryStats();
                const uint64_t tiles = residency.getReal().units[static_cast<uint32_t>(TileUnit::BYTES)];
                const uint64_t others = memory.vramUsage - std::min(memory.vramUsage, tiles);
                const uint64_t left = memory.vramBudget - std::min(memory.vramBudget, others);
                const uint64_t automatic = memory.vramBudget > 0 ? static_cast<uint64_t>(static_cast<double>(left) * static_cast<double>(config.deviceShare)) : FALLBACK_BUDGET;
                budget = config.memoryBudget > 0 ? config.memoryBudget : automatic;
            }

            const PoolStats pools = renderer.getPoolStats();
            const RendererConfig &rendererConfig = renderer.config;
            const uint64_t capacities[TILE_UNITS] = {budget,
                                                     rendererConfig.geometryPoolVertices,
                                                     rendererConfig.geometryPoolIndices,
                                                     rendererConfig.geometryPoolSubMeshes,
                                                     rendererConfig.geometryPoolMeshlets,
                                                     rendererConfig.maxInstances,
                                                     rendererConfig.maxMaterials,
                                                     renderer.ctx.getBindlessTextureCapacity(),
                                                     rendererConfig.geometryPoolPoints};
            // Slots a destroyed texture frees wait for the GPU, so they are not free yet.
            const uint64_t slotsTaken = capacities[static_cast<uint32_t>(TileUnit::TEXTURES)] - std::min<uint64_t>(capacities[static_cast<uint32_t>(TileUnit::TEXTURES)], renderer.ctx.getFreeBindlessTextureSlots());
            const uint64_t inUse[TILE_UNITS] = {0, pools.vertices, pools.indices, pools.subMeshes, pools.meshlets, pools.instances, pools.materials, slotsTaken, pools.points};
            // What the tiles' content holds now, not their reservations, which are not in the pools yet.
            const TileCost &real = residency.getReal();
            TileCost limits;
            limits.units[0] = budget;
            for (uint32_t k = 1; k < TILE_UNITS; ++k)
            {
                const uint64_t others = inUse[k] - std::min(inUse[k], real.units[k]);
                limits.units[k] = capacities[k] - std::min(capacities[k], others);
            }
            return limits;
        }
    };

    TileStreamer::TileStreamer(Renderer &renderer, SceneHandle scene, const TileStreamerConfig &config)
        : impl(std::make_unique<Impl>(renderer, scene, config))
    {
        if (!impl->sceneLive(scene))
            spdlog::error("TileStreamer: the scene handle is invalid, so no tile is drawn.");
    }

    TileStreamer::~TileStreamer()
    {
        for (uint64_t index = 0; index < impl->contents.size(); ++index)
            impl->destroyContent(index);
    }

    TileHandle TileStreamer::createTile(const TileDesc &desc)
    {
        return impl->residency.create(desc);
    }

    void TileStreamer::destroyTile(TileHandle tile)
    {
        const TileRecord *record = impl->residency.find(tile);
        if (record == nullptr)
        {
            spdlog::error("destroyTile: invalid or destroyed tile handle.");
            return;
        }
        impl->show(tile.index, record->drawn, false);
        impl->destroyContent(tile.index);
        impl->residency.destroy(tile);
    }

    void TileStreamer::setViews(const View *views, uint32_t viewCount)
    {
        impl->viewCount = 0;
        for (uint32_t i = 0; views != nullptr && i < viewCount && impl->viewCount < MAX_SCENE_VIEWS; ++i)
        {
            if (impl->makeView(views[i], impl->views[impl->viewCount]))
                ++impl->viewCount;
        }
        // A running export of the scene wants its whole image's detail, so its cut loads before its tiles start.
        CameraHandle camera;
        uint32_t width = 0;
        uint32_t height = 0;
        float pixelScale = 1.0f;
        for (uint32_t i = 0; i < impl->scenes.size() && impl->viewCount < MAX_SCENE_VIEWS; ++i)
        {
            TileView &view = impl->views[impl->viewCount];
            view.scene = i;
            if (getExportStreamView(impl->getExports(), impl->scenes[i], camera, width, height, pixelScale) && impl->makeView(camera, width, height, pixelScale, view))
                ++impl->viewCount;
        }
    }

    bool TileStreamer::addScene(SceneHandle scene)
    {
        if (!impl->sceneLive(scene) || impl->findScene(scene) != ANY_TILE_SCENE)
        {
            spdlog::error("addScene: the scene handle is invalid, or the streamer has the scene already.");
            return false;
        }
        // A destroyed scene leaves its place, so there are never more places than scenes that can be alive.
        for (uint32_t i = 0; i < impl->scenes.size(); ++i)
        {
            if (impl->sceneLive(impl->scenes[i]))
                continue;
            impl->residency.forgetScene(i);
            impl->scenes[i] = scene;
            return true;
        }
        impl->scenes.push_back(scene);
        return true;
    }

    double TileStreamer::getScreenError(const glm::dvec3 &center, double radius, double geometricError) const
    {
        return getTileScreenError(impl->views, impl->viewCount, center, radius, geometricError);
    }

    double TileStreamer::getScreenError(TileHandle tile) const
    {
        const TileRecord *record = impl->residency.find(tile);
        return record != nullptr ? getScreenError(record->center, record->radius, record->geometricError) : 0.0;
    }

    double TileStreamer::getScreenError(SceneHandle scene, const glm::dvec3 &center, double radius, double geometricError) const
    {
        return impl->getScreenError(scene, center, radius, geometricError);
    }

    double TileStreamer::getScreenError(SceneHandle scene, TileHandle tile) const
    {
        const TileRecord *record = impl->residency.find(tile);
        return record != nullptr ? impl->getScreenError(scene, record->center, record->radius, record->geometricError) : 0.0;
    }

    void TileStreamer::update(const TileHandle *wanted, uint32_t wantedCount)
    {
        const TileCut cut{.scene = impl->scenes[0], .tiles = wanted, .tileCount = wantedCount};
        updateCuts(&cut, 1);
    }

    void TileStreamer::updateCuts(const TileCut *cuts, uint32_t cutCount)
    {
        ZoneScoped;
        // A renderer that did not start has no pools nor a device to measure: nothing loads.
        if (!impl->renderer.running())
            return;
        TileResidency &residency = impl->residency;

        // Loads that came in, or failed.
        impl->polled.assign(residency.getLoading().begin(), residency.getLoading().end());
        for (uint32_t index : impl->polled)
        {
            ContentState state = impl->poll(impl->contentOf(index));
            if (impl->rowlessUpdates.size() <= index)
                impl->rowlessUpdates.resize(index + 1, 0);
            impl->rowlessUpdates[index] = state == ContentState::WAITING_FOR_ROWS ? impl->rowlessUpdates[index] + 1 : 0;
            if (impl->rowlessUpdates[index] > ROWLESS_UPDATES)
                state = ContentState::FAILED;
            if (state == ContentState::READY)
                residency.setReady(residency.handleOf(index), impl->measure(impl->contents[index]));
            else if (state == ContentState::WAITING || state == ContentState::WAITING_FOR_ROWS)
                residency.updateLoading(residency.handleOf(index), impl->measure(impl->contents[index]));
            else
            {
                impl->rowlessUpdates[index] = 0;
                spdlog::warn("Tile {} failed to load: a mesh failed, an entity got no instance rows (RendererConfig::maxInstances), or the application destroyed a "
                             "handle of its content. It is tried again in {} frames.",
                             index, impl->config.retryFailedAfter);
                impl->destroyContent(index);
                residency.setFailed(residency.handleOf(index));
            }
        }

        // While an export of one of the scenes draws its tiles nothing drawn changes: loads still finish, and show once it ends.
        for (const SceneHandle &scene : impl->scenes)
        {
            if (!isExportFrozen(impl->getExports(), scene))
                continue;
            impl->toLoad.clear();
            return;
        }
        impl->cuts.clear();
        uint32_t scenesCut = 0;
        for (uint32_t i = 0; cuts != nullptr && i < cutCount; ++i)
        {
            const uint32_t scene = impl->findScene(cuts[i].scene);
            if (scene == ANY_TILE_SCENE || (scenesCut & (1u << scene)) != 0)
            {
                spdlog::error("updateCuts: cut {} is of a scene that is not the streamer's (addScene), or that has a cut already; it is left out.", i);
                continue;
            }
            scenesCut |= 1u << scene;
            impl->cuts.push_back({.wanted = cuts[i].tiles, .wantedCount = cuts[i].tileCount, .scene = scene});
        }
        residency.update(impl->views, impl->viewCount, impl->cuts.data(), static_cast<uint32_t>(impl->cuts.size()), impl->getLimits());

        // Hidden first, so a tile and its stand-in never draw together.
        for (uint32_t index : residency.getToHide())
            impl->show(index, residency.record(index).drawnBefore & ~residency.record(index).drawn, false);
        for (uint32_t index : residency.getToDrop())
            impl->destroyContent(index);
        for (uint32_t index : residency.getToShow())
            impl->show(index, residency.record(index).drawn & ~residency.record(index).drawnBefore, true);
        impl->toLoad.clear();
        for (uint32_t index : residency.getToLoad())
            impl->toLoad.push_back(residency.handleOf(index));

        const bool settled = residency.getLoading().empty() && impl->toLoad.empty() && residency.getToShow().empty() && residency.getToHide().empty() && residency.getToDrop().empty();
        for (const SceneHandle &scene : impl->scenes)
            setExportStreamSettled(impl->getExports(), scene, settled);
        impl->stats = residency.getStats();
        impl->stats.deviceBudget = impl->memory.vramBudget;
        impl->stats.deviceUsage = impl->memory.vramUsage;
    }

    const TileHandle *TileStreamer::getTilesToLoad(uint32_t &count) const
    {
        count = static_cast<uint32_t>(impl->toLoad.size());
        return impl->toLoad.data();
    }

    bool TileStreamer::setTileContent(TileHandle tile, const TileContent &content)
    {
        const TileRecord *record = impl->residency.find(tile);
        const bool accepted = record != nullptr && record->state == TileState::REQUESTED;
        if (!accepted || !impl->isLive(content))
        {
            if (record == nullptr)
                spdlog::error("setTileContent: invalid or destroyed tile handle; its content is destroyed.");
            else if (!accepted)
                spdlog::info("setTileContent: tile {} is not waiting for content (the streamer cancelled it, or it has content); the content is destroyed.", tile.index);
            else
                spdlog::error("setTileContent: tile {}'s content has an invalid or destroyed handle; its content is destroyed and the tile failed.", tile.index);
            impl->destroy(content.entities, content.entityCount, content.meshes, content.meshCount, content.materials, content.materialCount, content.textures, content.textureCount);
            if (accepted)
                impl->residency.setFailed(tile);
            return false;
        }

        TileContentLists &lists = impl->contentOf(tile.index);
        lists.entities.assign(content.entities, content.entities + content.entityCount);
        lists.meshes.assign(content.meshes, content.meshes + content.meshCount);
        lists.materials.assign(content.materials, content.materials + content.materialCount);
        lists.textures.assign(content.textures, content.textures + content.textureCount);
        impl->residency.setLoading(tile, impl->measure(lists));
        return true;
    }

    TileState TileStreamer::getTileState(TileHandle tile) const
    {
        const TileRecord *record = impl->residency.find(tile);
        return record != nullptr ? record->state : TileState::EMPTY;
    }

    bool TileStreamer::isTileDrawn(TileHandle tile) const
    {
        const TileRecord *record = impl->residency.find(tile);
        return record != nullptr && record->drawn != 0;
    }

    bool TileStreamer::isTileDrawn(SceneHandle scene, TileHandle tile) const
    {
        const TileRecord *record = impl->residency.find(tile);
        const uint32_t index = impl->findScene(scene);
        return record != nullptr && index != ANY_TILE_SCENE && (record->drawn & (1u << index)) != 0;
    }

    const TileStreamerStats &TileStreamer::getStats() const
    {
        return impl->stats;
    }

    TileStreamerConfig TileStreamer::getConfig() const
    {
        return impl->config;
    }
}
