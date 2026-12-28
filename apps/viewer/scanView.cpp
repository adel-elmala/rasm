#include "scanView.h"

#include "cut.h"

#include <algorithm>
#include <limits>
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
          streamer(engine, scene, {.memoryBudget = memoryBudget, .maxTiles = static_cast<uint32_t>(scan->nodes.size()), .maxLoadsPerFrame = LOADS_PER_FRAME}),
          reader(*scan)
    {
        const std::vector<rasm::PointCloudNode> &records = scan->nodes;
        const uint64_t pointBytes = 8 + (scan->hasColors ? 4 : 0) + (scan->hasIntensities || scan->hasClasses ? 4 : 0);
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
    }

    void ScanView::update(const rasm::View &view, double seconds)
    {
        ++updates;
        streamer.setViews(&view, 1);
        clip = engine.getCameraClipPlanes(view.camera);
        wanted.clear();
        wantedNodes.clear();
        want(0);
        streamer.update(wanted.data(), static_cast<uint32_t>(wanted.size()));

        uint32_t loadCount = 0;
        const rasm::TileHandle *toLoad = streamer.getTilesToLoad(loadCount);
        toRead.clear();
        for (uint32_t i = 0; i < loadCount; ++i)
            toRead.push_back(nodeOfTile[toLoad[i].index]);
        reader.read(toRead);
        reader.take(ready);
        takePoints();
        for (ReadNode &job : ready)
        {
            Node &node = nodes[job.node];
            classes |= job.classes;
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
                entities.push_back(engine.createEntity("scan node", meshes.back(), material, rasm::Transform{scan->nodes[job.node].center}));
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
            const rasm::PointCloudNode &record = scan->nodes[n];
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

    void ScanView::findPoint(uint32_t id, rasm::EntityHandle entity, const glm::dvec3 &about)
    {
        for (const uint32_t n : wantedNodes)
        {
            if (std::find(nodes[n].entities.begin(), nodes[n].entities.end(), entity) == nodes[n].entities.end())
                continue;
            searches.push_back({.request = ++lastRequest, .node = n, .point = {.id = id, .position = about}});
            reader.readPoints(lastRequest, n, true);
            return;
        }
    }

    const std::vector<FoundPoint> &ScanView::getFoundPoints() const
    {
        return foundPoints;
    }

    void ScanView::countPoints(const rasm::ClipPlanes &planes)
    {
        stopCounting();
        counter.start(scan->nodes, planes);
    }

    void ScanView::stopCounting()
    {
        counter.stop();
        reader.dropPoints();
        countRequest = ++lastRequest;
    }

    const PointCounter &ScanView::getCounter() const
    {
        return counter;
    }

    // The points that were read for a search or for the count.
    void ScanView::takePoints()
    {
        foundPoints.clear();
        reader.takePoints(readyPoints);
        for (const ReadPoints &read : readyPoints)
        {
            if (read.request == countRequest)
            {
                counter.add(scan->nodes[read.node], read.points);
                continue;
            }
            const auto search = std::find_if(searches.begin(), searches.end(), [&read](const Search &s)
                                             { return s.request == read.request; });
            if (search == searches.end())
                continue;
            const glm::dvec3 center = scan->nodes[read.node].center;
            const glm::vec3 about(search->point.position - center);
            float nearest = std::numeric_limits<float>::max();
            for (const glm::vec3 &position : read.points.positions)
            {
                const float distance = glm::length(position - about);
                if (distance >= nearest)
                    continue;
                nearest = distance;
                search->point.position = center + glm::dvec3(position);
            }
            foundPoints.push_back(search->point);
            searches.erase(search);
        }
        readyPoints.clear();
        for (uint32_t node = counter.next(); node != rasm::POINT_NODE_NONE; node = counter.next())
            reader.readPoints(countRequest, node, false);
    }

    const PointClasses &ScanView::getClasses() const
    {
        return classes;
    }

    uint32_t ScanView::getFailedNodes() const
    {
        return failedNodes;
    }

    bool ScanView::isWaiting() const
    {
        return reader.isWaiting();
    }

    const rasm::TileStreamerStats &ScanView::getStats() const
    {
        return streamer.getStats();
    }

    // The node and, while its points are too far apart on the screen or its children still fade out, its children.
    void ScanView::want(uint32_t n)
    {
        Node &node = nodes[n];
        const rasm::PointCloudNode &record = scan->nodes[n];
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
            if (child == rasm::POINT_NODE_NONE || isCutAway(clip, scan->nodes[child].boundsCenter, static_cast<double>(scan->nodes[child].boundsRadius)))
                continue;
            nodes[child].shown = refine;
            if (refine || (nodes[child].lastWanted + 1 == updates && nodes[child].fade > 0.0f))
                want(child);
        }
    }
}
