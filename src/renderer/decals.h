// clang-format off
#pragma once

#include "rasm/decal.h"
#include "rasm/handle.h"
#include "rasm/scene.h"
#include "rasm/types.h"
#include "renderer/gpuTable.h"
#include "renderer/uberMaterialTypes.h"

#include <cstdint>
#include <vector>

namespace rasm
{

    struct DecalState
    {
        DecalDesc                       desc                                            = {};
        SceneHandle                     scene                                           = {};
        uint64_t                        generation                                      = 0;    // its handle's
        uint64_t                        serial                                          = 0;    // creation order: the later of two equal priorities is on top
        bool                            alive                                           = false;
        bool                            ready                                           = false;    // its textures are loaded and its row written: it is in its scene's list
        bool                            albedoLost                                      = false;    // destroyTexture took its albedo: hidden until updateDecal
    };

    struct SceneDecalList
    {
        std::vector<uint32_t>           rows;                                                   // decal table rows, the topmost first
        BufferHandle                    buffers[MAX_FRAMES_IN_FLIGHT]                   = {};
        uint32_t                        bufferCapacity[MAX_FRAMES_IN_FLIGHT]            = {};
        uint8_t                         staleSlots                                      = 0;
        bool                            rebuild                                         = false;
    };

    struct GpuDecals
    {
        HandlePool                      handles                                         = HandlePool(1u << 20);
        std::vector<DecalState>         decals;                                                 // by handle index, which is its table row
        uint64_t                        serial                                          = 0;
        GpuTable                        table;                                                  // gfx::Decal by row, made at the first decal
        std::vector<uint32_t>           waiting;                                                // rows whose textures still load
        SceneDecalList                  lists[MAX_SCENES];
        PipelineHandle                  clustersPipeline                                = {};
        std::vector<TextureHandle>      passTextures;                                           // tier B: scratch, the textures of a scene's decals that a pass binds
    };

    // A decal's place in its scene's list: higher priority first, then the later one first.
    struct DecalOrder
    {
        int32_t                         priority                                        = 0;
        uint64_t                        serial                                          = 0;
        uint32_t                        row                                             = 0;
    };

    bool                                hasSceneDecals(const GpuDecals& decals, SceneHandle scene, uint32_t frame);
    const char*                         checkDecalDesc(const DecalDesc& desc);
    void                                sortDecalRows(DecalOrder* decals, uint32_t count, std::vector<uint32_t>& rows);
    gfx::Decal                          makeDecalRow(const DecalDesc& desc, uint32_t albedo, uint32_t normal, uint32_t orm, uint32_t flags);
    glm::dvec3                          getDecalLocal(const gfx::Decal& decal, const glm::dvec3& point);
    float                               getDecalFade(const gfx::Decal& decal, float cosAngle, float distance);

}
// clang-format on
