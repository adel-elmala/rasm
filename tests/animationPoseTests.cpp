#include "doctest/doctest.h"
#include "renderer/animationPose.h"

#include "glm/gtc/quaternion.hpp"

#include <cmath>
#include <cstdint>
#include <vector>

using namespace rasm;

namespace
{
    constexpr float WALK_SPEED = 2.0f; // metres per second of the walking clip's root

    AnimationTrack makeTrack(uint32_t clip, AnimationLoop loop, float duration, float weight = 1.0f, uint32_t layer = 0)
    {
        return {.play = {.clip = clip, .loop = loop, .layer = layer}, .duration = duration, .weightFrom = weight, .weightTo = weight};
    }

    AnimationSampler makeLinear(std::vector<float> times, std::vector<glm::vec4> values)
    {
        return {.interpolation = AnimationInterpolation::LINEAR, .times = std::move(times), .values = std::move(values)};
    }

    glm::vec4 rotationAbout(glm::vec3 axis, float degrees)
    {
        const glm::quat q = glm::angleAxis(glm::radians(degrees), glm::normalize(axis));
        return glm::vec4(q.x, q.y, q.z, q.w);
    }

    // A root at the origin with a child 1 m above it. Clip 0 (walk, 1 s): the root goes WALK_SPEED m along +Z and
    // bobs 0.1 m up at the middle; the child turns 90 degrees about Y. Clip 1 (idle, 1 s): the root stays at 0.5 m
    // height. Clip 2 (1 s) moves only the child, 1 m along +X.
    AnimationRaw makeAnimation()
    {
        AnimationRaw raw;
        raw.nodes.push_back({.parent = -1});
        raw.nodes.push_back({.parent = 0, .rest = glm::mat4(1.0f), .translation = glm::vec3(0.0f, 1.0f, 0.0f)});
        raw.nodes[1].rest[3] = glm::vec4(0.0f, 1.0f, 0.0f, 1.0f);
        AnimationClipRaw walk;
        walk.info = {.name = "walk", .duration = 1.0f};
        walk.samplers.push_back(makeLinear({0.0f, 0.5f, 1.0f}, {glm::vec4(0.0f), glm::vec4(0.0f, 0.1f, 0.5f * WALK_SPEED, 0.0f), glm::vec4(0.0f, 0.0f, WALK_SPEED, 0.0f)}));
        walk.samplers.push_back(makeLinear({0.0f, 1.0f}, {rotationAbout({0, 1, 0}, 0.0f), rotationAbout({0, 1, 0}, 90.0f)}));
        walk.channels.push_back({.node = 0, .path = AnimationPath::TRANSLATION, .sampler = 0});
        walk.channels.push_back({.node = 1, .path = AnimationPath::ROTATION, .sampler = 1});
        AnimationClipRaw idle;
        idle.info = {.name = "idle", .duration = 1.0f};
        idle.samplers.push_back(makeLinear({0.0f, 1.0f}, {glm::vec4(0.0f, 0.5f, 0.0f, 0.0f), glm::vec4(0.0f, 0.5f, 0.0f, 0.0f)}));
        idle.channels.push_back({.node = 0, .path = AnimationPath::TRANSLATION, .sampler = 0});
        AnimationClipRaw slide;
        slide.info = {.name = "slide", .duration = 1.0f};
        slide.samplers.push_back(makeLinear({0.0f, 1.0f}, {glm::vec4(0.0f, 1.0f, 0.0f, 0.0f), glm::vec4(1.0f, 1.0f, 0.0f, 0.0f)}));
        slide.channels.push_back({.node = 1, .path = AnimationPath::TRANSLATION, .sampler = 0});
        raw.clips = {walk, idle, slide};
        return raw;
    }

    AnimationPoseInput makeInput(const std::vector<AnimationTrack> &tracks, int32_t rootNode = -1, const AnimationLayerState *layers = nullptr)
    {
        return {.tracks = tracks.data(), .trackCount = static_cast<uint32_t>(tracks.size()), .layers = layers, .rootNode = rootNode};
    }

    bool near(const glm::dvec3 &a, const glm::dvec3 &b, double tolerance = 1e-5)
    {
        return glm::length(a - b) <= tolerance;
    }
}

TEST_CASE("buildChannelTable: a row per clip, ALL_ANIMATION_CLIPS's with the later clip winning, and the rest pose's")
{
    const AnimationRaw raw = makeAnimation();
    const AnimationKeys keys = buildAnimationKeys(raw);
    CHECK(keys.clipCount == 3);
    CHECK(keys.channelRow == 6);
    CHECK(keys.samplers.size() == 4);
    CHECK(keys.channels.size() == 5 * 6);
    CHECK(keys.channels[0] == 0);      // walk: the root's translation
    CHECK(keys.channels[4] == 1);      // walk: the child's rotation
    CHECK(keys.channels[6] == 2);      // idle: the root's translation, its sampler after walk's two
    CHECK(keys.channels[12 + 3] == 3); // slide: the child's translation
    CHECK(keys.channels[18] == 2);     // every clip: idle's root, the later one
    CHECK(keys.channels[18 + 3] == 3);
    for (uint32_t i = 0; i < 6; ++i)
        CHECK(keys.channels[24 + i] == -1); // the rest pose
}

TEST_CASE("sampleKeys follows glTF's rules: ends held, LINEAR, STEP, slerp")
{
    const AnimationSampler linear = makeLinear({1.0f, 2.0f}, {glm::vec4(0.0f), glm::vec4(4.0f, 0.0f, 0.0f, 0.0f)});
    CHECK(sampleKeys(linear, 0.0f, false).x == 0.0f);
    CHECK(sampleKeys(linear, 1.25f, false).x == doctest::Approx(1.0f));
    CHECK(sampleKeys(linear, 3.0f, false).x == 4.0f);
    AnimationSampler step = linear;
    step.interpolation = AnimationInterpolation::STEP;
    CHECK(sampleKeys(step, 1.9f, false).x == 0.0f);
    const AnimationSampler turn = makeLinear({0.0f, 1.0f}, {rotationAbout({0, 0, 1}, 0.0f), rotationAbout({0, 0, 1}, 90.0f)});
    const glm::vec4 half = sampleKeys(turn, 0.5f, true);
    CHECK(glm::length(half) == doctest::Approx(1.0f));
    CHECK(glm::dot(half, rotationAbout({0, 0, 1}, 45.0f)) == doctest::Approx(1.0f));
}

TEST_CASE("getNodeWorld: the parents' locals times the node's, a node no track moves at its rest matrix")
{
    const AnimationKeys keys = buildAnimationKeys(makeAnimation());
    const std::vector<AnimationTrack> walk = {makeTrack(0, AnimationLoop::REPEAT, 1.0f)};
    const glm::mat4 child = getNodeWorld(keys, makeInput(walk), 1, 0.5);
    CHECK(near(glm::dvec3(child[3]), glm::dvec3(0.0, 1.1, 1.0)));
    // The child turned 45 degrees about Y: its X axis points between +X and -Z.
    CHECK(near(glm::dvec3(child[0]), glm::dvec3(std::sqrt(0.5), 0.0, -std::sqrt(0.5))));

    const glm::mat4 rest = getNodeWorld(keys, makeInput({}), 1, 0.5);
    CHECK(near(glm::dvec3(rest[3]), glm::dvec3(0.0, 1.0, 0.0)));
    // Clip 2 moves only the child: the root stays at rest.
    const std::vector<AnimationTrack> slide = {makeTrack(2, AnimationLoop::REPEAT, 1.0f)};
    CHECK(near(glm::dvec3(getNodeWorld(keys, makeInput(slide), 1, 0.25)[3]), glm::dvec3(0.25, 1.0, 0.0)));
}

TEST_CASE("getNodeLocal blends tracks by weight, and a root motion node keeps each track's first key")
{
    const AnimationKeys keys = buildAnimationKeys(makeAnimation());
    const std::vector<AnimationTrack> mixed = {makeTrack(0, AnimationLoop::REPEAT, 1.0f, 0.5f), makeTrack(1, AnimationLoop::REPEAT, 1.0f, 0.5f)};
    // Walk at 0.25 s is at (0, 0.05, 0.5), idle at (0, 0.5, 0).
    CHECK(near(glm::dvec3(getNodeLocal(keys, makeInput(mixed), 0, 0.25)[3]), glm::dvec3(0.0, 0.275, 0.25)));
    // With root motion: walk's first key (0, 0, 0) and idle's (0, 0.5, 0).
    CHECK(near(glm::dvec3(getNodeLocal(keys, makeInput(mixed, 0), 0, 0.25)[3]), glm::dvec3(0.0, 0.25, 0.0)));
    // Only the root's translation: the child still turns.
    const std::vector<AnimationTrack> walk = {makeTrack(0, AnimationLoop::REPEAT, 1.0f)};
    const glm::mat4 child = getNodeWorld(keys, makeInput(walk, 0), 1, 1.0 / 3.0);
    CHECK(near(glm::dvec3(child[3]), glm::dvec3(0.0, 1.0, 0.0)));
    CHECK(near(glm::dvec3(child[0]), glm::dvec3(std::sqrt(0.75), 0.0, -0.5), 1e-4));
}

TEST_CASE("getRootMotionStep: the root's travel across wraps, ping-pong and clamp, blended by the tracks' weights")
{
    const AnimationKeys keys = buildAnimationKeys(makeAnimation());
    const std::vector<AnimationTrack> repeat = {makeTrack(0, AnimationLoop::REPEAT, 1.0f)};
    // 2.5 loops: 5 m; the bob is where it was (0.05 m at 0.25 s and at 2.75 s).
    CHECK(near(getRootMotionStep(keys, makeInput(repeat, 0), 0.25, 2.75), glm::dvec3(0.0, 0.0, 2.5 * WALK_SPEED)));
    // A step across one wrap.
    CHECK(near(getRootMotionStep(keys, makeInput(repeat, 0), 0.9, 1.1), glm::dvec3(0.0, 0.0, 0.2 * WALK_SPEED), 1e-4));
    // Backwards undoes it.
    CHECK(near(getRootMotionStep(keys, makeInput(repeat, 0), 1.1, 0.9), glm::dvec3(0.0, 0.0, -0.2 * WALK_SPEED), 1e-4));
    // No root node, or the same clock: nothing.
    CHECK(getRootMotionStep(keys, makeInput(repeat), 0.0, 1.0) == glm::dvec3(0.0));
    CHECK(getRootMotionStep(keys, makeInput(repeat, 0), 1.0, 1.0) == glm::dvec3(0.0));

    const std::vector<AnimationTrack> pingPong = {makeTrack(0, AnimationLoop::PING_PONG, 1.0f)};
    CHECK(near(getRootMotionStep(keys, makeInput(pingPong, 0), 0.5, 1.5), glm::dvec3(0.0)));
    const std::vector<AnimationTrack> clamp = {makeTrack(0, AnimationLoop::CLAMP, 1.0f)};
    CHECK(near(getRootMotionStep(keys, makeInput(clamp, 0), 0.0, 3.0), glm::dvec3(0.0, 0.0, WALK_SPEED)));

    // Walk at 0.25 and idle at 0.75: a quarter of walk's travel.
    const std::vector<AnimationTrack> mixed = {makeTrack(0, AnimationLoop::REPEAT, 1.0f, 0.25f), makeTrack(1, AnimationLoop::REPEAT, 1.0f, 0.75f)};
    CHECK(near(getRootMotionStep(keys, makeInput(mixed, 0), 0.0, 2.0), glm::dvec3(0.0, 0.0, 0.25 * 2.0 * WALK_SPEED)));
    // A clip with no channel on the root leaves it to the layer below, as the pose does: walk at 0.5 covers half the rest.
    const std::vector<AnimationTrack> slide = {makeTrack(0, AnimationLoop::REPEAT, 1.0f, 0.5f), makeTrack(2, AnimationLoop::REPEAT, 1.0f, 0.5f)};
    CHECK(near(getRootMotionStep(keys, makeInput(slide, 0), 0.0, 1.0), glm::dvec3(0.0, 0.0, 0.5 * WALK_SPEED)));
}

TEST_CASE("getRootMotionStep follows layers: override by cover, additive adds, a mask that leaves the root out")
{
    const AnimationKeys keys = buildAnimationKeys(makeAnimation());
    std::vector<AnimationLayerState> layers(MAX_ANIMATION_LAYERS);
    const std::vector<AnimationTrack> twoLayers = {makeTrack(1, AnimationLoop::REPEAT, 1.0f), makeTrack(0, AnimationLoop::REPEAT, 1.0f, 1.0f, 1)};
    layers[1].desc.weight = 0.5f;
    layers[1].weightFrom = 0.5f;
    CHECK(near(getRootMotionStep(keys, makeInput(twoLayers, 0, layers.data()), 0.0, 1.0), glm::dvec3(0.0, 0.0, 0.5 * WALK_SPEED)));
    layers[1].desc.blend = AnimationBlend::ADDITIVE;
    CHECK(near(getRootMotionStep(keys, makeInput(twoLayers, 0, layers.data()), 0.0, 1.0), glm::dvec3(0.0, 0.0, 0.5 * WALK_SPEED)));
    // Masked at the child: layer 1 does not hold the root.
    layers[1].desc.blend = AnimationBlend::OVERRIDE;
    layers[1].desc.maskNode = 1;
    CHECK(near(getRootMotionStep(keys, makeInput(twoLayers, 0, layers.data()), 0.0, 1.0), glm::dvec3(0.0)));
}

TEST_CASE("getRootMotionStep weighs a step by its middle, and a track whose clip the mesh lacks is left out")
{
    const AnimationKeys keys = buildAnimationKeys(makeAnimation());
    // A ONCE walk that ends at 1 s inside a step from 0.98 s to 1.01 s still gives its last 0.02 s of travel (the bob
    // comes down 4 mm too).
    const std::vector<AnimationTrack> once = {makeTrack(0, AnimationLoop::ONCE, 1.0f)};
    CHECK(near(getRootMotionStep(keys, makeInput(once, 0), 0.98, 1.01), glm::dvec3(0.0, -0.004, 0.02 * WALK_SPEED), 1e-4));
    // Clip 7 of a mesh with 3 (a play made while the mesh loaded): no sample, no travel.
    const std::vector<AnimationTrack> missing = {makeTrack(7, AnimationLoop::REPEAT, 1.0f)};
    CHECK(getRootMotionStep(keys, makeInput(missing, 0), 0.0, 1.0) == glm::dvec3(0.0));
    CHECK(near(glm::dvec3(getNodeWorld(keys, makeInput(missing), 1, 0.5)[3]), glm::dvec3(0.0, 1.0, 0.0)));
}
