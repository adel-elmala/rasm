// clang-format off
#pragma once

#include "mapTiles.h"

#include <memory>
#include <string>
#include <vector>

namespace viewer
{

    // What became of a tile's image: a PNG or JPEG file on the disk, or why there is none.
    struct MapImage
    {
        MapTile                             tile;
        std::string                         path;                           // empty when it failed
        uint32_t                            side            = 0;            // of the image, in pixels
        std::string                         error;                          // a part of a sentence, "the server was not found"
        bool                                lasting         = false;        // the server has no such image, or does not give it: asking again is no use
        bool                                tileOnly        = false;        // a failure that may only mean that there is no such image (MapFailure::TILE_ONLY)
        double                              retryAfter      = 0.0;          // in how many seconds to ask again, when it is not lasting
    };

    // Gets a map's images from its service. mapImages.cpp keeps them in the user's cache folder for as long as the service
    // says; web/mapImages.cpp leaves that to the browser. A service that is away or busy is left alone for a while (ServicePause):
    // until then, what is asked for fails at once. The pause outlives the map, so a new one of the same service keeps to it.
    class MapImages
    {
    public:
                                            MapImages(const std::string& address, ServicePause& pause); // isMapAddress
                                            ~MapImages();                   // stops what still loads
                                            MapImages(const MapImages&) = delete;
        MapImages&                          operator=(const MapImages&) = delete;
        void                                request(const MapTile& tile);
        // The images that came since the last call.
        void                                take(std::vector<MapImage>& images);

        struct Impl;

    private:
        std::unique_ptr<Impl>               impl;
    };

}
// clang-format on
