// clang-format off
#pragma once

#include "rasm/types.h"
#include "rasm/render/resource.h"
#include "rhi/textureRaw.h"

#include <cstdint>
#include <vector>

namespace rasm::rhi
{
    uint32_t        getFullMipCount(uint32_t width, uint32_t height);

    bool            buildMipChain(const unsigned char* rgba, uint32_t width, uint32_t height, bool srgb, uint32_t levelCount,
                                  std::vector<unsigned char>& storage, TextureLevel* levels);
    // pixels: 4 channels of 16 bits for R16G16B16A16_UNORM, else of 8.
    bool            buildTextureLevels(const void* pixels, uint32_t width, uint32_t height, Format format, bool normals,
                                       uint32_t levelCount, TextureRaw& raw);
}
// clang-format on
