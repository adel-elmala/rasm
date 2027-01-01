// clang-format off
#pragma once

#include "rasm/light.h"
#include "rasm/scene.h"
#include "renderer/uberMaterialTypes.h"

namespace rasm
{

    // Whether a fog's values are in range (Renderer::setSceneFog).
    bool                checkFog(const SceneFog& fog);
    // Into sceneData's fog fields, for a camera at origin. orientation is the scene's environment's: its +Y is the fog's
    // up. sun is the light that shines into it (Renderer::findSun), or null. Runs after writeSceneEnvironment, whose light
    // the fog is lit by; pending is isEnvironmentPending's: a fog that waits for its light is not there yet.
    void                writeSceneFog(const SceneFog& fog, const glm::quat& orientation, const Light* sun, const glm::dvec3& origin, bool pending, gfx::SceneData& sceneData);

}
// clang-format on
