#include "renderer/particleRules.h"

#include "doctest/doctest.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace
{
    rasm::ParticleEmitterDesc makeRate(float rate)
    {
        rasm::ParticleEmitterDesc desc;
        desc.rate = rate;
        return desc;
    }

    // Steps of dt from 0 to end: the particles they spawn and their birth times on the emitter's clock.
    void spawnOver(const rasm::ParticleEmitterDesc &desc, double end, double dt, std::vector<double> &births)
    {
        rasm::ParticleSpawnState state;
        double from = 0.0;
        while (from < end - 1e-12)
        {
            const double to = std::min(from + dt, end);
            const rasm::ParticleSpawnStep step = rasm::stepParticleSpawns(desc, state, from, to);
            for (uint32_t i = 0; i < step.rateCount; ++i)
                births.push_back(to - (step.rateAge - i * step.rateSpacing));
            from = to;
        }
    }

    uint64_t countSpawned(const rasm::ParticleEmitterDesc &desc, double end, double dt)
    {
        rasm::ParticleSpawnState state;
        uint64_t total = 0;
        for (double from = 0.0; from < end - 1e-12; from += dt)
            total += rasm::stepParticleSpawns(desc, state, from, std::min(from + dt, end)).total;
        return total;
    }
}

TEST_CASE("an emitter's ring is a whole number of groups")
{
    CHECK(rasm::getParticleRing(1) == rasm::PARTICLE_GROUP_SIZE);
    CHECK(rasm::getParticleRing(rasm::PARTICLE_GROUP_SIZE) == rasm::PARTICLE_GROUP_SIZE);
    CHECK(rasm::getParticleRing(rasm::PARTICLE_GROUP_SIZE + 1) == 2 * rasm::PARTICLE_GROUP_SIZE);
}

TEST_CASE("the rate spawns the same particles whatever the frame times")
{
    const rasm::ParticleEmitterDesc desc = makeRate(37.0f);
    // 37 per second over 2 s, in any steps (away from a birth: one exactly at a step end may round to either side).
    CHECK(countSpawned(desc, 2.01, 1.0 / 60.0) == 74);
    CHECK(countSpawned(desc, 2.01, 1.0 / 144.0) == 74);
    CHECK(countSpawned(desc, 2.01, 0.3) == 74);

    // Each particle is born at n / rate, so the births are evenly spaced, also across steps.
    std::vector<double> births;
    spawnOver(desc, 1.01, 1.0 / 60.0, births);
    REQUIRE(births.size() == 37);
    for (size_t i = 0; i < births.size(); ++i)
        CHECK(births[i] == doctest::Approx(static_cast<double>(i + 1) / 37.0).epsilon(1e-9));
}

TEST_CASE("a step's rate particles are spaced by 1 / rate, the first one the oldest")
{
    rasm::ParticleSpawnState state;
    const rasm::ParticleEmitterDesc desc = makeRate(100.0f);
    const rasm::ParticleSpawnStep step = rasm::stepParticleSpawns(desc, state, 0.0, 0.1);
    CHECK(step.rateCount == 10);
    CHECK(step.rateSpacing == doctest::Approx(0.01));
    CHECK(step.rateAge == doctest::Approx(0.09));
    CHECK(step.rateAge - 9 * step.rateSpacing >= -1e-9);
    // A step of no time, or one back, spawns nothing.
    CHECK(rasm::stepParticleSpawns(desc, state, 0.1, 0.1).total == 0);
    CHECK(rasm::stepParticleSpawns(desc, state, 0.1, 0.05).total == 0);
}

TEST_CASE("bursts fire at their times, in cycles, at their own age")
{
    rasm::ParticleEmitterDesc desc = makeRate(0.0f);
    desc.bursts[0] = {.time = 0.5f, .count = 40, .cycles = 3, .interval = 1.0f};
    desc.bursts[1] = {.time = 0.2f, .count = 5, .cycles = 1, .interval = 0.0f};
    desc.burstCount = 2;
    rasm::ParticleSpawnState state;
    const rasm::ParticleSpawnStep first = rasm::stepParticleSpawns(desc, state, 0.0, 0.6);
    CHECK(first.total == 45);
    CHECK(first.burstCounts[0] == 40);
    CHECK(first.burstAges[0] == doctest::Approx(0.1));
    CHECK(first.burstCounts[1] == 5);
    CHECK(first.burstAges[1] == doctest::Approx(0.4));
    CHECK(rasm::stepParticleSpawns(desc, state, 0.6, 1.4).total == 0);
    CHECK(rasm::stepParticleSpawns(desc, state, 1.4, 10.0).total == 80);
    CHECK(rasm::stepParticleSpawns(desc, state, 10.0, 20.0).total == 0);

    // Forever, with more firings in one step than it has events: the rest join the last.
    rasm::ParticleEmitterDesc often = makeRate(0.0f);
    often.bursts[0] = {.time = 0.0f, .count = 2, .cycles = 0, .interval = 0.1f};
    often.burstCount = 1;
    rasm::ParticleSpawnState oftenState;
    const rasm::ParticleSpawnStep step = rasm::stepParticleSpawns(often, oftenState, 0.0, 0.95);
    CHECK(step.total == 20);
    CHECK(step.burstCounts[rasm::gfx::PARTICLE_BURST_EVENTS - 1] == 20 - 2 * (rasm::gfx::PARTICLE_BURST_EVENTS - 1));
}

TEST_CASE("a fast repeating burst over a long step is counted, not looped, and a too short interval is refused")
{
    rasm::ParticleEmitterDesc desc = makeRate(0.0f);
    desc.bursts[0] = {.time = 0.0f, .count = 3, .cycles = 0, .interval = rasm::MIN_PARTICLE_BURST_INTERVAL};
    desc.burstCount = 1;
    CHECK(rasm::checkParticleEmitterDesc(desc) == nullptr);
    rasm::ParticleSpawnState state;
    const rasm::ParticleSpawnStep step = rasm::stepParticleSpawns(desc, state, 0.0, 100.0);
    const auto firings = static_cast<uint32_t>(std::ceil(100.0 / static_cast<double>(rasm::MIN_PARTICLE_BURST_INTERVAL)));
    CHECK(state.burstCycles[0] == firings);
    CHECK(step.total == 3 * firings);
    CHECK(rasm::stepParticleSpawns(desc, state, 100.0, 100.0).total == 0);
    desc.bursts[0].interval = 1e-30f;
    CHECK(rasm::checkParticleEmitterDesc(desc) != nullptr);
}

TEST_CASE("a slot of the ring holds the newest spawn that lands in it")
{
    uint32_t offset = 0;
    // 10 spawns from slot 250 of 256: 250 .. 255, then 0 .. 3.
    CHECK(rasm::getSpawnedInSlot(250, 256, 250, 10, offset));
    CHECK(offset == 0);
    CHECK(rasm::getSpawnedInSlot(3, 256, 250, 10, offset));
    CHECK(offset == 9);
    CHECK_FALSE(rasm::getSpawnedInSlot(4, 256, 250, 10, offset));
    // More spawns than slots: the oldest are overwritten in the same step.
    CHECK(rasm::getSpawnedInSlot(0, 256, 250, 600, offset));
    CHECK(offset == 6 + 512);
    CHECK(rasm::getSpawnedInSlot(250, 256, 250, 600, offset));
    CHECK(offset == 512);
    CHECK(rasm::getSpawnedInSlot(249, 256, 250, 600, offset));
    CHECK(offset == 255 + 256);
}

TEST_CASE("curves are baked linear between their keys, the end keys held")
{
    const rasm::ParticleColorKey colors[2] = {{0.75f, glm::vec4(0.0f)}, {0.25f, glm::vec4(1.0f, 0.5f, 0.0f, 1.0f)}};
    glm::vec4 samples[rasm::PARTICLE_CURVE_SAMPLES];
    rasm::bakeParticleColors(colors, 2, samples);
    CHECK(samples[0].x == doctest::Approx(1.0f));
    CHECK(samples[rasm::PARTICLE_CURVE_SAMPLES - 1].x == doctest::Approx(0.0f));
    // Halfway between the keys, at life 0.5: sample 31.5.
    CHECK(0.5f * (samples[31].x + samples[32].x) == doctest::Approx(0.5f).epsilon(1e-4));

    float sizes[rasm::PARTICLE_CURVE_SAMPLES];
    rasm::bakeParticleSizes(nullptr, 0, sizes);
    CHECK(sizes[0] == 1.0f);
    CHECK(sizes[rasm::PARTICLE_CURVE_SAMPLES - 1] == 1.0f);
    const rasm::ParticleSizeKey grow[2] = {{0.0f, 0.0f}, {1.0f, 2.0f}};
    rasm::bakeParticleSizes(grow, 2, sizes);
    CHECK(sizes[rasm::PARTICLE_CURVE_SAMPLES - 1] == doctest::Approx(2.0f));
    CHECK(sizes[21] == doctest::Approx(2.0f * 21.0f / 63.0f));
}

TEST_CASE("the alias table picks triangles by their area")
{
    // A unit right triangle, one of area 3 and one of no area (left out).
    const glm::vec3 positions[7] = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 0}, {3, 0, 0}, {0, 2, 0}, {5, 5, 5}};
    const uint32_t indices[9] = {0, 1, 2, 3, 4, 5, 6, 6, 6};
    std::vector<rasm::gfx::ParticleTriangle> triangles;
    REQUIRE(rasm::buildParticleTriangles(positions, 7, indices, 9, triangles));
    REQUIRE(triangles.size() == 2);
    // A column taken evenly, then its own triangle below probability, its alias above.
    double chance[2] = {0.0, 0.0};
    for (uint32_t column = 0; column < 2; ++column)
    {
        chance[column] += 0.5 * triangles[column].probability;
        chance[triangles[column].alias] += 0.5 * (1.0 - triangles[column].probability);
    }
    CHECK(chance[0] == doctest::Approx(0.5 / 3.5));
    CHECK(chance[1] == doctest::Approx(3.0 / 3.5));

    const uint32_t outside[3] = {0, 1, 9};
    CHECK_FALSE(rasm::buildParticleTriangles(positions, 7, outside, 3, triangles));
}

TEST_CASE("an emitter desc is checked")
{
    rasm::ParticleEmitterDesc desc;
    CHECK(rasm::checkParticleEmitterDesc(desc) == nullptr);
    desc.capacity = 0;
    CHECK(rasm::checkParticleEmitterDesc(desc) != nullptr);
    desc = {};
    desc.lifetime = glm::vec2(0.0f);
    CHECK(rasm::checkParticleEmitterDesc(desc) != nullptr);
    desc = {};
    desc.flipbookFrames = 5;
    CHECK(rasm::checkParticleEmitterDesc(desc) != nullptr);
    desc = {};
    desc.shape = rasm::ParticleShape::MESH;
    CHECK(rasm::checkParticleEmitterDesc(desc) != nullptr);
    desc = {};
    desc.rate = std::nanf("");
    CHECK(rasm::checkParticleEmitterDesc(desc) != nullptr);
}
