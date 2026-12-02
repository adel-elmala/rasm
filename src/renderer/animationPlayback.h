// clang-format off
#pragma once

#include "rasm/animation.h"
#include "rasm/handle.h"

#include "glm/glm.hpp"

#include <cstdint>
#include <vector>

namespace rasm
{

    // A clip that plays on an entity: one of its MAX_ANIMATION_TRACKS.
    struct AnimationTrack
    {
        AnimationPlay       play;
        float               duration        = -1.0f;    // the clip's (ALL_ANIMATION_CLIPS: the longest); < 0 while its mesh loads
        float               weightFrom      = 0.0f;     // its weight goes from weightFrom at fadeStart to weightTo at fadeEnd
        float               weightTo        = 0.0f;
        double              fadeStart       = 0.0;      // on the animation clock
        double              fadeEnd         = 0.0;
        uint32_t            serial          = 0;        // the order of the plays: the newest track of a clip wins
        bool                fadingOut       = false;    // a cross-fade or stopAnimationLayer fades it out: it ends at fadeEnd
    };

    struct AnimationLayerState
    {
        AnimationLayer      desc;
        float               weightFrom      = 1.0f;
        double              fadeStart       = 0.0;
        double              fadeEnd         = 0.0;
    };

    // A node's local pose, or an additive layer's change of it.
    struct NodePose
    {
        glm::vec3           translation     = glm::vec3(0.0f);
        glm::vec4           rotation        = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);   // quaternion x, y, z, w
        glm::vec3           scale           = glm::vec3(1.0f);
    };

    // The weighted sum of a layer's tracks at a node.
    struct LayerSum
    {
        glm::vec3           translation     = glm::vec3(0.0f);
        glm::vec4           rotation        = glm::vec4(0.0f);
        glm::vec3           scale           = glm::vec3(0.0f);
        float               weight          = 0.0f;
    };

    // How many loops of a clip one step of the clock fires events for, at most.
    constexpr uint32_t      MAX_EVENT_LOOPS_PER_STEP    = 16;
    // setAnimationEvents takes clips up to this index while a mesh loads (and refuses findAnimation's -1 cast).
    constexpr uint32_t      MAX_EVENT_CLIP              = 0xFFFF;

    float                   getFadeWeight(float from, float to, double start, double end, double clock);
    double                  getTrackPosition(const AnimationTrack& track, double clock);
    float                   getTrackClipTime(const AnimationTrack& track, double clock);
    double                  getTrackEndClock(const AnimationTrack& track);
    float                   getTrackWeight(const AnimationTrack& track, double clock);
    float                   getLayerWeight(const AnimationLayerState& layer, double clock);
    double                  getTrackDeadline(const AnimationTrack& track);
    void                    rephaseTrack(AnimationTrack& track, double clock);
    void                    collectTrackEvents(const AnimationTrack& track, const AnimationLayerState& layer, uint32_t clip, const AnimationEvent* events, uint32_t eventCount,
                                               double from, double to, EntityHandle entity, std::vector<AnimationEventHit>& hits);
    bool                    isEarlierHit(const AnimationEventHit& a, const AnimationEventHit& b);

    glm::vec4               alignRotation(glm::vec4 rotation, glm::vec4 to);
    glm::vec4               multiplyRotation(glm::vec4 a, glm::vec4 b);
    NodePose                getAdditiveDelta(const NodePose& pose, const NodePose& reference);
    void                    addToLayer(LayerSum& sum, const NodePose& pose, float weight, glm::vec4 reference);
    void                    applyLayer(NodePose& pose, const LayerSum& sum, float layerWeight, AnimationBlend blend);

}
// clang-format on
