// clang-format off
#pragma once

#include "scan.h"

#include "glm/glm.hpp"

#include <cstdint>
#include <string>

namespace viewer
{

    // What a scan's points are colored by.
    enum class ColorMode : uint32_t
    {
        OWN,                                                                // the file's colors
        HEIGHT,
        INTENSITY,                                                          // how much of the laser's light came back
        CLASS,                                                              // what the point is: ground, a building, ...

        COUNT,
    };

    const char*                             getColorModeName(ColorMode mode);
    // Whether the scan has something to show in this mode.
    bool                                    hasColorMode(const ScanFacts& scan, ColorMode mode);
    // Its own colors when it has some, else by height.
    ColorMode                               getFirstColorMode(const ScanFacts& scan);

    // The LAS specification's classes, 0 to 255.
    std::string                             getClassName(uint32_t pointClass);
    glm::vec4                               getClassColor(uint32_t pointClass); // linear RGB, alpha 1

    // A linear color as the scene shows it, after the tone map (shaders/lib/agx.slang): the legend's colors.
    glm::vec4                               getShownColor(const glm::vec4& color);

    // "m" or "ft", empty when the file does not say.
    const char*                             getHeightUnitName(const ScanFacts& scan);

}
// clang-format on
