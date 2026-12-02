// clang-format off
#pragma once

#include "assets/ktxImage.h"
#include "assets/meshData.h"
#include "assets/meshImport.h"
#include "core/cacheFile.h"
#include "rasm/material.h"
#include "rasm/render/resource.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace rasm
{

    // A cooked model (.rmesh, written by rasm-cook): what a glTF or OBJ import builds on the workers (sub-meshes with their
    // LODs and meshlets, the animation), its materials, and its textures as KTX2 files. Little-endian, sections 16 B aligned.
    constexpr char                  COOKED_MESH_MAGIC[8]        = {'R', 'A', 'S', 'M', 'M', 'E', 'S', 'H'};
    constexpr uint16_t              COOKED_MESH_MAJOR           = 1;        // a reader refuses another major
    constexpr uint16_t              COOKED_MESH_MINOR           = 1;        // a newer minor only adds sections, which a reader skips (1: NODE_NAMES)
    constexpr uint32_t              COOKED_LAYOUT_VERSION       = 1;        // what the geometry means: bump when the pool layout, the LODs or the meshlets change

    constexpr uint32_t              COOKED_FLAG_BLOCK_TEXTURES  = 1;        // textures stored in a block format (BC), which the device must sample
    constexpr uint32_t              COOKED_FLAG_BASIS_TEXTURES  = 2;        // Basis textures (UASTC, ETC1S), transcoded at load

    enum class CookedSection : uint32_t
    {
        SUB_MESHES  = 1,
        ANIMATION   = 2,
        MATERIALS   = 3,
        TEXTURES    = 4,
        BLOBS       = 5,
        NODE_NAMES  = 6,        // minor 1: the names of the animation's nodes (findAnimationNode); optional
    };

    struct CookedHeader
    {
        char                        magic[8];
        uint16_t                    major;
        uint16_t                    minor;
        uint32_t                    layoutKey;                              // getCookedLayoutKey of the cook
        uint64_t                    fileSize;
        uint64_t                    contentHigh;                            // the content hash: the sources and every cook option
        uint64_t                    contentLow;
        uint32_t                    sectionCount;
        uint32_t                    flags;                                  // COOKED_FLAG_*
        uint8_t                     reserved[16];
    };

    struct CookedSectionEntry
    {
        uint32_t                    type;
        uint32_t                    reserved;
        uint64_t                    offset;
        uint64_t                    size;
    };

    struct CookedBlob
    {
        uint64_t                    offset          = 0;                    // in CookedModel::bytes
        uint64_t                    size            = 0;
    };

    struct CookedTexture
    {
        std::string                 name;
        SamplerType                 sampler         = SamplerType::LINEAR_REPEAT;
        KtxSlot                     slot            = KtxSlot::COLOR;
        uint32_t                    blob            = 0;                    // a KTX2 file
        Format                      format          = Format::UNKNOWN;      // at load: the format the device reads it in
        std::shared_ptr<TextureRaw> levels;                                 // at load: its levels, shared by the textures of one blob and format
    };

    struct CookedModel
    {
        CacheKey                    contentHash;
        uint32_t                    flags           = 0;
        std::vector<ImportMaterial> materials;
        std::vector<CookedTexture>  textures;
        std::vector<CookedBlob>     blobs;
        std::vector<unsigned char>  bytes;                                  // writing: the blobs one after another; reading: the whole file
    };

    uint32_t                        getCookedLayoutKey();
    bool                            isCookedMesh(const unsigned char* bytes, size_t size);
    // The magic, the major version and the layout key: what a load checks before it starts.
    bool                            checkCookedHeader(const unsigned char* bytes, size_t size, CookedHeader& header, std::string& error);
    std::vector<unsigned char>      writeCookedMesh(const GLTFRaw& raw, const CookedModel& model);
    // Checks the header, every section's bounds and every index the GPU or the animation will read, then fills raw (its
    // sub-meshes and animation) and model (materials, textures, blobs). model.bytes must already hold the file.
    bool                            readCookedMesh(CookedModel& model, GLTFRaw& raw, std::string& error);
    // Drops the coarser LODs and their meshlets (RendererConfig::meshLods off).
    void                            dropCookedLods(ObjRaw& raw);

}
// clang-format on
