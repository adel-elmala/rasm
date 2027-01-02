// clang-format off
#pragma once

#include "rasm/particles.h"
#include "renderer/uberMaterialTypes.h"

#include "glm/glm.hpp"

#include <cstdint>
#include <vector>

namespace rasm
{

    // An emitter's spawns so far, on its own clock (seconds since it started).
    struct ParticleSpawnState
    {
        uint64_t                        spawned                         = 0;
        double                          rateCarry                       = 0.0;  // the share of a particle the rate owes
        uint32_t                        burstCycles[MAX_PARTICLE_BURSTS] = {};  // cycles of each burst fired
    };

    // What one step [from, to) spawns: the rate's particles first, evenly spaced, then the bursts' firings.
    struct ParticleSpawnStep
    {
        uint32_t                        rateCount                       = 0;
        double                          rateAge                         = 0.0;  // the first one's age at to
        double                          rateSpacing                     = 0.0;
        uint32_t                        burstCounts[gfx::PARTICLE_BURST_EVENTS] = {};
        double                          burstAges[gfx::PARTICLE_BURST_EVENTS] = {};
        uint32_t                        total                           = 0;
    };

    // The ring of a capacity: whole groups of PARTICLE_GROUP_SIZE, at least one.
    uint32_t                            getParticleRing(uint32_t capacity);
    ParticleSpawnStep                   stepParticleSpawns(const ParticleEmitterDesc& desc, ParticleSpawnState& state, double from, double to);
    // The newest spawn index that lands in a slot of the ring after a step that spawned count from first (whose slot is
    // firstSlot), or false when the step wrote nothing there. Mirrors getSpawnOffset in shaders/passes/particles.slang.
    bool                                getSpawnedInSlot(uint32_t slot, uint32_t ring, uint32_t firstSlot, uint32_t count, uint32_t& offset);
    void                                bakeParticleColors(const ParticleColorKey* keys, uint32_t count, glm::vec4 samples[PARTICLE_CURVE_SAMPLES]);
    void                                bakeParticleSizes(const ParticleSizeKey* keys, uint32_t count, float samples[PARTICLE_CURVE_SAMPLES]);
    // The triangles and their area alias table (Vose); false for no triangle with area, or an index out of range.
    bool                                buildParticleTriangles(const glm::vec3* positions, uint32_t vertexCount, const uint32_t* indices, uint32_t indexCount, std::vector<gfx::ParticleTriangle>& triangles);
    // What a desc is refused for, or nullptr.
    const char*                         checkParticleEmitterDesc(const ParticleEmitterDesc& desc);

}
// clang-format on
