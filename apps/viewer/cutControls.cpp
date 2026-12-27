#include "cutControls.h"

#include "imgui.h"

#include "glm/glm.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <utility>

namespace viewer
{
    namespace
    {
        constexpr ImU32 BOX_COLOR = IM_COL32(255, 196, 64, 255);
        constexpr ImU32 PLANE_COLOR = IM_COL32(96, 200, 255, 255);
        constexpr ImU32 HANDLE_EDGE_COLOR = IM_COL32(20, 22, 26, 255);
        // A side seen almost along its axis moves too far for a pixel of the mouse: its handle is not there.
        constexpr double SMALLEST_PIXELS = 8.0;

        // The window's picture of a point.
        struct Picture
        {
            glm::dmat4 view;
            glm::dvec2 middle;
            double scale; // pixels of one unit at a distance of one unit
            double nearZ;
        };
    }

    namespace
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

        // A dot to drag, in a window of its own, so that the camera does not get the mouse. The mouse's movement in pixels,
        // 0 while it is not held.
        glm::dvec2 dragHandle(const Picture &picture, const char *name, const glm::dvec3 &position, ImU32 color)
        {
            const glm::dvec3 viewPosition = toView(picture, position);
            if (viewPosition.z > -picture.nearZ)
                return glm::dvec2(0.0);
            const float scale = ImGui::GetStyle().FontScaleDpi;
            const ImVec2 at = toImGui(toWindow(picture, viewPosition));
            const ImVec2 size(24.0f * scale, 24.0f * scale);
            ImGui::SetNextWindowPos(ImVec2(at.x - 0.5f * size.x, at.y - 0.5f * size.y), ImGuiCond_Always);
            ImGui::SetNextWindowSize(size);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(1.0f, 1.0f));
            ImGui::Begin(name, nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoBringToFrontOnFocus);
            ImGui::PopStyleVar(2);
            ImGui::InvisibleButton("##drag", size);
            const bool held = ImGui::IsItemActive();
            // The frame of the press also has the pointer's way to the handle: all of it at once on a touch screen.
            const bool pressed = ImGui::IsItemActivated();
            const float radius = (held || ImGui::IsItemHovered() ? 8.0f : 6.0f) * scale;
            ImGui::GetWindowDrawList()->AddCircleFilled(at, radius + 1.5f * scale, HANDLE_EDGE_COLOR);
            ImGui::GetWindowDrawList()->AddCircleFilled(at, radius, color);
            ImGui::End();
            const ImVec2 moved = ImGui::GetIO().MouseDelta;
            return held && !pressed ? glm::dvec2(static_cast<double>(moved.x), static_cast<double>(moved.y)) : glm::dvec2(0.0);
        }

        // Which way a step along an axis goes in the window, in pixels per unit.
        glm::dvec2 getWindowStep(const Picture &picture, const glm::dvec3 &position, const glm::dvec3 &axis)
        {
            const glm::dvec3 at = toView(picture, position);
            const double step = 0.001 * -at.z;
            return (toWindow(picture, toView(picture, position + step * axis)) - toWindow(picture, at)) / step;
        }

        // A handle that moves along an axis only: how far it was dragged. size says how large the thing is it belongs to.
        double dragAlong(const Picture &picture, const char *name, const glm::dvec3 &position, const glm::dvec3 &axis, double size, ImU32 color)
        {
            if (toView(picture, position).z > -picture.nearZ)
                return 0.0;
            const glm::dvec2 step = getWindowStep(picture, position, axis);
            if (glm::length(step) * size < SMALLEST_PIXELS)
                return 0.0;
            return glm::dot(dragHandle(picture, name, position, color), step) / glm::dot(step, step);
        }

        // A length in the file's unit, dragged in steps that fit the scan.
        bool dragLength(const char *label, double &value, double smallest, double largest, const ScanFacts &scan)
        {
            return ImGui::DragScalar(label, ImGuiDataType_Double, &value, static_cast<float>(0.002 * scan.viewRadius), &smallest, &largest, "%.1f", ImGuiSliderFlags_AlwaysClamp);
        }

        void drawBoxNumbers(Cut &cut, const ScanFacts &scan)
        {
            const double smallest = 0.001 * scan.viewRadius;
            const double largest = 4.0 * scan.viewRadius;
            for (int axis = 0; axis < 2; ++axis)
            {
                double size = 2.0 * cut.boxHalfSize[axis];
                if (dragLength(axis == 0 ? "Width" : "Length", size, smallest, largest, scan))
                    cut.boxHalfSize[axis] = 0.5 * size;
            }
            const double middle = getHeight(scan, scan.viewCenter);
            double bottom = middle + cut.boxCenter.z - cut.boxHalfSize.z;
            double top = middle + cut.boxCenter.z + cut.boxHalfSize.z;
            bool changed = dragLength("Lowest", bottom, middle - largest, top - smallest, scan);
            changed = dragLength("Highest", top, bottom + smallest, middle + largest, scan) || changed;
            if (changed)
            {
                cut.boxCenter.z = 0.5 * (bottom + top) - middle;
                cut.boxHalfSize.z = 0.5 * (top - bottom);
            }
            ImGui::SliderFloat("Turn", &cut.boxTurn, -90.0f, 90.0f, "%.0f deg", ImGuiSliderFlags_AlwaysClamp);
        }

        void drawPlaneNumbers(Cut &cut, const ScanFacts &scan)
        {
            const double reach = 2.0 * scan.viewRadius;
            dragLength("Move", cut.planeOffset, -reach, reach, scan);
            ImGui::SliderFloat("Turn", &cut.planeTurn, -180.0f, 180.0f, "%.0f deg", ImGuiSliderFlags_AlwaysClamp);
            ImGui::SliderFloat("Tilt", &cut.planeTilt, 0.0f, 90.0f, "%.0f deg", ImGuiSliderFlags_AlwaysClamp);
            if (ImGui::Button("Other side"))
            {
                // The plane stays where it is.
                cut.planeFlipped = !cut.planeFlipped;
                cut.planeOffset = -cut.planeOffset;
            }
        }
    }

    void drawCutPanel(Cut &cut, const ScanFacts &scan)
    {
        ImGui::PushItemWidth(150.0f * ImGui::GetStyle().FontScaleDpi);
        ImGui::Checkbox("Keep only a box", &cut.box);
        if (cut.box)
        {
            ImGui::PushID("box");
            drawBoxNumbers(cut, scan);
            ImGui::PopID();
        }
        ImGui::Checkbox("Cut with a plane", &cut.plane);
        if (cut.plane)
        {
            ImGui::PushID("plane");
            drawPlaneNumbers(cut, scan);
            ImGui::PopID();
        }
        ImGui::PopItemWidth();
        if ((cut.box || cut.plane) && ImGui::Button("Start over"))
        {
            const Cut before = cut;
            cut = makeCut(scan);
            cut.box = before.box;
            cut.plane = before.plane;
        }
    }

    void drawCutHandles(Cut &cut, const ScanFacts &scan, rasm::Engine &engine, rasm::CameraHandle camera)
    {
        const Picture picture = getPicture(engine, camera);
        const ScanAxes scanAxes = getScanAxes(scan);
        if (cut.box)
        {
            const ScanAxes box = getBoxAxes(cut, scanAxes);
            const glm::dvec3 axes[3] = {box.east, box.north, box.up};
            const glm::dvec3 center = getBoxCenter(cut, scan);
            const glm::dvec3 halfSize = cut.boxHalfSize;
            for (uint32_t corner = 0; corner < 8; ++corner)
            {
                glm::dvec3 from = center;
                for (int axis = 0; axis < 3; ++axis)
                    from += ((corner >> axis) & 1u ? 1.0 : -1.0) * halfSize[axis] * axes[axis];
                for (int axis = 0; axis < 3; ++axis)
                {
                    if (((corner >> axis) & 1u) == 0)
                        drawLine(picture, from, from + 2.0 * halfSize[axis] * axes[axis], BOX_COLOR);
                }
            }
            for (int axis = 0; axis < 3; ++axis)
            {
                for (const double side : {-1.0, 1.0})
                {
                    char name[32];
                    std::snprintf(name, sizeof(name), "##box%d%c", axis, side < 0.0 ? '-' : '+');
                    const double moved = dragAlong(picture, name, center + side * halfSize[axis] * axes[axis], side * axes[axis], 2.0 * halfSize[axis], BOX_COLOR);
                    if (moved != 0.0)
                        moveBoxSide(cut, axis, side, moved, 0.001 * scan.viewRadius);
                }
            }
            // The one in the middle moves the box over the ground.
            const glm::dvec2 pixels = dragHandle(picture, "##boxmiddle", center, BOX_COLOR);
            const glm::dmat2 steps(getWindowStep(picture, center, scanAxes.east), getWindowStep(picture, center, scanAxes.north));
            // Seen along the ground there is no telling how far.
            if (pixels != glm::dvec2(0.0) && std::abs(glm::determinant(steps)) > 0.05 * glm::length(steps[0]) * glm::length(steps[1]))
            {
                const glm::dvec2 moved = glm::inverse(steps) * pixels;
                cut.boxCenter += glm::dvec3(moved, 0.0);
            }
        }
        if (cut.plane)
        {
            const glm::dvec3 normal = getPlaneNormal(cut, scanAxes);
            const glm::dvec3 center = getPlaneCenter(cut, scan);
            const double angle = glm::radians(static_cast<double>(cut.planeTurn));
            const glm::dvec3 across = std::cos(angle) * scanAxes.east - std::sin(angle) * scanAxes.north;
            const glm::dvec3 along = glm::cross(normal, across);
            const double reach = 0.5 * scan.viewRadius;
            const glm::dvec3 corners[4] = {center + reach * (across + along), center + reach * (across - along), center - reach * (across + along), center - reach * (across - along)};
            for (int i = 0; i < 4; ++i)
                drawLine(picture, corners[i], corners[(i + 1) % 4], PLANE_COLOR);
            cut.planeOffset += dragAlong(picture, "##plane", center, normal, scan.viewRadius, PLANE_COLOR);
        }
    }
}
