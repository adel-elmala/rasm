#include "viewer/mapTiles.h"

#include "doctest/doctest.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <string>

namespace
{
    // In degrees, and PROJ's (9.8.1) EPSG:3857 as a part of the map's square.
    void checkPosition(double longitude, double latitude, double x, double y)
    {
        CAPTURE(longitude);
        const glm::dvec2 position = viewer::toMap(glm::radians(glm::dvec2(longitude, latitude)));
        CHECK(std::abs(position.x - x) < 1e-12);
        CHECK(std::abs(position.y - y) < 1e-12);
        const glm::dvec2 earth = glm::degrees(viewer::fromMap(position));
        CHECK(std::abs(earth.x - longitude) < 1e-10);
        CHECK(std::abs(earth.y - latitude) < 1e-10);
    }

    std::string toBigEndian(uint32_t value, int count)
    {
        std::string bytes;
        for (int i = count - 1; i >= 0; --i)
            bytes += static_cast<char>(value >> (8 * i) & 255);
        return bytes;
    }

    // Their first and last parts, with nothing in between.
    std::string makePng(uint32_t width, uint32_t height)
    {
        return "\x89PNG\r\n\x1A\n" + toBigEndian(13, 4) + "IHDR" + toBigEndian(width, 4) + toBigEndian(height, 4) + std::string("\x08\x02\0\0\0crc_", 9) + toBigEndian(0, 4) + "IEND\xAE\x42\x60\x82";
    }

    std::string makeJpeg(uint32_t width, uint32_t height)
    {
        const std::string comment = "\xFF\xFE" + toBigEndian(6, 2) + "text";
        const std::string frame = "\xFF\xC2" + toBigEndian(11, 2) + "\x08" + toBigEndian(height, 2) + toBigEndian(width, 2) + std::string("\x01\x01\x11\0", 4);
        return "\xFF\xD8" + comment + frame + "\xFF\xD9";
    }

    std::string findFault(const std::string &file)
    {
        uint32_t side = 0;
        return viewer::findImageFault(file.data(), file.size(), side);
    }
}

TEST_CASE("Four tiles around a place reach as far as was asked, also over 180 degrees")
{
    const glm::dvec2 paris = glm::radians(glm::dvec2(2.29, 48.86));
    const std::vector<viewer::MapTile> tiles = viewer::findTilesAround(paris, 1000.0, 19);
    REQUIRE(tiles.size() == 4);
    const double size = viewer::getMapTileSize(tiles[0].level, paris.y);
    CHECK(size >= 2000.0);
    CHECK(size < 4000.0);
    const glm::dvec2 inside = viewer::toMap(paris) * static_cast<double>(1u << tiles[0].level) - glm::dvec2(tiles[0].x, tiles[0].y);
    CHECK(inside.x >= 0.5);
    CHECK(inside.x <= 1.5);
    CHECK(inside.y >= 0.5);
    CHECK(inside.y <= 1.5);
    CHECK(tiles[3].x == tiles[0].x + 1);
    CHECK(tiles[3].y == tiles[0].y + 1);
    CHECK(viewer::findTilesAround(paris, 1.0, 12)[0].level == 12);

    const std::vector<viewer::MapTile> wrapped = viewer::findTilesAround(glm::radians(glm::dvec2(179.9999, -17.0)), 1000.0, 19);
    CHECK(wrapped[0].x == (1u << wrapped[0].level) - 1);
    CHECK(wrapped[1].x == 0);
}

TEST_CASE("A longitude and latitude are where Web Mercator has them")
{
    checkPosition(2.2945, 48.8584, 0.5063736111111111, 0.34402080352148523);
    checkPosition(-123.06873, 44.05625, 0.15814241666666673, 0.3634023992133067);
    checkPosition(151.2153, -33.8568, 0.9200425, 0.6000521089156668);
    checkPosition(0.0, 0.0, 0.5, 0.5);
}

TEST_CASE("The map ends in a square before the poles")
{
    CHECK(std::abs(viewer::toMap({0.0, viewer::MAX_MAP_LATITUDE}).y) < 1e-12);
    CHECK(std::abs(viewer::toMap({0.0, glm::radians(-90.0)}).y - 1.0) < 1e-12);
    CHECK(viewer::getMapTileSize(0, 0.0) == doctest::Approx(40075016.68557849));
    CHECK(viewer::getMapTileSize(1, glm::radians(60.0)) == doctest::Approx(40075016.68557849 / 4.0));
}

TEST_CASE("A tile's address has its numbers in the places the service names")
{
    CHECK(viewer::getTileAddress("https://a.example/{z}/{x}/{y}.png?key=1", {.level = 17, .x = 66371, .y = 45097}) == "https://a.example/17/66371/45097.png?key=1");
    CHECK(viewer::getTileAddress("https://a.example/{z}/{y}/{x}?again={z}", {.level = 3, .x = 1, .y = 2}) == "https://a.example/3/2/1?again=3");
    CHECK(viewer::isMapAddress("https://a.example/{z}/{x}/{y}.png"));
    CHECK(viewer::isMapAddress("HTTP://a.example/{z}/{x}/{y}"));
    CHECK_FALSE(viewer::isMapAddress("https://a.example/{z}/{x}.png"));
    CHECK_FALSE(viewer::isMapAddress("a.example/{z}/{x}/{y}.png"));
    CHECK_FALSE(viewer::isMapAddress("file:///tiles/{z}/{x}/{y}.png"));
    CHECK_FALSE(viewer::isMapAddress("https:///{z}/{x}/{y}.png"));
    CHECK_FALSE(viewer::isMapAddress(""));
}

TEST_CASE("The server's name is shown without what the address can hold in secret")
{
    CHECK(viewer::getServerName("https://tiles.example/{z}/{x}/{y}.png?key=secret") == "tiles.example");
    CHECK(viewer::getServerName("https://user:secret@tiles.example:8080/{z}") == "tiles.example:8080");
    CHECK(viewer::getServerName("https://tiles.example?key=secret@x") == "tiles.example");
}

TEST_CASE("An image is used for as long as its server says, a week when it does not")
{
    constexpr int64_t DAY = 24 * 3600;
    CHECK(viewer::getFreshSeconds("", "") == 7 * DAY);
    CHECK(viewer::getFreshSeconds("public", "") == 7 * DAY);
    CHECK(viewer::getFreshSeconds("max-age=100, stale-while-revalidate=604800", "") == 100);
    CHECK(viewer::getFreshSeconds("Public, Max-Age=200", "") == 200);
    CHECK(viewer::getFreshSeconds("s-maxage=5,max-age=300", "") == 300);
    CHECK(viewer::getFreshSeconds("s-maxage=5", "") == 7 * DAY);
    CHECK(viewer::getFreshSeconds("no-cache, max-age=300", "") == 0);
    CHECK(viewer::getFreshSeconds("no-store", "") == 0);
    CHECK(viewer::getFreshSeconds("max-age=-1", "") == 0);
    CHECK(viewer::getFreshSeconds("max-age=99999999999999999999", "") == 30 * DAY);
}

TEST_CASE("The time that a server between kept an image counts")
{
    CHECK(viewer::getFreshSeconds("max-age=300", "100") == 200);
    CHECK(viewer::getFreshSeconds("max-age=300", "400") == 0);
    CHECK(viewer::getFreshSeconds("max-age=300", "-5") == 300);
}

TEST_CASE("Only a whole PNG or JPEG of a usual size is a map's image")
{
    CHECK(findFault(makePng(256, 256)).empty());
    CHECK(findFault(makePng(1024, 1024)).empty());
    CHECK(findFault(makeJpeg(512, 256)).empty());
    CHECK(findFault(makePng(8192, 16)) == "the server's image is too large");
    CHECK(findFault(makePng(16, 0x01000010)) == "the server's image is too large");
    CHECK(findFault(makeJpeg(16, 1025)) == "the server's image is too large");
    CHECK(findFault(makePng(0, 256)) == "the server's image is damaged");
    for (const std::string &whole : {makePng(256, 256), makeJpeg(256, 256)})
    {
        for (size_t size = 8; size + 6 < whole.size(); ++size)
            CHECK(findFault(whole.substr(0, size)) == "the server's image is damaged");
    }
    CHECK(findFault("<!DOCTYPE html>") == "the server's answer is not a PNG or JPEG image");
    CHECK(findFault("") == "the server's answer is not a PNG or JPEG image");
}

TEST_CASE("An image's larger side is known")
{
    uint32_t side = 0;
    CHECK(viewer::findImageFault(makePng(512, 256).data(), makePng(512, 256).size(), side).empty());
    CHECK(side == 512);
    CHECK(viewer::findImageFault(makeJpeg(256, 1024).data(), makeJpeg(256, 1024).size(), side).empty());
    CHECK(side == 1024);
}

TEST_CASE("A service that is away is asked again later and later")
{
    const viewer::ServicePause::Time start = std::chrono::steady_clock::now();
    const std::chrono::seconds second(1);
    const viewer::MapTile other = {.level = 9};
    viewer::ServicePause pause;
    CHECK(pause.getSecondsLeft(start, other) == 0.0);
    for (uint32_t i = 0; i < 6; ++i) // on their way at the same time
        pause.fail(start, {.level = 1, .x = i}, viewer::MapFailure::AWAY, 0, "away");
    CHECK(pause.getError() == "away");
    CHECK(pause.getSecondsLeft(start, other) == doctest::Approx(15.0));
    CHECK(pause.getSecondsLeft(start + 15 * second, other) == 0.0);
    pause.fail(start + 20 * second, {.level = 2}, viewer::MapFailure::AWAY, 0, "away");
    CHECK(pause.getSecondsLeft(start + 20 * second, other) == doctest::Approx(30.0));
    for (int i = 1; i < 40; ++i)
        pause.fail(start + i * 1000 * second, {.level = 2}, viewer::MapFailure::AWAY, 0, "away");
    CHECK(pause.getSecondsLeft(start + 39000 * second, other) == doctest::Approx(600.0));
    pause.succeed(start + 39001 * second, {.level = 1});
    CHECK(pause.getSecondsLeft(start + 39001 * second, other) == 0.0);
}

TEST_CASE("One tile that always fails does not hold the others")
{
    const viewer::ServicePause::Time start = std::chrono::steady_clock::now();
    const std::chrono::seconds second(1);
    const viewer::MapTile bad = {.level = 7};
    const viewer::MapTile good = {.level = 8};
    viewer::ServicePause pause;
    for (int i = 0; i < 4; ++i)
    {
        const viewer::ServicePause::Time now = start + i * 1000 * second;
        pause.fail(now, bad, viewer::MapFailure::AWAY, 0, "error");
        CHECK(pause.getSecondsLeft(now, bad) == doctest::Approx(15.0 * (1 << i)));
        CHECK(pause.getSecondsLeft(now, good) == 0.0);
        pause.succeed(now, good);
    }
    pause.succeed(start + 9000 * second, bad);
    pause.fail(start + 9001 * second, bad, viewer::MapFailure::AWAY, 0, "error");
    CHECK(pause.getSecondsLeft(start + 9001 * second, bad) == doctest::Approx(15.0));
    for (uint32_t i = 0; i < 9; ++i)
        pause.fail(start + 9002 * second, {.level = 9, .x = i}, viewer::MapFailure::TILE_ONLY, 0, "error");
    CHECK(pause.getSecondsLeft(start + 9002 * second, good) == 0.0);
}

TEST_CASE("A pause that the server asked for lasts, whatever else arrives")
{
    const viewer::ServicePause::Time start = std::chrono::steady_clock::now();
    const std::chrono::seconds second(1);
    const viewer::MapTile other = {.level = 9};
    viewer::ServicePause pause;
    pause.fail(start, {.level = 1}, viewer::MapFailure::AWAY, 120, "busy");
    pause.succeed(start + 1 * second, other);
    CHECK(pause.getSecondsLeft(start, other) == doctest::Approx(120.0));
    pause.succeed(start + 121 * second, other);
    pause.fail(start + 122 * second, {.level = 1}, viewer::MapFailure::BUSY, 0, "busy");
    CHECK(pause.getSecondsLeft(start + 122 * second, other) == doctest::Approx(15.0));
}

TEST_CASE("An answer among a busy server's refusals does not make the pause longer")
{
    const viewer::ServicePause::Time now = std::chrono::steady_clock::now();
    viewer::ServicePause pause;
    pause.fail(now, {.level = 3, .x = 1}, viewer::MapFailure::BUSY, 0, "busy");
    pause.succeed(now, {.level = 3, .x = 2});
    pause.fail(now, {.level = 3, .x = 3}, viewer::MapFailure::BUSY, 0, "busy");
    CHECK(pause.getSecondsLeft(now, {.level = 3, .x = 4}) == doctest::Approx(15.0));
}
