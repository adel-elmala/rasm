#include "cameraControls.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace viewer
{
    namespace
    {
        // How far from the pointer a point may be, in pixels: a scan has gaps.
        constexpr uint32_t REACH = 8;
        // Picks under way: an answer takes about three frames, and one pick a frame keeps a steady wheel even.
        constexpr size_t MAX_ZOOMS = 4;
    }

    void CameraControls::show(rasm::Engine &engine, rasm::CameraHandle camera, const rasm::CameraController &controller, const rasm::Transform &transform)
    {
        rig = rasm::createCameraRig(controller, transform);
        for (Zoom &zoom : zooms)
            zoom.steps = 0.0f;
        wheel = 0.0f;
        engine.setCameraController(camera, {.type = rasm::CameraController::Type::NONE}); // the engine's own input would move it too
        engine.setCameraTransform(camera, transform);
        engine.resetCameraHistory(camera);
    }

    void CameraControls::update(rasm::Engine &engine, const rasm::View &view)
    {
        const rasm::Window &window = engine.getMainWindow();
        const rasm::InputArea area = rasm::getInputArea(window, view.output.rect);
        const rasm::UiInputCapture capture = engine.getUiInputCapture();
        uint32_t count = 0;
        const rasm::InputEvent *events = engine.getInputEvents(count);
        for (uint32_t i = 0; i < count; ++i)
            rasm::addCameraInputEvent(input, events[i], area, capture);
        rasm::CameraInput frame = rasm::takeCameraInput(input, capture, engine.getDeltaTime());
        if (input.dragActive != grabbed)
        {
            grabbed = input.dragActive;
            engine.setMouseGrab(grabbed);
        }

        rasm::CameraProjection projection = engine.getCameraProjection(view.camera);
        wheel += std::exchange(frame.wheelDelta, 0.0f);
        if (wheel != 0.0f && zooms.size() < MAX_ZOOMS)
        {
            Zoom zoom = {.pointer = frame.pointer, .steps = std::exchange(wheel, 0.0f)};
            uint32_t x = 0;
            uint32_t y = 0;
            if (input.pointerSeen && rasm::getViewPixel(window, view.output.rect, input.pointerX, input.pointerY, x, y))
            {
                const uint32_t left = std::min(x, REACH);
                const uint32_t up = std::min(y, REACH);
                zoom.pick = engine.pick(view, {.rect = {.x = x - left, .y = y - up, .width = 2 * left + 1, .height = 2 * up + 1}});
            }
            zooms.push_back(zoom);
        }
        while (!zooms.empty() && (!zooms.front().pick.isValid() || engine.isPickReady(zooms.front().pick)))
        {
            const Zoom zoom = zooms.front();
            zooms.erase(zooms.begin());
            rasm::PickHit hit;
            uint32_t hits = 0;
            const bool found = zoom.pick.isValid() && engine.takePick(zoom.pick, &hit, 1, hits) && hits > 0;
            if (zoom.steps == 0.0f)
                continue;
            frame.wheelDelta = zoom.steps;
            frame.zoomAtPoint = true;
            frame.zoomPoint = getPointUnder(zoom.pointer, projection.perspective, frame.aspect, found ? &hit : nullptr);
            break; // one point a frame: a step at a near thing is a short way, and must not count at a far one
        }
        rasm::updateCameraRig(rig, projection, frame);
        engine.setCameraTransform(view.camera, rig.transform);
    }

    glm::dvec3 CameraControls::getPointUnder(const glm::vec2 &pointer, const rasm::CameraProjection::Perspective &lens, float aspect, const rasm::PickHit *hit) const
    {
        const rasm::Transform &eye = rig.transform;
        double depth = glm::length(rig.controller.trackBall.center + rig.centerLag - eye.position);
        if (hit != nullptr)
        {
            const double hitDepth = glm::dot(hit->position - eye.position, glm::dvec3(eye.rotation * glm::vec3(0.0f, 0.0f, -1.0f)));
            depth = hitDepth > lens.nearZ ? hitDepth : depth;
        }
        const float perNdc = std::tan(0.5f * glm::radians(lens.fovY)) * std::min(1.0f, aspect > 0.0f ? aspect : lens.aspect);
        return eye.position + depth * glm::dvec3(eye.rotation * glm::vec3(pointer * perNdc, -1.0f));
    }
}
