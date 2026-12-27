// clang-format off
#pragma once

#include "glm/glm.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace viewer
{

    // The tiles that map services serve: level 0 is the whole world as one square image, in the Web Mercator projection,
    // and each level cuts every tile into four. x counts from 180 degrees west, y from the north.
    struct MapTile
    {
        uint32_t                            level           = 0;
        uint32_t                            x               = 0;
        uint32_t                            y               = 0;
    };

    constexpr uint32_t                      MAX_MAP_LEVEL   = 19;           // OpenStreetMap's
    constexpr uint32_t                      MAP_TILE_PIXELS = 256;
    constexpr double                        MAX_MAP_LATITUDE = 1.4844222297453324; // in radians: the square's top and bottom, 85.05 degrees

    uint64_t                                getTileKey(const MapTile& tile);

    // A position on the whole map, both from 0 to 1, of a longitude and latitude in radians, and back.
    glm::dvec2                              toMap(const glm::dvec2& earth);
    glm::dvec2                              fromMap(const glm::dvec2& position);
    // How many metres on the ground a tile of this level is wide, at a latitude in radians.
    double                                  getMapTileSize(uint32_t level, double latitude);
    // The four tiles around a place that reach at least this many metres from it, as fine as they can be up to a level.
    std::vector<MapTile>                    findTilesAround(const glm::dvec2& earth, double reach, uint32_t maxLevel);

    // Whether the address is a web address with {z}, {x} and {y} in it, and names a server.
    bool                                    isMapAddress(const std::string& address);
    std::string                             getTileAddress(const std::string& address, const MapTile& tile);
    // The server's name, without a key that the rest of the address can hold.
    std::string                             getServerName(const std::string& address);
    // How many seconds an answer with these Cache-Control and Age headers may still be used for: a week when they do not say.
    int64_t                                 getFreshSeconds(const std::string& cacheControl, const std::string& age);
    // Why a server's answer is no image that the viewer can use, a part of a sentence. Empty when it is one: a whole PNG or
    // JPEG of at most 1024 x 1024 pixels, so a small file cannot fill the memory. side is then its larger one.
    std::string                             findImageFault(const char* bytes, size_t size, uint32_t& side);

    enum class MapFailure
    {
        BUSY,                                                               // the server asked for fewer requests
        AWAY,                                                               // it did not answer, or had an error of its own
        TILE_ONLY,                                                          // says nothing about the other tiles
    };

    // When a map service may be asked again. A tile that failed waits 15 seconds, then twice as long each time, at most 10
    // minutes. The whole service waits as long when it is busy or named a time itself, and after three failures in a row.
    class ServicePause
    {
    public:
        using Time = std::chrono::steady_clock::time_point;

        // retryAfter: the seconds that the server named, 0 for none.
        void                                fail(Time now, const MapTile& tile, MapFailure failure, int64_t retryAfter, const std::string& error);
        // An answer that was still on its way ends the pause, unless the server asked for it.
        void                                succeed(Time now, const MapTile& tile);
        // How many seconds the tile may not be asked for, 0 when it may.
        double                              getSecondsLeft(Time now, const MapTile& tile) const;
        // Of the last failure.
        const std::string&                  getError() const;

    private:
        struct Wait
        {
            Time                            until           = {};
            uint32_t                        rounds          = 0;            // in a row
        };

        static void                         extend(Wait& wait, Time now, int64_t atLeast);

        Wait                                service;
        std::unordered_map<uint64_t, Wait>  tiles;                          // that failed, by getTileKey
        uint32_t                            failures        = 0;            // in a row
        bool                                asked           = false;        // the server asked for the pause
        std::string                         error;
    };

}
// clang-format on
