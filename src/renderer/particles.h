// clang-format off
#pragma once

#include "core/rangeAllocator.h"
#include "rasm/handle.h"
#include "rasm/particles.h"
#include "rasm/scene.h"
#include "rasm/types.h"
#include "renderer/blendSort.h"
#include "renderer/gpuTable.h"
#include "renderer/particleRules.h"
#include "renderer/uberMaterialTypes.h"

#include "glm/glm.hpp"
#include "glm/gtc/quaternion.hpp"

#include <cstdint>
#include <vector>

namespace rasm
{

    // An emitter leaves its anchor this far behind before the anchor moves to it, and the live offsets with it.
    constexpr double                    PARTICLE_ANCHOR_RANGE                                               = 1024.0;
    constexpr uint32_t                  PARTICLE_DEPTH_GROUP_SIZE                                           = 8;    // must match DEPTH_GROUP_SIZE in particles.slang
    // The pipelines of shaders/passes/particles.slang's compute entry points.
    enum class ParticleKernel : uint32_t
    {
        SIMULATE,
        DEPTH,
        COUNT,
        SCAN,
        WRITE,
        SORT_KEYS,
        SORT_MERGE,
        SORT_LOCAL_MERGE,
        SORT_WRITE,
    };
    constexpr uint32_t                  PARTICLE_KERNELS                                                    = 9;

    struct ParticleEmitterState
    {
        ParticleEmitterDesc             desc                                                                = {};   // its mesh pointers name the copies below
        SceneHandle                     scene                                                               = {};
        uint64_t                        generation                                                          = 0;    // its handle's
        bool                            alive                                                               = false;
        uint32_t                        first                                                               = 0;    // its ring's first slot in the pool
        uint32_t                        ring                                                                = 0;
        ParticleSpawnState              spawns                                                              = {};
        double                          startClock                                                          = 0.0;  // the animation clock at its start
        double                          time                                                                = 0.0;  // its own clock at its last step
        glm::dvec3                      anchor                                                              = glm::dvec3(0.0);
        glm::dvec3                      position                                                            = glm::dvec3(0.0);  // world, at its last step (or where it was made or jumped to)
        glm::quat                       orientation                                                         = glm::identity<glm::quat>();
        glm::vec3                       scale                                                               = glm::vec3(1.0f);
        std::vector<glm::vec3>          meshPositions;
        std::vector<uint32_t>           meshIndices;
        BufferHandle                    triangles                                                           = {};   // ParticleTriangle per triangle of a MESH emitter
        uint32_t                        triangleCount                                                       = 0;
        uint32_t                        textureSlot                                                         = INVALID_TEXTURE_INDEX;    // its table row's
    };

    // The depth a frame slot's collision view of a scene left (copied in its Label Depth pass), for the slot's next frame.
    struct ParticleCollisionView
    {
        uint32_t                        view                                                                = UINT32_MAX;
        uint32_t                        stamp                                                               = UINT32_MAX;   // GpuScene::syncCount of the frame that took it
        uint64_t                        depth                                                               = 0;
        uint32_t                        width                                                               = 0;
        uint32_t                        height                                                              = 0;
        glm::mat4                       viewProjection                                                      = glm::mat4(1.0f);  // its render space, with the frame's jitter
        glm::vec4                       viewRow                                                             = glm::vec4(0.0f);
        glm::dvec3                      origin                                                              = glm::dvec3(0.0);
    };

    struct GpuParticles
    {
        HandlePool                      handles                                                             = HandlePool(1u << 16);
        std::vector<ParticleEmitterState> emitters;                                                                 // by handle index, which is its table row
        std::vector<uint32_t>           order;                                                                      // the live rows in the order they were made: the groups' and lists' order, whatever rows a handle reuses
        uint32_t                        live                                                                = 0;
        RangeAllocator                  rings;                                                                      // in groups of PARTICLE_GROUP_SIZE
        bool                            poolReady                                                           = false;    // the pools have RendererConfig::maxParticles slots
        uint32_t                        maxGroups                                                           = 0;
        GpuTable                        table;                                                                      // ParticleEmitterData by row
        BufferHandle                    pools[MAX_FRAMES_IN_FLIGHT]                                         = {};   // the group bounds, then the particles; made small, grown at the first emitter
        uint32_t                        lastPool                                                            = 0;    // the pool the last step wrote: this slot's own after a frame whose step could not run
        BufferHandle                    frames[MAX_FRAMES_IN_FLIGHT]                                        = {};   // host-visible: ParticleFrame, the views' ParticleView, the steps, the groups
        uint64_t                        frameBytes[MAX_FRAMES_IN_FLIGHT]                                    = {};
        BufferHandle                    quadIndices                                                         = {};   // 0 1 2 2 1 3
        PipelineHandle                  kernels[PARTICLE_KERNELS]                                           = {};
        bool                            kernelsFailed                                                       = false;
        std::vector<gfx::ParticleGroup> groups;                                                                     // this frame's, in row order
        std::vector<gfx::ParticleEmitterFrame> steps;                                                               // by row
        uint32_t                        sceneRings[MAX_SCENES][gfx::PARTICLE_LISTS]                         = {};   // the slots of each scene's emitters, by blend
        ParticleCollisionView           collision[MAX_SCENES][MAX_FRAMES_IN_FLIGHT]                         = {};
        double                          clock                                                               = 0.0;
        bool                            simulate                                                            = false;    // this frame's step is written
        std::vector<TextureHandle>      passTextures;                                                               // tier B: scratch, the emitters' textures a draw binds
    };

    // The view buffer's parts: the draws, then per group its count and place, the entries, the sort keys.
    struct ParticleViewLayout
    {
        uint64_t                        groupCounts                                                         = 0;
        uint64_t                        groupPlaces                                                         = 0;
        uint64_t                        entries                                                             = 0;
        uint64_t                        sortKeys                                                            = 0;
        uint64_t                        size                                                                = 0;
    };

    ParticleViewLayout                  getParticleViewLayout(uint32_t groups, uint32_t entries, uint32_t sortCapacity, uint32_t drawStride);
    uint64_t                            getParticleDrawsBytes(uint32_t drawStride);
    // The host-visible frame buffer's parts: the frame, a ParticleView per scene view and one for the step, then the
    // steps and the groups.
    uint64_t                            getParticleStepsOffset();
    uint64_t                            getParticleGroupsOffset(uint32_t rows);

}
// clang-format on
