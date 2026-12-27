// clang-format off
#pragma once

#include "cut.h"

#include "rasm/rasm.h"

namespace viewer
{

    // Both inside the engine's UI callback. The cut changes with the user's hand: give getClipPlanes(cut) to the camera
    // after them.

    // The switches and numbers, for a panel.
    void                                    drawCutPanel(Cut& cut, const ScanFacts& scan);
    // The outlines of the box and the plane over the picture of a perspective camera, with a handle on each side to drag.
    void                                    drawCutHandles(Cut& cut, const ScanFacts& scan, rasm::Engine& engine, rasm::CameraHandle camera);

}
// clang-format on
