// clang-format off
#pragma once

#include "assets/meshData.h"
#include "assets/ktxImage.h"
#include "rasm/material.h"
#include "rasm/render/resource.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace rasm
{
    // A material as an import reads it: the Material without handles, and per slot the texture it samples (a glTF
    // texture index, or an index of CookedModel::textures; -1: none).
    struct ImportMaterial
    {
        Material                        material    = {};
        int32_t                         textures[MAX_TEXTURE_SLOTS] = {-1, -1, -1, -1, -1, -1};
    };

    struct GltfImageTarget
    {
        Format                          format      = Format::UNKNOWN;
        bool                            normals     = false;    // a normal map's levels are renormalized
        float                           alphaCutoff = 0.0f;     // getImageCutoff
        std::shared_ptr<TextureRaw>     levels;                 // also in GLTFRaw::ktxImages or imageLevels; empty when it failed
    };

    // One glTF image's job: its file bytes are decoded once (PNG, JPEG) or read as KTX2, and each target gets its levels.
    struct GltfImageWork
    {
        int                             source      = -1;       // the glTF image
        bool                            ktx         = false;
        std::string                     name;
        uint64_t                        bytes       = 0;        // the levels it makes, from the image's header
        uint64_t                        fileBytes   = 0;        // the image's bytes in the file, kept until the model's jobs end
        std::vector<GltfImageTarget>    targets;
    };

    GLTFRaw     importMeshFile(const std::string& path, uint64_t supportedTextureFormats);
    GLTFRaw     parseMeshFile(const std::string& path, uint64_t supportedTextureFormats, std::vector<GltfImageWork>& images);
    void        runImageWork(const tinygltf::Model& model, GltfImageWork& work);
    void        finishImageWork(GLTFRaw& raw);
    int         getBasisuSource(const tinygltf::Model& model, int textureIndex);
    // The glTF material's factors, alpha, texture transforms and texture indices; unlit materials read only base color.
    ImportMaterial  readGltfMaterial(const tinygltf::Model& model, int materialIndex);
    // What a texture in this slot holds: color (sRGB), data, a normal map or occlusion.
    KtxSlot     getKtxSlot(PbrSlot slot);
    // A glTF sampler as one of the shared samplers: wrapS for u, wrapT for v, and one filter for near and far.
    SamplerType getGltfSamplerType(const tinygltf::Model& model, int samplerIndex);
    uint64_t    getKtxSlotKey(int image, KtxSlot slot);
    uint64_t    getKtxImageKey(int image, Format format);
    uint64_t    getImageLevelsKey(int image, KtxSlot slot);
    // The alpha at which the MASK materials with this image as their base color cut it out, for buildTextureLevels. 0: none
    // does, or a BLEND material also reads its alpha.
    float       getImageCutoff(const tinygltf::Model& model, int image);
}
// clang-format on
