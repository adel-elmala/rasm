#include "viewer/measure.h"

#include "doctest/doctest.h"

#include <cmath>
#include <vector>

namespace
{
    constexpr double FOOT = 0.3048;

    // The corners of a rectangle on a slope: 30 along it, 10 across. It rises 3 for every 4 it goes east.
    std::vector<glm::dvec3> makeRoof(const glm::dvec3 &corner)
    {
        const glm::dvec3 along(24.0, 0.0, 18.0);
        const glm::dvec3 across(0.0, 10.0, 0.0);
        return {corner, corner + along, corner + along + across, corner + across};
    }
}

TEST_CASE("A distance is straight, horizontal and a height, far from the origin too")
{
    const glm::dvec3 from(500000.0, 4800000.0, 120.0);
    const viewer::DistanceValues values = viewer::measureDistance(viewer::makeUtmSystem(10, false), from, from + glm::dvec3(3.0, 4.0, -12.0));
    CHECK(values.straight == doctest::Approx(13.0));
    CHECK(values.horizontal == doctest::Approx(5.0));
    CHECK(values.height == doctest::Approx(-12.0));
    // Without a system the numbers are taken as they are.
    CHECK(viewer::measureDistance({}, from, from + glm::dvec3(3.0, 4.0, -12.0)).straight == doctest::Approx(13.0));
}

TEST_CASE("A roof has a smaller area on the map than along its slope")
{
    const viewer::AreaValues values = viewer::measureArea(viewer::makeUtmSystem(10, false), makeRoof({500000.0, 4800000.0, 120.0}));
    CHECK(values.fromAbove == doctest::Approx(240.0));
    CHECK(values.sloped == doctest::Approx(300.0));
    CHECK(values.outline == doctest::Approx(80.0));
    CHECK_FALSE(values.crossed);
}

TEST_CASE("The way around does not matter, and an outline may bend inward")
{
    // An L: 10 x 10 without a corner of 6 x 6.
    const std::vector<glm::dvec3> corners = {{0.0, 0.0, 5.0}, {10.0, 0.0, 5.0}, {10.0, 4.0, 5.0}, {4.0, 4.0, 5.0}, {4.0, 10.0, 5.0}, {0.0, 10.0, 5.0}};
    const viewer::AreaValues values = viewer::measureArea({}, corners);
    CHECK(values.fromAbove == doctest::Approx(64.0));
    CHECK(values.sloped == doctest::Approx(64.0));
    CHECK_FALSE(values.crossed);
    CHECK(viewer::measureArea({}, {corners.rbegin(), corners.rend()}).fromAbove == doctest::Approx(64.0));
}

TEST_CASE("A wall has an area only along itself")
{
    const viewer::AreaValues values = viewer::measureArea({}, {{0.0, 0.0, 0.0}, {3.0, 4.0, 0.0}, {3.0, 4.0, 6.0}, {0.0, 0.0, 6.0}});
    CHECK(values.fromAbove == doctest::Approx(0.0));
    CHECK(values.sloped == doctest::Approx(30.0));
    CHECK_FALSE(values.crossed);
}

TEST_CASE("An outline that crosses itself is noticed, on the ground and on a wall")
{
    CHECK(viewer::measureArea({}, {{0.0, 0.0, 0.0}, {4.0, 4.0, 0.0}, {4.0, 0.0, 0.0}, {0.0, 4.0, 0.0}}).crossed);
    CHECK(viewer::measureArea({}, {{0.0, 0.0, 0.0}, {4.0, 0.0, 4.0}, {4.0, 0.0, 0.0}, {0.0, 0.0, 5.0}}).crossed);
    // Corners on the ground, on trees and on roofs: one outline is simple on the map, the other crosses itself there.
    const std::vector<glm::dvec3> simple = {{24.3, 1.7, 23.1}, {17.4, 23.8, 19.1}, {-12.5, 23.0, 0.0}, {-17.3, 16.5, 16.5}, {-25.9, -13.2, 0.8}, {-7.8, -22.6, 1.1}, {7.3, -22.8, 1.2}, {31.9, -6.8, 1.8}};
    CHECK_FALSE(viewer::measureArea({}, simple).crossed);
    CHECK(viewer::measureArea({}, {{3.0, 12.0, 0.0}, {3.0, 1.0, 0.0}, {16.0, 34.0, 0.0}, {23.0, 23.0, 12.0}, {8.0, 38.0, 12.0}}).crossed);
    // Corners in a line have no area, and nothing to cross.
    CHECK_FALSE(viewer::measureArea({}, {{0.0, 0.0, 0.0}, {4.0, 0.0, 0.0}, {8.0, 0.0, 0.0}}).crossed);
}

TEST_CASE("Heights in another unit count in the unit of x and y")
{
    viewer::CoordinateSystem system = viewer::makeUtmSystem(10, false);
    system.unit = FOOT;
    system.heightUnit = 1.0;
    const viewer::DistanceValues values = viewer::measureDistance(system, {0.0, 0.0, 10.0}, {4.0, 0.0, 10.0 + 3.0 * FOOT});
    CHECK(values.horizontal == doctest::Approx(4.0));
    CHECK(values.height == doctest::Approx(3.0));
    CHECK(values.straight == doctest::Approx(5.0));
}

TEST_CASE("An Earth-centered scan is measured along its own up")
{
    const viewer::CoordinateSystem system = {.projection = viewer::Projection::GEOCENTRIC};
    const glm::dvec3 place(glm::radians(-73.7), glm::radians(45.5), 30.0);
    const glm::dvec3 from = viewer::fromEarth(system, place);
    const viewer::DistanceValues up = viewer::measureDistance(system, from, viewer::fromEarth(system, place + glm::dvec3(0.0, 0.0, 25.0)));
    CHECK(up.height == doctest::Approx(25.0));
    CHECK(up.horizontal == doctest::Approx(0.0).epsilon(1e-6));
    // A kilometre away at the same height: the ground's curve adds nothing.
    const viewer::DistanceValues away = viewer::measureDistance(system, from, viewer::fromEarth(system, place + glm::dvec3(1000.0 / 6378137.0, 0.0, 0.0)));
    CHECK(std::abs(away.height) < 1e-3);
    CHECK(away.horizontal == doctest::Approx(away.straight));
}

TEST_CASE("Web Mercator's lengths are the ground's")
{
    viewer::CoordinateSystem mercator;
    mercator.projection = viewer::Projection::WEB_MERCATOR;
    mercator.flattening = 0.0;
    mercator.scale = mercator.radius;
    const viewer::CoordinateSystem earth = {.projection = viewer::Projection::GEOCENTRIC};
    const glm::dvec3 place(glm::radians(10.0), glm::radians(60.0), 0.0);
    for (const glm::dvec3 &step : {glm::dvec3(1e-5, 0.0, 0.0), glm::dvec3(0.0, 1e-5, 0.0)})
    {
        const double real = glm::length(viewer::fromEarth(earth, place + step) - viewer::fromEarth(earth, place));
        const viewer::DistanceValues values = viewer::measureDistance(mercator, viewer::fromEarth(mercator, place), viewer::fromEarth(mercator, place + step));
        CHECK(values.straight == doctest::Approx(real).epsilon(1e-5));
    }
}

TEST_CASE("Measurements are read from a text")
{
    viewer::Measurement measurement;
    REQUIRE(viewer::parseMeasurement("1,2,3/-4.5,5e2,6", measurement));
    CHECK_FALSE(measurement.area);
    REQUIRE(measurement.points.size() == 2);
    CHECK(measurement.points[1] == glm::dvec3(-4.5, 500.0, 6.0));
    REQUIRE(viewer::parseMeasurement("1,2,3/4,5,6/7,8,10", measurement));
    CHECK(measurement.area);
    for (const char *const wrong : {"", "1,2,3", "1,2/3,4", "1,2,3/", "1,2,3/4,5,6 ", "1,2,nan/4,5,6", "a,b,c/1,2,3"})
        CHECK_FALSE(viewer::parseMeasurement(wrong, measurement));
}

TEST_CASE("Values are written with their unit, when the file names it")
{
    CHECK(viewer::formatLength(12.345, "m") == "12.35 m");
    CHECK(viewer::formatLength(-1.2345, "ft") == "-1.234 ft");
    CHECK(viewer::formatLength(12.0, "") == "12.00");
    CHECK(viewer::formatLength(-0.0001, "m") == "0.000 m");
    CHECK(viewer::formatArea(1234.56, "m") == "1,234.6 m\u00B2");
    CHECK(viewer::formatArea(1234567.0, "ft") == "1,234,567.0 ft\u00B2");
    CHECK(viewer::formatLength(-123456.0, "") == "-123,456.00");
    CHECK(viewer::formatLength(-123.0, "") == "-123.00");
    CHECK(viewer::formatArea(2.5, "") == "2.50");
}
