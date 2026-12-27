#include "mapTiles.h"
#include "httpFile.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <numbers>
#include <string_view>

namespace viewer
{
    namespace
    {
        constexpr double PI = std::numbers::pi;
        constexpr double EQUATOR_METRES = 2.0 * PI * 6378137.0;
        constexpr int64_t WEEK = 7ll * 24 * 3600;
        // An answer that says it is good for years is asked for again all the same.
        constexpr int64_t LONGEST = 30ll * 24 * 3600;
        constexpr uint32_t MAX_IMAGE_SIDE = 1024; // services draw 256, or 512 for fine screens
        // An image's last bytes mark its end. Some programs write a little more after them.
        constexpr size_t END_BYTES = 64;
        constexpr int64_t FIRST_PAUSE = 15;
        constexpr int64_t LONGEST_PAUSE = 600;
        constexpr uint32_t FAILURES_TO_PAUSE = 3;
        constexpr int64_t LONGEST_ASKED_PAUSE = 24ll * 3600;
    }

    namespace
    {
        void replaceAll(std::string &text, const char *what, const std::string &with)
        {
            for (size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + with.size()))
                text.replace(at, std::strlen(what), with);
        }

        uint32_t readBigEndian(const char *bytes, size_t count)
        {
            uint32_t value = 0;
            for (size_t i = 0; i < count; ++i)
                value = value << 8 | static_cast<unsigned char>(bytes[i]);
            return value;
        }

        // Zero when the file does not say.
        glm::uvec2 readPngSize(const std::string_view &file)
        {
            if (file.size() < 24 || file.substr(12, 4) != "IHDR")
                return {0, 0};
            return {readBigEndian(&file[16], 4), readBigEndian(&file[20], 4)};
        }

        glm::uvec2 readJpegSize(const std::string_view &file)
        {
            // Parts of a marker, FF and its kind, and a length. The frame's, C0 to CF without three others, has the size.
            for (size_t at = 2; at + 9 <= file.size() && file[at] == '\xFF';)
            {
                const uint32_t kind = readBigEndian(&file[at + 1], 1);
                if (kind == 0xFF) // a filler
                {
                    ++at;
                    continue;
                }
                if (kind >= 0xC0 && kind <= 0xCF && kind != 0xC4 && kind != 0xC8 && kind != 0xCC)
                    return {readBigEndian(&file[at + 7], 2), readBigEndian(&file[at + 5], 2)};
                at += 2 + readBigEndian(&file[at + 2], 2);
            }
            return {0, 0};
        }
    }

    uint64_t getTileKey(const MapTile &tile)
    {
        return static_cast<uint64_t>(tile.level) << 58 | static_cast<uint64_t>(tile.x) << 29 | tile.y;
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

    std::vector<MapTile> findTilesAround(const glm::dvec2 &earth, double reach, uint32_t maxLevel)
    {
        uint32_t level = 1;
        while (level < maxLevel && getMapTileSize(level + 1, earth.y) >= 2.0 * reach)
            ++level;
        const uint32_t count = 1u << level;
        const glm::dvec2 position = toMap(earth) * static_cast<double>(count) - 0.5;
        const auto x = static_cast<int64_t>(std::floor(position.x));
        const auto y = std::clamp<int64_t>(static_cast<int64_t>(std::floor(position.y)), 0, count - 2);
        std::vector<MapTile> tiles;
        for (int64_t i = 0; i < 4; ++i)
            tiles.push_back({.level = level, .x = static_cast<uint32_t>(x + (i & 1) + count) % count, .y = static_cast<uint32_t>(y + (i >> 1))});
        return tiles;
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

    int64_t getFreshSeconds(const std::string &cacheControl, const std::string &age)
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
        // A server between has kept it for some of that time.
        const int64_t used = std::clamp<int64_t>(std::strtoll(age.c_str(), nullptr, 10), 0, LONGEST);
        const int64_t whole = std::clamp<int64_t>(std::strtoll(text.c_str() + at + std::strlen("max-age="), nullptr, 10), 0, 2 * LONGEST);
        return std::clamp<int64_t>(whole - used, 0, LONGEST);
    }

    std::string findImageFault(const char *bytes, size_t size, uint32_t &side)
    {
        const std::string_view file(bytes, size);
        const bool isPng = file.starts_with("\x89PNG\r\n\x1A\n");
        if (!isPng && !file.starts_with("\xFF\xD8\xFF"))
            return "the server's answer is not a PNG or JPEG image";
        const glm::uvec2 sides = isPng ? readPngSize(file) : readJpegSize(file);
        const std::string_view end = file.substr(size - std::min(size, END_BYTES));
        if (sides.x == 0 || sides.y == 0 || end.find(isPng ? "IEND" : "\xFF\xD9") == std::string_view::npos)
            return "the server's image is damaged";
        side = std::max(sides.x, sides.y);
        return side > MAX_IMAGE_SIDE ? "the server's image is too large" : "";
    }

    void ServicePause::extend(Wait &wait, Time now, int64_t atLeast)
    {
        // The requests that were on their way together fail together: once.
        wait.rounds += now >= wait.until ? 1 : 0;
        const int64_t own = std::min(FIRST_PAUSE << std::min(wait.rounds - 1, 10u), LONGEST_PAUSE);
        wait.until = std::max(wait.until, now + std::chrono::seconds(std::max(own, std::min(atLeast, LONGEST_ASKED_PAUSE))));
    }

    void ServicePause::fail(Time now, const MapTile &tile, MapFailure failure, int64_t retryAfter, const std::string &newError)
    {
        error = newError;
        extend(tiles[getTileKey(tile)], now, 0);
        if (failure == MapFailure::TILE_ONLY)
            return;
        ++failures;
        const bool asks = failure == MapFailure::BUSY || retryAfter > 0;
        if (!asks && failures < FAILURES_TO_PAUSE)
            return;
        asked = asks || (asked && now < service.until);
        extend(service, now, retryAfter);
    }

    void ServicePause::succeed(Time now, const MapTile &tile)
    {
        tiles.erase(getTileKey(tile));
        failures = 0;
        service.rounds = 0;
        if (!asked || now >= service.until)
            service.until = {};
    }

    double ServicePause::getSecondsLeft(Time now, const MapTile &tile) const
    {
        const auto it = tiles.find(getTileKey(tile));
        const Time until = it == tiles.end() ? service.until : std::max(service.until, it->second.until);
        return std::max(0.0, std::chrono::duration<double>(until - now).count());
    }

    const std::string &ServicePause::getError() const
    {
        return error;
    }
}
