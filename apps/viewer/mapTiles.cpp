#include "mapTiles.h"
#include "httpFile.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <numbers>

namespace viewer
{
    namespace
    {
        constexpr double PI = std::numbers::pi;
        constexpr double EQUATOR_METRES = 2.0 * PI * 6378137.0;
        constexpr int64_t WEEK = 7ll * 24 * 3600;
        // An answer that says it is good for years is asked for again all the same.
        constexpr int64_t LONGEST = 30ll * 24 * 3600;
    }

    namespace
    {
        void replaceAll(std::string &text, const char *what, const std::string &with)
        {
            for (size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + with.size()))
                text.replace(at, std::strlen(what), with);
        }
    }

    glm::dvec2 toMap(const glm::dvec2 &earth)
    {
        const double latitude = std::clamp(earth.y, -MAX_MAP_LATITUDE, MAX_MAP_LATITUDE);
        return {0.5 + earth.x / (2.0 * PI), 0.5 - std::asinh(std::tan(latitude)) / (2.0 * PI)};
    }

    glm::dvec2 fromMap(const glm::dvec2 &position)
    {
        return {2.0 * PI * (position.x - 0.5), std::atan(std::sinh(2.0 * PI * (0.5 - position.y)))};
    }

    double getMapTileSize(uint32_t level, double latitude)
    {
        return EQUATOR_METRES * std::cos(latitude) / static_cast<double>(1u << level);
    }

    bool isMapAddress(const std::string &address)
    {
        return isWebAddress(address) && !getServerName(address).empty() && address.find("{z}") != std::string::npos && address.find("{x}") != std::string::npos &&
               address.find("{y}") != std::string::npos;
    }

    std::string getTileAddress(const std::string &address, const MapTile &tile)
    {
        std::string url = address;
        replaceAll(url, "{z}", std::to_string(tile.level));
        replaceAll(url, "{x}", std::to_string(tile.x));
        replaceAll(url, "{y}", std::to_string(tile.y));
        return url;
    }

    std::string getServerName(const std::string &address)
    {
        const size_t scheme = address.find("://");
        const size_t begin = scheme == std::string::npos ? 0 : scheme + 3;
        std::string server = address.substr(begin, address.find_first_of("/?#", begin) - begin);
        // user:password@server
        const size_t at = server.find_last_of('@');
        return at == std::string::npos ? server : server.substr(at + 1);
    }

    int64_t getFreshSeconds(const std::string &cacheControl)
    {
        std::string text = cacheControl;
        std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c)
                       { return static_cast<char>(std::tolower(c)); });
        if (text.find("no-cache") != std::string::npos || text.find("no-store") != std::string::npos)
            return 0;
        // Not s-maxage, which is for the servers between.
        size_t at = text.find("max-age=");
        while (at != std::string::npos && at > 0 && std::strchr(" ,\t", text[at - 1]) == nullptr)
            at = text.find("max-age=", at + 1);
        if (at == std::string::npos)
            return WEEK;
        return std::clamp<int64_t>(std::strtoll(text.c_str() + at + std::strlen("max-age="), nullptr, 10), 0, LONGEST);
    }

    bool isMapImage(const char *bytes, size_t size)
    {
        return size > 8 && (std::memcmp(bytes, "\x89PNG\r\n\x1A\n", 8) == 0 || std::memcmp(bytes, "\xFF\xD8\xFF", 3) == 0);
    }
}
