// clang-format off
#pragma once

#include "rasm/handle.h"

#include "glm/glm.hpp"
#include "glm/gtc/quaternion.hpp"

#include <cstdint>

namespace rasm
{

    constexpr uint32_t MAX_CLUSTER_DECALS      = 32;               // decals per cluster of a view; more are left out of it, the lowest priority first

    // Whether an entity's surfaces take decals. AUTO is ON, but OFF for a mesh that is skinned, morphed or has animation
    // clips: its surface moves under a box that stays.
    enum class DecalReceive : uint32_t
    {
        AUTO,
        ON,
        OFF,
    };

    // A decal paints the opaque and MASK surfaces inside an oriented box. It is projected along the box's -Z: its image's
    // right is +X and its up +Y, and a surface that faces +Z takes it whole.
    struct DecalDesc
    {
        glm::dvec3                      position        = glm::dvec3(0.0);              // the box's center, world, in doubles
        glm::quat                       rotation        = glm::identity<glm::quat>();
        glm::vec3                       halfExtents     = glm::vec3(0.5f);              // m, half the box's size along its X, Y and Z
        TextureHandle                   albedo          = {};                           // sRGB color, alpha the decal's shape; invalid: the tint alone
        TextureHandle                   normal          = {};                           // UNORM tangent-space normal map, +Y up in the image; invalid: the surface's normal
        TextureHandle                   orm             = {};                           // UNORM occlusion (R), roughness (G), metallic (B), as glTF; invalid: the surface's
        glm::vec4                       tint            = glm::vec4(1.0f);              // linear color times the albedo; a: how much of that color covers the surface
        float                           opacity         = 1.0f;                         // times everything the decal changes
        float                           normalStrength  = 1.0f;                         // the normal map's x and y times this
        float                           ormStrength     = 1.0f;                         // how far its occlusion, roughness and metallic replace the surface's
        float                           angleFadeStart  = 1.0471976f;                   // radians between the surface's normal and +Z where the decal starts to fade (60 degrees)
        float                           angleFadeEnd    = 1.3962634f;                   // ... and where it is gone (80 degrees)
        float                           fadeStart       = 0.0f;                         // m from the camera where the decal starts to fade
        float                           fadeEnd         = 0.0f;                         // ... and where it is gone; 0: it never fades
        int32_t                         priority        = 0;                            // higher is on top; the same priority: the later decal on top
    };

}
// clang-format on
