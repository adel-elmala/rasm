#include "renderer/animationPose.h"
#include "rasm/renderer.h"
#include "renderer/animation.h"
#include "renderer/gpuScene.h"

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

        // The root's translation at a track's clip position before it wraps: a repeating clip adds a loop's travel
        // (the last key minus the first) per wrap, a ping-pong comes back, the others hold their ends.
        glm::dvec3 getRootPosition(const AnimationSampler &sampler, const AnimationTrack &track, double clock)
        {
            clock = std::max(clock, track.play.startTime);
            const double position = getTrackPosition(track, clock);
            const double d = std::max(track.duration, 0.0f);
            const glm::dvec3 first = glm::dvec3(glm::vec3(sampleKeys(sampler, 0.0f, false)));
            if (d <= 0.0)
                return first;
            if (track.play.loop == AnimationLoop::REPEAT)
            {
                const double loops = std::floor(position / d);
                const glm::dvec3 last = glm::dvec3(glm::vec3(sampleKeys(sampler, static_cast<float>(d), false)));
                const auto time = static_cast<float>(position - loops * d);
                return glm::dvec3(glm::vec3(sampleKeys(sampler, time, false))) + loops * (last - first);
            }
            return glm::dvec3(glm::vec3(sampleKeys(sampler, getTrackClipTime(track, clock), false)));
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

    // How far the root moved, in its parent's space, while the clock went from `from` to `to`: each track's travel along
    // its clip, blended layer over layer by the weights at the middle of the step as the pose is.
    glm::dvec3 getRootMotionStep(const AnimationKeys &keys, const AnimationPoseInput &input, double from, double to)
    {
        glm::dvec3 motion(0.0);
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
            glm::dvec3 sum(0.0);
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
                if (channels[0] >= 0)
                {
                    const AnimationSampler &sampler = keys.samplers[channels[0]];
                    sum += static_cast<double>(weight) * (getRootPosition(sampler, track, to) - getRootPosition(sampler, track, from));
                }
                sumWeight += weight;
            }
            const double cover = std::min(sumWeight, 1.0) * getLayerWeight(layerState, middle);
            if (sumWeight <= 0.0 || cover <= 0.0)
                continue;
            const glm::dvec3 average = sum / sumWeight;
            if (layerState.desc.blend == AnimationBlend::ADDITIVE)
                motion += cover * average;
            else
                motion = cover >= 1.0 ? average : glm::mix(motion, average, cover);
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
        }
        const glm::mat4 nodeWorld = getNodeWorld(animation.meshes[mesh.index].keys, input, node, animation.clock);
        world = registry.entities[entity.index].transform.toMatrix() * glm::dmat4(nodeWorld);
        return true;
    }

    // The entity's pose keeps the node's translation at each track's first key, and takeRootMotion gives the travel.
    void Renderer::setRootMotion(EntityHandle entity, int32_t node)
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
        if (state.rootNode == node)
            return;
        state.rootNode = node;
        state.rootMotion = glm::dvec3(0.0);
        if (node >= 0)
        {
            const auto place = std::lower_bound(animation.rootMotionEntities.begin(), animation.rootMotionEntities.end(), static_cast<uint32_t>(entity.index));
            if (place == animation.rootMotionEntities.end() || *place != entity.index)
                animation.rootMotionEntities.insert(place, static_cast<uint32_t>(entity.index));
        }
        // The root jumps to its first key, or back to its clip's travel.
        applyAnimationChange(entity, true);
    }

    glm::dvec3 Renderer::takeRootMotion(EntityHandle entity)
    {
        if (!isLive(entity))
        {
            spdlog::error("takeRootMotion: invalid entity handle.");
            return glm::dvec3(0.0);
        }
        if (entity.index >= gpuAnimation->entityStates.size())
            return glm::dvec3(0.0);
        EntityAnimation &state = gpuAnimation->entityStates[entity.index];
        const glm::dvec3 motion = state.rootMotion;
        state.rootMotion = glm::dvec3(0.0);
        return motion;
    }

    // Each step of the clock adds the root's travel, turned into world space by its parent nodes now and the entity's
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
            if (!state.playing || entity.mesh.index >= animation.meshes.size())
                continue;
            const AnimationKeys &keys = animation.meshes[entity.mesh.index].keys;
            if (static_cast<size_t>(state.rootNode) >= keys.nodes.size())
                continue;
            const AnimationPoseInput input{.tracks = state.tracks.data(),
                                           .trackCount = static_cast<uint32_t>(state.tracks.size()),
                                           .layers = state.layers.empty() ? nullptr : state.layers.data(),
                                           .rootNode = state.rootNode};
            const glm::dvec3 step = getRootMotionStep(keys, input, from, to);
            if (step == glm::dvec3(0.0))
                continue;
            const int32_t parent = keys.nodes[state.rootNode].parent;
            const glm::dmat3 parentWorld = parent >= 0 ? glm::dmat3(glm::mat3(getNodeWorld(keys, input, static_cast<uint32_t>(parent), to))) : glm::dmat3(1.0);
            state.rootMotion += glm::dmat3(entity.transform.toMatrix()) * (parentWorld * step);
        }
        animation.rootMotionEntities.resize(kept);
    }
}
