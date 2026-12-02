#include "renderer/decals.h"

#include "doctest/doctest.h"

#include "glm/gtc/quaternion.hpp"

#include <cmath>
#include <vector>

using namespace rasm;

TEST_CASE("decals: a scene's list puts the higher priority first, then the later decal")
{
    std::vector<DecalOrder> decals = {{.priority = 0, .serial = 1, .row = 10}, {.priority = 2, .serial = 2, .row = 11}, {.priority = 0, .serial = 3, .row = 12}, {.priority = -1, .serial = 4, .row = 13}, {.priority = 2, .serial = 5, .row = 14}};
    std::vector<uint32_t> rows;
    sortDecalRows(decals.data(), static_cast<uint32_t>(decals.size()), rows);
    CHECK(rows == std::vector<uint32_t>{14, 11, 12, 10, 13});
    sortDecalRows(nullptr, 0, rows);
    CHECK(rows.empty());
}

TEST_CASE("decals: the box takes a point to -1..1 inside it, far from the origin too")
{
    DecalDesc desc;
    desc.position = glm::dvec3(6378137.0, 0.25, -1000000.5);
    desc.rotation = glm::angleAxis(1.5707964f, glm::vec3(0.0f, 0.0f, 1.0f));
    desc.halfExtents = glm::vec3(2.0f, 0.5f, 0.1f);
    const gfx::Decal row = makeDecalRow(desc, 1, 2, 3, 0);
    CHECK(row.albedo == 1);
    CHECK(row.normal == 2);
    CHECK(row.orm == 3);
    // The box's X is the world's +Y after a quarter turn about Z, and its Y the world's -X.
    const glm::dvec3 local = getDecalLocal(row, desc.position + glm::dvec3(-0.25, 1.0, 0.05));
    CHECK(local.x == doctest::Approx(0.5).epsilon(1e-5));
    CHECK(local.y == doctest::Approx(0.5).epsilon(1e-5));
    CHECK(local.z == doctest::Approx(0.5).epsilon(1e-5));
    // A centimetre from the center, 6000 km out: the split keeps it.
    const glm::dvec3 near = getDecalLocal(row, desc.position + glm::dvec3(0.0, 0.0, 0.01));
    CHECK(near.z == doctest::Approx(0.1).epsilon(1e-4));
    CHECK(std::abs(getDecalLocal(row, desc.position + glm::dvec3(0.0, 2.01, 0.0)).x) > 1.0);
}

TEST_CASE("decals: the angle fade and the distance fade")
{
    DecalDesc desc;
    desc.angleFadeStart = 1.0471976f;
    desc.angleFadeEnd = 1.3962634f;
    desc.fadeStart = 10.0f;
    desc.fadeEnd = 30.0f;
    const gfx::Decal row = makeDecalRow(desc, INVALID_TEXTURE_INDEX, INVALID_TEXTURE_INDEX, INVALID_TEXTURE_INDEX, 0);
    CHECK(getDecalFade(row, 1.0f, 0.0f) == 1.0f);
    CHECK(getDecalFade(row, std::cos(1.0471976f), 0.0f) == doctest::Approx(1.0f));
    CHECK(getDecalFade(row, std::cos(1.3962634f), 0.0f) == doctest::Approx(0.0f).epsilon(1e-5));
    // Halfway between the two angles' cosines, halfway faded; a surface facing away takes nothing.
    CHECK(getDecalFade(row, 0.5f * (std::cos(1.0471976f) + std::cos(1.3962634f)), 0.0f) == doctest::Approx(0.5f));
    CHECK(getDecalFade(row, -0.5f, 0.0f) == 0.0f);
    CHECK(getDecalFade(row, 1.0f, 10.0f) == doctest::Approx(1.0f));
    CHECK(getDecalFade(row, 1.0f, 20.0f) == doctest::Approx(0.5f));
    CHECK(getDecalFade(row, 1.0f, 31.0f) == 0.0f);
    // Without a distance fade it never fades.
    desc.fadeEnd = 0.0f;
    CHECK(getDecalFade(makeDecalRow(desc, 0, 0, 0, 0), 1.0f, 1.0e7f) == 1.0f);
    // A fade that starts where it ends is a cut: full at the start angle, even at 0.
    desc.angleFadeStart = 0.0f;
    desc.angleFadeEnd = 0.0f;
    CHECK(getDecalFade(makeDecalRow(desc, 0, 0, 0, 0), 1.0f, 0.0f) == 1.0f);
    // The row's weights stay in 0..1, so a decal never pushes a color or a normal past what it paints.
    desc.opacity = 2.0f;
    desc.tint = glm::vec4(-1.0f, 0.5f, 3.0f, 2.0f);
    desc.ormStrength = 4.0f;
    const gfx::Decal clamped = makeDecalRow(desc, 0, 0, 0, 0);
    CHECK(clamped.opacity == 1.0f);
    CHECK(clamped.tint == glm::vec4(0.0f, 0.5f, 1.0f, 1.0f));
    CHECK(clamped.ormStrength == 1.0f);
}

TEST_CASE("decals: a desc is checked")
{
    DecalDesc desc;
    CHECK(checkDecalDesc(desc) == nullptr);
    desc.halfExtents.y = 0.0f;
    CHECK(checkDecalDesc(desc) != nullptr);
    desc = {};
    desc.rotation = glm::quat(0.0f, 0.0f, 0.0f, 0.0f);
    CHECK(checkDecalDesc(desc) != nullptr);
    desc = {};
    desc.angleFadeStart = 1.4f;
    desc.angleFadeEnd = 1.2f;
    CHECK(checkDecalDesc(desc) != nullptr);
    desc = {};
    desc.angleFadeEnd = 2.0f;
    CHECK(checkDecalDesc(desc) != nullptr);
    desc = {};
    desc.fadeStart = 5.0f;
    desc.fadeEnd = 5.0f;
    CHECK(checkDecalDesc(desc) != nullptr);
    desc = {};
    desc.position.x = std::nan("");
    CHECK(checkDecalDesc(desc) != nullptr);
}
