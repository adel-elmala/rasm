// clang-format off
#pragma once

// What an example needs from its web page (the web preset, page.html). A page has no disk: RASM reads files from
// Emscripten's in-memory file system, so a file is fetched into it first, and then loads by its path like any other.
#if defined(__EMSCRIPTEN__)
#include <emscripten/em_js.h>

// The line under the canvas; page.html fills it until the program does.
EM_JS(void, setPageStatus, (const char* text), { document.getElementById("status").textContent = UTF8ToString(text); });

// Starts to fetch url (relative to the page) into the file path, and returns at once. A .gltf file's buffers and images
// are fetched too, into the same places beside path as they have beside url. Does nothing while path is being fetched.
EM_JS(void, startFetch, (const char* url, const char* path), {
    const source = new URL(UTF8ToString(url), document.baseURI).href;
    const target = UTF8ToString(path);
    Module.fetches = Module.fetches || {};
    if (Module.fetches[target] === 0) return;
    const get = async (from, to) => {
        const response = await fetch(from);
        if (!response.ok) throw new Error("HTTP " + response.status + ": " + from);
        const bytes = new Uint8Array(await response.arrayBuffer());
        FS.mkdirTree(to.slice(0, to.lastIndexOf("/") + 1));
        FS.writeFile(to, bytes);
        return bytes;
    };
    const getAll = async () => {
        const bytes = await get(source, target);
        if (!target.endsWith(".gltf")) return;
        const gltf = JSON.parse(new TextDecoder().decode(bytes));
        const folder = target.slice(0, target.lastIndexOf("/") + 1);
        const files = [...(gltf.buffers || []), ...(gltf.images || [])].map((part) => part.uri).filter((uri) => uri && !uri.startsWith("data:"));
        await Promise.all([...new Set(files)].map((uri) => get(new URL(uri, source).href, folder + decodeURIComponent(uri))));
    };
    Module.fetches[target] = 0;
    getAll().then(() => { Module.fetches[target] = 1; }, (error) => { console.error("[error] fetch: " + error.message); Module.fetches[target] = -1; });
});

// 0 while startFetch's files are on their way, 1 when all are in the file system, -1 when one failed (the console says why).
EM_JS(int, getFetchState, (const char* path), { return Module.fetches[UTF8ToString(path)]; });
#endif
// clang-format on
