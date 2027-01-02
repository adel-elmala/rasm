#include "assets/closedMesh.h"

#include "tracy/Tracy.hpp"

#include <cstdint>
#include <cstring>
#include <vector>

namespace rasm
{
    namespace
    {
        // The finalizer of splitmix64.
        uint64_t mixBits(uint64_t value)
        {
            value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ull;
            value = (value ^ (value >> 27)) * 0x94D049BB133111EBull;
            return value ^ (value >> 31);
        }

        uint64_t hashPosition(const glm::vec3 &position)
        {
            // -0 and 0 are one place.
            const glm::vec3 clean = position + 0.0f;
            uint32_t bits[3] = {};
            std::memcpy(bits, &clean, sizeof(bits));
            return mixBits((static_cast<uint64_t>(bits[0]) << 32 | bits[1]) + 0x9E3779B97F4A7C15ull * (bits[2] + 1ull));
        }

        // An edge's value in one direction. The one of the other direction takes it away again.
        uint64_t hashEdge(uint64_t from, uint64_t to)
        {
            return mixBits(from + 3 * to) - mixBits(to + 3 * from);
        }

        // The sum over all edges, in 64 bits that wrap, is 0 when each has its opposite, and by chance once in 2^64.
        bool isClosed(const std::vector<uint64_t> &places, const std::vector<uint32_t> &indices)
        {
            uint64_t sum = 0;
            for (size_t i = 0; i + 2 < indices.size(); i += 3)
            {
                const uint64_t a = places[indices[i]];
                const uint64_t b = places[indices[i + 1]];
                const uint64_t c = places[indices[i + 2]];
                sum += hashEdge(a, b) + hashEdge(b, c) + hashEdge(c, a);
            }
            return sum == 0;
        }
    }

    bool isClosedMesh(const ObjRaw &raw)
    {
        ZoneScoped;

        if (raw.indices.empty())
            return false;
        std::vector<uint64_t> places(raw.vertices.size());
        for (size_t i = 0; i < places.size(); ++i)
            places[i] = hashPosition(raw.vertices[i].pos);
        if (!isClosed(places, raw.indices))
            return false;
        for (const MeshLod &lod : raw.lods)
        {
            if (!isClosed(places, lod.indices))
                return false;
        }
        return true;
    }
}
