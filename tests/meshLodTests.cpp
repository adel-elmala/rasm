#include "assets/meshLod.h"

#include "doctest/doctest.h"

#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

namespace
{
    // A bumpy grid of size x size quads, with every triangle corner its own vertex, as OBJ import makes it.
    rasm::ObjRaw makeUnweldedGrid(uint32_t size)
    {
        rasm::ObjRaw raw;
        auto corner = [&](uint32_t x, uint32_t y)
        {
            rasm::Vertex vertex{};
            vertex.pos = {static_cast<float>(x), 0.1f * std::sin(static_cast<float>(x)) * std::cos(static_cast<float>(y)), static_cast<float>(y)};
            vertex.normal = {0.0f, 1.0f, 0.0f};
            raw.indices.push_back(static_cast<uint32_t>(raw.vertices.size()));
            raw.vertices.push_back(vertex);
        };
        for (uint32_t y = 0; y < size; ++y)
        {
            for (uint32_t x = 0; x < size; ++x)
            {
                corner(x, y);
                corner(x, y + 1);
                corner(x + 1, y);
                corner(x + 1, y);
                corner(x, y + 1);
                corner(x + 1, y + 1);
            }
        }
        return raw;
    }
}

TEST_CASE("a large mesh gets a chain of coarser LODs that share its welded vertices")
{
    rasm::ObjRaw raw = makeUnweldedGrid(64);
    const size_t indexCount = raw.indices.size();
    rasm::buildMeshLods(raw);

    CHECK(raw.vertices.size() == 65 * 65);
    CHECK(raw.indices.size() == indexCount);
    REQUIRE(!raw.lods.empty());
    CHECK(raw.lods.size() < rasm::MAX_MESH_LODS);

    size_t previousCount = raw.indices.size();
    float previousError = 0.0f;
    for (const auto &lod : raw.lods)
    {
        CHECK(lod.indices.size() % 3 == 0);
        CHECK(lod.indices.size() < previousCount);
        CHECK(lod.error >= previousError);
        for (uint32_t index : lod.indices)
            REQUIRE(index < raw.vertices.size());
        previousCount = lod.indices.size();
        previousError = lod.error;
    }
}

TEST_CASE("every LOD keeps the mesh's open border, so neighbouring sub-meshes meet at any LOD")
{
    rasm::ObjRaw raw = makeUnweldedGrid(64);
    rasm::buildMeshLods(raw);
    REQUIRE(!raw.lods.empty());

    for (const auto &lod : raw.lods)
    {
        std::vector<bool> used(raw.vertices.size(), false);
        for (uint32_t index : lod.indices)
            used[index] = true;
        for (size_t i = 0; i < raw.vertices.size(); ++i)
        {
            const glm::vec3 pos = raw.vertices[i].pos;
            if (pos.x == 0.0f || pos.x == 64.0f || pos.z == 0.0f || pos.z == 64.0f)
                REQUIRE(used[i]);
        }
    }
}

TEST_CASE("a LOD that loses the shading of a flat surface has an error (B65)")
{
    rasm::ObjRaw flat = makeUnweldedGrid(64);
    for (rasm::Vertex &vertex : flat.vertices)
        vertex.pos.y = 0.0f;
    // The same surface, lit as one with folds, like a cloth whose folds are too shallow to see in its outline.
    rasm::ObjRaw folded = flat;
    for (rasm::Vertex &vertex : folded.vertices)
        vertex.normal = glm::normalize(glm::vec3{0.5f * std::sin(vertex.pos.x), 1.0f, 0.0f});
    rasm::buildMeshLods(flat);
    rasm::buildMeshLods(folded);

    // The positions are the same, so the normals make the difference. Beyond LOD 4 the locked border does.
    REQUIRE(flat.lods.size() >= 4);
    REQUIRE(folded.lods.size() >= 4);
    CHECK(folded.lods[3].error > 2.0f * flat.lods[3].error);
}

TEST_CASE("normals that are not numbers, or not of length 1, do not change the LODs' errors")
{
    rasm::ObjRaw missing = makeUnweldedGrid(64);
    rasm::ObjRaw broken = missing;
    rasm::ObjRaw unit = missing;
    rasm::ObjRaw scaled = missing;
    for (size_t i = 0; i < missing.vertices.size(); ++i)
    {
        const glm::vec3 normal = glm::normalize(glm::vec3{0.5f * std::sin(missing.vertices[i].pos.x), 1.0f, 0.0f});
        missing.vertices[i].normal = glm::vec3(0.0f);
        broken.vertices[i].normal = glm::vec3(std::numeric_limits<float>::quiet_NaN());
        unit.vertices[i].normal = normal;
        scaled.vertices[i].normal = 1000.0f * normal;
    }
    rasm::buildMeshLods(missing);
    rasm::buildMeshLods(broken);
    rasm::buildMeshLods(unit);
    rasm::buildMeshLods(scaled);

    REQUIRE(!missing.lods.empty());
    REQUIRE(broken.lods.size() == missing.lods.size());
    CHECK(broken.lods.back().error == doctest::Approx(missing.lods.back().error));
    REQUIRE(scaled.lods.size() >= 4);
    CHECK(scaled.lods[3].error == doctest::Approx(unit.lods[3].error).epsilon(0.05));
}

TEST_CASE("a small mesh gets no LODs and keeps its vertices")
{
    rasm::ObjRaw raw = makeUnweldedGrid(4);
    const size_t vertexCount = raw.vertices.size();
    rasm::buildMeshLods(raw);

    CHECK(raw.lods.empty());
    CHECK(raw.vertices.size() == vertexCount);
}
