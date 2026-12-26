#include "readerMessages.h"
#include "scan.h"
#include "sortedFiles.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <emscripten/em_js.h>
#include <emscripten/emscripten.h>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// The program of the workers that read a scan for the page (rasm_viewer_reader): reader.js hands it the page's messages. It
// may block, on the network and on a file, which the page's own program must not. Stopping it is the page's: it ends the
// worker.

namespace
{
    // The sorted copy, in the page's memory.
    constexpr const char *SORTED_PATH = "/sorted.copc.laz";

    // pageWorkers.h's Kind.
    constexpr int NODE = 4;
    constexpr int NODE_FAILED = 5;

    std::unique_ptr<viewer::Scan> scan;
    const std::atomic<bool> neverCancelled = false;
}

// clang-format off
EM_JS(void, postSorting, (float progress), { postMessage({sorting: progress}); });
EM_JS(void, postFailed, (const char* text), { postMessage({failed: UTF8ToString(text)}); });
EM_JS(void, postReady, (), { postMessage({opened: null}); });
// The scan, and what the other workers open: the sorted copy, which the browser keeps outside this worker's memory, or the
// parts of the file on the web that were read so far.
EM_JS(void, postScan, (const char* bytes, int size, const char* sorted), {
    const opened = HEAPU8.slice(bytes, bytes + size).buffer;
    const source = {kept: Module.source.kept};
    const path = UTF8ToString(sorted);
    if (FS.analyzePath(path).exists) {
        const {contents, usedBytes} = FS.lookupPath(path).node;
        source.file = new Blob([contents.subarray(0, usedBytes)]);
    }
    postMessage({opened, source}, [opened]);
});
EM_JS(void, postNode, (int kind, const char* data, int size), {
    const bytes = HEAPU8.slice(data, data + size).buffer;
    postMessage({kind, bytes}, [bytes]);
});
// clang-format on

namespace viewer
{
    std::string getSortedPath(const std::string &)
    {
        return SORTED_PATH;
    }

    void touchSortedFile(const std::string &)
    {
    }

    void trimSortedFiles(uint64_t)
    {
    }
}

// packed: what the first worker found out about the scan, empty for the first.
extern "C" EMSCRIPTEN_KEEPALIVE void openScan(const char *path, const char *packed, int size)
{
    scan = std::make_unique<viewer::Scan>();
    std::string error;
    if (size > 0)
    {
        viewer::unpackScan({packed, packed + size}, *scan);
        scan->file = std::make_unique<rasm::CopcFile>();
        const bool opened = viewer::isWebAddress(path) ? viewer::openWebScan(path, *scan, neverCancelled, error) : scan->file->open(std::string(path), error);
        if (!opened)
            postFailed(error.c_str());
        else
            postReady();
        return;
    }
    float sent = -1.0f;
    const auto sorting = [&sent](float progress)
    {
        if (progress - sent < 0.005f)
            return;
        sent = progress;
        postSorting(progress);
    };
    if (!viewer::readScan(path, *scan, neverCancelled, sorting, error))
    {
        postFailed(error.c_str());
        return;
    }
    const std::vector<char> bytes = viewer::packScan(*scan);
    postScan(bytes.data(), static_cast<int>(bytes.size()), SORTED_PATH);
}

// Of the node's bytes in the file.
extern "C" EMSCRIPTEN_KEEPALIVE double getNodeOffset(uint32_t node)
{
    return static_cast<double>(scan->file->getNodeRange(node).offset);
}

extern "C" EMSCRIPTEN_KEEPALIVE double getNodeSize(uint32_t node)
{
    return static_cast<double>(scan->file->getNodeRange(node).size);
}

extern "C" EMSCRIPTEN_KEEPALIVE void readNode(uint32_t node)
{
    viewer::NodePoints points;
    if (viewer::readNodePoints(*scan, node, points))
    {
        const std::vector<char> bytes = viewer::packPoints(points);
        postNode(NODE, bytes.data(), static_cast<int>(bytes.size()));
    }
    else
        postNode(NODE_FAILED, nullptr, 0);
}
