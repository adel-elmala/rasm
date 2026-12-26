// clang-format off
#pragma once

#include "glm/glm.hpp"

#include <cstdint>
#include <vector>

namespace rasm
{

    constexpr uint32_t  MORTON_LEVELS       = 21;               // bits per axis of a 63-bit Morton code

    struct SortedPoint
    {
        uint64_t        code                = 0;                // its Morton code in the octree's cube
        uint32_t        index               = 0;
    };

    uint64_t            spreadMortonBits(uint32_t v);           // the 21 bits of v to every third bit of 63
    uint32_t            compactMortonBits(uint64_t x);          // every third bit of x, from bit 0, back to 21 bits
    // Of an octree node's points, in Morton order: the one nearest the centre of each cell of a grid of 2^cellsLog cells an
    // axis over its cube (fewer while it would choose more than maxPoints), and the rest. Both stay in order.
    void                samplePointCells(const SortedPoint* points, uint32_t count, uint32_t level, uint32_t cellsLog, uint32_t maxPoints, std::vector<SortedPoint>& chosen,
                                         std::vector<SortedPoint>& rest);

}
// clang-format on
