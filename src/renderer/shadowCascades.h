// clang-format off
#pragma once

#include "rasm/clipPlanes.h"

#include "glm/glm.hpp"

#include <cstdint>

namespace rasm
{

    struct ShadowCascade
    {
        glm::dmat4              view;                   // world space: each view moves it into its render space
        glm::mat4               projection;
    };

    // The one map that holds a light's cascades, side by side: its size and where a cascade starts, in cascades. The
    // shader finds them the same way (getCascadeTile in lib/shadow.slang).
    glm::uvec2                  getCascadeGrid(uint32_t count);
    glm::uvec2                  getCascadeCell(uint32_t count, uint32_t cascade);
    void                        getShadowSplits(float nearZ, float distance, float splitLambda, uint32_t count, float* splits);
    ShadowCascade               fitShadowCascade(const glm::mat4& cameraProjection, const glm::dmat4& cameraWorld, const glm::vec3& lightDirection, float nearDepth, float farDepth, uint32_t mapSize, float casterDistance);
    // The same for any sphere: what stands in it, and casters up to casterDistance in front of it.
    ShadowCascade               fitShadowBox(const glm::dvec3& center, float radius, const glm::vec3& lightDirection, uint32_t mapSize, float casterDistance);
    uint32_t                    getCasterPlanes(const glm::mat4& cameraProjection, const glm::mat4& cameraView, const glm::vec3& lightDirection, float nearDepth, float farDepth, float margin, glm::vec4 (&planes)[MAX_CLIP_PLANES]);

}
// clang-format on
