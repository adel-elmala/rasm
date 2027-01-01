// clang-format off
#pragma once

#include "rasm/types.h"
#include "rasm/entity.h"
#include "rasm/light.h"

#include "glm/gtc/quaternion.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace rasm
{

    constexpr uint32_t  MAX_ENTITIES_PER_SCENE      = MAX_ENTITIES;
    constexpr uint32_t  MAX_CAMERAS_PER_SCENE       = 32;
    constexpr uint32_t  MAX_SCENES                  = 16;
    constexpr uint32_t  MAX_SCENE_VIEWS             = 32;
    constexpr uint32_t  MAX_SHADOW_CASCADES         = 4;
    constexpr uint32_t  MAX_VIEW_SHADOWS            = 4;

    struct SceneEnvironment
    {
        EnvironmentHandle           environment;                                    // invalid: none, a small constant ambient
        float                       intensity                           = 1.0f;     // scales its light and its sky
        float                       rotation                            = 0.0f;     // radians around +Y, counter-clockwise seen from above
        bool                        sky                                 = true;     // draw it behind the scene
        glm::quat                   orientation                         = glm::identity<glm::quat>();   // its frame in the world, after rotation: its +Y is the sky's up (a globe's local up)

        bool                        operator==(const SceneEnvironment&) const = default;
    };

    struct Scene
    {
        SceneHandle                 handle;
        std::vector<EntityHandle>   entities;
        std::vector<CameraHandle>   cameras;
        std::vector<LightHandle>    lights;
        SceneEnvironment            environment;
    };

    struct ShadowDesc
    {
        LightHandle                 light;
        uint32_t                    cascadeCount                        = 4;        // directional lights
        uint32_t                    size                                = 2048;     // texels of a cascade, a spot light's map or a cube's face; cascades lie two in a row in one texture
        float                       distance                            = 50.0f;    // from the camera (directional), or from the light
        float                       splitLambda                         = 0.7f;     // directional lights

        bool                        operator==(const ShadowDesc&) const = default;
    };

    struct SceneShadow
    {
        LightHandle                 light;
        RenderTargetHandle          map;                                            // the cascades side by side, a spot light's map, or a point light's cube
        uint32_t                    cascadeCount                        = 0;        // the cascades in it; 1 for a spot or a point light, 0 without a shadow
        float                       distance                            = 0.0f;
        float                       splitLambda                         = 0.0f;

        bool                        operator==(const SceneShadow&) const = default;
    };

}
// clang-format on
