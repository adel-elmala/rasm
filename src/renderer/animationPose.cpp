#include "renderer/animationPose.h"
#include "rasm/renderer.h"
#include "renderer/animation.h"
#include "renderer/gpuScene.h"

#include "glm/gtc/constants.hpp"
#include "glm/gtc/quaternion.hpp"
#include "spdlog/spdlog.h"

#include <algorithm>
#include <cmath>

namespace rasm
{
    namespace
    {
        constexpr glm::vec4 IDENTITY_ROTATION = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
    }

    namespace
    {
        glm::vec4 loadValue(const AnimationSampler &sampler, size_t value)
        {
            return sampler.values[value];
        }

        // The shortest way between two unit quaternions, as animate.slang's slerp.
        glm::vec4 slerpRotation(glm::vec4 a, glm::vec4 b, float t)
        {
            float cosAngle = glm::dot(a, b);
            if (cosAngle < 0.0f)
            {
                b = -b;
                cosAngle = -cosAngle;
            }
            if (cosAngle > 0.9995f)
                return glm::normalize(glm::mix(a, b, t));
            const float angle = std::acos(cosAngle);
            return (std::sin((1.0f - t) * angle) * a + std::sin(t * angle) * b) / std::sin(angle);
        }

        // The rows of translate * rotate * scale, as animate.slang's composeTrs.
        glm::mat4 composeTrs(glm::vec3 t, glm::vec4 q, glm::vec3 s)
        {
            glm::mat4 m(1.0f);
            m[0] = glm::vec4((1.0f - 2.0f * (q.y * q.y + q.z * q.z)) * s.x, 2.0f * (q.x * q.y + q.z * q.w) * s.x, 2.0f * (q.x * q.z - q.y * q.w) * s.x, 0.0f);
            m[1] = glm::vec4(2.0f * (q.x * q.y - q.z * q.w) * s.y, (1.0f - 2.0f * (q.x * q.x + q.z * q.z)) * s.y, 2.0f * (q.y * q.z + q.x * q.w) * s.y, 0.0f);
            m[2] = glm::vec4(2.0f * (q.x * q.z + q.y * q.w) * s.z, 2.0f * (q.y * q.z - q.x * q.w) * s.z, (1.0f - 2.0f * (q.x * q.x + q.y * q.y)) * s.z, 0.0f);
            m[3] = glm::vec4(t, 1.0f);
            return m;
        }

        // A track waits for its mesh with a clip that is checked only once the mesh is in.
        bool hasClip(const AnimationKeys &keys, uint32_t clip)
        {
            return clip == ALL_ANIMATION_CLIPS || clip < keys.clipCount;
        }

        uint32_t getChannelRowIndex(const AnimationKeys &keys, uint32_t clip)
        {
            return clip == ALL_ANIMATION_CLIPS ? keys.clipCount : clip;
        }

        AnimationLayerState getLayer(const AnimationPoseInput &input, uint32_t layer)
        {
            return input.layers != nullptr ? input.layers[layer] : AnimationLayerState{};
        }

        // The node is the mask node or below it.
        bool isInMask(const AnimationKeys &keys, uint32_t node, int32_t maskNode)
        {
            if (maskNode < 0)
                return true;
            for (int32_t current = static_cast<int32_t>(node); current >= 0; current = keys.nodes[current].parent)
            {
                if (current == maskNode)
                    return true;
            }
            return false;
        }

        NodePose sampleNode(const AnimationKeys &keys, const AnimationNode &node, const int32_t *channels, float time)
        {
            NodePose pose{.translation = node.translation, .rotation = node.rotation, .scale = node.scale};
            if (channels[0] >= 0)
                pose.translation = glm::vec3(sampleKeys(keys.samplers[channels[0]], time, false));
            if (channels[1] >= 0)
                pose.rotation = sampleKeys(keys.samplers[channels[1]], time, true);
            if (channels[2] >= 0)
                pose.scale = glm::vec3(sampleKeys(keys.samplers[channels[2]], time, false));
            return pose;
        }

        // The rotation without its turn about the axis since the clip's first key, as animate.slang's.
        glm::vec4 removeTurn(glm::vec4 rotation, glm::vec4 first, glm::vec3 axis)
        {
            const glm::vec4 change = multiplyRotation(rotation, glm::vec4(-glm::vec3(first), first.w));
            const glm::vec4 turn = glm::vec4(axis * glm::dot(glm::vec3(change), axis), change.w);
            const float size = glm::dot(turn, turn);
            if (size < 1e-12f)
                return rotation;
            return multiplyRotation(glm::vec4(-glm::vec3(turn), turn.w) / std::sqrt(size), rotation);
        }

        double wrapAngle(double angle)
        {
            return std::remainder(angle, glm::two_pi<double>());
        }

        glm::dvec3 turnAbout(const glm::dvec3 &axis, double angle, const glm::dvec3 &v)
        {
            return angle == 0.0 ? v : glm::angleAxis(angle, axis) * v;
        }

        // First b, then a.
        RootMove compose(const RootMove &a, const RootMove &b, const glm::dvec3 &up)
        {
            return {.translation = a.translation + turnAbout(up, a.turn, b.translation), .turn = a.turn + b.turn};
        }

        RootMove invert(const RootMove &move, const glm::dvec3 &up)
        {
            return {.translation = -turnAbout(up, -move.turn, move.translation), .turn = -move.turn};
        }

        // The move `count` times: the steps of a walk on a circle, summed in one go.
        RootMove repeat(const RootMove &move, double count, const glm::dvec3 &up)
        {
            const double half = std::sin(0.5 * move.turn);
            if (std::abs(half) < 1e-9)
                return {.translation = count * move.translation, .turn = count * move.turn};
            const glm::dvec3 along = glm::dot(move.translation, up) * up;
            const double size = std::sin(0.5 * count * move.turn) / half;
            return {.translation = count * along + size * turnAbout(up, 0.5 * (count - 1.0) * move.turn, move.translation - along), .turn = count * move.turn};
        }

        // What the root did to the body from the clip's first key to `time`: the pose keeps the rest (removeTurn, and the
        // first key's translation).
        RootMove getRootMove(const AnimationKeys &keys, const AnimationNode &rest, const int32_t *channels, float time, const glm::vec3 &up)
        {
            RootMove move;
            if (channels[1] >= 0 && up != glm::vec3(0.0f))
            {
                const AnimationSampler &sampler = keys.samplers[channels[1]];
                const glm::vec4 first = sampleKeys(sampler, 0.0f, true);
                const glm::vec4 change = multiplyRotation(sampleKeys(sampler, time, true), glm::vec4(-glm::vec3(first), first.w));
                move.turn = wrapAngle(2.0 * std::atan2(static_cast<double>(glm::dot(glm::vec3(change), up)), static_cast<double>(change.w)));
            }
            // A clip that only turns the root leaves it at its rest place, and turns it there, not about the parent's origin.
            const glm::dvec3 first = glm::dvec3(channels[0] >= 0 ? glm::vec3(sampleKeys(keys.samplers[channels[0]], 0.0f, false)) : rest.translation);
            const glm::dvec3 place = channels[0] >= 0 ? glm::dvec3(glm::vec3(sampleKeys(keys.samplers[channels[0]], time, false))) : first;
            move.translation = place - turnAbout(glm::dvec3(up), move.turn, first);
            return move;
        }

        // The root's move on a track while the clock goes from `from` to `to`, seen from the body at `from`. A repeating
        // clip goes on from where its last loop ended, a ping-pong comes back, the others hold their ends. Before the
        // track's start time nothing moves.
        RootMove getTrackMove(const AnimationKeys &keys, const AnimationNode &rest, const int32_t *channels, const AnimationTrack &track, double from, double to, const glm::vec3 &up)
        {
            const double d = std::max(track.duration, 0.0f);
            if (d <= 0.0)
                return {};
            from = std::max(from, track.play.startTime);
            to = std::max(to, track.play.startTime);
            const glm::dvec3 axis = glm::dvec3(up);
            if (track.play.loop != AnimationLoop::REPEAT)
                return compose(invert(getRootMove(keys, rest, channels, getTrackClipTime(track, from), up), axis), getRootMove(keys, rest, channels, getTrackClipTime(track, to), up), axis);
            const double start = getTrackPosition(track, from);
            const double end = getTrackPosition(track, to);
            const double startLoop = std::floor(start / d);
            const double endLoop = std::floor(end / d);
            const RootMove before = getRootMove(keys, rest, channels, static_cast<float>(start - startLoop * d), up);
            const RootMove after = getRootMove(keys, rest, channels, static_cast<float>(end - endLoop * d), up);
            const RootMove loops = repeat(getRootMove(keys, rest, channels, static_cast<float>(d), up), endLoop - startLoop, axis);
            return compose(invert(before, axis), compose(loops, after, axis), axis);
        }
    }

    // A row per clip, one with every clip's channels for ALL_ANIMATION_CLIPS (the later one wins), and one with none: the
    // rest pose. Sampler indices count every clip's samplers, one clip after another.
    std::vector<int32_t> buildChannelTable(const AnimationRaw &animation)
    {
        const size_t clipCount = animation.clips.size();
        const size_t nodeCount = animation.nodes.size();
        const size_t channelRow = nodeCount * 3 + animation.morphWeights.size();
        std::vector<int32_t> channels((clipCount + 2) * channelRow, -1);
        uint32_t firstSampler = 0;
        for (size_t c = 0; c < clipCount; ++c)
        {
            const AnimationClipRaw &clip = animation.clips[c];
            // Two channels on one path of a node: the later one wins.
            for (const AnimationChannel &channel : clip.channels)
            {
                const size_t slot = channel.path == AnimationPath::WEIGHTS ? nodeCount * 3 + channel.node : channel.node * 3 + static_cast<uint32_t>(channel.path);
                channels[c * channelRow + slot] = static_cast<int32_t>(firstSampler + channel.sampler);
                channels[clipCount * channelRow + slot] = static_cast<int32_t>(firstSampler + channel.sampler);
            }
            firstSampler += static_cast<uint32_t>(clip.samplers.size());
        }
        return channels;
    }

    AnimationKeys buildAnimationKeys(const AnimationRaw &animation)
    {
        AnimationKeys keys{.nodes = animation.nodes,
                           .samplers = {},
                           .channels = buildChannelTable(animation),
                           .channelRow = static_cast<uint32_t>(animation.nodes.size() * 3 + animation.morphWeights.size()),
                           .clipCount = static_cast<uint32_t>(animation.clips.size())};
        for (const AnimationClipRaw &clip : animation.clips)
            keys.samplers.insert(keys.samplers.end(), clip.samplers.begin(), clip.samplers.end());
        return keys;
    }

    // animate.slang's sampleChannel: before the first key the first value, after the last the last; STEP holds a key,
    // LINEAR mixes two (slerp for a rotation), CUBICSPLINE is a Hermite curve.
    glm::vec4 sampleKeys(const AnimationSampler &sampler, float time, bool rotation)
    {
        const std::vector<float> &times = sampler.times;
        const bool cubic = sampler.interpolation == AnimationInterpolation::CUBICSPLINE;
        const size_t last = times.size() - 1;
        if (last == 0 || time <= times[0])
            return loadValue(sampler, cubic ? 1 : 0);
        if (time >= times[last])
            return loadValue(sampler, cubic ? last * 3 + 1 : last);

        size_t low = 0;
        size_t high = last;
        while (high - low > 1)
        {
            const size_t middle = (low + high) / 2;
            if (times[middle] <= time)
                low = middle;
            else
                high = middle;
        }
        const float span = times[high] - times[low];
        const float t = span > 0.0f ? (time - times[low]) / span : 0.0f;
        if (sampler.interpolation == AnimationInterpolation::STEP)
            return loadValue(sampler, low);
        if (!cubic)
        {
            const glm::vec4 a = loadValue(sampler, low);
            const glm::vec4 b = loadValue(sampler, high);
            return rotation ? slerpRotation(a, b, t) : glm::mix(a, b, t);
        }
        const float t2 = t * t;
        const float t3 = t2 * t;
        const glm::vec4 value0 = loadValue(sampler, low * 3 + 1);
        const glm::vec4 out0 = loadValue(sampler, low * 3 + 2);
        const glm::vec4 in1 = loadValue(sampler, high * 3);
        const glm::vec4 value1 = loadValue(sampler, high * 3 + 1);
        const glm::vec4 value = (2.0f * t3 - 3.0f * t2 + 1.0f) * value0 + (t3 - 2.0f * t2 + t) * span * out0 + (-2.0f * t3 + 3.0f * t2) * value1 + (t3 - t2) * span * in1;
        return rotation ? glm::normalize(value) : value;
    }

    // blendMain's rules for one node: layer over layer from its rest pose, a node no track moves at its rest matrix.
    // One track at weight 1 gives its sample to the bit, as animateMain's.
    glm::mat4 getNodeLocal(const AnimationKeys &keys, const AnimationPoseInput &input, uint32_t node, double clock)
    {
        const AnimationNode &rest = keys.nodes[node];
        NodePose pose{.translation = rest.translation, .rotation = rest.rotation, .scale = rest.scale};
        bool moved = false;
        uint32_t t = 0;
        while (t < input.trackCount)
        {
            const uint32_t layer = input.tracks[t].play.layer;
            const AnimationLayerState layerState = getLayer(input, layer);
            const bool additive = layerState.desc.blend == AnimationBlend::ADDITIVE;
            const bool inside = isInMask(keys, node, layerState.desc.maskNode);
            LayerSum sum;
            for (; t < input.trackCount && input.tracks[t].play.layer == layer; ++t)
            {
                const AnimationTrack &track = input.tracks[t];
                const float weight = getTrackWeight(track, clock);
                if (weight <= 0.0f || !inside || !hasClip(keys, track.play.clip))
                    continue;
                const int32_t *channels = keys.channels.data() + size_t{getChannelRowIndex(keys, track.play.clip)} * keys.channelRow + size_t{node} * 3;
                if (channels[0] < 0 && channels[1] < 0 && channels[2] < 0)
                    continue;
                NodePose sample = sampleNode(keys, rest, channels, getTrackClipTime(track, clock));
                if (static_cast<int32_t>(node) == input.rootNode && channels[0] >= 0)
                    sample.translation = glm::vec3(sampleKeys(keys.samplers[channels[0]], 0.0f, false));
                if (static_cast<int32_t>(node) == input.rootNode && channels[1] >= 0 && input.rootUp != glm::vec3(0.0f))
                    sample.rotation = removeTurn(sample.rotation, sampleKeys(keys.samplers[channels[1]], 0.0f, true), input.rootUp);
                if (additive)
                    sample = getAdditiveDelta(sample, sampleNode(keys, rest, channels, 0.0f));
                addToLayer(sum, sample, weight, additive ? IDENTITY_ROTATION : pose.rotation);
            }
            const float layerWeight = getLayerWeight(layerState, clock);
            if (sum.weight > 0.0f && std::min(sum.weight, 1.0f) * layerWeight > 0.0f)
            {
                applyLayer(pose, sum, layerWeight, layerState.desc.blend);
                moved = true;
            }
        }
        return moved ? composeTrs(pose.translation, glm::normalize(pose.rotation), pose.scale) : rest.rest;
    }

    // The node's matrix in the mesh's space: its parents' locals times its own, as the Animate pass walks them.
    glm::mat4 getNodeWorld(const AnimationKeys &keys, const AnimationPoseInput &input, uint32_t node, double clock)
    {
        glm::mat4 world = getNodeLocal(keys, input, node, clock);
        for (int32_t parent = keys.nodes[node].parent; parent >= 0; parent = keys.nodes[parent].parent)
            world = getNodeLocal(keys, input, static_cast<uint32_t>(parent), clock) * world;
        return world;
    }

    // The mesh's up axis (+Y) in the space of the root's parent at rest, and zero when the entity's root does not turn it.
    glm::vec3 getRootUp(const AnimationKeys &keys, const EntityAnimation &state)
    {
        if (!state.rootTurns || state.rootNode < 0 || static_cast<size_t>(state.rootNode) >= keys.nodes.size())
            return glm::vec3(0.0f);
        glm::mat4 world(1.0f);
        for (int32_t parent = keys.nodes[state.rootNode].parent; parent >= 0; parent = keys.nodes[parent].parent)
            world = keys.nodes[parent].rest * world;
        const glm::vec3 up = glm::inverse(glm::mat3(world)) * glm::vec3(0.0f, 1.0f, 0.0f);
        const float length = glm::length(up);
        return std::isfinite(length) && length > 0.0f ? up / length : glm::vec3(0.0f);
    }

    // How the root moved, in its parent's space, while the clock went from `from` to `to`: each track's move along its
    // clip, blended layer over layer by the weights at the middle of the step as the pose is.
    RootMove getRootMotionStep(const AnimationKeys &keys, const AnimationPoseInput &input, double from, double to)
    {
        RootMove motion;
        if (input.rootNode < 0 || from == to)
            return motion;
        const auto node = static_cast<uint32_t>(input.rootNode);
        // The weights at the middle of the step: a track that ends or fades in within it still counts for its part.
        const double middle = 0.5 * (from + to);
        uint32_t t = 0;
        while (t < input.trackCount)
        {
            const uint32_t layer = input.tracks[t].play.layer;
            const AnimationLayerState layerState = getLayer(input, layer);
            const bool inside = isInMask(keys, node, layerState.desc.maskNode);
            RootMove sum;
            double sumWeight = 0.0;
            for (; t < input.trackCount && input.tracks[t].play.layer == layer; ++t)
            {
                const AnimationTrack &track = input.tracks[t];
                const float weight = getTrackWeight(track, middle);
                if (weight <= 0.0f || !inside || !hasClip(keys, track.play.clip))
                    continue;
                const int32_t *channels = keys.channels.data() + size_t{getChannelRowIndex(keys, track.play.clip)} * keys.channelRow + size_t{node} * 3;
                if (channels[0] < 0 && channels[1] < 0 && channels[2] < 0)
                    continue;
                const RootMove move = getTrackMove(keys, keys.nodes[node], channels, track, from, to, input.rootUp);
                sum.translation += static_cast<double>(weight) * move.translation;
                sum.turn += static_cast<double>(weight) * wrapAngle(move.turn);
                sumWeight += weight;
            }
            const double cover = std::min(sumWeight, 1.0) * getLayerWeight(layerState, middle);
            if (sumWeight <= 0.0 || cover <= 0.0)
                continue;
            const RootMove average{.translation = sum.translation / sumWeight, .turn = sum.turn / sumWeight};
            const double keep = layerState.desc.blend == AnimationBlend::ADDITIVE ? 1.0 : 1.0 - cover;
            motion = {.translation = keep * motion.translation + cover * average.translation, .turn = keep * motion.turn + cover * average.turn};
        }
        return motion;
    }

    // At the clock now, from the keyframes kept on the CPU, by the rules the Animate pass poses with.
    bool Renderer::getAnimationNodeTransform(EntityHandle entity, int32_t node, glm::dmat4 &world) const
    {
        if (!isLive(entity))
        {
            spdlog::error("getAnimationNodeTransform: invalid entity handle.");
            return false;
        }
        const GpuAnimation &animation = *gpuAnimation;
        const MeshHandle mesh = registry.entities[entity.index].mesh;
        if (!isLive(mesh) || registry.meshes[mesh.index].state != MeshState::READY || mesh.index >= animation.meshes.size() ||
            animation.meshes[mesh.index].nodeCount == 0)
        {
            spdlog::error("getAnimationNodeTransform: entity {} has no animation nodes (its mesh may still load).", entity.index);
            return false;
        }
        if (node < 0 || static_cast<uint32_t>(node) >= animation.meshes[mesh.index].nodeCount)
        {
            spdlog::error("getAnimationNodeTransform: entity {} gets node {}, and its mesh has {} animation nodes.", entity.index, node, animation.meshes[mesh.index].nodeCount);
            return false;
        }
        return sampleNodeTransform(entity, static_cast<uint32_t>(node), world);
    }

    // The entity's matrix times the node's world matrix, with what the entity plays (the rest pose when nothing). False,
    // with no message, when its mesh has no such node.
    bool Renderer::sampleNodeTransform(EntityHandle entity, uint32_t node, glm::dmat4 &world) const
    {
        const GpuAnimation &animation = *gpuAnimation;
        const MeshHandle mesh = registry.entities[entity.index].mesh;
        if (!isLive(mesh) || mesh.index >= animation.meshes.size() || node >= animation.meshes[mesh.index].keys.nodes.size())
            return false;
        AnimationPoseInput input;
        if (entity.index < animation.entityStates.size())
        {
            const EntityAnimation &state = animation.entityStates[entity.index];
            if (state.playing || state.pending)
            {
                input.tracks = state.tracks.data();
                input.trackCount = static_cast<uint32_t>(state.tracks.size());
            }
            input.layers = state.layers.empty() ? nullptr : state.layers.data();
            input.rootNode = state.rootNode;
            input.rootUp = getRootUp(animation.meshes[mesh.index].keys, state);
        }
        const glm::mat4 nodeWorld = getNodeWorld(animation.meshes[mesh.index].keys, input, node, animation.clock);
        world = registry.entities[entity.index].transform.toMatrix() * glm::dmat4(nodeWorld);
        return true;
    }

    // The entity's pose keeps the node's translation at each track's first key, and with turn its heading too;
    // takeRootMotion gives the travel.
    void Renderer::setRootMotion(EntityHandle entity, int32_t node, bool turn)
    {
        if (!isLive(entity))
        {
            spdlog::error("setRootMotion: invalid entity handle.");
            return;
        }
        const MeshHandle mesh = registry.entities[entity.index].mesh;
        if (!isLive(mesh) || registry.meshes[mesh.index].state == MeshState::FAILED)
        {
            spdlog::error("setRootMotion: entity {} has no mesh.", entity.index);
            return;
        }
        GpuAnimation &animation = *gpuAnimation;
        if (node < -1 || (registry.meshes[mesh.index].state == MeshState::READY && node >= 0 &&
                          (mesh.index >= animation.meshes.size() || static_cast<uint32_t>(node) >= animation.meshes[mesh.index].nodeCount)))
        {
            spdlog::error("setRootMotion: entity {} gets node {}, and its mesh has {} animation nodes.", entity.index, node,
                          mesh.index < animation.meshes.size() ? animation.meshes[mesh.index].nodeCount : 0);
            return;
        }
        if (animation.entityStates.size() <= entity.index)
            animation.entityStates.resize(entity.index + 1);
        EntityAnimation &state = animation.entityStates[entity.index];
        if (entity.index < animation.attachments.size() && animation.attachments[entity.index].parent.isValid() && node >= 0)
        {
            spdlog::error("setRootMotion: entity {} is attached to entity {}, and an attached entity has no animation of its own.", entity.index,
                          animation.attachments[entity.index].parent.index);
            return;
        }
        if (state.rootNode == node && state.rootTurns == turn)
            return;
        state.rootNode = node;
        state.rootTurns = turn;
        state.rootMotion = glm::dvec3(0.0);
        state.rootTurn = glm::dquat(1.0, 0.0, 0.0, 0.0);
        if (node >= 0)
        {
            const auto place = std::lower_bound(animation.rootMotionEntities.begin(), animation.rootMotionEntities.end(), static_cast<uint32_t>(entity.index));
            if (place == animation.rootMotionEntities.end() || *place != entity.index)
                animation.rootMotionEntities.insert(place, static_cast<uint32_t>(entity.index));
        }
        // The root jumps to its first key, or back to its clip's travel.
        applyAnimationChange(entity, true);
    }

    RootMotion Renderer::takeRootMotion(EntityHandle entity)
    {
        if (!isLive(entity))
        {
            spdlog::error("takeRootMotion: invalid entity handle.");
            return {};
        }
        if (entity.index >= gpuAnimation->entityStates.size())
            return {};
        EntityAnimation &state = gpuAnimation->entityStates[entity.index];
        const RootMotion motion{.translation = state.rootMotion, .turn = glm::quat(state.rootTurn)};
        state.rootMotion = glm::dvec3(0.0);
        state.rootTurn = glm::dquat(1.0, 0.0, 0.0, 0.0);
        return motion;
    }

    // Each step of the clock adds the root's move, brought into world space by its parent nodes now and the entity's
    // transform, to what takeRootMotion gives next. Only the entities with root motion are looked at.
    void Renderer::sweepRootMotion(double from, double to)
    {
        GpuAnimation &animation = *gpuAnimation;
        if (from == to)
            return;
        size_t kept = 0;
        for (size_t i = 0; i < animation.rootMotionEntities.size(); ++i)
        {
            const uint32_t index = animation.rootMotionEntities[i];
            if (index >= animation.entityStates.size() || animation.entityStates[index].rootNode < 0)
                continue;
            animation.rootMotionEntities[kept++] = index;
            EntityAnimation &state = animation.entityStates[index];
            const Entity &entity = registry.entities[index];
            // A play on a loaded mesh that waits for the entity's first frame is posed from its start time then, so its
            // steps count already. One made while the mesh loads has no keys to count yet.
            if ((!state.playing && !state.pending) || entity.mesh.index >= animation.meshes.size())
                continue;
            const AnimationKeys &keys = animation.meshes[entity.mesh.index].keys;
            if (static_cast<size_t>(state.rootNode) >= keys.nodes.size())
                continue;
            const AnimationPoseInput input{.tracks = state.tracks.data(),
                                           .trackCount = static_cast<uint32_t>(state.tracks.size()),
                                           .layers = state.layers.empty() ? nullptr : state.layers.data(),
                                           .rootNode = state.rootNode,
                                           .rootUp = getRootUp(keys, state)};
            const RootMove step = getRootMotionStep(keys, input, from, to);
            if (step.translation == glm::dvec3(0.0) && step.turn == 0.0)
                continue;
            const int32_t parent = keys.nodes[state.rootNode].parent;
            const glm::dmat4 parentWorld = parent >= 0 ? glm::dmat4(getNodeWorld(keys, input, static_cast<uint32_t>(parent), to)) : glm::dmat4(1.0);
            // About the mesh's origin, which is where the entity turns, and not the parent's. A mirror turns the other way.
            const glm::dvec3 parentPosition = glm::dvec3(parentWorld[3]);
            const double turn = glm::determinant(glm::dmat3(parentWorld)) < 0.0 ? -step.turn : step.turn;
            const glm::dvec3 move = glm::dmat3(parentWorld) * step.translation + parentPosition - turnAbout(glm::dvec3(0.0, 1.0, 0.0), turn, parentPosition);
            const Transform &transform = entity.transform;
            const glm::dvec3 up = glm::dquat(transform.rotation) * glm::dvec3(0.0, 1.0, 0.0);
            state.rootMotion += state.rootTurn * (glm::dmat3(transform.toMatrix()) * move);
            state.rootTurn = glm::normalize(state.rootTurn * glm::angleAxis(transform.scale.x * transform.scale.z < 0.0f ? -turn : turn, up));
        }
        animation.rootMotionEntities.resize(kept);
    }
}
