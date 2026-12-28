#include "picture.h"

#include <cmath>
#include <utility>

namespace viewer
{
    Picture getPicture(rasm::Engine &engine, rasm::CameraHandle camera)
    {
        const rasm::CameraProjection projection = engine.getCameraProjection(camera);
        const ImGuiViewport *window = ImGui::GetMainViewport();
        return {.view = engine.getViewMatrix(camera),
                .middle = glm::dvec2(static_cast<double>(window->Pos.x + 0.5f * window->Size.x), static_cast<double>(window->Pos.y + 0.5f * window->Size.y)),
                .scale = 0.5 * static_cast<double>(window->Size.y) / std::tan(glm::radians(0.5 * static_cast<double>(projection.perspective.fovY))),
                .nearZ = static_cast<double>(projection.perspective.nearZ)};
    }

    glm::dvec2 toWindow(const Picture &picture, const glm::dvec3 &viewPosition)
    {
        return picture.middle + picture.scale / -viewPosition.z * glm::dvec2(viewPosition.x, -viewPosition.y);
    }

    glm::dvec3 toView(const Picture &picture, const glm::dvec3 &position)
    {
        return glm::dvec3(picture.view * glm::dvec4(position, 1.0));
    }

    ImVec2 toImGui(const glm::dvec2 &position)
    {
        return ImVec2(static_cast<float>(position.x), static_cast<float>(position.y));
    }

    void drawLine(const Picture &picture, const glm::dvec3 &from, const glm::dvec3 &to, ImU32 color)
    {
        glm::dvec3 a = toView(picture, from);
        glm::dvec3 b = toView(picture, to);
        if (a.z > b.z)
            std::swap(a, b); // a is the farther one
        if (a.z > -picture.nearZ)
            return;
        if (b.z > -picture.nearZ)
            b = glm::mix(a, b, (-picture.nearZ - a.z) / (b.z - a.z));
        ImGui::GetBackgroundDrawList()->AddLine(toImGui(toWindow(picture, a)), toImGui(toWindow(picture, b)), color, 1.5f * ImGui::GetStyle().FontScaleDpi);
    }
}
