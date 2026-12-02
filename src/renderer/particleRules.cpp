#include "renderer/particleRules.h"

#include <algorithm>
#include <cmath>

namespace rasm
{
    namespace
    {
        // The burst firings of one step, in time order of the bursts; a fifth and later join the last one's count.
        void addBurst(ParticleSpawnStep &step, uint32_t &events, uint32_t count, double age)
        {
            if (count == 0)
                return;
            const uint32_t event = std::min(events, gfx::PARTICLE_BURST_EVENTS - 1);
            if (events < gfx::PARTICLE_BURST_EVENTS)
            {
                step.burstAges[event] = age;
                ++events;
            }
            step.burstCounts[event] += count;
            step.total += count;
        }

        float getCurveTime(uint32_t sample)
        {
            return static_cast<float>(sample) / static_cast<float>(PARTICLE_CURVE_SAMPLES - 1);
        }
    }

    uint32_t getParticleRing(uint32_t capacity)
    {
        const uint32_t groups = std::max(1u, (capacity + PARTICLE_GROUP_SIZE - 1) / PARTICLE_GROUP_SIZE);
        return groups * PARTICLE_GROUP_SIZE;
    }

    // The rate owes rate * (to - from) particles plus what it owed before; the n-th whole one is born when the sum
    // reaches n, so they come evenly spaced whatever the frame times. A burst fires at time + cycle * interval inside
    // [from, to). Doubles all through, so the counts are the same on every run with the same clock.
    ParticleSpawnStep stepParticleSpawns(const ParticleEmitterDesc &desc, ParticleSpawnState &state, double from, double to)
    {
        ParticleSpawnStep step;
        if (!(to > from))
            return step;
        const double dt = to - from;
        if (desc.rate > 0.0f)
        {
            const double rate = desc.rate;
            const double owed = state.rateCarry + rate * dt;
            const double whole = std::floor(owed);
            const double count = std::min(whole, static_cast<double>(UINT32_MAX / 2));
            step.rateCount = static_cast<uint32_t>(count);
            step.rateSpacing = 1.0 / rate;
            step.rateAge = to - (from + (1.0 - state.rateCarry) / rate);
            state.rateCarry = owed - whole;
            step.total += step.rateCount;
        }

        uint32_t events = 0;
        for (uint32_t b = 0; b < std::min(desc.burstCount, MAX_PARTICLE_BURSTS); ++b)
        {
            const ParticleBurst &burst = desc.bursts[b];
            const bool once = burst.interval <= 0.0f;
            const uint32_t cycles = once ? std::max(burst.cycles, 1u) : burst.cycles;
            uint32_t &fired = state.burstCycles[b];
            if (once)
            {
                // All cycles at the same time.
                if (fired == 0 && static_cast<double>(burst.time) < to)
                {
                    fired = cycles;
                    const uint64_t total = static_cast<uint64_t>(burst.count) * cycles;
                    addBurst(step, events, static_cast<uint32_t>(std::min<uint64_t>(total, UINT32_MAX / 4)), to - std::max(static_cast<double>(burst.time), from));
                }
                continue;
            }
            while (cycles == 0 || fired < cycles)
            {
                const double time = static_cast<double>(burst.time) + static_cast<double>(fired) * static_cast<double>(burst.interval);
                if (time >= to)
                    break;
                // The step's last event takes every firing left in it at once, counted, not looped.
                if (events >= gfx::PARTICLE_BURST_EVENTS - 1)
                {
                    const double inStep = std::ceil((to - time) / static_cast<double>(burst.interval));
                    const double left = static_cast<double>(cycles == 0 ? UINT32_MAX - fired : cycles - fired);
                    const auto firings = static_cast<uint32_t>(std::min(inStep, left));
                    fired += firings;
                    const uint64_t total = std::min<uint64_t>(static_cast<uint64_t>(burst.count) * firings, UINT32_MAX / 4);
                    addBurst(step, events, static_cast<uint32_t>(total), to - std::max(time, from));
                    break;
                }
                ++fired;
                addBurst(step, events, burst.count, to - std::max(time, from));
            }
            if (step.total > UINT32_MAX / 2)
                break;
        }
        return step;
    }

    bool getSpawnedInSlot(uint32_t slot, uint32_t ring, uint32_t firstSlot, uint32_t count, uint32_t &offset)
    {
        const uint32_t distance = (slot + ring - firstSlot) % ring;
        if (distance >= count)
            return false;
        offset = distance + ring * ((count - 1 - distance) / ring);
        return true;
    }

    // Linear between the keys, which are sorted by time here; before the first and after the last, the end key.
    void bakeParticleColors(const ParticleColorKey *keys, uint32_t count, glm::vec4 samples[PARTICLE_CURVE_SAMPLES])
    {
        count = std::min(count, MAX_PARTICLE_CURVE_KEYS);
        ParticleColorKey sorted[MAX_PARTICLE_CURVE_KEYS];
        std::copy(keys, keys + count, sorted);
        std::stable_sort(sorted, sorted + count, [](const ParticleColorKey &a, const ParticleColorKey &b)
                         { return a.time < b.time; });
        for (uint32_t s = 0; s < PARTICLE_CURVE_SAMPLES; ++s)
        {
            const float t = getCurveTime(s);
            if (count == 0)
            {
                samples[s] = glm::vec4(1.0f);
                continue;
            }
            uint32_t next = 0;
            while (next < count && sorted[next].time < t)
                ++next;
            if (next == 0 || next == count)
            {
                samples[s] = sorted[next == 0 ? 0 : count - 1].color;
                continue;
            }
            const ParticleColorKey &a = sorted[next - 1];
            const ParticleColorKey &b = sorted[next];
            const float span = b.time - a.time;
            samples[s] = span > 0.0f ? glm::mix(a.color, b.color, (t - a.time) / span) : b.color;
        }
    }

    void bakeParticleSizes(const ParticleSizeKey *keys, uint32_t count, float samples[PARTICLE_CURVE_SAMPLES])
    {
        count = std::min(count, MAX_PARTICLE_CURVE_KEYS);
        ParticleSizeKey sorted[MAX_PARTICLE_CURVE_KEYS];
        std::copy(keys, keys + count, sorted);
        std::stable_sort(sorted, sorted + count, [](const ParticleSizeKey &a, const ParticleSizeKey &b)
                         { return a.time < b.time; });
        for (uint32_t s = 0; s < PARTICLE_CURVE_SAMPLES; ++s)
        {
            const float t = getCurveTime(s);
            if (count == 0)
            {
                samples[s] = 1.0f;
                continue;
            }
            uint32_t next = 0;
            while (next < count && sorted[next].time < t)
                ++next;
            if (next == 0 || next == count)
            {
                samples[s] = sorted[next == 0 ? 0 : count - 1].size;
                continue;
            }
            const ParticleSizeKey &a = sorted[next - 1];
            const ParticleSizeKey &b = sorted[next];
            const float span = b.time - a.time;
            samples[s] = span > 0.0f ? a.size + (b.size - a.size) * (t - a.time) / span : b.size;
        }
    }

    // Vose's alias method: each column holds its own triangle up to probability and the rest of an overfull one, so a
    // spawn picks a triangle by area with one uniform column and one coin.
    bool buildParticleTriangles(const glm::vec3 *positions, uint32_t vertexCount, const uint32_t *indices, uint32_t indexCount, std::vector<gfx::ParticleTriangle> &triangles)
    {
        triangles.clear();
        if (positions == nullptr || indices == nullptr)
            return false;
        std::vector<double> areas;
        double total = 0.0;
        for (uint32_t i = 0; i + 2 < indexCount; i += 3)
        {
            if (indices[i] >= vertexCount || indices[i + 1] >= vertexCount || indices[i + 2] >= vertexCount)
                return false;
            const glm::dvec3 a(positions[indices[i]]);
            const glm::dvec3 b(positions[indices[i + 1]]);
            const glm::dvec3 c(positions[indices[i + 2]]);
            const double area = 0.5 * glm::length(glm::cross(b - a, c - a));
            if (!(area > 0.0))
                continue;
            gfx::ParticleTriangle triangle = {};
            triangle.corners[0] = positions[indices[i]];
            triangle.corners[1] = positions[indices[i + 1]];
            triangle.corners[2] = positions[indices[i + 2]];
            triangles.push_back(triangle);
            areas.push_back(area);
            total += area;
        }
        if (triangles.empty())
            return false;

        const auto n = static_cast<uint32_t>(triangles.size());
        std::vector<double> scaled(n);
        std::vector<uint32_t> small;
        std::vector<uint32_t> large;
        for (uint32_t i = 0; i < n; ++i)
        {
            scaled[i] = areas[i] * n / total;
            (scaled[i] < 1.0 ? small : large).push_back(i);
        }
        while (!small.empty() && !large.empty())
        {
            const uint32_t s = small.back();
            small.pop_back();
            const uint32_t l = large.back();
            triangles[s].probability = static_cast<float>(scaled[s]);
            triangles[s].alias = l;
            scaled[l] -= 1.0 - scaled[s];
            if (scaled[l] < 1.0)
            {
                large.pop_back();
                small.push_back(l);
            }
        }
        // What is left is whole, up to rounding.
        for (uint32_t i : large)
        {
            triangles[i].probability = 1.0f;
            triangles[i].alias = i;
        }
        for (uint32_t i : small)
        {
            triangles[i].probability = 1.0f;
            triangles[i].alias = i;
        }
        return true;
    }

    const char *checkParticleEmitterDesc(const ParticleEmitterDesc &desc)
    {
        if (desc.capacity == 0)
            return "capacity is 0";
        if (!(desc.rate >= 0.0f) || !std::isfinite(desc.rate))
            return "rate is not a number of 0 or more";
        if (desc.burstCount > MAX_PARTICLE_BURSTS)
            return "burstCount is more than MAX_PARTICLE_BURSTS";
        if (desc.colorCount > MAX_PARTICLE_CURVE_KEYS || desc.sizeCount > MAX_PARTICLE_CURVE_KEYS)
            return "a curve has more than MAX_PARTICLE_CURVE_KEYS keys";
        if (!(desc.lifetime.x > 0.0f) || desc.lifetime.y < desc.lifetime.x)
            return "lifetime must be more than 0, its max at least its min";
        if (desc.speed.y < desc.speed.x || desc.size.y < desc.size.x || desc.spin.y < desc.spin.x)
            return "a range's max is below its min";
        if (desc.flipbookColumns == 0 || desc.flipbookRows == 0 || desc.flipbookColumns > 255 || desc.flipbookRows > 255 || desc.flipbookFrames > desc.flipbookColumns * desc.flipbookRows)
            return "the flipbook needs 1 to 255 columns and rows, and at most columns * rows frames";
        if (static_cast<uint32_t>(desc.shape) > static_cast<uint32_t>(ParticleShape::MESH) || static_cast<uint32_t>(desc.blend) > static_cast<uint32_t>(ParticleBlend::SORTED) ||
            static_cast<uint32_t>(desc.collision) > static_cast<uint32_t>(ParticleCollision::DIE))
            return "an enum is out of range";
        if (desc.shape == ParticleShape::MESH && (desc.meshPositions == nullptr || desc.meshIndices == nullptr || desc.meshIndexCount < 3))
            return "a MESH emitter needs meshPositions and meshIndices";
        for (uint32_t b = 0; b < desc.burstCount; ++b)
        {
            if (!std::isfinite(desc.bursts[b].time) || !std::isfinite(desc.bursts[b].interval))
                return "a burst's time or interval is not a number";
            if (desc.bursts[b].interval > 0.0f && desc.bursts[b].interval < MIN_PARTICLE_BURST_INTERVAL)
                return "a repeating burst's interval is below MIN_PARTICLE_BURST_INTERVAL (0 fires all its cycles at once)";
        }
        return nullptr;
    }
}
