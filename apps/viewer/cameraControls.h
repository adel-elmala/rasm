// clang-format off
#pragma once

#include "rasm/rasm.h"

#include "glm/glm.hpp"

#include <vector>

namespace viewer
{

    // The mouse moves the camera: a trackball that turns, moves, and zooms at what is under the pointer, which a pick finds.
    class CameraControls
    {
    public:
        // At rest at a pose.
        void                                show(rasm::Engine& engine, rasm::CameraHandle camera, const rasm::CameraController& controller, const rasm::Transform& transform);
        // Once a frame, after Engine::pollEvents. view has a perspective camera and fills the window.
        void                                update(rasm::Engine& engine, const rasm::View& view);

    private:
        // One frame's wheel steps, which wait for what was under the pointer.
        struct Zoom
        {
            rasm::PickHandle                pick;                           // invalid: nothing could be asked
            glm::vec2                       pointer         = glm::vec2(0.0f);  // CameraInput::pointer
            float                           steps           = 0.0f;         // 0: from before show(), the answer is of another scan
        };

        // The world point under a place of the view: as far as hit, or without one as the trackball's center.
        glm::dvec3                          getPointUnder(const glm::vec2& pointer, const rasm::CameraProjection::Perspective& lens, float aspect, const rasm::PickHit* hit) const;

        rasm::CameraInputState              input;
        rasm::CameraRig                     rig;
        std::vector<Zoom>                   zooms;                          // the oldest first
        float                               wheel           = 0.0f;         // steps that have no pick yet
        bool                                grabbed         = false;        // the mouse, for a drag past the window's edge
    };

}
// clang-format on
