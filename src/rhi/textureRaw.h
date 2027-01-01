// clang-format off
#pragma once

#include "core/pageBuffer.h"
#include "rasm/render/resource.h"

#include <cstdint>
#include <vector>

namespace rasm
{
    // A decoded texture with every mip level, made on a worker.
    struct TextureRaw
    {
        uint32_t                    width       = 0;
        uint32_t                    height      = 0;
        Format                      format      = Format::UNKNOWN;  // the format of levels
        PageBuffer                  levels;                         // every level, one after another, mips made or from the file
        std::vector<uint64_t>       levelSizes;
    };
}
// clang-format on
