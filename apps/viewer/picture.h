// clang-format off
#pragma once

#include "rasm/rasm.h"

#include "glm/glm.hpp"
#include "imgui.h"

namespace viewer
{

    // Where a perspective camera shows a point in the window, for lines and dots over the scan. Inside the engine's UI
    // callback only.
    struct Picture
    {
        glm::dmat4                          view;
        glm::dvec2                          middle;
        double                              scale;                              // pixels of one unit at a distance of one unit
        double                              nearZ;
    };

    Picture                                 getPicture(rasm::Engine& engine, rasm::CameraHandle camera);
    glm::dvec3                              toView(const Picture& picture, const glm::dvec3& position);
    glm::dvec2                              toWindow(const Picture& picture, const glm::dvec3& viewPosition);
    ImVec2                                  toImGui(const glm::dvec2& position);
    // Behind the UI, over the scan. The part behind the camera is left out.
    void                                    drawLine(const Picture& picture, const glm::dvec3& from, const glm::dvec3& to, ImU32 color);

}
// clang-format on
