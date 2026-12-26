// clang-format off
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace rasm
{

    struct LazChunk
    {
        uint32_t        points          = 0;
        uint32_t        bytes           = 0;
    };

    // The table at the end of a LAZ file whose chunks have different numbers of points (LASzip's chunk size 0xFFFFFFFF).
    // LASzip's own interface writes it only for the chunks it cut itself.
    std::string         packLazChunkTable(const std::vector<LazChunk>& chunks);

}
// clang-format on
