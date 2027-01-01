#include "assets/meshLod.h"

#include "meshoptimizer.h"
#include "tracy/Tracy.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numeric>
#include <utility>
#include <vector>

namespace rasm
{
    namespace
    {
        // Below this many triangles a coarser level saves too little to be worth its indices.
        constexpr size_t MIN_LOD_TRIANGLES = 1024;
        constexpr size_t MIN_LAST_LOD_TRIANGLES = 64;
        // How much a normal counts against a position, chosen by measuring: the smallest weight whose pictures come close
        // to the full meshes'. Without it a cloth's shallow folds vanish close to the camera (B65).
        constexpr float NORMAL_WEIGHTS[3] = {0.1f, 0.1f, 0.1f};
        // A level with at most 1 / MEASURED_LEVEL of LOD 0's triangles has its error measured too, from this many of LOD 0's
        // vertices.
        constexpr size_t MEASURED_LEVEL = 8;
        constexpr size_t MEASURED_VERTICES = 128;
        // meshopt_generateVertexRemapMulti compares at most 16 streams: the vertex, its color, its skin and one per
        // morph target.
        constexpr size_t MAX_WELD_STREAMS = 16;

        // Simplification only collapses edges between triangles that share vertices, and OBJ import gives every
        // corner its own vertex, so identical vertices are merged first. A vertex is identical only with the same
        // color, the same joints and weights and the same morph deltas too, when the mesh has them. Returns false when
        // the mesh has more morph targets than the streams can compare, and is not welded.
        bool weldVertices(ObjRaw &raw)
        {
            const size_t vertexCount = raw.vertices.size();
            const size_t morphTargets = raw.morphs.empty() ? 0 : raw.morphTargetCount;
            if (3 + morphTargets > MAX_WELD_STREAMS)
                return false;
            meshopt_Stream streams[MAX_WELD_STREAMS] = {{raw.vertices.data(), sizeof(Vertex), sizeof(Vertex)}};
            size_t streamCount = 1;
            if (!raw.colors.empty())
                streams[streamCount++] = {raw.colors.data(), sizeof(uint32_t), sizeof(uint32_t)};
            if (!raw.skin.empty())
                streams[streamCount++] = {raw.skin.data(), sizeof(SkinVertex), sizeof(SkinVertex)};
            for (size_t t = 0; t < morphTargets; ++t)
                streams[streamCount++] = {raw.morphs.data() + t * vertexCount, sizeof(MorphDelta), sizeof(MorphDelta)};
            std::vector<uint32_t> remap(vertexCount);
            const size_t uniqueCount = meshopt_generateVertexRemapMulti(remap.data(), raw.indices.data(), raw.indices.size(), vertexCount, streams, streamCount);
            if (uniqueCount == vertexCount)
                return true;

            std::vector<Vertex> vertices(uniqueCount);
            meshopt_remapVertexBuffer(vertices.data(), raw.vertices.data(), raw.vertices.size(), sizeof(Vertex), remap.data());
            meshopt_remapIndexBuffer(raw.indices.data(), raw.indices.data(), raw.indices.size(), remap.data());
            raw.vertices = std::move(vertices);
            if (!raw.colors.empty())
            {
                std::vector<uint32_t> colors(uniqueCount);
                meshopt_remapVertexBuffer(colors.data(), raw.colors.data(), raw.colors.size(), sizeof(uint32_t), remap.data());
                raw.colors = std::move(colors);
            }
            if (!raw.skin.empty())
            {
                std::vector<SkinVertex> skin(uniqueCount);
                meshopt_remapVertexBuffer(skin.data(), raw.skin.data(), raw.skin.size(), sizeof(SkinVertex), remap.data());
                raw.skin = std::move(skin);
            }
            if (morphTargets > 0)
            {
                std::vector<MorphDelta> morphs(morphTargets * uniqueCount);
                for (size_t t = 0; t < morphTargets; ++t)
                    meshopt_remapVertexBuffer(morphs.data() + t * uniqueCount, raw.morphs.data() + t * vertexCount, vertexCount, sizeof(MorphDelta), remap.data());
                raw.morphs = std::move(morphs);
            }
            return true;
        }

        // The normals as the lighting reads them: of length 1, and 0 for one that is missing or not a number, which the
        // simplifier would take for an error of 0.
        std::vector<glm::vec3> getUnitNormals(const std::vector<Vertex> &vertices)
        {
            std::vector<glm::vec3> normals(vertices.size(), glm::vec3(0.0f));
            for (size_t i = 0; i < vertices.size(); ++i)
            {
                const float length = glm::length(vertices[i].normal);
                if (length > 0.0f && std::isfinite(length))
                    normals[i] = vertices[i].normal / length;
            }
            return normals;
        }

        // The distance from p to the nearest point of the triangle abc, which is a corner, on an edge or inside (Ericson,
        // "Real-Time Collision Detection", 5.1.5).
        float getTriangleDistance(const glm::vec3 &p, const glm::vec3 &a, const glm::vec3 &b, const glm::vec3 &c)
        {
            const glm::vec3 ab = b - a;
            const glm::vec3 ac = c - a;
            const float abA = glm::dot(ab, p - a);
            const float acA = glm::dot(ac, p - a);
            if (abA <= 0.0f && acA <= 0.0f)
                return glm::distance(p, a);
            const float abB = glm::dot(ab, p - b);
            const float acB = glm::dot(ac, p - b);
            if (abB >= 0.0f && acB <= abB)
                return glm::distance(p, b);
            const float areaC = abA * acB - abB * acA;
            if (areaC <= 0.0f && abA >= 0.0f && abB <= 0.0f)
                return glm::distance(p, a + ab * (abA / (abA - abB)));
            const float abC = glm::dot(ab, p - c);
            const float acC = glm::dot(ac, p - c);
            if (acC >= 0.0f && abC <= acC)
                return glm::distance(p, c);
            const float areaB = abC * acA - abA * acC;
            if (areaB <= 0.0f && acA >= 0.0f && acC <= 0.0f)
                return glm::distance(p, a + ac * (acA / (acA - acC)));
            const float areaA = abB * acC - abC * acB;
            if (areaA <= 0.0f && acB >= abB && abC >= acC)
                return glm::distance(p, b + (c - b) * ((acB - abB) / ((acB - abB) + (abC - acC))));
            const glm::vec3 normal = glm::cross(ab, ac);
            return std::abs(glm::dot(normal, p - a)) / glm::length(normal);
        }

        // For each vertex, the size of its part: the diagonal of the box around the triangles that hang together with it.
        std::vector<float> getPartSizes(const std::vector<Vertex> &vertices, const std::vector<uint32_t> &indices)
        {
            // Vertices at one place are one point, whatever their normals. Each point's parent leads to its part's root.
            const meshopt_Stream positions = {&vertices[0].pos, sizeof(glm::vec3), sizeof(Vertex)};
            std::vector<uint32_t> points(vertices.size());
            meshopt_generateVertexRemapMulti(points.data(), nullptr, vertices.size(), vertices.size(), &positions, 1);
            std::vector<uint32_t> parents(vertices.size());
            std::iota(parents.begin(), parents.end(), 0u);
            const auto findPart = [&points, &parents](uint32_t vertex)
            {
                uint32_t point = points[vertex];
                while (parents[point] != point)
                    point = parents[point] = parents[parents[point]];
                return point;
            };
            for (size_t i = 0; i < indices.size(); ++i)
                parents[findPart(indices[i])] = findPart(indices[i - i % 3]);

            std::vector<glm::vec3> low(vertices.size(), glm::vec3(std::numeric_limits<float>::max()));
            std::vector<glm::vec3> high(vertices.size(), glm::vec3(std::numeric_limits<float>::lowest()));
            for (uint32_t i = 0; i < vertices.size(); ++i)
            {
                const uint32_t part = findPart(i);
                low[part] = glm::min(low[part], vertices[i].pos);
                high[part] = glm::max(high[part], vertices[i].pos);
            }
            std::vector<float> sizes(vertices.size());
            for (uint32_t i = 0; i < vertices.size(); ++i)
                sizes[i] = glm::distance(low[findPart(i)], high[findPart(i)]);
            return sizes;
        }

        // How wrong a level is at LOD 0's vertices, at worst, from MEASURED_VERTICES of them: each one's distance to the
        // level's surface. A part that is gone is at most as wrong as it was large.
        float measureLevelError(const std::vector<Vertex> &vertices, const std::vector<float> &partSizes, const std::vector<uint32_t> &indices)
        {
            float worst = 0.0f;
            const size_t step = std::max<size_t>(1, vertices.size() / MEASURED_VERTICES);
            for (size_t i = step / 2; i < vertices.size(); i += step)
            {
                float nearest = partSizes[i];
                for (size_t t = 0; t < indices.size() && nearest > worst; t += 3)
                    nearest = std::min(nearest, getTriangleDistance(vertices[i].pos, vertices[indices[t]].pos, vertices[indices[t + 1]].pos, vertices[indices[t + 2]].pos));
                worst = std::max(worst, nearest);
            }
            return worst;
        }
    }

    // Each level has about half the triangles of the one before and reuses the mesh's vertices, so the levels
    // cost only their indices. A level is simplified from the one before; its error is the root of the sum of the squares
    // of the steps' errors: how far the surface moves from LOD 0, and how far its normals turn (NORMAL_WEIGHTS). The steps
    // move the surface in directions that have nothing to do with each other, so their plain sum is too large, the more
    // so the coarser the level. The simplifier does not see a thin part, such as a strap, that collapses along its own
    // surface, so a coarse level's distance to LOD 0 is measured too, and the larger one counts. Open borders stay as
    // they are: sub-meshes that meet along one pick their LODs on their own, and the seam must not crack. The levels
    // are simplified in the base shape, without the weights of a skin or the deltas of morph targets (D29).
    void buildMeshLods(ObjRaw &raw)
    {
        ZoneScoped;

        raw.lods.clear();
        if (raw.indices.size() < MIN_LOD_TRIANGLES * 3)
            return;
        if (!weldVertices(raw))
            return;

        const std::vector<glm::vec3> normals = getUnitNormals(raw.vertices);
        // previous points into raw.lods, so it must not reallocate.
        raw.lods.reserve(MAX_MESH_LODS - 1);
        const std::vector<uint32_t> *previous = &raw.indices;
        std::vector<float> partSizes;
        float squares = 0.0f;
        float error = 0.0f;
        while (raw.lods.size() + 1 < MAX_MESH_LODS)
        {
            const size_t target = previous->size() / 6 * 3;
            if (target < MIN_LAST_LOD_TRIANGLES * 3)
                break;

            MeshLod lod;
            lod.indices.resize(previous->size());
            float stepError = 0.0f;
            // Sparse: a coarse level uses few of the vertices, so the work follows its indices, not the vertex count.
            const unsigned int options = meshopt_SimplifyLockBorder | meshopt_SimplifySparse | meshopt_SimplifyErrorAbsolute;
            const size_t count = meshopt_simplifyWithAttributes(lod.indices.data(), previous->data(), previous->size(),
                                                                &raw.vertices[0].pos.x, raw.vertices.size(), sizeof(Vertex),
                                                                &normals[0].x, sizeof(glm::vec3), NORMAL_WEIGHTS, 3, nullptr,
                                                                target, std::numeric_limits<float>::max(), options, &stepError);
            // A level that removes under a tenth of the triangles is not worth drawing instead of the one before.
            if (count == 0 || count * 10 > previous->size() * 9)
                break;

            lod.indices.resize(count);
            lod.indices.shrink_to_fit();
            meshopt_optimizeVertexCache(lod.indices.data(), lod.indices.data(), count, raw.vertices.size());
            squares += stepError * stepError;
            error = std::max(error, std::sqrt(squares));
            if (count * MEASURED_LEVEL <= raw.indices.size())
            {
                if (partSizes.empty())
                    partSizes = getPartSizes(raw.vertices, raw.indices);
                error = std::max(error, measureLevelError(raw.vertices, partSizes, lod.indices));
            }
            lod.error = error;
            raw.lods.push_back(std::move(lod));
            previous = &raw.lods.back().indices;
        }
    }
}
