// clang-format off
#pragma once

#include "rasm/animation.h"
#include "renderer/animationPlayback.h"

#include "glm/glm.hpp"

#include <cstdint>
#include <vector>

namespace rasm
{
    struct EntityAnimation;

    // A mesh's keyframes on the CPU, laid out as the animation pool has them.
    struct AnimationKeys
    {
        std::vector<AnimationNode>      nodes;
        std::vector<AnimationSampler>   samplers;                       // every clip's, one clip after another
        std::vector<int32_t>            channels;                       // a row per clip, then ALL_ANIMATION_CLIPS's, then the rest pose's (-1: rest)
        uint32_t                        channelRow      = 0;            // per node translation, rotation, scale, then one per morph weight
        uint32_t                        clipCount       = 0;
    };

    // What an entity plays, as the Animate pass sees it.
    struct AnimationPoseInput
    {
        const AnimationTrack*           tracks          = nullptr;
        uint32_t                        trackCount      = 0;            // 0: the rest pose
        const AnimationLayerState*      layers          = nullptr;      // MAX_ANIMATION_LAYERS of them, nullptr: every layer's default
        int32_t                         rootNode        = -1;           // root motion: its translation stays at each track's first key
        glm::vec3                       rootUp          = glm::vec3(0.0f);  // the axis in its parent's space its turn is left out about, zero: none
    };

    // A rigid move in the root's parent space: a turn about rootUp in radians, then a translation.
    struct RootMove
    {
        glm::dvec3                      translation     = glm::dvec3(0.0);
        double                          turn            = 0.0;
    };

    std::vector<int32_t>    buildChannelTable(const AnimationRaw& animation);
    AnimationKeys           buildAnimationKeys(const AnimationRaw& animation);
    glm::vec4               sampleKeys(const AnimationSampler& sampler, float time, bool rotation);
    glm::mat4               getNodeLocal(const AnimationKeys& keys, const AnimationPoseInput& input, uint32_t node, double clock);
    glm::mat4               getNodeWorld(const AnimationKeys& keys, const AnimationPoseInput& input, uint32_t node, double clock);
    glm::vec3               getRootUp(const AnimationKeys& keys, const EntityAnimation& state);
    RootMove                getRootMotionStep(const AnimationKeys& keys, const AnimationPoseInput& input, double from, double to);
}
// clang-format on
