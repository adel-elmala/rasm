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

    void                        getShadowSplits(float nearZ, float distance, float splitLambda, uint32_t count, float* splits);
    ShadowCascade               fitShadowCascade(const glm::mat4& cameraProjection, const glm::dmat4& cameraWorld, const glm::vec3& lightDirection, float nearDepth, float farDepth, uint32_t mapSize, float casterDistance);
    uint32_t                    getCasterPlanes(const glm::mat4& cameraProjection, const glm::mat4& cameraView, const glm::vec3& lightDirection, float nearDepth, float farDepth, float margin, glm::vec4 (&planes)[MAX_CLIP_PLANES]);

}
// clang-format on
