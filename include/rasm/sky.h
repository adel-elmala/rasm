// clang-format off
#pragma once

#include "glm/glm.hpp"

namespace rasm
{

    // The sky of a planet like the Earth: what its air does to the sun's light. Renderer::createSky makes an environment of
    // it, which a scene takes as it takes a loaded one.
    struct SkyDesc
    {
        glm::vec3                       sunDirection    = glm::vec3(0.5f, 0.5f, -0.7f); // from the ground to the sun, any length, in the environment's frame (+Y up); a light shines the other way
        float                           sunIntensity    = 3.0f;                         // the sun's light before the air takes its part, as Light::intensity
        float                           altitude        = 0.0f;                         // m above the ground, where the sky is seen from
        float                           haze            = 1.0f;                         // dust and water in the air: 0 none, 1 a clear day, 10 a hazy one
        glm::vec3                       groundColor     = glm::vec3(0.3f);              // linear: the ground under the horizon, which lights the scene from below
        bool                            sunDisk         = true;                         // show the sun itself

        bool                            operator==(const SkyDesc&) const = default;
    };

    // The color of the sunlight that reaches altitude: near white at noon, red at the horizon, black once the sun has set.
    // For a directional light of intensity sunIntensity that shines along -sunDirection.
    glm::vec3                       getSunColor(const SkyDesc& desc);

}
// clang-format on
