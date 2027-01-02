// clang-format off
#pragma once

#include "renderer/pipelineWarmup.h"
#include "renderer/shaderCompiler.h"

#include <cstdint>
#include <string>
#include <vector>

namespace rasm
{
    struct ShaderCookOptions
    {
        std::string                 shaderDir;                              // the shaders the game ships (RendererConfig::shaderDir)
        std::string                 out;                                    // the pack, like <package>/shaders.rpak
        std::string                 list;                                   // empty: none. The application's own shaders, one per line
        std::string                 record;                                 // empty: none. The application's shaders made in code (RendererConfig::shaderRecord)
        std::string                 depfile;                                // empty: none. Make syntax: the pack, then every file read
        std::vector<std::string>    from;                                   // packs whose shaders are kept like out's (tools/dxil_check.py merges its shards)
        uint32_t                    threads         = 0;                    // 0: the hardware's
        ShaderCompiler::Target      target          = ShaderCompiler::Target::SPIRV;    // SPIRV, DXIL (needs DXC beside Slang: RASM_D3D12), WGSL or MSL
        PackEffects                 effects;                                // --without leaves an effect's shaders out
        bool                        check           = false;                // WGSL or MSL: out is a report of every shader, no pack (checkTextShaders)
        uint32_t                    shardIndex      = 0;                    // with shardCount > 1, only every shardCount-th shader from this one
        uint32_t                    shardCount      = 1;
    };

    struct ShaderCookStats
    {
        uint32_t                    shaders         = 0;
        uint32_t                    reused          = 0;                    // from the pack that was at out, or a --from pack
        uint32_t                    compiled        = 0;
        bool                        written         = false;                // false: the pack at out had every shader already
    };

    struct ShaderListEntry
    {
        std::string                 name;
        std::string                 stage;                                  // vert, frag, comp, task or mesh
        std::string                 entryPoint;
        std::string                 file;                                   // relative to the list's folder
    };

    bool                            parseShaderList(const std::string& text, std::vector<ShaderListEntry>& entries, std::string& error);
    bool                            cookShaders(const ShaderCookOptions& options, ShaderCookStats& stats);
    bool                            checkTextShaders(const ShaderCookOptions& options, ShaderCookStats& stats);
}
// clang-format on
