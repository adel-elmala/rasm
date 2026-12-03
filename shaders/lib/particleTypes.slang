// clang-format off
#pragma once

#include "core.slang"

// The particle structs (src/renderer/particles.cpp). Each must match its rasm::gfx struct in
// src/renderer/uberMaterialTypes.h; shaders/passes/particles.slang includes this file.

// Must match rasm::PARTICLE_GROUP_SIZE, PARTICLE_CURVE_SAMPLES and gfx::PARTICLE_LISTS, PARTICLE_BURST_EVENTS.
static const uint   PARTICLE_GROUP_SIZE         = 256;
static const uint   PARTICLE_CURVE_SAMPLES      = 64;
static const uint   PARTICLE_LISTS              = 3;
static const uint   PARTICLE_BURST_EVENTS       = 4;
// ParticleEmitterData::flags. Must match rasm::gfx::PARTICLE_*.
static const uint   PARTICLE_SHAPE_MASK         = 0xF;
static const uint   PARTICLE_BLEND_SHIFT        = 4;
static const uint   PARTICLE_COLLISION_SHIFT    = 6;
static const uint   PARTICLE_RANDOM_ROTATION    = 1 << 8;
static const uint   PARTICLE_SCENE_SHIFT        = 16;
// Must match rasm::ParticleShape, ParticleBlend and ParticleCollision.
static const uint   PARTICLE_SHAPE_POINT        = 0;
static const uint   PARTICLE_SHAPE_SPHERE       = 1;
static const uint   PARTICLE_SHAPE_BOX          = 2;
static const uint   PARTICLE_SHAPE_CONE         = 3;
static const uint   PARTICLE_SHAPE_MESH         = 4;
static const uint   PARTICLE_BLEND_ADDITIVE     = 0;
static const uint   PARTICLE_BLEND_WEIGHTED     = 1;
static const uint   PARTICLE_BLEND_SORTED       = 2;
static const uint   PARTICLE_COLLISION_NONE     = 0;
static const uint   PARTICLE_COLLISION_BOUNCE   = 1;
static const uint   PARTICLE_COLLISION_DIE      = 2;

struct ParticleData
{
    float3              position;           // from its emitter's anchor
    uint32_t            index;              // its spawn index
    float3              velocity;           // m/s, world
    float               age;                // seconds; dead at its lifetime or past it
};

struct ParticleBounds
{
    float3              min;
    float3              max;
};

struct ParticleTriangle
{
    float3              corners[3];
    float               probability;
    uint32_t            alias;
    uint32_t            padding;
};

struct ParticleEmitterData
{
    uint32_t                 first;
    uint32_t                 capacity;
    uint32_t                 seed;
    uint32_t                 flags;
    float3                   shapeSize;
    float                    coneAngle;
    float2                   speed;
    float2                   lifetime;
    float2                   size;
    float2                   spin;
    float3                   gravity;
    float                    drag;
    float                    noiseStrength;
    float                    noiseScale;
    float                    noiseSpeed;
    float                    bounce;
    float                    inheritVelocity;
    float                    stretch;
    float                    softness;
    float                    intensity;
    uint32_t                 texture;
    uint32_t                 flipbook;      // columns | rows << 8 | frames << 16
    float                    flipbookFps;
    uint32_t                 triangleCount;
    GpuPtr<ParticleTriangle> triangles;
    float4                   colors[PARTICLE_CURVE_SAMPLES];
    float                    sizes[PARTICLE_CURVE_SAMPLES];
};

// The curves' byte offsets, for loadArrayField (lib/gpuPtr.slang).
static const uint PARTICLE_EMITTER_COLORS_OFFSET    = 136;
static const uint PARTICLE_EMITTER_SIZES_OFFSET     = 1160;

struct ParticleEmitterFrame
{
    float3              anchorHigh;
    float3              anchorLow;
    float3              shift;
    float3              previousPosition;
    float3              position;
    float4              previousOrientation;
    float4              orientation;
    float3              scale;
    float3              velocity;
    uint32_t            spawnFirst;
    uint32_t            spawnSlot;
    uint32_t            written;
    uint32_t            rateCount;
    float               rateAge;
    float               rateSpacing;
    float               dt;
    float               time;
    uint32_t            burstCounts[PARTICLE_BURST_EVENTS];
    float               burstAges[PARTICLE_BURST_EVENTS];
    float4x4            depthViewProjection;
    float4x4            depthInverse;
    float4              depthViewRow;
    float3              depthAnchor;
    uint32_t            depthWidth;
    uint32_t            depthHeight;
    GpuPtr<float>       depth;
};

static const uint PARTICLE_FRAME_BURST_COUNTS_OFFSET    = 148;
static const uint PARTICLE_FRAME_BURST_AGES_OFFSET      = 164;

struct ParticleGroup
{
    uint32_t            emitter;
    uint32_t            first;
};

struct ParticleFrame
{
    GpuPtr<ParticleEmitterData>  emitters;
    GpuPtr<ParticleEmitterFrame> emitterFrames;
    GpuPtr<ParticleGroup>        groups;
    GpuPtr<ParticleData>         particles;
    GpuPtr<ParticleData>         previousParticles;
    GpuPtr<ParticleBounds>       bounds;
    uint32_t                     groupCount;
    uint32_t                     zero;
};

struct ParticleView
{
    GpuPtr<SceneData>     scene;
    GpuPtr<ParticleFrame> frame;
    GpuPtr<DrawInfo>      draws; // DrawInfo[PARTICLE_LISTS]: a struct field array written through a pointer is lost on lavapipe
    GpuPtr<uint32_t>      groupCounts;
    GpuPtr<uint32_t>      groupPlaces;
    GpuPtr<uint32_t>      entries;
    GpuPtr<uint2>         sortKeys;
    GpuPtr<float>         depth;
    uint32_t              listFirst[PARTICLE_LISTS];
    uint32_t              sortCapacity;
    uint32_t              depthWidth;
    uint32_t              depthHeight;
    uint32_t              groupCount;
    uint32_t              sceneIndex;
};

static const uint PARTICLE_VIEW_LIST_FIRST_OFFSET   = 64;

struct ParticlePushConstants
{
    GpuPtr<ParticleView> view;
    uint32_t             argument;
    uint32_t             zero;
};

// clang-format on
