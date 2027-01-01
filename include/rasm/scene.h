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

    // Fog in the scene's air: what is far fades into the light of the sky behind it. It is densest at the base height and
    // thins out above it. Models, areas, lines, map points, glyph chunks, particles and the sky have it; point clouds, map
    // labels and the camera's grid do not. Neither has a view that is orthographic, is cut by clip planes or shows a debug
    // view.
    struct SceneFog
    {
        bool                        enabled                             = false;
        float                       visibility                          = 1000.0f;  // meters at the base height after which a thing's contrast with the air is 5 %, as weather reports measure it
        float                       scaleHeight                         = 100.0f;   // meters up after which about a third of the fog is left; 0: the same at every height, so it hides all of the sky (skyAmount keeps it)
        double                      baseHeight                          = 0.0;      // along the up of the scene's environment (+Y without one)
        glm::vec3                   color                               = glm::vec3(1.0f);  // times the light in it; without an environment, or without fromSky, the fog's own linear color
        bool                        fromSky                             = true;     // lit by the scene's environment and its brightest directional light, so its color follows the sky and the sun; there is no fog while the environment loads
        float                       skyAmount                           = 1.0f;     // 0 to 1: how much of the fog in front of the sky is drawn

        bool                        operator==(const SceneFog&) const = default;
    };

    struct Scene
    {
        SceneHandle                 handle;
        std::vector<EntityHandle>   entities;
        std::vector<CameraHandle>   cameras;
        std::vector<LightHandle>    lights;
        SceneEnvironment            environment;
        SceneFog                    fog;
    };

    struct ShadowDesc
    {
        LightHandle                 light;
        uint32_t                    cascadeCount                        = 4;        // directional lights
        uint32_t                    size                                = 2048;     // texels of a cascade, a spot light's map or a cube's face; cascades lie two in a row in one texture
        float                       distance                            = 50.0f;    // from the camera (directional), or from the light
        float                       splitLambda                         = 0.7f;     // directional lights
        // Above 0 the shadow is sharp where the caster touches the surface and softer the farther away it is, as under a
        // light this large: a directional light's angle in radians (the sun's is 0.0093), or a spot or point light's
        // diameter in world units. 0: the same narrow edge everywhere, which costs less.
        float                       lightSize                           = 0.0f;

        bool                        operator==(const ShadowDesc&) const = default;
    };

    struct SceneShadow
    {
        LightHandle                 light;
        RenderTargetHandle          map;                                            // the cascades side by side, a spot light's map, or a point light's cube
        uint32_t                    cascadeCount                        = 0;        // the cascades in it; 1 for a spot or a point light, 0 without a shadow
        float                       distance                            = 0.0f;
        float                       splitLambda                         = 0.0f;
        float                       lightSize                           = 0.0f;     // ShadowDesc::lightSize

        bool                        operator==(const SceneShadow&) const = default;
    };

}
// clang-format on
