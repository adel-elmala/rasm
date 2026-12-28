#include "rasm/renderer.h"
#include "renderer/gpuScene.h"
#include "renderer/picking.h"

#include "spdlog/spdlog.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace rasm
{
    namespace
    {
        // How far from the pointer a thing may be, in pixels: a point cloud has gaps, and a wire is thin.
        constexpr uint32_t REACH = 8;
        // Wheel steps wait in at most this many questions, so a drag still finds room for its own.
        constexpr uint32_t MAX_WHEEL_QUESTIONS = MAX_CAMERA_QUESTIONS - 2;
        // Labels and overlays lie over the picture, not on what it shows there.
        constexpr uint32_t SKIP = PICK_SKIP_LABELS | PICK_SKIP_OVERLAYS;
    }

    namespace
    {
        // The square around a place of the view (NDC, both axes divided by the smaller side) in its pixels, cut at its
        // edges. False outside the view.
        bool getReach(const glm::vec2 &pointer, const glm::uvec2 &size, ViewPixels &rect)
        {
            const glm::dvec2 half = 0.5 * glm::dvec2(size);
            const double perNdc = std::min(half.x, half.y);
            const double x = half.x + static_cast<double>(pointer.x) * perNdc;
            const double y = half.y - static_cast<double>(pointer.y) * perNdc;
            if (!(x >= 0.0 && y >= 0.0 && x < size.x && y < size.y))
                return false;
            const glm::uvec2 pixel(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
            // As far on both sides, so the pixel stays the rect's centre.
            const glm::uvec2 reach(std::min({REACH, pixel.x, size.x - 1 - pixel.x}), std::min({REACH, pixel.y, size.y - 1 - pixel.y}));
            rect = {.x = pixel.x - reach.x, .y = pixel.y - reach.y, .width = 2 * reach.x + 1, .height = 2 * reach.y + 1};
            return true;
        }

        // The world point that the rendered picture has at a place of the view: as far as hit, or without one as the
        // trackball's center.
        glm::dvec3 getPointUnder(const glm::vec2 &pointer, const CameraRig &rig, const CameraProjection::Perspective &lens, float aspect, const PickHit *hit)
        {
            const Transform &eye = rig.transform;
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

    CameraInput Renderer::takeCameraInput(CameraInputState &state, const CameraRig &rig, const View &view)
    {
        const bool main = !view.output.window.isValid() || view.output.window == getMainWindow().handle;
        CameraInput input = rasm::takeCameraInput(state, main ? getUiInputCapture() : UiInputCapture{}, deltaTime);
        if (!isLive(view.scene) || !isLive(view.camera))
        {
            spdlog::error("takeCameraInput: the view's scene or camera is invalid or was destroyed.");
            return input;
        }
        aimCameraInput(state, rig, &view, view.camera, input);
        return input;
    }

    // Puts what is under the pointer into the input of a perspective trackball. A pick tells it, a few frames later, so
    // the wheel steps and the motion of a pan drag wait for their answer, in order, and one answer goes into a frame: a
    // step at a near thing is a short way, and must not count at a far one. While a pan drag holds a point, the wheel
    // zooms at that one, and nothing is asked. An orbit asks nothing: it turns around the trackball's center.
    // view: null for an application's own graph, whose scene view of the camera is found among the last frame's.
    void Renderer::aimCameraInput(CameraInputState &state, const CameraRig &rig, const View *view, CameraHandle camera, CameraInput &input)
    {
        CameraAim &aim = state.aim;
        const CameraProjection &projection = registry.cameras[camera.index].projection;
        if (rig.controller.type != CameraController::Type::TRACK_BALL || projection.type != CameraProjection::Type::PERSPECTIVE)
        {
            restartCameraInput(state);
            return;
        }

        // Before the first pick, or the first drag ever would wait for the driver to compile them.
        if (!std::exchange(picks->warmed, true))
            makePickPipelines();

        const bool panning = state.drag == CameraDrag::PAN;
        const bool begins = std::exchange(state.begun, CameraDrag::NONE) == CameraDrag::PAN;
        if (begins)
        {
            aim.holding = false;
            if (aim.count < MAX_CAMERA_QUESTIONS)
                aim.questions[aim.count++] = {.pick = askUnderPointer(view, camera, input.panStart), .pointer = input.panStart, .pan = true};
        }
        // The drag's motion joins its question while that waits.
        CameraAim::Question *asked = aim.count > 0 && aim.questions[aim.count - 1].pan && (begins || panning || input.panStart != input.panEnd) ? &aim.questions[aim.count - 1] : nullptr;
        if (asked != nullptr)
        {
            asked->motion += input.panEnd - input.panStart;
            input.panEnd = input.panStart;
        }

        aim.wheel += std::exchange(input.wheelDelta, 0.0f);
        if (aim.holding)
        {
            input.hasPoint = true;
            input.point = aim.point;
            input.wheelDelta = std::exchange(aim.wheel, 0.0f);
        }
        else if (aim.wheel != 0.0f && asked == nullptr && aim.count < MAX_WHEEL_QUESTIONS)
            aim.questions[aim.count++] = {.pick = askUnderPointer(view, camera, input.pointer), .pointer = input.pointer, .steps = std::exchange(aim.wheel, 0.0f)};

        while (aim.count > 0 && !aim.holding)
        {
            const CameraAim::Question question = aim.questions[0];
            const bool ready = question.pick.isValid() && isPickReady(question.pick);
            // A pick that is not in the list never answers: the state was copied, or belongs to another renderer.
            if (!ready && std::ranges::any_of(picks->requests, [&question](const PickRequest &request)
                                              { return request.handle == question.pick; }))
                break;
            std::move(aim.questions + 1, aim.questions + aim.count, aim.questions);
            --aim.count;
            PickHit hit;
            uint32_t hits = 0;
            const bool found = ready && takePick(question.pick, &hit, 1, hits) && hits > 0;
            // Dropped (restartCameraInput): the answer is of another pose.
            if (!question.pan && question.steps == 0.0f)
                continue;
            input.hasPoint = true;
            input.point = getPointUnder(question.pointer, rig, projection.perspective, input.aspect, found ? &hit : nullptr);
            if (question.pan)
            {
                input.panStart = glm::vec2(0.0f);
                input.panEnd = question.motion;
                // Of a drag that is over when another one began since: that one holds its own point.
                aim.holding = std::none_of(aim.questions, aim.questions + aim.count, [](const CameraAim::Question &later)
                                           { return later.pan; });
                aim.point = input.point;
            }
            else
                input.wheelDelta = question.steps;
            break;
        }
        aim.holding = aim.holding && panning;
    }

    // Asks what the view shows around a place of it. Invalid when nothing can be asked: outside the view, or no view of
    // the camera drew in the last frame (or the one before, when the last was skipped after its scene sync).
    PickHandle Renderer::askUnderPointer(const View *view, CameraHandle camera, const glm::vec2 &pointer)
    {
        SceneHandle scene;
        RenderTargetHandle target;
        glm::uvec2 size(0);
        if (view != nullptr)
        {
            const RenderTargetHandle output = view->output.target;
            const Window &window = getWindow(view->output.window);
            const glm::uvec2 image = output.isValid() ? (ctx.isAlive(output) ? glm::uvec2(ctx.getRenderTarget(output).width, ctx.getRenderTarget(output).height) : glm::uvec2(0))
                                                      : glm::uvec2(window.pixelWidth, window.pixelHeight);
            const ViewPixels pixels = getViewPixels(view->output.rect, image.x, image.y);
            size = {pixels.width, pixels.height};
            scene = view->scene;
        }
        for (uint32_t i = 0; view == nullptr && !target.isValid() && i < MAX_SCENE_VIEWS; ++i)
        {
            const SceneView &drawn = gpuScene->views[i];
            if (drawn.graphs == 0 || drawn.depthOnly || drawn.camera != camera || drawn.preparedSync + 1 < gpuScene->syncCount || !ctx.isAlive(drawn.renderTarget))
                continue;
            scene = drawn.scene;
            target = drawn.renderTarget;
            size = {ctx.getRenderTarget(target).width, ctx.getRenderTarget(target).height};
        }
        ViewPixels rect;
        if (!isLive(scene) || !getReach(pointer, size, rect))
            return {};
        const PickHandle pick = queuePick(view, scene, camera, target, {.rect = rect, .skip = SKIP});
        // The view may sit out the next frame, which is no error of the application's.
        if (pick.isValid())
            picks->requests.back().quiet = true;
        return pick;
    }
}
