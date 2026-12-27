// clang-format off
#pragma once

#include "glm/glm.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>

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

    // A position on the whole map, both from 0 to 1, of a longitude and latitude in radians, and back.
    glm::dvec2                              toMap(const glm::dvec2& earth);
    glm::dvec2                              fromMap(const glm::dvec2& position);
    // How many metres on the ground a tile of this level is wide, at a latitude in radians.
    double                                  getMapTileSize(uint32_t level, double latitude);

    // Whether the address is a web address with {z}, {x} and {y} in it, and names a server.
    bool                                    isMapAddress(const std::string& address);
    std::string                             getTileAddress(const std::string& address, const MapTile& tile);
    // The server's name, without a key that the rest of the address can hold.
    std::string                             getServerName(const std::string& address);
    // How many seconds an answer with these Cache-Control and Age headers may still be used for: a week when they do not say.
    int64_t                                 getFreshSeconds(const std::string& cacheControl, const std::string& age);
    // Why a server's answer is no image that the viewer can use, a part of a sentence. Empty when it is one: a whole PNG or
    // JPEG of at most 1024 x 1024 pixels, so a small file cannot fill the memory.
    std::string                             findImageFault(const char* bytes, size_t size);

    // When a service that failed may be asked again: after 15 seconds, then twice as long each time, at most 10 minutes, or
    // as long as it said.
    class ServicePause
    {
    public:
        using Time = std::chrono::steady_clock::time_point;

        // busy: the server itself asked for fewer requests. retryAfter: the seconds it named, 0 for none.
        void                                fail(Time now, bool busy, int64_t retryAfter);
        // An answer that was still on its way ends the pause, unless the server asked for it.
        void                                succeed(Time now);
        // How many seconds nothing may be asked for, 0 when it may.
        double                              getSecondsLeft(Time now) const;

    private:
        Time                                until           = {};
        uint32_t                            failures        = 0;            // in a row
        bool                                asked           = false;        // for by the server
    };

}
// clang-format on
