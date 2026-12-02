#include "renderer/animationPlayback.h"
#include "rasm/renderer.h"
#include "renderer/animation.h"
#include "renderer/gpuScene.h"

#include "spdlog/spdlog.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace rasm
{
    namespace
    {
        constexpr double NEVER = std::numeric_limits<double>::infinity();
        constexpr glm::vec4 IDENTITY_ROTATION = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);

        // The clip's time at a position of a loop: a ping-pong comes back on the second half of its period.
        float foldPosition(double position, float duration, AnimationLoop loop)
        {
            const double d = duration;
            if (d <= 0.0)
                return 0.0f;
            if (loop == AnimationLoop::REPEAT)
                return static_cast<float>(position - std::floor(position / d) * d);
            if (loop == AnimationLoop::PING_PONG)
            {
                const double m = position - std::floor(position / (2.0 * d)) * 2.0 * d;
                return static_cast<float>(m <= d ? m : 2.0 * d - m);
            }
            return static_cast<float>(std::clamp(position, 0.0, d));
        }

        // A clip's length, the longest for ALL_ANIMATION_CLIPS; -1 for a clip the mesh does not have.
        float getClipDuration(const std::vector<AnimationClip> &clips, uint32_t clip)
        {
            if (clip == ALL_ANIMATION_CLIPS && !clips.empty())
            {
                float duration = 0.0f;
                for (const AnimationClip &each : clips)
                    duration = std::max(duration, each.duration);
                return duration;
            }
            return clip < clips.size() ? clips[clip].duration : -1.0f;
        }

        // The track's weight goes from where its fade is at `at` to `weight` over fadeTime.
        void fadeTrack(AnimationTrack &track, float weight, double at, float fadeTime)
        {
            track.weightFrom = getFadeWeight(track.weightFrom, track.weightTo, track.fadeStart, track.fadeEnd, at);
            track.weightTo = weight;
            track.fadeStart = at;
            track.fadeEnd = at + fadeTime;
        }

        // The layer's newest track of the clip (UINT32_MAX: of any clip), or SIZE_MAX.
        size_t findNewestTrack(const EntityAnimation &state, uint32_t layer, uint32_t clip)
        {
            size_t newest = SIZE_MAX;
            for (size_t i = 0; i < state.tracks.size(); ++i)
            {
                const AnimationTrack &track = state.tracks[i];
                if (track.play.layer == layer && (clip == UINT32_MAX || track.play.clip == clip) && (newest == SIZE_MAX || track.serial > state.tracks[newest].serial))
                    newest = i;
            }
            return newest;
        }

        // The entity's playback when the layer has a track, else an error that names the caller.
        EntityAnimation *findLayerTracks(GpuAnimation &animation, EntityHandle entity, uint32_t layer, const char *caller)
        {
            if (entity.index < animation.entityStates.size() && findNewestTrack(animation.entityStates[entity.index], layer, UINT32_MAX) != SIZE_MAX)
                return &animation.entityStates[entity.index];
            spdlog::error("{}: entity {} plays nothing on layer {}.", caller, entity.index, layer);
            return nullptr;
        }

        // The next clock at which a track ends or a fade of a track or layer is over, when the row changes.
        double getNextAnimationChange(const EntityAnimation &state)
        {
            double next = std::numeric_limits<double>::infinity();
            for (const AnimationTrack &track : state.tracks)
            {
                next = std::min(next, getTrackDeadline(track));
                if (track.weightFrom != track.weightTo)
                    next = std::min(next, track.fadeEnd);
            }
            for (const AnimationLayerState &layer : state.layers)
            {
                if (layer.weightFrom != layer.desc.weight)
                    next = std::min(next, layer.fadeEnd);
            }
            return next;
        }

        bool hasClipEvents(const MeshEvents &events, uint32_t clip)
        {
            if (clip != ALL_ANIMATION_CLIPS)
                return clip < events.clips.size() && !events.clips[clip].empty();
            return std::any_of(events.clips.begin(), events.clips.end(), [](const std::vector<AnimationEvent> &list)
                               { return !list.empty(); });
        }

        // The largest weight at the event's clock or just around it: an event at the end of a ONCE track (its weight 0
        // there) or at the start of a fade in (0 there) still fires, with the weight the track has next to it.
        float getEventWeight(const AnimationTrack &track, const AnimationLayerState &layer, double clock)
        {
            float weight = 0.0f;
            for (double at : {std::nextafter(clock, -NEVER), clock, std::nextafter(clock, NEVER)})
                weight = std::max(weight, getTrackWeight(track, at) * getLayerWeight(layer, at));
            return weight;
        }

        // Every position base + k * period in the step's range, in the order the clock reaches them.
        void addHits(const AnimationTrack &track, const AnimationLayerState &layer, uint32_t clip, const AnimationEvent &event, double base, double period, double low,
                     double high, EntityHandle entity, std::vector<AnimationEventHit> &hits)
        {
            const double speed = track.play.speed;
            const auto add = [&](double position)
            {
                const double clock = track.play.startTime + (position - static_cast<double>(track.play.clipTime)) / speed;
                const float weight = getEventWeight(track, layer, clock);
                if (weight > 0.0f)
                    hits.push_back({.entity = entity, .layer = track.play.layer, .clip = clip, .id = event.id, .clipTime = event.time, .clock = clock, .weight = weight});
            };
            if (period <= 0.0)
            {
                // Forwards the step is [low, high), backwards (low, high].
                if (speed > 0.0 ? (base >= low && base < high) : (base > low && base <= high))
                    add(base);
                return;
            }
            if (speed > 0.0)
            {
                for (double k = std::ceil((low - base) / period); base + k * period < high; k += 1.0)
                {
                    if (base + k * period >= low)
                        add(base + k * period);
                }
            }
            else
            {
                for (double k = std::floor((high - base) / period); base + k * period > low; k -= 1.0)
                {
                    if (base + k * period <= high)
                        add(base + k * period);
                }
            }
        }
    }

    float getFadeWeight(float from, float to, double start, double end, double clock)
    {
        if (clock >= end)
            return to;
        if (clock <= start)
            return from;
        return from + (to - from) * static_cast<float>((clock - start) / (end - start));
    }

    // The clip's time before it wraps or holds: clipTime at startTime, moving by speed.
    double getTrackPosition(const AnimationTrack &track, double clock)
    {
        return static_cast<double>(track.play.clipTime) + (clock - track.play.startTime) * static_cast<double>(track.play.speed);
    }

    float getTrackClipTime(const AnimationTrack &track, double clock)
    {
        return foldPosition(getTrackPosition(track, clock), std::max(track.duration, 0.0f), track.play.loop);
    }

    // A ONCE track ends where it reaches the end it moves to; it never ends while its speed is 0 or its mesh loads.
    double getTrackEndClock(const AnimationTrack &track)
    {
        if (track.play.loop != AnimationLoop::ONCE || track.duration < 0.0f || track.play.speed == 0.0f)
            return NEVER;
        const double target = track.play.speed > 0.0f ? static_cast<double>(track.duration) : 0.0;
        return track.play.startTime + (target - static_cast<double>(track.play.clipTime)) / static_cast<double>(track.play.speed);
    }

    // Its fade, and for a ONCE track the fade out over fadeTime that reaches 0 at its end.
    float getTrackWeight(const AnimationTrack &track, double clock)
    {
        const float weight = getFadeWeight(track.weightFrom, track.weightTo, track.fadeStart, track.fadeEnd, clock);
        const double end = getTrackEndClock(track);
        if (end == NEVER)
            return weight;
        if (track.play.fadeTime > 0.0f)
            return weight * static_cast<float>(std::clamp((end - clock) / static_cast<double>(track.play.fadeTime), 0.0, 1.0));
        return clock < end ? weight : 0.0f;
    }

    float getLayerWeight(const AnimationLayerState &layer, double clock)
    {
        return getFadeWeight(layer.weightFrom, layer.desc.weight, layer.fadeStart, layer.fadeEnd, clock);
    }

    // The clock from which the track's weight stays 0 and it can go: the end of its fade out, or a ONCE track's end. A
    // track the application set to 0 (setAnimationWeight) stays.
    double getTrackDeadline(const AnimationTrack &track)
    {
        const double end = getTrackEndClock(track);
        return track.fadingOut ? std::min(end, track.fadeEnd) : end;
    }

    // Starts the track again at the clock with the clip time it has there, wrapped into one loop (a ping-pong into its
    // two halves), so a new speed goes on from the same pose and the floats stay small.
    void rephaseTrack(AnimationTrack &track, double clock)
    {
        // A track that starts later keeps its start: a new speed applies from there.
        if (clock < track.play.startTime)
            return;
        double position = getTrackPosition(track, clock);
        const double d = std::max(track.duration, 0.0f);
        if (d > 0.0 && track.play.loop == AnimationLoop::REPEAT)
            position -= std::floor(position / d) * d;
        else if (d > 0.0 && track.play.loop == AnimationLoop::PING_PONG)
            position -= std::floor(position / (2.0 * d)) * 2.0 * d;
        else if (track.duration >= 0.0f)
            position = std::clamp(position, 0.0, d);
        track.play.clipTime = static_cast<float>(position);
        track.play.startTime = clock;
    }

    // The events the clip passes while the clock goes from `from` to `to` (from included), from its start on. A ping-pong
    // passes each event twice a period, and a step of more than MAX_EVENT_LOOPS_PER_STEP loops fires the last ones only.
    void collectTrackEvents(const AnimationTrack &track, const AnimationLayerState &layer, uint32_t clip, const AnimationEvent *events, uint32_t eventCount, double from,
                            double to, EntityHandle entity, std::vector<AnimationEventHit> &hits)
    {
        from = std::max(from, track.play.startTime);
        if (track.duration <= 0.0f || track.play.speed == 0.0f || to <= from || eventCount == 0)
            return;
        const double d = track.duration;
        double period = 0.0;
        if (track.play.loop == AnimationLoop::REPEAT)
            period = d;
        else if (track.play.loop == AnimationLoop::PING_PONG)
            period = 2.0 * d;
        const double start = getTrackPosition(track, from);
        const double end = getTrackPosition(track, to);
        double low = std::min(start, end);
        double high = std::max(start, end);
        if (period > 0.0 && high - low > MAX_EVENT_LOOPS_PER_STEP * period)
        {
            if (track.play.speed > 0.0f)
                low = high - MAX_EVENT_LOOPS_PER_STEP * period;
            else
                high = low + MAX_EVENT_LOOPS_PER_STEP * period;
        }
        for (uint32_t i = 0; i < eventCount; ++i)
        {
            const double time = events[i].time;
            if (time < 0.0 || time > d)
                continue;
            addHits(track, layer, clip, events[i], time, period, low, high, entity, hits);
            if (track.play.loop == AnimationLoop::PING_PONG && time > 0.0 && time < d)
                addHits(track, layer, clip, events[i], 2.0 * d - time, period, low, high, entity, hits);
        }
    }

    // The order getAnimationEvents gives: by entity, then layer, then clock; the rest only keeps it the same every run.
    bool isEarlierHit(const AnimationEventHit &a, const AnimationEventHit &b)
    {
        if (a.entity.index != b.entity.index)
            return a.entity.index < b.entity.index;
        if (a.layer != b.layer)
            return a.layer < b.layer;
        if (a.clock != b.clock)
            return a.clock < b.clock;
        if (a.clip != b.clip)
            return a.clip < b.clip;
        if (a.id != b.id)
            return a.id < b.id;
        return a.weight > b.weight;
    }

    // q or -q, whichever is nearer `to`: both turn the same way, and a blend of near quaternions never goes the long way
    // round.
    glm::vec4 alignRotation(glm::vec4 rotation, glm::vec4 to)
    {
        return glm::dot(rotation, to) < 0.0f ? -rotation : rotation;
    }

    // The quaternion a * b: b's turn, then a's.
    glm::vec4 multiplyRotation(glm::vec4 a, glm::vec4 b)
    {
        const glm::vec3 av = glm::vec3(a);
        const glm::vec3 bv = glm::vec3(b);
        return glm::vec4(a.w * bv + b.w * av + glm::cross(av, bv), a.w * b.w - glm::dot(av, bv));
    }

    // What an additive clip adds: its pose's change from its first key.
    NodePose getAdditiveDelta(const NodePose &pose, const NodePose &reference)
    {
        const glm::vec4 inverse = glm::vec4(-glm::vec3(reference.rotation), reference.rotation.w) / glm::max(glm::dot(reference.rotation, reference.rotation), 1e-30f);
        glm::vec3 scale = glm::vec3(1.0f);
        for (int i = 0; i < 3; ++i)
            scale[i] = std::abs(reference.scale[i]) > 1e-12f ? pose.scale[i] / reference.scale[i] : 1.0f;
        return {.translation = pose.translation - reference.translation, .rotation = multiplyRotation(pose.rotation, inverse), .scale = scale};
    }

    // The first track's rotation is turned to the pose below it (an additive one to no turn), the next ones to the sum.
    void addToLayer(LayerSum &sum, const NodePose &pose, float weight, glm::vec4 reference)
    {
        const glm::vec4 rotation = alignRotation(pose.rotation, sum.weight > 0.0f ? sum.rotation : reference);
        sum.translation += weight * pose.translation;
        sum.rotation += weight * rotation;
        sum.scale += weight * pose.scale;
        sum.weight += weight;
    }

    // The layer's tracks blend by their weights. The layer covers the pose below by min(their sum, 1) times its weight: a
    // layer whose tracks fade in from nothing shows the pose below, and a cross-fade (weights adding up to 1) covers it
    // all. With one track of weight 1 the pose is the track's sample, to the bit.
    void applyLayer(NodePose &pose, const LayerSum &sum, float layerWeight, AnimationBlend blend)
    {
        if (sum.weight <= 0.0f)
            return;
        const float cover = std::min(sum.weight, 1.0f) * layerWeight;
        if (cover <= 0.0f)
            return;
        const glm::vec3 translation = sum.translation / sum.weight;
        const glm::vec4 rotation = sum.rotation / sum.weight;
        const glm::vec3 scale = sum.scale / sum.weight;
        if (blend == AnimationBlend::ADDITIVE)
        {
            const glm::vec4 turn = glm::normalize(glm::mix(IDENTITY_ROTATION, alignRotation(rotation, IDENTITY_ROTATION), cover));
            pose.translation += cover * translation;
            pose.rotation = glm::normalize(multiplyRotation(turn, pose.rotation));
            pose.scale *= glm::mix(glm::vec3(1.0f), scale, cover);
            return;
        }
        if (cover >= 1.0f)
        {
            pose = {.translation = translation, .rotation = rotation, .scale = scale};
            return;
        }
        const glm::vec4 below = glm::normalize(pose.rotation);
        pose.translation = glm::mix(pose.translation, translation, cover);
        pose.rotation = glm::normalize(glm::mix(below, alignRotation(glm::normalize(rotation), below), cover));
        pose.scale = glm::mix(pose.scale, scale, cover);
    }

    // Moving the clock forwards fires the events the playing clips pass (getAnimationEvents); a step back fires none.
    void Renderer::setAnimationTime(double seconds)
    {
        if (!std::isfinite(seconds))
        {
            spdlog::error("setAnimationTime: {} is not a time; the clock stays at {}.", seconds, gpuAnimation->clock);
            return;
        }
        const double previous = gpuAnimation->clock;
        gpuAnimation->clock = seconds;
        sweepAnimationEvents(previous, seconds);
        sweepRootMotion(previous, seconds);
    }

    double Renderer::getAnimationTime() const
    {
        return gpuAnimation->clock;
    }

    void Renderer::playAnimation(EntityHandle entity, const AnimationPlay &play)
    {
        if (!isLive(entity))
        {
            spdlog::error("playAnimation: invalid entity handle.");
            return;
        }
        if (!std::isfinite(play.startTime) || !std::isfinite(play.clipTime) || !std::isfinite(play.speed) || !std::isfinite(play.fadeTime) ||
            !std::isfinite(play.weight))
        {
            spdlog::error("playAnimation: entity {} gets a start time, clip time, speed, fade time or weight that is not finite; it keeps what it plays.", entity.index);
            return;
        }
        if (play.layer >= MAX_ANIMATION_LAYERS || static_cast<uint32_t>(play.loop) > static_cast<uint32_t>(AnimationLoop::PING_PONG) || play.fadeTime < 0.0f ||
            play.weight < 0.0f)
        {
            spdlog::error("playAnimation: entity {} gets layer {} (at most {}), loop {}, fade time {} or weight {} (neither below 0); it keeps what it plays.",
                          entity.index, play.layer, MAX_ANIMATION_LAYERS - 1, static_cast<uint32_t>(play.loop), play.fadeTime, play.weight);
            return;
        }
        const MeshHandle mesh = registry.entities[entity.index].mesh;
        if (!isLive(mesh))
        {
            spdlog::error("playAnimation: entity {} has no mesh.", entity.index);
            return;
        }
        if (registry.meshes[mesh.index].state == MeshState::FAILED)
        {
            spdlog::error("playAnimation: entity {} has no animation, its mesh failed to load.", entity.index);
            return;
        }
        GpuAnimation &animation = *gpuAnimation;
        if (entity.index < animation.attachments.size() && animation.attachments[entity.index].parent.isValid())
        {
            spdlog::error("playAnimation: entity {} is attached to entity {}, and an attached entity plays no animation (detachEntity first).", entity.index,
                          animation.attachments[entity.index].parent.index);
            return;
        }
        if (animation.entityStates.size() <= entity.index)
            animation.entityStates.resize(entity.index + 1);
        if (!addAnimationTrack(entity, play))
            return;
        EntityAnimation &state = animation.entityStates[entity.index];

        // Before the entity has its instance rows, the tracks wait for them: syncGpuScene starts them then.
        const bool hasRows = entity.index < gpuScene->entities.size() && gpuScene->entities[entity.index].instanceCount > 0;
        if (registry.meshes[mesh.index].state == MeshState::LOADING || !hasRows)
        {
            state.pending = true;
            return;
        }
        // The next frame is the first to draw the new pose. A clip that starts at its full weight is a jump.
        if (!state.playing)
            startAnimation(entity, gpuScene->syncCount + 1);
        else
            applyAnimationChange(entity, play.fadeTime <= 0.0f);
    }

    void Renderer::stopAnimation(EntityHandle entity)
    {
        if (!isLive(entity))
        {
            spdlog::error("stopAnimation: invalid entity handle.");
            return;
        }
        if (gpuAnimation->entityStates.size() <= entity.index)
            return;
        EntityAnimation &state = gpuAnimation->entityStates[entity.index];
        state.pending = false;
        state.tracks.clear();
        if (state.playing)
            endAnimation(entity, true);
    }

    void Renderer::stopAnimationLayer(EntityHandle entity, uint32_t layer, float fadeTime)
    {
        if (!isLive(entity))
        {
            spdlog::error("stopAnimationLayer: invalid entity handle.");
            return;
        }
        if (layer >= MAX_ANIMATION_LAYERS || !std::isfinite(fadeTime) || fadeTime < 0.0f)
        {
            spdlog::error("stopAnimationLayer: entity {} gets layer {} (at most {}) or fade time {}.", entity.index, layer, MAX_ANIMATION_LAYERS - 1, fadeTime);
            return;
        }
        if (gpuAnimation->entityStates.size() <= entity.index)
            return;
        EntityAnimation &state = gpuAnimation->entityStates[entity.index];
        const double now = gpuAnimation->clock;
        bool changed = false;
        for (size_t i = 0; i < state.tracks.size();)
        {
            AnimationTrack &track = state.tracks[i];
            if (track.play.layer != layer)
            {
                ++i;
                continue;
            }
            changed = true;
            if (fadeTime <= 0.0f)
            {
                state.tracks.erase(state.tracks.begin() + static_cast<std::ptrdiff_t>(i));
                continue;
            }
            fadeTrack(track, 0.0f, now, fadeTime);
            track.fadingOut = true;
            ++i;
        }
        if (!changed)
            return;
        if (state.tracks.empty())
            state.pending = false;
        applyAnimationChange(entity, fadeTime <= 0.0f);
    }

    void Renderer::setAnimationLayer(EntityHandle entity, uint32_t layer, const AnimationLayer &desc)
    {
        if (!isLive(entity))
        {
            spdlog::error("setAnimationLayer: invalid entity handle.");
            return;
        }
        if (layer >= MAX_ANIMATION_LAYERS || !std::isfinite(desc.weight) || desc.weight < 0.0f || desc.weight > 1.0f || !std::isfinite(desc.fadeTime) ||
            desc.fadeTime < 0.0f || static_cast<uint32_t>(desc.blend) > static_cast<uint32_t>(AnimationBlend::ADDITIVE) || desc.maskNode < -1)
        {
            spdlog::error("setAnimationLayer: entity {} gets layer {} (at most {}), weight {} (0 to 1), fade time {}, blend {} or mask node {}.", entity.index, layer,
                          MAX_ANIMATION_LAYERS - 1, desc.weight, desc.fadeTime, static_cast<uint32_t>(desc.blend), desc.maskNode);
            return;
        }
        const MeshHandle mesh = registry.entities[entity.index].mesh;
        if (!isLive(mesh) || registry.meshes[mesh.index].state == MeshState::FAILED)
        {
            spdlog::error("setAnimationLayer: entity {} has no mesh.", entity.index);
            return;
        }
        GpuAnimation &animation = *gpuAnimation;
        if (registry.meshes[mesh.index].state == MeshState::READY && desc.maskNode >= 0)
        {
            const uint32_t nodeCount = mesh.index < animation.meshes.size() ? animation.meshes[mesh.index].nodeCount : 0;
            if (static_cast<uint32_t>(desc.maskNode) >= nodeCount)
            {
                spdlog::error("setAnimationLayer: entity {} gets mask node {}, and its mesh has {} animation nodes.", entity.index, desc.maskNode, nodeCount);
                return;
            }
        }
        if (animation.entityStates.size() <= entity.index)
            animation.entityStates.resize(entity.index + 1);
        EntityAnimation &state = animation.entityStates[entity.index];
        if (state.layers.empty())
            state.layers.resize(MAX_ANIMATION_LAYERS);
        AnimationLayerState &layerState = state.layers[layer];
        const double now = animation.clock;
        const float weight = getLayerWeight(layerState, now);
        // A new blend or mask moves the pose in one frame; a weight may change every frame, like a track's.
        const bool jump = desc.blend != layerState.desc.blend || desc.maskNode != layerState.desc.maskNode;
        layerState = {.desc = desc, .weightFrom = weight, .fadeStart = now, .fadeEnd = now + desc.fadeTime};
        applyAnimationChange(entity, jump);
    }

    // Every track of the layer goes on from the pose it has now, at the new speed.
    void Renderer::setAnimationSpeed(EntityHandle entity, uint32_t layer, float speed)
    {
        if (!isLive(entity))
        {
            spdlog::error("setAnimationSpeed: invalid entity handle.");
            return;
        }
        if (layer >= MAX_ANIMATION_LAYERS || !std::isfinite(speed))
        {
            spdlog::error("setAnimationSpeed: entity {} gets layer {} (at most {}) or speed {}.", entity.index, layer, MAX_ANIMATION_LAYERS - 1, speed);
            return;
        }
        EntityAnimation *state = findLayerTracks(*gpuAnimation, entity, layer, "setAnimationSpeed");
        if (!state)
            return;
        for (AnimationTrack &track : state->tracks)
        {
            if (track.play.layer != layer)
                continue;
            rephaseTrack(track, gpuAnimation->clock);
            track.play.speed = speed;
        }
        applyAnimationChange(entity, false);
    }

    void Renderer::seekAnimation(EntityHandle entity, uint32_t layer, float clipTime)
    {
        if (!isLive(entity))
        {
            spdlog::error("seekAnimation: invalid entity handle.");
            return;
        }
        if (layer >= MAX_ANIMATION_LAYERS || !std::isfinite(clipTime))
        {
            spdlog::error("seekAnimation: entity {} gets layer {} (at most {}) or clip time {}.", entity.index, layer, MAX_ANIMATION_LAYERS - 1, clipTime);
            return;
        }
        EntityAnimation *state = findLayerTracks(*gpuAnimation, entity, layer, "seekAnimation");
        if (!state)
            return;
        AnimationTrack &track = state->tracks[findNewestTrack(*state, layer, UINT32_MAX)];
        track.play.startTime = gpuAnimation->clock;
        track.play.clipTime = clipTime;
        applyAnimationChange(entity, true);
    }

    void Renderer::setAnimationWeight(EntityHandle entity, uint32_t layer, uint32_t clip, float weight, float fadeTime)
    {
        if (!isLive(entity))
        {
            spdlog::error("setAnimationWeight: invalid entity handle.");
            return;
        }
        if (layer >= MAX_ANIMATION_LAYERS || !std::isfinite(weight) || weight < 0.0f || !std::isfinite(fadeTime) || fadeTime < 0.0f)
        {
            spdlog::error("setAnimationWeight: entity {} gets layer {} (at most {}), weight {} or fade time {} (neither below 0).", entity.index, layer,
                          MAX_ANIMATION_LAYERS - 1, weight, fadeTime);
            return;
        }
        EntityAnimation *state = findLayerTracks(*gpuAnimation, entity, layer, "setAnimationWeight");
        if (!state)
            return;
        // UINT32_MAX (findAnimation's -1 cast) names no clip, though findNewestTrack reads it as any.
        const size_t index = clip == UINT32_MAX ? SIZE_MAX : findNewestTrack(*state, layer, clip);
        if (index == SIZE_MAX)
        {
            spdlog::error("setAnimationWeight: entity {} plays no clip {} on layer {}.", entity.index, clip, layer);
            return;
        }
        AnimationTrack &track = state->tracks[index];
        fadeTrack(track, weight, gpuAnimation->clock, fadeTime);
        track.fadingOut = false;
        // A blend's weights change every frame: the motion from the frame before still holds.
        applyAnimationChange(entity, false);
    }

    bool Renderer::getAnimationState(EntityHandle entity, uint32_t layer, AnimationState &result) const
    {
        result = {};
        if (!isLive(entity) || layer >= MAX_ANIMATION_LAYERS || gpuAnimation->entityStates.size() <= entity.index)
            return false;
        const EntityAnimation &state = gpuAnimation->entityStates[entity.index];
        const size_t index = findNewestTrack(state, layer, UINT32_MAX);
        if (index == SIZE_MAX)
            return false;
        const AnimationTrack &track = state.tracks[index];
        const double now = gpuAnimation->clock;
        const float layerWeight = state.layers.empty() ? 1.0f : getLayerWeight(state.layers[layer], now);
        result = {.playing = now < getTrackDeadline(track),
                  .clip = track.play.clip,
                  .clipTime = getTrackClipTime(track, now),
                  .speed = track.play.speed,
                  .weight = getTrackWeight(track, now) * layerWeight,
                  .loop = track.play.loop,
                  .trackCount = static_cast<uint32_t>(std::count_if(state.tracks.begin(), state.tracks.end(), [layer](const AnimationTrack &t)
                                                                    { return t.play.layer == layer; }))};
        return true;
    }

    // The times are kept by clip; a mesh that still loads keeps any clip index, and one past its clips never fires.
    void Renderer::setAnimationEvents(MeshHandle mesh, uint32_t clip, const AnimationEvent *events, uint32_t count)
    {
        if (!isLive(mesh))
        {
            spdlog::error("setAnimationEvents: invalid mesh handle.");
            return;
        }
        if (count > 0 && !events)
        {
            spdlog::error("setAnimationEvents: mesh {} gets {} events and no pointer to them.", mesh.index, count);
            return;
        }
        for (uint32_t i = 0; i < count; ++i)
        {
            if (!std::isfinite(events[i].time) || events[i].time < 0.0f)
            {
                spdlog::error("setAnimationEvents: event {} of mesh {} has time {}; it must be finite and not below 0.", i, mesh.index, events[i].time);
                return;
            }
        }
        const Mesh &meshRef = registry.meshes[mesh.index];
        if (clip > MAX_EVENT_CLIP || (meshRef.state != MeshState::LOADING && clip >= meshRef.animations.size()))
        {
            spdlog::error("setAnimationEvents: mesh {} gets events for clip {}; it has {} clips (any index up to {} while it loads).", mesh.index, clip, meshRef.animations.size(),
                          MAX_EVENT_CLIP);
            return;
        }
        GpuAnimation &animation = *gpuAnimation;
        if (animation.meshEvents.size() <= mesh.index)
            animation.meshEvents.resize(mesh.index + 1);
        std::vector<std::vector<AnimationEvent>> &clips = animation.meshEvents[mesh.index].clips;
        if (clips.size() <= clip)
            clips.resize(clip + 1);
        clips[clip].assign(events, events + count);
        std::sort(clips[clip].begin(), clips[clip].end(), [](const AnimationEvent &a, const AnimationEvent &b)
                  { return a.time < b.time || (a.time == b.time && a.id < b.id); });
        for (size_t i = 0; i < animation.entityStates.size(); ++i)
        {
            if (!animation.entityStates[i].tracks.empty() && registry.entities[i].mesh == mesh)
                watchAnimationEvents(registry.entities[i].handle);
        }
    }

    const AnimationEventHit *Renderer::getAnimationEvents(uint32_t &count) const
    {
        count = static_cast<uint32_t>(gpuAnimation->eventHits.size());
        return gpuAnimation->eventHits.data();
    }

    // From syncGpuScene, once the entity has its instance rows: the frame of this sync draws the pose first.
    void Renderer::startPendingAnimation(EntityHandle entity)
    {
        if (gpuAnimation->entityStates.size() <= entity.index || !gpuAnimation->entityStates[entity.index].pending)
            return;
        EntityAnimation &state = gpuAnimation->entityStates[entity.index];
        state.pending = false;
        if (state.playing)
            applyAnimationChange(entity, true);
        else
            startAnimation(entity, gpuScene->syncCount);
    }

    // The tracks get their clips' lengths, which a mesh that loaded while they waited now has (a clip it lacks goes),
    // and the entity takes its row on its first pose (takeAnimationRow).
    void Renderer::startAnimation(EntityHandle entity, uint32_t firstSync)
    {
        GpuAnimation &animation = *gpuAnimation;
        EntityAnimation &state = animation.entityStates[entity.index];
        const std::vector<AnimationClip> &clips = registry.meshes[registry.entities[entity.index].mesh.index].animations;
        for (size_t i = 0; i < state.tracks.size();)
        {
            AnimationTrack &track = state.tracks[i];
            track.duration = getClipDuration(clips, track.play.clip);
            if (track.duration >= 0.0f)
            {
                ++i;
                continue;
            }
            spdlog::error("playAnimation: entity {} cannot play clip {}: its mesh has {} clips.", entity.index, track.play.clip, clips.size());
            state.tracks.erase(state.tracks.begin() + static_cast<std::ptrdiff_t>(i));
        }
        // A mask set while the mesh loaded is checked now.
        const uint64_t meshIndex = registry.entities[entity.index].mesh.index;
        const uint32_t nodeCount = meshIndex < animation.meshes.size() ? animation.meshes[meshIndex].nodeCount : 0;
        for (uint32_t l = 0; l < state.layers.size(); ++l)
        {
            if (state.layers[l].desc.maskNode >= 0 && static_cast<uint32_t>(state.layers[l].desc.maskNode) >= nodeCount)
            {
                spdlog::error("setAnimationLayer: entity {} layer {} masks node {}, and its mesh has {} animation nodes; the layer moves every node.", entity.index, l,
                              state.layers[l].desc.maskNode, nodeCount);
                state.layers[l].desc.maskNode = -1;
            }
        }
        // As is a root motion node.
        if (state.rootNode >= 0 && static_cast<uint32_t>(state.rootNode) >= nodeCount)
        {
            spdlog::error("setRootMotion: entity {} has root node {}, and its mesh has {} animation nodes; it has no root motion.", entity.index, state.rootNode, nodeCount);
            state.rootNode = -1;
        }
        if (state.tracks.empty())
            return;
        if (!takeAnimationRow(entity, firstSync))
        {
            state.tracks.clear();
            return;
        }
        state.playing = true;
        state.rest = false;
        state.resetSync = firstSync;
        watchAnimationEnd(entity);
        watchAnimationEvents(entity);
        writeInstanceRows(entity, false);
    }

    // A cross-fade fades the layer's tracks out from where their fades are; a cut drops them. A full entity drops the
    // track of the layer whose weight is lowest.
    bool Renderer::addAnimationTrack(EntityHandle entity, const AnimationPlay &play)
    {
        GpuAnimation &animation = *gpuAnimation;
        EntityAnimation &state = animation.entityStates[entity.index];
        const Mesh &mesh = registry.meshes[registry.entities[entity.index].mesh.index];
        float duration = -1.0f;
        if (mesh.state == MeshState::READY)
        {
            duration = getClipDuration(mesh.animations, play.clip);
            if (duration < 0.0f)
            {
                spdlog::error("playAnimation: entity {} cannot play clip {}: its mesh has {} clips.", entity.index, play.clip, mesh.animations.size());
                return false;
            }
        }
        const double at = std::max(animation.clock, play.startTime);
        retireAnimationTracks(entity);
        for (size_t i = 0; play.crossFade && i < state.tracks.size();)
        {
            AnimationTrack &track = state.tracks[i];
            if (track.play.layer != play.layer)
            {
                ++i;
                continue;
            }
            if (play.fadeTime <= 0.0f)
            {
                state.tracks.erase(state.tracks.begin() + static_cast<std::ptrdiff_t>(i));
                continue;
            }
            fadeTrack(track, 0.0f, at, play.fadeTime);
            track.fadingOut = true;
            ++i;
        }
        if (state.tracks.size() >= MAX_ANIMATION_TRACKS)
        {
            size_t lowest = SIZE_MAX;
            for (size_t i = 0; i < state.tracks.size(); ++i)
            {
                if (state.tracks[i].play.layer == play.layer && (lowest == SIZE_MAX || getTrackWeight(state.tracks[i], at) < getTrackWeight(state.tracks[lowest], at)))
                    lowest = i;
            }
            if (lowest == SIZE_MAX)
            {
                spdlog::error("playAnimation: entity {} plays {} tracks (MAX_ANIMATION_TRACKS) on other layers than {}; clip {} does not play.", entity.index,
                              MAX_ANIMATION_TRACKS, play.layer, play.clip);
                return false;
            }
            state.tracks.erase(state.tracks.begin() + static_cast<std::ptrdiff_t>(lowest));
        }
        if (state.tracks.capacity() < MAX_ANIMATION_TRACKS)
            state.tracks.reserve(MAX_ANIMATION_TRACKS);
        const AnimationTrack track{.play = play,
                                   .duration = duration,
                                   .weightFrom = play.fadeTime > 0.0f ? 0.0f : play.weight,
                                   .weightTo = play.weight,
                                   .fadeStart = at,
                                   .fadeEnd = at + play.fadeTime,
                                   .serial = state.nextSerial++,
                                   .fadingOut = false};
        // By layer, then by play order: the Animate pass blends a layer's tracks together, then lays the layer over.
        const auto place = std::find_if(state.tracks.begin(), state.tracks.end(), [&play](const AnimationTrack &t)
                                        { return t.play.layer > play.layer; });
        state.tracks.insert(place, track);
        return true;
    }

    // Drops the tracks whose weight stays 0 from now on.
    void Renderer::retireAnimationTracks(EntityHandle entity)
    {
        EntityAnimation &state = gpuAnimation->entityStates[entity.index];
        const double now = gpuAnimation->clock;
        std::erase_if(state.tracks, [now](const AnimationTrack &track)
                      { return getTrackDeadline(track) <= now; });
    }

    // The entity plays no track any more. A skinned or morphed mesh goes to its rest pose; after a cut (jump) with no
    // motion from the frame before, after its last fade out smoothly.
    void Renderer::endAnimation(EntityHandle entity, bool jump)
    {
        EntityAnimation &state = gpuAnimation->entityStates[entity.index];
        state.playing = false;
        if (needsRestPose(entity))
        {
            state.rest = true;
            if (jump)
                state.resetSync = gpuScene->syncCount + 1;
        }
        writeInstanceRows(entity, false);
    }

    // After the tracks or layers of a playing entity change: its row again. A waiting entity is written when it starts.
    void Renderer::applyAnimationChange(EntityHandle entity, bool jump)
    {
        EntityAnimation &state = gpuAnimation->entityStates[entity.index];
        if (!state.playing)
            return;
        if (state.tracks.empty())
        {
            endAnimation(entity, jump);
            return;
        }
        if (jump)
            state.resetSync = gpuScene->syncCount + 1;
        watchAnimationEnd(entity);
        watchAnimationEvents(entity);
        writeAnimationRow(entity);
    }

    // An entity whose tracks end or fade is checked in the sync from that clock on (syncAnimationEnds).
    void Renderer::watchAnimationEnd(EntityHandle entity)
    {
        GpuAnimation &animation = *gpuAnimation;
        EntityAnimation &state = animation.entityStates[entity.index];
        const bool watched = state.deadline != std::numeric_limits<double>::infinity();
        state.deadline = getNextAnimationChange(state);
        if (!watched && state.deadline != std::numeric_limits<double>::infinity())
            animation.endingEntities.push_back(static_cast<uint32_t>(entity.index));
    }

    // Only the entities whose tracks end or fade are looked at, so a frame costs nothing per playing entity. A fade that
    // ended is settled (its weight stays where it went, also when the clock goes back, as a dropped track stays
    // dropped), so an entity back on one clip at full weight leaves the Blend pass.
    void Renderer::syncAnimationEnds()
    {
        GpuAnimation &animation = *gpuAnimation;
        const double now = animation.clock;
        // An entity destroyed and made again in one frame can be listed twice: once is enough.
        std::sort(animation.endingEntities.begin(), animation.endingEntities.end());
        animation.endingEntities.erase(std::unique(animation.endingEntities.begin(), animation.endingEntities.end()), animation.endingEntities.end());
        size_t kept = 0;
        for (size_t i = 0; i < animation.endingEntities.size(); ++i)
        {
            const uint32_t index = animation.endingEntities[i];
            if (index >= animation.entityStates.size())
                continue;
            EntityAnimation &state = animation.entityStates[index];
            if (state.deadline == std::numeric_limits<double>::infinity())
                continue;
            if (state.deadline > now)
            {
                animation.endingEntities[kept++] = index;
                continue;
            }
            for (AnimationTrack &track : state.tracks)
            {
                if (!track.fadingOut && track.fadeEnd <= now)
                    track.weightFrom = track.weightTo;
            }
            for (AnimationLayerState &layer : state.layers)
            {
                if (layer.fadeEnd <= now)
                    layer.weightFrom = layer.desc.weight;
            }
            const EntityHandle entity = registry.entities[index].handle;
            retireAnimationTracks(entity);
            state.deadline = getNextAnimationChange(state);
            if (state.deadline != std::numeric_limits<double>::infinity())
                animation.endingEntities[kept++] = index;
            applyAnimationChange(entity, false);
        }
        animation.endingEntities.resize(kept);
    }

    // Keeps the entity in the sorted list of those whose clips have events, while it plays one.
    void Renderer::watchAnimationEvents(EntityHandle entity)
    {
        GpuAnimation &animation = *gpuAnimation;
        const uint32_t mesh = static_cast<uint32_t>(registry.entities[entity.index].mesh.index);
        if (mesh >= animation.meshEvents.size())
            return;
        const EntityAnimation &state = animation.entityStates[entity.index];
        if (std::none_of(state.tracks.begin(), state.tracks.end(), [&](const AnimationTrack &track)
                         { return hasClipEvents(animation.meshEvents[mesh], track.play.clip); }))
            return;
        const auto place = std::lower_bound(animation.eventEntities.begin(), animation.eventEntities.end(), static_cast<uint32_t>(entity.index));
        if (place == animation.eventEntities.end() || *place != entity.index)
            animation.eventEntities.insert(place, static_cast<uint32_t>(entity.index));
    }

    // The hits come by entity (the list is sorted), then by layer and clock. The list keeps its capacity, so a steady
    // game makes no allocation here.
    void Renderer::sweepAnimationEvents(double from, double to)
    {
        GpuAnimation &animation = *gpuAnimation;
        animation.eventHits.clear();
        if (!(to > from))
            return;
        size_t kept = 0;
        for (size_t i = 0; i < animation.eventEntities.size(); ++i)
        {
            const uint32_t index = animation.eventEntities[i];
            if (index >= animation.entityStates.size() || !animation.entityStates[index].playing)
                continue;
            const EntityAnimation &state = animation.entityStates[index];
            const Entity &entity = registry.entities[index];
            if (entity.mesh.index >= animation.meshEvents.size())
                continue;
            const MeshEvents &events = animation.meshEvents[entity.mesh.index];
            const size_t first = animation.eventHits.size();
            bool any = false;
            for (const AnimationTrack &track : state.tracks)
            {
                const AnimationLayerState layer = state.layers.empty() ? AnimationLayerState{} : state.layers[track.play.layer];
                for (uint32_t clip = 0; clip < events.clips.size(); ++clip)
                {
                    if ((track.play.clip != clip && track.play.clip != ALL_ANIMATION_CLIPS) || events.clips[clip].empty())
                        continue;
                    any = true;
                    collectTrackEvents(track, layer, clip, events.clips[clip].data(), static_cast<uint32_t>(events.clips[clip].size()), from, to, entity.handle,
                                       animation.eventHits);
                }
            }
            if (!any)
                continue;
            animation.eventEntities[kept++] = index;
            std::sort(animation.eventHits.begin() + static_cast<std::ptrdiff_t>(first), animation.eventHits.end(), isEarlierHit);
        }
        animation.eventEntities.resize(kept);
    }

    // A scene file's tracks and layers, as they were at its clock (their times already moved to this clock).
    void Renderer::restoreAnimation(EntityHandle entity, const AnimationTrack *tracks, uint32_t trackCount, const AnimationLayerState *layers)
    {
        GpuAnimation &animation = *gpuAnimation;
        if (animation.entityStates.size() <= entity.index)
            animation.entityStates.resize(entity.index + 1);
        EntityAnimation &state = animation.entityStates[entity.index];
        if (layers)
            state.layers.assign(layers, layers + MAX_ANIMATION_LAYERS);
        state.tracks.assign(tracks, tracks + std::min(trackCount, MAX_ANIMATION_TRACKS));
        std::stable_sort(state.tracks.begin(), state.tracks.end(), [](const AnimationTrack &a, const AnimationTrack &b)
                         { return a.play.layer < b.play.layer; });
        for (AnimationTrack &track : state.tracks)
            track.serial = state.nextSerial++;
        if (state.tracks.empty())
            return;
        state.pending = true;
        const MeshHandle mesh = registry.entities[entity.index].mesh;
        const bool hasRows = entity.index < gpuScene->entities.size() && gpuScene->entities[entity.index].instanceCount > 0;
        if (registry.meshes[mesh.index].state == MeshState::READY && hasRows)
        {
            state.pending = false;
            startAnimation(entity, gpuScene->syncCount + 1);
        }
    }

    std::vector<std::string> Renderer::getAnimationNodeNames(MeshHandle mesh) const
    {
        if (!isLive(mesh))
            return {};
        return registry.meshes[mesh.index].animationNodeNames;
    }

    int32_t Renderer::findAnimationNode(MeshHandle mesh, const std::string &name) const
    {
        if (!isLive(mesh) || name.empty())
            return -1;
        const std::vector<std::string> &names = registry.meshes[mesh.index].animationNodeNames;
        for (size_t i = 0; i < names.size(); ++i)
        {
            if (names[i] == name)
                return static_cast<int32_t>(i);
        }
        return -1;
    }

}
