// clang-format off
#pragma once

#include "assets/ktxImage.h"
#include "rasm/types.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace rasm
{

    enum class CookTextures
    {
        BC,             // BC7 color and data, BC5 normal maps, BC4 occlusion, zstd: no transcode at load; the device must sample BC
        UASTC,          // UASTC, zstd: transcoded at load to BC7, ASTC or ETC2, whatever the device samples
        ETC1S,          // ETC1S (BasisLZ): the smallest files, the lowest quality
    };

    enum class CookQuality
    {
        FAST,           // for builds that run often (CI, the examples)
        DEFAULT,
        BEST,
    };

    struct CookInput
    {
        std::string                 path;                                   // relative to CookOptions::sourceRoot, or absolute under it
        KtxSlot                     slot            = KtxSlot::COLOR;       // a lone texture: COLOR, DATA or NORMAL; a model reads it from its materials
    };

    struct CookOptions
    {
        std::string                 sourceRoot;
        std::string                 outDir;
        std::string                 depfile;                                // empty: none. Make syntax: the manifest, then every file read
        CookTextures                textures        = CookTextures::BC;
        CookQuality                 quality         = CookQuality::DEFAULT;
        uint32_t                    threads         = 0;                    // 0: the hardware's
        std::vector<CookInput>      models;                                 // .gltf, .glb, .obj files, or folders (every model under them)
        std::vector<CookInput>      textureFiles;                           // .png, .jpg, .jpeg
        std::vector<std::string>    environments;                           // .hdr images for loadEnvironment: RGBA16F KTX2, zstd
    };

    struct CookStats
    {
        uint32_t                    cooked          = 0;
        uint32_t                    upToDate        = 0;
        uint32_t                    failed          = 0;
        uint32_t                    texturesEncoded = 0;
        uint32_t                    texturesReused  = 0;                    // from the encoded texture cache (<outDir>/.cache)
    };

    // Cooks every input into outDir (a model into .rmesh, a texture into .ktx2) and writes outDir/rasm-cook.json. An
    // input whose files and options hash as in the manifest, and whose output is there, is skipped. False if one failed.
    bool                            cookAssets(const CookOptions& options, CookStats& stats);
    // levels: RGBA8 with its mips (R8G8B8A8_SRGB for COLOR, else UNORM; a normal map's renormalized). The KTX2 file for slot.
    bool                            encodeTexture(const TextureRaw& levels, KtxSlot slot, CookTextures textures, CookQuality quality, uint32_t threads,
                                                  std::vector<unsigned char>& ktx2, std::string& error);
    bool                            writeDepfile(const std::string& depfile, const std::filesystem::path& output, const std::vector<std::string>& inputs);

}
// clang-format on
