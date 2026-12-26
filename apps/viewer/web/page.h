// clang-format off
#pragma once

#include "rasm/rasm.h"

#include <string>

namespace viewer
{

    // What the web page gives the program beside the examples' webPage.h: page.js has its script. Elsewhere a window does
    // this, and the functions do nothing.
#if defined(__EMSCRIPTEN__)
    // Before the first frame. The address the page was opened with (?scan=https://...), empty without one.
    std::string                             startPage();
    // Once a frame, before Engine::pollEvents: the keys, the typed and pasted text and the user's files, as FILE_DROP events.
    void                                    addPageEvents(rasm::Engine& engine);
    // The browser's file dialog: its file comes as a FILE_DROP event. Only soon after a click.
    void                                    chooseFile();
    constexpr bool                          IN_PAGE         = true;
#else
    inline std::string                      startPage() { return {}; }
    inline void                             addPageEvents(rasm::Engine&) {}
    inline void                             chooseFile() {}
    constexpr bool                          IN_PAGE         = false;
#endif

}
// clang-format on
