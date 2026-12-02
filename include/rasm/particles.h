// clang-format off
#pragma once

#include "rasm/handle.h"
#include "rasm/transform.h"

#include "glm/glm.hpp"

#include <cstdint>

namespace rasm
{

    // Keys of a curve over a particle's life, baked to PARTICLE_CURVE_SAMPLES samples per emitter.
    constexpr uint32_t MAX_PARTICLE_CURVE_KEYS     = 8;
    constexpr uint32_t PARTICLE_CURVE_SAMPLES      = 64;
    constexpr uint32_t MAX_PARTICLE_BURSTS         = 8;
    constexpr float    MIN_PARTICLE_BURST_INTERVAL = 0.001f;   // s, of a burst that repeats
    // An emitter's ring is a whole number of groups of this many particles.
    constexpr uint32_t PARTICLE_GROUP_SIZE         = 256;

    enum class ParticleShape : uint32_t
    {
        POINT,          // the emitter's position
        SPHERE,         // in a ball of radius shapeSize.x
        BOX,            // in a box of half sizes shapeSize
        CONE,           // on a disc of radius shapeSize.x, moving up +Y inside coneAngle
        MESH,           // on the triangles of meshPositions / meshIndices, by area
    };

    enum class ParticleBlend : uint32_t
    {
        ADDITIVE,       // light added in any order: fire, sparks, magic
        WEIGHTED,       // weighted blended order-independent transparency, with the see-through surfaces
        SORTED,         // premultiplied alpha, sorted back to front with the view's other SORTED particles: smoke, dust
    };

    enum class ParticleCollision : uint32_t
    {
        NONE,
        BOUNCE,         // off the collision view's depth, by bounce
        DIE,            // ends at the collision view's depth
    };

    // count particles at time seconds after the emitter starts, then again every interval seconds; cycles 0: forever.
    struct ParticleBurst
    {
        float                           time            = 0.0f;
        uint32_t                        count           = 0;
        uint32_t                        cycles          = 1;
        float                           interval        = 1.0f;
    };

    struct ParticleColorKey
    {
        float                           time            = 0.0f;                         // 0 at birth, 1 at death
        glm::vec4                       color           = glm::vec4(1.0f);              // linear color and alpha
    };

    struct ParticleSizeKey
    {
        float                           time            = 0.0f;
        float                           size            = 1.0f;                         // times the particle's start size
    };

    // An emitter places its particles in the world (they stay where they are when it moves), on the animation clock
    // (setAnimationTime). The same desc and clock give the same particles on every run.
    struct ParticleEmitterDesc
    {
        Transform                       transform       = {};                           // world, or local to parent's node
        EntityHandle                    parent          = {};                           // follows this entity, sampled on the CPU each frame
        int32_t                         node            = -1;                           // the parent's node (findAnimationNode), -1: the entity itself
        uint32_t                        capacity        = 1024;                         // the ring: particles alive at once; the oldest go first
        uint32_t                        seed            = 0;
        float                           rate            = 10.0f;                        // particles per second
        ParticleBurst                   bursts[MAX_PARTICLE_BURSTS] = {};
        uint32_t                        burstCount      = 0;
        ParticleShape                   shape           = ParticleShape::POINT;
        glm::vec3                       shapeSize       = glm::vec3(1.0f);
        float                           coneAngle       = 0.4f;                         // radians from +Y
        const glm::vec3*                meshPositions   = nullptr;                      // MESH: copied at create
        uint32_t                        meshVertexCount = 0;
        const uint32_t*                 meshIndices     = nullptr;                      // three per triangle
        uint32_t                        meshIndexCount  = 0;
        glm::vec2                       speed           = glm::vec2(1.0f);              // m/s, between min and max, along the shape's direction
        glm::vec2                       lifetime        = glm::vec2(1.0f);              // seconds, between min and max
        glm::vec2                       size            = glm::vec2(0.1f);              // m, the quad's width at birth, between min and max
        glm::vec2                       spin            = glm::vec2(0.0f);              // radians per second, between min and max
        bool                            randomRotation  = true;
        float                           inheritVelocity = 0.0f;                         // share of the emitter's own velocity a particle starts with
        glm::vec3                       gravity         = glm::vec3(0.0f);              // m/s², world
        float                           drag            = 0.0f;                         // per second: velocity * exp(-drag * dt)
        float                           noiseStrength   = 0.0f;                         // m/s² of curl noise
        float                           noiseScale      = 1.0f;                         // its features per m
        float                           noiseSpeed      = 0.5f;                         // how fast it changes, per second
        ParticleCollision               collision       = ParticleCollision::NONE;
        float                           bounce          = 0.5f;                         // BOUNCE: the speed kept along the normal
        ParticleBlend                   blend           = ParticleBlend::ADDITIVE;
        TextureHandle                   texture         = {};                           // sRGB color and alpha; invalid: a soft round dot
        uint32_t                        flipbookColumns = 1;
        uint32_t                        flipbookRows    = 1;
        uint32_t                        flipbookFrames  = 1;                            // 0: columns * rows
        float                           flipbookFps     = 0.0f;                         // 0: the frames span the particle's life
        ParticleColorKey                colors[MAX_PARTICLE_CURVE_KEYS] = {};
        uint32_t                        colorCount      = 0;                            // 0: white
        ParticleSizeKey                 sizes[MAX_PARTICLE_CURVE_KEYS] = {};
        uint32_t                        sizeCount       = 0;                            // 0: 1 over the whole life
        float                           intensity       = 1.0f;                         // times the color: above 1 for HDR light
        float                           softness        = 0.2f;                         // m: fades in front of the scene's depth over this distance; 0: hard
        float                           stretch         = 0.0f;                         // s: the quad stretches along its velocity by speed * stretch
    };

}
// clang-format on
