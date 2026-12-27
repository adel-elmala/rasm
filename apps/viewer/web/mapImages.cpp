#include "mapImages.h"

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
EM_JS(void, fetchMapImage, (int id, int number, const char* url), {
    const {stop, done} = Module.mapImages[id];
    fetch(UTF8ToString(url), {signal: AbortSignal.any([stop.signal, AbortSignal.timeout(30000)])}).then(async (answer) => {
        done.push({number, status: answer.status, bytes: new Uint8Array(await answer.arrayBuffer())});
    }).catch(() => done.push({number, status: 0, bytes: new Uint8Array(0)}));
});
// The next image that came: its number, the answer's status, 0 without one, and its size. 0 when there is none.
EM_JS(int, findMapImage, (int id, int* out), {
    const image = Module.mapImages[id].done[0];
    if (!image) return 0;
    HEAP32.set([image.number, image.status, image.bytes.length], out >> 2);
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
    }

    struct MapImages::Impl
    {
        std::string address;
        int id = 0;
        std::vector<MapTile> tiles; // by number
        std::vector<std::string> files;
    };

    namespace
    {
        // Every map's files have names of their own: a texture that is loaded is found again by its path.
        uint32_t fileCount = 0;

        std::string describeFailure(int status, bool isImage)
        {
            if (status == 0)
                return "the connection failed, or the server does not let web pages read its images (CORS)";
            if (status == 404 || status == 410 || status == 204)
                return "the server has no such image";
            if (status == 401 || status == 403)
                return "the server does not give its images to this page (error " + std::to_string(status) + ")";
            if (status == 200 && !isImage)
                return "the server's answer is not a PNG or JPEG image";
            return "the server answered with error " + std::to_string(status);
        }
    }

    MapImages::MapImages(const std::string &address) : impl(std::make_unique<Impl>())
    {
        impl->address = address;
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
        fetchMapImage(impl->id, static_cast<int>(impl->tiles.size()), getTileAddress(impl->address, tile).c_str());
        impl->tiles.push_back(tile);
    }

    void MapImages::take(std::vector<MapImage> &images)
    {
        images.clear();
        int found[3] = {};
        while (findMapImage(impl->id, found) != 0)
        {
            std::vector<char> bytes(static_cast<size_t>(found[2]));
            takeMapImage(impl->id, bytes.data());
            const MapTile tile = impl->tiles[static_cast<size_t>(found[0])];
            const int status = found[1];
            const bool isImage = isMapImage(bytes.data(), bytes.size());
            if (status != 200 || !isImage)
            {
                images.push_back({.tile = tile, .error = describeFailure(status, isImage), .lasting = status != 0 && status < 500 && status != 408 && status != 429});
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
            images.push_back({.tile = tile, .path = path});
        }
    }
}
