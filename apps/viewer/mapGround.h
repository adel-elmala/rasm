// clang-format off
#pragma once

#include "mapHeights.h"
#include "mapImages.h"
#include "scan.h"

#include "glm/glm.hpp"

#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace viewer
{

    // How high the map lies: on the ground's heights from a service, moved to fit the scan, whose heights can count from
    // another zero and are never exactly the service's. Without a service, or while it is away, a flat sheet just below the scan.
    class MapGround
    {
    public:
        // around: the map's coarsest tiles. An empty address is no service. The scan is not kept.
                                            MapGround(const ScanFacts& scan, const CoordinateSystem& system, const std::vector<MapTile>& around, const std::string& address, ServicePause& pause);
        // Once a frame. True when the sheet became another one: all that was made on it is old.
        bool                                update();
        // Whether the map can be made: false for the first seconds, while the heights around the scan are on their way.
        bool                                isSettled() const;
        // It has the heights around the scan, or will not get them.
        bool                                isComplete() const;
        // Not the flat sheet.
        bool                                hasHills() const;
        // Asks for the heights of a tile of the map, again when they failed. True once they are there, or failed.
        bool                                request(const MapTile& tile);
        // Whether getHeight reads the best heights that the service has for the tile: no finer ones may still come.
        bool                                isFinest(const MapTile& tile) const;
        // The height at a place of the tile (sampleHeight), as toEarth's: from the finest heights that are there. position
        // is that place in the scan's coordinates, at any height.
        double                              getHeight(const MapTile& tile, double u, double v, const glm::dvec3& position) const;
        // How far apart the heights are that getHeight reads there, in metres: 0 on the flat sheet.
        double                              getSpacing(const MapTile& tile) const;
        // Why there are no hills, a part of a sentence. Empty while there is no problem.
        const std::string&                  getProblem() const;

    private:
        struct Entry
        {
            MapHeights                      heights;                        // empty until they come, and when they failed
            bool                            pending         = true;
            bool                            lasting         = false;        // no use to ask again
            bool                            missing         = false;        // the service seems to have no heights for this tile
            uint32_t                        failures        = 0;
            std::chrono::steady_clock::time_point retryAt   = {};
            uint32_t                        lastUse         = 0;
        };

        bool                                requestHeights(const MapTile& tile);
        const MapHeights*                   findHeights(const MapTile& tile) const;
        glm::dvec2                          toCells(const glm::dvec3& position) const;
        glm::ivec2                          findCell(const glm::dvec3& position) const;
        void                                chooseFirst(const std::vector<MapTile>& around, double reach);
        void                                fit();
        void                                forgetOldHeights();

        CoordinateSystem                    system;
        glm::dvec3                          center;                         // the scan's
        glm::dvec3                          east;
        glm::dvec3                          north;
        double                              cellSize        = 1.0;
        std::vector<glm::dvec3>             lowPoints;                      // of the scan, in its coordinates
        double                              flatHeight      = 0.0;
        double                              gap             = 0.0;          // left between the scan and the sheet
        std::vector<MapTile>                first;                          // the tiles of heights that the fit needs, and coarse ones that stand in everywhere
        std::unordered_map<uint64_t, Entry> entries;                        // by getTileKey
        std::vector<double>                 shifts;                         // what the service's heights are moved by, in cells over the scan. Empty without hills
        double                              shift           = 0.0;          // everywhere else
        std::vector<MapImage>               arrived;                        // not read yet
        std::vector<MapImage>               ready;
        uint32_t                            updates         = 0;
        bool                                active          = false;        // there is a service, and it has these places
        bool                                settled         = false;
        std::chrono::steady_clock::time_point start         = std::chrono::steady_clock::now();
        std::string                         problem;
        std::unique_ptr<MapImages>          images;
    };

}
// clang-format on
