#include "renderer/fog.h"

#include "doctest/doctest.h"

#include "glm/gtc/constants.hpp"

#include <cmath>
#include <limits>

using namespace rasm;

TEST_CASE("fog: at the visibility 5 % of a surface's contrast is left")
{
    gfx::SceneData data{};
    writeSceneFog({.enabled = true, .visibility = 250.0f}, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), nullptr, glm::dvec3(0.0), false, data);
    CHECK(std::exp(-data.fogDensity * 250.0f) == doctest::Approx(0.05f));
    CHECK(data.fogFalloff == doctest::Approx(0.01f));
    writeSceneFog({.enabled = true, .scaleHeight = 0.0f}, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), nullptr, glm::dvec3(0.0), false, data);
    CHECK(data.fogFalloff == 0.0f);
}

TEST_CASE("fog: the camera's height is exact far from the world's origin, along the environment's up")
{
    gfx::SceneData data{};
    const double radius = 6378137.0;
    // The environment's +Y points along the world's +X, as on a globe's equator.
    const glm::quat toX = glm::angleAxis(glm::radians(-90.0f), glm::vec3(0.0f, 0.0f, 1.0f));
    writeSceneFog({.enabled = true, .baseHeight = radius}, toX, nullptr, glm::dvec3(radius + 12.5, 0.0, 0.0), false, data);
    CHECK(data.fogUp.x == doctest::Approx(1.0f));
    CHECK(std::abs(data.fogHeight - 12.5f) < 0.01f);
}

TEST_CASE("fog: the sky lights it only where the scene's environment is there")
{
    gfx::SceneData data{};
    data.environmentSpecular = INVALID_TEXTURE_INDEX;
    writeSceneFog({.enabled = true}, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), nullptr, glm::dvec3(0.0), false, data);
    CHECK(data.fogFromSky == 0);
    data.environmentSpecular = 7;
    writeSceneFog({.enabled = true}, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), nullptr, glm::dvec3(0.0), false, data);
    CHECK(data.fogFromSky == 1);
    CHECK(data.fogSunLight == glm::vec3(0.0f));
    const Light sun{.type = LightType::DIRECTIONAL, .intensity = 4.0f * glm::pi<float>(), .color = glm::vec3(1.0f, 0.5f, 0.25f), .direction = glm::vec3(0.0f, -2.0f, 0.0f)};
    writeSceneFog({.enabled = true}, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), &sun, glm::dvec3(0.0), false, data);
    CHECK(data.fogSunDirection.y == doctest::Approx(1.0f));
    CHECK(data.fogSunLight.y == doctest::Approx(0.5f));
    writeSceneFog({.enabled = true, .fromSky = false}, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), &sun, glm::dvec3(0.0), false, data);
    CHECK(data.fogFromSky == 0);
    CHECK(data.fogSunLight == glm::vec3(0.0f));
    // While the sky it is lit by loads, there is no fog to light.
    writeSceneFog({.enabled = true}, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), nullptr, glm::dvec3(0.0), true, data);
    CHECK(data.fogDensity == 0.0f);
    writeSceneFog({.enabled = true, .fromSky = false}, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), nullptr, glm::dvec3(0.0), true, data);
    CHECK(data.fogDensity > 0.0f);
}

TEST_CASE("fog: values out of range are refused")
{
    CHECK(checkFog({}));
    CHECK(checkFog({.scaleHeight = 0.0f, .skyAmount = 0.0f}));
    CHECK_FALSE(checkFog({.visibility = 0.0f}));
    CHECK_FALSE(checkFog({.visibility = std::numeric_limits<float>::quiet_NaN()}));
    CHECK_FALSE(checkFog({.scaleHeight = -1.0f}));
    CHECK_FALSE(checkFog({.baseHeight = std::numeric_limits<double>::infinity()}));
    CHECK_FALSE(checkFog({.color = glm::vec3(1.0f, -0.1f, 1.0f)}));
    CHECK_FALSE(checkFog({.skyAmount = 1.5f}));
}
