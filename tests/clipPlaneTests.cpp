#include "renderer/clipPlanes.h"

#include "doctest/doctest.h"
#include "glm/gtc/quaternion.hpp"

#include <cmath>
#include <limits>

namespace
{
    // Whether the shader keeps a world position, as lib/clipPlanes.slang decides in the render space of origin.
    bool isKept(const rasm::ClipPlanes &clip, const glm::dvec3 &position, const glm::dvec3 &origin)
    {
        rasm::gfx::SceneData sceneData{};
        rasm::writeClipPlanes(clip, origin, sceneData);
        const glm::vec3 p(position - origin);
        for (uint32_t i = 0; i < sceneData.clipPlaneCount; ++i)
        {
            if (glm::dot(glm::vec3(sceneData.clipPlanes[i]), p) + sceneData.clipPlanes[i].w < 0.0f)
                return false;
        }
        return true;
    }
}

TEST_CASE("a clip plane keeps the side its normal points to, whatever the normal's length")
{
    rasm::ClipPlanes clip;
    clip.count = 1;
    clip.planes[0] = {.point = glm::dvec3(0.0, 2.0, 0.0), .normal = glm::vec3(0.0f, -10.0f, 0.0f)};
    const glm::dvec3 origin(5.0, 1.0, -3.0);
    CHECK(isKept(clip, glm::dvec3(100.0, 1.99, 0.0), origin));
    CHECK_FALSE(isKept(clip, glm::dvec3(100.0, 2.01, 0.0), origin));
    CHECK(isKept(rasm::ClipPlanes{}, glm::dvec3(100.0, 2.01, 0.0), origin));
}

TEST_CASE("a clip box keeps its inside, turned and far from the world's origin")
{
    const glm::dvec3 center(4197000.25, 168000.5, 4786000.75);
    const glm::dvec3 halfSize(10.0, 2.0, 5.0);
    const glm::quat turn = glm::angleAxis(0.7f, glm::normalize(glm::vec3(0.3f, 1.0f, -0.2f)));
    const rasm::ClipPlanes clip = rasm::makeClipBox(center, halfSize, turn);
    CHECK(clip.count == 6);
    CHECK(rasm::checkClipPlanes(clip));
    const glm::dvec3 origin = center + glm::dvec3(30.0, 20.0, 40.0);
    const glm::dquat axes = glm::normalize(glm::dquat(turn));
    CHECK(isKept(clip, center, origin));
    for (glm::length_t axis = 0; axis < 3; ++axis)
    {
        for (const double side : {-1.0, 1.0})
        {
            glm::dvec3 local(0.0);
            local[axis] = side * (halfSize[axis] - 0.001);
            CHECK(isKept(clip, center + axes * local, origin));
            CHECK_FALSE(rasm::isCutAway(clip, center + axes * local));
            local[axis] = side * (halfSize[axis] + 0.001);
            CHECK_FALSE(isKept(clip, center + axes * local, origin));
            CHECK(rasm::isCutAway(clip, center + axes * local));
        }
    }
}

TEST_CASE("clip planes that cannot cut are refused")
{
    rasm::ClipPlanes clip;
    CHECK(rasm::checkClipPlanes(clip));
    clip.count = rasm::MAX_CLIP_PLANES + 1;
    CHECK_FALSE(rasm::checkClipPlanes(clip));
    clip.count = 1;
    clip.planes[0].normal = glm::vec3(0.0f);
    CHECK_FALSE(rasm::checkClipPlanes(clip));
    clip.planes[0] = {.point = glm::dvec3(std::numeric_limits<double>::quiet_NaN(), 0.0, 0.0)};
    CHECK_FALSE(rasm::checkClipPlanes(clip));
}
