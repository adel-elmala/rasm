// clang-format off
#pragma once

#include "mapTiles.h"

#include <cstdint>
#include <vector>

namespace viewer
{

    constexpr uint32_t                      MAX_HEIGHT_LEVEL = 15;          // the finest of the open height services

    // The ground's heights in a map tile, in metres above the sea. The services send them as images whose color is a
    // number ("Terrarium"): 256 red + green + blue / 256 - 32768.
    struct MapHeights
    {
        MapTile                             tile;
        uint32_t                            side            = 0;            // samples per side, each in the middle of its pixel
        std::vector<float>                  metres;                         // row by row from the north-west; empty without an image
    };

    // rgba: side x side pixels of 8 bits. Empty when the image is not square.
    MapHeights                              decodeHeights(const MapTile& tile, uint32_t width, uint32_t height, const uint8_t* rgba);
    // The tile whose heights a tile of the map uses: two levels above it, which leaves it 64 x 64 samples, and 16 tiles share
    // one image of heights.
    MapTile                                 getHeightTile(const MapTile& tile);
    // The height at a place of a tile, both from 0 to 1 from its north-west corner. The tile is that of the heights or any
    // under it. Between the samples it is a straight line, and flat in the last half pixel at an edge.
    double                                  sampleHeight(const MapHeights& heights, const MapTile& tile, double u, double v);

}
// clang-format on
