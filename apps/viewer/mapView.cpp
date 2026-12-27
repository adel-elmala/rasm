#include "mapView.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iterator>
#include <string>
#include <system_error>

namespace viewer
{
    namespace
    {
        constexpr uint64_t MEMORY_BUDGET = 192ull << 20; // about 540 images
        constexpr uint32_t LOADS_IN_FLIGHT = 12;
        // The wanted tiles and all above them, a third more, with room for what an image takes besides its pixels.
        constexpr uint64_t MAX_WANTED_BYTES = MEMORY_BUDGET * 2 / 3;
        // A run that waits for the map does not wait longer for a service that is away.
        constexpr std::chrono::seconds LONGEST_WAIT(30);
        // A tile's children come in once a pixel of its image is larger than this on the screen, and go below the second
        // number: a map's names are drawn to be read at 1.
        constexpr double REFINE_PIXELS = 1.5;
        constexpr double MERGE_PIXELS = 1.2;
        constexpr double MIN_SLOPE = 0.1;
        constexpr uint32_t CELLS = 8; // along a tile's side: straight lines in the map's projection bend a little in the scan's
        // How far the map reaches from the scan, in metres.
        constexpr double SCAN_RADII = 20.0;
        constexpr double MIN_REACH = 10000.0;
        constexpr double MAX_REACH = 200000.0;
        constexpr size_t MAX_NODES = 8192;
    }

    namespace
    {
        bool isUnder(const MapTile &tile, const MapTile &top)
        {
            return tile.level >= top.level && tile.x >> (tile.level - top.level) == top.x && tile.y >> (tile.level - top.level) == top.y;
        }

        MapTile getChild(const MapTile &tile, uint32_t child)
        {
            return {.level = tile.level + 1, .x = 2 * tile.x + (child & 1), .y = 2 * tile.y + (child >> 1)};
        }

        // With its smaller copies.
        uint64_t getImageBytes(uint32_t side)
        {
            return static_cast<uint64_t>(side) * side * 4 / 3 * 4;
        }

        // The four tiles around a place that reach at least this far from it.
        std::vector<MapTile> findRoots(const glm::dvec2 &earth, double reach)
        {
            uint32_t level = 1;
            while (level < MAX_MAP_LEVEL && getMapTileSize(level + 1, earth.y) >= 2.0 * reach)
                ++level;
            const uint32_t count = 1u << level;
            const glm::dvec2 position = toMap(earth) * static_cast<double>(count) - 0.5;
            const auto x = static_cast<int64_t>(std::floor(position.x));
            const auto y = std::clamp<int64_t>(static_cast<int64_t>(std::floor(position.y)), 0, count - 2);
            std::vector<MapTile> roots;
            for (int64_t i = 0; i < 4; ++i)
                roots.push_back({.level = level, .x = static_cast<uint32_t>(x + (i & 1) + count) % count, .y = static_cast<uint32_t>(y + (i >> 1))});
            return roots;
        }

        double getReach(const ScanFacts &scan, const CoordinateSystem &system)
        {
            return std::clamp(SCAN_RADII * scan.viewRadius * system.unit, MIN_REACH, MAX_REACH);
        }

        // Just below the scan.
        double getSheetHeight(const ScanFacts &scan, const CoordinateSystem &system)
        {
            const double below = 0.01 * (static_cast<double>(scan.heights.max) - scan.heights.min);
            return toEarth(system, scan.viewCenter + (scan.lowest - below - getHeight(scan, scan.viewCenter)) * scan.up).z;
        }
    }

    MapView::MapView(rasm::Engine &engine, rasm::SceneHandle scene, const ScanFacts &scan, const CoordinateSystem &newSystem, const std::string &address, ServicePause &pause)
        : engine(engine), system(newSystem), up(scan.up), height(getSheetHeight(scan, system)),
          streamer(engine, scene, {.memoryBudget = MEMORY_BUDGET, .maxLoadsInFlight = LOADS_IN_FLIGHT}),
          lastImage(std::chrono::steady_clock::now()), images(address, pause)
    {
        const glm::dvec3 earth = toEarth(system, scan.viewCenter);
        if (std::abs(earth.y) < MAX_MAP_LATITUDE)
            roots = findRoots(earth, getReach(scan, system));
        else
            problem = "maps of this kind end before the poles";
    }

    void MapView::update(const rasm::View &view)
    {
        ++updates;
        now = std::chrono::steady_clock::now();
        streamer.setViews(&view, 1);
        eye = engine.getCameraTransform(view.camera);
        wanted.clear();
        unseen.clear();
        retrying = false;
        for (const MapTile &root : roots)
            visit(root, {});
        // A parent is drawn in place of its four children until all of them are there. With the ones outside the view the
        // map stays sharp as the camera turns, but in a large window there is no room for them.
        if ((wanted.size() + unseen.size()) * getImageBytes(imageSide) <= MAX_WANTED_BYTES)
            wanted.insert(wanted.end(), unseen.begin(), unseen.end());
        streamer.update(wanted.data(), static_cast<uint32_t>(wanted.size()));

        uint32_t loadCount = 0;
        const rasm::TileHandle *toLoad = streamer.getTilesToLoad(loadCount);
        for (uint32_t i = 0; i < loadCount; ++i)
            images.request(nodes.at(nodeOfTile.at(toLoad[i].index)).tile);
        images.take(ready);
        for (MapImage &image : ready)
        {
            const auto it = nodes.find(getTileKey(image.tile));
            if (it == nodes.end() || streamer.getTileState(it->second.handle) != rasm::TileState::REQUESTED)
                continue; // the view moved on
            Node &node = it->second;
            if (!image.path.empty())
            {
                if (addContent(node, image))
                {
                    problem.clear();
                    lastImage = now;
                    imageSide = image.side;
                    continue;
                }
                std::error_code ignored;
                std::filesystem::remove(std::u8string(image.path.begin(), image.path.end()), ignored);
                image.error = "the server's image is damaged";
                image.lasting = true;
            }
            // A service has no images below its finest level, which is no problem to tell the user of.
            const bool isRoot = image.tile.level == roots[0].level;
            if (!image.lasting || isRoot)
                problem = image.error;
            // Without content its parent is drawn in its place (visit).
            node.failed = true;
            node.retryAt = image.lasting ? std::chrono::steady_clock::time_point::max() : now + std::chrono::milliseconds(static_cast<int64_t>(1000.0 * image.retryAfter));
            streamer.setTileContent(node.handle, {});
        }
        complete = loadCount == 0 && streamer.getStats().loading == 0 && (!retrying || now - lastImage > LONGEST_WAIT);
        if (nodes.size() > MAX_NODES)
            forgetOldNodes();
    }

    bool MapView::isComplete() const
    {
        return complete;
    }

    const std::string &MapView::getProblem() const
    {
        return problem;
    }

    // A place on a tile, both from 0 to 1 from its north-west corner, in the scan's coordinates.
    glm::dvec3 MapView::place(const MapTile &tile, double u, double v) const
    {
        const glm::dvec2 earth = fromMap(glm::dvec2(tile.x + u, tile.y + v) / static_cast<double>(1u << tile.level));
        return fromEarth(system, {earth, height});
    }

    MapView::Node &MapView::findNode(const MapTile &tile, rasm::TileHandle parent)
    {
        const auto [it, isNew] = nodes.try_emplace(getTileKey(tile));
        Node &node = it->second;
        node.lastVisit = updates;
        if (!isNew)
            return node;
        node.tile = tile;
        node.center = place(tile, 0.5, 0.5);
        node.onEarth = isOnEarth(system, node.center);
        // Just inside the tile's edges: 180 degrees east is also 180 degrees west, the other end of a Web Mercator scan's map.
        for (uint32_t i = 0; i < 9 && node.onEarth; ++i)
        {
            const glm::dvec3 position = place(tile, 0.001 + 0.499 * (i % 3), 0.001 + 0.499 * static_cast<double>(i / 3));
            node.onEarth = isOnEarth(system, position);
            node.radius = std::max(node.radius, glm::length(position - node.center));
        }
        if (!node.onEarth)
            return node;
        node.east = 0.5 * (place(tile, 1.0, 0.5) - place(tile, 0.0, 0.5));
        node.south = 0.5 * (place(tile, 0.5, 1.0) - place(tile, 0.5, 0.0));
        node.texel = 2.0 * glm::length(node.east) / MAP_TILE_PIXELS;
        node.handle = streamer.createTile({.parent = parent, .center = node.center, .radius = node.radius, .geometricError = node.texel, .refine = rasm::TileRefine::REPLACE, .estimatedBytes = getImageBytes(imageSide)});
        nodeOfTile[node.handle.index] = it->first;
        return node;
    }

    // Adds the tiles that the view needs of this one: the tile, or its children's.
    void MapView::visit(const MapTile &tile, rasm::TileHandle parent)
    {
        if (const auto it = nodes.find(getTileKey(tile)); it != nodes.end() && it->second.failed && now >= it->second.retryAt)
            forget(tile);
        Node &node = findNode(tile, parent);
        retrying = retrying || (node.failed && node.retryAt != std::chrono::steady_clock::time_point::max());
        if (!node.onEarth || node.failed)
            return;
        const rasm::TileHandle handle = node.handle;
        const double pixels = getTexelPixels(node);
        node.refined = tile.level < MAX_MAP_LEVEL && pixels > (node.refined ? MERGE_PIXELS : REFINE_PIXELS);
        // A child without an image leaves a hole that only this tile can fill.
        bool refined = node.refined;
        for (uint32_t c = 0; c < 4 && refined; ++c)
        {
            const auto child = nodes.find(getTileKey(getChild(tile, c)));
            refined = child == nodes.end() || !child->second.failed || now >= child->second.retryAt;
            retrying = retrying || (!refined && child->second.retryAt != std::chrono::steady_clock::time_point::max());
        }
        if (!refined)
        {
            (pixels > 0.0 ? wanted : unseen).push_back(handle);
            return;
        }
        for (uint32_t c = 0; c < 4; ++c)
            visit(getChild(tile, c), handle);
    }

    // Sixteen small spheres on the tile fit it better than the one around it, most of which is empty.
    bool MapView::isVisible(const Node &node) const
    {
        if (streamer.getScreenError(node.center, node.radius, node.texel) == 0.0)
            return false;
        for (int i = 0; i < 16; ++i)
        {
            const glm::dvec3 center = node.center + (0.5 * (i % 4) - 0.75) * node.east + (0.5 * static_cast<double>(i / 4) - 0.75) * node.south;
            if (streamer.getScreenError(center, 0.27 * node.radius, node.texel) > 0.0)
                return true;
        }
        return false;
    }

    // The size of the image's pixels on the screen where the tile is nearest, 0 outside the view. The streamer measures to
    // the sphere around a tile, which rises as high over a flat one as the tile is wide: far too much detail near the eye.
    double MapView::getTexelPixels(const Node &node) const
    {
        if (!isVisible(node))
            return 0.0;
        const glm::dvec3 offset = eye.position - node.center;
        const double east = std::clamp(glm::dot(offset, node.east) / glm::dot(node.east, node.east), -1.0, 1.0);
        const double south = std::clamp(glm::dot(offset, node.south) / glm::dot(node.south, node.south), -1.0, 1.0);
        const glm::dvec3 nearest = offset - east * node.east - south * node.south; // from there to the eye
        const double distance = std::max(glm::length(nearest), node.texel);
        // The same distance straight ahead.
        const double texel = node.texel * MAP_TILE_PIXELS / imageSide;
        const double pixels = streamer.getScreenError(eye.position + distance * glm::dvec3(eye.rotation * glm::vec3(0.0f, 0.0f, -1.0f)), 0.0, texel);
        // Towards the horizon they are flat: the side of a square that covers as much.
        return pixels * std::sqrt(std::clamp(std::abs(glm::dot(nearest, up)) / distance, MIN_SLOPE, 1.0));
    }

    bool MapView::addContent(Node &node, const MapImage &image)
    {
        const rasm::TextureHandle textures[1] = {engine.loadTexture(image.path)};
        if (!textures[0].isValid())
            return false;
        std::vector<rasm::Vertex> vertices;
        std::vector<uint32_t> indices;
        for (uint32_t j = 0; j <= CELLS; ++j)
        {
            for (uint32_t i = 0; i <= CELLS; ++i)
            {
                const glm::dvec2 at = glm::dvec2(i, j) / static_cast<double>(CELLS);
                rasm::Vertex vertex = {};
                vertex.pos = glm::vec3(place(node.tile, at.x, at.y) - node.center);
                vertex.normal = glm::vec3(up);
                // Half a pixel in from the image's edge, past which it repeats.
                for (glm::vec2 &uv : vertex.uv)
                    uv = glm::vec2((at * (image.side - 1.0) + 0.5) / static_cast<double>(image.side));
                vertices.push_back(vertex);
                if (i == CELLS || j == CELLS)
                    continue;
                const uint32_t first = j * (CELLS + 1) + i;
                const uint32_t below = first + CELLS + 1;
                indices.insert(indices.end(), {first, below, first + 1, first + 1, below, below + 1});
            }
        }
        const rasm::MeshHandle meshes[1] = {engine.createMesh(rasm::buildMesh(std::move(vertices), std::move(indices), {}, {.lods = false, .meshlets = false}))};
        const rasm::MaterialHandle materials[1] = {engine.createMaterial(rasm::MaterialType::UNLIT, {textures[0]})};
        const rasm::EntityHandle entities[1] = {engine.createEntity("map tile", meshes[0], materials[0], rasm::Transform{node.center})};
        streamer.setTileContent(node.handle, {.entities = entities, .entityCount = 1, .meshes = meshes, .meshCount = 1, .materials = materials, .materialCount = 1, .textures = textures, .textureCount = 1});
        return true;
    }

    // The tile and all under it, as if they were never visited.
    void MapView::forget(const MapTile &tile)
    {
        for (auto it = nodes.begin(); it != nodes.end();)
        {
            const Node &node = it->second;
            if (isUnder(node.tile, tile) && node.handle.isValid())
            {
                nodeOfTile.erase(node.handle.index);
                streamer.destroyTile(node.handle);
            }
            it = isUnder(node.tile, tile) ? nodes.erase(it) : std::next(it);
        }
    }

    // A tile that was not visited has none under it that was.
    void MapView::forgetOldNodes()
    {
        for (auto it = nodes.begin(); it != nodes.end();)
        {
            const Node &node = it->second;
            if (node.lastVisit != updates && node.handle.isValid())
            {
                nodeOfTile.erase(node.handle.index);
                streamer.destroyTile(node.handle);
            }
            it = node.lastVisit != updates ? nodes.erase(it) : std::next(it);
        }
    }
}
