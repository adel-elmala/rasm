#include "scanView.h"

#include <algorithm>
#include <exception>
#include <utility>

namespace viewer
{
    namespace
    {
        // A node's children come in once its points are further apart than this on the screen, in pixels.
        constexpr double MAX_SPACING = 1.25;
        constexpr double FADE_SECONDS = 0.35;
        constexpr uint32_t LOADS_PER_FRAME = 8;
    }

    ScanView::ScanView(rasm::Engine &engine, rasm::SceneHandle scene, rasm::MaterialHandle material, std::unique_ptr<Scan> newScan, uint64_t memoryBudget)
        : engine(engine), material(material), scan(std::move(newScan)),
          streamer(engine, scene, {.memoryBudget = memoryBudget, .maxTiles = static_cast<uint32_t>(scan->file->getNodes().size()), .maxLoadsPerFrame = LOADS_PER_FRAME})
    {
        const std::vector<rasm::PointCloudNode> &records = scan->file->getNodes();
        const uint64_t pointBytes = scan->hasColors ? 12 : 8;
        nodes.resize(records.size());
        for (uint32_t n = 0; n < records.size(); ++n)
        {
            const rasm::PointCloudNode &record = records[n];
            nodes[n].tile = streamer.createTile({.parent = record.parent == rasm::POINT_NODE_NONE ? rasm::TileHandle{} : nodes[record.parent].tile,
                                                 .center = record.boundsCenter,
                                                 .radius = record.boundsRadius,
                                                 .geometricError = record.geometricError,
                                                 .refine = rasm::TileRefine::ADD,
                                                 .estimatedBytes = std::max(record.pointCount, 1u) * pointBytes});
            nodeOfTile.resize(std::max<size_t>(nodeOfTile.size(), nodes[n].tile.index + 1), rasm::POINT_NODE_NONE);
            nodeOfTile[nodes[n].tile.index] = n;
        }
        nodes[0].shown = true;
        for (uint32_t t = 0; t < (scan->web ? WEB_THREADS : BUILD_THREADS); ++t)
            threads.emplace_back([this]()
                                 { build(); });
    }

    ScanView::~ScanView()
    {
        scan->closing = true;
        {
            const std::lock_guard<std::mutex> lock(mutex);
            stop = true;
        }
        wake.notify_all();
        for (std::thread &thread : threads)
            thread.join();
    }

    void ScanView::update(const rasm::View &view, double seconds)
    {
        ++updates;
        streamer.setViews(&view, 1);
        wanted.clear();
        wantedNodes.clear();
        want(0);
        streamer.update(wanted.data(), static_cast<uint32_t>(wanted.size()));

        uint32_t loadCount = 0;
        const rasm::TileHandle *toLoad = streamer.getTilesToLoad(loadCount);
        std::vector<BuildJob> ready;
        {
            const std::lock_guard<std::mutex> lock(mutex);
            for (uint32_t i = 0; i < loadCount; ++i)
                queued.push_back(nodeOfTile[toLoad[i].index]);
            ready.swap(built);
        }
        if (loadCount > 0)
            wake.notify_all();
        for (BuildJob &job : ready)
        {
            Node &node = nodes[job.node];
            if (job.read == node.failed)
            {
                node.failed = !job.read;
                failedNodes += node.failed ? 1 : -1;
            }
            std::vector<rasm::MeshHandle> meshes;
            std::vector<rasm::EntityHandle> entities;
            for (rasm::MeshBuild &chunk : job.chunks)
            {
                meshes.push_back(engine.createMesh(std::move(chunk)));
                entities.push_back(engine.createEntity("scan node", meshes.back(), material, rasm::Transform{scan->file->getNodes()[job.node].center}));
                engine.setPointChunkLod(entities.back(), {.drawn = 0.0f});
            }
            // The streamer destroys content it no longer wants, and the node keeps what it had. A node without points, or
            // one that could not be read, has nothing to draw, but its children still come in.
            if (streamer.setTileContent(node.tile, {.entities = entities.data(), .entityCount = static_cast<uint32_t>(entities.size()), .meshes = meshes.data(), .meshCount = static_cast<uint32_t>(meshes.size())}))
            {
                node.entities = std::move(entities);
                node.fade = 0.0f;
            }
        }

        // A parent's points shrink in an octant as its child fills it, so every fade moves before any is given out.
        const auto step = static_cast<float>(seconds / FADE_SECONDS);
        bool fading = false;
        for (const uint32_t n : wantedNodes)
        {
            Node &node = nodes[n];
            node.fade = streamer.isTileDrawn(node.tile) ? std::clamp(node.fade + (node.shown ? step : -step), 0.0f, 1.0f) : 0.0f;
            fading = fading || (node.fade > 0.0f && node.fade < 1.0f);
        }
        drawnPoints = 0;
        for (const uint32_t n : wantedNodes)
        {
            if (!streamer.isTileDrawn(nodes[n].tile))
                continue;
            const rasm::PointCloudNode &record = scan->file->getNodes()[n];
            drawnPoints += nodes[n].failed ? 0 : record.pointCount;
            rasm::PointChunkLod lod{.drawn = nodes[n].fade};
            for (uint32_t octant = 0; octant < 8; ++octant)
            {
                const uint32_t child = record.children[octant];
                // Its points shrink only for a child that has some: not for one without points, or one that could not be read.
                const bool drawn = child != rasm::POINT_NODE_NONE && nodes[child].lastWanted == updates && !nodes[child].entities.empty();
                lod.finer[octant] = drawn ? nodes[child].fade : 0.0f;
            }
            for (const rasm::EntityHandle entity : nodes[n].entities)
                engine.setPointChunkLod(entity, lod);
        }
        complete = !fading && loadCount == 0 && streamer.getStats().loading == 0;
    }

    const Scan &ScanView::getScan() const
    {
        return *scan;
    }

    bool ScanView::isComplete() const
    {
        return complete;
    }

    uint64_t ScanView::getDrawnPoints() const
    {
        return drawnPoints;
    }

    uint32_t ScanView::getFailedNodes() const
    {
        return failedNodes;
    }

    const rasm::TileStreamerStats &ScanView::getStats() const
    {
        return streamer.getStats();
    }

    // The node and, while its points are too far apart on the screen or its children still fade out, its children.
    void ScanView::want(uint32_t n)
    {
        Node &node = nodes[n];
        const rasm::PointCloudNode &record = scan->file->getNodes()[n];
        // One that was not wanted starts from nothing.
        if (node.lastWanted + 1 != updates)
            node.fade = 0.0f;
        node.lastWanted = updates;
        wanted.push_back(node.tile);
        wantedNodes.push_back(n);
        // A node with nothing to draw leaves it to its children, however small it is on the screen.
        const bool empty = record.pointCount == 0 || node.failed;
        const bool refine = record.geometricError > 0.0f && (empty || streamer.getScreenError(record.boundsCenter, record.boundsRadius, record.geometricError) > MAX_SPACING);
        for (const uint32_t child : record.children)
        {
            if (child == rasm::POINT_NODE_NONE)
                continue;
            nodes[child].shown = refine;
            if (refine || (nodes[child].lastWanted + 1 == updates && nodes[child].fade > 0.0f))
                want(child);
        }
    }

    // Below the main thread, like RASM's own workers.
    void ScanView::build()
    {
        rasm::lowerThreadPriority();
        for (;;)
        {
            BuildJob job;
            {
                std::unique_lock<std::mutex> lock(mutex);
                wake.wait(lock, [this]()
                          { return stop || !queued.empty(); });
                if (stop)
                    return;
                job.node = queued.front();
                queued.pop_front();
            }
            try
            {
                job.read = buildNode(*scan, job.node, job.chunks);
            }
            catch (const std::exception &) // no memory for it
            {
                job.chunks.clear();
            }
            const std::lock_guard<std::mutex> lock(mutex);
            built.push_back(std::move(job));
        }
    }
}
