#include "viewer/mapTiles.h"

#include "doctest/doctest.h"

#include <cmath>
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
    CHECK(viewer::getFreshSeconds("") == 7 * DAY);
    CHECK(viewer::getFreshSeconds("public") == 7 * DAY);
    CHECK(viewer::getFreshSeconds("max-age=100, stale-while-revalidate=604800") == 100);
    CHECK(viewer::getFreshSeconds("Public, Max-Age=200") == 200);
    CHECK(viewer::getFreshSeconds("s-maxage=5,max-age=300") == 300);
    CHECK(viewer::getFreshSeconds("s-maxage=5") == 7 * DAY);
    CHECK(viewer::getFreshSeconds("no-cache, max-age=300") == 0);
    CHECK(viewer::getFreshSeconds("no-store") == 0);
    CHECK(viewer::getFreshSeconds("max-age=-1") == 0);
    CHECK(viewer::getFreshSeconds("max-age=99999999999999999999") == 30 * DAY);
}

TEST_CASE("Only a PNG or a JPEG is a map's image")
{
    const std::string png = "\x89PNG\r\n\x1A\n....";
    const std::string jpeg = "\xFF\xD8\xFF\xE0........";
    const std::string page = "<!DOCTYPE html>";
    CHECK(viewer::isMapImage(png.data(), png.size()));
    CHECK(viewer::isMapImage(jpeg.data(), jpeg.size()));
    CHECK_FALSE(viewer::isMapImage(page.data(), page.size()));
    CHECK_FALSE(viewer::isMapImage(png.data(), 4));
    CHECK_FALSE(viewer::isMapImage(nullptr, 0));
}
