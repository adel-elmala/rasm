#include "renderer/environmentShadow.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>

// The directions that the environment's shadows are looked for in (src/renderer/environmentShadow.cpp).
using rasm::ENVIRONMENT_DIRECTIONS;
using rasm::getEnvironmentDirection;

TEST_CASE("the directions of the environment's shadows cover the whole sphere evenly")
{
    glm::dvec3 sum(0.0);
    glm::dvec3 squares(0.0);
    float nearestPair = -1.0f;
    for (uint32_t i = 0; i < ENVIRONMENT_DIRECTIONS; ++i)
    {
        const glm::vec3 direction = getEnvironmentDirection(i);
        CHECK(glm::length(direction) == doctest::Approx(1.0f));
        sum += glm::dvec3(direction);
        squares += glm::dvec3(direction * direction);
        for (uint32_t j = 0; j < i; ++j)
            nearestPair = std::max(nearestPair, glm::dot(direction, getEnvironmentDirection(j)));
    }
    const auto count = static_cast<double>(ENVIRONMENT_DIRECTIONS);
    CHECK(glm::length(sum / count) < 0.01);
    // A third of the light on each axis, as from a sky of one color: a place with half of it hidden leans by 0.25.
    for (int axis = 0; axis < 3; ++axis)
        CHECK(squares[axis] / count == doctest::Approx(1.0 / 3.0).epsilon(0.02));
    // No two are closer than 15 degrees: 64 even parts of a sphere are about 29 degrees wide.
    CHECK(nearestPair < std::cos(glm::radians(15.0f)));
}

TEST_CASE("the first few directions of the environment's shadows are spread too")
{
    // A new cell shows what it knows after any few frames, so any eight in a row look up, down and to all sides.
    for (uint32_t first = 0; first < ENVIRONMENT_DIRECTIONS; ++first)
    {
        glm::vec3 sum(0.0f);
        uint32_t up = 0;
        for (uint32_t i = 0; i < 8; ++i)
        {
            const glm::vec3 direction = getEnvironmentDirection((first + i) % ENVIRONMENT_DIRECTIONS);
            sum += direction;
            up += direction.y > 0.0f ? 1 : 0;
        }
        CHECK(up == 4);
        CHECK(glm::length(sum / 8.0f) < 0.15f);
    }
}
