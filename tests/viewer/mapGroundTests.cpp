#include "viewer/mapGround.h"

#include "doctest/doctest.h"

#include "rasm/readback.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <limits>
#include <string>
#include <thread>
#include <vector>

// MapGround with a service made of functions: this file has its own MapImages in place of the viewer's.

namespace
{
    struct Service
    {
        std::function<double(double)> height;                            // the ground's by the place on the map from the west, 0 to 1
        std::function<viewer::MapImage(const viewer::MapTile &)> answer; // an error, or nothing for the heights
        uint32_t requests = 0;
    };

    Service service;
}

struct viewer::MapImages::Impl
{
    std::vector<MapImage> done;
    std::vector<std::string> files;
};

namespace viewer
{
    MapImages::MapImages(const std::string &, ServicePause &) : impl(std::make_unique<Impl>())
    {
    }

    MapImages::~MapImages()
    {
        for (const std::string &file : impl->files)
            std::remove(file.c_str());
    }

    void MapImages::request(const MapTile &tile)
    {
        ++service.requests;
        MapImage image = service.answer(tile);
        image.tile = tile;
        if (image.error.empty())
        {
            constexpr uint32_t SIDE = 16;
            rasm::ReadbackImage picture;
            picture.width = SIDE;
            picture.height = SIDE;
            for (uint32_t i = 0; i < SIDE * SIDE; ++i)
            {
                const double value = 32768.0 + service.height((tile.x + (i % SIDE + 0.5) / SIDE) / static_cast<double>(1u << tile.level));
                const auto steps = static_cast<uint32_t>(std::lround(value * 256.0));
                for (const uint32_t byte : {steps >> 16, steps >> 8 & 255, steps & 255, 255u})
                    picture.pixels.push_back(static_cast<uint8_t>(byte));
            }
            image.path = "map_ground_test_" + std::to_string(service.requests) + ".png";
            impl->files.push_back(image.path);
            REQUIRE(rasm::writePng(image.path, picture));
        }
        impl->done.push_back(image);
    }

    void MapImages::take(std::vector<MapImage> &images)
    {
        images.clear();
        images.swap(impl->done);
    }
}

namespace
{
    constexpr double RADIUS = 500.0;

    // A scan in Paris whose cells have their lowest points at these heights, by the cell's column and row.
    viewer::ScanFacts makeScan(const std::function<double(uint32_t, uint32_t)> &getLowest)
    {
        viewer::ScanFacts scan;
        scan.system = viewer::makeUtmSystem(31, false);
        scan.viewCenter = viewer::fromEarth(scan.system, {glm::radians(2.29), glm::radians(48.86), 0.0});
        scan.viewRadius = RADIUS;
        scan.groundReach = RADIUS;
        scan.lowest = std::numeric_limits<double>::max();
        for (uint32_t i = 0; i < scan.ground.size(); ++i)
        {
            const uint32_t column = i % viewer::GROUND_CELLS;
            const uint32_t row = i / viewer::GROUND_CELLS;
            const double lowest = getLowest(column, row);
            if (std::isnan(lowest)) // no points there
            {
                scan.ground[i] = glm::vec3(std::numeric_limits<float>::infinity());
                continue;
            }
            const double cell = 2.0 * RADIUS / viewer::GROUND_CELLS;
            scan.ground[i] = glm::vec3((column + 0.5) * cell - RADIUS, (row + 0.5) * cell - RADIUS, lowest);
            scan.lowest = std::min(scan.lowest, lowest);
        }
        scan.heights = {.min = static_cast<float>(scan.lowest), .max = static_cast<float>(scan.lowest) + 20.0f};
        return scan;
    }

    struct Ground
    {
        explicit Ground(const viewer::ScanFacts &newScan) : scan(newScan), ground(scan, scan.system, viewer::findTilesAround(viewer::toEarth(scan.system, scan.viewCenter), 10000.0, viewer::MAX_MAP_LEVEL), "https://heights/{z}/{x}/{y}", pause)
        {
            for (int i = 0; i < 200; ++i)
                ground.update();
        }

        // The sheet's height this far to the east of the scan's middle.
        double getHeight(double east) const
        {
            const glm::dvec3 position = scan.viewCenter + glm::dvec3(east, 0.0, 0.0);
            const glm::dvec2 place = viewer::toMap(viewer::toEarth(scan.system, position)) * static_cast<double>(1u << 17);
            const viewer::MapTile tile = {.level = 17, .x = static_cast<uint32_t>(place.x), .y = static_cast<uint32_t>(place.y)};
            return ground.getHeight(tile, place.x - tile.x, place.y - tile.y, position);
        }

        viewer::ScanFacts scan;
        viewer::ServicePause pause;
        viewer::MapGround ground;
    };

    viewer::MapImage giveHeights(const viewer::MapTile &)
    {
        return {};
    }
}

TEST_CASE("The ground moves to the scan's heights, a little below them")
{
    service = {.height = [](double)
               { return 100.0; },
               .answer = giveHeights};
    const Ground ground(makeScan([](uint32_t, uint32_t)
                                 { return 62.0; })); // the service counts from another zero
    REQUIRE(ground.ground.hasHills());
    CHECK(ground.ground.isComplete());
    CHECK(ground.getHeight(0.0) == doctest::Approx(61.7).epsilon(0.0001));
    CHECK(ground.getHeight(4000.0) == doctest::Approx(61.7).epsilon(0.0001));
    CHECK(ground.ground.getProblem().empty());
}

TEST_CASE("A scan that is mostly a roof or a pit does not move the ground around it")
{
    service = {.height = [](double)
               { return 100.0; },
               .answer = giveHeights};
    for (const double inside : {120.0, 80.0})
    {
        const Ground ground(makeScan([inside](uint32_t column, uint32_t row)
                                     { return column > 1 && column < 30 && row > 1 && row < 30 ? inside : 100.0; }));
        CHECK(ground.getHeight(4000.0) == doctest::Approx(99.7).epsilon(0.0001));
        CHECK(ground.getHeight(0.0) < inside);
    }
}

TEST_CASE("Where the service's ground is too high, the sheet stays under the scan")
{
    service = {.height = [](double)
               { return 100.0; },
               .answer = giveHeights};
    const Ground ground(makeScan([](uint32_t column, uint32_t)
                                 { return column < 30 ? 100.0 : 80.0; }));
    CHECK(ground.getHeight(450.0) == doctest::Approx(79.7).epsilon(0.0001));
    CHECK(ground.getHeight(0.0) == doctest::Approx(99.7).epsilon(0.0001));
    CHECK(ground.getHeight(4000.0) == doctest::Approx(99.7).epsilon(0.0001));
}

TEST_CASE("A slope of the service is the sheet's")
{
    const double middle = viewer::toMap({glm::radians(2.29), 0.0}).x;
    service = {.height = [middle](double x)
               { return 100.0 + (x - middle) * 1e6; },
               .answer = giveHeights};
    const Ground ground(makeScan([](uint32_t, uint32_t)
                                 { return 100.0; }));
    // A kilometre is 1 / 26368 of the map's width there.
    CHECK(ground.getHeight(5000.0) - ground.getHeight(4000.0) == doctest::Approx(1e6 / 26368.0).epsilon(0.02));
}

TEST_CASE("A service with only coarse heights still makes hills")
{
    for (const bool lasting : {true, false}) // a web page is not told that a missing tile stays missing, only that it may
    {
        service = {.height = [](double)
                   { return 100.0; },
                   .answer = [lasting](const viewer::MapTile &tile)
                   { return tile.level > 12 ? viewer::MapImage{.error = "none", .lasting = lasting, .tileOnly = !lasting, .retryAfter = 1000.0} : viewer::MapImage{}; }};
        Ground ground(makeScan([](uint32_t, uint32_t)
                               { return 62.0; }));
        CHECK(ground.ground.hasHills());
        CHECK(ground.getHeight(0.0) == doctest::Approx(61.7).epsilon(0.0001));
        // The same later, for a tile that is drawn: nothing to tell the user of.
        ground.ground.request({.level = 17, .x = 1000, .y = 2000});
        ground.ground.update();
        CHECK(ground.ground.getProblem().empty());
    }
}

TEST_CASE("Without heights the sheet is flat below the scan, and the user is told why")
{
    service = {.height = [](double)
               { return 100.0; },
               .answer = [](const viewer::MapTile &)
               { return viewer::MapImage{.error = "none", .lasting = true}; }};
    const Ground missing(makeScan([](uint32_t, uint32_t)
                                  { return 62.0; }));
    CHECK(missing.ground.isSettled());
    CHECK(missing.ground.isComplete());
    CHECK_FALSE(missing.ground.hasHills());
    CHECK(missing.getHeight(0.0) == doctest::Approx(61.7).epsilon(0.0001));
    CHECK(missing.ground.getProblem() == "none");

    // Pictures, not heights.
    service = {.height = [](double)
               { return 25000.0; },
               .answer = giveHeights};
    const Ground pictures(makeScan([](uint32_t, uint32_t)
                                   { return 62.0; }));
    CHECK_FALSE(pictures.ground.hasHills());
    CHECK_FALSE(pictures.ground.getProblem().empty());
}

TEST_CASE("Holes in a roof are not the scan's border")
{
    service = {.height = [](double)
               { return 100.0; },
               .answer = giveHeights};
    const Ground ground(makeScan([](uint32_t column, uint32_t row)
                                 { 
        const bool roof = column > 1 && column < 30 && row > 1 && row < 30;
        return roof && column % 3 == 0 && row % 3 == 0 ? std::numeric_limits<double>::quiet_NaN() : roof ? 120.0 : 100.0; }));
    CHECK(ground.getHeight(4000.0) == doctest::Approx(99.7).epsilon(0.0001));
}

TEST_CASE("A service that is busy for a moment still gives its finest heights to the fit")
{
    uint32_t left = 1; // answers before it is busy
    uint32_t finest = 0;
    service = {.height = [](double)
               { return 100.0; },
               .answer = [&](const viewer::MapTile &tile)
               {
                   if (left == 0)
                       return viewer::MapImage{.error = "busy", .retryAfter = 0.05};
                   --left;
                   finest = std::max(finest, tile.level);
                   return viewer::MapImage{}; }};
    Ground ground(makeScan([](uint32_t, uint32_t)
                           { return 62.0; }));
    CHECK_FALSE(ground.ground.hasHills());
    CHECK_FALSE(ground.ground.isComplete());
    CHECK_FALSE(ground.ground.getProblem().empty());
    left = 1000;
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    for (int i = 0; i < 200; ++i)
        ground.ground.update();
    CHECK(ground.ground.hasHills());
    CHECK(finest == 15);
    CHECK(ground.ground.getProblem().empty());
}

TEST_CASE("One tile of heights that never comes does not keep the map flat")
{
    uint32_t bad = 0;
    service = {.height = [](double)
               { return 100.0; },
               .answer = [&bad](const viewer::MapTile &tile)
               {
                   bad = bad == 0 && tile.level == 15 ? tile.x : bad;
                   return tile.level == 15 && tile.x == bad ? viewer::MapImage{.error = "broken"} : viewer::MapImage{}; }};
    const Ground ground(makeScan([](uint32_t, uint32_t)
                                 { return 62.0; }));
    CHECK(bad != 0);
    CHECK(ground.ground.hasHills());
    CHECK(ground.ground.getProblem().empty());
}

TEST_CASE("A Web Mercator scan far from the equator is fitted on heights as fine as another's")
{
    uint32_t finest[2] = {};
    for (const bool mercator : {false, true})
    {
        service = {.height = [](double)
                   { return 100.0; },
                   .answer = [&finest, mercator](const viewer::MapTile &tile)
                   {
                       finest[mercator ? 1 : 0] = std::max(finest[mercator ? 1 : 0], tile.level);
                       return viewer::MapImage{}; }};
        viewer::ScanFacts scan = makeScan([](uint32_t, uint32_t)
                                          { return 62.0; });
        const glm::dvec3 svalbard = {glm::radians(15.0), glm::radians(78.0), 0.0};
        scan.system = mercator ? viewer::CoordinateSystem{.projection = viewer::Projection::WEB_MERCATOR} : viewer::makeUtmSystem(33, false);
        const double stretch = 8.0 * (mercator ? 1.0 / std::cos(svalbard.y) : 1.0);
        scan.viewCenter = viewer::fromEarth(scan.system, svalbard);
        scan.groundReach *= stretch;
        for (glm::vec3 &point : scan.ground)
            point = glm::vec3(glm::dvec2(point) * stretch, point.z);
        const Ground ground(scan);
        CHECK(ground.ground.hasHills());
    }
    CHECK(finest[0] == finest[1]);
    CHECK(finest[0] < 15);
}

TEST_CASE("Heights that failed for a moment are asked for again")
{
    bool failing = false;
    service = {.height = [](double)
               { return 100.0; },
               .answer = [&failing](const viewer::MapTile &)
               { return failing ? viewer::MapImage{.error = "busy"} : viewer::MapImage{}; }};
    Ground ground(makeScan([](uint32_t, uint32_t)
                           { return 62.0; }));
    failing = true;
    const viewer::MapTile far = {.level = 17, .x = 1000, .y = 2000};
    CHECK_FALSE(ground.ground.request(far));
    ground.ground.update();
    CHECK_FALSE(ground.ground.isFinest(far));
    failing = false;
    ground.ground.request(far);
    ground.ground.update();
    CHECK(ground.ground.isFinest(far));
    CHECK(ground.ground.getSpacing(far) > 0.0);
}
