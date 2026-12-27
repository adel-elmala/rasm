#include "pageWorkers.h"

#include <emscripten/em_js.h>

// clang-format off
EM_JS(int, openWorkers, (const char* path), { return Module.viewer.open(UTF8ToString(path)); });
EM_JS(void, closeWorkers, (int id), { Module.viewer.close(id); });
EM_JS(void, readWorkerNode, (int id, uint32_t node, uint32_t request, int first), { Module.viewer.read(id, {node, request, first: first !== 0}); });
EM_JS(void, dropLaterNodes, (int id), { Module.viewer.dropLater(id); });
// The next message's kind, node, size of its bytes, progress in thousandths, request and first. 0 without one.
EM_JS(int, peekWorkerMessage, (int id, uint32_t* out), {
    const message = Module.viewer.messages(id)[0];
    if (!message) return 0;
    HEAPU32.set([message.kind, message.node ?? 0, message.bytes?.length ?? 0, (message.value ?? 0) * 1000, message.request ?? 0, message.first ? 1 : 0], out >> 2);
    return 1;
});
EM_JS(void, takeWorkerMessage, (int id, char* bytes), {
    const message = Module.viewer.messages(id).shift();
    if (message.bytes) HEAPU8.set(message.bytes, bytes);
});
// clang-format on

namespace viewer
{
    PageWorkers::PageWorkers(const std::string &path) : id(openWorkers(path.c_str()))
    {
    }

    PageWorkers::~PageWorkers()
    {
        closeWorkers(id);
    }

    void PageWorkers::read(uint32_t node, uint32_t request, bool first)
    {
        readWorkerNode(id, node, request, first ? 1 : 0);
    }

    void PageWorkers::dropLater()
    {
        dropLaterNodes(id);
    }

    bool PageWorkers::take(Message &message)
    {
        uint32_t next[6];
        if (peekWorkerMessage(id, next) == 0)
            return false;
        message.kind = static_cast<Kind>(next[0]);
        message.node = next[1];
        message.progress = static_cast<float>(next[3]) / 1000.0f;
        message.request = next[4];
        message.first = next[5] != 0;
        message.bytes.resize(next[2]);
        takeWorkerMessage(id, message.bytes.data());
        return true;
    }
}
