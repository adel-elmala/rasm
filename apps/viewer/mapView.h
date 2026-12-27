// clang-format off
#pragma once

#include "mapGround.h"
#include "mapImages.h"
#include "scan.h"

#include "rasm/rasm.h"

#include <chrono>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace viewer
{

    // Draws a map as a sheet under a scan, flat or on the ground's heights (MapGround): the tiles the view needs, bent into
    // the scan's own coordinates. Until a tile's image is there, its parent's stays in its place.
    class MapView
    {
    public:
        // system is the scan's, or the one the user chose for it: its viewCenter is on Earth in it. The scan is not kept.
        // An empty groundAddress makes a flat map.
                                            MapView(rasm::Engine& engine, rasm::SceneHandle scene, const ScanFacts& scan, const CoordinateSystem& system, const std::string& address, ServicePause& pause,
                                                    const std::string& groundAddress, ServicePause& groundPause);
                                            MapView(const MapView&) = delete;
        MapView&                            operator=(const MapView&) = delete;
        // Once a frame, before Engine::render.
        void                                update(const rasm::View& view);
        // Every image the last update asked for is drawn, or could not be loaded. One that is asked for again soon is waited
        // for, unless nothing has come for half a minute.
        bool                                isComplete() const;
        // Why the last image did not load, a part of a sentence. Empty while the map is fine.
        const std::string&                  getProblem() const;
        // The same for the ground's heights: without them the map is flat, or not as fine as it could be.
        const std::string&                  getGroundProblem() const;

    private:
        struct Node
        {
            MapTile                         tile;
            rasm::TileHandle                handle;
            glm::dvec3                      center          = glm::dvec3(0.0);
            glm::dvec3                      east            = glm::dvec3(0.0);  // from the center to the middle of that side
            glm::dvec3                      south           = glm::dvec3(0.0);
            double                          radius          = 0.0;
            double                          relief          = 0.0;          // how far the ground may be from the plane of east and south
            double                          spacing         = 0.0;          // of the heights it was measured with (MapGround::getSpacing)
            double                          texel           = 0.0;          // the size of a pixel, in the file's units, in an image of MAP_TILE_PIXELS
            double                          builtSpacing    = 0.0;          // of the heights its mesh was made with
            uint32_t                        lastVisit       = 0;
            std::chrono::steady_clock::time_point retryAt   = {};           // when it is asked for again, once it failed
            std::chrono::steady_clock::time_point imageAt   = {};           // when its image came and its heights had not
            bool                            built           = false;        // it has its image and mesh
            bool                            onEarth         = false;        // the scan's coordinate system reaches it
            bool                            failed          = false;
            bool                            refined         = false;
        };

        glm::dvec3                          place(const MapTile& tile, double u, double v) const;
        void                                measure(Node& node) const;
        Node&                               findNode(const MapTile& tile, rasm::TileHandle parent);
        void                                visit(const MapTile& tile, rasm::TileHandle parent);
        bool                                isVisible(const Node& node) const;
        double                              getTexelPixels(const Node& node) const;
        // False when the file is no image after all.
        bool                                addContent(Node& node, const MapImage& image);
        void                                forget(const MapTile& tile);
        void                                forgetOldNodes();

        rasm::Engine&                       engine;
        CoordinateSystem                    system;
        glm::dvec3                          up;
        std::vector<MapTile>                roots;
        rasm::TileStreamer                  streamer;
        std::unordered_map<uint64_t, Node>  nodes;
        std::unordered_map<uint64_t, uint64_t> nodeOfTile;                  // by TileHandle::index
        std::vector<rasm::TileHandle>       wanted;
        std::vector<rasm::TileHandle>       unseen;                         // beside the wanted ones, outside the view
        std::vector<MapImage>               ready;
        std::vector<MapImage>               arrived;                        // the ones that wait for their ground's heights
        rasm::Transform                     eye             = {};           // the last update's
        std::chrono::steady_clock::time_point now           = {};           // the last update's
        std::chrono::steady_clock::time_point lastImage     = {};
        uint32_t                            imageSide       = MAP_TILE_PIXELS; // of the service's images: some draw them finer
        bool                                retrying        = false;        // the last update left out a tile that is asked for again, or drew one on coarser heights
        uint32_t                            updates         = 0;
        bool                                complete        = false;
        std::string                         problem;
        MapImages                           images;
        MapGround                           ground;
    };

}
// clang-format on
