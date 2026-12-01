#include "cook.h"

#include "spdlog/spdlog.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace
{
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
        "  --threads <n>            0 (default): every hardware thread\n"
        "  --depfile <file>         writes the files read, for a build system (Make syntax)\n"
        "\n"
        "Models are .gltf, .glb and .obj files; a folder adds every model under it. A model or texture whose files and\n"
        "options are unchanged since the last cook is skipped.\n";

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
}

int main(int argc, char **argv)
{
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
