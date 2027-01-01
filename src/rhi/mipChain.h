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
    // pixels: 4 channels of 16 bits for R16G16B16A16_UNORM, else of 8. alphaCutoff above 0, for 8 bits: the image is cut
    // out there, and each mip's alpha is scaled until as large a share of it as of level 0 reaches the cutoff.
    bool            buildTextureLevels(const void* pixels, uint32_t width, uint32_t height, Format format, bool normals,
                                       uint32_t levelCount, TextureRaw& raw, float alphaCutoff = 0.0f);
}
// clang-format on
