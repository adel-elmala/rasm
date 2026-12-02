// clang-format off
#pragma once

#include "rasm/animation.h"
#include "renderer/animationPlayback.h"

#include "glm/glm.hpp"

#include <cstdint>
#include <vector>

namespace rasm
{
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
    };

    std::vector<int32_t>    buildChannelTable(const AnimationRaw& animation);
    AnimationKeys           buildAnimationKeys(const AnimationRaw& animation);
    glm::vec4               sampleKeys(const AnimationSampler& sampler, float time, bool rotation);
    glm::mat4               getNodeLocal(const AnimationKeys& keys, const AnimationPoseInput& input, uint32_t node, double clock);
    glm::mat4               getNodeWorld(const AnimationKeys& keys, const AnimationPoseInput& input, uint32_t node, double clock);
    glm::dvec3              getRootMotionStep(const AnimationKeys& keys, const AnimationPoseInput& input, double from, double to);
}
// clang-format on
