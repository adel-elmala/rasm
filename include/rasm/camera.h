// clang-format off
#pragma once

#include "rasm/cameraController.h"
#include "rasm/clipPlanes.h"
#include "rasm/grid.h"
#include "rasm/transform.h"

namespace rasm
{

    struct CameraProjection
    {
        enum class Type { PERSPECTIVE, ORTHOGRAPHIC };

        struct Perspective
        {
            float fovY;
            float aspect;
            float nearZ;
            float farZ;
        };

        struct Orthographic
        {
            float left;
            float right;
            float bottom;
            float top;
            float nearZ;
            float farZ;
        };

        Type type;
        union
        {
            Perspective     perspective;
            Orthographic    orthographic;
        };
    };

    // How a camera's views find the light that close surroundings hide (EngineConfig::ambientOcclusion).
    struct AmbientOcclusion
    {
        float               radius          = 0.5f;     // how far a surface looks for what hides its light, in world units
        float               strength        = 1.0f;     // 0 to 1: the share of the occlusion that counts; 0: its passes find nothing and cost next to nothing

        bool                operator==(const AmbientOcclusion&) const = default;
    };

    struct Camera
    {
        CameraProjection    projection;
        CameraRig           rig;                        // the controller, the rendered transform and the target it eases toward
        float               exposure        = 1.0f;
        float               bloomStrength   = 0.04f;    // the share of bloom in the tone-mapped image (addBloomPasses)
        AmbientOcclusion    ambientOcclusion = {};      // Renderer::setCameraAmbientOcclusion
        uint32_t            historyResets   = 0;        // resetCameraHistory counts up; a TAA pass that sees it change starts over
        Grid                grid            = {};       // drawn in every shaded view of this camera (Renderer::setCameraGrid)
        ClipPlanes          clipPlanes      = {};       // cut every shaded view of this camera (Renderer::setCameraClipPlanes)
    };

}
// clang-format on
