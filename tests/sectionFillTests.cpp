#include "assets/closedMesh.h"
#include "assets/meshLod.h"
#include "renderer/sectionFill.h"

#include "doctest/doctest.h"
#include "glm/gtc/constants.hpp"
#include "glm/gtc/matrix_transform.hpp"

#include <cmath>
#include <cstdint>
#include <limits>
#include <utility>

namespace
{
    void addTriangle(rasm::ObjRaw &raw, const glm::vec3 &a, const glm::vec3 &b, const glm::vec3 &c)
    {
        // Every corner its own vertex with the face's normal, as a file with hard edges has it.
        const glm::vec3 normal = glm::cross(b - a, c - a);
        for (const glm::vec3 &position : {a, b, c})
        {
            rasm::Vertex vertex{};
            vertex.pos = position;
            vertex.normal = normal;
            raw.indices.push_back(static_cast<uint32_t>(raw.vertices.size()));
            raw.vertices.push_back(vertex);
        }
    }

    // The two triangles of a side of a cube of size 2: its corners in order, seen from outside.
    void addQuad(rasm::ObjRaw &raw, const glm::vec3 &a, const glm::vec3 &b, const glm::vec3 &c, const glm::vec3 &d)
    {
        addTriangle(raw, a, b, c);
        addTriangle(raw, a, c, d);
    }

    rasm::ObjRaw makeCube(const glm::vec3 &center)
    {
        rasm::ObjRaw raw;
        for (int axis = 0; axis < 3; ++axis)
        {
            glm::vec3 normal(0.0f);
            glm::vec3 u(0.0f);
            glm::vec3 v(0.0f);
            normal[axis] = 1.0f;
            u[(axis + 1) % 3] = 1.0f;
            v[(axis + 2) % 3] = 1.0f;
            addQuad(raw, center + normal - u - v, center + normal + u - v, center + normal + u + v, center + normal - u + v);
            addQuad(raw, center - normal - u - v, center - normal - u + v, center - normal + u + v, center - normal + u - v);
        }
        return raw;
    }

    // A ball of rings x 2 rings quads, whose last column is the first one's places with other UVs.
    rasm::ObjRaw makeBall(uint32_t rings)
    {
        rasm::ObjRaw raw;
        const uint32_t columns = 2 * rings;
        for (uint32_t y = 0; y <= rings; ++y)
        {
            for (uint32_t x = 0; x <= columns; ++x)
            {
                const float theta = glm::pi<float>() * static_cast<float>(y) / static_cast<float>(rings);
                const float phi = glm::two_pi<float>() * static_cast<float>(x % columns) / static_cast<float>(columns);
                const float ring = y == 0 || y == rings ? 0.0f : std::sin(theta);
                rasm::Vertex vertex{};
                vertex.pos = glm::vec3(ring * std::cos(phi), std::cos(theta), ring * std::sin(phi));
                vertex.normal = vertex.pos;
                vertex.uv[0] = glm::vec2(static_cast<float>(x) / static_cast<float>(columns), static_cast<float>(y) / static_cast<float>(rings));
                raw.vertices.push_back(vertex);
            }
        }
        for (uint32_t y = 0; y < rings; ++y)
        {
            for (uint32_t x = 0; x < columns; ++x)
            {
                const uint32_t i = y * (columns + 1) + x;
                raw.indices.insert(raw.indices.end(), {i, i + 1, i + columns + 1, i + 1, i + columns + 2, i + columns + 1});
            }
        }
        return raw;
    }
}

TEST_CASE("a cube with hard edges is closed, and without a triangle or with a turned one it is not")
{
    rasm::ObjRaw cube = makeCube(glm::vec3(0.0f));
    CHECK(rasm::isClosedMesh(cube));

    rasm::ObjRaw open = cube;
    open.indices.resize(open.indices.size() - 3);
    CHECK_FALSE(rasm::isClosedMesh(open));

    rasm::ObjRaw turned = cube;
    std::swap(turned.indices[0], turned.indices[1]);
    CHECK_FALSE(rasm::isClosedMesh(turned));

    CHECK_FALSE(rasm::isClosedMesh({}));
}

TEST_CASE("several closed bodies in one mesh are closed, and one turned inside out is too")
{
    rasm::ObjRaw both = makeCube(glm::vec3(0.0f));
    const rasm::ObjRaw other = makeCube(glm::vec3(5.0f, 0.0f, 0.0f));
    for (size_t i = 0; i < other.indices.size(); i += 3)
    {
        for (const uint32_t corner : {0u, 2u, 1u})
        {
            both.indices.push_back(static_cast<uint32_t>(both.vertices.size()));
            both.vertices.push_back(other.vertices[other.indices[i + corner]]);
        }
    }
    CHECK(rasm::isClosedMesh(both));
}

TEST_CASE("0 and -0 are one place")
{
    rasm::ObjRaw cube = makeCube(glm::vec3(1.0f));
    bool changed = false;
    for (size_t i = 0; i < cube.vertices.size() && !changed; ++i)
    {
        if (cube.vertices[i].pos.x == 0.0f)
        {
            cube.vertices[i].pos.x = -0.0f;
            changed = true;
        }
    }
    REQUIRE(changed);
    CHECK(rasm::isClosedMesh(cube));
}

TEST_CASE("a ball with a seam is closed at every LOD, and one open LOD opens the mesh")
{
    rasm::ObjRaw ball = makeBall(48);
    CHECK(rasm::isClosedMesh(ball));
    rasm::buildMeshLods(ball);
    REQUIRE(!ball.lods.empty());
    CHECK(rasm::isClosedMesh(ball));

    ball.lods.back().indices.resize(ball.lods.back().indices.size() - 3);
    CHECK_FALSE(rasm::isClosedMesh(ball));
}

TEST_CASE("section fills that cannot be drawn are refused")
{
    const float nan = std::numeric_limits<float>::quiet_NaN();
    CHECK(rasm::checkSectionFill({}));
    CHECK(rasm::checkSectionFill({.enabled = true, .hatchColor = glm::vec4(2.0f, 0.0f, 0.0f, 1.0f), .hatchSpacing = 0.0f, .hatchWidth = 0.0f}));
    CHECK_FALSE(rasm::checkSectionFill({.hatchColor = glm::vec4(-1.0f, 0.0f, 0.0f, 1.0f)}));
    CHECK_FALSE(rasm::checkSectionFill({.hatchColor = glm::vec4(0.0f, 0.0f, 0.0f, 1.5f)}));
    CHECK_FALSE(rasm::checkSectionFill({.hatchColor = glm::vec4(0.0f, nan, 0.0f, 1.0f)}));
    CHECK_FALSE(rasm::checkSectionFill({.hatchSpacing = -1.0f}));
    CHECK_FALSE(rasm::checkSectionFill({.hatchSpacing = nan}));
    CHECK_FALSE(rasm::checkSectionFill({.hatchSpacing = 1e30f}));
    CHECK_FALSE(rasm::checkSectionFill({.hatchWidth = std::numeric_limits<float>::infinity()}));
}

TEST_CASE("the hatch's origin is the point's pixel less whole periods of the lines")
{
    constexpr float SPACING = 10.0f;
    const double period = 20.0 * std::sqrt(2.0);
    const glm::dmat4 projectionView = glm::ortho(-2.0, 2.0, -1.0, 1.0, 0.0, 10.0);
    const glm::dvec3 point(1.0, 0.5, -5.0);

    // 3/4 of the width, 1/4 of the height: at 40000 pixels too the rest is exact to a hundredth of a pixel.
    for (const uint32_t width : {400u, 40000u})
    {
        const glm::vec2 origin = rasm::getHatchOrigin(projectionView, point, width, width / 2, SPACING);
        const glm::dvec2 pixel(0.75 * width, 0.125 * width);
        CHECK(origin.x >= 0.0f);
        CHECK(origin.x < static_cast<float>(period));
        CHECK(std::abs(std::remainder(static_cast<double>(origin.x) - pixel.x, period)) < 0.01);
        CHECK(std::abs(std::remainder(static_cast<double>(origin.y) - pixel.y, period)) < 0.01);
    }

    const glm::dmat4 perspective = glm::perspective(1.0, 1.0, 0.1, 100.0);
    CHECK(rasm::getHatchOrigin(perspective, glm::dvec3(0.0, 0.0, 5.0), 400, 200, SPACING) == glm::vec2(0.0f));
    CHECK(rasm::getHatchOrigin(projectionView, point, 400, 200, 0.0f) == glm::vec2(0.0f));
}
