#include "mapImages.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <emscripten/em_js.h>
#include <fstream>

// MapImages in the web page: the browser gets the images, and keeps them for as long as the service says. The program
// asks for what came, because it must not be called while a frame waits for the GPU.

// clang-format off
EM_JS(int, openMapImages, (), {
    const all = Module.mapImages = Module.mapImages || [];
    all.push({stop: new AbortController(), done: []});
    return all.length - 1;
});
EM_JS(void, closeMapImages, (int id), {
    Module.mapImages[id].stop.abort();
    Module.mapImages[id] = null;
});
EM_JS(void, fetchMapImage, (int id, int number, const char* url, int maxBytes), {
    const {stop, done} = Module.mapImages[id];
    fetch(UTF8ToString(url), {signal: AbortSignal.any([stop.signal, AbortSignal.timeout(30000)])}).then(async (answer) => {
        const retryAfter = parseInt(answer.headers.get("Retry-After")) || 0;
        const tooLarge = Number(answer.headers.get("Content-Length")) > maxBytes;
        if (tooLarge) answer.body.cancel();
        const bytes = new Uint8Array(tooLarge ? 0 : await answer.arrayBuffer());
        const kept = bytes.length <= maxBytes;
        done.push({number, status: tooLarge || !kept ? -1 : answer.status, retryAfter, bytes: kept ? bytes : new Uint8Array(0)});
    }).catch(() => done.push({number, status: 0, retryAfter: 0, bytes: new Uint8Array(0)}));
});
// The next image that came: its number, the answer's status, 0 without one and -1 when it is too large, its size, and the
// seconds after which the server wants to be asked again. 0 when there is none.
EM_JS(int, findMapImage, (int id, int* out), {
    const image = Module.mapImages[id].done[0];
    if (!image) return 0;
    HEAP32.set([image.number, image.status, image.bytes.length, image.retryAfter], out >> 2);
    return 1;
});
EM_JS(void, takeMapImage, (int id, char* bytes), { HEAPU8.set(Module.mapImages[id].done.shift().bytes, bytes); });
// clang-format on

namespace viewer
{
    namespace
    {
        // The page's memory holds an image as a file until loadTexture has read it: far fewer than this are asked for at once.
        constexpr uint32_t KEPT_FILES = 64;
        constexpr int MAX_IMAGE_BYTES = 8 << 20;
    }

    struct MapImages::Impl
    {
        std::string address;
        int id = 0;
        std::vector<MapTile> tiles; // by number
        std::vector<std::string> files;
        std::vector<MapImage> failed; // at once, while the service is left alone
        ServicePause *pause = nullptr;
        bool answered = false; // the service lets this page read its images
    };

    namespace
    {
        // Every map's files have names of their own: a texture that is loaded is found again by its path.
        uint32_t fileCount = 0;

        std::string describeFailure(int status)
        {
            if (status < 0)
                return "the server's image is too large";
            if (status == 0)
                return "the connection failed, or the server does not let web pages read its images (CORS)";
            if (status == 404 || status == 410 || status == 204)
                return "the server has no such image";
            if (status == 401 || status == 403)
                return "the server does not give its images to this page (error " + std::to_string(status) + ")";
            return "the server answered with error " + std::to_string(status);
        }
    }

    MapImages::MapImages(const std::string &address, ServicePause &pause) : impl(std::make_unique<Impl>())
    {
        impl->address = address;
        impl->pause = &pause;
        impl->id = openMapImages();
    }

    MapImages::~MapImages()
    {
        closeMapImages(impl->id);
        for (const std::string &file : impl->files)
            std::remove(file.c_str());
    }

    void MapImages::request(const MapTile &tile)
    {
        const double pauseLeft = impl->pause->getSecondsLeft(std::chrono::steady_clock::now(), tile);
        if (pauseLeft > 0.0)
        {
            impl->failed.push_back({.tile = tile, .error = impl->pause->getError(), .retryAfter = pauseLeft});
            return;
        }
        fetchMapImage(impl->id, static_cast<int>(impl->tiles.size()), getTileAddress(impl->address, tile).c_str(), MAX_IMAGE_BYTES);
        impl->tiles.push_back(tile);
    }

    void MapImages::take(std::vector<MapImage> &images)
    {
        images.clear();
        images.swap(impl->failed);
        const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
        int found[4] = {};
        while (findMapImage(impl->id, found) != 0)
        {
            std::vector<char> bytes(static_cast<size_t>(found[2]));
            takeMapImage(impl->id, bytes.data());
            const MapTile tile = impl->tiles[static_cast<size_t>(found[0])];
            const int status = found[1];
            uint32_t side = 0;
            const std::string fault = status == 200 ? findImageFault(bytes.data(), bytes.size(), side) : describeFailure(status);
            if (status == 0 || status >= 500 || status == 408 || status == 429)
            {
                // Without an answer that the page may read: some services leave the CORS header out when they have no such
                // image, below their finest level.
                const MapFailure failure = status == 429 ? MapFailure::BUSY : status == 0 && impl->answered ? MapFailure::TILE_ONLY
                                                                                                            : MapFailure::AWAY;
                impl->pause->fail(now, tile, failure, found[3], fault);
                images.push_back({.tile = tile, .error = fault, .tileOnly = failure == MapFailure::TILE_ONLY, .retryAfter = impl->pause->getSecondsLeft(now, tile)});
                continue;
            }
            impl->answered = true;
            impl->pause->succeed(now, tile);
            if (!fault.empty())
            {
                images.push_back({.tile = tile, .error = fault, .lasting = true});
                continue;
            }
            const std::string path = "/map" + std::to_string(fileCount++) + ".png"; // whatever it is: loadTexture looks at its bytes
            std::ofstream(path, std::ios::binary).write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
            impl->files.push_back(path);
            if (impl->files.size() > KEPT_FILES)
            {
                std::remove(impl->files.front().c_str());
                impl->files.erase(impl->files.begin());
            }
            images.push_back({.tile = tile, .path = path, .side = side});
        }
    }
}
