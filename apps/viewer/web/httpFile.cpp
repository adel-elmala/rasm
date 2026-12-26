#include "httpFile.h"

#include <algorithm>
#include <chrono>
#include <emscripten/em_js.h>
#include <thread>

// HttpFile in the workers of the web page, which it blocks. It opens the file: the page asked for its size and its start
// before it made the worker (page.js), and the worker fetches each node before it is read (reader.js).

// clang-format off
// The bytes received, or minus the answer's status, 0 without an answer. The parts read first stay, up to 4 MB: the other
// workers open the file with them (reader.cpp's postScan).
EM_JS(int, requestRange, (const char* url, double offset, double size, char* bytes), {
    const {kept, fetched} = Module.source;
    for (const [start, data] of fetched ? [fetched] : kept) {
        if (offset < start || offset + size > start + data.length) continue;
        HEAPU8.set(data.subarray(offset - start, offset - start + size), bytes);
        return size;
    }
    const request = new XMLHttpRequest();
    request.open("GET", UTF8ToString(url), false);
    request.responseType = "arraybuffer";
    request.timeout = getTimeout(size); // reader.js
    request.setRequestHeader("Range", `bytes=${offset}-${offset + size - 1}`);
    try {
        request.send();
    } catch {
        return 0;
    }
    if (request.status !== 206) return -request.status;
    const data = new Uint8Array(request.response);
    if (data.length === 0 || data.length > size) return -206;
    HEAPU8.set(data, bytes);
    if (kept.reduce((sum, part) => sum + part[1].length, data.length) <= 4 << 20) kept.push([offset, data]);
    return data.length;
});
EM_JS(double, getSourceSize, (), { return Module.source.size; });
// clang-format on

namespace viewer
{
    namespace
    {
        constexpr uint32_t OPEN_TRIES = 3;
        constexpr auto FIRST_WAIT = std::chrono::milliseconds(250);
    }

    struct HttpFile::Impl
    {
        std::string url;
        uint64_t size = 0;
        std::string failure;
    };

    HttpFile::HttpFile() : impl(std::make_unique<Impl>())
    {
    }

    HttpFile::~HttpFile() = default;

    bool HttpFile::open(const std::string &url, const std::atomic<bool> &, std::string &)
    {
        impl->url = url;
        impl->size = static_cast<uint64_t>(getSourceSize());
        return true;
    }

    // reader.js and page.js ask again for a node that did not come.
    void HttpFile::setPatient(const std::atomic<bool> &)
    {
    }

    uint64_t HttpFile::getSize() const
    {
        return impl->size;
    }

    bool HttpFile::read(uint64_t offset, uint64_t size, char *bytes, std::string &error) const
    {
        uint32_t tries = 0;
        for (uint64_t done = 0; done < size;)
        {
            const int received = requestRange(impl->url.c_str(), static_cast<double>(offset + done), static_cast<double>(size - done), bytes + done);
            if (received > 0)
            {
                done += static_cast<uint64_t>(received);
                continue;
            }
            const int status = -received;
            const bool lost = status == 0 || status == 408 || status == 429 || status >= 500;
            if (lost && ++tries < OPEN_TRIES)
            {
                std::this_thread::sleep_for(tries * FIRST_WAIT);
                continue;
            }
            if (status == 0)
                error = "the connection failed";
            else if (status == 206 || status == 200 || status == 416)
                error = "the server's answer is not the part that was asked for";
            else
                error = "the server answered with error " + std::to_string(status);
            impl->failure = error;
            return false;
        }
        return true;
    }

    std::string HttpFile::getFailure() const
    {
        return impl->failure;
    }

    bool HttpFile::isWaiting() const
    {
        return false;
    }
}
