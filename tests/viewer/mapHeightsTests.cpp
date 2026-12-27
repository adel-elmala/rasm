#include "viewer/mapHeights.h"

#include "doctest/doctest.h"

#include <cstdint>
#include <vector>

namespace
{
    // A slope: x metres to the east and 10 y to the south, from the first pixel's middle.
    viewer::MapHeights makeSlope(const viewer::MapTile &tile, uint32_t side)
    {
        std::vector<uint8_t> rgba;
        for (uint32_t i = 0; i < side * side; ++i)
        {
            const uint32_t value = 32768 + i % side + 10 * (i / side);
            rgba.insert(rgba.end(), {static_cast<uint8_t>(value >> 8), static_cast<uint8_t>(value & 255), 0, 255});
        }
        return viewer::decodeHeights(tile, side, side, rgba.data());
    }
}

TEST_CASE("A color is a height above or below the sea")
{
    // The sea, Mount Everest, the Dead Sea's shore, and half a metre.
    const uint8_t rgba[16] = {128, 0, 0, 255, 162, 144, 192, 255, 126, 82, 0, 255, 128, 0, 128, 255};
    const viewer::MapHeights heights = viewer::decodeHeights({.level = 3}, 2, 2, rgba);
    REQUIRE(heights.metres.size() == 4);
    CHECK(heights.metres[0] == 0.0f);
    CHECK(heights.metres[1] == 8848.75f);
    CHECK(heights.metres[2] == -430.0f);
    CHECK(heights.metres[3] == 0.5f);
    CHECK(viewer::decodeHeights({}, 2, 1, rgba).metres.empty());
    CHECK(viewer::decodeHeights({}, 0, 0, rgba).metres.empty());
    const uint8_t picture[4] = {230, 120, 90, 255};
    CHECK(viewer::decodeHeights({}, 1, 1, picture).metres.empty());
}

TEST_CASE("Tiles of the map share the heights of a tile above them")
{
    const viewer::MapTile above = viewer::getHeightTile({.level = 17, .x = 66371, .y = 45091});
    CHECK(above.level == 15);
    CHECK(above.x == 16592);
    CHECK(above.y == 11272);
    CHECK(viewer::getHeightTile({.level = 19, .x = 265484, .y = 180364}).level == 15);
    const viewer::MapTile coarse = viewer::getHeightTile({.level = 9, .x = 80, .y = 181});
    CHECK(coarse.level == 7);
    CHECK(coarse.x == 20);
    CHECK(coarse.y == 45);
    CHECK(viewer::getHeightTile({.level = 1, .x = 1, .y = 1}).level == 0);
}

TEST_CASE("A height between the samples is on the line between them")
{
    const viewer::MapTile tile = {.level = 15, .x = 100, .y = 200};
    const viewer::MapHeights slope = makeSlope(tile, 8);
    CHECK(viewer::sampleHeight(slope, tile, 0.5 / 8, 0.5 / 8) == doctest::Approx(0.0));
    CHECK(viewer::sampleHeight(slope, tile, 0.5, 0.5) == doctest::Approx(38.5));
    // An edge has the height of its last pixel.
    CHECK(viewer::sampleHeight(slope, tile, 0.0, 0.0) == doctest::Approx(0.0));
    CHECK(viewer::sampleHeight(slope, tile, 1.0, 1.0) == doctest::Approx(77.0));
}

TEST_CASE("A tile under the one with the heights has its part of them")
{
    const viewer::MapTile tile = {.level = 15, .x = 100, .y = 200};
    const viewer::MapHeights slope = makeSlope(tile, 8);
    // The last of 4 x 4, and its neighbour to the west: their common edge is one line.
    const viewer::MapTile last = {.level = 17, .x = 403, .y = 803};
    const viewer::MapTile west = {.level = 17, .x = 402, .y = 803};
    for (double v : {0.0, 0.3, 1.0})
        CHECK(viewer::sampleHeight(slope, last, 0.0, v) == doctest::Approx(viewer::sampleHeight(slope, west, 1.0, v)));
    CHECK(viewer::sampleHeight(slope, last, 0.5, 0.5) == doctest::Approx(viewer::sampleHeight(slope, tile, 0.875, 0.875)));
}
