#include "cook.h"
#include "cookShaders.h"

#include "spdlog/spdlog.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#ifdef _WIN32
#include <crtdbg.h>
#include <windows.h>
#endif

namespace
{
    // A failed assert ends a debug build with a message. Its dialog box would hold up the build that runs the cook.
    void reportErrorsToStderr()
    {
#ifdef _WIN32
        SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
        _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
        _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
        _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
        _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_FILE);
        _CrtSetReportFile(_CRT_ERROR, _CRTDBG_FILE_STDERR);
#endif
    }

    constexpr const char *USAGE =
        "rasm-cook: cooks models and textures into a package that RASM loads without importing them.\n"
        "\n"
        "  rasm-cook --source <root> --out <dir> [options] <model or folder>...\n"
        "\n"
        "  --source <root>          the folder the inputs and the package's paths are relative to (the game's assetRoot)\n"
        "  --out <dir>              the package: <dir>/rasm-cook.json, a .rmesh per model, a .ktx2 per texture\n"
        "  --textures bc|uastc|etc1s  bc (default): BC7, BC5, BC4, no transcode at load; uastc: any device; etc1s: smallest\n"
        "  --quality fast|default|best  the texture encoder's effort (default: default)\n"
        "  --color-texture <file>   a lone texture read as color (sRGB); also --data-texture, --normal-texture\n"
        "  --environment <file.hdr> an environment for loadEnvironment, cooked to RGBA16F KTX2 with zstd\n"
        "  --threads <n>            0 (default): every hardware thread\n"
        "  --depfile <file>         writes the files read, for a build system (Make syntax)\n"
        "\n"
        "Models are .gltf, .glb and .obj files; a folder adds every model under it. A model or texture whose files and\n"
        "options are unchanged since the last cook is skipped.\n"
        "\n"
        "  rasm-cook shaders --shaders <dir> --out <file.rpak> [--target spirv|dxil|wgsl|msl] [--list <file>] [--record <file>] [--depfile <file>]\n"
        "                    [--without <effect>]... [--threads <n>] [--shard <i>/<n>] [--from <file.rpak>]... [--check]\n"
        "\n"
        "  --shaders <dir>          the shader folder the game ships (RendererConfig::shaderDir)\n"
        "  --out <file.rpak>        the shader pack (RendererConfig::shaderPack): the code of every shader the renderer can\n"
        "                           ask for, so a game starts without compiling and can ship a RASM built without Slang\n"
        "  --target <name>          spirv (default): Vulkan's code; dxil: D3D12's, shader model 6.6, which needs DXC beside\n"
        "                           Slang (a build with RASM_D3D12); wgsl: WebGPU's; msl: Metal's\n"
        "  --check                  with wgsl or msl: no pack, --out gets a report of every shader through Slang and the\n"
        "                           backend's compiler (a build with RASM_WEBGPU or RASM_METAL)\n"
        "  --without <effect>       occlusion (ambient occlusion and environment shadows), fog or soft-shadows: no shaders for it. For a\n"
        "                           game with shaderPackOnly that never turns it on: a view that does is not drawn\n"
        "  --shard <i>/<n>          only every n-th shader, from the i-th (0 to n - 1), so n processes share a cook\n"
        "  --from <file.rpak>       a pack whose shaders are kept like the --out pack's (dxil_check.py merges its shards)\n"
        "  --list <file>            the application's own shaders, a line each: <name> <vert|frag|comp|task|mesh> <entry point>\n"
        "                           <file>, with the name given to createPipeline, createComputePipeline or createShader\n"
        "  --record <file>          the application's shaders made in code, as a run with RendererConfig::shaderRecord wrote them\n"
        "\n"
        "A shader the pack already holds, from the same Slang and options, is kept; an unchanged pack is not written again.\n"
        "A renderer with RendererConfig::shaderPackOnly finds each shader by its name, entry point and defines, so the game\n"
        "ships the pack and no .slang file.\n";

    bool parseTextures(const char *text, rasm::CookTextures &textures)
    {
        if (std::strcmp(text, "bc") == 0)
            textures = rasm::CookTextures::BC;
        else if (std::strcmp(text, "uastc") == 0)
            textures = rasm::CookTextures::UASTC;
        else if (std::strcmp(text, "etc1s") == 0)
            textures = rasm::CookTextures::ETC1S;
        else
            return false;
        return true;
    }

    bool parseQuality(const char *text, rasm::CookQuality &quality)
    {
        if (std::strcmp(text, "fast") == 0)
            quality = rasm::CookQuality::FAST;
        else if (std::strcmp(text, "default") == 0)
            quality = rasm::CookQuality::DEFAULT;
        else if (std::strcmp(text, "best") == 0)
            quality = rasm::CookQuality::BEST;
        else
            return false;
        return true;
    }

    // "<i>/<n>", with i < n.
    bool parseShard(const char *text, uint32_t &index, uint32_t &count)
    {
        char *end = nullptr;
        index = static_cast<uint32_t>(std::strtoul(text, &end, 10));
        if (end == text || *end != '/')
            return false;
        const char *countText = end + 1;
        count = static_cast<uint32_t>(std::strtoul(countText, &end, 10));
        return end != countText && *end == '\0' && index < count;
    }

    int cookShaderPack(int argc, char **argv)
    {
        rasm::ShaderCookOptions options;
        for (int i = 2; i < argc; ++i)
        {
            const char *arg = argv[i];
            const bool hasValue = i + 1 < argc;
            if (std::strcmp(arg, "--shaders") == 0 && hasValue)
                options.shaderDir = argv[++i];
            else if (std::strcmp(arg, "--out") == 0 && hasValue)
                options.out = argv[++i];
            else if (std::strcmp(arg, "--list") == 0 && hasValue)
                options.list = argv[++i];
            else if (std::strcmp(arg, "--record") == 0 && hasValue)
                options.record = argv[++i];
            else if (std::strcmp(arg, "--depfile") == 0 && hasValue)
                options.depfile = argv[++i];
            else if (std::strcmp(arg, "--from") == 0 && hasValue)
                options.from.emplace_back(argv[++i]);
            else if (std::strcmp(arg, "--threads") == 0 && hasValue)
                options.threads = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
            else if (std::strcmp(arg, "--check") == 0)
                options.check = true;
            else if (std::strcmp(arg, "--without") == 0 && hasValue)
            {
                const char *effect = argv[++i];
                if (std::strcmp(effect, "occlusion") == 0)
                    options.effects.occlusion = false;
                else if (std::strcmp(effect, "fog") == 0)
                    options.effects.fog = false;
                else if (std::strcmp(effect, "soft-shadows") == 0)
                    options.effects.softShadows = false;
                else
                {
                    spdlog::error("rasm-cook shaders: --without {}: expected occlusion, fog or soft-shadows.", effect);
                    return 2;
                }
            }
            else if (std::strcmp(arg, "--shard") == 0 && hasValue)
            {
                if (!parseShard(argv[++i], options.shardIndex, options.shardCount))
                {
                    spdlog::error("rasm-cook shaders: --shard {}: expected <i>/<n> with i < n.", argv[i]);
                    return 2;
                }
            }
            else if (std::strcmp(arg, "--target") == 0 && hasValue)
            {
                const char *target = argv[++i];
                if (std::strcmp(target, "spirv") != 0 && std::strcmp(target, "dxil") != 0 && std::strcmp(target, "wgsl") != 0 && std::strcmp(target, "msl") != 0)
                {
                    spdlog::error("rasm-cook shaders: --target {}: expected spirv, dxil, wgsl or msl.", target);
                    return 2;
                }
                options.target = std::strcmp(target, "dxil") == 0   ? rasm::ShaderCompiler::Target::DXIL
                                 : std::strcmp(target, "wgsl") == 0 ? rasm::ShaderCompiler::Target::WGSL
                                 : std::strcmp(target, "msl") == 0  ? rasm::ShaderCompiler::Target::MSL
                                                                    : rasm::ShaderCompiler::Target::SPIRV;
            }
            else
            {
                spdlog::error("rasm-cook shaders: unknown option {} (--help lists them).", arg);
                return 2;
            }
        }
        if (options.shaderDir.empty() || options.out.empty())
        {
            std::fputs(USAGE, stderr);
            return 2;
        }
        rasm::ShaderCookStats stats;
        if (options.check && options.target != rasm::ShaderCompiler::Target::WGSL && options.target != rasm::ShaderCompiler::Target::MSL)
        {
            spdlog::error("rasm-cook shaders: --check needs --target wgsl or msl.");
            return 2;
        }
        if (options.check && (!options.list.empty() || !options.record.empty() || !options.depfile.empty() || !options.from.empty()))
        {
            spdlog::error("rasm-cook shaders: --check reads the renderer's own shaders only: leave out --list, --record, --depfile and --from.");
            return 2;
        }
        if (options.check)
            return rasm::checkTextShaders(options, stats) ? 0 : 1;
        return rasm::cookShaders(options, stats) ? 0 : 1;
    }
}

int main(int argc, char **argv)
{
    reportErrorsToStderr();
    if (argc > 1 && std::strcmp(argv[1], "shaders") == 0)
        return cookShaderPack(argc, argv);
    rasm::CookOptions options;
    for (int i = 1; i < argc; ++i)
    {
        const char *arg = argv[i];
        const bool hasValue = i + 1 < argc;
        if ((std::strcmp(arg, "--help") == 0 || std::strcmp(arg, "-h") == 0))
        {
            std::fputs(USAGE, stdout);
            return 0;
        }
        if (std::strcmp(arg, "--source") == 0 && hasValue)
            options.sourceRoot = argv[++i];
        else if (std::strcmp(arg, "--out") == 0 && hasValue)
            options.outDir = argv[++i];
        else if (std::strcmp(arg, "--depfile") == 0 && hasValue)
            options.depfile = argv[++i];
        else if (std::strcmp(arg, "--threads") == 0 && hasValue)
            options.threads = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        else if (std::strcmp(arg, "--textures") == 0 && hasValue)
        {
            if (!parseTextures(argv[++i], options.textures))
            {
                spdlog::error("rasm-cook: --textures takes bc, uastc or etc1s, not {}.", argv[i]);
                return 2;
            }
        }
        else if (std::strcmp(arg, "--quality") == 0 && hasValue)
        {
            if (!parseQuality(argv[++i], options.quality))
            {
                spdlog::error("rasm-cook: --quality takes fast, default or best, not {}.", argv[i]);
                return 2;
            }
        }
        else if (std::strcmp(arg, "--color-texture") == 0 && hasValue)
            options.textureFiles.push_back({.path = argv[++i], .slot = rasm::KtxSlot::COLOR});
        else if (std::strcmp(arg, "--data-texture") == 0 && hasValue)
            options.textureFiles.push_back({.path = argv[++i], .slot = rasm::KtxSlot::DATA});
        else if (std::strcmp(arg, "--normal-texture") == 0 && hasValue)
            options.textureFiles.push_back({.path = argv[++i], .slot = rasm::KtxSlot::NORMAL});
        else if (std::strcmp(arg, "--environment") == 0 && hasValue)
            options.environments.push_back(argv[++i]);
        else if (arg[0] == '-')
        {
            spdlog::error("rasm-cook: unknown option {} (--help lists them).", arg);
            return 2;
        }
        else
            options.models.push_back({.path = arg});
    }
    if (options.sourceRoot.empty() || options.outDir.empty())
    {
        std::fputs(USAGE, stderr);
        return 2;
    }
    rasm::CookStats stats;
    return rasm::cookAssets(options, stats) ? 0 : 1;
}
