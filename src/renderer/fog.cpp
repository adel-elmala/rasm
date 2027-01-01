#include "renderer/fog.h"

#include "rasm/renderer.h"
#include "rasm/types.h"

#include "glm/gtc/constants.hpp"

#include <cmath>

namespace rasm
{
    namespace
    {
        // The visibility of weather reports is where 5 % of a thing's contrast with the air is left (the WMO's
        // meteorological optical range): -ln(0.05).
        constexpr float DEPTH_AT_VISIBILITY = 2.9957323f;
    }

    bool checkFog(const SceneFog &fog)
    {
        return std::isfinite(fog.visibility) && fog.visibility > 0.0f && std::isfinite(fog.scaleHeight) && fog.scaleHeight >= 0.0f && std::isfinite(fog.baseHeight) &&
               std::isfinite(fog.color.x + fog.color.y + fog.color.z) && glm::all(glm::greaterThanEqual(fog.color, glm::vec3(0.0f))) && fog.skyAmount >= 0.0f && fog.skyAmount <= 1.0f;
    }

    void writeSceneFog(const SceneFog &fog, const glm::quat &orientation, const Light *sun, const glm::dvec3 &origin, bool pending, gfx::SceneData &sceneData)
    {
        // The height in doubles: a camera far from the world's origin, or on a globe, is meters over a base of millions.
        const glm::dvec3 up = glm::normalize(glm::dquat(orientation)) * glm::dvec3(0.0, 1.0, 0.0);
        sceneData.fogColor = fog.color;
        const bool dark = pending && fog.fromSky;
        sceneData.fogDensity = dark ? 0.0f : DEPTH_AT_VISIBILITY / fog.visibility;
        sceneData.fogUp = glm::vec3(up);
        sceneData.fogFalloff = fog.scaleHeight > 0.0f ? 1.0f / fog.scaleHeight : 0.0f;
        sceneData.fogHeight = static_cast<float>(glm::dot(up, origin) - fog.baseHeight);
        sceneData.fogSky = fog.skyAmount;
        sceneData.fogFromSky = fog.fromSky && sceneData.environmentSpecular != INVALID_TEXTURE_INDEX ? 1 : 0;
        // The sphere has 4 pi of directions, and a drop takes nothing away.
        const bool lit = sceneData.fogFromSky != 0 && sun != nullptr;
        sceneData.fogSunDirection = lit ? -glm::normalize(sun->direction) : glm::vec3(0.0f);
        sceneData.fogSunLight = lit ? sun->color * (sun->intensity / (4.0f * glm::pi<float>())) : glm::vec3(0.0f);
    }

    // The scene's brightest directional light, or null.
    const Light *Renderer::findSun(const Scene &scene) const
    {
        const Light *sun = nullptr;
        float brightest = 0.0f;
        for (const LightHandle handle : scene.lights)
        {
            const Light &light = registry.lights[handle.index];
            const float brightness = light.type == LightType::DIRECTIONAL ? light.intensity * (light.color.x + light.color.y + light.color.z) : 0.0f;
            if (brightness > brightest)
            {
                brightest = brightness;
                sun = &light;
            }
        }
        return sun;
    }
}
