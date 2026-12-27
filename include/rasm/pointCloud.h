// clang-format off
#pragma once

#include "rasm/mesh.h"

#include "glm/glm.hpp"

#include <cstdint>

namespace rasm
{

    constexpr uint32_t MAX_POINT_CHUNK_POINTS = 1u << 16;
    constexpr uint32_t MAX_POINT_SCALARS      = 3;

    struct PointCloudChunkDesc
    {
        const glm::vec3*    positions   = nullptr;      // offsets from the entity's origin
        const uint32_t*     colors      = nullptr;      // RGB8 in RGBA8, sRGB-encoded (packVertexColor), alpha ignored; null: none
        const float*        scalars     = nullptr;      // scalarCount for each point, one point after another; null: none
        uint32_t            count       = 0;
        float               spacing     = 0.0f;         // between neighbouring points, for PointSizeMode::ADAPTIVE; 0: measured
        uint32_t            scalarCount = 1;            // up to MAX_POINT_SCALARS, of which PointMaterial::scalar picks one. More than 1: 4 B more a point
    };

    struct PointChunkLod
    {
        float               drawn       = 1.0f;         // the share of its points drawn
        float               finer[8]    = {};           // per octant of its entity's space (x >= 0: 1, y >= 0: 2, z >= 0: 4): a finer chunk's drawn share there
    };

    MeshBuild           buildPointCloudChunk(const PointCloudChunkDesc& desc);
    // What a chunk without a spacing gets: about 1.2 times the mean distance between neighbours on a surface. 0 for fewer
    // than 2 points. A few points at the edge of a cloud measure far apart: cap a node's spacing at its parent's.
    float               measurePointSpacing(const glm::vec3* positions, uint32_t count);

}
// clang-format on
