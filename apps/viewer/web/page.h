// clang-format off
#pragma once

#include "rasm/rasm.h"

#include "imgui.h"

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
    // In a new tab. Only soon after a click.
    void                                    openLink(const char* url);
    constexpr bool                          IN_PAGE         = true;
#else
    inline std::string                      startPage() { return {}; }
    inline void                             addPageEvents(rasm::Engine&) {}
    inline void                             chooseFile() {}
    inline void                             openLink(const char* url) { ImGui::GetPlatformIO().Platform_OpenInShellFn(ImGui::GetCurrentContext(), url); }
    constexpr bool                          IN_PAGE         = false;
#endif

}
// clang-format on
