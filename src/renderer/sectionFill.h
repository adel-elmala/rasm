// clang-format off
#pragma once

#include "rasm/clipPlanes.h"

#include "glm/glm.hpp"

namespace rasm
{

    // Whether the numbers are finite and not below 0; logs what is wrong.
    bool        checkSectionFill(const SectionFill& fill);
    // The pixel of a width x height target that shows a point (w 1, in projectionView's space), less whole periods of
    // the hatch lines, so it is as exact at the far end of a large image. Zero for a point behind the camera.
    glm::vec2   getHatchOrigin(const glm::dmat4& projectionView, const glm::dvec3& point, uint32_t width, uint32_t height, float spacing);

}
// clang-format on
