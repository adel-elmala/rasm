#include "renderer/shadowCascades.h"

#include "rasm/scene.h"

#include "doctest/doctest.h"
#include "glm/gtc/matrix_transform.hpp"

#include <algorithm>
#include <cmath>

namespace
{
    constexpr float NEAR_Z = 0.1f;
    constexpr float FOV_Y = glm::radians(60.0f);
    constexpr float ASPECT = 16.0f / 9.0f;
    constexpr uint32_t MAP_SIZE = 1024;
    constexpr float DISTANCE = 50.0f;

    glm::vec3 lightDirection()
    {
        return glm::normalize(glm::vec3(-0.5f, -1.0f, -0.35f));
    }

    // Reversed-Z, like the engine's cameras.
    glm::mat4 cameraProjection()
    {
        return glm::perspective(FOV_Y, ASPECT, 100.0f, NEAR_Z);
    }

    glm::dmat4 cameraWorld(const glm::dvec3 &position, float yaw)
    {
        return glm::translate(glm::dmat4(1.0), position) * glm::dmat4(glm::rotate(glm::mat4(1.0f), yaw, glm::vec3(0.0f, 1.0f, 0.0f)));
    }

    // The cascade's view translation moves by a whole number of texels in the light's x and y.
    void checkWholeTexels(const rasm::ShadowCascade &a, const rasm::ShadowCascade &b)
    {
        const double texel = 2.0 / (static_cast<double>(a.projection[0][0]) * static_cast<double>(MAP_SIZE));
        for (int axis = 0; axis < 2; ++axis)
        {
            const double texels = (b.view[3][axis] - a.view[3][axis]) / texel;
            CHECK(std::abs(texels - std::round(texels)) < 1e-2);
        }
    }

    constexpr float SLICE_NEAR = 5.0f;
    constexpr float SLICE_FAR = 20.0f;

    // How far the point is inside the slice's caster planes; negative: a point there casts no shadow into the slice.
    float getCasterDistance(const glm::mat4 &projection, const glm::mat4 &view, const glm::vec3 &light, float margin, const glm::vec3 &point)
    {
        glm::vec4 planes[rasm::MAX_CLIP_PLANES] = {};
        const uint32_t count = rasm::getCasterPlanes(projection, view, light, SLICE_NEAR, SLICE_FAR, margin, planes);
        CHECK(count >= 4);
        float distance = 1e9f;
        for (uint32_t i = 0; i < count; ++i)
        {
            CHECK(glm::length(glm::vec3(planes[i])) == doctest::Approx(1.0f));
            distance = std::min(distance, glm::dot(glm::vec3(planes[i]), point) + planes[i].w);
        }
        return distance;
    }

    // Lights from all around, straight down the view too.
    const glm::vec3 LIGHTS[] = {{0.0f, -1.0f, 0.0f}, {0.0f, 0.0f, -1.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f, 0.0f}, {-0.5f, -1.0f, -0.35f}, {0.4f, -0.6f, 0.9f}, {-0.9f, 0.2f, 0.1f}, {0.3f, -1.0f, 0.0f}};
}

TEST_CASE("Shadow splits grow and end at the distance")
{
    float splits[4] = {};
    rasm::getShadowSplits(NEAR_Z, DISTANCE, 0.7f, 4, splits);
    CHECK(splits[0] > NEAR_Z);
    for (int i = 1; i < 4; ++i)
        CHECK(splits[i] > splits[i - 1]);
    CHECK(splits[3] == DISTANCE);

    // splitLambda 0 gives even slices.
    rasm::getShadowSplits(NEAR_Z, DISTANCE, 0.0f, 4, splits);
    for (int i = 0; i < 4; ++i)
        CHECK(splits[i] == doctest::Approx(NEAR_Z + (DISTANCE - NEAR_Z) * static_cast<float>(i + 1) / 4.0f));
}

TEST_CASE("A cascade holds its whole slice of the view")
{
    float splits[4] = {};
    rasm::getShadowSplits(NEAR_Z, DISTANCE, 0.7f, 4, splits);
    const glm::dmat4 world = cameraWorld(glm::dvec3(3.0, 2.0, -7.0), 0.8f);
    const float tanY = std::tan(FOV_Y * 0.5f);
    for (int i = 0; i < 4; ++i)
    {
        const float nearDepth = i == 0 ? NEAR_Z : splits[i - 1];
        const rasm::ShadowCascade cascade = rasm::fitShadowCascade(cameraProjection(), world, lightDirection(), nearDepth, splits[i], MAP_SIZE, DISTANCE);
        for (float depth : {nearDepth, splits[i]})
        {
            for (float x : {-1.0f, 1.0f})
            {
                for (float y : {-1.0f, 1.0f})
                {
                    const glm::dvec4 corner = world * glm::dvec4(x * tanY * ASPECT * depth, y * tanY * depth, -depth, 1.0f);
                    const glm::vec4 clip = glm::vec4(glm::dmat4(cascade.projection) * cascade.view * corner);
                    CHECK(std::abs(clip.x / clip.w) <= 1.0f);
                    CHECK(std::abs(clip.y / clip.w) <= 1.0f);
                    CHECK(clip.z / clip.w >= 0.0f);
                    CHECK(clip.z / clip.w <= 1.0f);
                }
            }
        }
    }
}

TEST_CASE("Turning the camera keeps the cascade's size")
{
    const rasm::ShadowCascade a = rasm::fitShadowCascade(cameraProjection(), cameraWorld(glm::dvec3(0.0), 0.0f), lightDirection(), 5.0f, 20.0f, MAP_SIZE, DISTANCE);
    const rasm::ShadowCascade b = rasm::fitShadowCascade(cameraProjection(), cameraWorld(glm::dvec3(0.0), 1.3f), lightDirection(), 5.0f, 20.0f, MAP_SIZE, DISTANCE);
    CHECK(a.projection[0][0] == doctest::Approx(b.projection[0][0]));
    CHECK(a.projection[2][2] == doctest::Approx(b.projection[2][2]));
}

TEST_CASE("Moving the camera moves the cascade by whole texels")
{
    const rasm::ShadowCascade a = rasm::fitShadowCascade(cameraProjection(), cameraWorld(glm::dvec3(0.0), 0.3f), lightDirection(), 5.0f, 20.0f, MAP_SIZE, DISTANCE);
    const rasm::ShadowCascade b = rasm::fitShadowCascade(cameraProjection(), cameraWorld(glm::dvec3(0.37, 0.0, 1.21), 0.3f), lightDirection(), 5.0f, 20.0f, MAP_SIZE, DISTANCE);
    checkWholeTexels(a, b);
}

// The grid is the world's, in doubles: 6400 km from the origin a float could not hold a texel of 1 cm.
TEST_CASE("Far from the origin, moving the camera still moves the cascade by whole texels")
{
    const glm::dvec3 far(4197000.0, 168000.0, 4786000.0);
    const rasm::ShadowCascade a = rasm::fitShadowCascade(cameraProjection(), cameraWorld(far, 0.3f), lightDirection(), 5.0f, 20.0f, MAP_SIZE, DISTANCE);
    const rasm::ShadowCascade b = rasm::fitShadowCascade(cameraProjection(), cameraWorld(far + glm::dvec3(0.37, 0.0, 1.21), 0.3f), lightDirection(), 5.0f, 20.0f, MAP_SIZE, DISTANCE);
    checkWholeTexels(a, b);
}

TEST_CASE("An orthographic camera with its near plane behind it splits evenly")
{
    float splits[4] = {};
    rasm::getShadowSplits(-10.0f, DISTANCE, 0.7f, 4, splits);
    for (int i = 0; i < 4; ++i)
        CHECK(splits[i] == doctest::Approx(-10.0f + (DISTANCE + 10.0f) * static_cast<float>(i + 1) / 4.0f));
}

TEST_CASE("Whatever is between the light and a point of the slice is inside the caster planes")
{
    const glm::mat4 view = glm::rotate(glm::mat4(1.0f), 0.8f, glm::normalize(glm::vec3(0.2f, 1.0f, 0.1f)));
    const glm::mat4 orthographic = glm::ortho(-12.0f, 9.0f, -5.0f, 6.0f, 100.0f, NEAR_Z);
    for (const glm::mat4 &projection : {cameraProjection(), orthographic})
    {
        const glm::mat4 world = glm::inverse(projection * view);
        for (const glm::vec3 &light : LIGHTS)
        {
            for (float depth : {SLICE_NEAR, 11.0f, SLICE_FAR})
            {
                const glm::vec4 onAxis = projection * glm::vec4(0.0f, 0.0f, -depth, 1.0f);
                for (float x : {-1.0f, 0.3f, 1.0f})
                {
                    for (float y : {-1.0f, -0.4f, 1.0f})
                    {
                        const glm::vec4 point = world * glm::vec4(x, y, onAxis.z / onAxis.w, 1.0f);
                        for (float toLight : {0.0f, 3.0f, 400.0f})
                            CHECK(getCasterDistance(projection, view, light, 0.0f, glm::vec3(point) / point.w - glm::normalize(light) * toLight) > -1e-2f);
                    }
                }
            }
        }
    }
}

TEST_CASE("The caster planes leave out what cannot shadow the slice")
{
    const glm::mat4 view(1.0f);
    const glm::vec3 center(0.0f, 0.0f, -12.0f);
    for (const glm::vec3 &light : LIGHTS)
        CHECK(getCasterDistance(cameraProjection(), view, light, 0.0f, center + glm::normalize(light) * 60.0f) < 0.0f);

    // A light straight down: a caster above the slice counts, one behind the camera or beside the slice does not.
    const glm::vec3 down(0.0f, -1.0f, 0.0f);
    CHECK(getCasterDistance(cameraProjection(), view, down, 0.0f, glm::vec3(0.0f, 50.0f, -12.0f)) > 0.0f);
    CHECK(getCasterDistance(cameraProjection(), view, down, 0.0f, glm::vec3(0.0f, 50.0f, 1.0f)) < 0.0f);
    CHECK(getCasterDistance(cameraProjection(), view, down, 0.0f, glm::vec3(40.0f, 50.0f, -12.0f)) < 0.0f);

    // The margin moves every plane out.
    CHECK(getCasterDistance(cameraProjection(), view, down, 0.0f, glm::vec3(0.0f, 50.0f, -20.5f)) < 0.0f);
    CHECK(getCasterDistance(cameraProjection(), view, down, 1.0f, glm::vec3(0.0f, 50.0f, -20.5f)) > 0.0f);
}

// Such a light has faces of the slice beside it and edges along it, whose planes are rounding alone.
TEST_CASE("The caster planes hold the slice when the light is along the camera's axes")
{
    const glm::mat4 orthographic = glm::ortho(-16.0f, 16.0f, -9.0f, 9.0f, 100.0f, NEAR_Z);
    float outside = 0.0f;
    for (const glm::mat4 &projection : {cameraProjection(), orthographic})
    {
        for (int yaw = 0; yaw < 360; yaw += 7)
        {
            for (float pitch : {-90.0f, -30.0f, 0.0f, 12.0f})
            {
                const glm::mat4 turn = glm::rotate(glm::rotate(glm::mat4(1.0f), glm::radians(static_cast<float>(yaw)), glm::vec3(0.0f, 1.0f, 0.0f)), glm::radians(pitch), glm::vec3(1.0f, 0.0f, 0.0f));
                const glm::mat4 world = glm::inverse(projection * glm::inverse(turn));
                for (int axis = 0; axis < 6; ++axis)
                {
                    const glm::vec3 light = glm::vec3(turn[axis / 2]) * (axis % 2 == 0 ? 1.0f : -1.0f);
                    glm::vec4 planes[rasm::MAX_CLIP_PLANES] = {};
                    const uint32_t count = rasm::getCasterPlanes(projection, glm::inverse(turn), light, SLICE_NEAR, SLICE_FAR, 0.0f, planes);
                    for (int corner = 0; corner < 8; ++corner)
                    {
                        const glm::vec4 onAxis = projection * glm::vec4(0.0f, 0.0f, (corner & 4) != 0 ? -SLICE_FAR : -SLICE_NEAR, 1.0f);
                        const glm::vec4 point = world * glm::vec4((corner & 1) != 0 ? 1.0f : -1.0f, (corner & 2) != 0 ? 1.0f : -1.0f, onAxis.z / onAxis.w, 1.0f);
                        for (uint32_t i = 0; i < count; ++i)
                            outside = std::max(outside, -(glm::dot(glm::vec3(planes[i]), glm::vec3(point) / point.w) + planes[i].w));
                    }
                }
            }
        }
    }
    CHECK(outside < 1e-2f);
}

TEST_CASE("The cascades of one map lie side by side and do not overlap")
{
    for (uint32_t count = 1; count <= rasm::MAX_SHADOW_CASCADES; ++count)
    {
        const glm::uvec2 grid = rasm::getCascadeGrid(count);
        CHECK(grid.x * grid.y >= count);
        for (uint32_t i = 0; i < count; ++i)
        {
            const glm::uvec2 cell = rasm::getCascadeCell(count, i);
            CHECK(cell.x < grid.x);
            CHECK(cell.y < grid.y);
            for (uint32_t other = 0; other < i; ++other)
                CHECK(cell != rasm::getCascadeCell(count, other));
        }
    }
}
