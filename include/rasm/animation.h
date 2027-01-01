// clang-format off
#pragma once

#include "rasm/handle.h"

#include "glm/glm.hpp"
#include "glm/gtc/quaternion.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace rasm
{

    enum class AnimationPath : uint32_t
    {
        TRANSLATION,
        ROTATION,
        SCALE,
        WEIGHTS,        // a morphed node's weights, one channel per weight
    };

    enum class AnimationInterpolation : uint32_t
    {
        STEP,
        LINEAR,
        CUBICSPLINE,
    };

    // AnimationPlay::clip: every clip of the mesh at once. A node moves by the last clip that animates it. Not
    // UINT32_MAX, so findAnimation's -1 cast to a clip is refused instead of playing every clip.
    constexpr uint32_t ALL_ANIMATION_CLIPS = UINT32_MAX - 1;
    // Per entity: layers blend over each other, and each layer's tracks (clips that play) blend together.
    constexpr uint32_t MAX_ANIMATION_LAYERS = 4;
    constexpr uint32_t MAX_ANIMATION_TRACKS = 8;

    enum class AnimationLoop : uint32_t
    {
        REPEAT,         // wraps around
        CLAMP,          // holds the last pose past the end (the first, played backwards)
        ONCE,           // plays to the end, then fades out over AnimationPlay::fadeTime to what lies below and ends
        PING_PONG,      // forwards, then backwards
    };

    enum class AnimationBlend : uint32_t
    {
        OVERRIDE,       // the layer's pose replaces what lies below, by the layer's weight
        ADDITIVE,       // the layer adds its clips' change from their first key to what lies below
    };

    struct AnimationClip
    {
        std::string                     name;
        float                           duration        = 0.0f;                         // seconds: the clip's last key time
    };

    struct AnimationPlay
    {
        uint32_t                        clip            = 0;                            // an index of getAnimations, or ALL_ANIMATION_CLIPS
        double                          startTime       = 0.0;                          // on the animation clock (setAnimationTime)
        float                           clipTime        = 0.0f;                         // the clip's time at startTime
        float                           speed           = 1.0f;                         // 0 holds clipTime, < 0 plays backwards
        AnimationLoop                   loop            = AnimationLoop::REPEAT;
        uint32_t                        layer           = 0;                            // < MAX_ANIMATION_LAYERS
        float                           fadeTime        = 0.0f;                         // seconds: the cross-fade from what the layer plays
        float                           weight          = 1.0f;                         // the track's weight in its layer, once faded in
        bool                            crossFade       = true;                         // false: plays beside the layer's other tracks
    };

    struct AnimationLayer
    {
        float                           weight          = 1.0f;                         // 0 to 1: how much the layer covers what lies below
        float                           fadeTime        = 0.0f;                         // seconds to reach weight
        AnimationBlend                  blend           = AnimationBlend::OVERRIDE;
        int32_t                         maskNode        = -1;                           // moves only this node and those below it (findAnimationNode), -1: every node
    };

    // A time of a clip the application wants to hear about, e.g. a foot touching the ground.
    struct AnimationEvent
    {
        float                           time            = 0.0f;                         // the clip's time
        uint32_t                        id              = 0;                            // the application's
    };

    // An event that a step of setAnimationTime passed.
    struct AnimationEventHit
    {
        EntityHandle                    entity;
        uint32_t                        layer           = 0;
        uint32_t                        clip            = 0;
        uint32_t                        id              = 0;
        float                           clipTime        = 0.0f;
        double                          clock           = 0.0;                          // when the clip passed it, on the animation clock
        float                           weight          = 0.0f;                         // the track's weight times its layer's, then
    };

    // A layer's newest track, at the animation clock now.
    struct AnimationState
    {
        bool                            playing         = false;                        // false once it ended or faded out for good
        uint32_t                        clip            = 0;
        float                           clipTime        = 0.0f;
        float                           speed           = 0.0f;
        float                           weight          = 0.0f;                         // the track's weight times its layer's
        AnimationLoop                   loop            = AnimationLoop::REPEAT;
        uint32_t                        trackCount      = 0;                            // the layer's tracks, fading ones too
    };

    // How far root motion moved an entity since the last takeRootMotion, in world space. Apply both:
    // position += translation, rotation = turn * rotation.
    struct RootMotion
    {
        glm::dvec3                      translation     = glm::dvec3(0.0);
        glm::quat                       turn            = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    };

    struct AnimationNode
    {
        int32_t                         parent          = -1;                           // an earlier node, or -1
        glm::mat4                       rest            = glm::mat4(1.0f);              // the local matrix at rest
        glm::vec3                       translation     = glm::vec3(0.0f);              // the rest pose of the paths a clip animates
        glm::vec4                       rotation        = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);   // quaternion x, y, z, w
        glm::vec3                       scale           = glm::vec3(1.0f);
    };

    struct AnimationSampler
    {
        AnimationInterpolation          interpolation   = AnimationInterpolation::LINEAR;
        std::vector<float>              times;
        std::vector<glm::vec4>          values;                                         // one per key; CUBICSPLINE: in-tangent, value, out-tangent
    };

    struct AnimationChannel
    {
        uint32_t                        node            = 0;                            // WEIGHTS: the weight's index in AnimationRaw::morphWeights
        AnimationPath                   path            = AnimationPath::TRANSLATION;
        uint32_t                        sampler         = 0;                            // in the clip's samplers
    };

    struct AnimationClipRaw
    {
        AnimationClip                   info;
        std::vector<AnimationSampler>   samplers;
        std::vector<AnimationChannel>   channels;
    };

    // A joint of a skin: the node that moves it, and the inverse of the node's world matrix in the bind pose.
    struct AnimationJoint
    {
        uint32_t                        node            = 0;                            // in AnimationRaw::nodes
        glm::mat4                       inverseBind     = glm::mat4(1.0f);
    };

    struct AnimationRaw
    {
        std::vector<AnimationNode>      nodes;                                          // parents before children
        std::vector<AnimationClipRaw>   clips;
        std::vector<AnimationJoint>     joints;                                         // every skin's joints, one skin after another
        std::vector<float>              morphWeights;                                   // every morphed node's default weights, one node after another
        std::vector<std::string>        morphTargetNames;                               // one per weight
        std::vector<std::string>        nodeNames;                                      // one per node, empty for a node RASM added
    };

}
// clang-format on
