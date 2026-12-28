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
    // Before the first frame. The address the page was opened with (shareLink.h's readLink), with what is after its #.
    std::string                             startPage();
    // Without the ? and the #: what a link to this page starts with.
    std::string                             getPageAddress();
    // Once a frame, before Engine::pollEvents: the keys, the typed and pasted text and the user's files, as FILE_DROP events.
    void                                    addPageEvents(rasm::Engine& engine);
    // The browser's file dialog: its file comes as a FILE_DROP event. Only soon after a click.
    void                                    chooseFile();
    // In a new tab. Only soon after a click.
    void                                    openLink(const char* url);
    // To the clipboard. Only soon after a click. When the browser refuses, it shows the text to copy by hand.
    void                                    copyText(const char* text);
    // A file of the program's memory as a download, under this name.
    void                                    downloadFile(const char* path, const char* name);
    constexpr bool                          IN_PAGE         = true;
#else
    inline std::string                      startPage() { return {}; }
    inline std::string                      getPageAddress() { return {}; }
    inline void                             addPageEvents(rasm::Engine&) {}
    inline void                             chooseFile() {}
    inline void                             openLink(const char* url) { ImGui::GetPlatformIO().Platform_OpenInShellFn(ImGui::GetCurrentContext(), url); }
    inline void                             copyText(const char* text) { ImGui::SetClipboardText(text); }
    inline void                             downloadFile(const char*, const char*) {}
    constexpr bool                          IN_PAGE         = false;
#endif

}
// clang-format on
