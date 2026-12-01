// clang-format off
#pragma once

#include "core/cacheFile.h"
#include "renderer/shaderCompiler.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace rasm
{
    constexpr uint32_t          SHADER_CACHE_VERSION    = 1;
    constexpr uint64_t          MAX_SHADER_CACHE_BYTES  = 256ull << 20;

    struct ByteWriter
    {
        std::vector<uint8_t>    bytes;

        void                    putNumber(uint32_t value);
        void                    putNumber64(uint64_t value);
        void                    putString(const std::string& text);
    };

    struct ByteReader
    {
        const uint8_t*          data                = nullptr;
        size_t                  size                = 0;
        size_t                  position            = 0;
        bool                    failed              = false;

        uint32_t                getNumber();
        uint64_t                getNumber64();
        std::string             getString();
        uint32_t                getCount(size_t minimumBytes);
    };

    void                        encodeCachedShader(const CachedShader& shader, ByteWriter& writer);
    bool                        decodeCachedShader(ByteReader& reader, CachedShader& shader);
    bool                        readCachedShader(const std::filesystem::path& path, const CacheKey& key, CachedShader& shader);
    bool                        writeCachedShader(const std::filesystem::path& path, const CacheKey& key, const CachedShader& shader);
}
// clang-format on
