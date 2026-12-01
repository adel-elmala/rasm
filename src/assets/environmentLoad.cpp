#include "assets/assetLoaderImpl.h"
#include "assets/environmentImage.h"
#include "assets/loadJobs.h"
#include "core/workerPool.h"
#include "platform/paths.h"

#include "spdlog/spdlog.h"
#include "tracy/Tracy.hpp"

#include "stb_image.h"

#include <cstdint>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace rasm
{
    namespace
    {
        // Runs on a worker thread: it must not touch the renderer. A .hdr is decoded to RGBA16F; rasm-cook's KTX2 holds
        // those texels already.
        EnvironmentRaw decodeEnvironment(const std::string &path, bool ktx2)
        {
            ZoneScoped;

            EnvironmentRaw raw;
            if (!ktx2)
            {
                decodeHdrEnvironment(path, raw);
                return raw;
            }
            std::ifstream file(pathFromUtf8(path), std::ios::binary | std::ios::ate);
            std::vector<unsigned char> bytes(file ? static_cast<size_t>(file.tellg()) : 0);
            file.seekg(0);
            file.read(reinterpret_cast<char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
            std::string error;
            if (!decodeKtxEnvironment(bytes.data(), bytes.size(), raw, error))
            {
                spdlog::error("Failed to read the environment image {}: {}", path, error);
                return {};
            }
            return raw;
        }
    }

    // A .hdr image, or with cookedRoot its cooked KTX2 (rasm-cook --environment).
    EnvironmentHandle AssetLoader::Impl::loadEnvironment(const std::string &assetPath)
    {
        std::string path;
        if (!findCookedPath(assetPath, path))
            return {};
        const auto extension = path.substr(path.find_last_of('.') + 1);
        if (extension != "hdr" && extension != "ktx2")
        {
            spdlog::error("loadEnvironment reads Radiance .hdr images, not .{}: {}", extension, path);
            return {};
        }
        // Only the header is read here, so a missing or broken file fails at once.
        const bool ktx2 = extension == "ktx2";
        uint32_t width = 0;
        uint32_t height = 0;
        std::string error;
        int stbWidth, stbHeight, channels;
        if (ktx2 ? !readKtxEnvironmentSize(path, width, height, error) : (!stbi_info(path.c_str(), &stbWidth, &stbHeight, &channels) || !stbi_is_hdr(path.c_str())))
        {
            spdlog::error("Failed to read the environment image {}{}{}", path, error.empty() ? "" : ": ", error);
            return {};
        }
        if (!ktx2)
        {
            width = static_cast<uint32_t>(stbWidth);
            height = static_cast<uint32_t>(stbHeight);
        }

        const EnvironmentHandle handle = renderer->createEnvironment(path);
        // While a .hdr decodes, the 16-byte floats stb_image gives and the 8-byte RGBA16F texels; while a .ktx2 does, the
        // file, libktx's inflated copy and the texels; then the texels alone.
        auto job = std::make_shared<EnvironmentLoadJob>();
        WorkerPool *pool = workers.get();
        auto decode = [job, pool, path, ktx2]()
        {
            if (!job->ticket.cancelled)
                job->raw = decodeEnvironment(path, ktx2);
            pool->setLoadBytes(job->ticket, job->raw.pixels.size() * sizeof(uint16_t));
            pool->finishLoad(job->ticket);
        };
        pool->push({.run = std::move(decode), .bytes = static_cast<uint64_t>(width) * static_cast<uint64_t>(height) * 24, .ticket = std::shared_ptr<LoadTicket>(job, &job->ticket)});
        pendingEnvironments.push_back({handle, path, std::move(job)});
        return handle;
    }
}
