#include "mapGround.h"

#include "rasm/readback.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace viewer
{
    namespace
    {
        constexpr uint64_t MEMORY_BUDGET = 48ull << 20; // 190 tiles of heights
        constexpr double MIN_GAP = 0.3;                 // in metres
        constexpr double MAX_GAP = 3.0;
        constexpr size_t MIN_FITTED = 8; // low points
        // A slow service does not hold the map back for longer: it is flat until the heights come.
        constexpr std::chrono::seconds LONGEST_WAIT(5);
    }

    namespace
    {
        // The low points' height with half of them under it.
        double getMedian(std::vector<double> values)
        {
            const auto middle = values.begin() + static_cast<ptrdiff_t>(values.size() / 2);
            std::nth_element(values.begin(), middle, values.end());
            return *middle;
        }
    }

    MapGround::MapGround(const ScanFacts &scan, const CoordinateSystem &newSystem, const std::vector<MapTile> &around, const std::string &address, ServicePause &pause)
        : system(newSystem), center(scan.viewCenter), east(glm::cross(scan.north, scan.up)), north(scan.north), cellSize(2.0 * scan.groundReach / GROUND_CELLS)
    {
        const double range = (static_cast<double>(scan.heights.max) - scan.heights.min) * (scan.earthCentered ? system.unit : system.heightUnit);
        gap = std::clamp(0.01 * range, MIN_GAP, MAX_GAP) / system.heightUnit;
        flatHeight = toEarth(system, scan.viewCenter + (scan.lowest - viewer::getHeight(scan, scan.viewCenter)) * scan.up).z - gap;
        for (const glm::vec3 &offset : scan.ground)
        {
            if (std::isfinite(offset.x))
                lowPoints.push_back(scan.viewCenter + glm::dvec3(offset));
        }
        active = !address.empty() && lowPoints.size() >= MIN_FITTED && !around.empty();
        settled = !active;
        if (!active)
            return;
        images = std::make_unique<MapImages>(address, pause);
        first = findTilesAround(toEarth(system, scan.viewCenter), scan.groundReach * system.unit, MAX_HEIGHT_LEVEL);
        for (const MapTile &tile : around)
            first.push_back(getHeightTile(tile));
    }

    bool MapGround::update()
    {
        ++updates;
        if (!active)
            return false;
        images->take(ready);
        arrived.insert(arrived.end(), ready.begin(), ready.end());
        // One each frame: reading an image takes a few milliseconds.
        bool read = false;
        while (!arrived.empty() && !read)
        {
            const MapImage image = std::move(arrived.front());
            arrived.erase(arrived.begin());
            Entry &entry = entries[getTileKey(image.tile)];
            entry.pending = false;
            entry.lastUse = updates;
            entry.lasting = image.lasting;
            entry.retryAt = std::chrono::steady_clock::now() + std::chrono::milliseconds(static_cast<int64_t>(1000.0 * image.retryAfter));
            rasm::ReadbackImage pixels;
            read = !image.path.empty();
            if (read && rasm::readPng(image.path, pixels))
                entry.heights = decodeHeights(image.tile, pixels.width, pixels.height, pixels.pixels.data());
            // A service has no finer heights somewhere, which is no problem to tell the user of.
            if (!entry.heights.metres.empty())
                problem.clear();
            else if (!hasHills() || !image.lasting)
                problem = image.error.empty() ? "the server's images are not heights in the Terrarium format" : image.error;
            entry.lasting = entry.lasting || (read && entry.heights.metres.empty());
        }
        forgetOldHeights();
        if (hasHills())
            return false;

        bool answered = true;
        bool complete = true;
        for (MapTile &tile : first)
        {
            answered = requestHeights(tile) && answered;
            const Entry &entry = entries[getTileKey(tile)];
            complete = complete && !entry.heights.metres.empty();
            if (!entry.lasting)
                continue;
            // The service may have only coarser ones.
            active = active && tile.level > 0;
            answered = !active;
            if (active)
                tile = {.level = tile.level - 1, .x = tile.x / 2, .y = tile.y / 2};
        }
        if (complete)
            fit();
        const bool changed = complete && settled;
        settled = settled || complete || answered || !active || std::chrono::steady_clock::now() - start > LONGEST_WAIT;
        return changed;
    }

    bool MapGround::isSettled() const
    {
        return settled;
    }

    bool MapGround::isComplete() const
    {
        return !active || hasHills();
    }

    bool MapGround::hasHills() const
    {
        return !shifts.empty();
    }

    bool MapGround::request(const MapTile &tile)
    {
        return !hasHills() || requestHeights(getHeightTile(tile));
    }

    bool MapGround::requestHeights(const MapTile &tile)
    {
        const auto [it, isNew] = entries.try_emplace(getTileKey(tile));
        Entry &entry = it->second;
        entry.lastUse = updates;
        const bool again = !entry.pending && entry.heights.metres.empty() && !entry.lasting && std::chrono::steady_clock::now() >= entry.retryAt;
        if (isNew || again)
        {
            entry.heights.tile = tile;
            entry.pending = true;
            images->request(tile);
        }
        return !entry.pending;
    }

    const MapHeights *MapGround::findHeights(const MapTile &tile) const
    {
        for (MapTile above = getHeightTile(tile);; above = {.level = above.level - 1, .x = above.x / 2, .y = above.y / 2})
        {
            const auto it = entries.find(getTileKey(above));
            if (it != entries.end() && !it->second.heights.metres.empty())
                return &it->second.heights;
            if (above.level == 0)
                return nullptr;
        }
    }

    // From the middle of the first cell.
    glm::dvec2 MapGround::toCells(const glm::dvec3 &position) const
    {
        const glm::dvec3 offset = position - center;
        return glm::dvec2(glm::dot(offset, east), glm::dot(offset, north)) / cellSize + 0.5 * GROUND_CELLS - 0.5;
    }

    // Moves the service's heights onto the scan's low points: by one shift around the scan, and over it by the smallest one of
    // each cell and its neighbours, so the sheet stays under the scan.
    void MapGround::fit()
    {
        std::vector<double> differences;
        for (const glm::dvec3 &point : lowPoints)
        {
            const glm::dvec3 earth = toEarth(system, point);
            const glm::dvec2 place = toMap(earth) * static_cast<double>(1u << MAX_MAP_LEVEL);
            const MapTile tile = {.level = MAX_MAP_LEVEL, .x = static_cast<uint32_t>(place.x), .y = static_cast<uint32_t>(place.y)};
            const MapHeights *heights = findHeights(tile);
            const double ground = heights != nullptr ? sampleHeight(*heights, tile, place.x - tile.x, place.y - tile.y) : 0.0;
            differences.push_back(earth.z - ground / system.heightUnit);
        }
        shift = getMedian(differences) - gap;
        shifts.assign(static_cast<size_t>(GROUND_CELLS) * GROUND_CELLS, shift);
        for (size_t i = 0; i < lowPoints.size(); ++i)
        {
            const glm::ivec2 cell = glm::ivec2(glm::round(toCells(lowPoints[i])));
            for (int y = std::max(cell.y - 1, 0); y <= std::min(cell.y + 1, static_cast<int>(GROUND_CELLS) - 1); ++y)
            {
                for (int x = std::max(cell.x - 1, 0); x <= std::min(cell.x + 1, static_cast<int>(GROUND_CELLS) - 1); ++x)
                {
                    double &smallest = shifts[static_cast<size_t>(y) * GROUND_CELLS + static_cast<size_t>(x)];
                    smallest = std::min(smallest, differences[i] - gap);
                }
            }
        }
    }

    double MapGround::getHeight(const MapTile &tile, double u, double v, const glm::dvec3 &position) const
    {
        const MapHeights *heights = hasHills() ? findHeights(tile) : nullptr;
        if (heights == nullptr)
            return flatHeight;
        const glm::dvec2 at = toCells(position);
        const glm::dvec2 low = glm::floor(at);
        const glm::dvec2 part = at - low;
        double moved = 0.0;
        for (int i = 0; i < 4; ++i)
        {
            const glm::dvec2 cell = low + glm::dvec2(i & 1, i >> 1);
            const bool inside = cell.x >= 0.0 && cell.y >= 0.0 && cell.x < GROUND_CELLS && cell.y < GROUND_CELLS;
            const double weight = ((i & 1) != 0 ? part.x : 1.0 - part.x) * ((i >> 1) != 0 ? part.y : 1.0 - part.y);
            moved += weight * (inside ? shifts[static_cast<size_t>(cell.y) * GROUND_CELLS + static_cast<size_t>(cell.x)] : shift);
        }
        return sampleHeight(*heights, tile, u, v) / system.heightUnit + moved;
    }

    double MapGround::getSpacing(const MapTile &tile) const
    {
        const MapHeights *heights = hasHills() ? findHeights(tile) : nullptr;
        if (heights == nullptr)
            return 0.0;
        const double latitude = fromMap(glm::dvec2(0.0, tile.y + 0.5) / static_cast<double>(1u << tile.level)).y;
        return getMapTileSize(heights->tile.level, latitude) / heights->side;
    }

    const std::string &MapGround::getProblem() const
    {
        return problem;
    }

    // The ones that no tile needed for the longest time, never the first: every place has heights.
    void MapGround::forgetOldHeights()
    {
        uint64_t bytes = 0;
        auto oldest = entries.end();
        for (auto it = entries.begin(); it != entries.end(); ++it)
        {
            bytes += it->second.heights.metres.size() * sizeof(float);
            const bool isFirst = std::any_of(first.begin(), first.end(), [it](const MapTile &tile)
                                             { return getTileKey(tile) == it->first; });
            if (!isFirst && !it->second.pending && it->second.lastUse + 60 < updates && (oldest == entries.end() || it->second.lastUse < oldest->second.lastUse))
                oldest = it;
        }
        if (bytes > MEMORY_BUDGET && oldest != entries.end())
            entries.erase(oldest);
    }
}
