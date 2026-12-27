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
        // The fit's heights are finer than the coarsest that would do, or the ones that are drawn later lie elsewhere.
        constexpr uint32_t FIT_LEVELS = 2;
        // A tile that failed so often while others came may never come: the fit takes a coarser one.
        constexpr uint32_t MAX_FAILURES = 2;
        constexpr uint32_t FRAMED_CELLS = GROUND_CELLS + 2; // the scan's cells with an empty row on each side
        // A slow service does not hold the map back for longer: it is flat until the heights come.
        constexpr std::chrono::seconds LONGEST_WAIT(5);
    }

    namespace
    {
        // The value that half of them lie under.
        double getMedian(std::vector<double> values)
        {
            const auto middle = values.begin() + static_cast<ptrdiff_t>(values.size() / 2);
            std::nth_element(values.begin(), middle, values.end());
            return *middle;
        }

        MapTile findTile(const glm::dvec2 &earth, uint32_t level)
        {
            const double count = static_cast<double>(1u << level);
            const glm::dvec2 place = glm::clamp(toMap(earth) * count, 0.0, count - 1e-3);
            return {.level = level, .x = static_cast<uint32_t>(place.x), .y = static_cast<uint32_t>(place.y)};
        }

        // The empty cells around the scan, without the holes in it: a wet or dark roof gives no points either.
        std::vector<bool> findOutside(const std::vector<bool> &filled)
        {
            std::vector<bool> outside(filled.size());
            std::vector<size_t> open = {0};
            outside[0] = true;
            while (!open.empty())
            {
                const size_t place = open.back();
                open.pop_back();
                const size_t x = place % FRAMED_CELLS;
                const size_t y = place / FRAMED_CELLS;
                const size_t next[4] = {x > 0 ? place - 1 : place, x + 1 < FRAMED_CELLS ? place + 1 : place, y > 0 ? place - FRAMED_CELLS : place, y + 1 < FRAMED_CELLS ? place + FRAMED_CELLS : place};
                for (const size_t neighbour : next)
                {
                    if (filled[neighbour] || outside[neighbour])
                        continue;
                    outside[neighbour] = true;
                    open.push_back(neighbour);
                }
            }
            return outside;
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
        chooseFirst(around, scan.groundReach * system.unit);
    }

    void MapGround::chooseFirst(const std::vector<MapTile> &around, double reach)
    {
        for (const MapTile &tile : around)
            first.push_back(getHeightTile(tile));
        const glm::dvec3 earth = toEarth(system, center);
        // Web Mercator's metres are longer than the ground's away from the equator.
        if (system.projection == Projection::WEB_MERCATOR)
            reach *= std::cos(earth.y);
        const uint32_t level = std::min(findTilesAround(earth, reach, MAX_HEIGHT_LEVEL)[0].level + FIT_LEVELS, MAX_HEIGHT_LEVEL);
        for (const glm::dvec3 &point : lowPoints)
            first.push_back(findTile(toEarth(system, point), level));
        std::sort(first.begin(), first.end(), [](const MapTile &a, const MapTile &b)
                  { return getTileKey(a) < getTileKey(b); });
        first.erase(std::unique(first.begin(), first.end(), [](const MapTile &a, const MapTile &b)
                                { return getTileKey(a) == getTileKey(b); }),
                    first.end());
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
            else if (!hasHills() || !(image.lasting || image.tileOnly))
                problem = image.error.empty() ? "the server's images are not heights in the Terrarium format" : image.error;
            entry.lasting = entry.lasting || (read && entry.heights.metres.empty());
            entry.tileOnly = image.tileOnly;
            entry.failures += entry.heights.metres.empty() ? 1 : 0;
        }
        forgetOldHeights();
        if (hasHills())
            return false;

        bool answered = true;
        bool complete = true;
        const bool works = std::any_of(entries.begin(), entries.end(), [](const auto &entry)
                                       { return !entry.second.heights.metres.empty(); });
        for (MapTile &tile : first)
        {
            answered = requestHeights(tile) && answered;
            const Entry &entry = entries[getTileKey(tile)];
            complete = complete && !entry.heights.metres.empty();
            // The service may have only coarser ones. One that is busy or away is asked again instead.
            if (!entry.heights.metres.empty() || !(entry.lasting || (works && (entry.tileOnly || entry.failures >= MAX_FAILURES))))
                continue;
            if (tile.level > 0)
            {
                tile = {.level = tile.level - 1, .x = tile.x / 2, .y = tile.y / 2};
                answered = false;
            }
            else if (entry.lasting)
                active = false;
        }
        if (complete)
        {
            fit();
            problem.clear();
        }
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

    bool MapGround::isFinest(const MapTile &tile) const
    {
        if (!hasHills())
            return true;
        const auto it = entries.find(getTileKey(getHeightTile(tile)));
        return it != entries.end() && (it->second.lasting || !it->second.heights.metres.empty());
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
            entry.tileOnly = false;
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

    glm::ivec2 MapGround::findCell(const glm::dvec3 &position) const
    {
        return glm::clamp(glm::ivec2(glm::round(toCells(position))), 0, static_cast<int>(GROUND_CELLS) - 1);
    }

    // Moves the service's heights onto the scan's low points: by one shift around the scan, and over it by the smallest one of
    // each cell and its neighbours, which keeps the sheet under the scan.
    void MapGround::fit()
    {
        std::vector<double> differences;
        for (const glm::dvec3 &point : lowPoints)
        {
            const glm::dvec3 earth = toEarth(system, point);
            const glm::dvec2 place = toMap(earth) * static_cast<double>(1u << MAX_MAP_LEVEL);
            const MapTile tile = findTile(earth, MAX_MAP_LEVEL);
            const MapHeights *heights = findHeights(tile);
            const double ground = heights != nullptr ? sampleHeight(*heights, tile, place.x - tile.x, place.y - tile.y) : 0.0;
            differences.push_back(earth.z - ground / system.heightUnit);
        }
        // The map shows from the scan's border on. Inside it, most low points can lie on a roof or in a pit.
        std::vector<bool> filled(static_cast<size_t>(FRAMED_CELLS) * FRAMED_CELLS);
        std::vector<size_t> places;
        for (const glm::dvec3 &point : lowPoints)
        {
            const glm::ivec2 cell = findCell(point);
            places.push_back(static_cast<size_t>(cell.y + 1) * FRAMED_CELLS + static_cast<size_t>(cell.x + 1));
            filled[places.back()] = true;
        }
        const std::vector<bool> outside = findOutside(filled);
        std::vector<double> border;
        for (size_t i = 0; i < places.size(); ++i)
        {
            const size_t place = places[i];
            if (outside[place - 1] || outside[place + 1] || outside[place - FRAMED_CELLS] || outside[place + FRAMED_CELLS])
                border.push_back(differences[i]);
        }
        shift = getMedian(border) - gap;
        shifts.assign(static_cast<size_t>(GROUND_CELLS) * GROUND_CELLS, shift);
        for (size_t i = 0; i < lowPoints.size(); ++i)
        {
            const glm::ivec2 cell = findCell(lowPoints[i]);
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
