#include "rasm/sky.h"

#include "doctest/doctest.h"

#include <cmath>

using namespace rasm;

namespace
{
    // A sky whose sun is this far over the horizon.
    SkyDesc makeSky(float degrees)
    {
        const float angle = glm::radians(degrees);
        return {.sunDirection = glm::vec3(0.0f, std::sin(angle), -std::cos(angle))};
    }
}

TEST_CASE("The sun straight above keeps what 8 km of thick air leave of it")
{
    // e^-(scattering * 8 km of molecules + 1.2 km of dust + 15 km of ozone), less the air over 100 km.
    const glm::vec3 color = getSunColor(makeSky(90.0f));
    CHECK(color.x == doctest::Approx(std::exp(-(5.802e-3 * 8.0 + 4.44e-3 * 1.2 + 0.650e-3 * 15.0))).epsilon(0.002));
    CHECK(color.y == doctest::Approx(std::exp(-(13.558e-3 * 8.0 + 4.44e-3 * 1.2 + 1.881e-3 * 15.0))).epsilon(0.002));
    CHECK(color.z == doctest::Approx(std::exp(-(33.1e-3 * 8.0 + 4.44e-3 * 1.2 + 0.085e-3 * 15.0))).epsilon(0.002));
}

TEST_CASE("The sun turns red on its way down, and is black once it has set")
{
    glm::vec3 last = getSunColor(makeSky(90.0f));
    for (float degrees = 80.0f; degrees >= 0.0f; degrees -= 10.0f)
    {
        const glm::vec3 color = getSunColor(makeSky(degrees));
        CHECK(color.x < last.x);
        CHECK(color.z / color.x < last.z / last.x);
        last = color;
    }
    CHECK(getSunColor(makeSky(-1.0f)) == glm::vec3(0.0f));
    // From a mountain the horizon is lower, so the sun is still there.
    SkyDesc mountain = makeSky(-1.0f);
    mountain.altitude = 4000.0f;
    CHECK(getSunColor(mountain).x > 0.05f);
    // Out of the air nothing is taken.
    SkyDesc space = makeSky(90.0f);
    space.altitude = 100000.0f;
    CHECK(getSunColor(space) == glm::vec3(1.0f));
}

TEST_CASE("Haze takes all colors alike, and the length of the direction does not count")
{
    const SkyDesc clear = makeSky(30.0f);
    SkyDesc hazy = clear;
    hazy.haze = 10.0f;
    const glm::vec3 left = getSunColor(hazy) / getSunColor(clear);
    CHECK(left.x < 0.95f);
    CHECK(left.x == doctest::Approx(left.z));
    SkyDesc far = clear;
    far.sunDirection *= 1000.0f;
    CHECK(getSunColor(far).z == doctest::Approx(getSunColor(clear).z));
    CHECK(getSunColor({.sunDirection = glm::vec3(0.0f)}) == glm::vec3(0.0f));
}
