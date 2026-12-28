// clang-format off
#pragma once

// What an example needs from its web page (the web preset, page.html): its files, its canvas and its mouse. exampleArgs.h
// uses it, so an example with an Engine runs in a page as it is; one that loads files asks assetReady first.
#include "rasm/rasm.h"

#include <string>

// A page has no disk: RASM reads files from Emscripten's in-memory file system, so a file is fetched into it first, and
// then loads by its path like any other.
#if defined(__EMSCRIPTEN__)
#include <emscripten/em_js.h>
#include <emscripten/emscripten.h>

// The line under the canvas; page.html fills it until the program does.
EM_JS(void, setPageStatus, (const char* text), {
    document.getElementById("status").textContent = UTF8ToString(text);
    Module.stopCause = null; // page.html's
});

// Starts to fetch url (relative to the page) into the file path, and returns at once. A .gltf file's buffers and images
// are fetched too, into the same places beside path as they have beside url. Does nothing while path is being fetched.
EM_JS(void, startFetch, (const char* url, const char* path), {
    const source = new URL(UTF8ToString(url), document.baseURI).href;
    const target = UTF8ToString(path);
    Module.fetches = Module.fetches || {};
    if (Module.fetches[target] === 0) return;
    const get = async (from) => {
        const response = await fetch(from);
        if (!response.ok) throw new Error("HTTP " + response.status + ": " + from);
        return new Uint8Array(await response.arrayBuffer());
    };
    const write = (to, bytes) => {
        FS.mkdirTree(to.slice(0, to.lastIndexOf("/") + 1));
        FS.writeFile(to, bytes);
    };
    const getAll = async () => {
        const bytes = await get(source);
        if (target.endsWith(".gltf")) {
            const gltf = JSON.parse(new TextDecoder().decode(bytes));
            const folder = target.slice(0, target.lastIndexOf("/") + 1);
            const files = [...(gltf.buffers || []), ...(gltf.images || [])].map((part) => part.uri).filter((uri) => uri && !uri.startsWith("data:"));
            await Promise.all([...new Set(files)].map(async (uri) => write(folder + decodeURIComponent(uri), await get(new URL(uri, source).href))));
        }
        write(target, bytes); // last: when a part failed there is no file, so its load fails at once
    };
    Module.fetches[target] = 0;
    getAll().then(() => { Module.fetches[target] = 1; }, (error) => { Module.printErr("[error] fetch: " + error.message); Module.fetches[target] = -1; });
});

// 0 while startFetch's files are on their way, 1 when all are in the file system, -1 when one failed (the console says
// why), -2 when path was never asked for.
EM_JS(int, getFetchState, (const char* path), { return Module.fetches?.[UTF8ToString(path)] ?? -2; });

// Gives the canvas the pixels it has on the screen, at most 1920 across, when its size on the page changed. size: its
// width and height in the page's units, then in pixels. Returns whether anything changed.
EM_JS(int, fitCanvas, (int* size), {
    const canvas = document.getElementById("canvas");
    const width = Math.max(canvas.clientWidth, 1);
    const height = Math.max(canvas.clientHeight, 1);
    const scale = Math.min(devicePixelRatio, 1920 / width);
    const pixels = [Math.round(width * scale), Math.round(height * scale)];
    const sizes = [width, height, ...pixels];
    if (Module.fitted === sizes.join()) return 0;
    Module.fitted = sizes.join();
    if (canvas.width !== pixels[0] || canvas.height !== pixels[1]) [canvas.width, canvas.height] = pixels;
    HEAP32.set(sizes, size >> 2);
    return 1;
});

// The canvas' mouse, pen and touch events since the last call, one a call. The first finger is the left button; once a
// second one is down too, it is the right one, so two fingers turn a camera. type (1 button, 2 move, 3 wheel), x, y (the
// page's units from the canvas' corner, or wheel steps), button (0 left, 1 middle, 2 right), down and Shift. They wait in a list
// because RASM must not be called while a frame waits for the GPU, which is when the browser sends them.
EM_JS(int, takePointerEvent, (float* out), {
    if (!Module.pointerEvents) {
        const canvas = document.getElementById("canvas");
        const events = Module.pointerEvents = [];
        const touch = {down: false, second: false, x: 0, y: 0};
        const add = (type, event, down) => {
            if (!event.isPrimary) {
                if (event.type !== "pointerdown" || !touch.down || touch.second) return;
                touch.second = true;
                events.push([1, touch.x, touch.y, 0, 0, 0], null, [1, touch.x, touch.y, 2, 1, 0]); // null: in the next frame, as a drag starts after the last one's was taken
                return;
            }
            const finger = event.pointerType === "touch";
            events.push([type, event.offsetX, event.offsetY, finger && touch.second ? 2 : Math.max(event.button, 0), down, event.shiftKey ? 1 : 0]);
            if (!finger) return;
            [touch.x, touch.y] = [event.offsetX, event.offsetY];
            if (type === 1) [touch.down, touch.second] = [down === 1, false];
        };
        canvas.style.touchAction = "none";
        canvas.addEventListener("pointerdown", (event) => { canvas.setPointerCapture(event.pointerId); add(1, event, 1); });
        canvas.addEventListener("pointerup", (event) => add(1, event, 0));
        canvas.addEventListener("pointercancel", (event) => add(1, event, 0));
        canvas.addEventListener("pointermove", (event) => {
            add(2, event, 0);
            // A second button pressed or released while one is down comes as a move.
            if (event.button >= 0) add(1, event, event.buttons & [1, 4, 2][event.button] ? 1 : 0);
        });
        canvas.addEventListener("contextmenu", (event) => event.preventDefault());
        canvas.addEventListener("wheel", (event) => {
            event.preventDefault();
            const step = event.deltaMode === WheelEvent.DOM_DELTA_PIXEL ? 100 : 3;
            events.push([3, event.deltaX / step, -event.deltaY / step, 0, 0, 0]);
        }, {passive: false});
    }
    const event = Module.pointerEvents.shift();
    if (!event) return 0;
    HEAPF32.set(event, out >> 2);
    return 1;
});

// Before the frame: the canvas' new size, its events, and the line under it: hint once frames show. The first ones wait
// for the browser to compile the shaders, seconds on a first visit; the fourth starts when the GPU has drawn the second.
inline void updatePage(rasm::Renderer& renderer, uint32_t frame, const char* hint)
{
    if (frame == 0)
        setPageStatus("Compiling the shaders. It takes a few seconds on the first visit...");
    else if (frame == 4)
        setPageStatus(hint);
    int size[4];
    if (fitCanvas(size))
        renderer.setWindowSize(static_cast<uint32_t>(size[0]), static_cast<uint32_t>(size[1]), static_cast<uint32_t>(size[2]), static_cast<uint32_t>(size[3]));
    float event[6];
    while (takePointerEvent(event))
    {
        const auto type = static_cast<int>(event[0]);
        const rasm::MouseButton buttons[] = {rasm::MouseButton::LEFT, rasm::MouseButton::MIDDLE, rasm::MouseButton::RIGHT};
        renderer.addInputEvent({.type = type == 1 ? rasm::InputEventType::MOUSE_BUTTON : (type == 2 ? rasm::InputEventType::MOUSE_MOVE : rasm::InputEventType::MOUSE_WHEEL),
                                .down = event[4] != 0.0f,
                                .modifiers = event[5] != 0.0f ? rasm::KEY_MOD_SHIFT : uint8_t{0},
                                .button = buttons[static_cast<int>(event[3]) % 3],
                                .x = event[1],
                                .y = event[2]});
    }
}

// An Engine in the page: it draws into the canvas, with the shaders page.html fetched and the files assetReady fetches.
inline void applyPage(rasm::EngineConfig& config, bool headless)
{
    static char canvas[] = "#canvas";
    config.platform         = rasm::PlatformType::NATIVE;
    config.nativeWindow     = {.type = rasm::NativeWindowType::CANVAS, .window = canvas};
    config.assetRoot        = "/assets";
    config.shaderPack       = "/shaders.wgsl.rpak";
    config.shaderPackOnly   = true;
    int size[4];
    if (headless || !fitCanvas(size))
        return;
    config.windowWidth              = static_cast<uint32_t>(size[0]);
    config.windowHeight             = static_cast<uint32_t>(size[1]);
    config.nativeWindow.pixelWidth  = static_cast<uint32_t>(size[2]);
    config.nativeWindow.pixelHeight = static_cast<uint32_t>(size[3]);
}

// Safari 26 guards every loop and switch of a shader with a volatile variable, and a pixel shader that has one runs once
// a sample under MSAA: example 21 takes 57 ms a frame there with 4x MSAA and 5 with TAA (P56).
EM_JS(int, isSafari, (), { return /AppleWebKit/.test(navigator.userAgent) && !/Chrom(e|ium)/.test(navigator.userAgent) ? 1 : 0; });

// The anti-aliasing an example asks for, or TAA in place of MSAA in Safari.
inline rasm::AntiAliasing pageAntiAliasing(rasm::AntiAliasing wanted)
{
    const bool msaa = wanted == rasm::AntiAliasing::MSAA_2X || wanted == rasm::AntiAliasing::MSAA_4X || wanted == rasm::AntiAliasing::MSAA_8X;
    return msaa && isSafari() ? rasm::AntiAliasing::TAA : wanted;
}

// Whether the file path under the asset root is there to load. In a page the first call starts to fetch it, and it is
// also true when that failed: its load then fails too.
inline bool assetReady(const char* path)
{
    const std::string file = std::string("/assets/") + path;
    if (getFetchState(file.c_str()) == -2)
        startFetch((std::string("assets/") + path).c_str(), file.c_str());
    return getFetchState(file.c_str()) != 0;
}

inline void waitForAsset(const char* path)
{
    while (!assetReady(path))
        emscripten_sleep(10);
}
#else
inline void setPageStatus(const char*) {}
inline rasm::AntiAliasing pageAntiAliasing(rasm::AntiAliasing wanted) { return wanted; }
inline bool assetReady(const char*) { return true; }
inline void waitForAsset(const char*) {}
#endif
// clang-format on
