#include "rhi/mipChain.h"
#include "rhi/device.h"

#include "stb_image_resize2.h"
#include "tracy/Tracy.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace rasm::rhi
{
    namespace
    {
        uint64_t getChainBytes(Format format, uint32_t width, uint32_t height, uint32_t firstLevel, uint32_t levelCount)
        {
            uint64_t total = 0;
            for (uint32_t level = firstLevel; level < levelCount; ++level)
                total += getTextureLevelSize(format, std::max(1u, width >> level), std::max(1u, height >> level));
            return total;
        }

        // A mip of a normal map averages unit vectors into shorter ones; each texel is made unit length again, so the
        // map stores directions at every level. Alpha is left as it is.
        void renormalize(unsigned char *rgba, uint64_t texels)
        {
            float decode[256];
            for (uint32_t value = 0; value < 256; ++value)
                decode[value] = static_cast<float>(value) / 127.5f - 1.0f;
            for (uint64_t i = 0; i < texels; ++i)
            {
                unsigned char *texel = rgba + i * 4;
                const float x = decode[texel[0]];
                const float y = decode[texel[1]];
                const float z = decode[texel[2]];
                const float lengthSquared = x * x + y * y + z * z;
                if (lengthSquared < 1e-8f)
                    continue;
                // (n + 1) * 127.5 rounded; a unit n keeps it in [0, 255].
                const float scale = 127.5f / std::sqrt(lengthSquared);
                texel[0] = static_cast<unsigned char>(x * scale + 128.0f);
                texel[1] = static_cast<unsigned char>(y * scale + 128.0f);
                texel[2] = static_cast<unsigned char>(z * scale + 128.0f);
            }
        }

        void renormalize16(uint16_t *rgba, uint64_t texels)
        {
            for (uint64_t i = 0; i < texels; ++i)
            {
                uint16_t *texel = rgba + i * 4;
                const float x = static_cast<float>(texel[0]) / 32767.5f - 1.0f;
                const float y = static_cast<float>(texel[1]) / 32767.5f - 1.0f;
                const float z = static_cast<float>(texel[2]) / 32767.5f - 1.0f;
                const float lengthSquared = x * x + y * y + z * z;
                if (lengthSquared < 1e-8f)
                    continue;
                const float scale = 32767.5f / std::sqrt(lengthSquared);
                texel[0] = static_cast<uint16_t>(x * scale + 32768.0f);
                texel[1] = static_cast<uint16_t>(y * scale + 32768.0f);
                texel[2] = static_cast<uint16_t>(z * scale + 32768.0f);
            }
        }

        // One level from the one before, by the format's kind of texel.
        bool resizeLevel(const unsigned char *source, uint32_t width, uint32_t height, Format format, unsigned char *next, uint32_t nextWidth, uint32_t nextHeight)
        {
            const int w = static_cast<int>(width);
            const int h = static_cast<int>(height);
            const int nextW = static_cast<int>(nextWidth);
            const int nextH = static_cast<int>(nextHeight);
            if (format == Format::R16G16B16A16_UNORM)
                return stbir_resize(source, w, h, 0, next, nextW, nextH, 0, STBIR_4CHANNEL, STBIR_TYPE_UINT16, STBIR_EDGE_CLAMP, STBIR_FILTER_DEFAULT) != nullptr;
            if (format == Format::R8G8B8A8_SRGB)
                return stbir_resize_uint8_srgb(source, w, h, 0, next, nextW, nextH, 0, STBIR_RGBA) != nullptr;
            return stbir_resize_uint8_linear(source, w, h, 0, next, nextW, nextH, 0, STBIR_4CHANNEL) != nullptr;
        }

        // Each level is made from the one before, into next. sRGB color is filtered in linear light and weighted by
        // alpha, so a transparent texel adds no color; data is averaged as it is.
        bool resizeChain(const unsigned char *rgba, uint32_t width, uint32_t height, Format format, bool normals, uint32_t levelCount, unsigned char *next, TextureLevel *levels)
        {
            levels[0] = {.data = rgba, .size = getTextureLevelSize(format, width, height)};
            const unsigned char *source = rgba;
            for (uint32_t level = 1; level < levelCount; ++level)
            {
                const uint32_t nextWidth = std::max(1u, width / 2);
                const uint32_t nextHeight = std::max(1u, height / 2);
                if (!resizeLevel(source, width, height, format, next, nextWidth, nextHeight))
                    return false;
                levels[level] = {.data = next, .size = getTextureLevelSize(format, nextWidth, nextHeight)};
                const uint64_t texels = static_cast<uint64_t>(nextWidth) * nextHeight;
                if (normals && format == Format::R16G16B16A16_UNORM)
                    renormalize16(reinterpret_cast<uint16_t *>(next), texels);
                else if (normals)
                    renormalize(next, texels);
                source = next;
                next += levels[level].size;
                width = nextWidth;
                height = nextHeight;
            }
            return true;
        }

        // How many of a level's samples have which alpha, in bins of a quarter of an 8-bit step. The samples are bilinear,
        // as the GPU's, and up to 4 a texel along each side: the smallest levels have too few texels to count. A large
        // level has one a texel, at its center, so that no texel is left out.
        constexpr uint32_t ALPHA_BINS = 255 * 4 + 1;
        constexpr uint32_t MAX_ALPHA_SAMPLES = 1024; // along each side, while that is one a texel or more

        std::vector<uint32_t> countAlpha(const unsigned char *rgba, uint32_t width, uint32_t height)
        {
            std::vector<uint32_t> counts(ALPHA_BINS);
            const uint32_t columns = width * std::clamp(MAX_ALPHA_SAMPLES / width, 1u, 4u);
            const uint32_t rows = height * std::clamp(MAX_ALPHA_SAMPLES / height, 1u, 4u);
            for (uint32_t row = 0; row < rows; ++row)
            {
                const float y = std::clamp((static_cast<float>(row) + 0.5f) * static_cast<float>(height) / static_cast<float>(rows) - 0.5f, 0.0f, static_cast<float>(height - 1));
                const auto top = static_cast<uint32_t>(y);
                const unsigned char *upper = rgba + static_cast<uint64_t>(top) * width * 4;
                const unsigned char *lower = rgba + static_cast<uint64_t>(std::min(top + 1, height - 1)) * width * 4;
                const float down = y - static_cast<float>(top);
                for (uint32_t column = 0; column < columns; ++column)
                {
                    const float x = std::clamp((static_cast<float>(column) + 0.5f) * static_cast<float>(width) / static_cast<float>(columns) - 0.5f, 0.0f, static_cast<float>(width - 1));
                    const auto left = static_cast<uint32_t>(x);
                    const uint32_t right = std::min(left + 1, width - 1);
                    const float across = x - static_cast<float>(left);
                    const float a = static_cast<float>(upper[left * 4 + 3]) * (1.0f - across) + static_cast<float>(upper[right * 4 + 3]) * across;
                    const float b = static_cast<float>(lower[left * 4 + 3]) * (1.0f - across) + static_cast<float>(lower[right * 4 + 3]) * across;
                    ++counts[static_cast<uint32_t>((a * (1.0f - down) + b * down) * 4.0f)];
                }
            }
            return counts;
        }

        // Coverage-preserving mips (Castano 2010): the mean of a leaf and the clear texels around it falls under the
        // cutoff, so a tree would lose its leaves with the distance. The alpha that as many samples reach as level 0 has
        // at the cutoff becomes the cutoff. levels[0] stays as it is.
        void keepCoverage(unsigned char *level, uint32_t width, uint32_t height, uint32_t levelCount, float alphaCutoff)
        {
            const auto cutoffBin = static_cast<uint32_t>(std::ceil(alphaCutoff * 255.0f * 4.0f));
            const float lowestDrawn = std::ceil(alphaCutoff * 255.0f); // the lowest 8-bit alpha that passes the test
            float share = 0.0f;
            for (uint32_t i = 0; i < levelCount; ++i)
            {
                const uint64_t texels = static_cast<uint64_t>(width) * height;
                const std::vector<uint32_t> counts = countAlpha(level, width, height);
                uint64_t total = 0;
                for (uint32_t count : counts)
                    total += count;
                if (i == 0)
                {
                    uint64_t covered = 0;
                    for (uint32_t bin = cutoffBin; bin < ALPHA_BINS; ++bin)
                        covered += counts[bin];
                    share = static_cast<float>(covered) / static_cast<float>(total);
                    if (covered == 0 || covered == total)
                        return;
                }
                else
                {
                    // From the highest alpha down, as long as one more bin comes nearer to the share. lowest is the last bin
                    // that was taken, or just over the highest one when none was.
                    const float wanted = share * static_cast<float>(total);
                    uint32_t lowest = 0;
                    float covered = 0.0f;
                    for (uint32_t bin = ALPHA_BINS - 1; bin > 0; --bin)
                    {
                        if (counts[bin] == 0)
                            continue;
                        if (std::abs(covered + static_cast<float>(counts[bin]) - wanted) > std::abs(covered - wanted))
                        {
                            lowest = lowest == 0 ? bin + 1 : lowest;
                            break;
                        }
                        covered += static_cast<float>(counts[bin]);
                        lowest = bin;
                    }
                    // Rounding must not carry a texel over the cutoff, or under it: in a level of one alpha that is every texel.
                    const float scale = static_cast<float>(cutoffBin) / static_cast<float>(std::max(lowest, 1u));
                    for (uint64_t texel = 0; texel < texels; ++texel)
                    {
                        unsigned char &alpha = level[texel * 4 + 3];
                        const float scaled = std::floor(static_cast<float>(alpha) * scale + 0.5f);
                        const bool drawn = lowest > 0 && alpha * 4u >= lowest;
                        alpha = static_cast<unsigned char>(drawn ? std::clamp(scaled, lowestDrawn, 255.0f) : std::min(scaled, lowestDrawn - 1.0f));
                    }
                }
                level += texels * 4;
                width = std::max(1u, width / 2);
                height = std::max(1u, height / 2);
            }
        }
    }

    uint32_t getFullMipCount(uint32_t width, uint32_t height)
    {
        uint32_t count = 1;
        for (uint32_t size = std::max(width, height); size > 1; size /= 2)
            ++count;
        return count;
    }

    bool buildMipChain(const unsigned char *rgba, uint32_t width, uint32_t height, bool srgb, uint32_t levelCount, std::vector<unsigned char> &storage, TextureLevel *levels)
    {
        // Sized once, so the level pointers stay valid.
        const Format format = srgb ? Format::R8G8B8A8_SRGB : Format::R8G8B8A8_UNORM;
        storage.resize(getChainBytes(format, width, height, 1, levelCount));
        return resizeChain(rgba, width, height, format, false, levelCount, storage.data(), levels);
    }

    // The whole chain in one block, level 0 first, as fillTexture takes it: a worker makes it, so the main thread only
    // copies (P2).
    bool buildTextureLevels(const void *pixels, uint32_t width, uint32_t height, Format format, bool normals, uint32_t levelCount, TextureRaw &raw, float alphaCutoff)
    {
        ZoneScoped;

        raw = {.width = width, .height = height, .format = format};
        raw.levels.resize(getChainBytes(format, width, height, 0, levelCount));
        const uint64_t firstBytes = getTextureLevelSize(format, width, height);
        std::memcpy(raw.levels.data(), pixels, firstBytes);
        std::vector<TextureLevel> levels(levelCount);
        if (!resizeChain(raw.levels.data(), width, height, format, normals, levelCount, raw.levels.data() + firstBytes, levels.data()))
        {
            raw = {};
            return false;
        }
        if (alphaCutoff > 0.0f && alphaCutoff <= 1.0f && format != Format::R16G16B16A16_UNORM)
            keepCoverage(raw.levels.data(), width, height, levelCount, alphaCutoff);
        raw.levelSizes.resize(levelCount);
        for (uint32_t level = 0; level < levelCount; ++level)
            raw.levelSizes[level] = levels[level].size;
        return true;
    }
}
