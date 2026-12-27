// clang-format off
#pragma once

#include "glm/glm.hpp"

#include <cstdint>

namespace rasm
{

    constexpr uint32_t COLORMAP_SIZE = 256;

    enum class ColormapPreset : uint32_t
    {
        VIRIDIS,
        TURBO,
        MAGMA,
        INFERNO,
        PLASMA,
        CIVIDIS,
        GRAY,

        COUNT,
    };

    struct ScalarRange
    {
        float           min         = 0.0f;
        float           max         = 1.0f;
        bool            log         = false;        // both ends above 0
        bool            clamp       = true;         // false: values outside are not drawn
    };

    // The color of a preset at a position from 0 to 1, for a legend: linear, alpha 1.
    glm::vec4           getColormapColor(ColormapPreset preset, float position);

}
// clang-format on
