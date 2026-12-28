// clang-format off
#pragma once

#include "rasm/rasm.h"

#include <string>

namespace viewer
{

    // Saves what the window shows as a PNG, without the panels: into the user's pictures folder, or as a download of the
    // web page.
    class ImageSaver
    {
    public:
        // The next frame is the image. name is the scan's.
        void                                save(const std::string& name);
        void                                saveTo(const std::string& path); // a UTF-8 path, for a script
        // Once a frame, around Engine::render.
        void                                beginFrame(rasm::Engine& engine);
        void                                endFrame(rasm::Engine& engine);
        // This frame can be the image: draw only what belongs in it. It is a later one than asked when a window has no
        // image (minimized).
        bool                                isDrawing() const { return readback.isValid(); }
        bool                                isBusy() const { return asked || readback.isValid(); }
        bool                                hasFailed() const { return failed; }
        // Inside the engine's UI callback: how the last one went, for a panel.
        void                                drawResult() const;

    private:
        bool                                asked           = false;
        bool                                failed          = false;
        std::string                         path;                           // empty: a free name for the scan's, once the image is there
        std::string                         name;
        std::string                         saved;                          // the last one's path, or its name in a web page
        rasm::ReadbackHandle                readback;
    };

}
// clang-format on
