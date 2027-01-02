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

    // How far a camera's views look for what hides the environment's light: roofs, walls, trees (EngineConfig::environmentShadows).
    struct EnvironmentShadows
    {
        float               distance        = 32.0f;    // how far around the camera they reach, in world units. The detail is 1/32 of it
        float               strength        = 0.8f;     // 0 to 1: the share of them that counts. The rest stands for the light of the lamps and the sun that walls send on

        bool                operator==(const EnvironmentShadows&) const = default;
    };

    // The camera finds its exposure from the image: what it shows comes to middle brightness, and the exposure follows over
    // time, as eyes do. Camera::exposure still counts, on top of it: 2 is one stop brighter than what it finds.
    struct AutoExposure
    {
        bool                enabled         = false;
        float               minimum         = 0.125f;   // the limits of the factor it finds: at most 3 stops darker and 3 stops brighter than 1
        float               maximum         = 8.0f;
        float               brightenSeconds = 1.0f;     // how fast a dark place gets brighter: after this time 63 % of the way is done; 0: at once
        float               darkenSeconds   = 0.3f;     // the same for a bright place that gets darker

        bool                operator==(const AutoExposure&) const = default;
    };

    struct Camera
    {
        CameraProjection    projection;
        CameraRig           rig;                        // the controller, the rendered transform and the target it eases toward
        float               exposure        = 1.0f;
        AutoExposure        autoExposure    = {};       // Renderer::setCameraAutoExposure
        float               meteredExposure = 1.0f;     // the factor auto exposure has reached; the renderer writes it
        float               bloomStrength   = 0.04f;    // the share of bloom in the tone-mapped image (addBloomPasses)
        AmbientOcclusion    ambientOcclusion = {};      // Renderer::setCameraAmbientOcclusion
        EnvironmentShadows  environmentShadows = {};    // Renderer::setCameraEnvironmentShadows
        uint32_t            historyResets   = 0;        // resetCameraHistory counts up; a TAA pass that sees it change starts over
        Grid                grid            = {};       // drawn in every shaded view of this camera (Renderer::setCameraGrid)
        ClipPlanes          clipPlanes      = {};       // cut every shaded view of this camera (Renderer::setCameraClipPlanes)
        SectionFill         sectionFill     = {};       // what the planes cut through (Renderer::setCameraSectionFill)
    };

}
// clang-format on
