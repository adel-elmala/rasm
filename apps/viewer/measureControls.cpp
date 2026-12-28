#include "measureControls.h"

#include "picture.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <utility>

namespace viewer
{
    namespace
    {
        constexpr ImU32 COLOR = IM_COL32(110, 235, 140, 255);
        constexpr ImU32 EDGE_COLOR = IM_COL32(20, 22, 26, 255);
        constexpr ImU32 LABEL_COLOR = IM_COL32(20, 22, 26, 200);
        // How far from the pointer a point may be, and a corner that is clicked again, in the window's points.
        constexpr float REACH = 8.0f;
        // Answers come some frames after their questions.
        constexpr size_t MAX_HOVER_PICKS = 3;
        // The largest part of the panel that the results take, in lines.
        constexpr float MAX_LINES = 14.0f;
    }

    namespace
    {
        void drawDot(const Picture &picture, const glm::dvec3 &position, float radius)
        {
            const glm::dvec3 viewPosition = toView(picture, position);
            if (viewPosition.z > -picture.nearZ)
                return;
            const float scale = ImGui::GetStyle().FontScaleDpi;
            const ImVec2 at = toImGui(toWindow(picture, viewPosition));
            ImGui::GetBackgroundDrawList()->AddCircleFilled(at, (radius + 1.5f) * scale, EDGE_COLOR);
            ImGui::GetBackgroundDrawList()->AddCircleFilled(at, radius * scale, COLOR);
        }

        void drawLabel(const Picture &picture, const glm::dvec3 &position, const std::string &text)
        {
            const glm::dvec3 viewPosition = toView(picture, position);
            if (viewPosition.z > -picture.nearZ)
                return;
            const float edge = 4.0f * ImGui::GetStyle().FontScaleDpi;
            const ImVec2 at = toImGui(toWindow(picture, viewPosition));
            const ImVec2 size = ImGui::CalcTextSize(text.c_str());
            const ImVec2 corner(std::round(at.x - 0.5f * size.x), std::round(at.y - 0.5f * size.y));
            ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(corner.x - edge, corner.y - edge), ImVec2(corner.x + size.x + edge, corner.y + size.y + edge), LABEL_COLOR, edge);
            ImGui::GetBackgroundDrawList()->AddText(corner, COLOR, text.c_str());
        }

        bool isNear(const Picture &picture, const glm::dvec3 &position, const ImVec2 &at)
        {
            const glm::dvec3 viewPosition = toView(picture, position);
            if (viewPosition.z > -picture.nearZ)
                return false;
            const ImVec2 shown = toImGui(toWindow(picture, viewPosition));
            return std::hypot(shown.x - at.x, shown.y - at.y) < REACH;
        }

        // A slope makes the two areas differ by more than the corners' own roughness does.
        bool isSloped(const AreaValues &area)
        {
            return area.sloped > 1.01 * area.fromAbove;
        }
    }

    void MeasureTool::clear()
    {
        choose(Tool::NONE);
        shapes.clear();
    }

    void MeasureTool::add(const Measurement &measurement)
    {
        Shape shape = {.area = measurement.area};
        for (const glm::dvec3 &point : measurement.points)
            shape.corners.push_back({.position = point});
        shapes.push_back(std::move(shape));
    }

    std::vector<Measurement> MeasureTool::getMeasurements() const
    {
        std::vector<Measurement> measurements;
        for (const Shape &shape : shapes)
        {
            measurements.push_back({.points = {}, .area = shape.area});
            for (const Corner &corner : shape.corners)
                measurements.back().points.push_back(corner.position);
        }
        return measurements;
    }

    void MeasureTool::choose(Tool chosen)
    {
        tool = chosen;
        current = {.area = chosen == Tool::AREA};
        clicks.clear();
        finishAsked = false;
        pressed = false;
        hovering = false;
        hoverFound = false;
        ++drawing;
    }

    void MeasureTool::finish()
    {
        if (!current.area || current.corners.size() < 3)
            return;
        shapes.push_back(std::move(current));
        choose(tool);
    }

    void MeasureTool::addCorner(const Corner &corner)
    {
        if (!current.corners.empty() && current.corners.back().drawn == corner.drawn)
            return;
        current.corners.push_back(corner);
        if (current.area || current.corners.size() < 2)
            return;
        // The clicks that wait are for the next distance.
        shapes.push_back(std::move(current));
        current = {};
    }

    bool MeasureTool::isClosing(const Picture &picture, const ImVec2 &at) const
    {
        const std::vector<Corner> &corners = current.corners;
        // The clicks that wait for their answers are corners too.
        const auto waiting = static_cast<size_t>(std::count_if(picks.begin(), picks.end(), [](const Pick &pick)
                                                               { return pick.click && !pick.closing; }));
        return current.area && !corners.empty() && corners.size() + waiting + clicks.size() > 2 && (isNear(picture, corners.front().position, at) || isNear(picture, corners.back().position, at));
    }

    void MeasureTool::drawPanel(const CoordinateSystem &system)
    {
        const char *const unit = isConverted(system) ? getUnitName(system.unit) : "";
        // An Earth-centered file has one unit for all.
        const bool ownHeights = isConverted(system) && system.projection != Projection::GEOCENTRIC;
        const double heightUnit = ownHeights ? system.heightUnit / system.unit : 1.0;
        const char *const heightName = ownHeights ? getUnitName(system.heightUnit) : unit;

        constexpr std::pair<const char *, Tool> TOOLS[] = {{"Off", Tool::NONE}, {"Distance", Tool::DISTANCE}, {"Area", Tool::AREA}};
        for (const auto &[name, choice] : TOOLS)
        {
            if (choice != Tool::NONE)
                ImGui::SameLine();
            if (ImGui::RadioButton(name, tool == choice) && tool != choice)
                choose(choice);
        }
        if (tool != Tool::NONE)
        {
            const char *hint = "Click the corners, in their order around the area. Click the last one again to finish.";
            if (tool == Tool::DISTANCE)
                hint = current.corners.empty() ? "Click a point of the scan." : "Click the other point.";
            ImGui::TextWrapped("%s", hint);
            if (hoverFound)
                ImGui::TextDisabled("%.1f, %.1f, %.1f", hoverPosition.x, hoverPosition.y, hoverPosition.z);
            else
                ImGui::TextDisabled("No point under the pointer");
            ImGui::BeginDisabled(current.corners.empty());
            if (ImGui::Button("Undo"))
                current.corners.pop_back();
            ImGui::EndDisabled();
            if (tool == Tool::AREA)
            {
                ImGui::SameLine();
                ImGui::BeginDisabled(current.corners.size() < 3);
                if (ImGui::Button("Finish"))
                    finishAsked = true;
                ImGui::EndDisabled();
            }
        }
        if (shapes.empty())
            return;
        size_t removed = shapes.size();
        ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), ImVec2(FLT_MAX, MAX_LINES * ImGui::GetTextLineHeightWithSpacing()));
        ImGui::BeginChild("results", ImVec2(300.0f * ImGui::GetStyle().FontScaleDpi, 0.0f), ImGuiChildFlags_AutoResizeY);
        for (size_t i = 0; i < shapes.size(); ++i)
        {
            const std::vector<Corner> &corners = shapes[i].corners;
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::SmallButton("x"))
                removed = i;
            ImGui::SameLine();
            const std::string number = std::to_string(i + 1);
            if (shapes[i].area)
            {
                std::vector<glm::dvec3> points;
                for (const Corner &corner : corners)
                    points.push_back(corner.position);
                const AreaValues values = measureArea(system, points);
                if (values.crossed)
                    ImGui::Text("%s  Area", number.c_str());
                else
                    ImGui::Text("%s  Area %s", number.c_str(), formatArea(values.fromAbove, unit).c_str());
                ImGui::Indent();
                if (values.crossed)
                    ImGui::TextWrapped("Its outline crosses itself, so it has no area.");
                else
                    ImGui::Text("Along its slope %s", formatArea(values.sloped, unit).c_str());
                ImGui::Text("Outline %s", formatLength(values.outline, unit).c_str());
            }
            else
            {
                const DistanceValues values = measureDistance(system, corners[0].position, corners[1].position);
                ImGui::Text("%s  Distance %s", number.c_str(), formatLength(values.straight, unit).c_str());
                ImGui::Indent();
                ImGui::Text("Horizontal %s", formatLength(values.horizontal, unit).c_str());
                ImGui::Text("Height %s", formatLength(values.height / heightUnit, heightName).c_str());
            }
            ImGui::Unindent();
            ImGui::PopID();
        }
        ImGui::EndChild();
        if (removed < shapes.size())
            shapes.erase(shapes.begin() + static_cast<std::ptrdiff_t>(removed));
        if (ImGui::Button("Remove all"))
            shapes.clear();
    }

    void MeasureTool::drawPicture(const CoordinateSystem &system, rasm::Engine &engine, rasm::CameraHandle camera)
    {
        const Picture picture = getPicture(engine, camera);
        const char *const unit = isConverted(system) ? getUnitName(system.unit) : "";
        for (size_t i = 0; i < shapes.size(); ++i)
        {
            const std::vector<Corner> &corners = shapes[i].corners;
            const size_t lines = shapes[i].area ? corners.size() : 1;
            for (size_t c = 0; c < lines; ++c)
                drawLine(picture, corners[c].position, corners[(c + 1) % corners.size()].position, COLOR);
            glm::dvec3 middle(0.0);
            std::vector<glm::dvec3> points;
            for (const Corner &corner : corners)
            {
                drawDot(picture, corner.position, 3.0f);
                middle += (corner.position - corners[0].position) / static_cast<double>(corners.size());
                points.push_back(corner.position);
            }
            std::string text = std::to_string(i + 1) + ": ";
            if (shapes[i].area)
            {
                const AreaValues values = measureArea(system, points);
                if (values.crossed)
                    text += "the outline crosses itself";
                else
                    text += formatArea(values.fromAbove, unit) + (isSloped(values) ? "\n" + formatArea(values.sloped, unit) + " along its slope" : "");
            }
            else
                text += formatLength(measureDistance(system, points[0], points[1]).straight, unit);
            drawLabel(picture, corners[0].position + middle, text);
        }

        const std::vector<Corner> &corners = current.corners;
        for (size_t c = 0; c < corners.size(); ++c)
        {
            if (c + 1 < corners.size())
                drawLine(picture, corners[c].position, corners[c + 1].position, COLOR);
            drawDot(picture, corners[c].position, 4.0f);
        }
        const ImGuiIO &io = ImGui::GetIO();
        hovering = tool != Tool::NONE && !io.WantCaptureMouse && ImGui::IsMousePosValid(&io.MousePos);
        pointer = io.MousePos;
        if (hovering && hoverFound)
        {
            if (!corners.empty())
                drawLine(picture, corners.back().position, hoverPosition, COLOR);
            drawDot(picture, hoverPosition, 5.0f);
        }
        if (tool == Tool::NONE)
            return;
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
            pressed = !io.WantCaptureMouse;
        // A drag moves the camera. The last part of a fast one comes with the release.
        const ImVec2 at = io.MouseClickedPos[ImGuiMouseButton_Left];
        if (ImGui::IsMousePosValid(&io.MousePos) && std::hypot(io.MousePos.x - at.x, io.MousePos.y - at.y) >= io.MouseDragThreshold)
            pressed = false;
        // Where it went down: a finger that is gone has no place.
        if (ImGui::IsMouseReleased(ImGuiMouseButton_Left) && std::exchange(pressed, false))
            clicks.push_back({.at = at, .closing = io.MouseClickedLastCount[ImGuiMouseButton_Left] > 1 || isClosing(picture, at)});
    }

    void MeasureTool::update(rasm::Engine &engine, const rasm::View &view, ScanView &scan)
    {
        for (const FoundPoint &point : scan.getFoundPoints())
        {
            for (Corner &corner : current.corners)
                corner.position = corner.id == point.id ? point.position : corner.position;
            for (Shape &shape : shapes)
            {
                for (Corner &corner : shape.corners)
                    corner.position = corner.id == point.id ? point.position : corner.position;
            }
        }
        // In the order they were asked, which is the clicks' order.
        while (!picks.empty() && engine.isPickReady(picks.front().handle))
        {
            const Pick pick = picks.front();
            picks.erase(picks.begin());
            rasm::PickHit hit;
            uint32_t count = 0;
            const bool found = engine.takePick(pick.handle, &hit, 1, count) && count > 0;
            if (pick.drawing != drawing)
                continue;
            if (!pick.click)
            {
                hoverFound = found;
                hoverPosition = hit.position;
            }
            else if (pick.closing)
                finish();
            else if (found)
            {
                // Without its node, which may have gone since, the corner stays where the GPU has it.
                scan.findPoint(++lastId, hit.entity, hit.position);
                addCorner({.id = lastId, .position = hit.position, .drawn = hit.position});
            }
        }
        const bool clicked = std::any_of(picks.begin(), picks.end(), [](const Pick &pick)
                                         { return pick.click; });
        if (!clicked && clicks.empty() && std::exchange(finishAsked, false))
            finish();

        const rasm::Window &window = engine.getMainWindow();
        const float scale = window.width > 0 ? static_cast<float>(window.pixelWidth) / static_cast<float>(window.width) : 1.0f;
        const auto reach = std::min(static_cast<uint32_t>(std::lround(REACH * scale)), (rasm::MAX_PICK_SIZE - 1) / 2);
        const auto ask = [&](const ImVec2 &at, bool isClick, bool closing)
        {
            uint32_t x = 0;
            uint32_t y = 0;
            if (!rasm::getViewPixel(window, view.output.rect, at.x, at.y, x, y))
                return;
            // The pointer stays in the middle at the window's edges too: the nearest hit counts from there.
            const uint32_t left = std::min(x, reach);
            const uint32_t up = std::min(y, reach);
            const rasm::PickHandle handle = engine.pick(view, {.rect = {.x = x - left, .y = y - up, .width = 2 * left + 1, .height = 2 * up + 1}, .skip = rasm::PICK_SKIP_ALL & ~rasm::PICK_SKIP_POINTS});
            if (handle.isValid())
                picks.push_back({.handle = handle, .click = isClick, .closing = closing, .drawing = drawing});
        };
        for (const Click &click : clicks)
            ask(click.at, true, click.closing);
        clicks.clear();
        if (hovering && picks.size() < MAX_HOVER_PICKS)
            ask(pointer, false, false);
        if (!hovering)
            hoverFound = false;
    }
}
