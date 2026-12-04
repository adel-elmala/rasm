// clang-format off
#pragma once

#include "core/cacheFile.h"
#include "renderer/shaderCompiler.h"

#include <filesystem>
#include <string>
#include <unordered_map>

#if RASM_SLANG
#include <slang.h>
#include <slang-com-ptr.h>
#endif

namespace rasm
{
    // Empty in a renderer built without Slang (RASM_SLANG off), which never compiles.
    struct SlangContext
    {
#if RASM_SLANG
        struct LoadedModule
        {
            Slang::ComPtr<slang::IModule>                   module;
            std::string                                     path;
        };

        Slang::ComPtr<slang::IGlobalSession>                globalSession;
        Slang::ComPtr<slang::ISession>                      session;
        std::unordered_map<std::string, LoadedModule>       modules;
#endif
        ShaderCompiler::Target                              target          = ShaderCompiler::Target::SPIRV;
    };

    bool                createSlangContext(SlangContext& context, ShaderCompiler::Target target, const std::string& searchPath);
    bool                compileWithSlang(SlangContext& context, const std::filesystem::path& libDir, const std::string& sourceCode, const std::string& outputPath,
                                         const std::string& entryPointName, CachedShader& shader, bool& cacheable);
    void                hashSlangCompiler(CacheKey& key, ShaderCompiler::Target target);
    std::string         getSlangVersion();
}
// clang-format on
