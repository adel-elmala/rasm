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
    constexpr uint32_t          SHADER_PACK_VERSION     = 3;

    struct PackedShader
    {
        CacheKey                key;
        CacheKey                variantKey;             // ShaderCompiler::getVariantKey: what a pack-only renderer finds it by
        std::string             name;
        std::string             entryPoint;
        CachedShader            shader;
    };

    class ShaderPack
    {
    public:
        bool                                open(const std::filesystem::path& file, std::string& error);
        bool                                contains(const CacheKey& key) const;
        bool                                find(const CacheKey& key, CachedShader& shader) const;
        bool                                findVariant(const CacheKey& variantKey, CachedShader& shader) const;
        bool                                readAll(std::vector<PackedShader>& shaders) const;
        uint32_t                            getCount() const;
        ShaderCompiler::Target              getTarget() const;
        const std::string&                  getCompiler() const;
        const std::string&                  getEngine() const;
        const std::vector<CachedShader>&    getLayouts() const;

    private:
        struct Entry
        {
            CacheKey                        key;
            CacheKey                        variantKey;
            std::string                     name;
            std::string                     entryPoint;
            uint64_t                        offset          = 0;
            uint64_t                        size            = 0;
            uint64_t                        checksum        = 0;
        };

        bool                                readEntry(const Entry& entry, CachedShader& shader) const;

        std::filesystem::path               path;
        ShaderCompiler::Target              target          = ShaderCompiler::Target::SPIRV;
        std::string                         compiler;
        std::string                         engine;         // ShaderCompiler::getEngineVersion of the RASM that cooked it
        std::vector<CachedShader>           layouts;        // per push constant struct, the structs its shaders reach (no code)
        std::vector<Entry>                  entries;        // in key order
        std::vector<uint32_t>               variants;       // the entries in variant key order
    };

    bool                        writeShaderPack(const std::filesystem::path& file, ShaderCompiler::Target target, const std::string& compiler, const std::string& engine,
                                                std::vector<PackedShader>& shaders);
    bool                        readShaderRecord(const std::filesystem::path& file, std::vector<ShaderCompiler::Request>& requests, std::string& error);
    bool                        writeShaderRecord(const std::filesystem::path& file, const ShaderCompiler::Request* requests, uint32_t count);
}
// clang-format on
