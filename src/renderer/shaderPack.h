// clang-format off
#pragma once

#include "core/cacheFile.h"
#include "renderer/shaderCompiler.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace rasm
{
    constexpr uint32_t          SHADER_PACK_VERSION     = 1;

    struct PackedShader
    {
        CacheKey                key;
        std::string             name;
        std::string             entryPoint;
        CachedShader            shader;
    };

    class ShaderPack
    {
    public:
        bool                    open(const std::filesystem::path& file, std::string& error);
        bool                    find(const CacheKey& key, CachedShader& shader) const;
        bool                    readAll(std::vector<PackedShader>& shaders) const;
        uint32_t                getCount() const;
        const std::string&      getCompiler() const;

    private:
        struct Entry
        {
            CacheKey            key;
            std::string         name;
            std::string         entryPoint;
            uint64_t            offset          = 0;
            uint64_t            size            = 0;
            uint64_t            checksum        = 0;
        };

        bool                    readEntry(const Entry& entry, CachedShader& shader) const;

        std::filesystem::path   path;
        std::string             compiler;
        std::vector<Entry>      entries;
    };

    bool                        writeShaderPack(const std::filesystem::path& file, const std::string& compiler, std::vector<PackedShader>& shaders);
}
// clang-format on
