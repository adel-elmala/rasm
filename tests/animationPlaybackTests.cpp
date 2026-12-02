#include "doctest/doctest.h"
#include "renderer/animationPlayback.h"

#include "glm/gtc/quaternion.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

using namespace rasm;

namespace
{
    AnimationTrack makeTrack(AnimationLoop loop, float duration, float speed = 1.0f, double startTime = 0.0, float clipTime = 0.0f)
    {
        return {.play = {.startTime = startTime, .clipTime = clipTime, .speed = speed, .loop = loop}, .duration = duration, .weightFrom = 1.0f, .weightTo = 1.0f};
    }

    glm::vec4 rotationAbout(glm::vec3 axis, float degrees)
    {
        const glm::quat q = glm::angleAxis(glm::radians(degrees), glm::normalize(axis));
        return glm::vec4(q.x, q.y, q.z, q.w);
    }

    float angleBetween(glm::vec4 a, glm::vec4 b)
    {
        return glm::degrees(2.0f * std::acos(std::fmin(1.0f, std::fabs(glm::dot(glm::normalize(a), glm::normalize(b))))));
    }

    std::vector<AnimationEventHit> collect(const AnimationTrack &track, const AnimationEvent *events, uint32_t count, double from, double to)
    {
        std::vector<AnimationEventHit> hits;
        collectTrackEvents(track, AnimationLayerState{}, 0, events, count, from, to, EntityHandle{.index = 3, .generation = 1}, hits);
        std::sort(hits.begin(), hits.end(), isEarlierHit);
        return hits;
    }
}

TEST_CASE("one track of weight 1 gives its sample to the bit, also when its rotation is turned to the other hemisphere")
{
    const NodePose sample = {.translation = glm::vec3(0.1f, -3.7f, 1e-3f), .rotation = rotationAbout(glm::vec3(1, 2, 3), 77.0f), .scale = glm::vec3(0.3f, 1.0f, 2.5f)};
    const glm::vec4 below = -rotationAbout(glm::vec3(1, 2, 3), 60.0f);
    LayerSum sum;
    addToLayer(sum, sample, 1.0f, below);
    NodePose pose = {.translation = glm::vec3(9.0f), .rotation = below, .scale = glm::vec3(4.0f)};
    applyLayer(pose, sum, 1.0f, AnimationBlend::OVERRIDE);
    for (int i = 0; i < 3; ++i)
    {
        CHECK(std::bit_cast<uint32_t>(pose.translation[i]) == std::bit_cast<uint32_t>(sample.translation[i]));
        CHECK(std::bit_cast<uint32_t>(pose.scale[i]) == std::bit_cast<uint32_t>(sample.scale[i]));
    }
    // -q turns as q does, and T·R·S is quadratic in q: the matrix is the same to the bit.
    for (int i = 0; i < 4; ++i)
        CHECK(std::bit_cast<uint32_t>(std::fabs(pose.rotation[i])) == std::bit_cast<uint32_t>(std::fabs(sample.rotation[i])));
}

TEST_CASE("a blend of two rotations near each other never goes the long way round")
{
    // The same turn written with opposite signs: a plain mean would be near 0 and turn anywhere.
    const glm::vec4 a = rotationAbout(glm::vec3(0, 1, 0), 10.0f);
    const glm::vec4 b = -rotationAbout(glm::vec3(0, 1, 0), 30.0f);
    LayerSum sum;
    addToLayer(sum, {.rotation = a}, 0.5f, a);
    addToLayer(sum, {.rotation = b}, 0.5f, a);
    NodePose pose;
    applyLayer(pose, sum, 1.0f, AnimationBlend::OVERRIDE);
    CHECK(angleBetween(pose.rotation, rotationAbout(glm::vec3(0, 1, 0), 20.0f)) < 0.01f);

    // Laying a layer half over a pose: the turn goes the short way from the pose below.
    NodePose below = {.rotation = rotationAbout(glm::vec3(0, 0, 1), 170.0f)};
    LayerSum layer;
    addToLayer(layer, {.rotation = -rotationAbout(glm::vec3(0, 0, 1), -170.0f)}, 1.0f, below.rotation);
    applyLayer(below, layer, 0.5f, AnimationBlend::OVERRIDE);
    CHECK(angleBetween(below.rotation, rotationAbout(glm::vec3(0, 0, 1), 180.0f)) < 0.01f);
}

TEST_CASE("a cross-fade keeps the weights' sum at 1, and a layer fading in from nothing shows the pose below")
{
    AnimationTrack walk = makeTrack(AnimationLoop::REPEAT, 1.0f);
    AnimationTrack run = makeTrack(AnimationLoop::REPEAT, 0.8f);
    walk.weightTo = 0.0f;
    walk.fadeStart = 2.0;
    walk.fadeEnd = 2.5;
    run.weightFrom = 0.0f;
    run.fadeStart = 2.0;
    run.fadeEnd = 2.5;
    for (double clock = 1.9; clock < 2.6; clock += 0.05)
        CHECK(getTrackWeight(walk, clock) + getTrackWeight(run, clock) == doctest::Approx(1.0f));
    CHECK(getTrackWeight(run, 2.25) == doctest::Approx(0.5f));

    // One track at weight 0.25 covers a quarter of the rest pose.
    LayerSum sum;
    addToLayer(sum, {.translation = glm::vec3(4.0f, 0.0f, 0.0f)}, 0.25f, glm::vec4(0, 0, 0, 1));
    NodePose pose;
    applyLayer(pose, sum, 1.0f, AnimationBlend::OVERRIDE);
    CHECK(pose.translation.x == doctest::Approx(1.0f));
}

TEST_CASE("loop modes: repeat wraps, clamp holds, ping-pong comes back, and negative speeds run them backwards")
{
    const AnimationTrack repeat = makeTrack(AnimationLoop::REPEAT, 2.0f);
    CHECK(getTrackClipTime(repeat, 5.5) == doctest::Approx(1.5f));
    const AnimationTrack backwards = makeTrack(AnimationLoop::REPEAT, 2.0f, -1.0f);
    CHECK(getTrackClipTime(backwards, 0.5) == doctest::Approx(1.5f));
    const AnimationTrack clamp = makeTrack(AnimationLoop::CLAMP, 2.0f);
    CHECK(getTrackClipTime(clamp, 9.0) == 2.0f);
    CHECK(getTrackEndClock(clamp) == std::numeric_limits<double>::infinity());
    const AnimationTrack pingPong = makeTrack(AnimationLoop::PING_PONG, 2.0f);
    CHECK(getTrackClipTime(pingPong, 1.5) == doctest::Approx(1.5f));
    CHECK(getTrackClipTime(pingPong, 2.5) == doctest::Approx(1.5f));
    CHECK(getTrackClipTime(pingPong, 4.25) == doctest::Approx(0.25f));
    const AnimationTrack pingPongBack = makeTrack(AnimationLoop::PING_PONG, 2.0f, -1.0f);
    CHECK(getTrackClipTime(pingPongBack, 0.5) == doctest::Approx(0.5f));
}

TEST_CASE("a ONCE track fades out over its fade time to 0 at its end, and ends there")
{
    AnimationTrack once = makeTrack(AnimationLoop::ONCE, 2.0f, 2.0f, 10.0, 0.5f);
    once.play.fadeTime = 0.25f;
    CHECK(getTrackEndClock(once) == doctest::Approx(10.75));
    CHECK(getTrackWeight(once, 10.4) == 1.0f);
    CHECK(getTrackWeight(once, 10.625) == doctest::Approx(0.5f));
    CHECK(getTrackWeight(once, 10.75) == 0.0f);
    CHECK(getTrackDeadline(once) == doctest::Approx(10.75));
    CHECK(getTrackClipTime(once, 20.0) == 2.0f);

    once.play.speed = -1.0f;
    once.play.fadeTime = 0.0f;
    CHECK(getTrackEndClock(once) == doctest::Approx(10.5));
    CHECK(getTrackWeight(once, 10.49) == 1.0f);
    CHECK(getTrackWeight(once, 10.5) == 0.0f);

    // A track the application set to 0 stays; one a cross-fade faded out ends.
    AnimationTrack quiet = makeTrack(AnimationLoop::REPEAT, 1.0f);
    quiet.weightTo = 0.0f;
    quiet.fadeEnd = 3.0;
    CHECK(getTrackDeadline(quiet) == std::numeric_limits<double>::infinity());
    quiet.fadingOut = true;
    CHECK(getTrackDeadline(quiet) == 3.0);
}

TEST_CASE("a new speed goes on from the same clip time")
{
    for (AnimationLoop loop : {AnimationLoop::REPEAT, AnimationLoop::CLAMP, AnimationLoop::PING_PONG})
    {
        AnimationTrack track = makeTrack(loop, 1.5f, 1.3f, 2.0, 0.2f);
        const double now = 7.77;
        const float before = getTrackClipTime(track, now);
        rephaseTrack(track, now);
        CHECK(getTrackClipTime(track, now) == doctest::Approx(before).epsilon(1e-5));
        track.play.speed = -0.5f;
        CHECK(getTrackClipTime(track, now) == doctest::Approx(before).epsilon(1e-5));
        CHECK(track.play.clipTime <= 3.0f);
    }
}

TEST_CASE("an additive clip adds its change from its first key")
{
    const NodePose first = {.translation = glm::vec3(1, 0, 0), .rotation = rotationAbout(glm::vec3(0, 1, 0), 20.0f), .scale = glm::vec3(2.0f)};
    const NodePose now = {.translation = glm::vec3(1, 1, 0), .rotation = rotationAbout(glm::vec3(0, 1, 0), 50.0f), .scale = glm::vec3(3.0f)};
    const NodePose delta = getAdditiveDelta(now, first);
    CHECK(angleBetween(delta.rotation, rotationAbout(glm::vec3(0, 1, 0), 30.0f)) < 0.01f);
    CHECK(delta.scale.x == doctest::Approx(1.5f));

    // Added to the clip's own first pose at weight 1, it gives the clip's pose; at its first key it adds nothing.
    LayerSum sum;
    addToLayer(sum, delta, 1.0f, glm::vec4(0, 0, 0, 1));
    NodePose pose = first;
    applyLayer(pose, sum, 1.0f, AnimationBlend::ADDITIVE);
    CHECK(glm::length(pose.translation - now.translation) < 1e-6f);
    CHECK(angleBetween(pose.rotation, now.rotation) < 0.01f);
    CHECK(pose.scale.x == doctest::Approx(3.0f));
    const NodePose none = getAdditiveDelta(first, first);
    CHECK(glm::length(none.translation) == 0.0f);
    CHECK(angleBetween(none.rotation, glm::vec4(0, 0, 0, 1)) < 0.01f);
}

TEST_CASE("events: each fires once as the clock passes it, across wraps, backwards and on both ways of a ping-pong")
{
    const AnimationEvent events[] = {{.time = 0.25f, .id = 1}, {.time = 0.75f, .id = 2}};
    const AnimationTrack walk = makeTrack(AnimationLoop::REPEAT, 1.0f);
    // Steps of a frame from 0 to 2.5 s: 5 hits, each once, in clock order.
    std::vector<AnimationEventHit> all;
    for (int frame = 0; frame < 150; ++frame)
    {
        const std::vector<AnimationEventHit> hits = collect(walk, events, 2, frame / 60.0, (frame + 1) / 60.0);
        all.insert(all.end(), hits.begin(), hits.end());
    }
    REQUIRE(all.size() == 5);
    CHECK(all[0].id == 1);
    CHECK(all[0].clock == doctest::Approx(0.25));
    CHECK(all[2].clock == doctest::Approx(1.25));
    CHECK(all[4].clock == doctest::Approx(2.25));
    CHECK(all[0].entity.index == 3);

    // An event exactly at a step's end fires in the next step.
    CHECK(collect(walk, events, 2, 0.0, 0.25).empty());
    CHECK(collect(walk, events, 2, 0.25, 0.3).size() == 1);

    const AnimationTrack back = makeTrack(AnimationLoop::REPEAT, 1.0f, -1.0f);
    const std::vector<AnimationEventHit> backHits = collect(back, events, 2, 0.0, 1.0);
    REQUIRE(backHits.size() == 2);
    CHECK(backHits[0].id == 2);
    CHECK(backHits[0].clock == doctest::Approx(0.25));

    const AnimationTrack pingPong = makeTrack(AnimationLoop::PING_PONG, 1.0f);
    CHECK(collect(pingPong, events, 1, 0.0, 2.0).size() == 2);

    const AnimationTrack clamp = makeTrack(AnimationLoop::CLAMP, 1.0f);
    CHECK(collect(clamp, events, 2, 0.0, 100.0).size() == 2);

    // A jump of the clock fires the last MAX_EVENT_LOOPS_PER_STEP loops only.
    CHECK(collect(walk, events, 2, 0.0, 1000.0).size() == 2 * MAX_EVENT_LOOPS_PER_STEP);

    // A track faded out fires nothing.
    AnimationTrack faded = walk;
    faded.weightFrom = 0.0f;
    faded.weightTo = 0.0f;
    CHECK(collect(faded, events, 2, 0.0, 2.0).empty());
}

TEST_CASE("events come by entity, then layer, then clock")
{
    std::vector<AnimationEventHit> hits = {{.entity = {.index = 2}, .layer = 1, .clock = 0.1},
                                           {.entity = {.index = 2}, .layer = 0, .clock = 0.3},
                                           {.entity = {.index = 1}, .layer = 3, .clock = 0.2},
                                           {.entity = {.index = 2}, .layer = 0, .clock = 0.2}};
    std::sort(hits.begin(), hits.end(), isEarlierHit);
    CHECK(hits[0].entity.index == 1);
    CHECK(hits[1].clock == 0.2);
    CHECK(hits[2].clock == 0.3);
    CHECK(hits[3].layer == 1);
}

TEST_CASE("an event at the end of a ONCE track, or at the start of a fade in, still fires")
{
    const AnimationEvent end[] = {{.time = 1.0f, .id = 9}};
    const AnimationTrack once = makeTrack(AnimationLoop::ONCE, 1.0f);
    const std::vector<AnimationEventHit> hits = collect(once, end, 1, 0.5, 1.5);
    REQUIRE(hits.size() == 1);
    CHECK(hits[0].weight == 1.0f);

    const AnimationEvent start[] = {{.time = 0.0f, .id = 1}};
    AnimationTrack fading = makeTrack(AnimationLoop::REPEAT, 1.0f, 1.0f, 2.0);
    fading.weightFrom = 0.0f;
    fading.fadeStart = 2.0;
    fading.fadeEnd = 2.5;
    const std::vector<AnimationEventHit> first = collect(fading, start, 1, 2.0, 2.1);
    REQUIRE(first.size() == 1);
    CHECK(first[0].weight > 0.0f);
}

TEST_CASE("a new speed before a track's start keeps the start")
{
    AnimationTrack later = makeTrack(AnimationLoop::CLAMP, 2.0f, 1.0f, 10.0);
    rephaseTrack(later, 5.0);
    later.play.speed = 2.0f;
    CHECK(later.play.startTime == 10.0);
    CHECK(getTrackClipTime(later, 9.0) == 0.0f);
    CHECK(getTrackClipTime(later, 10.5) == doctest::Approx(1.0f));
}
