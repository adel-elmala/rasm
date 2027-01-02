// clang-format off
#pragma once

#include "glm/glm.hpp"
#include "glm/gtc/quaternion.hpp"

#include <cstdint>

namespace rasm
{

    constexpr uint32_t MAX_CLIP_PLANES = 8;

    // Cuts away the side its normal points away from.
    struct ClipPlane
    {
        glm::dvec3  point       = glm::dvec3(0.0);                  // world space: any point of the plane
        glm::vec3   normal      = glm::vec3(0.0f, 1.0f, 0.0f);      // toward the side that is kept; its length does not matter, but for 0

        bool        operator==(const ClipPlane&) const = default;
    };

    // The planes a camera's view is cut by (Renderer::setCameraClipPlanes): only what lies on the kept side of every one of
    // them is drawn, so together they keep one convex region. A mesh is cut at the pixel, a point or a label is kept or
    // dropped whole, by its centre or its anchor. Shadows, particles, the sky and the grid are not cut, and
    // Material::clipped takes a material out of it.
    struct ClipPlanes
    {
        uint32_t    count       = 0;                                // 0: nothing is cut
        ClipPlane   planes[MAX_CLIP_PLANES];

        bool        operator==(const ClipPlanes&) const = default;
    };

    // How a camera's clip planes show what they cut through (Renderer::setCameraSectionFill): the inside of every closed
    // mesh is filled with its material's base color, unlit, under hatch lines. Parts next to each other get lines of
    // another direction or spacing. A mesh is closed when its triangles leave no edge open, which a load finds out
    // (MeshGeometry::closed); an open one, and a MASK or BLEND material, stay hollow.
    struct SectionFill
    {
        bool        enabled         = false;
        glm::vec4   hatchColor      = glm::vec4(0.0f, 0.0f, 0.0f, 0.6f);    // linear; the alpha is how much of the fill a line covers
        float       hatchSpacing    = 10.0f;                                // pixels between two lines; 0: a plain fill
        float       hatchWidth      = 1.25f;                                // pixels

        bool        operator==(const SectionFill&) const = default;
    };

    // The six planes that keep the inside of a box: halfSize along its own X, Y and Z axes from center.
    ClipPlanes makeClipBox(const glm::dvec3& center, const glm::dvec3& halfSize, const glm::quat& orientation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f));

}
// clang-format on
