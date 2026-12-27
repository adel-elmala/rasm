// clang-format off
#pragma once

#include "nodeReader.h"
#include "scan.h"

#include "rasm/rasm.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace viewer
{

    struct FoundPoint
    {
        uint32_t                            id              = 0;            // ScanView::findPoint's
        glm::dvec3                          position        = glm::dvec3(0.0);
    };

    // Draws a scan in a scene: the octree's nodes the view needs, streamed into GPU memory under a budget. Each node adds
    // detail to its parent, fades in once it is there, and out before it goes.
    class ScanView
    {
    public:
                                            ScanView(rasm::Engine& engine, rasm::SceneHandle scene, rasm::MaterialHandle material, std::unique_ptr<Scan> scan, uint64_t memoryBudget);
                                            ScanView(const ScanView&) = delete;
        ScanView&                           operator=(const ScanView&) = delete;
        // Once a frame, before Engine::render: picks the nodes this view needs, and moves the fades by seconds.
        void                                update(const rasm::View& view, double seconds);
        const Scan&                         getScan() const;
        // Every node the last update asked for is drawn, or does not fit the budget.
        bool                                isComplete() const;
        uint64_t                            getDrawnPoints() const;         // of the nodes the last update drew
        // Asks for the file's own position of a drawn point: the GPU's is rounded to a step of its node's size. about is the
        // GPU's. False when the entity is not drawn any more.
        bool                                findPoint(uint32_t id, rasm::EntityHandle entity, const glm::dvec3& about);
        // Once a frame: the positions found since. A point whose node could not be read again keeps about.
        const std::vector<FoundPoint>&      takeFoundPoints();
        const PointClasses&                 getClasses() const;             // of the points read so far
        uint32_t                            getFailedNodes() const;         // that the file could not give
        bool                                isWaiting() const;              // NodeReader's
        const rasm::TileStreamerStats&      getStats() const;

    private:
        struct Node
        {
            rasm::TileHandle                tile;
            std::vector<rasm::EntityHandle> entities;                       // once it has content, a chunk each
            float                           fade            = 0.0f;
            bool                            failed          = false;        // it could not be read: it has no content
            bool                            shown           = false;        // its parent's points are too far apart on screen: it fades in, else out
            uint32_t                        lastWanted      = 0;            // the update that wanted it last
        };

        struct Search
        {
            uint32_t                        node            = 0;
            FoundPoint                      point;                          // about, until it is found
        };

        void                                want(uint32_t node);

        rasm::Engine&                       engine;
        rasm::MaterialHandle                material;
        std::unique_ptr<Scan>               scan;
        rasm::TileStreamer                  streamer;
        std::vector<Node>                   nodes;                          // the octree's, by index
        std::vector<uint32_t>               nodeOfTile;                     // by TileHandle::index
        std::vector<rasm::TileHandle>       wanted;
        rasm::ClipPlanes                    clip;                           // the last update's camera's: a node all cut away is not wanted
        std::vector<uint32_t>               wantedNodes;
        uint32_t                            updates         = 0;
        uint64_t                            drawnPoints     = 0;
        uint32_t                            failedNodes     = 0;
        PointClasses                        classes;
        bool                                complete        = false;
        std::vector<uint32_t>               toRead;
        std::vector<ReadNode>               ready;
        std::vector<Search>                 searches;
        std::vector<ReadPoints>             readyPoints;
        std::vector<FoundPoint>             foundPoints;
        NodeReader                          reader;                         // the last: it stops before the scan goes
    };

}
// clang-format on
