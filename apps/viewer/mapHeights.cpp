#include "mapHeights.h"

#include <algorithm>
#include <cmath>

namespace viewer
{
    namespace
    {
        constexpr uint32_t LEVELS_ABOVE = 2;
        // Around the deepest sea and the highest mountain, in metres. A picture read as heights goes far past them.
        constexpr float LOWEST = -12000.0f;
        constexpr float HIGHEST = 9500.0f;
    }

    MapHeights decodeHeights(const MapTile &tile, uint32_t width, uint32_t height, const uint8_t *rgba)
    {
        MapHeights heights = {.tile = tile};
        if (width == 0 || width != height)
            return heights;
        heights.side = width;
        heights.metres.resize(static_cast<size_t>(width) * width);
        for (size_t i = 0; i < heights.metres.size(); ++i)
        {
            const uint8_t *color = rgba + 4 * i;
            heights.metres[i] = static_cast<float>(256.0 * color[0] + color[1] + color[2] / 256.0 - 32768.0);
        }
        const auto [lowest, highest] = std::minmax_element(heights.metres.begin(), heights.metres.end());
        if (*lowest < LOWEST || *highest > HIGHEST)
            heights.metres.clear();
        return heights;
    }

    MapTile getHeightTile(const MapTile &tile)
    {
        const uint32_t up = std::max(std::min(tile.level, LEVELS_ABOVE), tile.level - std::min(tile.level, MAX_HEIGHT_LEVEL));
        return {.level = tile.level - up, .x = tile.x >> up, .y = tile.y >> up};
    }

    double sampleHeight(const MapHeights &heights, const MapTile &tile, double u, double v)
    {
        const uint32_t up = tile.level - heights.tile.level;
        const double parts = static_cast<double>(1u << up);
        const double last = heights.side - 1.0;
        // In samples, from the middle of the first one.
        const double x = std::clamp((tile.x - (heights.tile.x << up) + u) / parts * heights.side - 0.5, 0.0, last);
        const double y = std::clamp((tile.y - (heights.tile.y << up) + v) / parts * heights.side - 0.5, 0.0, last);
        const auto column = static_cast<size_t>(x);
        const auto row = static_cast<size_t>(y);
        const size_t right = std::min<size_t>(column + 1, heights.side - 1);
        const size_t below = std::min<size_t>(row + 1, heights.side - 1);
        const float *samples = heights.metres.data();
        const double north = std::lerp(static_cast<double>(samples[row * heights.side + column]), static_cast<double>(samples[row * heights.side + right]), x - static_cast<double>(column));
        const double south = std::lerp(static_cast<double>(samples[below * heights.side + column]), static_cast<double>(samples[below * heights.side + right]), x - static_cast<double>(column));
        return std::lerp(north, south, y - static_cast<double>(row));
    }
}
