// clang-format off
#pragma once

#include "rasm/cameraController.h"
#include "rasm/handle.h"
#include "rasm/input.h"

#include <cstdint>

namespace rasm
{

    // The rectangle a camera's input belongs to, in window points like InputEvent mouse positions: the whole window,
    // or the part one view covers.
    struct InputArea
    {
        float       x               = 0.0f;
        float       y               = 0.0f;
        float       width           = 0.0f;
        float       height          = 0.0f;
    };

    // What a mouse button's drag does: a trackball orbits or pans, a free-fly camera looks with either.
    enum class CameraDrag : uint8_t
    {
        NONE,
        ORBIT,
        PAN,
    };

    // Which drag each mouse button starts: a drag moves the picture, and one with the right button, or shift, turns it.
    struct CameraButtons
    {
        CameraDrag  left            = CameraDrag::PAN;
        CameraDrag  right           = CameraDrag::ORBIT;
        CameraDrag  middle          = CameraDrag::PAN;
        CameraDrag  back            = CameraDrag::NONE;
        CameraDrag  forward         = CameraDrag::NONE;
        CameraDrag  shiftLeft       = CameraDrag::ORBIT;   // the left button with shift held

        bool        operator==(const CameraButtons&) const = default;
    };

    // At most this many answers a camera waits for at once: one a frame, and an answer takes about three frames.
    constexpr uint32_t  MAX_CAMERA_QUESTIONS    = 6;

    // What Renderer::takeCameraInput keeps back until a pick says what is under the pointer. Not for the application.
    struct CameraAim
    {
        // One frame's wheel steps, or a pan drag's motion so far.
        struct Question
        {
            PickHandle  pick;                                   // invalid: nothing could be asked
            glm::vec2   pointer         = glm::vec2(0.0f);      // NDC
            glm::vec2   motion          = glm::vec2(0.0f);
            float       steps           = 0.0f;
            bool        pan             = false;
        };

        Question        questions[MAX_CAMERA_QUESTIONS] = {};   // the oldest first
        uint32_t        count           = 0;
        float           wheel           = 0.0f;                 // steps not asked for yet
        bool            holding         = false;                // the pan drag holds point
        glm::dvec3      point           = glm::dvec3(0.0);
    };

    // What one camera's input keeps between events: the keys held, the pointer and the drag. Feed it a frame's events
    // with addCameraInputEvent, then take the frame's CameraInput with takeCameraInput.
    struct CameraInputState
    {
        bool            keysDown[static_cast<uint32_t>(Key::COUNT)] = {};  // by position (InputEvent::physicalKey)
        float           pointerX        = 0.0f;                 // the pointer, in window points
        float           pointerY        = 0.0f;
        bool            pointerInWindow = false;                // a move or a button event put the pointer in the window, and it has not left
        bool            pointerSeen     = false;                // a move, button or leave event told where the pointer is
        bool            dragActive      = false;                // a mapped button went down in the area, outside the UI, and is not up yet
        CameraDrag      drag            = CameraDrag::NONE;     // what it does; NONE once a released drag was taken
        CameraDrag      begun           = CameraDrag::NONE;     // the last press' drag, until Renderer::takeCameraInput sees it
        MouseButton     dragButton      = MouseButton::LEFT;    // its release ends the drag
        glm::vec2       dragStart       = glm::vec2(0.0f);      // NDC, this frame's
        glm::vec2       dragEnd         = glm::vec2(0.0f);
        glm::vec2       pointerNdc      = glm::vec2(0.0f);      // the pointer in the area's NDC, from the last event that told
        float           wheel           = 0.0f;                 // this frame's steps, with the pointer in the area or not seen yet
        CameraButtons   buttons         = {};
        float           aspect          = 0.0f;                 // the last event's area: its width over its height
        CameraAim       aim             = {};
    };

    // Window points to the camera's NDC: both axes divided by the area's smaller side, so the trackball stays round
    // on a wide area, the area's center at 0, and y up.
    glm::vec2       toInputNdc(float x, float y, const InputArea& area);
    // A press in the area starts the drag state.buttons maps it to, which goes on outside the area until that button's
    // release; the wheel counts with the pointer in the area, or before any event told where it is. capture is what the
    // UI took (Engine::getUiInputCapture).
    void            addCameraInputEvent(CameraInputState& state, const InputEvent& event, const InputArea& area, const UiInputCapture& capture);
    // The frame's input without what the UI took, W/A/S/D held by position. The next frame's drag starts where this
    // one ended, with no wheel steps yet. It knows nothing of the scene: Renderer::takeCameraInput also finds the point
    // under the pointer.
    CameraInput     takeCameraInput(CameraInputState& state, const UiInputCapture& capture, float deltaTime);
    // The camera got another pose or another scene: the wheel steps and pans that still wait for what was under the
    // pointer are dropped. The buttons and keys held stay.
    void            restartCameraInput(CameraInputState& state);

}
// clang-format on
